// SPDX-License-Identifier: GPL-3.0-only
#include "segacd_scene.h"

#include <algorithm>
#include <cstring>

namespace spelunk {
namespace {
inline unsigned Get16(const uint8_t *p) { return static_cast<unsigned>(p[0] << 8 | p[1]); }
bool Same(const SegaCd::Line &a, const SegaCd::Line &b) {
    if (a.palette != b.palette || std::memcmp(a.reg, b.reg, sizeof a.reg) || a.scroll[0] != b.scroll[0] || a.scroll[1] != b.scroll[1]) return false;
    return !std::memcmp(a.vsram, b.vsram, a.reg[11] & 4 ? sizeof a.vsram : 4);
}
} // namespace

void SegaCdScene::Make(SegaCd &m) {
    for (int k = 0; k < 64; k++) {
        for (uint32_t bits = m.tileDirty[k]; bits; bits &= bits - 1) {
            const int t = k * 32 + __builtin_ctz(bits);
            uint32_t w[8];
            std::memcpy(w, m.vram + t * 32, 32);
            std::memcpy(vram + t * 32, w, 32);
            solid[t] = (w[0] | w[1] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]) != 0;
            changed[t >> 7] |= 1u << (t >> 2 & 31);
        }
        m.tileDirty[k] = 0;
    }
    used = quads = bands = 0;
    int palette = -1;
    for (int y = 0; y < SegaCd::kHeight;) {
        const SegaCd::Line &l = m.lines[y];
        int e = y + 1;
        while (e < SegaCd::kHeight && Same(l, m.lines[e])) e++;
        bands++;
        if (l.palette != palette) {
            palette = l.palette;
            if (used == groups.size()) groups.emplace_back();
            Group &g = groups[used++];
            g.palette = m.palettes.data() + palette * 64;
            g.sprites.clear(), g.runs.clear(), g.backs.clear();
            for (auto &f : g.planes) for (auto &p : f) for (auto &q : p) q.clear();
        }
        Group &g = groups[used - 1];
        g.backs.push_back({static_cast<int16_t>(y), static_cast<int16_t>(e), static_cast<uint8_t>(l.reg[7] & 63)});
        if (l.reg[12] & 8) shades = true;
        if (l.reg[1] & 0x40) Planes(m, l, y, e, g), Sprites(m, l, y, e, g);
        y = e;
    }
    for (size_t k = 0; k < used; k++) {
        quads += groups[k].sprites.size();
        for (auto &f : groups[k].planes) for (auto &p : f) for (auto &q : p) quads += q.size();
    }
}

void SegaCdScene::Planes(const SegaCd &m, const SegaCd::Line &l, int y0, int y1, Group &g) {
    const uint8_t *reg = l.reg;
    const int w = reg[12] & 1 ? 320 : 256;
    static const int sizes[4] = {32, 64, 32, 128};
    const int pw = sizes[reg[16] & 3], ph = sizes[reg[16] >> 4 & 3];
    // a piece of a plane: from (x0, y0) to (x1, y1) of the screen, whose (x0, y0) is (px, py) of its map
    auto piece = [&](int plane, uint32_t names, int wide, int tall, int x0, int y0, int x1, int y1, int px, int py) {
        for (int y = y0; y < y1;) {
            const int row = (py + y - y0) & (tall * 8 - 1), r = row & 7, h = std::min(8 - r, y1 - y);
            for (int x = x0; x < x1;) {
                const int col = (px + x - x0) & (wide * 8 - 1), c = col & 7, n = std::min(8 - c, x1 - x);
                const unsigned name = Get16(m.vram + ((names + static_cast<uint32_t>((row >> 3) * wide + (col >> 3)) * 2) & 0xFFFE));
                if (solid[name & 0x7FF]) {
                    SegaCdQuad q{static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(x + n), static_cast<int16_t>(y + h), static_cast<uint16_t>(name & 0x7FF)};
                    const bool fx = name & 0x800, fy = name & 0x1000;
                    q.u0 = static_cast<uint8_t>(fx ? 8 - c : c), q.u1 = static_cast<uint8_t>(fx ? 8 - c - n : c + n);
                    q.v0 = static_cast<uint8_t>(fy ? 8 - r : r), q.v1 = static_cast<uint8_t>(fy ? 8 - r - h : r + h);
                    g.planes[name >> 15][plane][name >> 13 & 3].push_back(q);
                }
                x += n;
            }
            y += h;
        }
    };
    auto scrolled = [&](int plane, int x0, int x1, int y0, int y1) {
        if (x0 >= x1 || y0 >= y1) return;
        const uint32_t names = plane ? (reg[2] & 0x38u) << 10 : (reg[4] & 7u) << 13;
        const int across = l.scroll[plane ? 0 : 1];
        if (!(reg[11] & 4)) {
            piece(plane, names, pw, ph, x0, y0, x1, y1, x0 - across, y0 + (l.vsram[!plane] & 0x3FF));
            return;
        }
        for (int x = x0; x < x1;) { // (columns of 16 with their own scroll)
            const int e = std::min((x | 15) + 1, x1);
            piece(plane, names, pw, ph, x, y0, e, y1, x - across, y0 + (l.vsram[(x >> 4) * 2 + !plane] & 0x3FF));
            x = e;
        }
    };
    scrolled(0, 0, w, y0, y1);
    // A, and the window in its place
    const int wh = std::min((reg[17] & 31) * 16, w), wv = (reg[18] & 31) * 8;
    const bool right = reg[17] & 0x80, down = reg[18] & 0x80;
    const uint32_t names = (reg[3] & (w == 320 ? 0x3Cu : 0x3Eu)) << 10;
    const int wide = w == 320 ? 64 : 32;
    auto window = [&](int x0, int x1, int a, int b) { if (x0 < x1 && a < b) piece(1, names, wide, 32, x0, a, x1, b, x0, a); };
    const int cut = std::clamp<int>(wv, y0, y1);
    if (down) window(0, w, cut, y1); else window(0, w, y0, cut);
    const int a = down ? y0 : cut, b = down ? cut : y1;
    if (right) window(wh, w, a, b), scrolled(1, 0, wh, a, b);
    else window(0, wh, a, b), scrolled(1, wh, w, a, b);
}

void SegaCdScene::Sprites(const SegaCd &m, const SegaCd::Line &l, int y0, int y1, Group &g) {
    const int w = l.reg[12] & 1 ? 320 : 256, most = w == 320 ? 80 : 64;
    const uint32_t list = (l.reg[5] & (w == 320 ? 0x7Eu : 0x7Fu)) << 9;
    uint8_t left[SegaCd::kHeight]; // sprites a line may still have; 0: no more
    int16_t cells[SegaCd::kHeight]; // and their tiles
    bool any[SegaCd::kHeight] = {};
    std::memset(left, w == 320 ? 20 : 16, sizeof left);
    for (int y = y0; y < y1; y++) cells[y] = static_cast<int16_t>(w / 8);
    for (int i = 0, n = 0; n < most; n++) {
        const uint8_t *s = m.vram + ((list + static_cast<uint32_t>(i) * 8) & 0xFFF8);
        const int sy = static_cast<int>(Get16(s) & 0x3FF) - 128, high = ((s[2] & 3) + 1) * 8, wide = (s[2] >> 2 & 3) + 1;
        const int sx = static_cast<int>(Get16(s + 6) & 0x1FF) - 128;
        const unsigned name = Get16(s + 4);
        const int top = std::max(sy, y0), end = std::min(sy + high, y1);
        for (int y = top; y < end;) { // (a stretch of lines in one row of tiles that show as many of them)
            const int row = y - sy;
            int show = -1, e = y;
            for (; e < end && (e - sy) >> 3 == row >> 3; e++) {
                const bool masks = sx == -128 && any[e];
                const int here = left[e] && !masks ? std::min<int>(wide, cells[e]) : 0;
                if (show >= 0 && here != show) break;
                show = here;
                if (!left[e]) continue;
                any[e] = true;
                cells[e] = static_cast<int16_t>(cells[e] - here);
                left[e] = masks || !cells[e] ? 0 : static_cast<uint8_t>(left[e] - 1);
            }
            const bool fx = name & 0x800, fy = name & 0x1000, front = name & 0x8000;
            const int k = row >> 3, r = row & 7, h = e - y;
            for (int c = 0; c < show; c++) {
                const int x = sx + c * 8;
                if (x <= -8 || x >= w) continue;
                const unsigned tile = (name + static_cast<unsigned>((fx ? wide - 1 - c : c) * (high / 8) + (fy ? high / 8 - 1 - k : k))) & 0x7FF;
                if (!solid[tile]) continue;
                const uint8_t line = name >> 13 & 3;
                if (g.runs.empty() || g.runs.back().line != line || g.runs.back().front != front) g.runs.push_back({static_cast<uint32_t>(g.sprites.size()), 0, line, front});
                g.runs.back().count++;
                g.sprites.push_back({static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(x + 8), static_cast<int16_t>(e), static_cast<uint16_t>(tile),
                    static_cast<uint8_t>(fx ? 8 : 0), static_cast<uint8_t>(fy ? 8 - r : r), static_cast<uint8_t>(fx ? 0 : 8), static_cast<uint8_t>(fy ? 8 - r - h : r + h)});
            }
            y = e;
        }
        i = s[3] & 0x7F;
        if (!i) break;
    }
}

} // namespace spelunk
