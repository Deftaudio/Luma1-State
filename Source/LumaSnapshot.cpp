#include "LumaSnapshot.h"

namespace
{
const juce::Identifier idSnapshot ("LumaSnapshot"), idSound ("Sound"), idPlugin ("Luma1State"),
    idSavedAt ("savedAt"), idFirmware ("firmware"), idVoiceBank ("voiceBank"), idRamName ("ramName"),
    idRam ("ram"), idSlot ("slot"), idName ("name"), idData ("data"), idMidiPort ("midiPort"),
    idRestoreSounds ("restoreSounds"), idRestorePatterns ("restorePatterns"), idVersion ("version");

constexpr char kMagic[4] = { 'L', '1', 'S', 'T' };
constexpr int kFormatVersion = 1;
}

bool LumaSnapshot::hasSounds() const { return numSounds() > 0; }

int LumaSnapshot::numSounds() const
{
    int n = 0;
    for (auto& s : sounds) n += s.present() ? 1 : 0;
    return n;
}

int LumaSnapshot::currentPattern() const
{
    if (! hasRam()) return -1;
    const int p = static_cast<const uint8_t*> (ram.getData())[luma::kCurPatternOffset];
    return p < luma::kNumPatterns ? p : -1;
}

bool LumaSnapshot::ramLooksValid() const
{
    return hasRam() && static_cast<const uint8_t*> (ram.getData())[0x35] == 0x5A;
}

juce::ValueTree LumaSnapshot::toValueTree() const
{
    juce::ValueTree v (idSnapshot);
    v.setProperty (idSavedAt, (juce::int64) savedAt.toMilliseconds(), nullptr);
    v.setProperty (idFirmware, firmware, nullptr);
    v.setProperty (idVoiceBank, voiceBankName, nullptr);
    v.setProperty (idRamName, ramName, nullptr);
    if (hasRam()) v.setProperty (idRam, ram, nullptr);
    for (int i = 0; i < luma::kNumSlots; ++i)
    {
        if (! sounds[(size_t) i].present()) continue;
        juce::ValueTree s (idSound);
        s.setProperty (idSlot, i, nullptr);
        s.setProperty (idName, sounds[(size_t) i].name, nullptr);
        s.setProperty (idData, sounds[(size_t) i].data, nullptr);
        v.appendChild (s, nullptr);
    }
    return v;
}

LumaSnapshot LumaSnapshot::fromValueTree (const juce::ValueTree& v)
{
    LumaSnapshot s;
    if (! v.hasType (idSnapshot)) return s;
    s.savedAt = juce::Time ((juce::int64) v.getProperty (idSavedAt, 0));
    s.firmware = v.getProperty (idFirmware).toString();
    s.voiceBankName = v.getProperty (idVoiceBank).toString();
    s.ramName = v.getProperty (idRamName).toString();
    if (auto* mb = v.getProperty (idRam).getBinaryData())
        if (mb->getSize() == (size_t) luma::kRamSize) s.ram = *mb;
    for (auto child : v)
    {
        if (! child.hasType (idSound)) continue;
        const int slot = child.getProperty (idSlot, -1);
        if (slot < 0 || slot >= luma::kNumSlots) continue;
        auto& snd = s.sounds[(size_t) slot];
        snd.name = child.getProperty (idName).toString();
        if (auto* mb = child.getProperty (idData).getBinaryData())
            if (mb->getSize() <= 32768) snd.data = *mb;
    }
    return s;
}

juce::MemoryBlock LumaPluginState::toBinary() const
{
    juce::ValueTree v (idPlugin);
    v.setProperty (idVersion, kFormatVersion, nullptr);
    v.setProperty (idMidiPort, midiPort, nullptr);
    v.setProperty (idRestoreSounds, restoreSounds, nullptr);
    v.setProperty (idRestorePatterns, restorePatterns, nullptr);
    if (! snapshot.isEmpty()) v.appendChild (snapshot.toValueTree(), nullptr);

    juce::MemoryOutputStream out;
    out.write (kMagic, sizeof (kMagic));
    {
        juce::GZIPCompressorOutputStream gz (out, 9);
        v.writeToStream (gz);
    }
    return out.getMemoryBlock();
}

bool LumaPluginState::fromBinary (const void* data, size_t size, LumaPluginState& out)
{
    if (data == nullptr || size <= sizeof (kMagic) || std::memcmp (data, kMagic, sizeof (kMagic)) != 0)
        return false;
    juce::MemoryInputStream in (static_cast<const char*> (data) + sizeof (kMagic), size - sizeof (kMagic), false);
    juce::GZIPDecompressorInputStream gz (in);
    const auto v = juce::ValueTree::readFromStream (gz);
    if (! v.hasType (idPlugin)) return false;
    LumaPluginState s;
    s.midiPort = v.getProperty (idMidiPort).toString();
    s.restoreSounds = v.getProperty (idRestoreSounds, true);
    s.restorePatterns = v.getProperty (idRestorePatterns, true);
    s.snapshot = LumaSnapshot::fromValueTree (v.getChildWithName (idSnapshot));
    out = std::move (s);
    return true;
}
