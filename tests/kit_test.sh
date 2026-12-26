#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The builder's way checked without a Wii: the engine (with no window) compiled for PowerPC Linux by gcc with an empty slot, the slot
# filled by the builder, and the result run by qemu beside this computer's own build: every picture must be the same.
#   tests/kit_test.sh DISC.cue [FRAMES]        (needs g++-powerpc-linux-gnu, qemu-user, pip install ziglang; tools/make_gen.sh run first)
set -e
CUE="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; N=${2:-6000}; cd "$(dirname "$0")/.."
T=build/kit_test; mkdir -p $T; F="-std=gnu++20 -O2 -mcpu=750 -G0 -msdata=none -fno-pic -fsigned-char -w -DSPELUNK_CAVE68K -I. -Imachine -Iruntime"
for f in machine/segacd.cpp machine/m68k.cpp runtime/recomp_segacd.cpp runtime/gen_slot.cpp third_party/ymfm_opn.cpp third_party/ymfm_ssg.cpp third_party/ymfm_adpcm.cpp port/headless_segacd.cpp; do echo $f; done |
  xargs -P 4 -I{} sh -c "powerpc-linux-gnu-g++ $F -c {} -o $T/\$(basename {}).o"
powerpc-linux-gnu-g++ -static -no-pie -o $T/engine.elf $T/*.cpp.o
python3 tools/make_kit.py $T/engine.elf $T/engine.elf $T/kit
python3 - "$CUE" $T <<'P'
import os, sys, tempfile
sys.path.insert(0, "builder"); import core
t = sys.argv[2]; w = tempfile.mkdtemp(); g = os.path.join(w, "gen")
assert core.translate(core.Disc(sys.argv[1]).program(), g) == core.SUMS, "sums"
b, used = core.compile_into(g, t + "/kit", w); 
# (Linux runs no code from a data segment unless it is marked so; the Wii does)
import struct
b = bytearray(b); o, = struct.unpack(">I", b[28:32]); z, n = struct.unpack(">2H", b[42:46])
for i in range(n): b[o + i * z + 24:o + i * z + 28] = struct.pack(">I", 7) if b[o + i * z:o + i * z + 4] == b"\0\0\0\1" else b[o + i * z + 24:o + i * z + 28]
open(t + "/filled", "wb").write(b); os.chmod(t + "/filled", 0o755); print("slot used: %d bytes" % used)
P
P="--frames $N --press 1700:S:5 --press 1900:S:5 --press 2100:C:5 --press 2300:C:5 --auto 7"
build/segacd/segacd-headless "$CUE" $P --hashes $T/here.txt | tail -3
qemu-ppc $T/filled "$CUE" $P --hashes $T/ppc.txt | tail -3
cmp $T/here.txt $T/ppc.txt && echo "SAME: $N pictures"
