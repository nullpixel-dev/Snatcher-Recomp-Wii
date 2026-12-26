// SPDX-License-Identifier: GPL-3.0-only
// A Mega CD for one game, Konami's Snatcher (1994, US): two 68000s, the Mega Drive's video, YM2612 and PSG, the CD unit's gate
// array and RF5C164, and in place of its BIOS what the game calls of it. No Z80: the game never starts one. What the game asks
// of the BIOS and how it times it was learnt from bgyss/snatcher-port's notes (github.com/bgyss/snatcher-port); the code is ours.
#pragma once

#include "m68k.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spelunk {

// The disc: the front end reads it. A data sector's 2,048 bytes; an audio sector's 588 pairs (little-endian as on the disc)
struct CdSource {
    virtual ~CdSource() = default;
    virtual bool ReadData(uint32_t lba, uint8_t *to) = 0;
    virtual bool ReadAudio(uint32_t lba, uint8_t *to) = 0;
    // A drive read ahead by a thread: where a read or the music goes to; whether that sector is here yet
    virtual void Seek(uint32_t lba, bool audio) { (void)lba, (void)audio; }
    virtual bool Ready(uint32_t lba, bool audio) { (void)lba, (void)audio; return true; }
    struct Track { uint32_t start, end; bool audio; };
    std::vector<Track> tracks; // (from the first on; sectors from the image's start, index 1)
};

// A disc's .cue (one .bin of 2,352-byte sectors): its tracks, and the .bin's path
bool ReadCue(const char *cue, CdSource &disc, std::string *bin, std::string *problem);

class SegaCd {
public:
    enum { kWidth = 320, kHeight = 224, kLines = 262, kMainLine = 488, kSubLine = 795, kRate = 48000 };
    enum { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kB = 16, kC = 32, kA = 64, kStart = 128 };

    explicit SegaCd(CdSource &disc);
    ~SegaCd();
    bool Reset(std::string *problem);
    void Frame();

    // What the player holds, and the light gun (on port 2: what it points at, in the game's pixels)
    uint8_t pad = 0;
    bool gun = false, gunOn = false, gunTrigger = false, gunStart = false;
    int gunX = 0, gunY = 0;
    int gunOffX = 0, gunOffY = 0; // what its GUN ADJUST screen found the pointer to be off by, to be added (kept by the front end)
    int GunAtX() const { return Between(gunX + gunOffX, 0, Width() - 1); }
    int GunAtY() const { return Between(gunY + gunOffY, 1, kHeight - 1); }
    static int Between(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
    int gunSet = -1;           // the shooting is done with the gun (1), with the pad (0), or as the game's options say
    bool GunWanted() const { return gun && (reg[11] & 8); } // (the blaster is drawn, and the game looks where the gun points)

    std::vector<int16_t> out; // the frame's sound, pairs at kRate
    // The backup RAM's files, to keep between runs: `saved` is what to write when savedChanged says so
    std::vector<uint8_t> saved;
    bool savedChanged = false;
    void LoadSaved(const uint8_t *data, size_t size);

    bool stopped = false;     // the game asked for the BIOS (or went astray): `why`
    std::string why;
    uint64_t frames = 0;
    double cdSpeed = 1;       // (times a real drive's)

    // --- the video, for a renderer ---
    // A line's registers when it was drawn: enough to draw it again
    struct Line {
        uint8_t reg[20];
        uint16_t vsram[40];
        int16_t scroll[2];     // A's and B's across
        uint16_t palette;      // which of `palettes`
        bool tilesChanged;     // the video RAM was written since the line above
    };
    Line lines[kHeight];
    std::vector<uint16_t> palettes; // 64 at a time, 0000BBB0GGG0RRR0
    uint8_t vram[0x10000];
    uint16_t cram[64], vsram[64];
    uint8_t reg[32];
    uint32_t tileDirty[64];    // a bit for each of the 2,048 tiles written since the renderer cleared it
    int Width() const { return reg[12] & 1 ? 320 : 256; }
    // One line in software, as palette places (0-63, | 64 shadowed, | 128 lit): for the checks here
    void DrawLine(int y, uint8_t *to);
    void (*shown)(SegaCd &) = nullptr; void *user = nullptr; // called when the last line has been shown, before the blank
    unsigned mute = 0;         // (for checks: 1 the YM2612, 2 the RF5C164, 4 the PSG, 8 the CD)
    bool software = false;     // draw each line as it comes into picture[]
    uint16_t picture[kHeight][kWidth];

    // (for a look inside)
    uint8_t mainRam[0x10000], prg[0x80000], word[0x40000];
    struct MainBus; struct SubBus;
    std::unique_ptr<MainBus> mainBus;
    std::unique_ptr<SubBus> subBus;
    std::unique_ptr<M68K> main, sub;
    M68K::Mode mode = M68K::Mode::Interpreter;
    uint32_t reads = 0;        // CD reads begun
    bool translated = true;    // run the translated code where memory holds what it was made from
    uint64_t ran[2] = {};      // instructions interpreted (main, sub), the waits left out
    uint64_t blocks[2] = {};   // times the translated code was gone into
    bool Waits(M68K &c, uint32_t address);
    uint32_t *census = nullptr; // (a count for each address / 2, the main CPU's from 0x40000: for finding what is slow)
    std::string State();       // the two CPUs and what is between them, in a line
    std::vector<uint32_t> *misses = nullptr; // (places gone to that no translated block starts at)
    void (*log)(const char *text) = nullptr;
    void Say(const char *format, ...);

private:
    friend struct MainBus; friend struct SubBus;
    // the scheduler
    int m_line = 0;
    uint64_t m_lineStart = 0;
    void RefreshMain(); void RefreshSub();
    // the video
    bool m_first = false; uint16_t m_firstWord = 0; uint8_t m_code = 0; uint16_t m_addr = 0;
    bool m_fill = false, m_vint = false, m_vintArmed = false, m_hint = false, m_ext = false, m_vblank = false, m_odd = false;
    int m_hcount = 0; uint16_t m_latched = 0; int m_gunReads = 0; uint8_t m_gunWas[2] = {}; bool Adjusting() const; bool m_paletteChanged = true, m_vramChanged = true;
    uint16_t VdpRead(unsigned r); void VdpWrite(unsigned r, uint16_t v); void VdpPut(uint16_t v); void VdpDma();
    void VramByte(uint16_t a, uint8_t v) { if (vram[a] != v) { vram[a] = v; tileDirty[a >> 10] |= 1u << (a >> 5 & 31); m_vramChanged = true; } }
    void BeginLine(int y);
    // the pads
    uint8_t m_ioData[3] = {0x7F, 0x7F, 0x7F}, m_ioCtrl[3] = {};
    uint8_t IoRead(unsigned r) const;
    // the gate array
    uint8_t m_cmd[16], m_stat[16], m_mainFlag, m_subFlag, m_protect, m_timer;
    bool m_ien2, m_subRun, m_oneM, m_subOwns, m_wait, m_mainInt2;
    unsigned m_prgBank, m_dest; bool m_edt, m_dsr; uint16_t m_dma, m_hintVector, m_intMask; unsigned m_subPending;
    int m_timerCount; uint32_t m_watch, m_tick;
    uint8_t GateRead(bool bySub, unsigned r); void GateWrite(bool bySub, unsigned r, uint8_t v);
    uint8_t *WordAt(bool bySub, uint32_t offset) {
        if (!m_oneM) return m_subOwns == bySub ? word + (offset & 0x3FFFF) : nullptr;
        return word + ((m_subOwns != bySub) << 17 ^ 0x20000) + (offset & 0x1FFFF);
    }
    void SubTime(unsigned cycles);
    template <int kWho> void RunCpu(M68K &c, uint64_t to);
    struct Loop { uint32_t pc = 1, writes = 0, r[16] = {}; uint16_t sr = 0; uint64_t at = 0; bool waits = false; uint32_t others = 0, happened = 0; } m_loops[2];
    uint32_t m_happened = 0;
    uint32_t m_writes[2] = {};
    bool m_native[2] = {};
    // the BIOS
    void BuildBios();
    void Bios(bool bySub, unsigned call); bool m_carry = false;
    void CdBios(); void Buram();
    struct File { uint8_t name[11], flag; uint16_t blocks; std::vector<uint8_t> data; };
    std::vector<File> m_files;
    int FindFile(uint32_t name); int FreeBlocks() const; void KeepFiles();
    // the drive
    CdSource &m_disc;
    bool m_reading, m_have; uint32_t m_lba, m_left, m_lastLba; uint64_t m_readyAt; uint8_t m_sector[2048], m_header[4];
    bool Sector(); void Transfer();
    bool m_playing, m_paused, m_loop; int m_track; uint32_t m_cdLba, m_cdEnd; uint8_t m_cdRaw[2352]; int m_cdAt;
    // the sound
    struct Fm; std::unique_ptr<Fm> m_fm;
    struct Voice { uint8_t env, pan, start; uint16_t step, loop; uint32_t at; } m_voice[8];
    uint8_t m_wave[0x10000], m_pcmOff; unsigned m_pcmBank, m_pcmSel; bool m_pcmOn;
    uint8_t PcmRead(uint32_t a); void PcmWrite(uint32_t a, uint8_t v); void PcmStep(int *l, int *r);
    struct { uint16_t period[4], count[4]; uint8_t volume[4]; bool high[4]; uint16_t noise; unsigned latch; } m_psg;
    void PsgWrite(uint8_t v);
    uint64_t m_made = 0, m_pcmMade = 0, m_nextAt = 0, m_nextPcm = 0; uint32_t m_nextFrac = 0, m_pcmFrac = 0; uint32_t m_cdFrac = 0; int m_pcm[2][2] = {}, m_cd[2] = {};
    void Sync();
};

} // namespace spelunk
