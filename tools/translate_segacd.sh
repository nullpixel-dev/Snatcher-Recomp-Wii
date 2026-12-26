#!/bin/sh
# Snatcher's 68000 code translated (work/snatcher/gen), the entries found by RUNS rounds of made-up play:
#   tools/translate_segacd.sh DISC.cue [RUNS [FRAMES]]     (work/snatcher/waits.txt: where the code waits)
set -e
cd "$(dirname "$0")/.."
CUE=${1:?usage}; RUNS=${2:-2}; FRAMES=${3:-60000}
W=work/snatcher; H=build/segacd/segacd-headless; GO="--press 1700:S:5 --press 1900:S:5 --press 2100:C:5 --press 2300:C:5"
mkdir -p $W
printf 'FF0696\nFF0920\nFF0774\n0166BA\n0060A8\n' > $W/waits.txt
tools/build_segacd.sh
if [ ! -f $W/program.bin ]; then
    NODRAW=1 INTERPRET=1 CENSUS=1 CENSUSFILE=$W/census DUMP=$W/program.bin $H "$CUE" --frames 30000 $GO --auto 5 >/dev/null
fi
[ -f $W/census ] && python3 tools/segacd_entries.py $W/program.bin $W/entries.txt $W/census
r=0
while [ $r -lt "$RUNS" ]; do
    tools/build_segacd.sh
    for s in 1 2; do
        NODRAW=1 MISSES=$W/m-$s.txt $H "$CUE" --frames "$FRAMES" $GO --auto $((r * 2 + s + 10)) --gun >/dev/null &
    done
    wait
    cat $W/m-*.txt $W/entries.txt | sort -u > $W/e.new; echo "round $r: $(($(wc -l < $W/e.new) - $(wc -l < $W/entries.txt))) new places"; mv $W/e.new $W/entries.txt
    python3 tools/segacd_entries.py $W/program.bin $W/entries.txt
    r=$((r + 1))
done
tools/build_segacd.sh
