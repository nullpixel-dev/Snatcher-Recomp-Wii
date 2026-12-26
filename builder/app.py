#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Snatcher Builder: a window to drop the disc on. With a disc on the command line and --out, it works without the window:
   python3 builder/app.py DISC.cue --out FOLDER [--no-disc]        python3 builder/app.py --selftest"""
import os, queue, subprocess, sys, threading, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import core

BACK, PANEL, LINE, TEXT, DIM, HOT, BAD = "#10141a", "#19202a", "#334155", "#e6edf3", "#93a1b1", "#38bdf8", "#f87171"


def reveal(folder):
    if sys.platform == "darwin": subprocess.Popen(["open", folder])
    elif os.name == "nt": os.startfile(folder)
    else:
        env = dict(os.environ)  # (the bundle's own libraries are not for the file manager)
        env.pop("LD_LIBRARY_PATH", None)
        if "LD_LIBRARY_PATH_ORIG" in env: env["LD_LIBRARY_PATH"] = env["LD_LIBRARY_PATH_ORIG"]
        subprocess.Popen(["xdg-open", folder], env=env)


def window(first=None):
    import tkinter as tk
    from tkinter import filedialog, ttk
    try:
        import tkinterdnd2 as dnd
        root = dnd.TkinterDnD.Tk()
    except Exception:  # (no drag and drop here: the button does the same)
        dnd = None; root = tk.Tk()
    root.title("Snatcher Builder"); root.configure(bg=BACK); root.geometry("620x470"); root.minsize(560, 440)
    font = "Helvetica" if sys.platform == "darwin" else "Segoe UI" if os.name == "nt" else "DejaVu Sans"
    size = 2 if sys.platform == "darwin" else 0
    desk = os.path.join(os.path.expanduser("~"), "Desktop")
    out = tk.StringVar(value=os.path.join(desk if os.path.isdir(desk) else os.path.expanduser("~"), "Snatcher for Wii"))
    say, news, busy = tk.StringVar(value="Your own copy: Sega CD, US version, as .cue + .bin or a .zip"), queue.Queue(), [False]

    tk.Label(root, text="Snatcher Builder", bg=BACK, fg=TEXT, font=(font, 19 + size, "bold")).pack(anchor="w", padx=26, pady=(20, 0))
    tk.Label(root, text="Makes the Wii version from your disc", bg=BACK, fg=DIM, font=(font, 11 + size)).pack(anchor="w", padx=26)
    drop = tk.Frame(root, bg=PANEL, highlightthickness=2, highlightbackground=LINE, cursor="hand2"); drop.pack(fill="both", expand=True, padx=26, pady=16)
    big = tk.Label(drop, text="Drop your Snatcher disc here" if dnd else "Click to choose your Snatcher disc", bg=PANEL, fg=TEXT, font=(font, 16 + size, "bold")); big.place(relx=.5, rely=.40, anchor="center")
    small = tk.Label(drop, textvariable=say, bg=PANEL, fg=DIM, font=(font, 10 + size), wraplength=500, justify="center"); small.place(relx=.5, rely=.62, anchor="center")
    style = ttk.Style(); style.theme_use("clam")
    style.configure("S.Horizontal.TProgressbar", troughcolor=PANEL, background=HOT, bordercolor=BACK, lightcolor=HOT, darkcolor=HOT)
    bar = ttk.Progressbar(root, maximum=1.0, style="S.Horizontal.TProgressbar"); bar.pack(fill="x", padx=26)
    row = tk.Frame(root, bg=BACK); row.pack(fill="x", padx=26, pady=(14, 20))
    tk.Label(row, text="Save to", bg=BACK, fg=DIM, font=(font, 10 + size)).pack(side="left")
    where = tk.Label(row, textvariable=out, bg=BACK, fg=TEXT, font=(font, 10 + size), anchor="w"); where.pack(side="left", fill="x", expand=True, padx=8)

    def link(parent, text, command):
        l = tk.Label(parent, text=text, bg=LINE, fg=TEXT, font=(font, 10 + size), padx=12, pady=6, cursor="hand2"); l.bind("<Button-1>", lambda e: command()); return l

    def change():
        if busy[0]: return
        d = filedialog.askdirectory(title="An SD card or USB stick, or any folder")
        if d: out.set(os.path.normpath(d))
    link(row, "Change…", change).pack(side="right")
    done = []

    def start(path):
        if busy[0]: return
        busy[0] = True; done.clear(); bar["value"] = 0; big.config(text="Building…", fg=TEXT); small.config(fg=DIM); target = out.get()

        def work():
            try:
                core.build(path, target, lambda t: news.put(("say", t)), lambda v: news.put(("bar", v)))
                news.put(("done", target))
            except core.Problem as e: news.put(("bad", str(e)))
            except OSError as e: news.put(("bad", "%s: %s" % (e.strerror or "Could not write", e.filename or "")))
            except Exception:
                log = os.path.join(os.path.expanduser("~"), "snatcher-builder-error.txt")
                with open(log, "w") as f: f.write(traceback.format_exc())
                news.put(("bad", "Something went wrong. The details are in %s" % log))
        threading.Thread(target=work, daemon=True).start()

    def choose(_=None):
        if busy[0]: return
        if done: return reveal(done[0])
        p = filedialog.askopenfilename(title="Your Snatcher disc", filetypes=[("Disc image", "*.cue *.bin *.zip"), ("All files", "*")])
        if p: start(p)
    for w in (drop, big, small): w.bind("<Button-1>", choose)

    def look():
        while not news.empty():
            kind, v = news.get()
            if kind == "say": say.set(v)
            elif kind == "bar": bar["value"] = v
            elif kind == "done":
                busy[0] = False; done.append(v); big.config(text="Done. Click to open the folder", fg=HOT)
                say.set("Copy the two folders in it, apps and cps2, to your SD card or USB stick. Then start Snatcher from the Homebrew Channel.")
            elif kind == "bad": busy[0] = False; bar["value"] = 0; big.config(text="That did not work", fg=BAD); say.set(v); small.config(fg=TEXT)
        root.after(80, look)
    look()
    if dnd:
        root.drop_target_register(dnd.DND_FILES)

        def dropped(e):
            files = [f for f in root.tk.splitlist(e.data)]
            best = sorted(files, key=lambda f: (not f.lower().endswith(".cue"), not f.lower().endswith((".bin", ".zip"))))
            if best: start(best[0])
        root.dnd_bind("<<Drop>>", dropped)
        root.dnd_bind("<<DropEnter>>", lambda e: drop.config(highlightbackground=HOT)); root.dnd_bind("<<DropLeave>>", lambda e: drop.config(highlightbackground=LINE))
        root.dnd_bind("<<Drop>>", lambda e: (drop.config(highlightbackground=LINE), dropped(e)))
    if sys.platform == "darwin":
        try: root.createcommand("::tk::mac::OpenDocument", lambda *f: start(f[0]))
        except tk.TclError: pass
    if first: root.after(300, lambda: start(first))
    root.mainloop()


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("-psn")]
    if "--selftest" in a: return core.selftest()
    if "--out" not in a: return window(a[0] if a else None)
    i = a.index("--out"); out = a[i + 1]; rest = a[:i] + a[i + 2:]; disc = [x for x in rest if not x.startswith("--")]
    if len(disc) != 1: raise SystemExit(__doc__)
    try: used = core.build(disc[0], out, copy_disc="--no-disc" not in rest)
    except core.Problem as e: raise SystemExit("Problem: %s" % e)
    print("Done: %s (translated code: %d KB)" % (out, used >> 10))


if __name__ == "__main__": main()
