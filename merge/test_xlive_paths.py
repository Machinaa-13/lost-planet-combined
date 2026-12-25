#!/usr/bin/env python3
"""The xlive build finds game\\LP2 and the Steamworks SDK from any worktree, and a stub of the Steam backend never replaces
the real one (Turbo3 2026-12-25). Made-up folders in TEMP; nothing real is written.

    python work\\merge\\test_xlive_paths.py [--build]     --build: also builds this worktree's xlive.dll twice (real, stub)
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mergelib as ml  # noqa: E402
import xlive_step as xs  # noqa: E402

P, SG = xs.xlive_paths, xs.saveguard
REAL = b"LPC xlive.dll\0LPCNET_FEATURES=0.2.0;saveroot;\0SteamAPI_InitFlat\0"
STUB = b"LPC xlive.dll\0LPCNET_FEATURES=0.3.0;saveroot;\0"
BAD = []


def check(name, ok, info=""):
    print("%s %s %s" % ("ok  " if ok else "FAIL", name, "" if ok else info))
    if not ok:
        BAD.append(name)


def put(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    return path


def read(p):
    with open(p, "rb") as f:
        return f.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", action="store_true")
    a = ap.parse_args()
    keep = {v: os.environ.pop(v, None) for v in ("LPC_GAME_DIR", "LPC_STEAM_SDK")}
    was = ml.WORK, ml.GAME, SG.GAME, SG.XLIVE_STORE, SG.LP2_SAVES
    root = tempfile.mkdtemp(prefix="lpc xlive ")          # with a space, as the project's folder
    work, game = os.path.join(root, "work"), os.path.join(root, "game")
    lp2, sdk = os.path.join(game, "LP2"), os.path.join(work, P.SDK)
    put(os.path.join(lp2, "xlive_dummy.dll"))
    xl, store = put(os.path.join(lp2, "xlive.dll"), REAL), put(os.path.join(game, "lpc-xlive", "xlive.dll"), REAL)
    put(os.path.join(lp2, "LPCNet.ini"), b"[Net]\r\nBackend=Dummy\r\n")
    for f in ("public/steam/steam_api_flat.h", "redistributable_bin/steam_api.lib", "redistributable_bin/steam_api.dll"):
        put(os.path.join(sdk, *f.split("/")))

    # ---- finding
    for name, wt in (("the main checkout", work), ("work-<Name>", os.path.join(root, "work-Lead")),
                     ("scratch\\lead-m01\\wt", os.path.join(work, "scratch", "lead-m01", "wt"))):
        d = os.path.join(wt, "xlive", "tools")
        check("from %s: game and SDK" % name, P.find("game", d)[0] == lp2 and P.find("sdk", d)[0] == sdk,
              (P.find("game", d), P.find("sdk", d)))
    out = tempfile.mkdtemp(prefix="lpc-elsewhere-")
    got, why = P.find("game", out)
    check("nowhere: None, and it says where it looked", got is None and out in why and "LPC_GAME_DIR" in why, why)
    os.environ["LPC_GAME_DIR"] = lp2
    check("handed over: from anywhere", P.find("game", out)[0] == lp2)
    os.environ["LPC_GAME_DIR"] = out
    check("handed over but wrong: an error, no silent search", P.find("game", work)[0] is None)
    del os.environ["LPC_GAME_DIR"]

    # ---- the plan
    ml.WORK, ml.GAME, SG.GAME, SG.XLIVE_STORE = work, game, game, store
    SG.LP2_SAVES = os.path.join(root, "docs")
    put(os.path.join(SG.LP2_SAVES, "Player1", "save"), b"save")

    def plan():
        _, _, prob, lines = xs.plan("LP2", "HEAD", {})
        return prob, "\n".join(lines)
    prob, txt = plan()
    check("plan: all there, no problem, says real", not prob and "Steam backend: real" in txt, (prob, txt))
    os.rename(sdk, sdk + "-away")
    prob, txt = plan()
    check("plan without the SDK: problem, both files named, STUB ONLY said",
          len(prob) == 1 and "LP2\\xlive.dll" in prob[0] and "lpc-xlive" in prob[0] and "*** Steam backend: STUB ONLY" in txt, (prob, txt))
    put(store, STUB), put(xl, STUB)
    check("plan without the SDK, a stub installed: loud, no problem", not plan()[0] and "STUB ONLY" in plan()[1], plan())
    put(os.path.join(lp2, "LPCNet.ini"), b"[Net]\r\nBackend=Steam\r\n")
    check("the same with Backend=Steam: problem", len(plan()[0]) == 1, plan())
    put(os.path.join(lp2, "LPCNet.ini"), b"[Net]\r\nBackend=Dummy\r\n")
    os.rename(sdk + "-away", sdk)
    os.rename(os.path.join(lp2, "xlive_dummy.dll"), os.path.join(lp2, "d"))
    os.rename(xl, xl + "-away")
    check("plan without the game's dummy: problem", any("game folder" in p for p in plan()[0]), plan())
    os.rename(xl + "-away", xl), os.rename(os.path.join(lp2, "d"), os.path.join(lp2, "xlive_dummy.dll"))

    # ---- the install itself
    said, stub, real = [], put(os.path.join(out, "stub.dll"), STUB), put(os.path.join(out, "real.dll"), REAL + b"new")
    for name, a_xl, a_store in (("game\\LP2", REAL, STUB), ("the test copies' store", STUB, REAL)):
        put(xl, a_xl), put(store, a_store)
        before = sorted(os.listdir(lp2))
        ok = xs.install("LP2", stub, os.path.join(out, "o1"), said.append)
        check("a stub over the real one in %s: refused, nothing touched" % name, not ok and "REFUSED" in said[-1] and
              (read(xl), read(store)) == (a_xl, a_store) and sorted(os.listdir(lp2)) == before, said)
    check("publish-xlive refuses it too", SG.publish_xlive(stub) == 1 and read(store) == REAL)
    ok = xs.install("LP2", real, os.path.join(out, "o2"), said.append)
    check("the real one goes in, both places", ok and read(xl) == read(store) == REAL + b"new", said)
    ml.WORK, ml.GAME, SG.GAME, SG.XLIVE_STORE, SG.LP2_SAVES = was

    # ---- the real build
    if a.build:
        wt = os.path.dirname(HERE)
        for want, env in (("real", {}), ("stub", None)):
            if env is None:                  # an SDK nowhere to be found: the search looks for another name
                src = os.path.join(wt, "xlive", "tools", "xlive_paths.py")
                orig = read(src)
                put(src, orig.replace(b'"steamworks_sdk"', b'"no_sdk_here"'))
            try:
                if env is None:
                    r = subprocess.run(["cmd", "/c", os.path.join(wt, "xlive", "build.bat")], capture_output=True, text=True)
                    dll, msg = os.path.join(wt, "xlive", "build", "xlive.dll"), r.stdout + r.stderr
                else:
                    dll, msg = xs.build(wt, os.path.join(out, "build.log"))
            finally:
                if env is None:
                    put(src, orig)
            say = "Steam backend: real" if want == "real" else "Steam backend: STUB ONLY"
            check("build: %s, and it says so" % want, dll and SG.steam_backend(dll) == want and say in msg, msg[-1500:])
    for v, x in keep.items():
        if x is not None:
            os.environ[v] = x
    shutil.rmtree(root)
    shutil.rmtree(out)
    print("xlive paths: %s" % ("%d FAILED" % len(BAD) if BAD else "ok"))
    return 1 if BAD else 0


if __name__ == "__main__":
    sys.exit(main())
