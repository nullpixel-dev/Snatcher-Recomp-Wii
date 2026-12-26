// SPDX-License-Identifier: GPL-3.0-only
// Snatcher's scene (machine/segacd_scene.h) drawn by the Wii's GX: the Mega Drive's tiles are CI4 blocks as GX has them, so the
// video RAM itself is the texture. The CPU makes no pixel.
#include "gx_segacd.h"

#include <gccore.h>
#include <malloc.h>
#include <string.h>
#include <new>

using spelunk::SegaCdQuad;
using spelunk::SegaCdScene;

namespace {
enum { kSets = 4, kSheetW = 256, kSheetH = 512 }; // (2,048 tiles, 32 across)
SegaCdScene *g_scene;
uint16_t *g_pal; // kMost sets of 4 lines of 16
enum { kMost = 224 };
GXTexObj g_sheet[4]; // one for each palette line's TLUT
const uint16_t kClear = 0;

inline void Vertex(s16 x, s16 y, u16 u, u16 v) {
    GX_Position2s16(x, y);
    GX_TexCoord2u16(u, v);
}
inline void Tile(const SegaCdQuad &q) { // (texture coordinates in 1/512: a pixel is 2 across, 1 down)
    const u16 u = static_cast<u16>((q.tile & 31) * 8), v = static_cast<u16>((q.tile >> 5) * 8);
    const u16 u0 = static_cast<u16>((u + q.u0) * 2), u1 = static_cast<u16>((u + q.u1) * 2), v0 = static_cast<u16>(v + q.v0), v1 = static_cast<u16>(v + q.v1);
    Vertex(q.x0, q.y0, u0, v0);
    Vertex(q.x1, q.y0, u1, v0);
    Vertex(q.x1, q.y1, u1, v1);
    Vertex(q.x0, q.y1, u0, v1);
}
inline u16 Colour(uint16_t c) { // 0000BBB0GGG0RRR0 to RGB5A3, opaque: 0 to 7 as 0 to 31
    auto five = [](unsigned v) { return (v * 36) >> 3; };
    return static_cast<u16>(0x8000 | five(c >> 1 & 7) << 10 | five(c >> 5 & 7) << 5 | five(c >> 9 & 7));
}
void CopyOut(void *to, int w) {
    static u8 flat[7] = {0, 0, 21, 22, 21, 0, 0}; // (no filter between lines)
    GX_SetCopyFilter(GX_FALSE, nullptr, GX_FALSE, flat);
    GX_SetTexCopySrc(0, 0, static_cast<u16>(w), 224);
    GX_SetTexCopyDst(static_cast<u16>(w), 224, GX_TF_RGB565, GX_FALSE);
    GX_CopyTex(to, GX_FALSE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
}
} // namespace

const SegaCdScene &GxSegaCdScene() { return *g_scene; }

bool GxSegaCdInit() {
    void *p = memalign(32, sizeof(SegaCdScene));
    g_pal = static_cast<uint16_t *>(memalign(32, kMost * 128));
    if (!p || !g_pal) return false;
    g_scene = new (p) SegaCdScene;
    g_scene->Init();
    for (int l = 0; l < 4; l++) {
        GX_InitTexObjCI(&g_sheet[l], g_scene->vram, kSheetW, kSheetH, GX_TF_CI4, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0 + l);
        GX_InitTexObjFilterMode(&g_sheet[l], GX_NEAR, GX_NEAR);
    }
    return true;
}

void GxSegaCdMake(spelunk::SegaCd &m) {
    g_scene->Make(m);
    for (int k = 0; k < 16; k++) { // (4 KB each; a bit is four tiles)
        if (!g_scene->changed[k]) continue;
        DCFlushRange(g_scene->vram + k * 4096, 4096);
        g_scene->changed[k] = 0;
    }
    if (g_scene->used > kMost) g_scene->used = kMost;
    for (size_t i = 0; i < g_scene->used; i++) {
        uint16_t *to = g_pal + i * 64;
        for (int c = 0; c < 64; c++) to[c] = c & 15 ? Colour(g_scene->groups[i].palette[c]) : kClear;
    }
    DCFlushRange(g_pal, g_scene->used * 128);
}

void GxSegaCdRender(void *texbuf, int width) {
    GX_InvalidateTexAll();
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XY, GX_S16, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_U16, 9);
    Mtx44 proj;
    guOrtho(proj, 0, 224, 0, width, -1, 1);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    GX_SetViewport(0, 0, width, 224, 0, 1);
    GX_SetScissor(0, 0, static_cast<u32>(width), 224);
    GX_SetNumTexGens(1);
    GX_SetNumTevStages(1);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_TRUE);
    GX_SetZCompLoc(GX_FALSE); // (a clear texel must not write its depth)
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    for (size_t i = 0; i < g_scene->used; i++) {
        const SegaCdScene::Group &g = g_scene->groups[i];
        for (int l = 0; l < 4; l++) {
            GXTlutObj t;
            GX_InitTlutObj(&t, g_pal + i * 64 + l * 16, GX_TL_RGB5A3, 16);
            GX_LoadTlut(&t, GX_TLUT0 + l);
        }
        int line = -1;
        auto use = [&](int l) { if (l != line) GX_LoadTexObj(&g_sheet[line = l], GX_TEXMAP0); };
        auto draw = [&](const SegaCdQuad *q, size_t n) {
            while (n) {
                const size_t k = n > 8000 ? 8000 : n;
                GX_Begin(GX_QUADS, GX_VTXFMT1, static_cast<u16>(k * 4));
                for (size_t j = 0; j < k; j++) Tile(*q++);
                GX_End();
                n -= k;
            }
        };
        GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
        GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
        // 1. the sprites
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        GX_SetZMode(GX_TRUE, GX_LESS, GX_TRUE);
        for (const auto &r : g.runs) {
            GX_SetDstAlpha(GX_TRUE, r.front ? 255 : 0);
            use(r.line);
            draw(g.sprites.data() + r.first, r.count);
        }
        GX_SetDstAlpha(GX_FALSE, 0);
        // 2. what of the planes is in front; 3. the rest of them
        for (int front = 1; front >= 0; front--) {
            if (front) {
                GX_SetBlendMode(GX_BM_BLEND, GX_BL_INVDSTALPHA, GX_BL_DSTALPHA, GX_LO_CLEAR);
                GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
            } else {
                GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
                GX_SetZMode(GX_TRUE, GX_LESS, GX_TRUE);
            }
            for (int p = 1; p >= 0; p--)
                for (int l = 0; l < 4; l++) {
                    const auto &q = g.planes[front][p][l];
                    if (!q.empty()) use(l), draw(q.data(), q.size());
                }
        }
        // 4. the background
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
        use(0);
        for (const auto &b : g.backs) {
            const uint16_t c = g.palette[b.colour];
            const GXColor k = {static_cast<u8>((c >> 1 & 7) * 36), static_cast<u8>((c >> 5 & 7) * 36), static_cast<u8>((c >> 9 & 7) * 36), 255};
            GX_SetTevColor(GX_TEVREG0, k);
            GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
            Vertex(0, b.y0, 0, 0);
            Vertex(static_cast<s16>(width), b.y0, 0, 0);
            Vertex(static_cast<s16>(width), b.y1, 0, 0);
            Vertex(0, b.y1, 0, 0);
            GX_End();
        }
    }
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    CopyOut(texbuf, width);
}
