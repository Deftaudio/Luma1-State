// End to end: a fake Luma-1 on virtual MIDI ports called "Luma-1" (CoreMIDI) and the plugin's own
// processor and window (compiled in, so its buttons can be clicked): Save, the state stored as a project
// would, Restore in a new instance. Then the built plugins (VST3, AU) are loaded as a DAW loads them and
// the saved state is passed through each, as a project save and reload does.
//   LumaStateE2E <plugin path>...
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "FakeLuma.h"
#include "../Source/PluginProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

using namespace luma;

struct VirtualLuma : juce::MidiInputCallback
{
    FakeLuma fake;
    std::unique_ptr<juce::MidiOutput> out;   // what the Luma-1 sends: an input for the plugin
    std::unique_ptr<juce::MidiInput> in;     // what it receives: an output for the plugin
    juce::CriticalSection lock;

    bool open()
    {
        out = juce::MidiOutput::createNewDevice ("Luma-1");
        in = juce::MidiInput::createNewDevice ("Luma-1", this);
        if (! out || ! in) return false;
        fake.reply = [this] (const Bytes& m) { out->sendMessageNow (juce::MidiMessage (m.data(), (int) m.size())); };
        in->start();
        return true;
    }
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override
    {
        const juce::ScopedLock sl (lock);
        fake.receive (Bytes (m.getRawData(), m.getRawData() + m.getRawDataSize()));
    }
};

static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

static bool waitFor (std::function<bool()> cond, int timeoutMs)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (juce::Time::getMillisecondCounter() < end)
    {
        if (cond()) return true;
        pump (50);
    }
    return cond();
}

template <typename T>
static T* find (juce::Component& root, std::function<bool (T&)> match)
{
    for (auto* c : root.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (c); t && match (*t)) return t;
        if (auto* t = find<T> (*c, match)) return t;
    }
    return nullptr;
}

static juce::String statusText (juce::Component& ed)
{
    juce::String s;
    find<juce::Label> (ed, [&] (juce::Label& l) { if (l.getText().startsWith ("Saved") || l.getText().startsWith ("Restored")
                                                       || l.getText().containsIgnoreCase ("no reply") || l.getText().containsIgnoreCase ("couldn't"))
                                                     { s = l.getText(); return true; } return false; });
    return s;
}

static std::unique_ptr<juce::AudioPluginInstance> load (juce::AudioPluginFormatManager& fm, const juce::String& path)
{
    juce::OwnedArray<juce::PluginDescription> types;
    for (auto* f : fm.getFormats())
        if (f->fileMightContainThisPluginType (path)) f->findAllTypesForFile (types, path);
    if (types.isEmpty()) return {};
    juce::String err;
    auto p = fm.createPluginInstance (*types[0], 44100, 512, err);
    if (! p) std::printf ("  load error: %s\n", err.toRawUTF8());
    return p;
}

static int failures = 0;
#define CHECK(cond, what) do { if (! (cond)) { ++failures; std::printf ("  FAIL %s\n", juce::String (what).toRawUTF8()); } else std::printf ("  ok   %s\n", juce::String (what).toRawUTF8()); } while (0)

static void fill (FakeLuma& f, juce::Random& r, uint8_t pattern)
{
    const int sizes[kNumSlots] = { 8192, 4096, 32768, 4096, 2049, 8192, 16383, 16383, 4096, 2049 };
    for (int i = 0; i < kNumSlots; ++i)
    {
        f.sounds[(size_t) i].name = std::string (slotNames()[(size_t) i]) + "_" + std::to_string (pattern);
        f.sounds[(size_t) i].data.resize ((size_t) sizes[i]);
        for (auto& b : f.sounds[(size_t) i].data) b = (uint8_t) r.nextInt (256);
        f.sounds[(size_t) i].data.back() = 0;
    }
    for (auto& b : f.ram) b = (uint8_t) r.nextInt (256);
    f.ram[0x35] = 0x5A;
    f.ram[(size_t) kCurPatternOffset] = pattern;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::setvbuf (stdout, nullptr, _IONBF, 0);

    VirtualLuma luma;
    CHECK (luma.open(), "virtual Luma-1 MIDI ports");
    juce::Random r (5);
    fill (luma.fake, r, 7);
    luma.fake.channel = 10;
    const FakeLuma original = luma.fake;
    pump (500);   // CoreMIDI announces the new ports

    juce::AudioPluginFormatManager fm;
    juce::addDefaultFormatsToManager (fm);

    juce::MemoryBlock project;
    {
        std::printf ("Save\n");
        std::unique_ptr<juce::AudioProcessor> plugin (createPluginFilter());
        std::unique_ptr<juce::AudioProcessorEditor> ed (plugin->createEditorIfNeeded());
        CHECK (ed != nullptr, "editor opens");
        auto* port = find<juce::ComboBox> (*ed, [] (juce::ComboBox&) { return true; });
        CHECK (port && port->getText() == "Luma-1", "MIDI port preselected: " + (port ? port->getText() : juce::String()));
        auto* save = find<juce::TextButton> (*ed, [] (juce::TextButton& b) { return b.getButtonText() == "Save from Luma-1"; });
        CHECK (save != nullptr, "Save button");
        const auto t0 = juce::Time::getMillisecondCounter();
        save->triggerClick();
        CHECK (waitFor ([&] { return statusText (*ed).isNotEmpty(); }, 60000), "Save finishes: " + statusText (*ed));
        std::printf ("       (%.1f s)\n", (juce::Time::getMillisecondCounter() - t0) / 1000.0);
        CHECK (statusText (*ed).startsWith ("Saved 10 sounds (Acid Kit), the patterns, pattern 07"), "Save result");
        auto* summary = find<juce::TextEditor> (*ed, [] (juce::TextEditor&) { return true; });
        CHECK (summary && summary->getText().contains ("pattern 07") && summary->getText().contains ("BASS_7"), "summary shows what's saved");
        if (summary) std::printf ("%s\n", summary->getText().toRawUTF8());
        if (auto* shot = std::getenv ("LUMA_E2E_SHOT"))   // a picture of the window, for checking the layout
        {
            juce::PNGImageFormat png;
            const juce::File shotFile { juce::String (shot) };
            juce::FileOutputStream os { shotFile };
            os.setPosition (0); os.truncate();
            png.writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f), os);
        }
        plugin->getStateInformation (project);
        CHECK (project.getSize() > 100000, "state for the project: " + juce::String ((int) project.getSize()) + " bytes");
        ed.reset();
    }

    // The Luma-1 is used for something else; the Z-80 restart then clears the current pattern
    fill (luma.fake, r, 42);
    luma.fake.voiceBankName = "Other";
    luma.fake.ramName = "OTHER.BIN";
    luma.fake.rebootClearsPattern = true;
    luma.fake.sampleWrites = luma.fake.ramWrites = luma.fake.programChanges = 0;

    {
        std::printf ("Restore, in a new instance with the project's state\n");
        std::unique_ptr<juce::AudioProcessor> plugin (createPluginFilter());
        plugin->setStateInformation (project.getData(), (int) project.getSize());
        std::unique_ptr<juce::AudioProcessorEditor> ed (plugin->createEditorIfNeeded());
        auto* restore = find<juce::TextButton> (*ed, [] (juce::TextButton& b) { return b.getButtonText() == "Restore to Luma-1"; });
        CHECK (restore && restore->isEnabled(), "Restore button enabled with a saved state");
        CHECK (luma.fake.sampleWrites == 0 && luma.fake.ramWrites == 0, "loading the project sends nothing");
        restore->triggerClick();
        pump (200);
        auto* alert = dynamic_cast<juce::AlertWindow*> (juce::ModalComponentManager::getInstance()->getModalComponent (0));
        CHECK (alert != nullptr, "Restore asks first");
        if (alert) alert->exitModalState (1);
        const auto t0 = juce::Time::getMillisecondCounter();
        CHECK (waitFor ([&] { return statusText (*ed).isNotEmpty(); }, 60000), "Restore finishes: " + statusText (*ed));
        std::printf ("       (%.1f s)\n", (juce::Time::getMillisecondCounter() - t0) / 1000.0);
        const juce::ScopedLock sl (luma.lock);
        auto& f = luma.fake;
        CHECK (! f.merged && ! f.hung, "the Luma-1 took every message");
        CHECK (f.sampleWrites == kNumSlots && f.ramWrites == 1 && f.programChanges == 1, "10 sounds, the RAM, one Program Change");
        CHECK (f.voiceBankName == "Acid Kit" && f.ramName == "ACIDKT.BIN", "names restored");
        bool soundsOk = true;
        for (int i = 0; i < kNumSlots; ++i)
            soundsOk = soundsOk && f.sounds[(size_t) i].data == original.sounds[(size_t) i].data && f.sounds[(size_t) i].name == original.sounds[(size_t) i].name;
        CHECK (soundsOk, "sounds restored");
        CHECK (f.ram == original.ram, "pattern RAM restored, on pattern 07");
        CHECK (statusText (*ed) == "Restored 10 sounds and the patterns, on pattern 07.", "Restore result");
        ed.reset();
    }

    // The built plugins: load as a DAW does, and their wrapped state survives a save and reload
    // (a host can't hand them our raw state; it only passes back what they gave it)
    for (int i = 1; i < argc; ++i)
    {
        std::printf ("Built plugin: %s\n", juce::File (juce::String (argv[i])).getFileName().toRawUTF8());
        auto inst = load (fm, argv[i]);
        CHECK (inst != nullptr, "loads as a DAW loads it");
        if (! inst) continue;
        CHECK (inst->getTotalNumInputChannels() == 0, "no audio input");
        juce::MemoryBlock w1, w2;
        inst->getStateInformation (w1);
        auto again = load (fm, argv[i]);
        again->setStateInformation (w1.getData(), (int) w1.getSize());
        again->getStateInformation (w2);
        CHECK (w1.getSize() > 0 && w1 == w2, "its state reads back the same (" + juce::String ((int) w1.getSize()) + " bytes)");
    }

    std::printf ("\n%s\n", failures == 0 ? "ALL PASSED" : (juce::String (failures) + " FAILED").toRawUTF8());
    return failures == 0 ? 0 : 1;
}
