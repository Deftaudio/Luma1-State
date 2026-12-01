// What Save reads from the Luma-1 and Restore sends back: the active sounds (STAGING), their bank's
// name, the Z-80 pattern RAM (patterns, chains and the current pattern) and where it all came from.
#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include "LumaProtocol.h"

struct LumaSnapshot
{
    struct Sound
    {
        juce::String name;
        juce::MemoryBlock data;   // the bytes the Luma-1 sent (µ-law)
        bool present() const { return data.getSize() > 0; }
    };

    juce::Time savedAt;
    juce::String firmware;          // e.g. "v0.949"
    juce::String voiceBankName;     // BANKNAME.TXT of the loaded sounds
    juce::String ramName;           // the pattern RAM's file name
    juce::MemoryBlock ram;          // 8 KB, Z-80 0xA000-0xBFFF
    std::array<Sound, luma::kNumSlots> sounds;

    bool hasRam() const { return ram.getSize() == (size_t) luma::kRamSize; }
    bool hasSounds() const;
    bool isEmpty() const { return ! hasRam() && ! hasSounds(); }
    int numSounds() const;
    // Z-80 0xA002, or -1
    int currentPattern() const;
    // The ROM marks a valid pattern RAM with 0x5A at 0xA035 (Luma.tools checks it too)
    bool ramLooksValid() const;

    juce::ValueTree toValueTree() const;
    static LumaSnapshot fromValueTree(const juce::ValueTree&);
};

// The plugin's state, as the DAW stores it in the project: the snapshot plus the plugin's settings.
// Gzipped ValueTree after a 4-byte magic; anything that doesn't start with it is ignored.
struct LumaPluginState
{
    LumaSnapshot snapshot;
    juce::String midiPort;        // the Luma-1's MIDI port name
    bool restoreSounds = true;
    bool restorePatterns = true;

    juce::MemoryBlock toBinary() const;
    static bool fromBinary(const void* data, size_t size, LumaPluginState& out);
};
