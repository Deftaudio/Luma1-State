// Luma-1 State: saves the Luma-1's sounds, patterns and current pattern inside the DAW project, and
// sends them back on request. No audio: the plugin opens the Luma-1's USB MIDI port itself (the DAW's
// MIDI routing doesn't carry SysEx to and from plugins), and only while Save or Restore runs.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "LumaSession.h"

class LumaStateProcessor : public juce::AudioProcessor,
                           public juce::ChangeBroadcaster,
                           private juce::Thread,
                           private juce::MidiInputCallback
{
public:
    LumaStateProcessor();
    ~LumaStateProcessor() override;

    // ── what the window shows ──
    struct Status
    {
        bool busy = false;
        float progress = 0;
        juce::String message;
        bool error = false;
        juce::StringArray warnings;
    };
    Status getStatus() const;
    LumaPluginState getState() const;

    void setMidiPort (const juce::String& name);
    void setRestoreOptions (bool sounds, bool patterns);

    // MIDI ports by name (an input and an output of the same name: the Luma-1's USB port)
    static juce::StringArray availablePorts();
    static juce::String defaultPort();   // the first one called "Luma-1", else empty

    bool startSave();
    bool startRestore();
    void cancel();

    // ── AudioProcessor ──
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

private:
    enum class Job { none, save, restore };

    void run() override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    bool start (Job);
    void setStatus (std::function<void (Status&)>);
    void stateChangedByUs();

    struct PortTransport;

    mutable juce::CriticalSection stateLock;
    LumaPluginState state;

    mutable juce::CriticalSection statusLock;
    Status status;

    Job job = Job::none;
    juce::CriticalSection sessionLock;
    LumaSession* session = nullptr;   // while a job runs, for the MIDI input callback

    JUCE_DECLARE_WEAK_REFERENCEABLE (LumaStateProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LumaStateProcessor)
};
