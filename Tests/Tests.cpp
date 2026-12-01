// LumaState tests: the protocol against Luma.tools' own output, and Save / Restore against a fake Luma-1.
//   build/LumaStateTests_artefacts/<config>/LumaStateTests [path/to/golden.json]
#include <juce_core/juce_core.h>
#include "../Source/LumaProtocol.h"
#include "../Source/LumaSession.h"
#include "FakeLuma.h"

using namespace luma;

static int failures = 0, checks = 0;
#define CHECK(cond, what) do { ++checks; if (! (cond)) { ++failures; std::printf ("  FAIL %s:%d  %s\n", __FILE__, __LINE__, juce::String (what).toRawUTF8()); } } while (0)

static Bytes fromHex (const juce::String& h)
{
    juce::MemoryBlock mb;
    mb.loadFromHexString (h);
    return Bytes ((const uint8_t*) mb.getData(), (const uint8_t*) mb.getData() + mb.getSize());
}

static Bytes randomBytes (size_t n, juce::Random& r)
{
    Bytes b (n);
    for (auto& x : b) x = (uint8_t) r.nextInt (256);
    return b;
}

// ── 1. byte for byte as Luma.tools builds them ──────────────────────────────────────────────
static void testGolden (const juce::File& golden)
{
    std::printf ("golden: SysEx as Luma.tools builds it (%s)\n", golden.getFileName().toRawUTF8());
    const auto json = juce::JSON::parse (golden);
    CHECK (json.isObject(), "golden.json can be read");
    int n = 0;
    for (auto& s : *json["samples"].getArray())
    {
        const int slot = s["slot"];
        int seen = 0;
        const Bytes got = sampleWrite (kActiveBank, slot, s["name"].toString().toStdString(), fromHex (s["data"].toString()), &seen);
        const Bytes want = fromHex (s["sysex"].toString());
        CHECK (seen == (int) s["seen"], s["name"].toString() + ": seen " + juce::String (seen) + ", Luma.tools " + s["seen"].toString());
        CHECK (got == want, s["name"].toString() + ": SysEx differs from Luma.tools'");
        ++n;
    }
    for (auto& h : *json["headers"].getArray())
    {
        const Bytes got = frame (fromHex (h["payload"].toString()));
        CHECK (got == fromHex (h["sysex"].toString()), "header message differs from Luma.tools'");
        ++n;
    }
    // the requests the plugin sends, as Luma.tools sends them
    const auto ramReqGolden = fromHex ((*json["headers"].getArray())[0]["sysex"].toString());
    CHECK (ramRequest (kActiveBank) == ramReqGolden, "RAM request");
    std::printf ("  %d messages compared\n", n);
}

// ── 2. packing round trips; the fake firmware decodes what we send ───────────────────────────
static void testPacking()
{
    std::printf ("packing\n");
    juce::Random r (7);
    for (int n : { 1, 6, 7, 8, 13, 14, 15, 31, 32, 33, 100, 8224 })
    {
        const Bytes src = randomBytes ((size_t) n, r);
        // right-aligned (the Luma-1's replies) round trip through unpack
        const Bytes packed = pack (src, false);
        CHECK (unpack (packed.data(), packed.size()) == src, "pack/unpack " + juce::String (n));
        for (auto b : packed) CHECK (b < 0x80, "7-bit");
        // parse() of a framed reply
        Bytes msg { 0xF0, kMfrId };
        msg.insert (msg.end(), packed.begin(), packed.end());
        msg.push_back (0xF7);
        auto p = parse (msg.data(), msg.size());
        CHECK (p && *p == src, "parse " + juce::String (n));
    }
    CHECK (std::abs (firmwareNumber ("v0.949") - 0.949) < 1e-9, "firmware number");
    CHECK (firmwareNumber ("") < 1e-9, "no firmware number");
}

// ── 3. sample lengths the firmware can take ─────────────────────────────────────────────────
static void testSampleLengths()
{
    std::printf ("sample lengths\n");
    juce::Random r (3);
    for (int slot = 0; slot < kNumSlots; ++slot)
        for (int n = 1; n <= 33000; n += (n < 64 ? 1 : 997))
        {
            FakeLuma f;
            const Bytes data = randomBytes ((size_t) n, r);
            int seen = 0;
            f.receive (sampleWrite (kActiveBank, slot, "X", data, &seen));
            CHECK (! f.merged && ! f.hung, "slot " + juce::String (slot) + " len " + juce::String (n) + " received cleanly");
            CHECK ((int) f.sounds[(size_t) slot].data.size() == seen, "the Luma-1 sees the length we expect");
            const int keep = juce::jmin (n, seen - 1, slotMaxSize (slot));
            CHECK (std::equal (data.begin(), data.begin() + keep, f.sounds[(size_t) slot].data.begin()), "sample bytes arrive");
        }
}

// ── 4. Save and Restore against the fake Luma-1 ─────────────────────────────────────────────
struct Rig : LumaTransport
{
    FakeLuma luma;
    std::vector<Bytes> sent;
    LumaSession* session = nullptr;
    void send (const Bytes& m) override
    {
        sent.push_back (m);
        luma.receive (m);
    }
    Rig()
    {
        luma.reply = [this] (const Bytes& m) { if (session) session->receive (m.data(), m.size()); };
    }
};

static LumaTiming fast()
{
    LumaTiming t;
    t.replyMs = 300; t.sampleReplyMs = 300; t.ramReplyMs = 300;
    t.afterSampleMs = 0; t.beforeRamMs = 0; t.afterRamMs = 0; t.afterProgramChangeMs = 0;
    return t;
}

static void fillLuma (FakeLuma& f, juce::Random& r)
{
    const int sizes[kNumSlots] = { 8192, 4096, 32768, 4096, 2049, 8192, 16384, 16384, 4096, 2049 };
    for (int i = 0; i < kNumSlots; ++i)
    {
        f.sounds[(size_t) i].name = std::string (slotNames()[(size_t) i]) + "_A";
        f.sounds[(size_t) i].data = randomBytes ((size_t) sizes[i], r);
        f.sounds[(size_t) i].data.back() = 0;   // what a load through SysEx leaves at the end
    }
    f.ram = randomBytes ((size_t) kRamSize, r);
    f.ram[0x35] = 0x5A;
    f.ram[(size_t) kCurPatternOffset] = 7;
}

static void testSaveRestore()
{
    std::printf ("save and restore\n");
    juce::Random r (11);

    // Save
    Rig a;
    fillLuma (a.luma, r);
    LumaSession sa (a, nullptr, nullptr, fast());
    a.session = &sa;
    LumaSnapshot snap;
    auto res = sa.save (snap);
    CHECK (res.ok, "save: " + res.message);
    CHECK (snap.firmware == "v0.949", "firmware");
    CHECK (snap.voiceBankName == "Acid Kit", "voice bank name");
    CHECK (snap.ramName == "ACIDKT.BIN", "RAM name");
    CHECK (snap.currentPattern() == 7, "current pattern from 0xA002");
    CHECK (snap.ramLooksValid(), "RAM marker");
    CHECK (snap.numSounds() == kNumSlots, "10 sounds");
    for (int i = 0; i < kNumSlots; ++i)
    {
        const auto& s = snap.sounds[(size_t) i];
        CHECK (s.name == juce::String (slotNames()[(size_t) i]) + "_A", "sound name");
        CHECK (s.data.getSize() == a.luma.sounds[(size_t) i].data.size()
                   && std::memcmp (s.data.getData(), a.luma.sounds[(size_t) i].data.data(), s.data.getSize()) == 0, "sound data");
    }
    CHECK (std::memcmp (snap.ram.getData(), a.luma.ram.data(), (size_t) kRamSize) == 0, "RAM data");

    // Through the project and back
    LumaPluginState st;
    st.snapshot = snap;
    st.midiPort = "Luma-1";
    st.restorePatterns = false;
    const auto bin = st.toBinary();
    LumaPluginState back;
    CHECK (LumaPluginState::fromBinary (bin.getData(), bin.getSize(), back), "state reads back");
    CHECK (back.midiPort == "Luma-1" && back.restoreSounds && ! back.restorePatterns, "settings read back");
    CHECK (back.snapshot.ram == snap.ram && back.snapshot.currentPattern() == 7, "RAM read back");
    for (int i = 0; i < kNumSlots; ++i)
        CHECK (back.snapshot.sounds[(size_t) i].data == snap.sounds[(size_t) i].data
                   && back.snapshot.sounds[(size_t) i].name == snap.sounds[(size_t) i].name, "sound read back");
    std::printf ("  project state: %d bytes for %d bytes of sounds and RAM\n", (int) bin.getSize(),
                 (int) ([&] { size_t t = snap.ram.getSize(); for (auto& s : snap.sounds) t += s.data.getSize(); return t; }()));
    LumaPluginState junk;
    const char garbage[] = "not ours";
    CHECK (! LumaPluginState::fromBinary (garbage, sizeof (garbage), junk), "other data ignored");
    CHECK (! LumaPluginState::fromBinary (nullptr, 0, junk), "no data ignored");

    // Restore onto a Luma-1 with other content; the Z-80 restart clears the pattern, Program Change brings it back
    Rig b;
    fillLuma (b.luma, r);
    b.luma.voiceBankName = "Other";
    b.luma.ram[(size_t) kCurPatternOffset] = 42;
    b.luma.channel = 10;
    b.luma.rebootClearsPattern = true;
    LumaSession sb (b, nullptr, nullptr, fast());
    b.session = &sb;
    res = sb.restore (back.snapshot, { true, true });
    CHECK (res.ok, "restore: " + res.message);
    CHECK (res.warnings.isEmpty(), "restore warnings: " + res.warnings.joinIntoString ("; "));
    CHECK (! b.luma.merged && ! b.luma.hung, "the Luma-1 took every message");
    CHECK (b.luma.sampleWrites == kNumSlots && b.luma.ramWrites == 1, "10 sounds and the RAM written");
    CHECK (b.luma.voiceBankName == "Acid Kit", "voice bank name restored");
    CHECK (b.luma.ramName == "ACIDKT.BIN", "RAM name restored");
    // Each sound arrives as Luma.tools' Write would send it: all but the last byte (the Luma-1 adds one),
    // and TOM / CONGA at 16384 one byte shorter (the firmware can't take 16384 through SysEx; it pads to 16 KB)
    for (int i = 0; i < kNumSlots; ++i)
    {
        const auto& orig = a.luma.sounds[(size_t) i].data;
        const auto& got = b.luma.sounds[(size_t) i].data;
        const int seen = sampleBody (orig.data(), (int) orig.size(), i).seen;
        CHECK ((int) got.size() == seen && std::equal (got.begin(), got.begin() + seen - 1, orig.begin())
                   && b.luma.sounds[(size_t) i].name == a.luma.sounds[(size_t) i].name,
               juce::String ("sound restored: ") + slotNames()[(size_t) i] + " (" + juce::String ((int) orig.size()) + " -> " + juce::String ((int) got.size()) + ")");
    }
    Bytes want = a.luma.ram;
    CHECK (b.luma.ram == want, "RAM restored, on pattern 07");
    CHECK (b.luma.programChanges == 1, "one Program Change");
    // CC 0 = 0 then PC 7 on channel 10 (0-based 9), after the RAM
    bool foundPc = false;
    for (size_t i = 0; i + 1 < b.sent.size(); ++i)
        if (b.sent[i] == Bytes { 0xB9, 0x00, 0x00 } && b.sent[i + 1] == Bytes { 0xC9, 0x07 }) foundPc = true;
    CHECK (foundPc, "Bank Select 0 + Program Change 7 on channel 10");
    std::printf ("  %s\n", res.message.toRawUTF8());

    // MENU 79 off: the pattern can't be selected, and the plugin says why
    Rig c;
    fillLuma (c.luma, r);
    c.luma.menu79 = 0;
    c.luma.rebootClearsPattern = true;
    LumaSession sc (c, nullptr, nullptr, fast());
    c.session = &sc;
    res = sc.restore (back.snapshot, { false, true });
    CHECK (res.ok, "patterns-only restore");
    CHECK (c.luma.sampleWrites == 0, "sounds left alone");
    CHECK (res.warnings.size() == 1 && res.warnings[0].contains ("MENU 79"), "MENU 79 warning: " + res.warnings.joinIntoString ("; "));
    std::printf ("  MENU 79 off: %s\n", res.warnings.joinIntoString ("; ").toRawUTF8());

    // Sounds only
    Rig d;
    fillLuma (d.luma, r);
    const Bytes ramBefore = d.luma.ram;
    LumaSession sd (d, nullptr, nullptr, fast());
    d.session = &sd;
    res = sd.restore (back.snapshot, { true, false });
    CHECK (res.ok && d.luma.ramWrites == 0 && d.luma.ram == ramBefore && d.luma.programChanges == 0, "sounds-only restore leaves the patterns");

    // An empty slot: Save goes on, says so, and Restore leaves that slot alone
    Rig e;
    fillLuma (e.luma, r);
    e.luma.sounds[(size_t) slotCowbell].data.clear();
    LumaSession se (e, nullptr, nullptr, fast());
    e.session = &se;
    LumaSnapshot snapE;
    res = se.save (snapE);
    CHECK (res.ok && snapE.numSounds() == 9 && res.warnings.size() == 1 && res.warnings[0].startsWith ("COWBELL"), "empty slot: " + res.warnings.joinIntoString ("; "));

    // No Luma-1 answering
    Rig f;
    f.luma.answers = false;
    LumaSession sf (f, nullptr, nullptr, fast());
    f.session = &sf;
    LumaSnapshot none;
    res = sf.save (none);
    CHECK (! res.ok && res.message.contains ("No reply"), "no reply: " + res.message);
    CHECK (f.sent.size() == 1, "gives up after the first request");
    res = sf.restore (snap, {});
    CHECK (! res.ok && f.luma.sampleWrites == 0 && f.luma.ramWrites == 0, "restore sends nothing to a Luma-1 that doesn't answer");

    // Stop
    Rig g;
    fillLuma (g.luma, r);
    LumaSession sg (g, nullptr, [&] { return g.sent.size() >= 4; }, fast());   // stop during the sounds
    g.session = &sg;
    LumaSnapshot stopped;
    res = sg.save (stopped);
    CHECK (! res.ok && res.message == "Stopped." && g.sent.size() == 4, "stop: " + res.message);
}

int main (int argc, char** argv)
{
    const auto golden = argc > 1 ? juce::File (juce::String (argv[1]))
                                 : juce::File (juce::String (LUMA_TESTS_DIR)).getChildFile ("golden.json");
    testGolden (golden);
    testPacking();
    testSampleLengths();
    testSaveRestore();
    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
