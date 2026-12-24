"""Save guard (XliveSetup, 2026-12-24): test copies never touch the player's own LP2 save or settings.

LP2 keeps its save and config.ini in Documents\\CAPCOM\\LOST PLANET 2\\ (the profile folder is named after the gamer
name; xlive_dummy.dll answers "Player1"). Every copy used to share that folder with Chris's game, so test runs wrote
his save (11-06 .. 12-23) and his config.ini (11-25: RefreshRate). Now each copy has its own:

    LPCNet.ini [Net] SaveRoot=lpc-docs       the copy's own "Documents" (our xlive.dll redirects SHGetFolderPathA)
               [Net] ProfileName=<copy>      the profile folder's name (our xlive.dll renames the dummy's Player1)
    game\\<copy>\\lpc-docs\\CAPCOM\\LOST PLANET 2\\<copy>\\  seeded once from a COPY of Player1's save; config.ini once
                                             from a copy of the player's (both only read)

Our DLL (savebak.cpp SaveGuard) also redirects the folder by itself in any copy (even without these keys or with an
older xlive.dll): a folder LP2b..LP2z next to game\\LP2\\LP2DX11.exe. Chris's game\\LP2 and any player's folder are
never touched.

    python work\\gamecopy\\saveguard.py ensure <copy>      set the copy up (keys, xlive.dll, seed); start_copy.ps1 and
                                                          pool.py claim call it. Exit 0 ok, 1 refused.
    python work\\gamecopy\\saveguard.py check <copy>       only check (exit 0 / 1, one line why)
    python work\\gamecopy\\saveguard.py ensure all          every idle copy at once (the roll-out); running ones at their next start
    python work\\gamecopy\\saveguard.py publish-xlive <dll>  the xlive.dll copies get (game\\lpc-xlive\\xlive.dll); needs
                                                          the LPCNET_FEATURES tag with saveroot
    python work\\gamecopy\\saveguard.py snapshot <file.json> / verify <file.json>
                                                          hashes of the player's save folder (every file under
                                                          Documents\\CAPCOM\\LOST PLANET 2, one level of folders) and
                                                          LP1's (AppData\\Local\\capcom\\lostplanet); verify exits 1
                                                          and names every file that changed (the train's guard)
Never writes under Documents or AppData; never writes game\\LP2.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(ROOT, "game")
COPY_RX = re.compile(r"^LP2[b-z]$")
DOCS = os.path.join(os.path.expanduser("~"), "Documents")
LP2_SAVES = os.path.join(DOCS, "CAPCOM", "LOST PLANET 2")
LP1_SAVES = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.join(os.path.expanduser("~"), "AppData", "Local"),
                         "capcom", "lostplanet")
SAVE_FILE = "Lostplanet2.Lostplanet2Save-capcom"
PLAYER = "Player1"
SAVE_ROOT = "lpc-docs"
XLIVE_STORE = os.path.join(GAME, "lpc-xlive", "xlive.dll")
FEATURE = b"LPCNET_FEATURES="


def xlive_features(path):
    """The LPCNET_FEATURES tag of an xlive.dll ("" when it has none: an older build or the dummy)."""
    try:
        b = open(path, "rb").read()
    except OSError:
        return ""
    i = b.find(FEATURE)
    if i < 0:
        return ""
    j = b.find(b"\0", i)
    return b[i + len(FEATURE):j].decode("ascii", "replace")


def has_saveroot(path):
    return "saveroot;" in xlive_features(path)


# ---- LPCNet.ini: tiny reader / writer that keeps every other line as it is
def ini_get(path, sec, key):
    cur = None
    try:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        return None
    for l in lines:
        t = l.strip()
        m = re.match(r"^\[(.+)\]$", t)
        if m:
            cur = m.group(1)
            continue
        if cur and cur.lower() == sec.lower():
            m = re.match(r"^%s\s*=\s*([^;]*)" % re.escape(key), t, re.I)
            if m:
                return m.group(1).strip()
    return None


def ini_set(path, sec, key, value):
    """Set [sec] key=value. Written as a new file (temp + replace), never in place: a hard link stays untouched."""
    try:
        raw = open(path, "rb").read().decode("utf-8", "replace")
    except OSError:
        raw = ""
    nl = "\r\n" if "\r\n" in raw or not raw else "\n"
    lines = raw.replace("\r\n", "\n").split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    cur, done, sec_end = None, False, None
    for i, l in enumerate(lines):
        t = l.strip()
        m = re.match(r"^\[(.+)\]$", t)
        if m:
            if cur and cur.lower() == sec.lower() and sec_end is None:
                sec_end = i
            cur = m.group(1)
            continue
        if cur and cur.lower() == sec.lower() and re.match(r"^%s\s*=" % re.escape(key), t, re.I):
            lines[i] = "%s=%s" % (key, value)
            done = True
    if not done:
        if cur and cur.lower() == sec.lower() and sec_end is None:
            sec_end = len(lines)
        if sec_end is None:
            lines += ["[%s]" % sec, "%s=%s" % (key, value)]
        else:
            lines.insert(sec_end, "%s=%s" % (key, value))
    tmp = path + ".saveguard-tmp"
    with open(tmp, "wb") as f:
        f.write((nl.join(lines) + nl).encode("utf-8"))
    os.replace(tmp, path)


def put_copy(src, dst):
    """dst = a new file with src's bytes (src only read). An existing dst (maybe a hard link) is replaced, not written."""
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tmp = dst + ".saveguard-tmp"
    shutil.copyfile(src, tmp)
    os.replace(tmp, dst)


def copy_dirs(copy):
    g = os.path.join(GAME, copy)
    root = os.path.join(g, SAVE_ROOT)
    return g, root, os.path.join(root, "CAPCOM", "LOST PLANET 2")


def check(copy):
    """None when the copy is safe to start, else one sentence why not."""
    if not COPY_RX.match(copy or ""):
        return "%s is not a test copy (LP2b..LP2z)" % copy
    g, root, saves = copy_dirs(copy)
    net = os.path.join(g, "LPCNet.ini")
    sr = ini_get(net, "Net", "SaveRoot")
    if not sr:
        return "game\\%s\\LPCNet.ini has no [Net] SaveRoot (its save would be the player's own)" % copy
    full = sr if re.match(r"^[A-Za-z]:", sr) else os.path.join(g, sr)
    if os.path.normcase(os.path.abspath(full)).startswith(os.path.normcase(os.path.abspath(DOCS))):
        return "game\\%s's SaveRoot points into Documents" % copy
    return None


def ensure(copy, say=print):
    """Sets the copy up; returns None when it is safe, else why not (then it must not start)."""
    if not COPY_RX.match(copy or ""):
        return "%s is not a test copy (LP2b..LP2z): refused" % copy
    g, root, saves = copy_dirs(copy)
    if os.environ.get("LPC_SAVEGUARD_SELFTEST") == "1":   # saveguard_test.py / save_roundtrip.py set the copy up themselves
        say("saveguard: SELFTEST: game\\%s left as the test set it up (our DLL still isolates its save folder)" % copy)
        return None
    if not os.path.exists(os.path.join(g, "LP2DX11.exe")):
        return "game\\%s not found" % copy
    net = os.path.join(g, "LPCNet.ini")
    changed = []
    if ini_get(net, "Net", "SaveRoot") != SAVE_ROOT:
        ini_set(net, "Net", "SaveRoot", SAVE_ROOT)
        changed.append("SaveRoot=" + SAVE_ROOT)
    prof = ini_get(net, "Net", "ProfileName")
    if not prof:   # coop_pair.py sets its own (CoopHost / CoopGuest): kept
        ini_set(net, "Net", "ProfileName", copy)
        prof = copy
        changed.append("ProfileName=" + copy)
    xl = os.path.join(g, "xlive.dll")
    if not has_saveroot(xl):
        if not has_saveroot(XLIVE_STORE):   # our DLL still redirects the save folder by itself (savebak.cpp)
            say("saveguard: game\\%s keeps its older xlive.dll (no new one in %s); our DLL redirects the save "
                "folder by itself" % (copy, XLIVE_STORE))
        elif os.path.exists(xl):
            bak = xl + ".pre-saveroot"
            if not os.path.exists(bak):
                os.replace(xl, bak)
        if has_saveroot(XLIVE_STORE):
            put_copy(XLIVE_STORE, xl)
            changed.append("xlive.dll %s" % xlive_features(xl).split(";")[0])
    os.makedirs(saves, exist_ok=True)
    seeded = []
    for name in sorted({prof, copy}):
        dst = os.path.join(saves, name, SAVE_FILE)
        src = os.path.join(LP2_SAVES, PLAYER, SAVE_FILE)
        if not os.path.exists(dst) and os.path.exists(src):
            put_copy(src, dst)
            with open(os.path.join(saves, name, "seeded.txt"), "w") as f:
                f.write("save copied from Player1 (read only) by gamecopy\\saveguard.py %s\n" % time.strftime("%Y-%m-%d %H:%M"))
            seeded.append(name)
    cfg_src, cfg_dst = os.path.join(LP2_SAVES, "config.ini"), os.path.join(saves, "config.ini")
    if not os.path.exists(cfg_dst) and os.path.exists(cfg_src):
        put_copy(cfg_src, cfg_dst)
        seeded.append("config.ini")
    why = check(copy)
    if changed or seeded:
        say("saveguard: game\\%s: %s%s" % (copy, ", ".join(changed) or "keys ok",
                                           ("; seeded " + ", ".join(seeded)) if seeded else ""))
    return why


def publish_xlive(dll):
    if not has_saveroot(dll):
        print("refused: %s has no LPCNET_FEATURES tag with saveroot" % dll)
        return 1
    put_copy(dll, XLIVE_STORE)
    print("published %s (%s) -> %s" % (dll, xlive_features(dll), XLIVE_STORE))
    return 0


def snapshot():
    """{relative path: sha1} of the player's LP2 save folder (one level of subfolders) and LP1's save folder."""
    out = {}
    for tag, base in (("lp2", LP2_SAVES), ("lp1", LP1_SAVES)):
        if not os.path.isdir(base):
            continue
        for dp, dns, fns in os.walk(base):
            if os.path.relpath(dp, base).count(os.sep) >= 1:
                dns[:] = []
            for f in fns:
                p = os.path.join(dp, f)
                try:
                    h = hashlib.sha1(open(p, "rb").read()).hexdigest()
                except OSError as e:
                    h = "unreadable: %s" % e
                out["%s/%s" % (tag, os.path.relpath(p, base).replace("\\", "/"))] = h
    return out


def diff(before, after):
    keys = sorted(set(before) | set(after))
    return [(k, before.get(k), after.get(k)) for k in keys if before.get(k) != after.get(k)]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for n in ("ensure", "check"):
        sub.add_parser(n).add_argument("copy", help="LP2b..LP2z, or all (every idle copy)")
    sub.add_parser("publish-xlive").add_argument("dll")
    sub.add_parser("snapshot").add_argument("file")
    sub.add_parser("verify").add_argument("file")
    a = ap.parse_args(argv)
    if a.cmd in ("ensure", "check") and a.copy in ("--all", "all"):
        import pool
        run, bad = pool.running(), 0
        for c in pool.copies():
            if not COPY_RX.match(c):
                continue
            if run.get(c):
                print("saveguard: game\\%s runs: set up at its next start (start_copy.ps1)" % c)
                continue
            why = ensure(c) if a.cmd == "ensure" else check(c)
            print("saveguard: game\\%s %s" % (c, "ok" if not why else "REFUSED: " + why))
            bad += bool(why)
        return 1 if bad else 0
    if a.cmd in ("ensure", "check"):
        why = ensure(a.copy) if a.cmd == "ensure" else check(a.copy)
        print("saveguard: game\\%s %s" % (a.copy, "ok: own save and config.ini under %s" % SAVE_ROOT if not why
                                          else "REFUSED: " + why))
        return 0 if not why else 1
    if a.cmd == "publish-xlive":
        return publish_xlive(a.dll)
    if a.cmd == "snapshot":
        s = snapshot()
        os.makedirs(os.path.dirname(os.path.abspath(a.file)), exist_ok=True)
        with open(a.file, "w") as f:
            json.dump({"at": time.strftime("%Y-%m-%d %H:%M:%S"), "files": s}, f, indent=1)
        print("saveguard: snapshot of %d file(s) of the player's saves -> %s" % (len(s), a.file))
        return 0
    if a.cmd == "verify":
        before = json.load(open(a.file))["files"]
        d = diff(before, snapshot())
        if not d:
            print("saveguard: the player's saves and settings are unchanged (%d file(s))" % len(before))
            return 0
        print("SAVEGUARD ALARM: the player's own save / settings changed since %s:" % a.file)
        for k, b, n in d:
            print("  %s: %s -> %s" % (k, (b or "absent")[:12], (n or "deleted")[:12]))
        return 1
    return 2


if __name__ == "__main__":
    sys.exit(main())
