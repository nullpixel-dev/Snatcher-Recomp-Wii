# Snatcher (Sega CD, US) on the Wii: how the port works

For whoever continues it. Written from the source in this folder, not from memory. Status: finished and played on a real Wii (full speed on the
player's report, light gun aiming working). Platform: Wii first; the same machine also builds as a windowless test program on a PC or Mac.

## 0. Read this first
* **It is ours, not a build of someone else's port.** One player's own disc supplies everything of the game's.
* **Never commit**: the disc, anything extracted from it, `work/` (the translated game code), `boot.dol` once the game is translated into it,
  screenshots of the game, saves, or Sega's manuals. `.gitignore` covers these; check `git status` before the first push all the same.
  A `boot.dol` built after `make_gen.sh` CONTAINS the game's translated code: do not attach it to a release. People build their own.
* **Licence: GPL-3.0-only.** Not a choice: the 68000, its translator and the translated code's runtime are from cps2recomp / spelunkomp by
  Tommy McLeroy, which are GPL-3.0-only. Keep his headers and `LICENSE`.
* **Do not copy code from the other Snatcher projects** unless their authors license it (section 9).

## 1. Quick start
```
tools/make_gen.sh "/path/to/Snatcher.cue"      # about a minute: takes the two programs from your disc and translates them
make -C wii                                    # wii/build/boot.dol
```
On the SD card or USB stick: the `.cue` and its `.bin` in `cps2/snatcher/` (any file names), `boot.dol` in `apps/snatcher/`.
Needs: a C++20 compiler and python3; for the Wii devkitPPC, libogc, libfat, wiiuse (`pacman -S wii-dev`).

**The disc**: Redump's US version. One raw image of 625,192,176 bytes (265,813 sectors of 2,352), track 1 MODE1/2352 data, tracks 2-21 CD audio.
SHA-1 `a9af95bec313ae31bfdd6880d55ae4cc521634b6`, MD5 `9e2febf9f7e41e5c92c61903a369f0f6`. The .cue must name ONE .bin (not one per track).

**No Sega CD BIOS is needed or used.**

## 2. The files
| File | What it is |
|---|---|
| `machine/segacd.h`, `.cpp` | the Mega CD made for this one game: two 68000s, VDP, YM2612, PSG, RF5C164, gate array, CD, BIOS stand-ins, light gun |
| `machine/segacd_disc.cpp` | reads the .cue |
| `machine/segacd_scene.h`, `.cpp` | turns the VDP's state into lists of tile quads |
| `machine/m68k.h`, `.cpp` | the 68000 interpreter (from cps2recomp) |
| `runtime/native68k.h` | what the translated code is written in (from cps2recomp) |
| `runtime/recomp_segacd.h`, `.cpp` | finds the translated code by CPU and address; checks that memory holds what was translated |
| `runtime/no_blocks68k.cpp`, `no_segacd_sums.cpp` | stand in when nothing has been translated yet |
| `runtime/recomp68k.cpp` | only for checking each translated block against the interpreter (`SPELUNK_CHECK68K`); not in normal builds |
| `runtime/state.h` | needed by the 68000's header |
| `third_party/ymfm*` | Aaron Giles's YM2612 (BSD-3) |
| `port/headless_segacd.cpp` | the game without a window: scripted input, screenshots, sound, picture hashes |
| `tools/m68k/*.py` | the 68000-to-C++ translator (from cps2recomp) |
| `tools/segacd_entries.py` | runs it for this game and closes the gaps in what it covers |
| `tools/make_gen.sh` | the one a player runs |
| `tools/translate_segacd.sh` | the long way: finds the entry addresses again from made-up play |
| `tools/build_segacd.sh` | builds the headless program |
| `data/entries.txt` | 3,244 addresses where control can arrive (numbers only: safe to share) |
| `data/waits.txt` | 5 addresses where the code waits for something |
| `wii/main_segacd.cpp` | the Wii program: disc thread, sound, video, controls, saves, log |
| `wii/gx_segacd.h`, `.cpp` | the drawing by GX |
| `wii/segacd_help.h` | our own drawing of the controls, shown at the start |
| `shared/*` | five files from Astro Arcade: data folder, return to the launcher, Astro City/8BitDo pad, sound out, MEM2 allocator |

Generated, private: `work/snatcher/gen/native_000..008.cpp`, `native_table.cpp`, `native_decl.h`, `sums.cpp` (about 3 MB).

## 3. How it was done, in order
1. **Looked at the disc**: header, ISO 9660 listing, the boot programs. Both CPUs' programs are plain 68000 code and stay in one place.
2. **Built only the Mega CD that this game uses** and ran it with an interpreter. No Z80 (the game never starts one), no scaling/rotation chip,
   no BIOS image: each BIOS routine the game calls is a few instructions that hand over to C++.
3. **Compared it on a PC** with bgyss's engine as a second opinion (as a program run beside ours, no code taken): pictures and sound.
4. **Translated both programs to C++.** A census of where the code runs gave the entry addresses; rounds of made-up play found the rest.
5. **Found the waits.** The CPUs mostly wait for each other or for the blank; skipping that time is what makes it cheap.
6. **Drew the picture with GX** from the VDP's memory itself, checked against the software picture.
7. **Wii front end**: a disc thread that reads ahead, sound locked to the TV, saves, the Wii Remote as the Justifier.
8. **After the first play**: the aim was off, which led to the GUN ADJUST findings (section 7); then the controls' picture.

## 4. The game's programs
| Program | Runs on | Loaded at | From |
|---|---|---|---|
| IP | main CPU | FF0000 (code FF0584-FF6800) | disc bytes 200-6800; US security block up to FF0584 |
| SP | sub CPU | 6000 | disc bytes 6800-8000. Init 602E, main 60A8, level 2 handler 60BE |
| SUBCODE.BIN | sub CPU | D400 (start D47C) | a file on the disc |

The sub CPU is the game: scripts, text, music, loading. The main CPU mostly draws. Other files: `DATA_*` scenes (loaded at 28000), `SP00-SP38`
scripts, `PCMLD_01` (85 MB of voices, streamed), `PCMLT_01`, `PCMDRMDT`, `FMWR_1`. A few `DATA_*` (D0, D1, D2, Y16) hold code too: these overlays
are run by the interpreter, which is why it has to stay.

The two programs never share addresses (sub below 1C000, main from FF0000), so one table serves both.
**Safety check**: a sum over all translated words is compared with memory. If it does not match, the interpreter is used, so a different disc
version runs slowly rather than wrongly.

Addresses used for the game's own state (sub CPU memory): `78B8` (word) the DEVICE option, 0 pad, 1 pad and gun; `7988`/`7989` the gun's
correction, X and Y; `29930` where the GUN ADJUST screen's code sits while it is loaded.
Waits: main `FF0696`, `FF0920`, `FF0774`; sub `166BA`, `60A8`.

## 5. The machine
**Clocks**: main 7,670,454 Hz, sub 12,500,000 Hz. 262 lines a frame; 488 main cycles and 795 sub cycles a line. Each line is run in four parts,
main then sub, so the two are never further apart than a quarter of a line.

**Waiting**: when a CPU comes back to the same place with the same registers and has written nothing, it is waiting: its time jumps to the end of the
part. It looks again when an interrupt, the other CPU's writes or a few lines' time could have changed something.

**What must be right** (each cost time to find, here or in bgyss's notes):
* The vertical interrupt comes a little AFTER the blank flag goes up; the main program polls the flag. Together, it misses it.
* The horizontal interrupt must fire even though its handler does nothing, or the text box stays empty.
* DMA from word RAM delivers words one late; the game corrects for it itself.
* DMA stops the main CPU: 18 words a line in the picture (16 at 256 across), 205 (167) in the blank.
* The RF5C164's address is read back as two bytes; the voice streaming compares it and never ends if it is wrong.
* After "pause", the CD status must read as paused, or the game waits for ever.
* The gate array keeps the word RAM hand-over in two bits; in the mode where each CPU has half, the halves swap.

**Interrupt levels**: main 6 vertical, 4 horizontal, 2 light gun or sub CPU. Sub 2 each frame from the main CPU, 3 timer (each 384 cycles x its value).

## 6. In place of the BIOS
Main CPU: `364` licence screen (skipped), `368` set the vertical interrupt's handler (A1), `28C` back to the BIOS (the game gave up: we stop and log),
RAM jumps at `FFFD06/0C/12` for levels 6/4/2, `FFFDAE` the RAM cartridge (answers "none").
Sub CPU: `5F10` wait for the blank, `5F16` backup RAM, `5F22` the CD.

| CD call (D0) | Does |
|---|---|
| 02, 03, 04 | music stop, pause, go on |
| 11, 12, 13 | play a track (13 repeats it) |
| 20 | read N sectors from a sector (A0 points at both numbers) |
| 81 | status, with the music's position |
| 89, 8A, 8B, 8C, 8D | drive stop; sector there?; read it; copy it; done with it |
| 08, 09, 10, 80, 84 | nothing to do |

A sector takes 1/75 second, and a seek 0.3 second first. Where the data goes is set in the gate array: 2/3 a CPU reads it, 4 PCM RAM, 5 program RAM,
7 word RAM.

Backup RAM calls: 0 init, 1 room left, 2 find, 3 read, 4 write, 5 delete, 6 format, 7 list, 8 compare. It is kept as named files, 125 blocks of
64 bytes; the game's own saves are "protected", so half of each is data. On the stick: `snatcher.sav` ("SNAT", a count, then each file).

## 7. The light gun
* The Wii Remote is Konami's Justifier on port 2. Its trigger is B; 1 or MINUS is the gun's START, which draws the blaster.
* The game looks at the gun only while VDP register 11 bit 3 is set. That is also how the port knows to show the aim mark and what B should do.
* On the line the gun points at: the H/V counter is latched and a level 2 interrupt raised. The game reads the counter twice.
* The game subtracts its own correction (`7988/7989`). The port ADDS it first, so a shot lands where the pointer is whatever is stored there.
* On the GUN ADJUST screen lines are counted from 24 above the picture; in the shooting they are not.
* Shooting that screen's target moves the PORT's correction instead (`snatcher.aim`), by as much as the shot missed.
* Gun and pad cannot both shoot in the game, so the one used last wins (it writes the DEVICE option each frame).

## 8. The Wii side
**Picture.** The CPU draws no pixel. A Mega Drive tile (8 x 8, 4 bits) is already laid out as a GX CI4 block, so the 64 KB of video RAM is used as
one 256 x 512 texture. Lines with the same registers, scroll and colours make a band. Order, front first, using depth and the frame buffer's alpha:
sprites where nothing is yet (alpha 1 if in front); planes' front tiles multiplied by 1 - alpha; the other plane tiles; the background colour.
Drawn at its own size into a corner of the frame buffer, copied to a texture, then over the whole screen: 256 pixels become 512, spread by the
video chip, so every column is equally wide. 240p, 480i, 480p.
Shadow/highlight is NOT drawn; the log says `SHADOWS WANTED` if the game ever asks. It has not been seen to.

**Remember when changing it**: everything the CPU writes for GX must be flushed (`DCFlushRange`) before it is drawn: tiles, palettes. A PC test will not show
that mistake. The scene is built at the moment the last line has been shown (`shown`), before the game changes things in the blank.

**Disc.** One thread keeps two read-ahead rings of 128 sectors (1.7 s): data and music, music first. The machine asks `Ready()` and waits in game
time, never by blocking, so a slow stick makes a load longer but never stops a frame.

**Sound.** YM2612, PCM, PSG and CD mixed at 48 kHz, stretched very slightly to match the TV's real refresh rate.

**No frame is ever skipped.** One game frame for each refresh.

**Files** in `cps2/`: `snatcher.log`, `.sav`, `.aim`, `.dip` (options: 1 light gun, 2 aim mark, 4 controls at the start), `cps2.cfg` (video).
The `cps2` name comes from `shared/home.h`; change it there for a stand-alone release. `shared/bootdol.h` returns to `apps/cps2/boot.dol`:
without Astro Arcade's launcher there, leaving goes to the Homebrew Channel instead (`BackToLauncher` in `wii/main_segacd.cpp`).

**Controls**
| | Yes / shoot | No | Blaster | Start | Controls' picture | Leave |
|---|---|---|---|---|---|---|
| Wii Remote | A, B shoots | B | 1, MINUS | PLUS | 2 | HOME |
| Classic Controller | A | B | X, Y | PLUS | MINUS | HOME |
| GameCube | A | B | X, Y | START | Z | L+R+START |

## 9. Documents
**Not to be put in the repository**: Sega's manuals (marked confidential): link to them.
* Sega Retro's Mega-CD documents: https://segaretro.org/Category:Mega-CD_official_documentation_files
  * *Mega-CD BIOS Manual* (every call in section 6), https://segaretro.org/File:MCDBios.pdf
  * *Mega-CD Hardware Manual* (gate array, word RAM, interrupts, PCM), *Mega-CD Disc Format Specifications* (boot area)
  * *Sanyo LC8950 & LC8951* and *LC7883* (the CD chips: background only, the port does not go that deep)
* Mega Drive: *Genesis Software Manual* (VDP, pads): https://segaretro.org/Category:Mega_Drive_official_documentation_files
* Light guns, by Eke-Eke: https://gendev.spritesmind.net/mirrors/eke/gen_lightgun.pdf
* YM2612: https://github.com/aaronsgiles/ymfm
* Wii: https://wiibrew.org , https://libogc.devkitpro.org

**Other Snatcher work**
* https://github.com/bgyss/snatcher-port : its notes on the disc, the BIOS calls and the timing were the main help. No licence shown, so facts only.
* https://github.com/darkuni/Snatcher-sega-cd-recomp : another recompilation, in progress, for Windows and Linux. MIT, so its code may be used with
  credit (none is here). Its `NOTES.md` has a good map of the disc and the code.

## 10. Checking a change
```
tools/build_segacd.sh
build/segacd/segacd-headless DISC.cue --frames 12000 --press 1700:S:5 --press 1900:S:5 --press 2100:C:5 --press 2300:C:5 --auto 7 --hashes a.txt
```
`--shots N DIR` pictures, `--wav F` sound, `--gun` a gun, `--aim F` shoots at the nine squares, `--save F` keeps saves. `INTERPRET=1` in front runs
without the translated code; `STATES=1` prints both CPUs each frame. Frames 1700-2300 are the way through the title.

Checked on this folder: `make_gen.sh` reproduces the finished port's translated code exactly; every Wii file compiles for PowerPC.
12,000 frames interpreted and translated: 10,648 pictures identical; of the 1,352 others 1,163 show the same picture within 3 frames. That is the
two CPUs' timing (translated code is counted a block at a time), so do not expect whole runs to match exactly; compare block by block instead.
NOT checked: linking `wii/Makefile` with devkitPPC (it is new: the port was built from a bigger tree), and the builder's `boot.dol` on a real Wii.

**The builder's way** (`runtime/gen_slot.*`, `tools/make_kit.py`, `builder/core.py`): checked by `tests/kit_test.sh`. The engine compiled by gcc, the
translated code by zig, run as PowerPC under qemu: 6,000 pictures, all the same as the PC build's. The slot is 2,359,296 bytes and 1,349,796 are used.
The programs are read straight from the disc there (`Disc.program`), without running the game: the code at FFE100-FFE600 is disc bytes 7B00-8000.
`-fno-inline-functions` matters: without it clang's code is about a third bigger.

## 11. What is left
* The data folder is still Astro Arcade's `cps2` (`shared/home.h`), so that one copy of the disc and the saves serves both.
* A picture of a real playthrough to the end: the made-up play covers much, not all. A gap costs speed, not correctness; the log counts
  interpreted instructions, and `tools/translate_segacd.sh` finds new entries.
* A PC or Mac version with a window: the machine is ready (`SegaCd` needs a `CdSource`, gives `picture` with `software = true`, and `out`).

## 12. Credits for the README
Tommy McLeroy (cps2recomp, spelunkomp: the 68000, its translator and runtime, GPL-3.0); Aaron Giles (ymfm, BSD-3); bgyss (snatcher-port: the
BIOS calls and timing); Eke-Eke (light gun document); devkitPro and libogc. Snatcher is Konami's; not affiliated with Konami, Sega or Nintendo.
