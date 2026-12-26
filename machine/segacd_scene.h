// SPDX-License-Identifier: GPL-3.0-only
// Snatcher's picture as quads of tiles for the Wii's GX (wii/gx_segacd.cpp), made when the last line has been shown.
//
// Everything is drawn at one depth into a picture whose depth is cleared to far and whose alpha is 0:
//   1. the sprites in the VDP's order, where nothing is yet (the first with a pixel there has it); alpha 1 if in front, else 0
//   2. the planes' tiles in front, A then B, whatever the depth, x (1 - alpha there); alpha becomes 1
//   3. the planes' other tiles, A then B, where nothing is yet
//   4. the background colour, where nothing is yet
// The parts of the picture with other registers, scrolls or palettes ("bands") share no line, so all are in the same lists; only
// another palette makes another Group.
#pragma once

#include "segacd.h"

namespace spelunk {

struct SegaCdQuad {
    int16_t x0, y0, x1, y1;
    uint16_t tile;             // of the VRAM's 2,048
    uint8_t u0, v0, u1, v1;    // in the tile (mirrored: u0 > u1)
};
struct SegaCdScene {
    struct Run { uint32_t first, count; uint8_t line; bool front; };
    struct Group {
        const uint16_t *palette = nullptr;     // 64, as SegaCd::palettes
        std::vector<SegaCdQuad> sprites, planes[2][2][4]; // [behind, in front][B, A][palette line]
        std::vector<Run> runs;                 // the sprites', in order
        struct Back { int16_t y0, y1; uint8_t colour; };
        std::vector<Back> backs;
    };
    std::vector<Group> groups;
    size_t used = 0, quads = 0, bands = 0;
    bool solid[2048];          // (the tile has a pixel)
    uint8_t vram[0x10000] __attribute__((aligned(32))); // the tiles as shown: CI4 blocks of 8 x 8 as GX has them
    uint32_t changed[16];      // a bit for each 128 bytes copied into `vram` since the renderer cleared it
    bool shades = false;       // the game asked for shadows and lights: not drawn here
    void Init() { std::fill(std::begin(solid), std::end(solid), false); std::fill(std::begin(vram), std::end(vram), 0); std::fill(std::begin(changed), std::end(changed), ~0u); }
    void Make(SegaCd &m);
private:
    void Planes(const SegaCd &m, const SegaCd::Line &l, int y0, int y1, Group &g);
    void Sprites(const SegaCd &m, const SegaCd::Line &l, int y0, int y1, Group &g);
};

} // namespace spelunk
