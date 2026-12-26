// SPDX-License-Identifier: GPL-3.0-only
// Snatcher with no window: segacd-headless disc.cue --frames N [--press frame:buttons:frames ...] [--shots every dir] [--hashes f] [--wav f]
#include "machine/segacd.h"
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
using namespace spelunk;
struct Image : CdSource {
    FILE *f = nullptr;
    bool Open(const char *cue) {
        FILE *c = fopen(cue, "r"); if (!c) return false;
        std::string dir(cue); dir = dir.find('/') == std::string::npos ? "" : dir.substr(0, dir.rfind('/') + 1);
        char l[512]; int n = 0; bool audio = false;
        while (fgets(l, sizeof l, c)) {
            int i, m, s, r; const char *q = strchr(l, '"');
            if (strstr(l, "FILE") && q) { std::string b(q + 1); f = fopen((dir + b.substr(0, b.find('"'))).c_str(), "rb"); }
            else if (sscanf(l, " TRACK %d", &n) == 1) audio = strstr(l, "AUDIO");
            else if (sscanf(l, " INDEX %d %d:%d:%d", &i, &m, &s, &r) == 4) { const uint32_t a = (m * 60 + s) * 75 + r; if (i == 0 && !tracks.empty()) tracks.back().end = a; if (i == 1) { if (!tracks.empty() && !tracks.back().end) tracks.back().end = a; tracks.push_back({a, 0, audio}); } }
        }
        fclose(c); if (!f || tracks.empty()) return false;
        fseek(f, 0, SEEK_END); tracks.back().end = ftell(f) / 2352; return true;
    }
    bool ReadData(uint32_t l, uint8_t *t) override { fseek(f, long(l) * 2352 + 16, SEEK_SET); return fread(t, 1, 2048, f) == 2048; }
    bool ReadAudio(uint32_t l, uint8_t *t) override { fseek(f, long(l) * 2352, SEEK_SET); return fread(t, 1, 2352, f) == 2352; }
};
#ifndef HEADLESS_AS_LIB
void (*g_shown)(SegaCd &); // (a check of what is made when the last line has been shown)
int main(int argc, char **argv) {
    static Image cd; if (!cd.Open(argv[1])) return printf("no disc\n"), 1;
    static SegaCd m(cd); std::string p; m.software = true; m.log = [](const char *t) { printf("[%s]\n", t); };
    if (!m.Reset(&p)) return printf("%s\n", p.c_str()), 1;
    bool dump = false; int atX = -1, atY = 0, seed = 0, aim = 0, from = 0, wantedAt = 0; const char *save = nullptr; uint32_t rnd = 0; uint8_t held = 0; int frames = 600, every = 0; const char *dir = ".", *hashes = nullptr, *wav = nullptr; struct P { int at, n; uint8_t b; }; std::vector<P> press;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--frames") frames = atoi(argv[++i]);
        else if (a == "--shots") every = atoi(argv[++i]), dir = argv[++i];
        else if (a == "--hashes") hashes = argv[++i];
        else if (a == "--wav") wav = argv[++i];
        else if (a == "--auto") seed = atoi(argv[++i]);
        else if (a == "--save") { save = argv[++i]; if (FILE *g = fopen(save, "rb")) { static uint8_t e[16384]; const size_t n = fread(e, 1, sizeof e, g); fclose(g); m.LoadSaved(e, n); } }
        else if (a == "--aim") aim = atoi(argv[++i]);
        else if (a == "--from") from = atoi(argv[++i]);
        else if (a == "--mute") m.mute = atoi(argv[++i]);
        else if (a == "--gun") m.gun = true;
        else if (a == "--gunset") m.gunSet = 1;
        else if (a == "--at") sscanf(argv[++i], "%d,%d", &atX, &atY);
        else if (a == "--press") { P q{}; char b[16]; sscanf(argv[++i], "%d:%15[^:]:%d", &q.at, b, &q.n); for (char *c = b; *c; c++) q.b |= 1 << (strchr("UDLRBCAS", *c) - "UDLRBCAS"); press.push_back(q); }
    }
    static uint32_t census[0x48000]; if (getenv("INTERPRET")) m.translated = false; if (getenv("DUMP")) dump = true; if (getenv("CENSUS")) m.census = census; if (getenv("NODRAW")) m.software = false;
    uint64_t was[2] = {}, most[2] = {}, sum[2] = {}; int mostAt[2] = {};
    FILE *h = hashes ? fopen(hashes, "w") : nullptr, *w = wav ? fopen(wav, "wb") : nullptr;
    std::vector<uint32_t> misses; if (getenv("MISSES")) m.misses = &misses;
    m.shown = g_shown;
    for (int f = 0; f < frames; f++) {
        m.pad = 0; for (auto &q : press) if (f >= q.at && f < q.at + q.n) m.pad |= q.b;
        if (seed && f >= 2600) { // (made-up play: now a direction or a button for a moment, the dialogue hurried along)
            if (f == 2600) rnd = seed * 2654435761u;
            const int t = f % 24;
            if (t == 0) { rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5; const unsigned k = rnd >> 8 & 15; held = f < 9000 ? 128 : k < 3 ? 1 : k < 6 ? 2 : k == 6 ? 4 : k == 7 ? 8 : k == 8 ? 16 : k == 9 && seed >= 100 ? 128 : 32; m.gunX = rnd >> 12 & 255, m.gunY = (rnd >> 20 & 255) % 224; }
            m.pad |= t < 4 ? held : 0; m.gunOn = m.gun; m.gunTrigger = m.gun && t >= 8 && t < 12;
        }
        if (getenv("NODRAW")) m.software = every && f >= from && f % every == 0;
        if (aim && f >= aim) { const int c = (f - aim) / 40 % 9; m.gunOn = true, m.gunSet = 1, m.gunStart = f == aim + 4, m.gunX = 60 + c % 3 * 68, m.gunY = 24 + c / 3 * 48, m.gunTrigger = (f - aim) % 40 >= 10 && (f - aim) % 40 < 20; m.pad = 0; if (atX >= 0) m.gunX = atX, m.gunY = atY, m.gunStart = false; if (getenv("MISS") && f >= 2150) m.gunX += 14, m.gunY -= 9; }
        m.Frame();
        if (m.GunWanted()) { if (!wantedAt) printf("the gun is looked at from frame %d\n", f); wantedAt = f; } else if (wantedAt) printf("to frame %d\n", wantedAt), wantedAt = 0;
        if (save && m.savedChanged) { m.savedChanged = false; printf("saved at %d: %zu bytes\n", f, m.saved.size()); FILE *g = fopen(save, "wb"); fwrite(m.saved.data(), 1, m.saved.size(), g); fclose(g); }
        for (int k = 0; k < 2; k++) { const uint64_t n = m.ran[k] - was[k]; was[k] = m.ran[k]; sum[k] += n; if (n > most[k]) most[k] = n, mostAt[k] = f; }
        if (getenv("STATES") && f >= from) printf("%d %s\n", f, m.State().c_str());
        if (misses.size() > 1000000) std::sort(misses.begin(), misses.end()), misses.erase(std::unique(misses.begin(), misses.end()), misses.end());
        if (m.stopped) { printf("stopped: %s\n", m.why.c_str()); break; }
        if (h) { uint64_t x = 14695981039346656037ull; for (auto &r : m.picture) for (uint16_t c : r) x = (x ^ c) * 1099511628211ull; fprintf(h, "%d %016llx\n", f, (unsigned long long)x); }
        if (w) fwrite(m.out.data(), 2, m.out.size(), w);
        if (every && f >= from && f % every == 0) { char n[256]; snprintf(n, sizeof n, "%s/f%05d.ppm", dir, f); FILE *o = fopen(n, "wb"); fprintf(o, "P6 %d 224 255\n", m.Width()); for (int y = 0; y < 224; y++) for (int x = 0; x < m.Width(); x++) { const int c = m.picture[y][x]; for (int k = 1; k < 10; k += 4) { int v = (c >> k & 7) * 36; if (c & 0x4000) v /= 2; if (c & 0x8000) v = v / 2 + 126; fputc(v, o); } } fclose(o); }
    }
    if (m.misses) { std::sort(misses.begin(), misses.end()); misses.erase(std::unique(misses.begin(), misses.end()), misses.end()); FILE *g = fopen(getenv("MISSES"), "w"); for (uint32_t a : misses) if ((a >= 0x6000 && a < 0x1B000) || (a >= 0xFF0584 && a < 0xFF6800)) fprintf(g, "%06X\n", a); fclose(g); }
    if (dump) { std::vector<uint8_t> v(0x1000000); memcpy(v.data(), m.prg, 0x80000); memcpy(&v[0xFF0000], m.mainRam, 0x10000); FILE *g = fopen(getenv("DUMP"), "wb"); fwrite(v.data(), 1, v.size(), g); fclose(g); }
    if (m.census) for (int k = 0; k < 2; k++) { std::vector<std::pair<uint32_t, uint32_t>> v; for (int i = k ? 0 : 0x40000; i < (k ? 0x40000 : 0x48000); i++) if (census[i]) v.push_back({census[i], k ? i * 2 : 0xFF0000 + (i - 0x40000) * 2}); std::sort(v.rbegin(), v.rend()); printf("%s:", k ? "sub" : "main"); for (size_t i = 0; i < 40 && i < v.size(); i++) printf(" %x:%.1f%%", v[i].second, 100.0 * v[i].first / m.ran[k]); printf("  (%zu places)\n", v.size()); }
    if (const char *cf = getenv("CENSUSFILE")) { FILE *g = fopen(cf, "wb"); fwrite(census, 4, 0x48000, g); fclose(g); }
    printf("%s\n", m.State().c_str());
    printf("translated code gone into %llu + %llu times a frame\n", (unsigned long long)(m.blocks[0] / m.frames), (unsigned long long)(m.blocks[1] / m.frames));
    printf("instructions a frame: main %llu (most %llu at %d), sub %llu (most %llu at %d)\n", (unsigned long long)(sum[0] / m.frames), (unsigned long long)most[0], mostAt[0], (unsigned long long)(sum[1] / m.frames), (unsigned long long)most[1], mostAt[1]);
    printf("%llu frames, %u reads; main at %06X, sub at %06X\n", (unsigned long long)m.frames, m.reads, m.main->pc & 0xFFFFFF, m.sub->pc & 0xFFFFFF);
    return 0;
}
#endif
