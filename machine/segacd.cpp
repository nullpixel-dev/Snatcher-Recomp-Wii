// SPDX-License-Identifier: GPL-3.0-only
#include "segacd.h"

#include "../runtime/recomp_segacd.h"
#include "../third_party/ymfm_opn.h"

#include <algorithm>
#include <cstdarg>
#include <cstring>

namespace spelunk {
namespace {
inline uint16_t Get16(const uint8_t *p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
inline uint32_t Get32(const uint8_t *p) { return static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
inline void Put16(uint8_t *p, uint32_t v) { p[0] = static_cast<uint8_t>(v >> 8), p[1] = static_cast<uint8_t>(v); }
inline void Put32(uint8_t *p, uint32_t v) { Put16(p, v >> 16), Put16(p + 2, v); }
inline uint8_t Bcd(uint32_t v) { return static_cast<uint8_t>(v / 10 << 4 | v % 10); }
constexpr uint64_t kSubHz = 12500000, kMainHz = 7670454;
// Where the BIOS's stand-ins tell of a call: a word written there makes it, the word after gives its flags
constexpr uint32_t kMainCall = 0xA1F000, kSubCall = 0xFFF000;
enum { kCallVsync, kCallBuram, kCallCd, kCallVint, kCallRestart, kCallCart, kCallLost };
constexpr uint32_t kStatus = 0x5000; // (CDBSTAT's answer, in the program RAM the BIOS has)
} // namespace

// ---- the two CPUs' buses ----
struct SegaCd::MainBus final : M68KBus {
    explicit MainBus(SegaCd &b) : m(b) {}
    SegaCd &m;
    uint8_t rom[0x8000];
    uint8_t Read8(uint32_t a) override {
        a &= 0xFFFFFF;
        if (a >= 0xE00000) return m.mainRam[a & 0xFFFF];
        if (a - 0x200000 < 0x40000) { const uint8_t *p = m.WordAt(false, a); return p ? *p : 0; }
        if (a - 0xC00000 < 0x20) return static_cast<uint8_t>(m.VdpRead(a & 0x1E) >> (a & 1 ? 0 : 8));
        if (a < 0x20000) return a == 0x72 ? static_cast<uint8_t>(m.m_hintVector >> 8) : a == 0x73 ? static_cast<uint8_t>(m.m_hintVector) : rom[a & 0x7FFF];
        if (a < 0x40000) return m.prg[m.m_prgBank << 17 | (a & 0x1FFFF)];
        if (a - 0xA12000 < 0x40) return m.GateRead(false, a & 0x3F);
        if (a - 0xA10000 < 0x20) return m.IoRead(a & 0x1F);
        if (a == 0xA11100) return 0; // (the Z80's bus: always given)
        if (a - 0xA04000 < 4) { m.Sync(); return 0; } // (never busy)
        if (a == kMainCall + 3) return m.m_carry;
        return 0;
    }
    uint16_t Read16(uint32_t a) override {
        a &= 0xFFFFFF;
        if (a >= 0xE00000) return Get16(m.mainRam + (a & 0xFFFE));
        if (a - 0xC00000 < 0x20) return m.VdpRead(a & 0x1E);
        if (a - 0x200000 < 0x40000) { const uint8_t *p = m.WordAt(false, a); return p ? Get16(p) : 0; }
        return static_cast<uint16_t>(Read8(a) << 8 | Read8(a + 1));
    }
    uint16_t Fetch16(uint32_t a) override { return Read16(a); }
    bool IsMemory(uint32_t a) const override { a &= 0xFFFFFF; return a >= 0xE00000 || a < 0xA00000; }
    void Write8(uint32_t a, uint8_t v) override {
        a &= 0xFFFFFF;
        m.m_writes[0]++;
        if (a >= 0xE00000) { m.mainRam[a & 0xFFFF] = v; return; }
        if (a - 0x200000 < 0x40000) { if (uint8_t *p = m.WordAt(false, a)) *p = v; return; }
        if (a - 0xC00000 < 0x20) {
            if ((a & 0x1F) >= 0x10) { if (a & 1) m.PsgWrite(v); return; }
            return m.VdpWrite(a & 0x1E, static_cast<uint16_t>(v << 8 | v));
        }
        if (a - 0x20000 < 0x20000) { m.prg[m.m_prgBank << 17 | (a & 0x1FFFF)] = v; return; }
        if (a - 0xA12000 < 0x40) return m.GateWrite(false, a & 0x3F, v);
        if (a - 0xA04000 < 4) return Ym(a & 3, v);
        if (a - 0xA10000 < 0x20) {
            const unsigned r = a & 0x1F;
            if (r == 3 || r == 5 || r == 7) m.m_ioData[(r - 3) / 2] = v;
            if (r == 9 || r == 11 || r == 13) m.m_ioCtrl[(r - 9) / 2] = v;
        }
    }
    void Write16(uint32_t a, uint16_t v) override {
        a &= 0xFFFFFF;
        m.m_writes[0]++;
        if (a >= 0xE00000) { Put16(m.mainRam + (a & 0xFFFE), v); return; }
        if (a - 0xC00000 < 0x10) return m.VdpWrite(a & 0x1E, v);
        if (a - 0x200000 < 0x40000) { if (uint8_t *p = m.WordAt(false, a)) Put16(p, v); return; }
        if (a - kMainCall < 0x40) return m.Bios(false, (a - kMainCall) >> 2);
        Write8(a, static_cast<uint8_t>(v >> 8));
        Write8(a + 1, static_cast<uint8_t>(v));
    }
    void InterruptAck(unsigned level) override {
        if (level == 6) m.m_vint = false;
        else if (level == 4) m.m_hint = false;
        else if (level == 2) m.m_mainInt2 = m.m_ext = false;
        m.RefreshMain();
    }
    void Ym(unsigned port, uint8_t v);
};

struct SegaCd::SubBus final : M68KBus {
    explicit SubBus(SegaCd &b) : m(b) {}
    SegaCd &m;
    uint8_t Read8(uint32_t a) override {
        a &= 0xFFFFFF;
        if (a < 0x80000) return m.prg[a];
        if (a < 0xE0000) { const uint8_t *p = (a < 0xC0000) != m.m_oneM ? m.WordAt(true, a - (m.m_oneM ? 0xC0000 : 0x80000)) : nullptr; return p ? *p : 0; }
        if (a - 0xFF8000 < 0x200) return m.GateRead(true, a & 0x3F);
        if (a - 0xFF0000 < 0x4000) return m.PcmRead(a & 0x3FFF);
        if (a == kSubCall + 3) return m.m_carry;
        return 0;
    }
    uint16_t Read16(uint32_t a) override {
        a &= 0xFFFFFF;
        if (a < 0x80000) return Get16(m.prg + a);
        return static_cast<uint16_t>(Read8(a) << 8 | Read8(a + 1));
    }
    uint16_t Fetch16(uint32_t a) override { return Read16(a); }
    bool IsMemory(uint32_t a) const override { return (a & 0xFFFFFF) < 0xE0000; }
    void Write8(uint32_t a, uint8_t v) override {
        a &= 0xFFFFFF;
        m.m_writes[1]++;
        if (a < 0x80000) { if (a >= m.m_protect * 0x200u) m.prg[a] = v; return; }
        if (a < 0xE0000) { if ((a < 0xC0000) != m.m_oneM) if (uint8_t *p = m.WordAt(true, a - (m.m_oneM ? 0xC0000 : 0x80000))) *p = v; return; }
        if (a - 0xFF8000 < 0x200) return m.GateWrite(true, a & 0x3F, v);
        if (a - 0xFF0000 < 0x4000) return m.PcmWrite(a & 0x3FFF, v);
    }
    void Write16(uint32_t a, uint16_t v) override {
        a &= 0xFFFFFF;
        m.m_writes[1]++;
        if (a < 0x80000) { if (a >= m.m_protect * 0x200u) Put16(m.prg + a, v); return; }
        if (a - kSubCall < 0x40) return m.Bios(true, (a - kSubCall) >> 2);
        Write8(a, static_cast<uint8_t>(v >> 8));
        Write8(a + 1, static_cast<uint8_t>(v));
    }
    void InterruptAck(unsigned level) override { m.m_subPending &= ~(1u << level); m.RefreshSub(); }
};

void SegaCd::Say(const char *format, ...) {
    if (!log) return;
    char b[256];
    va_list v;
    va_start(v, format);
    vsnprintf(b, sizeof b, format, v);
    va_end(v);
    log(b);
}

// ---- the YM2612: a sample each 144 of the main CPU's cycles ----
struct SegaCd::Fm : ymfm::ymfm_interface {
    ymfm::ym2612 chip{*this};
    uint64_t next = 144;
    int last[2] = {}, before[2] = {};
    void Run(uint64_t to) {
        while (next <= to) {
            ymfm::ym2612::output_data s;
            chip.generate(&s);
            for (int i = 0; i < 2; i++) before[i] = last[i], last[i] = s.data[i];
            next += 144;
        }
    }
    int At(uint64_t at, int side) const { return before[side] + (last[side] - before[side]) * static_cast<int>(at + 144 - next) / 144; }
};
void SegaCd::MainBus::Ym(unsigned port, uint8_t v) {
    m.Sync();
    m.m_fm->chip.write(port, v);
}

static void KeepMachine(SegaCd *m);
SegaCd::SegaCd(CdSource &disc) : m_disc(disc) {
    mainBus = std::make_unique<MainBus>(*this);
    subBus = std::make_unique<SubBus>(*this);
    main = std::make_unique<M68K>(*mainBus);
    sub = std::make_unique<M68K>(*subBus);
    // (their own memory, for the translated code: the rest goes by the buses)
    main->ram = mainRam, main->ramBase = 0xFF0000, main->ramSize = 0x10000;
    sub->ram = prg, sub->ramBase = 0, sub->ramSize = 0x80000;
    sub->rom = prg, sub->romSize = 0x80000;
    KeepMachine(this);
    m_fm = std::make_unique<Fm>();
}
SegaCd::~SegaCd() = default;

bool SegaCd::Reset(std::string *problem) {
    std::vector<uint8_t> boot(0x8000);
    for (uint32_t i = 0; i < 16; i++)
        if (!m_disc.ReadData(i, &boot[i * 2048])) { if (problem) *problem = "the disc's first sectors cannot be read"; return false; }
    if (std::memcmp(boot.data(), "SEGADISCSYSTEM", 14)) { if (problem) *problem = "not a Sega CD disc"; return false; }
    if (std::memcmp(&boot[0x180], "GM T-95035", 10)) { if (problem) *problem = "a Sega CD disc, but not Snatcher's US one"; return false; }
    std::memset(mainRam, 0, sizeof mainRam); std::memset(prg, 0, sizeof prg); std::memset(word, 0, sizeof word);
    std::memset(vram, 0, sizeof vram); std::memset(cram, 0, sizeof cram); std::memset(vsram, 0, sizeof vsram); std::memset(reg, 0, sizeof reg);
    std::memset(tileDirty, 0xFF, sizeof tileDirty); std::memset(picture, 0, sizeof picture); std::memset(lines, 0, sizeof lines);
    reg[15] = 2;
    m_first = m_fill = m_vint = m_vintArmed = m_hint = m_ext = m_vblank = m_odd = false;
    m_code = 0, m_addr = 0, m_hcount = 0, m_latched = 0, m_gunReads = 0, m_paletteChanged = m_vramChanged = true;
    std::memset(m_cmd, 0, sizeof m_cmd); std::memset(m_stat, 0, sizeof m_stat);
    m_mainFlag = m_subFlag = m_protect = m_timer = 0;
    m_ien2 = m_oneM = m_subOwns = m_wait = m_mainInt2 = m_edt = m_dsr = false, m_subRun = true;
    m_prgBank = m_dest = 0, m_dma = 0, m_hintVector = 0xFD0C, m_intMask = 4, m_subPending = 0, m_timerCount = 0, m_watch = m_tick = 0;
    m_reading = m_have = m_playing = m_paused = m_loop = false, m_lba = m_left = m_lastLba = 0, m_readyAt = 0, m_track = 0, m_cdLba = m_cdEnd = 0, m_cdAt = 588;
    std::memset(m_voice, 0, sizeof m_voice); std::memset(m_wave, 0, sizeof m_wave);
    m_pcmOff = 0xFF, m_pcmBank = m_pcmSel = 0, m_pcmOn = false;
    m_psg = {}; m_psg.noise = 0x8000; for (auto &v : m_psg.volume) v = 15;
    m_fm = std::make_unique<Fm>(); m_fm->chip.reset();
    m_made = m_pcmMade = 0, m_cdFrac = 0, m_nextFrac = kMainHz % kRate, m_nextAt = kMainHz / kRate, m_pcmFrac = 384 * kMainLine % kSubLine, m_nextPcm = 384 * kMainLine / kSubLine;
    std::memcpy(mainRam, &boot[0x200], 0x6600);
    std::memcpy(prg + 0x6000, &boot[0x6800], 0x1800);
    BuildBios();
    main->Reset(true), sub->Reset(true);
    main->cycles = sub->cycles = 0;
    main->a[7] = 0xFFFFFD00, main->pc = 0xFF0000, main->SetSR(0x2700);
    frames = 0, reads = 0, stopped = false, why.clear();
    return true;
}

// ---- in place of the BIOS ----
// Each entry the game calls: move.w d0,(call) / move.w (call + 2, its carry),ccr / rts
void SegaCd::BuildBios() {
    uint8_t *r = mainBus->rom;
    std::memset(r, 0, sizeof mainBus->rom);
    auto entry = [](uint8_t *at, uint32_t base, unsigned call) {
        Put16(at, 0x33C0), Put32(at + 2, base + call * 4);
        Put16(at + 6, 0x44F9), Put32(at + 8, base + 2);
        Put16(at + 12, 0x4E75);
    };
    auto jump = [](uint8_t *at, uint32_t to) { Put16(at, 0x4EF9), Put32(at + 2, to); };
    Put32(r, 0xFFFFFD00), Put32(r + 4, 0x200);
    for (unsigned v = 2; v < 64; v++) Put32(r + 4 * v, 0x200); // (no exception is meant to happen)
    entry(r + 0x200, kMainCall, kCallLost);
    Put32(r + 0x68, 0xFFFFFD12), Put32(r + 0x70, 0xFFFFFD0C), Put32(r + 0x78, 0xFFFFFD06); // (levels 2, 4 and 6: by the RAM)
    Put16(r + 0x9A4, 0x4E73);
    for (uint32_t s = 0xFD06; s < 0xFD7E; s += 6) jump(mainRam + s, 0x9A4);
    Put16(r + 0x364, 0x4E75);                // (the licence's screen: not shown)
    // ($368: A1 the handler of the vertical interrupt. Two bytes of room before $36C: go elsewhere)
    Put16(r + 0x368, 0x6000), Put16(r + 0x36A, 0x400 - 0x36A);
    entry(r + 0x400, kMainCall, kCallVint);
    entry(r + 0x28C, kMainCall, kCallRestart);
    entry(r + 0x420, kMainCall, kCallCart);
    jump(mainRam + 0xFDAE, 0x420);           // (the RAM cartridge: none)
    jump(mainRam + 0xFDA8, 0x9A4);
    Put32(prg, 0x5F00), Put32(prg + 4, 0x200);
    for (unsigned v = 2; v < 64; v++) Put32(prg + 4 * v, 0x1C0);
    entry(prg + 0x1C0, kSubCall, kCallLost);
    Put16(prg + 0x190, 0x4E73);
    for (unsigned l = 1; l < 8; l++) Put32(prg + 0x60 + 4 * l, 0x5F70 + 6 * l), jump(prg + 0x5F70 + 6 * l, 0x190);
    // level 2: the game's own handler, all registers kept
    static const uint8_t two[] = {0x48, 0xE7, 0xFF, 0xFE, 0x4E, 0xB9, 0, 0, 0x60, 0xBE, 0x4C, 0xDF, 0x7F, 0xFF, 0x4E, 0x73};
    std::memcpy(prg + 0x180, two, sizeof two);
    std::memset(prg + 0x190, 0, 0), Put16(prg + 0x1B0, 0x4E73);
    Put32(prg + 0x5F7E, 0x180);
    for (unsigned l = 1; l < 8; l++) if (l != 2) Put32(prg + 0x5F72 + 6 * l, 0x1B0);
    static const uint8_t boot[] = {0x4E, 0xB9, 0, 0, 0x60, 0x2E, 0x46, 0xFC, 0x20, 0, 0x4E, 0xB9, 0, 0, 0x60, 0xA8, 0x60, 0xF8};
    std::memcpy(prg + 0x200, boot, sizeof boot);
    // ($5F10, $5F16, $5F1C and $5F22, six bytes each: jumps)
    static const unsigned calls[4] = {kCallVsync, kCallBuram, kCallLost, kCallCd};
    for (unsigned i = 0; i < 4; i++) entry(prg + 0x220 + 16 * i, kSubCall, calls[i]), jump(prg + 0x5F10 + 6 * i, 0x220 + 16 * i);
    // (the first: wait until the blank has come)
    static const uint8_t wait[] = {0x33, 0xC0, 0, 0xFF, 0xF0, 0, 0x4A, 0x39, 0, 0xFF, 0xF0, 7, 0x66, 0xF8, 0x4E, 0x75};
    std::memcpy(prg + 0x220, wait, sizeof wait);
}
void SegaCd::Bios(bool bySub, unsigned call) {
    M68K &c = bySub ? *sub : *main;
    m_carry = false;
    switch (call) {
    case kCallVsync: m_wait = true; break;
    case kCallBuram: Buram(); break;
    case kCallCd: CdBios(); break;
    case kCallVint: Put32(mainRam + 0xFD08, c.a[1]); break;
    case kCallCart: { // (INIT: none there; the rest: failed)
        const bool init = (c.d[0] & 0xFFFF) == 0;
        c.d[0] = c.d[1] = init ? 0 : 0xFFFF;
        m_carry = true;
        break;
    }
    default: {
        const uint32_t s = c.a[7];
        char b[160];
        snprintf(b, sizeof b, call == kCallRestart ? "the game went back to the BIOS (frame %llu)" : "the %3$s CPU was lost at %2$06X (frame %1$llu)", static_cast<unsigned long long>(frames), (c.bus.Read16(s + 2) << 16 | c.bus.Read16(s + 4)) & 0xFFFFFF, bySub ? "sub" : "main");
        why = b;
        stopped = true;
    }
    }
}

bool SegaCd::Sector() {
    if (m_have) return true;
    if (!m_reading || !m_left || sub->cycles < m_readyAt || !m_disc.Ready(m_lba, false)) return false;
    if (!m_disc.ReadData(m_lba, m_sector)) std::memset(m_sector, 0, sizeof m_sector), Say("sector %u could not be read", m_lba);
    const uint32_t t = m_lba + 150;
    m_header[0] = Bcd(t / 4500), m_header[1] = Bcd(t / 75 % 60), m_header[2] = Bcd(t % 75), m_header[3] = 1;
    return m_have = true;
}
void SegaCd::Transfer() {
    const uint32_t to = static_cast<uint32_t>(m_dma) << 3;
    if (m_dest == 5) for (uint32_t i = 0; i < 2048; i++) prg[(to + i) & 0x7FFFF] = m_sector[i];
    else if (m_dest == 7) { for (uint32_t i = 0; i < 2048; i++) if (uint8_t *p = WordAt(true, to + i)) *p = m_sector[i]; }
    else if (m_dest == 4) { Sync(); for (uint32_t i = 0; i < 2048; i++) m_wave[m_pcmBank << 12 | ((to + i) & 0xFFF)] = m_sector[i]; }
    m_dma = static_cast<uint16_t>(m_dma + 256);
}
void SegaCd::CdBios() {
    M68K &c = *sub;
    const uint32_t a0 = c.a[0] & 0x7FFFF, a1 = c.a[1];
    const unsigned call = c.d[0] & 0xFFFF;
    switch (call) {
    case 0x02: Sync(); m_playing = m_paused = false; break;
    case 0x03: Sync(); m_paused = m_playing; break;
    case 0x04: Sync(); m_paused = false; break;
    case 0x08: case 0x09: case 0x10: case 0x80: case 0x84: break;
    case 0x11: case 0x12: case 0x13: {
        Sync();
        const unsigned t = Get16(prg + a0);
        m_playing = t >= 1 && t <= m_disc.tracks.size() && m_disc.tracks[t - 1].audio;
        m_paused = false;
        Say("music: track %u%s", t, m_playing ? "" : " (none)");
        if (!m_playing) break;
        m_track = static_cast<int>(t), m_loop = call == 0x13, m_cdLba = m_disc.tracks[t - 1].start, m_cdEnd = m_disc.tracks[t - 1].end, m_cdAt = 588;
        m_disc.Seek(m_cdLba, true);
        break;
    }
    case 0x20: {
        m_lba = Get32(prg + a0), m_left = Get32(prg + a0 + 4);
        const double each = static_cast<double>(kSubHz) / 75 / cdSpeed;
        m_readyAt = sub->cycles + static_cast<uint64_t>(each + (m_lba == m_lastLba + 1 ? 0 : 0.3 * static_cast<double>(kSubHz) / cdSpeed));
        m_reading = true, m_have = m_edt = m_dsr = false;
        m_disc.Seek(m_lba, false);
        reads++;
        break;
    }
    case 0x81: {
        uint8_t *s = prg + kStatus;
        std::memset(s, 0, 32);
        Put16(s, m_playing && !m_paused ? 0x0100 : 0x0500);
        std::memset(s + 8, 0xFF, 8);
        if (m_playing) {
            const uint32_t now = m_cdLba ? m_cdLba - 1 : 0, all = now + 150, in = now < m_disc.tracks[m_track - 1].start ? 0 : now - m_disc.tracks[m_track - 1].start;
            Put32(s + 8, static_cast<uint32_t>(Bcd(all / 4500)) << 24 | Bcd(all / 75 % 60) << 16 | Bcd(all % 75) << 8);
            Put32(s + 12, static_cast<uint32_t>(Bcd(in / 4500)) << 24 | Bcd(in / 75 % 60) << 16 | Bcd(in % 75) << 8);
        }
        c.a[0] = kStatus;
        break;
    }
    case 0x89: m_reading = m_have = m_edt = m_dsr = false; break;
    case 0x8A: m_carry = !Sector(); break;
    case 0x8B:
        if (!Sector()) { m_carry = true; break; }
        c.d[0] = Get32(m_header);
        if (m_dest == 2 || m_dest == 3) m_dsr = true;
        else Transfer(), m_edt = true;
        break;
    case 0x8C:
        if (!m_have) { m_carry = true; break; }
        for (uint32_t i = 0; i < 2048; i += 2) c.bus.Write16(c.a[0] + i, Get16(m_sector + i));
        for (uint32_t i = 0; i < 4; i++) c.bus.Write8(a1 + i, m_header[i]);
        c.a[0] += 2048, c.a[1] += 4, m_edt = true;
        break;
    case 0x8D:
        if (m_have) {
            m_have = false, m_lastLba = m_lba++;
            m_readyAt = sub->cycles + static_cast<uint64_t>(static_cast<double>(kSubHz) / 75 / cdSpeed);
            if (m_left && --m_left == 0) m_reading = false;
        }
        m_edt = m_dsr = false;
        break;
    default: Say("BIOS call %02X is not made here (frame %u)", call, static_cast<unsigned>(frames)); m_carry = true;
    }
}

// The backup RAM as files: 125 blocks of 64 bytes, as an empty one has free
int SegaCd::FindFile(uint32_t name) {
    for (size_t i = 0; i < m_files.size(); i++) {
        int k = 0;
        while (k < 11 && m_files[i].name[k] == sub->bus.Read8(name + static_cast<uint32_t>(k))) k++;
        if (k == 11) return static_cast<int>(i);
    }
    return -1;
}
int SegaCd::FreeBlocks() const {
    int n = 125;
    for (const File &f : m_files) n -= f.blocks + 1; // (and its place in the directory)
    return n < 0 ? 0 : n;
}
void SegaCd::KeepFiles() {
    saved.assign({'S', 'N', 'A', 'T', static_cast<uint8_t>(m_files.size())});
    for (const File &f : m_files) {
        saved.insert(saved.end(), f.name, f.name + 11);
        saved.push_back(f.flag), saved.push_back(static_cast<uint8_t>(f.blocks >> 8)), saved.push_back(static_cast<uint8_t>(f.blocks));
        saved.insert(saved.end(), f.data.begin(), f.data.end());
    }
    savedChanged = true;
}
void SegaCd::LoadSaved(const uint8_t *d, size_t size) {
    m_files.clear();
    if (size < 5 || std::memcmp(d, "SNAT", 4)) return;
    size_t at = 5;
    for (int i = 0; i < d[4] && at + 14 <= size; i++) {
        File f;
        std::memcpy(f.name, d + at, 11), f.flag = d[at + 11], f.blocks = Get16(d + at + 12);
        at += 14;
        const size_t n = f.blocks * size_t{f.flag ? 32u : 64u};
        if (at + n > size) break;
        f.data.assign(d + at, d + at + n), at += n;
        m_files.push_back(std::move(f));
    }
}
void SegaCd::Buram() {
    M68K &c = *sub;
    M68KBus &b = c.bus;
    const uint32_t a0 = c.a[0], a1 = c.a[1];
    const unsigned call = c.d[0] & 0xFFFF;
    auto entry = [&](uint32_t at, const File &f) {
        for (uint32_t k = 0; k < 11; k++) b.Write8(at + k, f.name[k]);
        b.Write8(at + 11, f.flag), b.Write8(at + 12, static_cast<uint8_t>(f.blocks >> 8)), b.Write8(at + 13, static_cast<uint8_t>(f.blocks));
    };
    const int i = call >= 2 && call <= 8 && call != 6 && call != 7 ? FindFile(a0) : -1;
    switch (call) {
    case 0: for (uint32_t k = 0; k < 12; k++) b.Write8(a1 + k, static_cast<uint8_t>("SEGA_CD_ROM"[k])); c.d[0] = 2, c.d[1] = 0; break; // (8 KB, there and formatted)
    case 1: c.d[0] = static_cast<uint32_t>(FreeBlocks()), c.d[1] = static_cast<uint32_t>(m_files.size()); break;
    case 2: if (i < 0) { m_carry = true; break; } c.d[0] = m_files[i].blocks, c.d[1] = m_files[i].flag; break;
    case 3:
        if (i < 0) { m_carry = true; break; }
        for (size_t k = 0; k < m_files[i].data.size(); k++) b.Write8(a1 + static_cast<uint32_t>(k), m_files[i].data[k]);
        c.d[0] = m_files[i].blocks, c.d[1] = m_files[i].flag;
        break;
    case 4: {
        File f;
        for (uint32_t k = 0; k < 11; k++) f.name[k] = b.Read8(a0 + k);
        f.flag = b.Read8(a0 + 11), f.blocks = static_cast<uint16_t>(b.Read8(a0 + 12) << 8 | b.Read8(a0 + 13));
        f.data.resize(f.blocks * size_t{f.flag ? 32u : 64u}); // (protected ones take twice their size)
        for (size_t k = 0; k < f.data.size(); k++) f.data[k] = b.Read8(a1 + static_cast<uint32_t>(k));
        const std::vector<File> before = m_files;
        if (i >= 0) m_files.erase(m_files.begin() + i);
        if (f.blocks > FreeBlocks()) { m_files = before, m_carry = true; break; }
        m_files.push_back(std::move(f));
        KeepFiles();
        break;
    }
    case 5: if (i < 0) { m_carry = true; break; } m_files.erase(m_files.begin() + i); KeepFiles(); break;
    case 6: m_files.clear(); KeepFiles(); break;
    case 7: {
        uint32_t n = 0;
        for (size_t k = c.d[1] >> 16; k < m_files.size(); k++, n++) {
            if (n == (c.d[1] & 0xFFFF)) { m_carry = true; break; }
            entry(a1 + n * 16, m_files[k]);
        }
        c.d[0] = n;
        break;
    }
    case 8: {
        bool same = i >= 0;
        for (size_t k = 0; same && k < m_files[i].data.size(); k++) same = m_files[i].data[k] == b.Read8(a1 + static_cast<uint32_t>(k));
        m_carry = !same;
        break;
    }
    default: m_carry = true;
    }
}

// ---- the gate array between the CPUs ----
uint8_t SegaCd::GateRead(bool bySub, unsigned r) {
    if (r - 0x10 < 0x10) return m_cmd[r - 0x10];
    if (r - 0x20 < 0x10) return m_stat[r - 0x20];
    switch (r) {
    case 0: return bySub ? 0 : m_ien2 << 7;
    case 1: return bySub ? 1 : m_subRun;
    case 2: return m_protect;
    case 3: return static_cast<uint8_t>(m_oneM << 2 | m_subOwns << 1 | !m_subOwns | (bySub ? 0 : m_prgBank << 6));
    case 4: return static_cast<uint8_t>(m_dest | m_dsr << 6 | m_edt << 7);
    case 6: return bySub ? 0 : static_cast<uint8_t>(m_hintVector >> 8);
    case 7: return bySub ? 0 : static_cast<uint8_t>(m_hintVector);
    case 7 + 0x40: return 0;
    case 0xA: return static_cast<uint8_t>(m_dma >> 8);
    case 0xB: return static_cast<uint8_t>(m_dma);
    case 0xC: return static_cast<uint8_t>(m_watch >> 8);
    case 0xD: return static_cast<uint8_t>(m_watch);
    case 0xE: return m_mainFlag;
    case 0xF: return m_subFlag;
    case 0x31: return m_timer;
    case 0x32: return static_cast<uint8_t>(m_intMask >> 8);
    case 0x33: return static_cast<uint8_t>(m_intMask);
    default: return 0;
    }
}
void SegaCd::GateWrite(bool bySub, unsigned r, uint8_t v) {
    if (!bySub) {
        if (r - 0x10 < 0x10) { m_cmd[r - 0x10] = v; return; }
        switch (r) {
        case 0: m_ien2 = v & 0x80; if (v & 1) m_subPending |= 4, RefreshSub(); RefreshMain(); break;
        case 1: m_subRun = v & 1; break;
        case 2: m_protect = v; break;
        case 3: m_prgBank = v >> 6; if (v & 2) m_subOwns = true; break;
        case 6: m_hintVector = static_cast<uint16_t>((m_hintVector & 0xFF) | v << 8); break;
        case 7: m_hintVector = static_cast<uint16_t>((m_hintVector & 0xFF00) | v); break;
        case 0xE: m_mainFlag = v; break;
        default: break;
        }
        return;
    }
    if (r - 0x20 < 0x10) { m_stat[r - 0x20] = v; return; }
    switch (r) {
    case 0: if (v & 1) m_mainInt2 = true, RefreshMain(); break;
    case 3:
        if ((v & 4) && !m_oneM) Say("word RAM in halves");
        m_oneM = v & 4;
        if (v & 1) m_subOwns = false;
        break;
    case 4: m_dest = v & 7; break;
    case 0xA: m_dma = static_cast<uint16_t>((m_dma & 0xFF) | v << 8); break;
    case 0xB: m_dma = static_cast<uint16_t>((m_dma & 0xFF00) | v); break;
    case 0xC: case 0xD: m_watch = 0; break;
    case 0xF: m_subFlag = v; break;
    case 0x31: m_timer = v, m_timerCount = v; break;
    case 0x32: m_intMask = static_cast<uint16_t>((m_intMask & 0xFF) | v << 8); break;
    case 0x33: m_intMask = static_cast<uint16_t>((m_intMask & 0xFF00) | v), RefreshSub(); break;
    default: break;
    }
}
void SegaCd::SubTime(unsigned cycles) {
    for (m_tick += cycles; m_tick >= 384; m_tick -= 384) {
        m_watch = (m_watch + 1) & 0xFFF;
        if (m_timer && --m_timerCount <= 0) m_timerCount = m_timer, m_subPending |= 8, RefreshSub();
    }
}
void SegaCd::RefreshMain() {
    main->SetInterruptLevel(m_vint && (reg[1] & 0x20) ? 6 : m_hint && (reg[0] & 0x10) ? 4 : (m_ext && (reg[11] & 8)) || (m_mainInt2 && m_ien2) ? 2 : 0);
}
void SegaCd::RefreshSub() {
    unsigned l = 6;
    while (l && !(m_subPending & m_intMask & (1u << l))) l--;
    sub->SetInterruptLevel(static_cast<uint8_t>(l));
}

uint8_t SegaCd::IoRead(unsigned r) const {
    switch (r) {
    case 1: return 0x81; // (overseas, 60 Hz, a CD unit)
    case 5:
        if (gun) { // (the Justifier: its number while TH is high, else its trigger and START)
            const bool high = m_ioData[1] & 0x40;
            const uint8_t low = high ? 0 : static_cast<uint8_t>(3 & ~(gunTrigger | gunStart << 1));
            return static_cast<uint8_t>(low | (m_ioData[1] & m_ioCtrl[1] & 0x70) | (m_ioCtrl[1] & 0x40 ? 0 : 0x40));
        }
        [[fallthrough]];
    case 3: {
        const int p = r == 5;
        const uint8_t up = static_cast<uint8_t>(~(p ? 0 : pad)), d = m_ioData[p];
        const uint8_t v = d & 0x40 ? static_cast<uint8_t>(0x40 | (up & 0x3F)) : static_cast<uint8_t>((up & 3) | (up & 0xC0) >> 2);
        return static_cast<uint8_t>((v & ~m_ioCtrl[p]) | (d & m_ioCtrl[p]));
    }
    case 7: return m_ioData[2];
    case 9: return m_ioCtrl[0];
    case 11: return m_ioCtrl[1];
    case 13: return m_ioCtrl[2];
    default: return 0;
    }
}

// ---- the video ----
uint16_t SegaCd::VdpRead(unsigned r) {
    if (r >= 8) {
        if (m_gunReads && mainBus->sideRun) return m_latched;
        if (m_gunReads) { m_gunReads--; return m_latched; } // (where the gun saw the beam: the game asks twice)
        const unsigned v = m_line > 0xEA ? m_line - 6u : static_cast<unsigned>(m_line);
        unsigned h = static_cast<unsigned>(std::min<uint64_t>(main->cycles - m_lineStart, kMainLine - 1)) * 0xB6 / kMainLine;
        if (h > 0x93) h += 0x56;
        return static_cast<uint16_t>((v & 0xFF) << 8 | (h & 0xFF));
    }
    if (mainBus->sideRun && r < 4) { mainBus->sideReadUnsure = true; return 0; }
    if (!mainBus->sideRun) m_first = false;
    if (r >= 4) return static_cast<uint16_t>(0x200 | m_vint << 7 | m_odd << 4 | (m_vblank || !(reg[1] & 0x40)) << 3);
    const uint16_t a = m_addr & 0xFFFE;
    m_addr = static_cast<uint16_t>(m_addr + reg[15]);
    switch (m_code & 15) {
    case 0: return Get16(vram + a);
    case 4: return vsram[a >> 1 & 63];
    case 8: return cram[a >> 1 & 63];
    default: return 0;
    }
}
void SegaCd::VdpPut(uint16_t v) {
    switch (m_code & 15) {
    case 1:
        if (m_addr & 1) v = static_cast<uint16_t>(v << 8 | v >> 8);
        VramByte(m_addr & 0xFFFE, static_cast<uint8_t>(v >> 8)), VramByte(m_addr | 1, static_cast<uint8_t>(v));
        break;
    case 3: { uint16_t &c = cram[m_addr >> 1 & 63]; v &= 0xEEE; if (c != v) c = v, m_paletteChanged = true; break; }
    case 5: vsram[m_addr >> 1 & 63] = v & 0x7FF; break;
    default: break;
    }
    m_addr = static_cast<uint16_t>(m_addr + reg[15]);
}
void SegaCd::VdpWrite(unsigned r, uint16_t v) {
    if (r >= 8) return;
    if (r < 4) {
        m_first = false;
        if (m_fill) {
            m_fill = false;
            uint32_t n = reg[19] | reg[20] << 8;
            if (!n) n = 0x10000;
            VdpPut(v);
            for (; n; n--) VramByte(m_addr ^ 1, static_cast<uint8_t>(v >> 8)), m_addr = static_cast<uint16_t>(m_addr + reg[15]);
            reg[19] = reg[20] = 0;
            return;
        }
        return VdpPut(v);
    }
    if (m_first) {
        m_first = false;
        m_code = static_cast<uint8_t>((m_code & 3) | (v >> 2 & 0x3C));
        m_addr = static_cast<uint16_t>((m_firstWord & 0x3FFF) | (v & 3) << 14);
        if ((m_code & 0x20) && (reg[1] & 0x10)) VdpDma();
    } else if ((v & 0xE000) == 0x8000) {
        reg[v >> 8 & 31] = static_cast<uint8_t>(v);
        RefreshMain();
    } else {
        m_firstWord = v, m_first = true;
        m_code = static_cast<uint8_t>(v >> 14);
        m_addr = static_cast<uint16_t>((m_addr & 0xC000) | (v & 0x3FFF));
    }
}
void SegaCd::VdpDma() {
    uint32_t n = reg[19] | reg[20] << 8;
    if (!n) n = 0x10000;
    if ((reg[23] & 0xC0) == 0x80) { m_fill = true; return; }
    if ((reg[23] & 0xC0) == 0xC0) {
        uint16_t from = static_cast<uint16_t>(reg[21] | reg[22] << 8);
        for (; n; n--) VramByte(m_addr, vram[from++]), m_addr = static_cast<uint16_t>(m_addr + reg[15]);
        reg[21] = static_cast<uint8_t>(from), reg[22] = static_cast<uint8_t>(from >> 8), reg[19] = reg[20] = 0;
        return;
    }
    uint32_t a = static_cast<uint32_t>(reg[21] | reg[22] << 8 | (reg[23] & 0x7F) << 16) << 1;
    // (from the word RAM the words come one late: the game puts the first right itself)
    const bool late = a - 0x200000 < 0x40000;
    uint16_t held = 0;
    const uint32_t count = n;
    for (; n; n--) {
        uint16_t w = mainBus->Read16(a);
        if (late) std::swap(w, held);
        VdpPut(w);
        a = (a & 0xFE0000) | ((a + 2) & 0x1FFFF);
    }
    // the CPU waits meanwhile: 18 words a line in the picture (16 at 256 across), 205 (167) in the blank
    const bool wide = Width() == 320, shown = (reg[1] & 0x40) && m_line < kHeight;
    { const uint64_t held = static_cast<uint64_t>(count) * kMainLine / (shown ? (wide ? 18 : 16) : (wide ? 205 : 167)); main->cycles += held, main->boardHeld += held; }
    reg[21] = static_cast<uint8_t>(a >> 1), reg[22] = static_cast<uint8_t>(a >> 9), reg[19] = reg[20] = 0;
}
void SegaCd::BeginLine(int y) {
    m_line = y;
    if (y == 0) m_hcount = reg[10], m_vblank = false, m_odd = !m_odd;
    if (y < kHeight) {
        if (m_hcount-- == 0) m_hint = true, m_hcount = reg[10];
    } else if (y == kHeight) m_vblank = m_vintArmed = true;
    RefreshMain();
}

void SegaCd::DrawLine(int y, uint8_t *to) {
    const int w = Width(), cells = w / 8;
    const uint8_t back = reg[7] & 63;
    if (!(reg[1] & 0x40)) { std::memset(to, back, static_cast<size_t>(w)); return; }
    static const int sizes[4] = {32, 64, 32, 128};
    const int pw = sizes[reg[16] & 3], ph = sizes[reg[16] >> 4 & 3];
    uint8_t layer[3][320 + 32]; // (B, A, the sprites: 0x40 set for the ones in front)
    std::memset(layer, 0, sizeof layer);
    auto cell = [&](uint8_t *at, uint16_t name, int row) {
        const uint8_t *p = vram + ((name & 0x7FF) * 32 + (name & 0x1000 ? 7 - row : row) * 4);
        const uint8_t top = static_cast<uint8_t>((name >> 9 & 0x30) | (name >> 9 & 0x40));
        for (int x = 0; x < 8; x++) {
            const int k = name & 0x800 ? 7 - x : x;
            const uint8_t c = k & 1 ? p[k >> 1] & 15 : p[k >> 1] >> 4;
            at[x] = c ? top | c : 0;
        }
    };
    const int wh = (reg[17] & 31) * 16, wv = (reg[18] & 31) * 8;
    const bool wDown = reg[18] & 0x80 ? y >= wv : y < wv, wRight = reg[17] & 0x80;
    for (int a = 0; a < 2; a++) {
        const uint32_t names = a ? (reg[2] & 0x38u) << 10 : (reg[4] & 7u) << 13;
        const uint32_t hs = ((reg[13] & 63u) << 10) + (a ? 0 : 2) + ((reg[11] & 3) == 2 ? (y & ~7) * 4 : (reg[11] & 3) == 3 ? y * 4 : 0);
        const int scroll = Get16(vram + (hs & 0xFFFE)) & 0x3FF;
        for (int x = 0; x < w; x++) {
            const bool window = a && (wDown || (wRight ? x >= wh : x < wh));
            uint8_t eight[8];
            int px, py, wide; uint32_t base;
            if (window) px = x, py = y, wide = cells > 32 ? 64 : 32, base = (reg[3] & (cells > 32 ? 0x3Cu : 0x3Eu)) << 10;
            else {
                const int v = vsram[(reg[11] & 4 ? (x >> 4) * 2 : 0) + !a] & 0x3FF;
                px = (x - scroll) & (pw * 8 - 1), py = (y + v) & (ph * 8 - 1), wide = pw, base = names;
            }
            cell(eight, Get16(vram + ((base + static_cast<uint32_t>((py >> 3) * wide + (px >> 3)) * 2) & 0xFFFE)), py & 7);
            layer[a][x] = eight[px & 7];
        }
    }
    const uint32_t list = (reg[5] & (w == 320 ? 0x7Eu : 0x7Fu)) << 9;
    const int most = w == 320 ? 80 : 64;
    int left = w == 320 ? 20 : 16, pixels = w;
    bool any = false;
    for (int i = 0, n = 0; n < most; n++) {
        const uint8_t *s = vram + ((list + static_cast<uint32_t>(i) * 8) & 0xFFF8);
        const int sy = (Get16(s) & 0x3FF) - 128, size = s[2], high = ((size & 3) + 1) * 8, wide = (size >> 2 & 3) + 1;
        if (y >= sy && y < sy + high) {
            if (!left--) break;
            const int sx = (Get16(s + 6) & 0x1FF) - 128;
            if (sx == -128 && any) break;
            any = true;
            const uint16_t name = Get16(s + 4);
            const int row = name & 0x1000 ? high - 1 - (y - sy) : y - sy;
            for (int c = 0; c < wide && pixels > 0; c++, pixels -= 8) {
                uint8_t eight[8];
                const int col = name & 0x800 ? wide - 1 - c : c;
                cell(eight, static_cast<uint16_t>((name & 0xE800) | ((name + col * (high / 8) + (row >> 3)) & 0x7FF)), row & 7);
                for (int x = 0; x < 8 && x < pixels; x++) {
                    const int at = sx + c * 8 + x;
                    if (at >= 0 && at < w && eight[x] && !layer[2][at]) layer[2][at] = eight[x];
                }
            }
            if (pixels <= 0) break;
        }
        i = s[3] & 0x7F;
        if (!i) break;
    }
    const bool shades = reg[12] & 8;
    for (int x = 0; x < w; x++) {
        uint8_t c = back;
        bool dark = shades, lit = false;
        for (int front = 0; front < 2; front++)
            for (int l = 0; l < 3; l++) {
                const uint8_t p = layer[l][x];
                if (!(p & 15) || (p >> 6 & 1) != front) continue;
                if (shades && l == 2 && (p & 0x3F) >= 0x3E) {
                    if (p & 1) dark = true, lit = false; else if (dark) dark = false; else lit = true;
                    continue;
                }
                c = p & 63, dark = shades && !front, lit = false;
            }
        to[x] = static_cast<uint8_t>(c | dark << 6 | lit << 7);
    }
}

// ---- the sound ----
uint8_t SegaCd::PcmRead(uint32_t a) {
    if (a & 0x2000) return m_wave[m_pcmBank << 12 | (a >> 1 & 0xFFF)];
    if ((a >> 1 & 0x1F) < 0x10) return 0xFF;
    Sync();
    const Voice &v = m_voice[a >> 2 & 7];
    return static_cast<uint8_t>(a & 2 ? v.at >> 19 : v.at >> 11);
}
void SegaCd::PcmWrite(uint32_t a, uint8_t v) {
    if (a & 0x2000) { Sync(); m_wave[m_pcmBank << 12 | (a >> 1 & 0xFFF)] = v; return; }
    if (!(a & 1)) return;
    Sync();
    Voice &c = m_voice[m_pcmSel];
    switch (a >> 1 & 0x1F) {
    case 0: c.env = v; break;
    case 1: c.pan = v; break;
    case 2: c.step = static_cast<uint16_t>((c.step & 0xFF00) | v); break;
    case 3: c.step = static_cast<uint16_t>((c.step & 0xFF) | v << 8); break;
    case 4: c.loop = static_cast<uint16_t>((c.loop & 0xFF00) | v); break;
    case 5: c.loop = static_cast<uint16_t>((c.loop & 0xFF) | v << 8); break;
    case 6: c.start = v; break;
    case 7: m_pcmOn = v & 0x80; if (v & 0x40) m_pcmSel = v & 7; else m_pcmBank = v & 15; break;
    case 8:
        for (int i = 0; i < 8; i++) if ((m_pcmOff & ~v) >> i & 1) m_voice[i].at = static_cast<uint32_t>(m_voice[i].start) << 19;
        m_pcmOff = v;
        break;
    default: break;
    }
}
void SegaCd::PcmStep(int *l, int *r) {
    *l = *r = 0;
    if (!m_pcmOn) return;
    for (int i = 0; i < 8; i++) {
        if (m_pcmOff >> i & 1) continue;
        Voice &c = m_voice[i];
        int s = m_wave[c.at >> 11 & 0xFFFF];
        if (s == 0xFF) {
            c.at = static_cast<uint32_t>(c.loop) << 11;
            if ((s = m_wave[c.loop]) == 0xFF) continue;
        } else c.at = (c.at + c.step) & 0x7FFFFFF;
        const int v = (s & 0x7F) * c.env, a = v * (c.pan & 15) >> 5, b = v * (c.pan >> 4) >> 5;
        if (s & 0x80) *l += a, *r += b; else *l -= a, *r -= b;
    }
    *l = std::clamp<int>(*l, -32768, 32767), *r = std::clamp<int>(*r, -32768, 32767);
}
void SegaCd::PsgWrite(uint8_t v) {
    Sync();
    if (v & 0x80) m_psg.latch = v >> 4 & 7;
    const unsigned c = m_psg.latch >> 1;
    if (m_psg.latch & 1) m_psg.volume[c] = v & 15;
    else if (c == 3) m_psg.period[3] = v & 7, m_psg.noise = 0x8000;
    else m_psg.period[c] = static_cast<uint16_t>(v & 0x80 ? (m_psg.period[c] & 0x3F0) | (v & 15) : (m_psg.period[c] & 15) | (v & 63) << 4);
}
void SegaCd::Sync() {
    static const int16_t loud[16] = {4096, 3254, 2584, 2053, 1631, 1295, 1029, 817, 649, 516, 410, 325, 258, 205, 163, 0};
    for (;;) {
        const uint64_t at = m_nextAt; // ((made + 1) x the main clock / the rate, without the division)
        if (at > main->cycles) return;
        m_made++;
        m_nextAt += kMainHz / kRate;
        if ((m_nextFrac += kMainHz % kRate) >= kRate) m_nextFrac -= kRate, m_nextAt++;
        m_fm->Run(at);
        for (; m_nextPcm <= at; m_pcmMade++) {
            m_pcm[1][0] = m_pcm[0][0], m_pcm[1][1] = m_pcm[0][1], PcmStep(&m_pcm[0][0], &m_pcm[0][1]);
            m_nextPcm += 384 * kMainLine / kSubLine;
            if ((m_pcmFrac += 384 * kMainLine % kSubLine) >= kSubLine) m_pcmFrac -= kSubLine, m_nextPcm++;
        }
        for (m_cdFrac += 44100; m_cdFrac >= kRate; m_cdFrac -= kRate) {
            m_cd[0] = m_cd[1] = 0;
            if (!m_playing || m_paused) continue;
            if (m_cdAt >= 588) {
                if (m_cdLba >= m_cdEnd) { if (!m_loop) { m_playing = false; continue; } m_cdLba = m_disc.tracks[m_track - 1].start; m_disc.Seek(m_cdLba, true); }
                if (!m_disc.Ready(m_cdLba, true)) continue;
                if (!m_disc.ReadAudio(m_cdLba++, m_cdRaw)) std::memset(m_cdRaw, 0, sizeof m_cdRaw);
                m_cdAt = 0;
            }
            const uint8_t *p = m_cdRaw + m_cdAt++ * 4;
            m_cd[0] = static_cast<int16_t>(p[0] | p[1] << 8), m_cd[1] = static_cast<int16_t>(p[2] | p[3] << 8);
        }
        int psg = 0;
        for (int c = 0; c < 4; c++) { // (223,722 / 48,000 of its steps a sample)
            if (m_psg.volume[c] == 15) continue;
            const unsigned p = c < 3 ? m_psg.period[c] : (m_psg.period[3] & 3) == 3 ? m_psg.period[2] : 16u << (m_psg.period[3] & 3);
            unsigned n = m_psg.count[c] + 4661u; // (thousandths)
            const unsigned each = std::max(p, 1u) * 1000;
            while (n >= each) {
                n -= each;
                m_psg.high[c] = !m_psg.high[c];
                if (c == 3 && m_psg.high[3]) {
                    const unsigned b = m_psg.period[3] & 4 ? (m_psg.noise ^ m_psg.noise >> 3) & 1 : m_psg.noise & 1;
                    m_psg.noise = static_cast<uint16_t>(m_psg.noise >> 1 | b << 15);
                }
            }
            m_psg.count[c] = static_cast<uint16_t>(std::min(n, 65535u));
            if (c < 3 ? m_psg.high[c] || p < 2 : m_psg.noise & 1) psg += loud[m_psg.volume[c]];
        }
        if (mute) { if (mute & 4) psg = 0; for (int i = 0; i < 2; i++) { if (mute & 2) m_pcm[0][i] = m_pcm[1][i] = 0; if (mute & 8) m_cd[i] = 0; } }
        for (int i = 0; i < 2; i++) out.push_back(static_cast<int16_t>(std::clamp<int>((mute & 1 ? 0 : m_fm->At(at, i) / 2) + (m_pcm[0][i] + m_pcm[1][i]) / 4 + m_cd[i] / 2 + psg / 2, -32768, 32767)));
    }
}

// A CPU for a stretch. Where it comes back to a place with the registers as they were there and nothing written since, it waits
// for an interrupt, the blank or the other CPU: its time goes to the stretch's end, a quarter of a line at most
template <int kWho> inline void SegaCd::RunCpu(M68K &c, uint64_t to) {
    Loop &l = m_loops[kWho];
    // (found waiting before, and nothing has happened since that it could be waiting for: time itself is looked at every eighth line)
    if (l.waits && c.pc == l.pc && c.InterruptLevel() <= c.interruptMask && l.others == m_writes[!kWho] && l.happened == m_happened) { c.cycles = to; return; }
    if (l.waits) l.waits = false, l.pc = 1; // (it has to look again before it can be said to wait)
    c.budget = to;
    bool came = true; // (by a jump, or from translated code)
#ifdef SPELUNK_CHECK68K
    if (m_native[kWho] && !c.stopped) { if (!kWho) c.pc &= 0xFFFFFF; c.Run(to, M68K::Mode::Check); return; } // (every block against the interpreter: runtime/recomp68k.cpp)
#endif
    while (c.cycles < to) {
        if (m_native[kWho] && c.InterruptLevel() <= c.interruptMask && !c.stopped) {
            if (const NativeFn fn = SegaCdCode(kWho, c.pc)) {
                if (!kWho) c.pc &= 0xFFFFFF;
                c.depth = 0;
                m_writes[kWho]++; // (what it writes to its own memory is not counted)
                fn(c);
                blocks[kWho]++;
                came = true;
                if (kWho && m_wait) { c.cycles = std::max(c.cycles, to); return; }
                continue;
            }
        }
        const uint32_t from = c.pc;
        if (census) census[kWho ? (from & 0x7FFFF) >> 1 : 0x40000 + ((from & 0xFFFF) >> 1)]++;
        ran[kWho]++;
        if (misses && came && m_native[kWho]) misses->push_back(kWho ? from : from & 0xFFFFFF);
        c.cycles += c.Step();
        came = c.pc < from || c.pc > from + 10;
        if (c.pc <= from) {
            if (c.pc == l.pc && m_writes[kWho] == l.writes && c.SR() == l.sr && !std::memcmp(c.d, l.r, sizeof c.d) && !std::memcmp(c.a, l.r + 8, sizeof c.a)) {
                if (c.InterruptLevel() <= c.interruptMask) { l.waits = true, l.others = m_writes[!kWho], l.happened = m_happened; c.cycles = std::max(c.cycles, to); return; }
            } else {
                l.pc = c.pc, l.writes = m_writes[kWho], l.sr = c.SR();
                std::memcpy(l.r, c.d, sizeof c.d), std::memcpy(l.r + 8, c.a, sizeof c.a);
            }
        }
        if (kWho && m_wait) { c.cycles = std::max(c.cycles, to); return; }
    }
}
// The translated code comes by here at each of its waits (work/snatcher/waits.txt). One that is come to again within a few
// instructions, the registers as they were, waits: the stretch is over. (True: the code gives the time back)
static SegaCd *g_machine; // (there is one)
static void KeepMachine(SegaCd *m) { g_machine = m; }
bool SegaCdWaits(M68K &c, uint32_t address) { return g_machine->Waits(c, address); }
bool SegaCd::Waits(M68K &c, uint32_t address) {
    const int who = &c == sub.get();
    Loop &l = m_loops[who];
    if (address == l.pc && c.cycles - l.at < 220 && !std::memcmp(c.d, l.r, sizeof c.d) && !std::memcmp(c.a, l.r + 8, sizeof c.a)) {
        l.waits = true, l.others = m_writes[!who], l.happened = m_happened;
        c.pc = address;
        c.cycles = std::max(c.cycles, c.budget);
        l.at = c.cycles;
        return true;
    }
    l.pc = address, l.at = c.cycles, l.writes = m_writes[who] - 1;
    std::memcpy(l.r, c.d, sizeof c.d), std::memcpy(l.r + 8, c.a, sizeof c.a);
    return false;
}

// The GUN ADJUST screen's program is in memory (DATA_D2, at 29930: it reads the gun's place)
bool SegaCd::Adjusting() const {
    static const uint8_t code[] = {0x70, 0, 0x10, 0x38, 0x79, 0x86, 0x04, 0, 0, 0x80};
    return !std::memcmp(prg + 0x29930, code, sizeof code);
}

std::string SegaCd::State() {
    char b[240];
    snprintf(b, sizeof b, "main %06X sr %04X irq %u, sub %06X sr %04X irq %u pending %02X mask %02X; memory mode %02X, flags %02X %02X, asks %02X answers %02X; word B6000 %02X%02X, waits %d",
        static_cast<unsigned>(main->pc & 0xFFFFFF), main->SR(), static_cast<unsigned>(main->InterruptLevel()), static_cast<unsigned>(sub->pc & 0xFFFFFF), sub->SR(), static_cast<unsigned>(sub->InterruptLevel()),
        m_subPending, m_intMask, GateRead(false, 3), m_mainFlag, m_subFlag, m_cmd[15], m_stat[15], word[0x36000], word[0x36001], m_wait);
    return b;
}

void SegaCd::Frame() {
    if (stopped) return;
    if (gun && gunSet >= 0) prg[0x78B8] = 0, prg[0x78B9] = static_cast<uint8_t>(gunSet); // (its options' DEVICE: Joypad, or Joypad & Gun)
    out.clear();
    palettes.clear();
    m_paletteChanged = true;
    if (translated && (!m_native[0] || !m_native[1] || !(frames & 15))) // (each program is loaded once, early; looked at now and then all the same)
        for (int k = 0; k < 2; k++) m_native[k] = SegaCdSum(k, k ? prg : mainRam) == kSegaCdSums[k];
    static constexpr int kParts = 4;
    uint64_t mainTo = frames * kLines * kMainLine, subTo = frames * kLines * kSubLine;
    for (int y = 0; y < kLines && !stopped; y++) {
        m_lineStart = mainTo;
        if (y == kHeight && shown) shown(*this);
        BeginLine(y);
        if (!(y & 7) || y == kLines - 1) m_happened++;
        if (y == kHeight) m_wait = false;
        for (int p = 0; p < kParts; p++) {
            mainTo += kMainLine / kParts;
            if (main->cycles < mainTo) RunCpu<0>(*main, mainTo);
            const uint64_t subWas = sub->cycles;
            subTo += kSubLine / kParts + (p == 0 ? kSubLine % kParts : 0);
            if (!m_subRun || m_wait) sub->cycles = std::max(sub->cycles, subTo);
            else if (sub->cycles < subTo) RunCpu<1>(*sub, subTo);
            SubTime(static_cast<unsigned>(sub->cycles - subWas));
            if (p == 0 && m_vintArmed) m_vintArmed = false, m_vint = true, RefreshMain();
        }
        if (y < kHeight) {
            Line &l = lines[y];
            std::memcpy(l.reg, reg, sizeof l.reg);
            std::memcpy(l.vsram, vsram, sizeof l.vsram);
            for (int a = 0; a < 2; a++) l.scroll[a] = static_cast<int16_t>(Get16(vram + ((((reg[13] & 63u) << 10) + (a ? 2 : 0) + ((reg[11] & 3) == 2 ? (y & ~7) * 4 : (reg[11] & 3) == 3 ? y * 4 : 0)) & 0xFFFE)) & 0x3FF);
            if (m_paletteChanged) palettes.insert(palettes.end(), cram, cram + 64), m_paletteChanged = false;
            l.palette = static_cast<uint16_t>(palettes.size() / 64 - 1);
            l.tilesChanged = m_vramChanged && y > 0;
            m_vramChanged = false;
            if (software) {
                uint8_t px[kWidth] = {};
                DrawLine(y, px);
                for (int x = 0; x < kWidth; x++) picture[y][x] = static_cast<uint16_t>(cram[px[x] & 63] | (px[x] & 0xC0) << 8);
            }
        }
        if (gun && gunOn && y == GunAtY() && (reg[11] & 8)) {
            // The beam passes where the gun points: the game takes the place from the H and V counters, less what its GUN ADJUST
            // screen found (at $7988). That is added here, so that it always comes out where the pointer is; that screen itself
            // counts its lines from 24 above the picture, the shooting does not
            const uint8_t h = static_cast<uint8_t>(static_cast<unsigned>(GunAtX() + prg[0x7988]) >> 1 & 0x7F), v = static_cast<uint8_t>(GunAtY() + prg[0x7989] + (Adjusting() ? 24 : 0));
            m_latched = static_cast<uint16_t>((v ? v : 1) << 8 | h), m_gunReads = 2, m_ext = true, RefreshMain();
        }
    }
    Sync();
    if (gun) { // (a shot at the middle of that screen's target: the pointer is put right by as much as it missed, not the game's number)
        if (GunWanted() && gunOn && (prg[0x7988] != m_gunWas[0] || prg[0x7989] != m_gunWas[1]) && Adjusting()) {
            gunOffX = Between(gunOffX - static_cast<int8_t>(prg[0x7988] - m_gunWas[0]), -120, 120);
            gunOffY = Between(gunOffY - static_cast<int8_t>(prg[0x7989] - m_gunWas[1]), -100, 100);
            Say("gun adjusted: the pointer is moved by %d, %d", gunOffX, gunOffY);
        }
        m_gunWas[0] = prg[0x7988], m_gunWas[1] = prg[0x7989];
    }
    frames++;
}

} // namespace spelunk
