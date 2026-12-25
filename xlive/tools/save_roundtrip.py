"""The save survives the xlive.dll change both ways (XliveSetup, 2026-12-24; the lead's condition for install.py --xlive).

    python work\\xlive\\tools\\save_roundtrip.py <copy> --name <You> --old <old xlive.dll> --new <new xlive.dll>

In a claimed copy, as Chris's game is set up: profile Player1 (no ProfileName: xlive_dummy.dll names it), Backend=Dummy,
a fresh COPY of Chris's Player1 save + config.ini in the copy's own folder (lpc-docs; our DLL redirects the copy's
Documents there, so Chris's files are only read). Then five starts:
    1 old xlive: load                    2 new xlive: load, loadout save (custom.save), start a chapter (warp lp2 1 2)
    3 new xlive: load (the new save)     4 old xlive: load (the save the new one wrote)
    5 new xlive: load again
Per start: campaign progress (LPC.log "warp: profile loaded"), the loadout / unlock fields our loadout screen reads
from the save (custom.*), config.ini's hash, the save file's hash. Pass: progress and fields equal in every start,
config.ini unchanged, the save file rewritten in step 2 and read back in 3-5. LPCNet.ini and xlive.dll are put back.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(WORK, "gamecopy"))
sys.path.insert(0, os.path.join(WORK, "door"))
import saveguard  # noqa: E402
import pool  # noqa: E402
import door  # noqa: E402

AGENT = os.environ.get("LPC_AGENT", "roundtrip")
FIELDS = ["custom.char", "custom.look", "custom.part0", "custom.part1", "custom.part2", "custom.part3",
          "custom.wset0", "custom.wset1", "custom.wset2", "custom.gren0", "custom.abil0", "custom.abil1",
          "custom.nick", "custom.campaign"]


def say(s):
    print("[%s] %s" % (time.strftime("%H:%M:%S"), s), flush=True)


def d(copy, *args, timeout=10):
    try:
        return door.call(*args, instance=copy, agent=AGENT, timeout=timeout)
    except ConnectionError as e:
        return {"ok": False, "error": str(e)}


def wait(pred, secs, step=2.0):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return None


def sha(p):
    try:
        return hashlib.sha1(open(p, "rb").read()).hexdigest()[:12]
    except OSError:
        return None


def mark(path):
    """Where a log stands now: (size, its first bytes)."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return (0, b"")
    return (len(data), data[:256])


def tail(path, m):
    """What the log got since mark m. LPC.log starts afresh with every game start: then all of it is new."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return ""
    off, head = m
    same = off and len(data) >= off and data[:len(head)] == head
    return (data[off:] if same else data).decode("utf-8", "replace")


def one_start(copy, label, xlive_src, do_save=False, do_play=False):
    g = os.path.join(saveguard.GAME, copy)
    saves = os.path.join(g, "lpc-docs", "CAPCOM", "LOST PLANET 2")
    sf, cf = os.path.join(saves, "Player1", saveguard.SAVE_FILE), os.path.join(saves, "config.ini")
    saveguard.put_copy(xlive_src, os.path.join(g, "xlive.dll"))
    res = {"step": label, "xlive": saveguard.xlive_features(os.path.join(g, "xlive.dll")).split(";")[0] or "0.1.0 (old)",
           "save_before": sha(sf), "config_before": sha(cf)}
    lp = os.path.join(g, "LPC.log")
    off = mark(lp)
    env = dict(os.environ, LPC_SAVEGUARD_SELFTEST="1")   # saveguard.py leaves this copy's LPCNet.ini as we set it
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        os.path.join(WORK, "gamecopy", "start_copy.ps1"), "-Copy", copy, "-Guard"],
                       capture_output=True, text=True, env=env)
    try:
        if r.returncode != 0:
            res["error"] = "start_copy exit %d" % r.returncode
            return res
        wait(lambda: d(copy, "status").get("ok"), 180)
        prof = wait(lambda: next((l for l in tail(lp, off).splitlines() if "warp: profile loaded" in l), None), 180)
        m = re.search(r"campaign progress (\d+)", prof or "")
        res["progress"] = int(m.group(1)) if m else None
        res["guard"] = next((l.split("] ", 1)[-1] for l in tail(lp, off).splitlines() if "savebak: test copy" in l), None)
        time.sleep(3)
        res["fields"] = {f: d(copy, "read", f).get("value") for f in FIELDS}
        if do_save:
            # the loadout screen at the title saves through LP2's own request (sPlanetStorage 0x008646C0(3, 0))
            o = d(copy, "write", "custom.open", "1")
            time.sleep(2)
            s = d(copy, "write", "custom.save", "1")
            res["save_req"] = (o.get("ok"), s.get("ok"), s.get("error"))
            done = wait(lambda: (lambda v: v if v in (3, 4) else None)(d(copy, "read", "custom.saveState").get("value")), 60, 1)
            res["save_state"] = {3: "done", 4: "failed"}.get(done, "no answer")
            time.sleep(3)
            d(copy, "write", "custom.open", "0")   # saved already; close the loadout room (warp starts only from the title)
            wait(lambda: d(copy, "read", "scene").get("scene") != "aCustomize", 30, 1)
            # then play on: a chapter start (the Continue line itself isn't pressed; warp starts the chapter)
            w = d(copy, "warp", "lp2", "1", "2")
            st = wait(lambda: (lambda s: s if s.get("state") in ("done", "failed") else None)(d(copy, "warp", "status")), 180, 3)
            res["chapter"] = (st or {}).get("text") or w.get("error")
            time.sleep(10)
        if do_play:
            # play on in a chapter: start it, take a data post (LP2's checkpoint), then end the chapter the way its
            # scripts do (clearArea): LP2's results flow writes the save
            w = d(copy, "warp", "lp2", "1", "2")
            st = wait(lambda: (lambda s: s if s.get("state") in ("done", "failed") else None)(d(copy, "warp", "status")), 180, 3)
            res["chapter"] = (st or {}).get("text") or w.get("error")
            time.sleep(8)
            for n in range(4):
                d(copy, "write", "ui.posttest", str(n))
                time.sleep(4)
            res["posts"] = [l.split("] ", 1)[-1] for l in tail(lp, off).splitlines() if "tab: post test" in l]
            before = sha(sf)
            c = d(copy, "write", "ui.clear", "1")
            res["clear"] = c.get("ok") or c.get("error")
            t0 = time.time()
            while time.time() - t0 < 40 and sha(sf) == before:
                if d(copy, "read", "ui.alert").get("value"):
                    d(copy, "write", "ui.alert", "1")
                time.sleep(3)
            res["clear_saved_after_s"] = round(time.time() - t0) if sha(sf) != before else None
            res["scene_end"] = d(copy, "read", "scene").get("scene")
            time.sleep(5)
    finally:
        subprocess.run([sys.executable, os.path.join(WORK, "gamecopy", "warm.py"), "stop", copy], capture_output=True, text=True)
        time.sleep(3)
    res["save_after"], res["config_after"] = sha(sf), sha(cf)
    say("%s: xlive %s, progress %s, save %s -> %s, config %s -> %s%s" % (
        label, res["xlive"], res.get("progress"), res["save_before"], res["save_after"], res["config_before"],
        res["config_after"], (", save request %s" % res.get("save_state")) if do_save else ""))
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy")
    ap.add_argument("--name", required=True)
    ap.add_argument("--old", required=True)
    ap.add_argument("--new", required=True)
    ap.add_argument("--json")
    ap.add_argument("--leg", action="store_true", help="only the last leg on the copy's current Player1 save: new xlive "
                    "(chapter, data post, chapter end = a save) -> old xlive -> new xlive")
    a = ap.parse_args()
    if a.name.lower() not in (pool.read_claim(a.copy) or "").lower() or pool.running().get(a.copy):
        say("refused: game\\%s must be claimed by %s and idle" % (a.copy, a.name))
        return 2
    g = os.path.join(saveguard.GAME, a.copy)
    net, xl = os.path.join(g, "LPCNet.ini"), os.path.join(g, "xlive.dll")
    net_raw, xl_raw = open(net, "rb").read(), open(xl, "rb").read()
    chris = saveguard.snapshot()
    out = []
    try:
        for k, v in (("Backend", "Dummy"), ("ProfileName", ""), ("SaveRoot", "lpc-docs"), ("Dummy", "1")):
            saveguard.ini_set(net, "Net", k, v)
        if a.leg:
            out.append(one_start(a.copy, "A new+play", a.new, do_play=True))
            out.append(one_start(a.copy, "B old", a.old))
            out.append(one_start(a.copy, "C new", a.new))
            raise StopIteration
        saves = os.path.join(g, "lpc-docs", "CAPCOM", "LOST PLANET 2")
        saveguard.put_copy(os.path.join(saveguard.LP2_SAVES, "Player1", saveguard.SAVE_FILE),
                           os.path.join(saves, "Player1", saveguard.SAVE_FILE))
        saveguard.put_copy(os.path.join(saveguard.LP2_SAVES, "config.ini"), os.path.join(saves, "config.ini"))
        say("a fresh copy of Chris's Player1 save + config.ini in game\\%s\\lpc-docs (profile Player1, Backend=Dummy)" % a.copy)
        out.append(one_start(a.copy, "1 old", a.old))
        out.append(one_start(a.copy, "2 new+save", a.new, do_save=True))
        out.append(one_start(a.copy, "3 new", a.new))
        out.append(one_start(a.copy, "4 old", a.old))
        out.append(one_start(a.copy, "5 new", a.new))
    except StopIteration:
        pass
    finally:
        for p, raw in ((net, net_raw), (xl, xl_raw)):
            with open(p + ".rt-tmp", "wb") as f:
                f.write(raw)
            os.replace(p + ".rt-tmp", p)
        say("LPCNet.ini and xlive.dll put back")
    if a.leg:
        A = out[0] if out else {}
        later = out[1:]
        saved = bool(A.get("save_after")) and A.get("save_after") != A.get("save_before")
        checkpoint = any("captured" in l for l in A.get("posts") or [])
        read_back = all(r.get("save_before") == A.get("save_after") and r.get("progress") is not None for r in later)
        prog = {r.get("progress") for r in later}
        fields = {json.dumps(r.get("fields"), sort_keys=True) for r in later}
        chris_same = not saveguard.diff(chris, saveguard.snapshot())
        ok = len(out) == 3 and checkpoint and read_back and len(prog) == 1 and len(fields) == 1 and chris_same
        say("leg: data posts: %s" % ("; ".join(A.get("posts") or []) or "none"))
        say("leg: chapter %s, checkpoint %s, chapter end %s, save rewritten in play: %s (after %s s, %s -> %s); old then new loaded it: "
            "progress %s, fields equal %s; Chris's own files unchanged: %s" % (
                A.get("chapter"), checkpoint, A.get("scene_end"), saved, A.get("clear_saved_after_s"), A.get("save_before"), A.get("save_after"),
                sorted(prog, key=str), len(fields) == 1, chris_same))
        say("PASS" if ok else "FAIL")
        if a.json:
            with open(a.json, "w") as f:
                json.dump(out, f, indent=1)
        return 0 if ok else 1
    prog = {r.get("progress") for r in out}
    fields = {json.dumps(r.get("fields"), sort_keys=True) for r in out}
    cfg = {r.get("config_after") for r in out} | {out[0].get("config_before")}
    saved = out[1].get("save_after") != out[1].get("save_before") if len(out) > 1 else False
    chris_same = not saveguard.diff(chris, saveguard.snapshot())
    ok = len(out) == 5 and len(prog) == 1 and None not in prog and len(fields) == 1 and len(cfg) == 1 and saved and chris_same
    say("progress in every start: %s; loadout/unlock fields equal: %s; config.ini unchanged: %s; the new xlive "
        "rewrote the save: %s; Chris's own files unchanged: %s" % (sorted(prog, key=str), len(fields) == 1, len(cfg) == 1,
                                                                   saved, chris_same))
    say("PASS" if ok else "FAIL")
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
