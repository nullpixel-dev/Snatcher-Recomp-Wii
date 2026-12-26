#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""What the builder needs to know of a compiled engine: make_kit.py ENGINE.elf ENGINE.dol|ENGINE.elf OUT_DIR
Writes OUT_DIR/engine.bin (the program, with the empty slot of runtime/gen_slot.cpp) and OUT_DIR/kit.json."""
import json, os, shutil, struct, sys

NEEDED = """_ZN7spelunk4M68K4ReadEjj _ZN7spelunk4M68K5Pop16Ev _ZN7spelunk4M68K9InterpretEj _ZN7spelunk7RunHookERNS_4M68KEj
_ZN7spelunk6native7NotHereERNS_4M68KEj _ZN7spelunk6native8BusRead8ERNS_4M68KEj _ZN7spelunk6native9BusRead16ERNS_4M68KEj
_ZN7spelunk6native9BusWrite8ERNS_4M68KEjj _ZN7spelunk6native10BusWrite16ERNS_4M68KEjj memcpy memset memmove""".split()


def sections(b):
    assert b[:6] == b"\x7fELF\x01\x02", "not a 32-bit big-endian ELF"
    off, = struct.unpack(">I", b[32:36]); size, n, _ = struct.unpack(">3H", b[46:52])
    return [struct.unpack(">10I", b[off + i * size:off + i * size + 40]) for i in range(n)]


def symbols(b):
    out = {}
    s = sections(b)
    for h in s:
        if h[1] != 2: continue
        names = s[h[6]][4]
        for i in range(h[5] // 16):
            n, value, _, _, _, where = struct.unpack(">IIIBBH", b[h[4] + 16 * i:h[4] + 16 * i + 16])
            if where: out[b[names + n:b.index(b"\0", names + n)].decode()] = value
    return out


def elf_offset(b, address):
    for h in sections(b):
        if h[1] == 1 and h[2] & 2 and h[3] <= address < h[3] + h[5]: return h[4] + address - h[3]
    raise SystemExit("%08X is in no section" % address)


def dol_offset(b, address):
    w = struct.unpack(">54I", b[:216])
    for i in range(18):
        if w[36 + i] and w[18 + i] <= address < w[18 + i] + w[36 + i]: return w[i] + address - w[18 + i]
    raise SystemExit("%08X is in no part of the .dol" % address)


def main():
    if sys.argv[1:] == ["--needed"]: return print(" ".join(NEEDED + ["g_genSlot", "g_slotAbi"]))
    elf_path, program, out = sys.argv[1:4]
    elf = open(elf_path, "rb").read(); prog = open(program, "rb").read(); syms = symbols(elf)
    missing = [s for s in NEEDED if s not in syms]
    if missing: raise SystemExit("the engine lacks: " + " ".join(missing))
    slot = syms["g_genSlot"]; size = syms["g_genSlotEnd"] - slot
    at = (elf_offset if prog[:4] == b"\x7fELF" else dol_offset)(prog, slot)
    if any(prog[at + 64:at + size]): raise SystemExit("the slot is not empty: this engine has game code in it")
    a = elf_offset(elf, syms["g_slotAbi"])
    os.makedirs(out, exist_ok=True)
    shutil.copyfile(program, os.path.join(out, "engine.bin"))
    json.dump({"slot": slot, "slot_size": size, "slot_offset": at, "abi": list(struct.unpack(">11I", elf[a:a + 44])),
               "symbols": {s: syms[s] for s in NEEDED}}, open(os.path.join(out, "kit.json"), "w"), indent=1)
    print("kit: slot %08X, %d bytes, in %s" % (slot, size, out))


if __name__ == "__main__": main()
