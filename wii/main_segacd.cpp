// SPDX-License-Identifier: GPL-3.0-only
// The Wii front end for Konami's Snatcher (Sega CD, 1994, US; Astro Arcade): the disc read from <home>/snatcher (its .cue and
// .bin) by a thread that keeps ahead of the game, the machine in machine/segacd.h, its picture drawn by GX (gx_segacd.cpp) and
// spread over the whole screen, the sound at the DSP's own 48 kHz. A Wii Remote pointed at the screen is the Justifier, the
// game's light gun. No frame is ever skipped. Log: <home>/snatcher.log; the saved games: <home>/snatcher.sav.
#include <fat.h>
#include <fcntl.h>
#include <dirent.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wiiuse/wpad.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <string>
#include <vector>

#include "../machine/segacd.h"
#include "gx_segacd.h"
#include "segacd_help.h"

#include "astropad.h"
#include "bootdol.h"
#include "home.h"

using namespace spelunk;

size_t Mem2Used();
size_t Mem2Peak();

namespace {
enum { kW = SegaCd::kWidth, kH = SegaCd::kHeight, kFb = 512 };
void *g_xfbs[2];
int g_cur;
GXRModeObj g_mode;
volatile bool g_quit;

// ---- the log: kept in memory while the game runs, written by a thread of its own (no frame waits for the drive) ----
bool g_hold;
char g_held[24000];
volatile int g_heldN;
volatile bool g_flush;
void WriteHeld() {
    g_flush = false;
    const int n = g_heldN;
    if (!n) return;
    if (FILE *f = fopen(HP("/snatcher.log"), "a")) {
        fwrite(g_held, 1, n, f);
        fclose(f);
    }
    const u32 level = IRQ_Disable();
    if (g_heldN >= n) {
        memmove(g_held, g_held + n, g_heldN - n);
        g_heldN = g_heldN - n;
    }
    IRQ_Restore(level);
}
void Log(const char *fmt, ...) {
    char line[420];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > static_cast<int>(sizeof line) - 2) n = sizeof line - 2;
    line[n++] = '\n';
    if (g_heldN + n > static_cast<int>(sizeof g_held)) return;
    memcpy(g_held + g_heldN, line, n);
    g_heldN = g_heldN + n;
    if (g_hold) return;
    fwrite(line, 1, n, stdout);
    WriteHeld();
}

// ---- the writing thread: the log, and the saved games when the game has changed them ----
std::vector<uint8_t> g_saves;
volatile bool g_saveNow, g_saveAim, g_writing = true;
int g_aimX, g_aimY;
lwp_t g_writer = LWP_THREAD_NULL;
void SaveNvram() { // (to a file beside the old one first: a stick pulled out half way costs neither)
    g_saveNow = false;
    FILE *f = fopen(HP("/snatcher.new"), "wb");
    if (!f) return;
    const bool good = fwrite(g_saves.data(), 1, g_saves.size(), f) == g_saves.size();
    if (fclose(f) || !good) return;
    remove(HP("/snatcher.sav"));
    rename(HP("/snatcher.new"), HP("/snatcher.sav"));
}

void SaveAim() {
    g_saveAim = false;
    if (FILE *f = fopen(HP("/snatcher.aim"), "w")) {
        fprintf(f, "%d %d\n", g_aimX, g_aimY);
        fclose(f);
    }
}

// ---- the disc: two places in the .bin, the game's data and the music, each read ahead by one thread ----
class WiiDisc final : public CdSource {
public:
    enum { kRaw = 2352, kPart = 16, kHeld = 128 }; // (sectors: read at a time, kept: 1.7 seconds)
    unsigned waits = 0, worst = 0, bad = 0;
    bool Open(const char *bin) {
        LWP_MutexInit(&m_lock, false);
        for (Stream &t : m_stream) {
            t.file = open(bin, O_RDONLY);
            t.held = static_cast<uint8_t *>(memalign(32, kHeld * kRaw));
            if (t.file < 0 || !t.held) return false;
        }
        m_on = true;
        LWP_CreateThread(&m_thread, Run, this, nullptr, 32 * 1024, 80);
        return true;
    }
    void Close() {
        m_on = false;
        if (m_thread != LWP_THREAD_NULL) LWP_JoinThread(m_thread, nullptr);
        m_thread = LWP_THREAD_NULL;
    }
    void Seek(uint32_t lba, bool audio) override {
        Stream &t = m_stream[audio];
        LWP_MutexLock(m_lock);
        if (lba < t.from || lba > t.to || t.to - lba > kHeld) t.from = t.to = lba, t.again++;
        else t.from = lba;
        t.want = true;
        LWP_MutexUnlock(m_lock);
    }
    bool Ready(uint32_t lba, bool audio) override {
        Stream &t = m_stream[audio];
        if (t.want && lba >= t.from && lba < t.to) return true;
        if (!t.want || lba < t.from || lba > t.to) Seek(lba, audio);
        return false;
    }
    bool ReadData(uint32_t lba, uint8_t *to) override { return Take(m_stream[0], lba, 16, to, 2048); }
    bool ReadAudio(uint32_t lba, uint8_t *to) override { return Take(m_stream[1], lba, 0, to, kRaw); }

private:
    struct Stream {
        int file = -1;
        uint8_t *held = nullptr;                     // sector n at n % kHeld
        volatile uint32_t from = 0, to = 0, again = 0; // held: from up to to
        volatile bool want = false;
    } m_stream[2];
    mutex_t m_lock = LWP_MUTEX_NULL;
    lwp_t m_thread = LWP_THREAD_NULL;
    volatile bool m_on = false;
    bool Take(Stream &t, uint32_t lba, int skip, uint8_t *to, int size) {
        if (lba < t.from || lba >= t.to) return false;
        memcpy(to, t.held + (lba % kHeld) * kRaw + skip, size);
        t.from = lba + 1;
        return true;
    }
    static void *Run(void *p) {
        WiiDisc &d = *static_cast<WiiDisc *>(p);
        while (d.m_on) {
            bool did = false;
            for (int k = 1; k >= 0; k--) { // (the music first)
                Stream &t = d.m_stream[k];
                LWP_MutexLock(d.m_lock);
                const uint32_t at = t.to, again = t.again, end = d.tracks.back().end;
                const bool room = t.want && at < end && at + kPart <= t.from + kHeld;
                LWP_MutexUnlock(d.m_lock);
                if (!room) continue;
                did = true;
                uint32_t n = kPart - at % kPart; // (up to the ring's own parts: never past its end)
                if (n > end - at) n = end - at;
                const u64 was = gettime();
                const off_t place = static_cast<off_t>(at) * kRaw;
                const int bytes = static_cast<int>(n * kRaw);
                const bool good = lseek(t.file, place, SEEK_SET) == place && read(t.file, t.held + (at % kHeld) * kRaw, bytes) == bytes;
                const unsigned us = static_cast<unsigned>(ticks_to_microsecs(gettime() - was));
                if (us > d.worst) d.worst = us;
                if (!good) d.bad++, memset(t.held + (at % kHeld) * kRaw, 0, bytes);
                LWP_MutexLock(d.m_lock);
                if (t.again == again) t.to = at + n; // (or it was sent elsewhere meanwhile)
                LWP_MutexUnlock(d.m_lock);
            }
            if (!did) usleep(3000);
        }
        return nullptr;
    }
};
WiiDisc g_disc;
void *Writing(void *) {
    while (g_writing) {
        if (g_saveNow) SaveNvram();
        if (g_saveAim) SaveAim();
        if (g_flush) WriteHeld();
        usleep(50000);
    }
    return nullptr;
}

// ---- the sound out: 48 kHz ----
constexpr uint32_t kBlock = 512, kBytes = kBlock * 4, kRing = 8192;
uint8_t g_dma[2][kBytes] __attribute__((aligned(32)));
int16_t g_ring[kRing * 2];
volatile uint32_t g_head, g_tail, g_dry, g_blocks;
int g_block;
bool g_sound;
void BlockDone() {
    g_block ^= 1;
    int16_t *out = reinterpret_cast<int16_t *>(g_dma[g_block]);
    const uint32_t have = g_head - g_tail, n = have < kBlock ? have : kBlock;
    g_blocks = g_blocks + 1;
    if (n < kBlock) g_dry = g_dry + 1;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t at = (g_tail + i) & (kRing - 1);
        out[2 * i] = g_ring[2 * at];
        out[2 * i + 1] = g_ring[2 * at + 1];
    }
    if (n < kBlock) memset(out + 2 * n, 0, (kBlock - n) * 4);
    g_tail = g_tail + n;
    DCFlushRange(out, kBytes);
    AUDIO_InitDMA(reinterpret_cast<u32>(out), kBytes);
}
void SoundOpen() {
    AUDIO_Init(nullptr);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    memset(g_dma, 0, sizeof g_dma);
    DCFlushRange(g_dma, sizeof g_dma);
    AUDIO_RegisterDMACallback(BlockDone);
    AUDIO_InitDMA(reinterpret_cast<u32>(g_dma[0]), kBytes);
    AUDIO_StartDMA();
    g_sound = true;
}
void SoundClose() {
    if (!g_sound) return;
    AUDIO_RegisterDMACallback(nullptr);
    AUDIO_StopDMA();
    g_sound = false;
}
// A frame's sound (about 801 pairs) into as many as the TV's frame lasts (about 802), by cubics between the samples. The count
// follows the ring's level, slowly: no change of pitch is heard
void SoundPush(const std::vector<int16_t> &in, float frame) {
    static int16_t last[3 * 2];             // (the three pairs before `in`)
    static float level = 1600, at = 0;      // (at: where the next one made is, from last[1])
    const int n = static_cast<int>(in.size() / 2);
    if (!n) return;
    level += (static_cast<float>(g_head - g_tail) - level) * (1.0f / 64);
    float make = 802.3f + (1600.0f - level) * (1.0f / 128);
    make = make < 790 ? 790 : make > 815 ? 815 : make;
    const float step = frame / make;
    static std::vector<int16_t> all;
    all.resize(6 + in.size());
    memcpy(all.data(), last, sizeof last);
    memcpy(all.data() + 6, in.data(), in.size() * 2);
    uint32_t head = g_head;
    while (at < n) {
        const int i = static_cast<int>(at);
        const float t = at - static_cast<float>(i);
        const int16_t *p = &all[2 * i];
        if (head - g_tail < kRing) {
            for (int c = 0; c < 2; c++) {
                const float a = p[c], b = p[2 + c], d = p[4 + c], e = p[6 + c];
                const float v = b + 0.5f * t * (d - a + t * (2 * a - 5 * b + 4 * d - e + t * (3 * (b - d) + e - a)));
                g_ring[2 * (head & (kRing - 1)) + c] = static_cast<int16_t>(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            head++;
        }
        at += step;
    }
    at -= static_cast<float>(n);
    g_head = head;
    memcpy(last, all.data() + all.size() - 6, sizeof last);
}

void PowerCb() { g_quit = true; }
volatile unsigned g_retraces;
void Retraced(u32) { g_retraces = g_retraces + 1; }

void BackToLauncher() {
    g_writing = false;
    if (g_writer != LWP_THREAD_NULL) LWP_JoinThread(g_writer, nullptr);
    g_writer = LWP_THREAD_NULL;
    if (g_saveNow) SaveNvram();
    if (g_saveAim) SaveAim();
    WriteHeld();
    SoundClose();
    g_disc.Close();
    astropad::Stop();
    struct stat launcher;
    if (stat(BootDolPath(), &launcher)) exit(0); // (no Astro Arcade on this card or stick: back to the Homebrew Channel)
    const char *err = BootDol(BootDolPath(), [](u32 sz) -> void * { return ::operator new(sz, std::nothrow); });
    g_hold = false;
    Log("could not return to the launcher: %s", err ? err : "?");
}
void WaitHome() {
    g_hold = false;
    Log("Press HOME to leave.");
    while (!g_quit) {
        WPAD_ScanPads();
        PAD_ScanPads();
        if ((WPAD_ButtonsDown(0) & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) || (PAD_ButtonsDown(0) & PAD_BUTTON_START)) break;
        VIDEO_WaitVSync();
    }
    BackToLauncher();
    exit(0);
}

// ---- settings: cps2.cfg, as every game here ----
int g_want = 1, g_alignX, g_alignY; // 0 480i, 1 240p, 2 480p
bool g_defl = true;
void ReadCfg() {
    char line[200];
    if (FILE *f = fopen(HP("/cps2.cfg"), "r")) {
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#') continue;
            const char *q = strchr(line, '=');
            if (!strncmp(line, "deflicker", 9) && q) g_defl = atoi(q + 1) != 0;
            if (!strncmp(line, "alignx", 6) && q) g_alignX = atoi(q + 1);
            if (!strncmp(line, "aligny", 6) && q) g_alignY = atoi(q + 1);
            if (!strstr(line, "video")) continue;
            if (strstr(line, "480i")) g_want = 0;
            else if (strstr(line, "240")) g_want = 1;
            else if (strstr(line, "480p")) g_want = 2;
        }
        fclose(f);
    }
}
// ---- the launcher's OPTIONS for the game (<home>/snatcher.dip) ----
bool g_helpOn = true, g_helpWanted; // the controls shown when the game starts; asked for
bool g_gun = true, g_aimMark = true; // the Justifier plugged in; a mark on the screen where the Remote points
void ReadOptions() {
    unsigned a = 0xFF;
    if (FILE *f = fopen(HP("/snatcher.dip"), "r")) {
        if (fscanf(f, "%x", &a) == 1) g_gun = a & 1, g_aimMark = a & 2, g_helpOn = a & 4;
        fclose(f);
    }
    Log("options: light gun %s, aim mark %s", g_gun ? "on" : "off", g_aimMark ? "on" : "off");
}

void VideoStart() {
    VIDEO_Init();
    const bool pal = VIDEO_GetCurrentTvMode() == VI_PAL;
    switch (g_want) {
    case 1: g_mode = pal ? TVEurgb60Hz240Ds : TVNtsc240Ds; break;
    case 2: g_mode = pal ? TVEurgb60Hz480Prog : TVNtsc480Prog; break;
    default: g_mode = pal ? TVEurgb60Hz480IntDf : TVNtsc480IntDf; break;
    }
    // Two of the frame buffer's pixels to each of the 256 the game shows; the video chip spreads them over 640 of its 720
    g_mode.fbWidth = kFb;
    g_mode.viWidth = 640;
    int x = (720 - 640) / 2 + g_alignX;
    x = x < 0 ? 0 : x > 80 ? 80 : x;
    g_mode.viXOrigin = static_cast<u16>(x & ~1);
    for (void *&b : g_xfbs) {
        b = SYS_AllocateFramebuffer(&g_mode);
        VIDEO_ClearFrameBuffer(&g_mode, b, COLOR_BLACK);
    }
    VIDEO_Configure(&g_mode);
    console_init(g_xfbs[0], 20, 20, g_mode.fbWidth, g_mode.xfbHeight - 20, g_mode.fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_SetNextFramebuffer(g_xfbs[0]);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (g_mode.viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    printf("\x1b[2;0H");
}

// ---- GX: the game's picture made in a corner of the EFB, copied to a texture, and that over the screen ----
uint16_t *g_picture;
GXTexObj g_pictureTex;
void GxStart() {
    void *fifo = memalign(32, 512 * 1024);
    memset(fifo, 0, 512 * 1024);
    GX_Init(fifo, 512 * 1024);
    const GXColor black = {0, 0, 0, 0};
    GX_SetCopyClear(black, GX_MAX_Z24);
    const u32 xfbh = GX_SetDispCopyYScale(GX_GetYScaleFactor(g_mode.efbHeight, g_mode.xfbHeight));
    GX_SetDispCopySrc(0, 0, g_mode.fbWidth, g_mode.efbHeight);
    GX_SetDispCopyDst(g_mode.fbWidth, xfbh);
    GX_SetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR); // (the alpha is for what is in front of what)
    GX_SetFieldMode(g_mode.field_rendering, (g_mode.viHeight == 2 * g_mode.xfbHeight) ? GX_ENABLE : GX_DISABLE);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetDither(GX_FALSE);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetNumChans(0);
    GX_SetNumTexGens(1);
    GX_SetNumTevStages(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    Mtx id;
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    g_picture = static_cast<uint16_t *>(memalign(32, kFb * kH * 2)); // (the controls' picture is as wide as the frame buffer)
    memset(g_picture, 0, kFb * kH * 2);
    DCFlushRange(g_picture, kFb * kH * 2);
}
struct { bool on; int x, y; } g_mark;
void Present(int width);
void DrawPicture(int width) {
    GxSegaCdRender(g_picture, width);
    GX_InitTexObj(&g_pictureTex, g_picture, static_cast<u16>(width), kH, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    const u8 filter = width == 256 ? GX_NEAR : GX_LINEAR; // (320 do not go into 512 evenly)
    GX_InitTexObjFilterMode(&g_pictureTex, filter, filter);
    Present(width);
}
void Present(int width) { // (g_picture over the screen)
    const int w = g_mode.fbWidth, h = g_mode.efbHeight;
    Mtx44 p;
    guOrtho(p, 0, h, 0, w, 0, 1);
    GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC);
    GX_SetViewport(0, 0, w, h, 0, 1);
    GX_SetScissor(0, 0, w, h);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP5, GX_COLORNULL);
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    GX_LoadTexObj(&g_pictureTex, GX_TEXMAP5);
    // (all of it: what the picture left in the corner is black where the lines above and below it are)
    GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    const int times = h >= 448 ? 2 : 1, tall = kH * times;
    int top = (h - tall) / 2 + g_alignY * times;
    top = top < 0 ? 0 : top > h - tall ? h - tall : top;
    auto quad = [&](f32 y0, f32 y1, f32 u1, f32 v1) {
        GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
        GX_Position3f32(0, y0, 0);
        GX_TexCoord2f32(0, 0);
        GX_Position3f32(w, y0, 0);
        GX_TexCoord2f32(u1, 0);
        GX_Position3f32(w, y1, 0);
        GX_TexCoord2f32(u1, v1);
        GX_Position3f32(0, y1, 0);
        GX_TexCoord2f32(0, v1);
        GX_End();
    };
    // the lines above and below the picture, black
    const GXColor black = {0, 0, 0, 0};
    GX_SetTevColor(GX_TEVREG0, black);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    if (top > 0) quad(0, top, 0, 0);
    if (top + tall < h) quad(top + tall, h, 0, 0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    quad(top, top + tall, 1, 1);
    if (g_mark.on) { // (where the Remote points: a cross with its middle open, white in black)
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
        const f32 sx = static_cast<f32>(w) / width, x = (g_mark.x + 0.5f) * sx, y = top + (g_mark.y + 0.5f) * times, t = times;
        auto box = [&](f32 x0, f32 y0, f32 x1, f32 y1) {
            GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
            GX_Position3f32(x0, y0, 0); GX_TexCoord2f32(0, 0);
            GX_Position3f32(x1, y0, 0); GX_TexCoord2f32(0, 0);
            GX_Position3f32(x1, y1, 0); GX_TexCoord2f32(0, 0);
            GX_Position3f32(x0, y1, 0); GX_TexCoord2f32(0, 0);
            GX_End();
        };
        for (int pass = 0; pass < 2; pass++) {
            const GXColor c = pass ? GXColor{255, 255, 255, 255} : GXColor{0, 0, 0, 255};
            const f32 e = pass ? 0 : 1;
            GX_SetTevColor(GX_TEVREG0, c);
            for (int side = -1; side <= 1; side += 2) {
                const f32 a = x + side * 3 * sx, b = x + side * 8 * sx, p = y + side * 3 * t, q = y + side * 8 * t;
                box((a < b ? a : b) - e * sx, y - (0.5f + e) * t, (a < b ? b : a) + e * sx, y + (0.5f + e) * t);
                box(x - (0.5f + e) * sx, (p < q ? p : q) - e * t, x + (0.5f + e) * sx, (p < q ? q : p) + e * t);
            }
        }
        GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    }
    static u8 soft[7] = {8, 8, 10, 12, 10, 8, 8};
    const bool d = !(g_mode.viTVMode & VI_NON_INTERLACE) && g_defl;
    GX_SetCopyFilter(g_mode.aa, g_mode.sample_pattern, GX_TRUE, d ? soft : g_mode.vfilter);
    g_cur ^= 1;
    GX_CopyDisp(g_xfbs[g_cur], GX_TRUE);
    GX_DrawDone();
}

// ---- the controls. The pad's C says yes, B says no, A draws the blaster, START is the game's own menu.
// GameCube pad: A yes, B no, X or Y the blaster, START. Classic Controller: A yes, B no, X or Y the blaster, PLUS. Astro City pad:
// its first button yes, the second no, the third the blaster. A Wii Remote pointed at the screen: A yes, B (the trigger) the
// light gun's trigger while the game looks at the gun and no otherwise, 1 or MINUS the blaster, PLUS START, 2 the
// controls' picture (Z on a GameCube pad, MINUS on a Classic Controller); held sideways
// it is not used. HOME (GameCube: L+R+START) leaves ----
uint32_t DecodePad(u32 pad, u32 wp, int sx, int sy) {
    uint32_t b = 0;
    if ((pad & PAD_BUTTON_UP) || (wp & WPAD_CLASSIC_BUTTON_UP) || sy > 40) b |= SegaCd::kUp;
    if ((pad & PAD_BUTTON_DOWN) || (wp & WPAD_CLASSIC_BUTTON_DOWN) || sy < -40) b |= SegaCd::kDown;
    if ((pad & PAD_BUTTON_LEFT) || (wp & WPAD_CLASSIC_BUTTON_LEFT) || sx < -40) b |= SegaCd::kLeft;
    if ((pad & PAD_BUTTON_RIGHT) || (wp & WPAD_CLASSIC_BUTTON_RIGHT) || sx > 40) b |= SegaCd::kRight;
    if ((pad & PAD_BUTTON_A) || (wp & WPAD_CLASSIC_BUTTON_A)) b |= SegaCd::kC;
    if ((pad & PAD_BUTTON_B) || (wp & WPAD_CLASSIC_BUTTON_B)) b |= SegaCd::kB;
    if ((pad & (PAD_BUTTON_X | PAD_BUTTON_Y)) || (wp & (WPAD_CLASSIC_BUTTON_X | WPAD_CLASSIC_BUTTON_Y))) b |= SegaCd::kA;
    if ((pad & PAD_BUTTON_START) || (wp & WPAD_CLASSIC_BUTTON_PLUS)) b |= SegaCd::kStart;
    return b;
}
uint32_t DecodeAstro(unsigned a) {
    uint32_t b = 0;
    if (a & astropad::kUp) b |= SegaCd::kUp;
    if (a & astropad::kDown) b |= SegaCd::kDown;
    if (a & astropad::kLeft) b |= SegaCd::kLeft;
    if (a & astropad::kRight) b |= SegaCd::kRight;
    if (a & (astropad::kB1 | astropad::kB4)) b |= SegaCd::kC;
    if (a & (astropad::kB2 | astropad::kB5)) b |= SegaCd::kB;
    if (a & (astropad::kB3 | astropad::kB6)) b |= SegaCd::kA;
    if (a & astropad::kStart) b |= SegaCd::kStart;
    return b;
}
unsigned g_aimed;
void ReadInputs(SegaCd &m) { // (one player: every controller plays)
    if (astropad::Poll()) Log("astro pad: %s", astropad::g_status);
    if ((astropad::Bits(0) | astropad::Bits(1)) & astropad::kHome) g_quit = true;
    const u32 on = PAD_ScanPads();
    WPAD_ScanPads();
    uint32_t b = 0, remote = 0; // (the pads'; the Remotes')
    bool pointed = false, trigger = false;
    const bool wanted = m.GunWanted();
    for (int a = 0; a < astropad::kPads; a++) if (astropad::Found(a)) b |= DecodeAstro(astropad::Bits(a));
    for (int c = 0; c < 4; c++) {
        if (on & (1u << c)) {
            const u32 p = PAD_ButtonsHeld(c), all = PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_BUTTON_START;
            if ((p & all) == all) g_quit = true;
            if (p & PAD_TRIGGER_Z) g_helpWanted = true;
            b |= DecodePad(p, 0, PAD_StickX(c), PAD_StickY(c));
        }
        u32 type;
        if (WPAD_Probe(c, &type) != WPAD_ERR_NONE) continue;
        const u32 w = WPAD_ButtonsHeld(c);
        if (w & (WPAD_CLASSIC_BUTTON_HOME | WPAD_BUTTON_HOME)) g_quit = true;
        const WPADData *d = WPAD_Data(c);
        if (type == WPAD_EXP_CLASSIC) {
            const joystick_t &j = d->exp.classic.ljs;
            b |= DecodePad(0, w, (static_cast<int>(j.pos.x) - static_cast<int>(j.center.x)) * 4, (static_cast<int>(j.pos.y) - static_cast<int>(j.center.y)) * 4);
        }
        if (w & WPAD_BUTTON_UP) remote |= SegaCd::kUp;
        if (w & WPAD_BUTTON_DOWN) remote |= SegaCd::kDown;
        if (w & WPAD_BUTTON_LEFT) remote |= SegaCd::kLeft;
        if (w & WPAD_BUTTON_RIGHT) remote |= SegaCd::kRight;
        if (w & WPAD_BUTTON_A) remote |= SegaCd::kC;
        if (w & (WPAD_BUTTON_1 | WPAD_BUTTON_MINUS)) remote |= SegaCd::kA;
        if (w & (WPAD_BUTTON_2 | WPAD_CLASSIC_BUTTON_MINUS)) g_helpWanted = true;
        if (w & WPAD_BUTTON_PLUS) remote |= SegaCd::kStart;
        if (w & WPAD_BUTTON_B) { if (wanted) trigger = true; else remote |= SegaCd::kB; }
        if (d->ir.valid && !pointed) {
            pointed = true;
            const int width = m.Width();
            const int x = static_cast<int>(d->ir.x) * width / kFb, y = static_cast<int>(d->ir.y);
            m.gunX = x < 0 ? 0 : x >= width ? width - 1 : x;
            m.gunY = y < 0 ? 0 : y > 223 ? 223 : y;
        }
    }
    // (the gun and the pad cannot shoot at once: the last one used does)
    if (b) m.gunSet = 0; else if (pointed) m.gunSet = 1;
    m.pad = static_cast<uint8_t>(b | remote);
    m.gunStart = remote & SegaCd::kA;
    m.gunOn = pointed;
    m.gunTrigger = trigger;
    if (pointed && wanted) g_aimed++;
    g_mark.on = pointed && wanted && g_aimMark;
    g_mark.x = m.GunAtX(), g_mark.y = m.GunAtY();
}

// ---- the controls' picture (segacd_help.h): when the game starts and whenever 2 (Z, MINUS) is pressed, until another button is ----
u32 AnyButton() {
    PAD_ScanPads();
    WPAD_ScanPads();
    astropad::Poll();
    u32 any = (astropad::Bits(0) | astropad::Bits(1)) != 0;
    if ((astropad::Bits(0) | astropad::Bits(1)) & astropad::kHome) g_quit = true;
    for (int c = 0; c < 4; c++) {
        const u32 w = WPAD_ButtonsHeld(c), p = PAD_ButtonsHeld(c), all = PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_BUTTON_START;
        if ((w & (WPAD_CLASSIC_BUTTON_HOME | WPAD_BUTTON_HOME)) || (p & all) == all) g_quit = true;
        any |= w | p;
    }
    return any;
}
void Help() {
    uint32_t at = 0;
    static uint8_t dots[kFb * kH];
    for (uint32_t i = 0; i < kHelpBytes; i++)
        for (int n = (kHelp[i] >> 4) + 1; n && at < sizeof dots; n--) dots[at++] = kHelp[i] & 15;
    uint16_t *to = g_picture; // (RGB565 as GX has it: blocks of 4 x 4)
    for (int y = 0; y < kH; y += 4)
        for (int x = 0; x < kFb; x += 4)
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++) *to++ = kHelpPalette[dots[(y + r) * kFb + x + c]];
    DCFlushRange(g_picture, kFb * kH * 2);
    GX_InvalidateTexAll();
    GX_InitTexObj(&g_pictureTex, g_picture, kFb, kH, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjFilterMode(&g_pictureTex, GX_NEAR, GX_NEAR);
    g_mark.on = false;
    for (int up = 0, down = 0; !g_quit && down < 2;) { // (what is held now let go of first; then a press, and that let go of too)
        GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
        Present(kFb);
        VIDEO_SetNextFramebuffer(g_xfbs[g_cur]);
        VIDEO_Flush();
        VIDEO_WaitVSync();
        const bool any = AnyButton();
        if (up < 3) up = any ? 0 : up + 1;
        else if (!down) down = any;
        else if (!any) down = 2;
    }
    g_helpWanted = false;
}

// The first .cue of <home>/snatcher
std::string FindCue() {
    std::string found;
    if (DIR *d = opendir(HP("/snatcher"))) {
        while (dirent *e = readdir(d)) {
            const size_t n = strlen(e->d_name);
            if (e->d_name[0] != '.' && n > 4 && !strcasecmp(e->d_name + n - 4, ".cue")) found = std::string(HP("/snatcher/")) + e->d_name;
        }
        closedir(d);
    }
    return found;
}

unsigned Us(u64 t) { return static_cast<unsigned>(ticks_to_microsecs(t)); }

void *Main(void *) {
    fatInitDefault();
    InitHome();
    astropad::g_keepUsb = strcmp(g_dev, "usb:") == 0;
    mkdir(HP(""), 0777);
    mkdir(HP("/snatcher"), 0777);
    ReadCfg();
    VideoStart();
    PAD_Init();
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
    VIDEO_SetPostRetraceCallback(Retraced);
    SYS_SetPowerCallback(PowerCb);
    printf("Snatcher for the Wii\n\n");
    Log("---- build %s %s ---- Snatcher (Konami, Sega CD), MEM1 arena %u KB, MEM2 free %u KB", __DATE__, __TIME__,
        static_cast<unsigned>((reinterpret_cast<u32>(SYS_GetArena1Hi()) - reinterpret_cast<u32>(SYS_GetArena1Lo())) >> 10),
        static_cast<unsigned>((reinterpret_cast<u32>(SYS_GetArena2Hi()) - reinterpret_cast<u32>(SYS_GetArena2Lo())) >> 10));

    WPAD_SetVRes(WPAD_CHAN_ALL, kFb, kH);
    std::string bin, error;
    const std::string cue = FindCue();
    if (cue.empty()) {
        Log("No disc: put Snatcher's .cue and .bin (Sega CD, US) in %s/snatcher", g_home);
        WaitHome();
    }
    if (!ReadCue(cue.c_str(), g_disc, &bin, &error) || !g_disc.Open(bin.c_str())) {
        Log("The disc could not be read: %s", error.empty() ? "no memory, or no file" : error.c_str());
        WaitHome();
    }
    Log("disc: %s, %u tracks, %u sectors", bin.c_str(), static_cast<unsigned>(g_disc.tracks.size()), static_cast<unsigned>(g_disc.tracks.back().end));
    void *place = memalign(32, sizeof(SegaCd));
    if (!place) {
        Log("not enough memory for the machine");
        WaitHome();
    }
    SegaCd &m = *new (place) SegaCd(g_disc);
    m.log = [](const char *t) { Log("%s", t); };
    if (FILE *f = fopen(HP("/snatcher.sav"), "rb")) {
        static uint8_t e[0x4000];
        const size_t n = fread(e, 1, sizeof e, f);
        fclose(f);
        m.LoadSaved(e, n);
        Log("saved games: %u bytes", static_cast<unsigned>(n));
    }
    ReadOptions();
    m.gun = g_gun;
    if (FILE *f = fopen(HP("/snatcher.aim"), "r")) { // (what GUN ADJUST found, another time)
        if (fscanf(f, "%d %d", &m.gunOffX, &m.gunOffY) != 2) m.gunOffX = m.gunOffY = 0;
        fclose(f);
        Log("aim moved by %d, %d", m.gunOffX, m.gunOffY);
    }
    g_aimX = m.gunOffX, g_aimY = m.gunOffY;
    if (IOS_GetVersion() == 58) astropad::Start();
    Log("astro pad: %s", astropad::g_status);
    // (the first sectors, for the machine to start from)
    for (uint32_t l = 0; l < 16; l++) for (int t = 0; t < 1000 && !g_disc.Ready(l, false); t++) usleep(5000);
    if (!m.Reset(&error)) {
        Log("This disc will not do: %s", error.c_str());
        WaitHome();
    }
    m.shown = GxSegaCdMake;
    GxStart();
    if (!GxSegaCdInit()) {
        Log("not enough memory for the textures");
        WaitHome();
    }
    SoundOpen();
    LWP_CreateThread(&g_writer, Writing, nullptr, nullptr, 32 * 1024, 40);
    Log("running; video %dx%d (efb %d); MEM2 used %u KB", g_mode.fbWidth, g_mode.xfbHeight, g_mode.efbHeight, static_cast<unsigned>(Mem2Used() >> 10));
    g_hold = true;

    u64 sumRun = 0, sumGpu = 0, sumRest = 0, worstRun = 0, worst = 0;
    unsigned n = 0, over = 0, missed = 0, retrace = g_retraces, quads = 0, reads = 0;
    uint64_t ran[2] = {}, blocks[2] = {}, most = 0;
    try {
        if (g_helpOn) Help(), retrace = g_retraces;
        while (!g_quit) {
            ReadInputs(m);
            if (g_helpWanted) {
                Help();
                retrace = g_retraces;
                continue;
            }
            const u64 a = gettime();
            const uint64_t before = m.ran[0] + m.ran[1];
            m.Frame();
            if (m.stopped) break;
            if (m.ran[0] + m.ran[1] - before > most) most = m.ran[0] + m.ran[1] - before;
            const u64 b = gettime();
            DrawPicture(m.lines[100].reg[12] & 1 ? 320 : 256);
            const u64 c = gettime();
            VIDEO_SetNextFramebuffer(g_xfbs[g_cur]);
            VIDEO_Flush();
            SoundPush(m.out, static_cast<float>(48000.0 * 488 * 262 / 7670454));
            if (m.savedChanged && !g_saveNow) m.savedChanged = false, g_saves = m.saved, g_saveNow = true;
            if (m.gunOffX != g_aimX || m.gunOffY != g_aimY) g_aimX = m.gunOffX, g_aimY = m.gunOffY, g_saveAim = true;
            const u64 d = gettime();
            sumRun += b - a;
            sumGpu += c - b;
            sumRest += d - c;
            if (b - a > worstRun) worstRun = b - a;
            if (d - a > worst) worst = d - a;
            if (Us(d - a) > 16600) {
                over++;
                static unsigned told;
                if (n > 60 && told < 200) told++, Log("slow frame %u: %u us = machine %u (%u instructions interpreted), gpu %u, rest %u; %u quads", n, Us(d - a), Us(b - a), static_cast<unsigned>(m.ran[0] + m.ran[1] - before), Us(c - b), Us(d - c), static_cast<unsigned>(GxSegaCdScene().quads));
            }
            quads += GxSegaCdScene().quads;
            if (g_retraces == retrace) VIDEO_WaitVSync();
            const unsigned now = g_retraces;
            if (n && now - retrace > 1) missed += now - retrace - 1;
            retrace = now;
            if (++n % 300 == 0) {
                Log("frame %u: machine %u us (worst %u), gpu %u, rest %u; worst frame %u, %u over, %u refreshes missed; translated code entered %u + %u times, %u + %u instructions interpreted a frame (most %u); %u quads%s; disc: %u reads, slowest %u us, %u failed; aimed %u; audio ring %u, dry %u of %u", n,
                    Us(sumRun) / 300, Us(worstRun), Us(sumGpu) / 300, Us(sumRest) / 300, Us(worst), over, missed,
                    static_cast<unsigned>((m.blocks[0] - blocks[0]) / 300), static_cast<unsigned>((m.blocks[1] - blocks[1]) / 300), static_cast<unsigned>((m.ran[0] - ran[0]) / 300), static_cast<unsigned>((m.ran[1] - ran[1]) / 300), static_cast<unsigned>(most), quads / 300, GxSegaCdScene().shades ? ", SHADOWS WANTED" : "",
                    m.reads - reads, g_disc.worst, g_disc.bad, g_aimed, g_head - g_tail, g_dry, g_blocks);
                ran[0] = m.ran[0], ran[1] = m.ran[1], blocks[0] = m.blocks[0], blocks[1] = m.blocks[1], reads = m.reads, g_disc.worst = 0;
                sumRun = sumGpu = sumRest = worstRun = worst = most = 0;
                over = missed = quads = 0;
                g_flush = true;
            }
        }
        if (m.savedChanged) {
            while (g_saveNow) usleep(5000);
            g_saves = m.saved, g_saveNow = true;
        }
        if (m.stopped) {
            g_hold = false;
            Log("the game stopped at frame %u: %s", n, m.why.c_str());
            WaitHome();
        }
        Log("stopped after %u frames", n);
    } catch (const std::exception &e) {
        g_hold = false;
        Log("the game stopped: %s", e.what());
        WaitHome();
    }
    BackToLauncher();
    WaitHome();
    return nullptr;
}
} // namespace

#ifdef SNATCHER_KIT
extern "C" uint8_t g_genSlot[], g_genSlotEnd[];
#endif
int main() { // (a stack of its own)
#ifdef SNATCHER_KIT // (the translated code came as data: a loader need not have told the instruction cache of it)
    DCFlushRange(g_genSlot, g_genSlotEnd - g_genSlot);
    ICInvalidateRange(g_genSlot, g_genSlotEnd - g_genSlot);
#endif
    lwp_t t;
    void *stack = memalign(32, 512 * 1024);
    LWP_CreateThread(&t, Main, nullptr, stack, 512 * 1024, 64);
    LWP_JoinThread(t, nullptr);
    return 0;
}
