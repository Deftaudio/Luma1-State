#include "PluginProcessor.h"
#include "PluginEditor.h"

// The Luma-1's MIDI output port, as a LumaTransport
struct LumaStateProcessor::PortTransport : LumaTransport
{
    std::unique_ptr<juce::MidiOutput> out;
    void send (const luma::Bytes& m) override
    {
        if (out != nullptr && ! m.empty())
            out->sendMessageNow (juce::MidiMessage (m.data(), (int) m.size()));
    }
};

LumaStateProcessor::LumaStateProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("Luma-1 State")
{
    state.midiPort = defaultPort();
}

LumaStateProcessor::~LumaStateProcessor()
{
    stopThread (5000);
}

bool LumaStateProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // No sound: any output the host likes (silent), no input
    const auto out = layouts.getMainOutputChannelSet();
    return layouts.getMainInputChannelSet().isDisabled()
           && (out.isDisabled() || out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void LumaStateProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    buffer.clear();
    midi.clear();
}

juce::AudioProcessorEditor* LumaStateProcessor::createEditor()
{
    return new LumaStateEditor (*this);
}

// ── state in the project ─────────────────────────────────────────────────────────────────────
void LumaStateProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    const juce::ScopedLock sl (stateLock);
    dest = state.toBinary();
}

void LumaStateProcessor::setStateInformation (const void* data, int size)
{
    LumaPluginState loaded;
    if (! LumaPluginState::fromBinary (data, (size_t) juce::jmax (0, size), loaded)) return;
    if (loaded.midiPort.isEmpty() || ! availablePorts().contains (loaded.midiPort))
    {
        // the project came from another computer, or the Luma-1 isn't plugged in: keep its name unless
        // a Luma-1 port is here under another name
        const auto here = defaultPort();
        if (here.isNotEmpty()) loaded.midiPort = here;
    }
    {
        const juce::ScopedLock sl (stateLock);
        state = std::move (loaded);
    }
    sendChangeMessage();
}

LumaPluginState LumaStateProcessor::getState() const
{
    const juce::ScopedLock sl (stateLock);
    return state;
}

void LumaStateProcessor::stateChangedByUs()
{
    // Tell the host the project has changed, so it asks to save it
    juce::MessageManager::callAsync ([safe = juce::WeakReference<LumaStateProcessor> (this)]
    {
        if (auto* p = safe.get())
            p->updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
    });
    sendChangeMessage();
}

void LumaStateProcessor::setMidiPort (const juce::String& name)
{
    {
        const juce::ScopedLock sl (stateLock);
        if (state.midiPort == name) return;
        state.midiPort = name;
    }
    stateChangedByUs();
}

void LumaStateProcessor::setRestoreOptions (bool sounds, bool patterns)
{
    {
        const juce::ScopedLock sl (stateLock);
        if (state.restoreSounds == sounds && state.restorePatterns == patterns) return;
        state.restoreSounds = sounds;
        state.restorePatterns = patterns;
    }
    stateChangedByUs();
}

// ── MIDI ports ───────────────────────────────────────────────────────────────────────────────
juce::StringArray LumaStateProcessor::availablePorts()
{
    juce::StringArray ins, both;
    for (auto& d : juce::MidiInput::getAvailableDevices()) ins.add (d.name);
    for (auto& d : juce::MidiOutput::getAvailableDevices())
        if (ins.contains (d.name)) both.addIfNotAlreadyThere (d.name);
    return both;
}

juce::String LumaStateProcessor::defaultPort()
{
    for (auto& name : availablePorts())
        if (name.containsIgnoreCase ("Luma-1")) return name;
    return {};
}

// ── status ───────────────────────────────────────────────────────────────────────────────────
LumaStateProcessor::Status LumaStateProcessor::getStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return status;
}

void LumaStateProcessor::setStatus (std::function<void (Status&)> f)
{
    {
        const juce::ScopedLock sl (statusLock);
        f (status);
    }
    sendChangeMessage();
}

// ── Save / Restore on the worker thread ─────────────────────────────────────────────────────
bool LumaStateProcessor::startSave() { return start (Job::save); }
bool LumaStateProcessor::startRestore() { return start (Job::restore); }

bool LumaStateProcessor::start (Job j)
{
    if (isThreadRunning()) return false;
    job = j;
    setStatus ([] (Status& s) { s = {}; s.busy = true; s.message = "Opening the MIDI port..."; });
    startThread();
    return true;
}

void LumaStateProcessor::cancel()
{
    signalThreadShouldExit();
}

void LumaStateProcessor::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (! m.isSysEx()) return;
    const juce::ScopedLock sl (sessionLock);
    if (session != nullptr) session->receive (m.getRawData(), (size_t) m.getRawDataSize());
}

void LumaStateProcessor::run()
{
    const auto st = getState();
    auto fail = [this] (const juce::String& msg)
    {
        setStatus ([msg] (Status& s) { s.busy = false; s.error = true; s.message = msg; });
    };

    if (st.midiPort.isEmpty()) { fail ("Choose the Luma-1's MIDI port first."); return; }

    // Open the port only for this job (on Windows only one program can have a MIDI port open)
    juce::String inId, outId;
    for (auto& d : juce::MidiInput::getAvailableDevices()) if (d.name == st.midiPort) inId = d.identifier;
    for (auto& d : juce::MidiOutput::getAvailableDevices()) if (d.name == st.midiPort) outId = d.identifier;
    if (inId.isEmpty() || outId.isEmpty()) { fail ("The MIDI port \"" + st.midiPort + "\" isn't there. Is the Luma-1 connected?"); return; }

    PortTransport transport;
    transport.out = juce::MidiOutput::openDevice (outId);
    auto input = juce::MidiInput::openDevice (inId, this);
    if (transport.out == nullptr || input == nullptr)
    {
        fail ("Couldn't open \"" + st.midiPort + "\". "
#if JUCE_WINDOWS
              "On Windows only one program can use a MIDI port: turn the Luma-1 off in the DAW's MIDI settings (and close Luma.tools), then try again."
#else
              "Is another program holding it?"
#endif
        );
        return;
    }

    LumaSession s (transport,
                   [this] (float f, const juce::String& msg) { setStatus ([f, msg] (Status& x) { x.progress = f; x.message = msg; }); },
                   [this] { return threadShouldExit(); });
    {
        const juce::ScopedLock sl (sessionLock);
        session = &s;
    }
    input->start();

    LumaSession::Result r;
    if (job == Job::save)
    {
        LumaSnapshot snap;
        r = s.save (snap);
        if (r.ok)
        {
            {
                const juce::ScopedLock sl (stateLock);
                state.snapshot = snap;
            }
            stateChangedByUs();
        }
    }
    else
        r = s.restore (st.snapshot, { st.restoreSounds, st.restorePatterns });

    input->stop();
    {
        const juce::ScopedLock sl (sessionLock);
        session = nullptr;
    }
    input.reset();
    transport.out.reset();

    setStatus ([r] (Status& x)
    {
        x.busy = false;
        x.progress = r.ok ? 1.0f : x.progress;
        x.error = ! r.ok;
        x.message = r.message;
        x.warnings = r.warnings;
    });
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LumaStateProcessor();
}
