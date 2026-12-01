#include "FakeLuma.h"

using namespace luma;

// The firmware's receiver: b7s byte, then up to 7 data bytes, high bits left-aligned
static Bytes firmwareUnpack (const Bytes& m, bool& endsInB7s)
{
    Bytes out;
    size_t i = 2;   // after F0 69
    const size_t end = m.size() - 1;   // before F7
    while (i < end)
    {
        const uint8_t b7s = m[i++];
        for (int k = 0; k < 7 && i < end; ++k)
            out.push_back ((uint8_t) (m[i++] | (((b7s >> (6 - k)) & 1) << 7)));
    }
    endsInB7s = (out.size() % 7) == 0;
    return out;
}

void FakeLuma::send (const Bytes& payload)
{
    if (! answers || ! reply) return;
    Bytes msg { 0xF0, kMfrId };
    const Bytes packed = pack (payload, false);   // as the firmware sends: short group right-aligned
    msg.insert (msg.end(), packed.begin(), packed.end());
    msg.push_back (0xF7);
    reply (msg);
}

void FakeLuma::receive (const Bytes& m)
{
    if (m.empty()) return;
    const uint8_t status = m[0];
    if (status == 0xF0)
    {
        if (m.size() < 3 || m[1] != kMfrId || m.back() != 0xF7) return;
        bool endsInB7s = false;
        Bytes payload = firmwareUnpack (m, endsInB7s);
        const uint8_t cmd = payload.empty() ? 0xFF : payload[0];
        // sample stores: a count that is a multiple of 7 never ends the message
        if ((cmd == cmdSample || cmd == cmdSampleBank) && endsInB7s) { merged = true; return; }
        onSysex (payload);
        return;
    }
    const int ch = status & 0x0F;
    const bool ours = channel == 0 || ch == channel - 1;
    if ((status & 0xF0) == 0xB0 && m.size() >= 3 && m[1] == 0 && ours) bankSelect = m[2];
    if ((status & 0xF0) == 0xC0 && m.size() >= 2 && ours && menu79 == 1)
    {
        ++programChanges;
        if (bankSelect == remoteSelectPattern && m[1] < kNumPatterns) ram[(size_t) kCurPatternOffset] = m[1];
    }
}

void FakeLuma::onSysex (const Bytes& p)
{
    if (p.size() < (size_t) kHeaderSize) return;
    const uint8_t cmd = p[0];
    const uint8_t bank = p[25], sel = p[26];
    switch (cmd)
    {
        case cmdSampleBank:
        {
            // count + 1 at F7: the length is one more than the bytes received; the extra byte is the buffer's (0)
            const size_t len = p.size() + 1 - (size_t) kHeaderSize;
            if (len > 32768) { hung = true; return; }
            if (bank != kActiveBank || sel >= kNumSlots) return;
            auto& s = sounds[sel];
            s.name = headerName (p, 1, 24);
            s.data.assign (p.begin() + kHeaderSize, p.end());
            s.data.push_back (0);
            ++sampleWrites;
            return;
        }
        case cmdSample | cmdRequest:
        case cmdSampleBank | cmdRequest:
        {
            if (bank != kActiveBank || sel >= kNumSlots || sounds[sel].data.empty()) return;   // nothing comes back
            Bytes r (kHeaderSize, 0);
            r[0] = cmdSampleBank;
            for (size_t i = 0; i < sounds[sel].name.size() && i < 23; ++i) r[1 + i] = (uint8_t) sounds[sel].name[i];
            r[25] = bank; r[26] = sel;
            r[27] = (uint8_t) (sounds[sel].data.size() & 0xff); r[28] = (uint8_t) (sounds[sel].data.size() >> 8);
            r.insert (r.end(), sounds[sel].data.begin(), sounds[sel].data.end());
            send (r);
            return;
        }
        case cmdRamBank:
        {
            if (bank != kActiveBank || p.size() < (size_t) (kHeaderSize + kRamSize)) return;
            ram.assign (p.begin() + kHeaderSize, p.begin() + kHeaderSize + kRamSize);
            ramName = headerName (p, 1, 24);
            ++ramWrites;
            if (rebootClearsPattern) ram[(size_t) kCurPatternOffset] = 0;   // the Z-80 restarts
            return;
        }
        case cmdRamBank | cmdRequest:
        {
            if (bank != kActiveBank) return;
            Bytes r (kHeaderSize, 0);
            r[0] = cmdRamBank;
            for (size_t i = 0; i < ramName.size() && i < 23; ++i) r[1 + i] = (uint8_t) ramName[i];
            r[25] = bank;
            r.insert (r.end(), ram.begin(), ram.end());
            send (r);
            return;
        }
        case cmdUtil:
            if (sel == nameVoiceBank) voiceBankName = headerName (p, 1, 24);
            return;
        case cmdUtil | cmdRequest:
        {
            Bytes r (kHeaderSize, 0);
            r[0] = cmdUtil;
            const std::string& s = sel == nameTeensyVersion ? firmware : sel == nameVoiceBank ? voiceBankName : ramName;
            for (size_t i = 0; i < s.size() && i < 24; ++i) r[1 + i] = (uint8_t) s[i];
            r[25] = bank; r[26] = sel;
            send (r);
            return;
        }
        case cmdParam:
            if (p[1] == paramProgramChange) menu79 = p[2];
            if (p[1] == paramMidiChannel) channel = p[2];
            return;
        case cmdParam | cmdRequest:
        {
            Bytes r (kHeaderSize, 0);
            r[0] = cmdParam; r[1] = p[1];
            r[2] = p[1] == paramMidiChannel ? (uint8_t) channel : p[1] == paramProgramChange ? (uint8_t) menu79 : 0xFF;
            send (r);
            return;
        }
        default:
            return;
    }
}
