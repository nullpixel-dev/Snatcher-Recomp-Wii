#!/bin/sh
# The game's two programs, taken from YOUR disc and turned into C++ (work/snatcher/gen): tools/make_gen.sh DISC.cue
# What it writes is made from the game: it is for you alone. Never commit it (work/ is in .gitignore).
set -e
CUE=${1:?usage: tools/make_gen.sh DISC.cue}
[ -f "$CUE" ] || { echo "no such file: $CUE"; exit 1; }
CUE="$(cd "$(dirname "$CUE")" && pwd)/$(basename "$CUE")"
cd "$(dirname "$0")/.."
W=work/snatcher; H=build/segacd/segacd-headless
rm -rf $W/gen $W/program.bin; mkdir -p $W
cp data/entries.txt data/waits.txt $W/
tools/build_segacd.sh
# played by the interpreter until both programs are in memory, then written out
NODRAW=1 INTERPRET=1 DUMP=$W/program.bin $H "$CUE" --frames 3000 --press 1700:S:5 --press 1900:S:5 --press 2100:C:5 --press 2300:C:5 > $W/run.txt || { tail -5 $W/run.txt; exit 1; }
if [ ! -f $W/program.bin ] || grep -q '^stopped' $W/run.txt; then tail -5 $W/run.txt; echo "This disc did not run: see 'The disc' in README.md"; exit 1; fi
python3 tools/segacd_entries.py $W/program.bin $W/entries.txt
grep -q '{2470922891u, 2237142233u}' $W/gen/sums.cpp || echo "WARNING: not the program this port was made from (the US disc): it may not run right"
tools/build_segacd.sh
echo "Translated: $W/gen. Now: make -C wii"
