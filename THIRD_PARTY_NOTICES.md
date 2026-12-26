# Third-party notices

This port is GPL-3.0-only (LICENSE).

## cps2recomp and spelunkomp (GPL-3.0-only), Copyright (C) 2026 Tommy McLeroy

The 68000 (`machine/m68k.*`), its translator (`tools/m68k/`) and the translated code's runtime and checker (`runtime/native68k.h`,
`runtime/recomp68k.cpp`, `runtime/no_blocks68k.cpp`, `runtime/state.h`): https://github.com/tmcleroy/cps2recomp

## ymfm (BSD-3-Clause), Copyright (c) 2021 Aaron Giles

`third_party/ymfm*`, as published: https://github.com/aaronsgiles/ymfm

    Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
    following conditions are met:

    1. Redistributions of source code must retain the above copyright notice, this list of conditions and the
       following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
       following disclaimer in the documentation and/or other materials provided with the distribution.
    3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
       products derived from this software without specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
    INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
    DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
    SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
    SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
    WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
    OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## In the finished builder only

* Zig, with LLVM, Clang and LLD (MIT; Apache-2.0 with LLVM exceptions), unchanged from PyPI's `ziglang`: its licence is in the app's `zig/` folder.
* libogc, libfat, wiiuse and newlib, linked into the engine by devkitPPC (their own free licences): https://github.com/devkitPro
* Python, Tcl/Tk, tkinterdnd2 (MIT) and PyInstaller's starter (GPL with an exception for the apps it makes).

## Learnt from, no code taken

* bgyss/snatcher-port: what the game asks of the BIOS, and its timing.
* Sega's Mega-CD manuals (not included).
* font8x8 (public domain): the letters in the controls' picture.
