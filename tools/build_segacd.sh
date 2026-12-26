#!/bin/sh
# Snatcher's headless runner (port/headless_segacd.cpp): build/segacd/segacd-headless
set -e
cd "$(dirname "$0")/.."
B=${B:-build/segacd}; mkdir -p $B
F="-std=gnu++20 -O2 -g -w -DSPELUNK_CAVE68K -I. -Imachine -Iruntime"
G=work/snatcher/gen; if [ -f $G/native_table.cpp ]; then GEN=$(ls $G/*.cpp); F="$F -I$G"; else GEN="runtime/no_blocks68k.cpp runtime/no_segacd_sums.cpp"; fi
O=""
for f in machine/segacd.cpp machine/m68k.cpp runtime/recomp_segacd.cpp $GEN third_party/ymfm_opn.cpp third_party/ymfm_ssg.cpp third_party/ymfm_adpcm.cpp port/headless_segacd.cpp $X; do
  o=$B/$(basename $f).o; { [ -f $o ] && [ $o -nt $f ] && [ $o -nt machine/segacd.h ]; } || ${CXX:-g++} $F -c $f -o $o; O="$O $o"
done
${CXX:-g++} -o $B/segacd-headless $O
