# Snatcher Recomp

Konami's **Snatcher** (Sega CD, 1994, US version) as a native program for the **Wii**. The game's own code is translated from your disc to C++ ahead of time, and the picture is drawn by the Wii's GPU. Point a Wii Remote at the screen and it is the Justifier light gun.

**You need your own copy of the game.** No game data, no translated game code and no BIOS is in this repository, and no BIOS is needed.

| | |
|---|---|
| **Wii, Wii Mini** | finished: full speed, voices, CD music, saves, light gun |
| **PC, Mac, Linux** | planned, with mouse and keyboard ([roadmap](#roadmap)) |

- [The easy way: Snatcher Builder](#the-easy-way-snatcher-builder)
- [The disc](#the-disc)
- [On the Wii](#on-the-wii): files, controls, settings
- [Building it yourself](#building-it-yourself)
- [If something goes wrong](#if-something-goes-wrong)
- [How it works](#how-it-works)
- [Credits and licence](#credits-and-licence)

## The easy way: Snatcher Builder

An app for Mac, Windows and Linux. Drop your disc on it and it makes the Wii version. Nothing else has to be installed.

1. Get it from **Releases**: `mac-apple-silicon`, `mac-intel`, `windows` or `linux`. Unpack it.
2. Open **Snatcher Builder** and drop your `.cue`, `.bin` or `.zip` on the window (or click to choose it).
3. It makes a folder, **Snatcher for Wii**, on your desktop. Copy the two folders in it, `apps` and `cps2`, to the top of your SD card or USB stick. Or press **Change…** first and choose the card itself.
4. On the Wii: Homebrew Channel, **Snatcher**.

The app is not signed, so the first time:
- **Mac**: open it once, then System Settings > Privacy & Security > **Open Anyway**.
- **Windows**: **More info** > **Run anyway**.

The `boot.dol` it makes has the game's code in it. It is for you; please do not share it.

## The disc

The US Sega CD version, as **one** `.bin` for the whole disc (Redump's, joined), with or without its `.cue`:

| | |
|---|---|
| Size | 625,192,176 bytes |
| SHA-1 | `a9af95bec313ae31bfdd6880d55ae4cc521634b6` |
| MD5 | `9e2febf9f7e41e5c92c61903a369f0f6` |

An image with a separate `.bin` for each track, a `.chd` or an `.iso` will not do. To make one `.bin` of many: [`chdman`](https://docs.mamedev.org/tools/chdman.html), `createcd` and then `extractcd`.

## On the Wii

```
SD card or USB stick
├── apps/snatcher/boot.dol, meta.xml
└── cps2/snatcher/Snatcher.cue, Snatcher.bin      (any names; one .cue)
```

The Homebrew Channel is needed. A Wii Mini has no SD slot, so it uses the USB stick. The folder is called `cps2` because the [Astro Arcade](https://github.com/nullpixel-dev/AstroArcade-MultiSystem-CompFrontEnd-Wii) launcher uses the same one: one copy of the disc and one set of saves serve both.

### Controls

| | Yes / shoot | No | Draw the blaster | Start | Show the controls | Leave |
|---|---|---|---|---|---|---|
| **Wii Remote** | A (B shoots) | B | 1 or − | + | 2 | HOME |
| **Classic Controller** | A | B | X or Y | + | − | HOME |
| **GameCube** | A | B | X or Y | START | Z | L + R + START |

The light gun needs the sensor bar. If shots land beside the mark, use the game's own GUN ADJUST screen. HOME goes back to Astro Arcade if it is on the card, and to the Homebrew Channel if not.

### Files it keeps in `cps2`

| File | |
|---|---|
| `snatcher.sav` | your saved games: **keep a copy of this one** |
| `snatcher.aim` | the light gun's correction |
| `snatcher.log` | what happened, for reports |
| `snatcher.dip` | options, one hex number, the sum of: 1 light gun, 2 aim mark, 4 the controls shown at the start |
| `cps2.cfg` | video: `video = 240p`, `480i` or `480p`; `deflicker = 0`; `alignx`, `aligny` |

## Building it yourself

### What you need

| | |
|---|---|
| Python 3 and a C++20 compiler | Mac: `xcode-select --install`. Debian, Ubuntu: `sudo apt install g++ python3 make` |
| [devkitPro](https://devkitpro.org/wiki/Getting_Started) with `wii-dev` | `sudo dkp-pacman -S wii-dev` (`pacman` on Windows, in its MSYS2) |
| Your disc | [above](#the-disc) |

```sh
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC

tools/make_gen.sh "/path/to/Snatcher.cue"    # under a minute: your disc's code to C++, in work/
make -j4 -C wii                              # wii/build/boot.dol
```

Then put `wii/build/boot.dol` and `wii/hbc/meta.xml` in `apps/snatcher/`, and the disc in `cps2/snatcher/`.

### The builder

The builder does not run devkitPro on the player's computer. An engine with **no game code in it** is compiled once (`make -C wii kit`), with an empty place kept for the translated code. The app translates the disc's code, compiles it with [Zig](https://ziglang.org)'s C++ compiler, which comes with it, and puts it there.

```sh
make -j4 -C wii kit                                    # the engine: kit/
pip install ziglang==0.17.1 tkinterdnd2 pyinstaller
python3 builder/app.py                                 # the window
python3 builder/app.py DISC.cue --out FOLDER           # or without it
pyinstaller builder/builder.spec                       # the app, in dist/, for the system you are on
```

GitHub makes all four by itself: **Actions > builder > Run workflow**. A tag such as `v1.0` also puts them in a draft release.

### Testing without a Wii

```sh
tools/build_segacd.sh
build/segacd/segacd-headless DISC.cue --frames 12000 --press 1700:S:5 --press 1900:S:5 --press 2100:C:5 --press 2300:C:5 --auto 7 --shots 600 .
tests/kit_test.sh DISC.cue      # the builder's output run as PowerPC code by qemu: every picture must match this computer's
```

## If something goes wrong

| | |
|---|---|
| **"This is not the image the port needs"** | another version, or one `.bin` for each track: see [the disc](#the-disc) |
| **"No disc: put Snatcher's .cue and .bin…"** on the Wii | they are not in `cps2/snatcher`, or the `.cue` names a file that is not there |
| **Very slow** | the translated code is not in use: a `boot.dol` built with `INTERPRET=1`, or another version of the disc |
| **The gun does not show** | sensor bar, and the light gun option (`snatcher.dip`) |
| **`DEVKITPPC is not set`** | the `export` line above |
| **`the game is not translated yet`** | run `tools/make_gen.sh` first |

Anything else: open an issue with `cps2/snatcher.log`. Do not attach the game or a `boot.dol`.

## How it works

| Folder | |
|---|---|
| `machine/` | the Sega CD as this one game uses it: two 68000s, video, sound, the CD, stand-ins for the BIOS |
| `runtime/` | what the translated code runs on |
| `tools/` | the 68000-to-C++ translator and the scripts |
| `data/` | the addresses where the game's code starts, and where it only waits |
| `wii/` | the Wii program: GX drawing, disc reading, sound, controls, saves |
| `shared/` | small parts shared with Astro Arcade |
| `builder/` | Snatcher Builder |
| `port/` | the game with no window, for tests |

The long version, with the game's memory map, the BIOS calls, the timing that matters and the light gun: **[docs/PORT_NOTES.md](docs/PORT_NOTES.md)**.

## Roadmap

- [x] Wii
- [x] Builder for Mac, Windows and Linux (new: its Wii program has yet to be tried on a real Wii)
- [ ] **PC, Mac and Linux version with mouse and keyboard**: the mouse as the light gun. The machine is ready for it: `SegaCd` (`machine/segacd.h`) takes a `CdSource`, and gives the picture (`software = true`, `picture`) and the sound (`out`)
- [ ] A playthrough to the end with the log checked for code that is still interpreted

## Before you commit

Never add the disc, `work/`, `kit/`, a `boot.dol`, saves, or pictures of the game. `.gitignore` covers them.

## Credits and licence

- **Wii port**: Rob
- **[cps2recomp](https://github.com/tmcleroy/cps2recomp) and Spelunkomp**, Tommy McLeroy: the 68000, its translator and what the translated code runs on (GPL-3.0)
- **[ymfm](https://github.com/aaronsgiles/ymfm)**, Aaron Giles: the YM2612 (BSD-3-Clause)
- **[snatcher-port](https://github.com/bgyss/snatcher-port)**, bgyss: what the game asks of the BIOS, and its timing, were learnt from its notes; no code is taken
- **[Eke-Eke](https://gendev.spritesmind.net/mirrors/eke/gen_lightgun.pdf)**: how the light guns work
- **[devkitPro and libogc](https://devkitpro.org)**, and **[Zig](https://ziglang.org)** in the builder

[GPL-3.0-only](LICENSE); other parts in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Snatcher is Konami's. This project is not affiliated with Konami, Sega or Nintendo.
