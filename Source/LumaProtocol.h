// Luma-1 SysEx, as Luma.tools speaks it (luma-tools-main/public/luma1/js: codecs.mjs, luma_midi.js)
// and as the Luma-1 firmware handles it (TeensyCode/Luma1/LM_MIDI.ino).
//
// Every message is F0 69 <packed payload> F7. The payload is a 32-byte header, sometimes followed by
// data (a sample, or the 8 KB pattern RAM). Packing: groups of up to 7 bytes, each preceded by a byte
// holding their high bits.
//
// Bank 0xFF means "what is active now": the sounds the Luma-1 plays (its STAGING bank) and the Z-80's
// pattern RAM. The pattern RAM image is Z-80 RAM 0xA000-0xBFFF; byte 2 (0xA002) is the current pattern,
// 0-99 in binary (LM-1 ROM v3.1, from the firmware's disassembly: Z80_RAM_CUR_PATTERN).
//
// No JUCE here, so the tests can check it byte for byte against Luma.tools.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace luma
{
using Bytes = std::vector<uint8_t>;

constexpr uint8_t kMfrId = 0x69;
constexpr int kHeaderSize = 32;
constexpr int kNumSlots = 10;
constexpr int kRamSize = 8192;
constexpr int kCurPatternOffset = 0x0002;   // Z-80 RAM 0xA002
constexpr int kNumPatterns = 100;
constexpr uint8_t kActiveBank = 0xFF;

enum Cmd : uint8_t
{
    cmdSample = 0x00,
    cmdSampleBank = 0x01,
    cmdRamBank = 0x02,
    cmdParam = 0x04,
    cmdUtil = 0x05,
    cmdBankList = 0x06,
    cmdRequest = 0x08
};

enum NameType : uint8_t
{
    nameVoiceBank = 0x00,
    nameRamBank = 0x01,
    nameTeensyVersion = 0x02,
    nameSerialNumber = 0x03
};

enum Param : uint8_t
{
    paramMidiChannel = 0x01,   // 0 = omni, 1-16
    paramProgramChange = 0x0A  // MENU 79 "MIDI Prog Change" (firmware 0.949; replies 0xFF when unknown)
};

// CC 0 (Bank Select MSB) values for remote control with Program Change (firmware 0.948+, MENU 79 on)
enum RemoteBank : uint8_t
{
    remoteSelectPattern = 0,
    remoteLoadVoiceBank = 1,
    remoteLoadPatternBank = 2
};

// Slot order is the firmware's drum_sel; names as Luma.tools shows them
const std::array<const char*, kNumSlots>& slotNames();
enum Slot : int { slotBass, slotSnare, slotHihat, slotClaps, slotCabasa, slotTamb, slotTom, slotConga, slotCowbell, slotRimshot };

// The order Luma.tools' Write Bank sends the sounds in
const std::array<int, kNumSlots>& writeOrder();

// 7-bit packing. toLuma: a short last group's high bits are left-aligned, as the firmware expects.
Bytes pack(const Bytes& src, bool toLuma = true);
Bytes unpack(const uint8_t* src, size_t len);

// F0 69 pack(payload) F7
Bytes frame(const Bytes& payload);
// The payload of a Luma-1 message (F0 69 ... F7, or without F0/F7), or nothing if it isn't one
std::optional<Bytes> parse(const uint8_t* msg, size_t len);

// ── requests and writes ────────────────────────────────────────────────────────────────
Bytes sampleRequest(uint8_t bank, uint8_t slot);
Bytes ramRequest(uint8_t bank);
Bytes nameRequest(NameType type, uint8_t bank = kActiveBank);
Bytes paramRequest(Param p);
Bytes paramSet(Param p, uint8_t value);
Bytes nameWrite(NameType type, uint8_t bank, const std::string& name);
Bytes ramWrite(uint8_t bank, const std::string& name, const Bytes& ram);

// Sample SysEx as the firmware receives it (see luma_midi.js lumaSampleSysexBody):
//  - the receiver counts one byte more than it got, so seen-1 bytes are sent;
//  - a stored count that is a multiple of 7 never ends the message (the next one is appended);
//  - more than 32768 hangs it; TOM and CONGA hold 16384.
int slotMaxSize(int slot);
int sizeClass(int len);
struct SampleBody { Bytes body; int seen = 0; };
SampleBody sampleBody(const uint8_t* data, int n, int slot);
Bytes sampleWrite(uint8_t bank, int slot, const std::string& name, const Bytes& data, int* seenOut = nullptr);

// ── replies ────────────────────────────────────────────────────────────────────────────
std::string headerName(const Bytes& payload, int from = 1, int len = 24);

struct SampleReply { uint8_t bank = 0, slot = 0; std::string name; Bytes data; };
std::optional<SampleReply> parseSample(const Bytes& payload);

struct RamReply { uint8_t bank = 0; std::string name; Bytes ram; };
std::optional<RamReply> parseRam(const Bytes& payload);

struct NameReply { NameType type; uint8_t bank = 0; std::string name; };
std::optional<NameReply> parseName(const Bytes& payload);

struct ParamReply { uint8_t param = 0, value = 0; };
std::optional<ParamReply> parseParam(const Bytes& payload);

// The firmware version as a number (e.g. "v0.949" -> 0.949), 0 if it can't be read
double firmwareNumber(const std::string& version);

} // namespace luma
