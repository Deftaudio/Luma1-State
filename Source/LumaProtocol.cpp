#include "LumaProtocol.h"

#include <algorithm>
#include <cstdlib>
#include <regex>

namespace luma
{
const std::array<const char*, kNumSlots>& slotNames()
{
    static const std::array<const char*, kNumSlots> names { "BASS", "SNARE", "HIHAT", "CLAPS", "CABASA",
                                                            "TAMB", "TOM", "CONGA", "COWBELL", "RIMSHOT" };
    return names;
}

const std::array<int, kNumSlots>& writeOrder()
{
    static const std::array<int, kNumSlots> order { slotConga, slotTom, slotSnare, slotBass, slotHihat,
                                                    slotCowbell, slotClaps, slotRimshot, slotTamb, slotCabasa };
    return order;
}

// codecs.mjs pack_sysex(src, toLuma)
Bytes pack(const Bytes& src, bool toLuma)
{
    Bytes dst;
    dst.reserve(src.size() + src.size() / 7 + 2);
    size_t in = 0;
    const size_t len = src.size();
    if (len == 0) return dst;
    do
    {
        uint8_t b7s = 0;
        uint8_t group[7];
        int n = 0;
        while (n < 7 && in < len)
        {
            const uint8_t w = src[in++];
            b7s = (uint8_t) (b7s << 1);
            if (w & 0x80) b7s |= 1;
            group[n++] = (uint8_t) (w & 0x7f);
        }
        if (toLuma && n < 7) b7s = (uint8_t) (b7s << (7 - n));
        dst.push_back(b7s);
        dst.insert(dst.end(), group, group + n);
    } while (in < len);
    return dst;
}

// codecs.mjs unpack_sysex: a short last group's high bits are right-aligned (as the firmware sends them)
Bytes unpack(const uint8_t* src, size_t len)
{
    Bytes out;
    out.reserve(len);
    size_t in = 0;
    while (in < len)
    {
        const uint8_t sign = src[in++];
        const size_t n = std::min<size_t>(7, len - in);
        for (size_t i = 0; i < n; ++i)
        {
            uint8_t v = src[in++];
            if ((sign >> (n - 1 - i)) & 1) v |= 0x80;
            out.push_back(v);
        }
    }
    return out;
}

Bytes frame(const Bytes& payload)
{
    Bytes msg { 0xF0, kMfrId };
    const Bytes packed = pack(payload, true);
    msg.insert(msg.end(), packed.begin(), packed.end());
    msg.push_back(0xF7);
    return msg;
}

std::optional<Bytes> parse(const uint8_t* msg, size_t len)
{
    if (len > 0 && msg[0] == 0xF0) { ++msg; --len; }
    if (len > 0 && msg[len - 1] == 0xF7) --len;
    if (len < 2 || msg[0] != kMfrId) return std::nullopt;
    Bytes payload = unpack(msg + 1, len - 1);
    if (payload.empty()) return std::nullopt;
    return payload;
}

static Bytes header(uint8_t cmd)
{
    Bytes h(kHeaderSize, 0);
    h[0] = cmd;
    return h;
}

static void putName(Bytes& h, const std::string& name, size_t maxChars)
{
    for (size_t i = 0; i < name.size() && i < maxChars; ++i) h[1 + i] = (uint8_t) name[i];
}

Bytes sampleRequest(uint8_t bank, uint8_t slot)
{
    Bytes h = header(cmdSample | cmdRequest);   // as Luma.tools' Read Bank
    h[25] = bank;
    h[26] = slot;
    return frame(h);
}

Bytes ramRequest(uint8_t bank)
{
    Bytes h = header(cmdRamBank | cmdRequest);
    h[25] = bank;
    return frame(h);
}

Bytes nameRequest(NameType type, uint8_t bank)
{
    Bytes h = header(cmdUtil | cmdRequest);
    h[25] = bank;
    h[26] = type;
    return frame(h);
}

Bytes paramRequest(Param p)
{
    Bytes h = header(cmdParam | cmdRequest);
    h[1] = p;
    return frame(h);
}

Bytes paramSet(Param p, uint8_t value)
{
    Bytes h = header(cmdParam);
    h[1] = p;
    h[2] = value;
    return frame(h);
}

Bytes nameWrite(NameType type, uint8_t bank, const std::string& name)
{
    Bytes h = header(cmdUtil);
    putName(h, name, 24);
    h[25] = bank;
    h[26] = type;
    return frame(h);
}

// luma_midi.js writeRAMToDevice: the name is the file name (for bank 255 a plain name); 23 characters + NUL
Bytes ramWrite(uint8_t bank, const std::string& name, const Bytes& ram)
{
    Bytes p = header(cmdRamBank);
    putName(p, name, 23);
    p[25] = bank;
    p.insert(p.end(), ram.begin(), ram.end());
    return frame(p);
}

int slotMaxSize(int slot)
{
    return (slot == slotTom || slot == slotConga) ? 16384 : 32768;
}

int sizeClass(int len)
{
    if (len == 2048) return 2048;
    if (len > 2048 && len <= 4096) return 4096;
    if (len > 4096 && len <= 8192) return 8192;
    return 32768;
}

// luma_midi.js lumaSampleSysexBody
SampleBody sampleBody(const uint8_t* data, int n, int slot)
{
    const int limit = slotMaxSize(slot);
    n = std::min(n, limit);
    SampleBody r;
    if (n < 1) return r;
    auto ok = [limit] (int L) { return L >= 1 && L <= limit && ((kHeaderSize + L - 1) % 7) != 0; };
    int seen = -1;
    for (int L : { n, n + 1, n - 1 })
        if (ok(L) && sizeClass(L) == sizeClass(n)) { seen = L; break; }
    if (seen < 0)
        for (int L : { n + 1, n - 1, n - 2, n + 2 })
            if (ok(L)) { seen = L; break; }
    if (seen < 0) return r;
    const int k = seen - 1;
    r.body.assign((size_t) k, 0);
    for (int i = 0; i < k && i < n; ++i) r.body[(size_t) i] = data[i];
    r.seen = seen;
    return r;
}

// luma_midi.js lumaSampleMessage (cmd 0x01 with bank and slot)
Bytes sampleWrite(uint8_t bank, int slot, const std::string& name, const Bytes& data, int* seenOut)
{
    const SampleBody b = sampleBody(data.data(), (int) data.size(), slot);
    Bytes p = header(cmdSampleBank);
    putName(p, name, 24);
    p[25] = bank;
    p[26] = (uint8_t) slot;
    p[27] = (uint8_t) (b.seen & 0xff);
    p[28] = (uint8_t) ((b.seen >> 8) & 0xff);
    p.insert(p.end(), b.body.begin(), b.body.end());
    if (seenOut) *seenOut = b.seen;
    return frame(p);
}

std::string headerName(const Bytes& payload, int from, int len)
{
    std::string s;
    for (int i = from; i < from + len && i < (int) payload.size(); ++i)
    {
        if (payload[(size_t) i] == 0) break;
        s.push_back((char) payload[(size_t) i]);
    }
    while (! s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    return s;
}

std::optional<SampleReply> parseSample(const Bytes& p)
{
    if (p.size() < (size_t) kHeaderSize) return std::nullopt;
    const uint8_t cmd = p[0] & ~cmdRequest;
    if (cmd != cmdSample && cmd != cmdSampleBank) return std::nullopt;
    SampleReply r;
    r.name = headerName(p, 1, 23);
    r.bank = p[25];
    r.slot = p[26];
    r.data.assign(p.begin() + kHeaderSize, p.end());
    return r;
}

std::optional<RamReply> parseRam(const Bytes& p)
{
    if (p.size() < (size_t) kHeaderSize || (p[0] & ~cmdRequest) != cmdRamBank) return std::nullopt;
    RamReply r;
    r.name = headerName(p, 1, 24);
    r.bank = p[25];
    r.ram.assign(p.begin() + kHeaderSize, p.end());
    return r;
}

std::optional<NameReply> parseName(const Bytes& p)
{
    if (p.size() < 27 || (p[0] & ~cmdRequest) != cmdUtil) return std::nullopt;
    NameReply r { (NameType) p[26], p[25], headerName(p, 1, 24) };
    return r;
}

std::optional<ParamReply> parseParam(const Bytes& p)
{
    if (p.size() < 3 || p[0] != cmdParam) return std::nullopt;
    return ParamReply { p[1], p[2] };
}

double firmwareNumber(const std::string& version)
{
    static const std::regex re("(\\d+)\\.(\\d+)");
    std::smatch m;
    if (! std::regex_search(version, m, re)) return 0;
    return std::atof((m[1].str() + "." + m[2].str()).c_str());
}

} // namespace luma
