"""The bench proves itself:  python bench\\test_bench.py [--all]      (about 1 min; --all about 3; needs no game)
  1. the rebuilt functions that hold up in the real game pass CHECK
  2. the five deliberate mistakes are all found (--all: 23 more kinds)
  3. --all: harmless rewrites are not called mistakes
Exit code 0 only if every single one comes out right."""
import os, sys, time
import check as C, mutants as M, tables as T

SRC = os.path.join(C.GAME_SRC, "ctrl_camera.cpp")


def batches(ms):
    """several mistakes fit into one build when they are in different functions (and none sits in shared code)"""
    out = []
    for m in ms:
        shared = m[1] in (0x008DE350, 0x008DF040, 0x008DF1C0)
        for b in out:
            if not shared and not b[1] and m[1] not in [x[1] for x in b[0]]:
                b[0].append(m); break
        else:
            out.append(([m], shared))
    return [b[0] for b in out]


def run(ms, want_fail):
    with open(SRC, encoding="utf-8", newline="") as f:
        src = f.read().replace("\r\n", "\n")
    names, bad = C.registered(), 0
    for i, b in enumerate(batches(ms)):
        text = src
        for kind, addr, old, new in b:
            if text.count(old) != 1:
                raise SystemExit(f"mutant '{kind}': its text occurs {text.count(old)} times in ctrl_camera.cpp, update mutants.py")
            text = text.replace(old, new)
        d = C.out_dir("mutants", ("m" if want_fail else "s") + str(i))
        os.makedirs(d, exist_ok=True)
        p = os.path.join(d, "ctrl_camera.cpp")
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        res = C.check([m[1] for m in b], dll=C.ours([p], d), files=[p])
        for kind, addr, _, _ in b:
            j = res[addr]
            ok = (j["verdict"] in ("FAIL", "NEAR")) == want_fail and (want_fail or j["verdict"] == "PASS")
            bad += not ok
            first = C.pretty(j["diff"][0], names[addr][0].split("::")[0]) if j["diff"] else j["why"]
            print(f"  {'ok ' if ok else 'BAD'} {kind:26} {names[addr][0]:42} {j['verdict']:7} {first[:110]}", flush=True)
    return bad


def main():
    t, full = time.time(), "--all" in sys.argv
    names = C.registered()
    known = [int(r["address"], 16) for r in T.rows("rebuild/tracker.csv") if r["status"] == "verified" and int(r["address"], 16) in names]
    print(f"1. {len(known)} functions that hold up in the real game")
    res = C.check(known)
    bad = 0
    for a in known:
        bad += res[a]["verdict"] != "PASS"
        print(f"  {'ok ' if res[a]['verdict'] == 'PASS' else 'BAD'} {names[a][0]:42} {res[a]['verdict']} {res[a]['why']}")
    print("2. deliberate mistakes: every one has to be found")
    bad += run(M.REQUIRED + (M.MORE if full else []), True)
    if full:
        print("3. harmless rewrites: none may be called a mistake")
        bad += run(M.SAME, False)
    print(f"{'ALL RIGHT' if not bad else str(bad) + ' WRONG'} in {time.time() - t:.0f} s")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
