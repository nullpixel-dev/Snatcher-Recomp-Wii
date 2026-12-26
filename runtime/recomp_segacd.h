// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "native68k.h"
namespace spelunk {
NativeFn SegaCdCode(bool sub, uint32_t pc);                // the translated routine with a block that starts there, or none
uint32_t SegaCdSum(bool sub, const uint8_t *memory);       // the sum of the code the blocks were made from, as it is in memory now
extern const uint32_t kSegaCdSums[2];                      // and as it was when it was translated (main, sub)
bool SegaCdWaits(M68K &c, uint32_t address);               // a place where the code waits (machine/segacd.cpp)
} // namespace spelunk
