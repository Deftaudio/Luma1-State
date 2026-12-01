// A Luma-1 for the tests, receiving SysEx the way its firmware does (TeensyCode/Luma1/LM_MIDI.ino):
//  - packed groups with left-aligned high bits; the byte count gets +1 at F7 (sample length = count+1-32);
//  - a stored count that is a multiple of 7 never ends the message (it is merged with the next one);
//  - a STAGING sample longer than 32768 hangs it;
//  - writing the active pattern RAM restarts the Z-80 (optionally clearing the current pattern);
//  - Bank Select 0 + Program Change selects a pattern with MENU 79 on, on its channel (0 = omni).
// It answers through a callback, as the MIDI input would.
#pragma once

#include "../Source/LumaProtocol.h"
#include <functional>
#include <string>

struct FakeLuma
{
    struct Sound { std::string name; luma::Bytes data; };

    std::string firmware = "v0.949";
    std::string voiceBankName = "Acid Kit";
    std::string ramName = "ACIDKT.BIN";
    std::array<Sound, luma::kNumSlots> sounds;
    luma::Bytes ram = luma::Bytes (luma::kRamSize, 0);
    int menu79 = 1;            // Program Change receive
    int channel = 0;           // 0 = omni
    bool answers = true;
    bool rebootClearsPattern = false;

    // what went wrong on the receiving side
    bool merged = false, hung = false;
    int ramWrites = 0, sampleWrites = 0, programChanges = 0;

    std::function<void (const luma::Bytes&)> reply;

    void receive (const luma::Bytes& m);

private:
    int bankSelect = -1;
    void send (const luma::Bytes& payload);
    void onSysex (const luma::Bytes& payload);
};
