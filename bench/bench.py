"""bench: rebuild a function of the game and prove that ours behaves the same. Page: notes\\bench.md

  python bench\\bench.py pack 0x008dea90 [--asm]        everything needed to rebuild it, in one text (work\\scratch\\bench\\pack\\)
  python bench\\bench.py check 0x008dea90 [...] | --all  run the game's code and ours on the same inputs and compare
        [--ulp N]     accept float results that differ by up to N units in the last place (say so in the function's comment)
        [--cases N] [--seed N] [--state FILE]     more inputs; memory and calls recorded from a real game
  python bench\\bench.py compare 0x008dea90 [--side]    how close is our machine code? (a hint, never a proof)
  python bench\\bench.py loop 0x008dea90                build, check, first difference: repeat until it says PASS
  python bench\\bench.py map [--out FILE] [--names-ref team/x] [--pictures]
        the page with all functions; --pictures: also one tall phone-wide picture per game
  python bench\\bench.py survey [--n 200] [--seed 1]    which share of the game's functions could CHECK handle at all?
  python bench\\bench.py record <copy> 0x008dea90 [...]   real calls and memory of a running game copy, for --state

check, compare and loop end with exit code 0 only when every function says PASS."""
import json, os, random, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
import tables as T   # noqa: E402


def opt(args, name, default=None, conv=str):
    if name in args:
        i = args.index(name); v = args[i + 1]; del args[i:i + 2]
        return conv(v)
    return default


def flag(args, name):
    if name in args:
        args.remove(name)
        return True
    return False


def addresses(args):
    out = []
    for a in args:
        if a.startswith("-"):
            raise SystemExit("unknown option " + a)
        out.append(int(a, 16))
    if not out:
        raise SystemExit("which function? give its address, e.g. 0x008dea90")
    return out


def do_check(args, loop=False):
    import check as C
    every, quiet = flag(args, "--all"), flag(args, "--quiet")
    ulp, cases, seed = opt(args, "--ulp", 0, int), opt(args, "--cases", 60000, int), opt(args, "--seed", 1, int)
    state = opt(args, "--state")
    reg = C.registered()
    todo = sorted(reg) if every else addresses(args)
    for a in todo:
        if a not in reg:
            print(f"0x{a:08x} is not rebuilt yet: no REBUILD_ line in dll\\src\\game\\*.cpp")
            if loop:
                import pack
                print("Everything you need for it: " + pack.pack(a)[0])
            return 2
    try:
        dll = C.ours()
    except C.BuildError as e:
        print("DOES NOT BUILD\n" + str(e))
        return 3
    res = C.check(todo, cases=cases, seed=seed, ulp=ulp, dll=dll, state=state, recs=__import__("record").load(state) if state else None)
    for a in todo:
        print(C.report(res[a], reg[a][0], verbose=not quiet))
    if seed == 1 and not state:
        C.save(res, reg)
    bad = [a for a in todo if res[a]["verdict"] != "PASS"]
    if loop:
        import compare
        for a in bad:
            r = compare.compare(a, dll)
            print(f"  Code shape: {r['similar']:.0f} % alike ({r['game']} instructions in the game, {r['ours']} in ours). Side by side: python bench\\bench.py compare 0x{a:08x} --side")
    if len(todo) > 1:
        print(f"{len(todo) - len(bad)} of {len(todo)} PASS")
    return 1 if bad else 0


def do_survey(args):
    """the game's own code alone: can CHECK feed it, run it repeatably and reach every branch?"""
    import check as C, collections, csv
    n, seed = opt(args, "--n", 200, int), opt(args, "--seed", 1, int)
    cases = opt(args, "--cases", 6000, int)
    fs = T.functions("LP2")[0]
    pick = random.Random(seed).sample(sorted(fs), n)
    t, res = time.time(), {}
    from concurrent.futures import ThreadPoolExecutor
    C.host()
    C.LIMIT_MS = 25000
    parts = [pick[i::3] for i in range(3)]
    with ThreadPoolExecutor(3) as ex:
        for r in ex.map(lambda p: C.run([(a, "orig", cases, 1, 0, None) for a in p]), [p for p in parts if p]):
            res.update(r)
    out = os.path.join(T.SCRATCH, "survey_%d_%d.csv" % (n, seed))
    with open(out, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f); w.writerow(["address", "name", "size", "system", "verdict", "why", "hidden", "branches_seen", "branches", "cases", "answered_calls", "ms"])
        for a in pick:
            j = res[a]; w.writerow(["0x%08x" % a, fs[a].name, fs[a].size, fs[a].system, j["verdict"], j["why"], j["hidden"], j["outcomes_seen"], j["outcomes"], j["cases"], j["answered_calls"], j["ms"]])
    cnt, by = collections.Counter(), collections.Counter()
    for a in pick:
        j = res[a]; k = "register argument" if j["hidden"] and j["verdict"] in ("PASS", "PARTIAL") else j["verdict"]
        cnt[k] += 1; by[k] += fs[a].size
    print(f"{n} random functions of LP2's own code in {time.time() - t:.0f} s   ({out})")
    for k in ("PASS", "PARTIAL", "register argument", "CANNOT"):
        print(f"  {k:18} {cnt[k]:4}  {100 * cnt[k] / n:5.1f} % of the functions, {100 * by[k] / max(1, sum(by.values())):5.1f} % of the code")
    why = collections.Counter(__import__("re").sub(r"0x[0-9a-f]+", "0x..", res[a]["why"])[:60] for a in pick if res[a]["verdict"] == "CANNOT")
    for k, v in why.most_common(12):
        print(f"    {v:3}x {k}")
    return 0


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__); return 0
    cmd = args.pop(0)
    if cmd == "map":
        import mapstep
        ref, out = opt(args, "--names-ref"), opt(args, "--out", os.path.join(T.SCRATCH, "function-map.html"))
        pics = flag(args, "--pictures")
        mapstep.run(out, ref)
        if pics:
            mapstep.pictures(out)
        return 0
    if cmd == "pack":
        import pack
        a = True if flag(args, "--asm") else None
        for x in addresses(args):
            t = time.time(); p, text = pack.pack(x, a); print(f"{p}  ({len(text) // 1024 + 1} KB, {time.time() - t:.1f} s)")
        return 0
    if cmd in ("check", "loop"):
        return do_check(args, cmd == "loop")
    if cmd == "compare":
        import compare, check as C
        side = flag(args, "--side")
        for x in addresses(args):
            r = compare.compare(x)
            print(f"0x{x:08x} {C.registered()[x][0]}: {r['similar']:.0f} % alike, {r['rough']:.0f} % by kind of instruction alone ({r['game']} instructions in the game, {r['ours']} in ours)")
            if side:
                print("\n".join(r["side"]))
        return 0
    if cmd == "survey":
        return do_survey(args)
    if cmd == "record":
        import record
        return record.main(args)
    print(__doc__); return 2


if __name__ == "__main__":
    sys.exit(main())
