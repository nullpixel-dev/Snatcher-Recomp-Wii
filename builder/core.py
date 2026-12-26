# SPDX-License-Identifier: GPL-3.0-only
"""From your Snatcher disc to a Wii program, with nothing else to install: the disc is read, its two programs are translated to
C++ (tools/m68k), the compiler that comes with the builder (zig) compiles that for the Wii's processor, and the result goes into the
place the prebuilt engine keeps for it (runtime/gen_slot.h)."""
import contextlib, io, json, os, re, shutil, struct, subprocess, sys, tempfile, zipfile
from concurrent.futures import ThreadPoolExecutor

FROZEN = getattr(sys, "frozen", False)
ROOT = getattr(sys, "_MEIPASS", None) or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW = 2352
DISC_BYTES = 625192176
SUMS = (2470922891, 2237142233)  # of the US disc's two programs
# where each track of the US disc starts (index 0, index 1), for an image that came without its .cue
TRACKS = """12:26:64 12:28:64 12:33:34 12:35:34 14:48:29 14:50:29 19:22:34 19:24:34 19:43:39 19:45:39 20:55:56 20:57:56 23:42:33 23:44:33
27:16:73 27:18:73 28:44:26 28:46:26 30:53:32 30:55:32 32:42:05 32:44:05 37:11:58 37:13:58 39:06:55 39:08:55 40:28:47 40:30:47 41:46:55
41:48:55 42:03:67 42:05:67 43:42:66 43:44:66 44:30:01 44:32:01 51:32:48 51:34:48 52:05:58 52:07:58""".split()


class Problem(Exception):
    """Something the player can do something about"""


def cue_text(bin_name):
    out = ['FILE "%s" BINARY' % bin_name, "  TRACK 01 MODE1/2352", "    INDEX 01 00:00:00"]
    for i in range(0, len(TRACKS), 2):
        out += ["  TRACK %02d AUDIO" % (i // 2 + 2), "    INDEX 00 " + TRACKS[i], "    INDEX 01 " + TRACKS[i + 1]]
    return "\r\n".join(out) + "\r\n"


class Disc:
    """The disc as a .cue, a .bin, or a .zip with them in it"""

    def __init__(self, path):
        self.zip = self.member = None
        if not os.path.isfile(path): raise Problem("There is no such file: %s" % path)
        low = path.lower()
        if low.endswith(".zip"):
            try: self.zip = zipfile.ZipFile(path)
            except zipfile.BadZipFile: raise Problem("That .zip is damaged.")
            bins = [m for m in self.zip.infolist() if m.filename.lower().endswith((".bin", ".img")) and "__MACOSX" not in m.filename]
            if len(bins) > 1: raise Problem("That .zip has a .bin for each track. One .bin for the whole disc is needed (Redump's, joined).")
            if not bins: raise Problem("There is no .bin in that .zip.")
            self.member = bins[0]; self.size = self.member.file_size
        elif low.endswith(".cue"):
            names = re.findall(r'^\s*FILE\s+"([^"]+)"', open(path, encoding="latin-1").read(), re.M | re.I)
            if len(names) != 1: raise Problem("That .cue names %d files. One .bin for the whole disc is needed." % len(names))
            self.path = os.path.join(os.path.dirname(os.path.abspath(path)), names[0])
            if not os.path.isfile(self.path): raise Problem("The .cue wants “%s”, and that is not beside it." % names[0])
            self.size = os.path.getsize(self.path)
        elif low.endswith((".bin", ".img")):
            self.path = path; self.size = os.path.getsize(path)
        else: raise Problem("Drop the disc's .cue, its .bin, or a .zip with them in it.")
        if self.size != DISC_BYTES:
            raise Problem("This is not the image the port needs: the US Sega CD disc as one .bin of 625,192,176 bytes. This one has %s." % format(self.size, ","))
        self.file = self.open()

    def open(self):
        return self.zip.open(self.member) if self.zip else open(self.path, "rb")

    def read(self, lba, count=1):
        out = bytearray()
        self.file.seek(lba * RAW)
        for _ in range(count):
            s = self.file.read(RAW)
            if len(s) != RAW or s[:12] != b"\0" + b"\xff" * 10 + b"\0": raise Problem("The disc image is damaged, or not raw (2,352 bytes a sector).")
            out += s[16:16 + 2048]
        return bytes(out)

    def files(self):
        head = self.read(16)
        if head[1:6] != b"CD001": raise Problem("This disc has no files: is it Snatcher?")
        lba, = struct.unpack(">I", head[156 + 6:156 + 10]); size, = struct.unpack(">I", head[156 + 14:156 + 18])
        d = self.read(lba, (size + 2047) // 2048); i = 0; out = {}
        while i < size:
            n = d[i]
            if not n: i = (i // 2048 + 1) * 2048; continue
            at, = struct.unpack(">I", d[i + 6:i + 10]); length, = struct.unpack(">I", d[i + 14:i + 18])
            out[d[i + 33:i + 33 + d[i + 32]].decode("latin-1").split(";")[0]] = (at, length); i += n
        return out

    def program(self):
        """Both CPUs' memory with the game's programs where they are when it runs (docs/PORT_NOTES.md, section 4)"""
        boot = self.read(0, 16)
        if boot[:14] != b"SEGADISCSYSTEM": raise Problem("This is not a Sega CD disc.")
        files = self.files()
        if "SUBCODE.BIN" not in files: raise Problem("This Sega CD disc is not Snatcher (US).")
        at, length = files["SUBCODE.BIN"]
        m = bytearray(1 << 24)
        m[0x6000:0x7800] = boot[0x6800:0x8000]
        m[0xD400:0xD400 + length] = self.read(at, (length + 2047) // 2048)[:length]
        m[0xFF0000:0xFF6600] = boot[0x200:0x6800]
        m[0xFFE100:0xFFE600] = boot[0x7B00:0x8000]           # the main CPU's interrupt code
        m[0xFFFDAE:0xFFFDB4] = bytes.fromhex("4EF900000420")  # the port's stand-in for the BIOS's
        m[4:8] = (0xD47C).to_bytes(4, "big")
        return bytes(m)


def tool(name):
    for d in (os.path.join(ROOT, "tools", "m68k"),):
        if d not in sys.path: sys.path.insert(0, d)
    return __import__(name)


def translate(program, gen, data=None):
    """tools/segacd_entries.py's work, the entries being known"""
    data = data or os.path.join(ROOT, "data")
    os.makedirs(gen, exist_ok=True)
    path = os.path.join(gen, "..", "program.bin")
    with open(path, "wb") as f: f.write(program)
    was = sys.argv
    sys.argv = ["recomp.py", "--program", path, "--entries", os.path.join(data, "entries.txt"), "--out", gen, "--hooks", os.path.join(data, "waits.txt")]
    try:
        with contextlib.redirect_stdout(io.StringIO()): tool("recomp").main()
    finally: sys.argv = was
    t = open(os.path.join(gen, "native_table.cpp")).read(); r = t[t.index("kRanges"):t.index("kHooks")]
    sums = [0, 0]
    for a, b in re.findall(r"\{0x([0-9A-F]+), 0x([0-9A-F]+)\}", r):
        a, b = int(a, 16), int(b, 16); k = a < 0x1C000
        if a < 0x6000: continue
        for at in range(a, b, 2): sums[k] = (sums[k] * 31 + (program[at] << 8 | program[at + 1])) & 0xFFFFFFFF
    with open(os.path.join(gen, "sums.cpp"), "w") as f:
        f.write('// Generated by tools/segacd_entries.py\n#include "recomp_segacd.h"\nnamespace spelunk { const uint32_t kSegaCdSums[2] = {%du, %du}; }\n' % tuple(sums))
    return tuple(sums)


def zig():
    if os.environ.get("ZIG"): return os.environ["ZIG"]
    exe = "zig.exe" if os.name == "nt" else "zig"
    here = os.path.join(ROOT, "zig", exe)
    if os.path.exists(here): return here
    try:
        import ziglang
        return os.path.join(os.path.dirname(ziglang.__file__), exe)
    except ImportError: raise Problem("The compiler is missing. Get the builder again, or: pip install ziglang")


def run(args, env):
    extra = {"creationflags": 0x08000000} if os.name == "nt" else {}  # (no console window)
    p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, stdin=subprocess.DEVNULL, **extra)
    if p.returncode: raise RuntimeError("%s\n%s" % (" ".join(args[:3]), p.stdout.decode("utf-8", "replace")[-3000:]))


def segments(elf):
    off, = struct.unpack(">I", elf[28:32]); size, n = struct.unpack(">2H", elf[42:46])
    for i in range(n):
        kind, at, address, _, filled, total = struct.unpack(">6I", elf[off + i * size:off + i * size + 24])
        if kind == 1: yield address, elf[at:at + filled], total


def compile_into(gen, kit, work, step=lambda done, of: None):
    """The translated code compiled, linked to the engine's addresses, and put into its slot: the finished program's bytes"""
    info = json.load(open(os.path.join(kit, "kit.json"))); z = zig()
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=os.path.join(work, "zig-cache"), ZIG_LOCAL_CACHE_DIR=os.path.join(work, "zig-cache"))
    # (the two that the engine looks for go to the slot's start)
    for name, mark, sect in (("native_table.cpp", "const NativeCode kNativeCode", ".slot.a"), ("sums.cpp", "const uint32_t kSegaCdSums", ".slot.b")):
        p = os.path.join(gen, name); t = open(p).read()
        if sect not in t:
            if t.count(mark) != 1: raise RuntimeError("%s is not as expected" % name)
            open(p, "w").write(t.replace(mark, '__attribute__((section("%s"), used)) %s' % (sect, mark)))
    src = sorted(os.path.join(gen, f) for f in os.listdir(gen) if f.endswith(".cpp")) + [os.path.join(ROOT, "runtime", "gen_abi.cpp")]
    flags = ("-target powerpc-freestanding-eabihf -mcpu=750 -Os -fno-inline-functions -std=c++20 -nostdinc++ -DSPELUNK_CAVE68K -DNDEBUG -fsigned-char "
             "-fno-exceptions -fno-rtti -fno-stack-protector -fno-pic -fno-asynchronous-unwind-tables -fno-sanitize=all -fno-math-errno -w").split()
    inc = ["-isystem", os.path.join(ROOT, "builder", "shim")] + ["-I" + d for d in (ROOT, os.path.join(ROOT, "machine"), os.path.join(ROOT, "runtime"), gen)]
    obj = [os.path.join(work, os.path.basename(s) + ".o") for s in src]; done = [0]

    def one(i):
        run([z, "c++"] + flags + inc + ["-c", src[i], "-o", obj[i]], env)
        done[0] += 1; step(done[0], len(src))
    with ThreadPoolExecutor(max(1, min(8, os.cpu_count() or 2))) as pool: list(pool.map(one, range(len(src))))
    script = os.path.join(work, "slot.ld"); elf = os.path.join(work, "gen.elf")
    with open(script, "w") as f:
        f.write("".join("%s = 0x%08X;\n" % s for s in info["symbols"].items()))
        f.write("PHDRS { all PT_LOAD FLAGS(7); }\nSECTIONS {\n . = 0x%08X;\n .slot : { KEEP(*(.slot.a)) . = ALIGN(32); KEEP(*(.slot.b)) . = ALIGN(32); KEEP(*(.slot.c)) *(.text .text.*) *(.rodata .rodata.*)"
                " *(.sdata2 .sdata2.*) *(.data .data.* .sdata .sdata.* .bss .bss.* .sbss .sbss.* COMMON) } :all\n /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) *(.debug*) }\n}\n" % info["slot"])
    run([z, "ld.lld", "-m", "elf32ppc", "--no-dynamic-linker", "-static", "--entry=0", "-T", script, "-o", elf] + obj, env)
    image = bytearray(info["slot_size"]); most = 0
    for address, data, total in segments(open(elf, "rb").read()):
        if not total: continue
        at = address - info["slot"]
        if at < 0 or at + total > len(image): raise RuntimeError("the translated code does not fit: %d bytes at %d" % (total, at))
        image[at:at + len(data)] = data; most = max(most, at + total)
    abi = [struct.unpack(">11I", image[64:64 + 44])][0]
    if list(abi) != info["abi"]: raise RuntimeError("the compilers disagree: %s, %s" % (list(abi), info["abi"]))
    out = bytearray(open(os.path.join(kit, "engine.bin"), "rb").read())
    out[info["slot_offset"]:info["slot_offset"] + len(image)] = image
    return bytes(out), most


def build(disc_path, out, say=print, progress=lambda part: None, copy_disc=True, kit=None):
    """The folder `out`, to be copied to an SD card or USB stick (or the card itself): apps/snatcher and cps2/snatcher"""
    kit = kit or os.path.join(ROOT, "kit")
    if not os.path.exists(os.path.join(kit, "kit.json")): raise Problem("This copy of the builder has no engine in it (kit/): get a finished one, or see README.md.")
    say("Reading the disc"); disc = Disc(disc_path); program = disc.program(); progress(0.05)
    work = tempfile.mkdtemp(prefix="snatcher-")
    try:
        say("Translating the game to C++"); gen = os.path.join(work, "gen")
        if translate(program, gen) != SUMS: raise Problem("This is not the version of Snatcher the port was made from (Sega CD, US).")
        progress(0.2); say("Compiling it for the Wii")
        dol, used = compile_into(gen, kit, work, lambda n, of: progress(0.2 + 0.4 * n / of))
        say("Writing the Wii's files")
        app, data = os.path.join(out, "apps", "snatcher"), os.path.join(out, "cps2", "snatcher")
        os.makedirs(app, exist_ok=True); os.makedirs(data, exist_ok=True)
        with open(os.path.join(app, "boot.dol"), "wb") as f: f.write(dol)
        shutil.copyfile(os.path.join(ROOT, "wii", "hbc", "meta.xml"), os.path.join(app, "meta.xml"))
        if copy_disc: copy(disc, data, say, progress)
        progress(1.0)
        return used
    finally: shutil.rmtree(work, ignore_errors=True)


def copy(disc, data, say, progress):
    to = os.path.join(data, "Snatcher.bin")
    others = [n for n in os.listdir(data) if n.lower().endswith(".cue") and not n.startswith(".") and n != "Snatcher.cue"]
    if others: say("The disc is there already (%s)" % others[0]); return
    if not (os.path.exists(to) and os.path.getsize(to) == DISC_BYTES):
        if not disc.zip and os.path.exists(to) and os.path.samefile(disc.path, to): return
        if shutil.disk_usage(data).free < DISC_BYTES + (1 << 24): raise Problem("There is not enough room there: the disc needs 600 MB.")
        say("Copying the disc (600 MB)"); part = to + ".part"; done = 0
        with disc.open() as a, open(part, "wb") as b:
            while True:
                d = a.read(1 << 22)
                if not d: break
                b.write(d); done += len(d); progress(0.62 + 0.37 * done / DISC_BYTES)
        os.replace(part, to)
    with open(os.path.join(data, "Snatcher.cue"), "w", newline="") as f: f.write(cue_text("Snatcher.bin"))


def selftest(kit=None):
    """With no game: that the engine, the compiler and the translator are all here and work (a made-up program of two instructions)"""
    kit = kit or os.path.join(ROOT, "kit"); work = tempfile.mkdtemp(prefix="snatcher-")
    try:
        data, gen = os.path.join(work, "data"), os.path.join(work, "gen"); os.makedirs(data)
        open(os.path.join(data, "entries.txt"), "w").write("00D47C\n"); open(os.path.join(data, "waits.txt"), "w").write("00D47C\n")
        m = bytearray(1 << 24); m[4:8] = (0xD47C).to_bytes(4, "big"); m[0xD47C:0xD482] = bytes.fromhex("70014E714E75")
        translate(bytes(m), gen, data); out, used = compile_into(gen, kit, work)
        print("selftest: good (%d bytes of translated code in a program of %d)" % (used, len(out)))
    finally: shutil.rmtree(work, ignore_errors=True)
