// SPDX-License-Identifier: GPL-3.0-only
// The builder's way (builder/): the engine is compiled once, with no game code in it, and keeps a place for the translated code
// (the slot), which the builder fills on the player's own computer. This says how the two must agree.
#pragma once
#include "native68k.h"
namespace spelunk {
constexpr uint32_t kSlotVersion = 1;
// the layout of the CPU's state as each of the two compilers has it: the builder compares them
struct SlotAbi { uint32_t version, size, pc, flagC, supervisor, cycles, budget, ram, rom, bus, depth; };
#define SNATCHER_SLOT_ABI { spelunk::kSlotVersion, sizeof(spelunk::M68K), offsetof(spelunk::M68K, pc), offsetof(spelunk::M68K, flagC), \
    offsetof(spelunk::M68K, supervisor), offsetof(spelunk::M68K, cycles), offsetof(spelunk::M68K, budget), offsetof(spelunk::M68K, ram), \
    offsetof(spelunk::M68K, rom), offsetof(spelunk::M68K, bus), offsetof(spelunk::M68K, depth) }
} // namespace spelunk
