# SPDX-License-Identifier: GPL-3.0-only
# pyinstaller builder/builder.spec      (needs kit/ from `make -C wii kit`; pip install pyinstaller ziglang tkinterdnd2)
import os, sys, ziglang
from PyInstaller.utils.hooks import collect_all
root = os.path.dirname(SPECPATH); z = os.path.dirname(ziglang.__file__); exe = "zig.exe" if os.name == "nt" else "zig"
datas = [(os.path.join(root, a), b) for a, b in (("kit/engine.bin", "kit"), ("kit/kit.json", "kit"), ("data", "data"), ("machine/m68k.h", "machine"), ("runtime", "runtime"),
         ("builder/shim", "builder/shim"), ("tools/m68k", "tools/m68k"), ("wii/hbc", "wii/hbc"), ("LICENSE", "."), ("THIRD_PARTY_NOTICES.md", "."))]
# (of zig: the program and what its C++ compiler reads for a target with no system)
datas += [(os.path.join(z, "LICENSE"), "zig")] + [(os.path.join(z, "lib", d), "zig/lib/" + d) for d in ("include", "std", "compiler", "compiler_rt")]
datas += [(os.path.join(z, "lib", f), "zig/lib") for f in os.listdir(os.path.join(z, "lib")) if os.path.isfile(os.path.join(z, "lib", f))]
d, b, h = collect_all("tkinterdnd2")
a = Analysis([os.path.join(SPECPATH, "app.py")], pathex=[SPECPATH], datas=datas + d, binaries=b + [(os.path.join(z, exe), "zig")], hiddenimports=h + ["hashlib", "argparse"])
pyz = PYZ(a.pure)
e = EXE(pyz, a.scripts, [], exclude_binaries=True, name="Snatcher Builder", console=False)
c = COLLECT(e, a.binaries, a.datas, name="Snatcher Builder")
if sys.platform == "darwin":
    BUNDLE(c, name="Snatcher Builder.app", bundle_identifier="io.github.nullpixel-dev.snatcher-builder",
           info_plist={"NSHighResolutionCapable": True, "CFBundleDocumentTypes": [{"CFBundleTypeName": "Disc image", "CFBundleTypeRole": "Viewer", "LSItemContentTypes": ["public.data"]}]})
