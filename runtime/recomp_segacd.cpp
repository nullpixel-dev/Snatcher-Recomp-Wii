// SPDX-License-Identifier: GPL-3.0-only
// Snatcher's translated 68000 code (work/snatcher/gen: tools/translate_segacd.sh), for both of the Mega CD's processors: the
// sub CPU's program is below 80000, the main CPU's from FF0000 on, so one set of tables holds the two. In place of
// recomp68k.cpp, whose tables are by address from 0.
#include "recomp_segacd.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace spelunk {
namespace {
constexpr uint32_t kSubEnd = 0x1C000, kMainFrom = 0xFF0000, kMainEnd = 0xFF7000; // (where there is translated code)
NativeFn g_sub[kSubEnd / 2], g_main[(kMainEnd - kMainFrom) / 2];
bool g_made;
void MakeTables() {
    g_made = true;
    for (size_t n = 0; n < kNativeCode.entryCount; n++) {
        const NativeEntry &e = kNativeCode.entries[n];
        if (e.address < 0x6000) continue;
        if (e.address < kSubEnd) g_sub[e.address / 2] = e.fn;
        else if (e.address - kMainFrom < kMainEnd - kMainFrom) g_main[(e.address - kMainFrom) / 2] = e.fn;
    }
}
} // namespace

NativeFn SegaCdCode(bool sub, uint32_t pc) {
    if (pc & 1) return nullptr;
    if (sub) return pc < kSubEnd ? g_sub[pc / 2] : nullptr;
    pc = (pc & 0xFFFFFF) - kMainFrom;
    return pc < kMainEnd - kMainFrom ? g_main[pc / 2] : nullptr;
}
// The program in memory is the one that was translated: a sum of all the words the blocks cover
uint32_t SegaCdSum(bool sub, const uint8_t *memory) {
    if (!g_made) MakeTables();
    uint32_t s = 0;
    for (size_t n = 0; n < kNativeCode.rangeCount; n++) {
        const NativeRange &r = kNativeCode.ranges[n];
        if (r.start < 0x6000 || (r.start < kSubEnd) != sub) continue; // (below: the BIOS's stand-ins)
        for (uint32_t at = r.start, e = r.end; at < e; at += 2) {
            const uint8_t *p = memory + (sub ? at : at & 0xFFFF);
            s = s * 31 + (static_cast<uint32_t>(p[0]) << 8 | p[1]);
        }
    }
    return s;
}

bool HasNativeCode() { return kNativeCode.entryCount != 0; }
bool RunHook(M68K &c, uint32_t address) { return SegaCdWaits(c, address); }
namespace native {
    void NotHere(M68K &c, uint32_t routine) {
        fprintf(stderr, "translated routine %06X entered at %06X, where it has no block\n", static_cast<unsigned>(routine), static_cast<unsigned>(c.pc));
        abort();
    }
    uint32_t BusRead8(M68K &c, uint32_t address) { return c.bus.Read8(address); }
    uint32_t BusRead16(M68K &c, uint32_t address) { return c.bus.Read16(address); }
    void BusWrite8(M68K &c, uint32_t address, uint32_t value) { c.bus.Write8(address, static_cast<uint8_t>(value)); }
    void BusWrite16(M68K &c, uint32_t address, uint32_t value) { c.bus.Write16(address, static_cast<uint16_t>(value)); }
} // namespace native
} // namespace spelunk
