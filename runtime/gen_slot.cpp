// SPDX-License-Identifier: GPL-3.0-only
// The slot (gen_slot.h), as it is until the builder fills it: no translated code, and sums that never match, so that the
// interpreter runs everything. Its first 32 bytes are kNativeCode, the next 32 kSegaCdSums. Compile without link-time optimization.
#include "gen_slot.h"
#ifndef SLOT_BYTES
#define SLOT_BYTES 2359296
#endif
#define TEXT2(x) #x
#define TEXT(x) TEXT2(x)
asm(".section .data.genslot,\"aw\",@progbits\n"
    ".balign 32\n"
    ".globl g_genSlot\n"
    "g_genSlot:\n"
    ".globl _ZN7spelunk11kNativeCodeE\n"
    "_ZN7spelunk11kNativeCodeE:\n"
    ".space 32\n"
    ".globl _ZN7spelunk11kSegaCdSumsE\n"
    "_ZN7spelunk11kSegaCdSumsE:\n"
    ".long 1, 1\n"
    ".space 24\n"
    ".space " TEXT(SLOT_BYTES) " - 64\n"
    ".globl g_genSlotEnd\n"
    "g_genSlotEnd:\n"
    ".previous\n");
extern "C" __attribute__((used)) const spelunk::SlotAbi g_slotAbi = SNATCHER_SLOT_ABI;
