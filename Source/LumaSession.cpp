#include "LumaSession.h"

using namespace luma;

static juce::String nn (int n) { return juce::String (n).paddedLeft ('0', 2); }

LumaSession::LumaSession (LumaTransport& t, Progress p, std::function<bool()> stop, LumaTiming tm)
    : transport (t), progressFn (std::move (p)), shouldStop (std::move (stop)), timing (tm)
{
}

void LumaSession::receive (const uint8_t* data, size_t size)
{
    if (size < 3 || data[0] != 0xF0) return;   // only SysEx is answered to us
    if (auto payload = parse (data, size))
    {
        const juce::ScopedLock sl (lock);
        inbox.push_back (std::move (*payload));
        if (inbox.size() > 64) inbox.pop_front();
    }
    arrived.signal();
}

bool LumaSession::stopped() const { return shouldStop && shouldStop(); }

void LumaSession::progress (float f, const juce::String& s)
{
    if (progressFn) progressFn (f, s);
}

void LumaSession::pause (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! stopped() && juce::Time::getMillisecondCounter() < end)
        juce::Thread::sleep (juce::jmin (50, ms));
}

std::optional<Bytes> LumaSession::request (const Bytes& msg, std::function<bool (const Bytes&)> isReply, int timeoutMs)
{
    {
        const juce::ScopedLock sl (lock);
        inbox.clear();   // a late reply to an earlier request isn't this one's
    }
    arrived.reset();
    transport.send (msg);
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    for (;;)
    {
        {
            const juce::ScopedLock sl (lock);
            while (! inbox.empty())
            {
                Bytes p = std::move (inbox.front());
                inbox.pop_front();
                if (isReply (p)) return p;
            }
        }
        const auto now = juce::Time::getMillisecondCounter();
        if (stopped() || now >= end) return std::nullopt;
        arrived.wait ((int) juce::jmin<juce::uint32> (100, end - now));
    }
}

juce::String LumaSession::noReplyText() const
{
    return "No reply from the Luma-1. Check the MIDI port, and that SysEx over USB is on (MENU 85).";
}

juce::String LumaSession::askFirmware()
{
    auto r = request (nameRequest (nameTeensyVersion), [] (const Bytes& p)
                      { auto n = parseName (p); return n && n->type == nameTeensyVersion; }, timing.replyMs);
    if (! r) return {};
    return juce::String (parseName (*r)->name).trim();
}

std::optional<int> LumaSession::askParam (Param param)
{
    auto r = request (paramRequest (param), [param] (const Bytes& p)
                      { auto v = parseParam (p); return v && v->param == param; }, timing.replyMs);
    if (! r) return std::nullopt;
    const int v = parseParam (*r)->value;
    if (v == 0xFF) return std::nullopt;   // a parameter this firmware doesn't know
    return v;
}

// ── Save ───────────────────────────────────────────────────────────────────────────────────
LumaSession::Result LumaSession::save (LumaSnapshot& out)
{
    Result res;
    LumaSnapshot snap;
    snap.savedAt = juce::Time::getCurrentTime();

    progress (0.0f, "Asking the Luma-1 for its firmware version...");
    snap.firmware = askFirmware();
    if (snap.firmware.isEmpty()) { res.message = noReplyText(); return res; }

    progress (0.03f, "Reading the voice bank name...");
    if (auto r = request (nameRequest (nameVoiceBank, kActiveBank), [] (const Bytes& p)
                          { auto n = parseName (p); return n && n->type == nameVoiceBank; }, timing.replyMs))
        snap.voiceBankName = juce::String (parseName (*r)->name).trim();

    for (int slot = 0; slot < kNumSlots; ++slot)
    {
        if (stopped()) { res.message = "Stopped."; return res; }
        progress (0.05f + 0.8f * (float) slot / kNumSlots, juce::String ("Reading ") + slotNames()[(size_t) slot] + "...");
        auto r = request (sampleRequest (kActiveBank, (uint8_t) slot), [slot] (const Bytes& p)
                          { auto s = parseSample (p); return s && s->slot == slot; }, timing.sampleReplyMs);
        if (! r) { res.warnings.add (juce::String (slotNames()[(size_t) slot]) + ": no sound came back (empty slot?)"); continue; }
        auto s = parseSample (*r);
        auto& snd = snap.sounds[(size_t) slot];
        snd.name = juce::String (s->name).trim();
        const size_t n = juce::jmin (s->data.size(), (size_t) slotMaxSize (slot));
        snd.data.replaceAll (s->data.data(), n);
    }

    if (stopped()) { res.message = "Stopped."; return res; }
    progress (0.87f, "Reading the pattern RAM...");
    auto r = request (ramRequest (kActiveBank), [] (const Bytes& p) { return parseRam (p).has_value(); }, timing.ramReplyMs);
    if (! r) { res.message = "The Luma-1 didn't send its pattern RAM. " + noReplyText(); return res; }
    auto ram = parseRam (*r);
    if (ram->ram.size() < (size_t) kRamSize) { res.message = "The pattern RAM came back short (" + juce::String ((int) ram->ram.size()) + " bytes)."; return res; }
    snap.ram.replaceAll (ram->ram.data(), (size_t) kRamSize);
    snap.ramName = juce::String (ram->name).trim();
    if (! snap.ramLooksValid()) res.warnings.add ("The pattern RAM doesn't carry the LM-1's 5A marker at 0xA035.");

    out = snap;
    res.ok = true;
    const int pat = snap.currentPattern();
    res.message = "Saved " + juce::String (snap.numSounds()) + " sounds"
                  + (snap.voiceBankName.isNotEmpty() ? " (" + snap.voiceBankName + ")" : juce::String())
                  + ", the patterns" + (pat >= 0 ? ", pattern " + nn (pat) : juce::String()) + ".";
    progress (1.0f, res.message);
    return res;
}

// ── Restore ────────────────────────────────────────────────────────────────────────────────
LumaSession::Result LumaSession::restore (const LumaSnapshot& snap, RestoreOptions opt)
{
    Result res;
    const bool doSounds = opt.sounds && snap.hasSounds();
    const bool doRam = opt.patterns && snap.hasRam();
    if (! doSounds && ! doRam) { res.message = "Nothing to restore."; return res; }

    progress (0.0f, "Asking the Luma-1 for its firmware version...");
    const auto fw = askFirmware();
    if (fw.isEmpty()) { res.message = noReplyText(); return res; }

    int step = 0;
    const int steps = (doSounds ? snap.numSounds() + 1 : 0) + (doRam ? 2 : 0);
    auto at = [&] { return 0.02f + 0.96f * (float) step / (float) juce::jmax (1, steps); };

    if (doSounds)
    {
        progress (at(), "Sending the voice bank name...");
        transport.send (nameWrite (nameVoiceBank, kActiveBank, snap.voiceBankName.isNotEmpty() ? snap.voiceBankName.toStdString() : "Untitled"));
        ++step;
        pause (timing.afterSampleMs);
        for (int slot : writeOrder())
        {
            const auto& snd = snap.sounds[(size_t) slot];
            if (! snd.present()) continue;
            if (stopped()) { res.message = "Stopped: the Luma-1 has some of the sounds."; return res; }
            progress (at(), juce::String ("Sending ") + slotNames()[(size_t) slot] + "...");
            Bytes data (static_cast<const uint8_t*> (snd.data.getData()), static_cast<const uint8_t*> (snd.data.getData()) + snd.data.getSize());
            transport.send (sampleWrite (kActiveBank, slot, (snd.name.isNotEmpty() ? snd.name : juce::String ("untitled")).substring (0, 24).toStdString(), data));
            ++step;
            pause (timing.afterSampleMs);
        }
    }

    int pattern = -1;
    if (doRam)
    {
        pause (doSounds ? timing.beforeRamMs : 0);
        if (stopped()) { res.message = "Stopped before the patterns."; return res; }
        progress (at(), "Sending the pattern RAM (the Luma-1 restarts its sequencer)...");
        Bytes ram (static_cast<const uint8_t*> (snap.ram.getData()), static_cast<const uint8_t*> (snap.ram.getData()) + (size_t) kRamSize);
        transport.send (ramWrite (kActiveBank, snap.ramName.substring (0, 23).toStdString(), ram));
        ++step;
        pause (timing.afterRamMs);

        // Select the saved pattern: Bank Select 0 + Program Change on the Luma-1's channel (MENU 79)
        pattern = snap.currentPattern();
        if (pattern >= 0 && ! stopped())
        {
            progress (at(), "Selecting pattern " + nn (pattern) + "...");
            const auto chan = askParam (paramMidiChannel);
            const int ch = (chan && *chan >= 1 && *chan <= 16) ? *chan - 1 : 0;   // omni: any channel
            transport.send ({ (uint8_t) (0xB0 | ch), 0x00, remoteSelectPattern });
            transport.send ({ (uint8_t) (0xC0 | ch), (uint8_t) pattern });
            pause (timing.afterProgramChangeMs);

            // Check what the Luma-1 is on now
            auto r = request (ramRequest (kActiveBank), [] (const Bytes& p) { return parseRam (p).has_value(); }, timing.ramReplyMs);
            auto now = r ? parseRam (*r) : std::nullopt;
            if (! now || now->ram.size() <= (size_t) kCurPatternOffset)
                res.warnings.add ("Couldn't check which pattern the Luma-1 is on.");
            else if (now->ram[(size_t) kCurPatternOffset] != pattern)
            {
                const auto pc = askParam (paramProgramChange);
                res.warnings.add ("The Luma-1 is on pattern " + nn (now->ram[(size_t) kCurPatternOffset]) + ", not " + nn (pattern) + ". "
                                  + (pc && *pc == 0 ? "Program Change receive is off: set MENU 79 to 01, then Restore again, or select the pattern on the Luma-1."
                                                    : "Select it on the Luma-1 (Program Change needs MENU 79 on, and CHAIN off)."));
            }
        }
        ++step;
    }

    res.ok = true;
    juce::StringArray parts;
    if (doSounds) parts.add (juce::String (snap.numSounds()) + " sounds");
    if (doRam) parts.add ("the patterns");
    res.message = "Restored " + parts.joinIntoString (" and ") + (pattern >= 0 && doRam ? ", on pattern " + nn (pattern) : juce::String()) + ".";
    progress (1.0f, res.message);
    return res;
}
