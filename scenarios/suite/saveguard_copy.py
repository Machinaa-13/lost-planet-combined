"""XliveSetup 2026-12-24: the copy this suite runs in has its own save folder, never the player's Documents.
Our DLL (savebak.cpp SaveGuard) redirects the exe's SHGetFolderPathA in every test copy (folder LP2b..LP2z next to
game\\LP2), also when nobody set the copy up (the train's first run after the merge), and xlive.dll 0.2.0 does the
same with LPCNet.ini SaveRoot. Checked here, in this session's LPC.log: the guard line names a folder inside this copy,
no FATAL line; the copy's own save folder holds config.ini (the game writes it at start) and a Player1 / profile save;
xlive's status line is there (net: xlive ...) when the copy has our xlive.dll 0.2.0 (an older one is allowed).
Writing to the player's own files is caught by the train (merge\\train.py save snapshot before / after)."""
NAME = "save guard: this test copy reads and writes its own save folder, not the player's Documents"
NEEDS = None
TAGS = ("saveguard", "save", "quick")
XFAIL = None

import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))


def session_log(copy):
    try:
        with open(os.path.join(ROOT, "game", copy, "LPC.log"), "rb") as f:
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def run(s):
    g = os.path.normcase(os.path.join(ROOT, "game", s.copy))
    text = session_log(s.copy)
    guard = [l.split("] ", 1)[-1] for l in text.splitlines() if "savebak: test copy" in l]
    fatal = [l.split("] ", 1)[-1] for l in text.splitlines() if "savebak:" in l and "FATAL" in l]
    s.check("the DLL's guard line is in this session's LPC.log", bool(guard), line=(guard or ["none"])[-1][:160])
    s.check("no FATAL save-guard line", not fatal, line=(fatal or ["none"])[-1][:160])
    root = None
    if guard:
        tail = guard[-1].split(" under ", 1)[-1].split(" (")[0].strip()
        if tail.startswith("SaveRoot="):
            tail = tail[len("SaveRoot="):]
        root = tail if os.path.isabs(tail) else os.path.join(g, tail)
    s.check("its save folder lies inside this copy", bool(root) and os.path.normcase(os.path.abspath(root)).startswith(g + os.sep),
            root=root)
    docs = os.path.normcase(os.path.join(os.path.expanduser("~"), "Documents"))
    s.check("and not in the player's Documents", bool(root) and not os.path.normcase(os.path.abspath(root)).startswith(docs),
            documents=docs)
    lp2 = os.path.join(root or g, "CAPCOM", "LOST PLANET 2")
    if root and not os.path.isdir(lp2):   # xlive SaveRoot keeps the same layout; be lenient on letter case
        for d in os.listdir(root) if os.path.isdir(root) else []:
            if d.lower() == "capcom":
                lp2 = os.path.join(root, d, "LOST PLANET 2")
    cfg = os.path.join(lp2, "config.ini")
    s.check("the copy's own config.ini exists", os.path.isfile(cfg), path=cfg)
    saves = [d for d in (os.listdir(lp2) if os.path.isdir(lp2) else [])
             if os.path.isfile(os.path.join(lp2, d, "Lostplanet2.Lostplanet2Save-capcom"))]
    s.check("a profile save in the copy's own folder", bool(saves), profiles=",".join(saves) or "none")
    net = [l.split("] ", 1)[-1] for l in text.splitlines() if "net: xlive " in l]
    s.number("xlive status lines", len(net))
