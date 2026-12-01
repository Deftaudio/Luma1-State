// Save and Restore, step by step, over a MIDI connection to the Luma-1. Runs on a worker thread:
// each step sends a request and waits for its reply (the Luma-1 answers one at a time).
#pragma once

#include <juce_core/juce_core.h>
#include <deque>
#include <functional>
#include "LumaSnapshot.h"

// Where the bytes go: the Luma-1's MIDI port (LumaMidiPort), or a fake Luma-1 in the tests
struct LumaTransport
{
    virtual ~LumaTransport() = default;
    virtual void send (const luma::Bytes& midiMessage) = 0;
};

struct LumaTiming
{
    int replyMs = 3000;          // a name, parameter or the firmware version
    int sampleReplyMs = 4000;    // one sound (none comes for an empty slot)
    int ramReplyMs = 5000;
    int afterSampleMs = 400;     // the Luma-1 stores each sound before taking the next
    int beforeRamMs = 1000;
    int afterRamMs = 3000;       // writing the pattern RAM restarts the Z-80
    int afterProgramChangeMs = 500;
};

class LumaSession
{
public:
    using Progress = std::function<void (float, const juce::String&)>;

    LumaSession (LumaTransport&, Progress, std::function<bool()> shouldStop, LumaTiming = {});

    // From the MIDI input (any thread): complete messages
    void receive (const uint8_t* data, size_t size);

    struct Result
    {
        bool ok = false;
        juce::String message;            // what happened, for the plugin's status line
        juce::StringArray warnings;
    };

    Result save (LumaSnapshot& out);

    struct RestoreOptions { bool sounds = true; bool patterns = true; };
    Result restore (const LumaSnapshot&, RestoreOptions);

    // The firmware version, or empty when the Luma-1 doesn't answer
    juce::String askFirmware();

private:
    std::optional<luma::Bytes> request (const luma::Bytes& msg, std::function<bool (const luma::Bytes&)> isReply, int timeoutMs);
    void pause (int ms);
    void progress (float, const juce::String&);
    bool stopped() const;
    std::optional<int> askParam (luma::Param);
    juce::String noReplyText() const;

    LumaTransport& transport;
    Progress progressFn;
    std::function<bool()> shouldStop;
    LumaTiming timing;

    juce::CriticalSection lock;
    std::deque<luma::Bytes> inbox;   // unpacked payloads
    juce::WaitableEvent arrived;
};
