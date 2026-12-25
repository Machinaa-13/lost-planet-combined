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
    python work\\gamecopy\\saveguard.py lpc-check          Chris's game\\LP2 (nativePC\\lpc and the program files) against
                                                          what install.py wrote last: exit 1 and every file that
                                                          something else changed (below)
    python work\\gamecopy\\saveguard.py shared <copy|all>  the copy's own files (DLLs, ini) that are in truth the same
                                                          file as game\\LP2's or another copy's; pool.py claim warns too
    python work\\gamecopy\\saveguard.py lpc-accept --by <you> <file ...|all>
                                                          the lead, after looking: these files are right as they are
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


def steam_backend(path):
    """"real" / "stub": was this xlive.dll of ours built with the Steamworks SDK? "" = no such file."""
    try:
        return "real" if b"SteamAPI_InitFlat" in open(path, "rb").read() else "stub"
    except OSError:
        return ""


def loses_steam(new, old):
    """True when xlive.dll `new` has only the stub of the Steam backend and would replace `old` with the real one."""
    return steam_backend(new) != "real" and steam_backend(old) == "real"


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
    if loses_steam(dll, XLIVE_STORE):
        print("refused: %s has only a stub of the Steam backend, %s has the real one" % (dll, XLIVE_STORE))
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


# ---------------------------------------------------------------- the lpc alarm (Turbo3 2026-12-24)
# The copies' lpc files are hard links to game\\LP2's, so a tool that writes one in place changes Chris's game and every
# copy (lp1_hud.py --copy LP2x, 2026-12-24). lp1-port\\lpcio.py is how our tools write; this notices the ones that don't.
# The reference (game\\lpc-guard\\reference.json: size, date, hash of every file) is written by install.py at its end.
# scenarios\\run.py and the train compare before and after: size and date of all files (0.4 s), the hash only where one
# of them moved, and LPC_SAMPLE files at random. os.stat on every path, never os.scandir's cached entry: NTFS keeps the
# old size and date in a folder's listing when the file is written through ANOTHER of its links - this very accident.
# The same for the program files (2026-12-24: LP2f\\dinput8.dll was a hard link to Chris's, install_build.ps1 wrote a test
# build through it). LPC.ini may change once Chris has played: LPC.log is written at every start of the game.
LPC_ROOT = os.path.join(GAME, "LP2")
LPC_DATA = "nativePC/lpc"
PROGRAM = ("dinput8.dll", "dinput8.pdb", "lpc_game.dll", "xlive.dll", "xlive_dummy.dll", "steam_api.dll", "LPC.sym",
           "LPC.types", "LPC.ini", "LPCNet.ini", "LP2DX11.exe")
PLAYER_MAY = ("LPC.ini", "LPCNet.ini")
# files a copy must have for itself (make_second_instance.ps1's list + what the installs and the game write)
OWN = ("dinput8.dll", "dinput8.pdb", "lpc_game.dll", "xlive.dll", "xlive_dummy.dll", "LPC.sym", "LPC.types", "LPC.ini",
       "LPCNet.ini", "LPC.laa", "LPC.warp", "LPC.log", "xlive.log", "LPCStats.ini", "LPCUnlocks.ini", "LPCChallenges.ini",
       "LPC.installed", "LPCNet.installed", "LPC.installed_data.json", "files-used.csv", "door-log.csv", "rebuild-verify.csv")
LPC_GUARD = os.path.join(GAME, "lpc-guard")
LPC_REF = os.path.join(LPC_GUARD, "reference.json")
LPC_LOG = os.path.join(LPC_GUARD, "alarm.log")
INSTALL_LOCK = os.path.join(ROOT, "work", "scratch", "merge", "install.lock")
LPC_SKIP = ("nativepc/lpc/construct/",)      # the game itself writes here (Construct: maps, prefabs, bakes)
LPC_SAMPLE = 40


def _lpc_hash(p):
    try:
        with open(p, "rb") as f:
            return hashlib.file_digest(f, lambda: hashlib.blake2b(digest_size=12)).hexdigest()
    except OSError as e:
        return "unreadable: %s" % e


def _lpc_hashes(root, rels):
    from concurrent.futures import ThreadPoolExecutor
    rels = list(rels)
    with ThreadPoolExecutor(8) as ex:
        return dict(zip(rels, ex.map(lambda r: _lpc_hash(os.path.join(root, r)), rels)))


def lpc_scan(root=None):
    """{path relative to game\\LP2: (size, date in ns)} of the program files and everything under nativePC\\lpc"""
    root = root or LPC_ROOT
    out = {}
    for f in PROGRAM:
        try:
            st = os.stat(os.path.join(root, f))
            out[f] = (st.st_size, st.st_mtime_ns)
        except OSError:
            pass
    for dp, _, fns in os.walk(os.path.join(root, LPC_DATA)):
        for f in fns:
            p = os.path.join(dp, f)
            rel = os.path.relpath(p, root).replace("\\", "/")
            if rel.lower().startswith(LPC_SKIP) or rel.lower().endswith(".tmp"):
                continue
            try:
                st = os.stat(p)
            except OSError:
                continue
            out[rel] = (st.st_size, st.st_mtime_ns)
    return out


def _lpc_load():
    try:
        with open(LPC_REF, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def lpc_reference_at():
    return (_lpc_load() or {}).get("at") or ""


def _lpc_save(files, by):
    os.makedirs(LPC_GUARD, exist_ok=True)
    tmp = "%s.%d.tmp" % (LPC_REF, os.getpid())
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump({"at": time.strftime("%Y-%m-%d %H:%M:%S"), "by": by, "files": files}, f)
    os.replace(tmp, LPC_REF)


def lpc_reference(by, root=None):
    """The state now becomes the reference (install.py's last act). Only files whose size or date moved are read
    (the first time: all of them, 12 s). Returns (files, read)."""
    root = root or LPC_ROOT
    old = (_lpc_load() or {}).get("files") or {}
    now = lpc_scan(root)
    h = _lpc_hashes(root, [r for r, st in now.items() if tuple(old.get(r, ())[:2]) != st])
    _lpc_save({r: [st[0], st[1], h.get(r) or old[r][2]] for r, st in now.items()}, by)
    return len(now), len(h)


def install_running():
    """pid of a running merge\\install.py (it changes game\\LP2's lpc rightly), or None."""
    try:
        with open(INSTALL_LOCK) as f:
            pid = int(f.read().split()[0])
    except (OSError, ValueError, IndexError):
        return None
    import pool
    return pid if pool.pid_alive(pid) else None


def lpc_check(root=None, own_install=False):
    """(changed, note). changed = [(file, what happened)] that install.py did not do; note = why nothing was compared
    ("" when it was). own_install: install.py itself asks (its own lock is not a reason to wait)."""
    root = root or LPC_ROOT
    import random
    for _ in range(3):
        if not own_install and install_running():
            return [], "install.py is running (pid %s): not compared" % install_running()
        ref = _lpc_load()
        if not ref:
            return [], "no reference yet (merge\\install.py writes it): not compared"
        old, now = ref["files"], lpc_scan(root)
        moved = [r for r, st in now.items() if r in old and tuple(old[r][:2]) != st]
        same = [r for r in now if r in old and tuple(old[r][:2]) == now[r]]
        h = _lpc_hashes(root, moved + [r for r in same if r in PROGRAM] + random.sample(same, min(LPC_SAMPLE, len(same))))
        try:
            played = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(os.stat(os.path.join(root, "LPC.log")).st_mtime)) > ref["at"]
        except OSError:
            played = False
        out = []
        for r in sorted(set(old) | set(now)):
            if played and r in PLAYER_MAY:
                continue
            when = time.strftime("%m-%d %H:%M:%S", time.localtime(now[r][1] / 1e9)) if r in now else ""
            if r not in now:
                out.append((r, "is gone (%d bytes)" % old[r][0]))
            elif r not in old:
                out.append((r, "is new (%d bytes, written %s)" % (now[r][0], when)))
            elif r in h and h[r] != old[r][2]:
                out.append((r, "other content (%d -> %d bytes, written %s, %d hard links)" % (
                    old[r][0], now[r][0], when, os.stat(os.path.join(root, r)).st_nlink)))
        # an install that started or ended while we looked: look again
        if out and not own_install and (install_running() or (_lpc_load() or {}).get("at") != ref.get("at")):
            continue
        return out, ""
    return [], "install.py kept changing it: not compared"


def lpc_alarm(where, changed, show=30):
    """Loud: prints the files, and one entry in game\\lpc-guard\\alarm.log. Returns the text."""
    ref = _lpc_load() or {}
    lines = ["LPC ALARM %s (%s): %d file(s) of Chris's game\\LP2 were changed, and not by install.py "
             "(reference: %s, %s):" % (time.strftime("%Y-%m-%d %H:%M:%S"), where, len(changed), ref.get("by"), ref.get("at"))]
    lines += ["  %s  %s" % c for c in changed[:show]]
    if len(changed) > show:
        lines.append("  ... and %d more" % (len(changed) - show))
    lines += ["Somebody wrote through a copy's hard link, or straight into game\\LP2. The time above says when: whose tool ran then?",
              "Tell the lead now, repair nothing yourself. Right as it is: the lead runs  python work\\gamecopy\\saveguard.py "
              "lpc-accept --by <name> <file ...|all>"]
    text = "\n".join(lines)
    print("\n" + "!" * 100 + "\n" + text + "\n" + "!" * 100, flush=True)
    try:
        os.makedirs(LPC_GUARD, exist_ok=True)
        with open(LPC_LOG, "a", encoding="utf-8") as f:
            f.write(text + "\n\n")
    except OSError:
        pass
    return text


def lpc_guard(where, say=print):
    """Compare and shout. True = something else than install.py changed game\\LP2's lpc. Never raises: a broken guard
    says so and stops nobody."""
    try:
        changed, note = lpc_check()
    except Exception as e:  # noqa: BLE001
        say("WARN lpc guard (%s): %s: %s" % (where, type(e).__name__, e))
        return False
    if changed:
        lpc_alarm(where, changed)
        return True
    if note:
        say("lpc guard (%s): %s" % (where, note))
    return False


def shared_files(copy):
    """[(file, the other places)]: files of OWN that this copy shares with game\\LP2 or another copy (one file, two
    names: whoever writes one writes both)."""
    out, others = [], None
    for f in OWN:
        p = os.path.join(GAME, copy, f)
        try:
            if os.stat(p).st_nlink < 2:
                continue
        except OSError:
            continue
        if others is None:
            others = [c for c in sorted(os.listdir(GAME)) if c != copy and os.path.isdir(os.path.join(GAME, c))]
        at = []
        for c in others:
            q = os.path.join(GAME, c, f)
            try:
                if os.path.samefile(p, q):
                    at.append("game\\" + c)
            except OSError:
                pass
        out.append((f, at or ["another name of the same file"]))
    return out


def shared_warning(copy, say=print):
    """pool.py claim. True when there was something to say."""
    s = shared_files(copy)
    for f, at in s:
        say("WARN game\\%s\\%s is the same file as %s (hard link): writing one writes the other%s. Tell the lead; "
            "install_build.ps1 cuts it for the files it installs." % (
                copy, f, ", ".join(a + "\\" + f if a.startswith("game") else a for a in at),
                " - CHRIS'S GAME" if "game\\LP2" in at else ""))
    return bool(s)


def lpc_accept(names, by):
    ref = _lpc_load()
    if not ref:
        print("no reference yet: nothing to accept")
        return 1
    changed = dict(lpc_check()[0])
    want = sorted(changed) if names == ["all"] else [n.replace("\\", "/") for n in names]
    files, now = ref["files"], lpc_scan()
    for n in want:
        if n not in changed:
            print("  %s: not changed, nothing to accept" % n)
            continue
        if n in now:
            files[n] = [now[n][0], now[n][1], _lpc_hash(os.path.join(LPC_ROOT, n))]
        else:
            files.pop(n, None)
        print("  accepted: %s  %s" % (n, changed[n]))
    _lpc_save(files, "%s; accepted by %s %s" % ((ref.get("by") or "").split(";")[0], by, time.strftime("%m-%d %H:%M")))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for n in ("ensure", "check"):
        sub.add_parser(n).add_argument("copy", help="LP2b..LP2z, or all (every idle copy)")
    sub.add_parser("publish-xlive").add_argument("dll")
    sub.add_parser("snapshot").add_argument("file")
    sub.add_parser("verify").add_argument("file")
    sub.add_parser("lpc-check")
    sub.add_parser("shared").add_argument("copy", help="LP2b..LP2z, or all")
    sub.add_parser("lpc-reference").add_argument("--by", required=True)
    p = sub.add_parser("lpc-accept")
    p.add_argument("--by", required=True)
    p.add_argument("files", nargs="+")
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
    if a.cmd == "lpc-check":
        t = time.time()
        if lpc_guard("lpc-check"):
            return 1
        print("saveguard: lpc compared in %.1f s: no alarm" % (time.time() - t))
        return 0
    if a.cmd == "shared":
        import pool
        cs = [c for c in pool.copies() if COPY_RX.match(c)] if a.copy == "all" else [a.copy]
        bad = [c for c in cs if shared_warning(c)]
        print("saveguard: %d copies looked at, %d share a file they should have for themselves" % (len(cs), len(bad)))
        return 1 if bad else 0
    if a.cmd == "lpc-reference":
        t = time.time()
        n, h = lpc_reference(a.by)
        print("saveguard: %d file(s) are the reference now (%d read, %.1f s)" % (n, h, time.time() - t))
        return 0
    if a.cmd == "lpc-accept":
        return lpc_accept(a.files, a.by)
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
