"""Twin: hand-check helper for the LP1 <-> LP2 matches (outputs stay in work\\scratch\\twin\\, gitignored).

  python validate.py sample <name> <n_high> <n_medium> <n_low> [seed]
        random pairs per band (dti excluded) from lp1_lp2_pairs.csv -> scratch\\twin\\<name>.csv + <name>_lp1/_lp2.txt
  python validate.py decomp <name>     decompile both sides (TwinDecomp.java, read-only) -> scratch\\twin\\decomp\\lp1|lp2
  python validate.py show <name> [from] [to] [lines]   print pairs side by side, compressed, for reading
  python validate.py tally             verdicts in scratch\\twin\\validation.csv (columns sample, idx, lp1_address,
                                       lp2_address, verdict ok/likely/doubtful/wrong) against the current bands
"""
import collections, csv, os, random, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run_twin as R  # noqa: E402

PAIRS = os.path.join(R.ROOT, "work", "function-map", "lp1_lp2_pairs.csv")


def rd(p):
    with open(p, encoding="utf-8") as f:
        return list(csv.DictReader(f))


def sample(name, nh, nm, nl, seed=1106):
    r = rd(PAIRS)
    random.seed(seed)
    out = []
    for band, n in (("high", nh), ("medium", nm), ("low", nl)):
        pool = [x for x in r if x["band"] == band and x["method"] != "dti"]
        out += random.sample(pool, min(n, len(pool)))
    with open(os.path.join(R.SCR, name + ".csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(r[0].keys()))
        w.writeheader()
        w.writerows(out)
    for g, col in (("lp1", "lp1_address"), ("lp2", "lp2_address")):
        open(os.path.join(R.SCR, "%s_%s.txt" % (name, g)), "w").write("\n".join(x[col] for x in out) + "\n")
    print(len(out), "pairs ->", os.path.join(R.SCR, name + ".csv"))


def decomp(name):
    for g in ("lp1", "lp2"):
        t = R.headless(g, "TwinDecomp.java", [os.path.join(R.SCR, "%s_%s.txt" % (name, g)),
                                              os.path.join(R.SCR, "decomp", g)], "decomp_" + g)
        print(g, [l.strip() for l in t.splitlines() if "LPC_TWIN" in l][:1])


def body(g, addr):
    p = os.path.join(R.SCR, "decomp", g, addr.lower() + ".c")
    if not os.path.exists(p):
        return ["(not decompiled)"]
    L = [re.sub(r"\s+", " ", l).strip() for l in open(p, encoding="utf-8").read().splitlines()]
    return [l for l in L if l and not l.startswith("/*") and l not in ("{", "}")]


def show(name, a=0, b=None, n=16):
    r = rd(os.path.join(R.SCR, name + ".csv"))
    for i in range(a, min(b or len(r), len(r))):
        x = r[i]
        print("#### %d %s %s sim=%s sup=%s conf=%s | LP1 %s %s | LP2 %s %s" % (
            i, x["band"], x["method"], x["similarity"], x["support"], x["confidence"], x["lp1_address"],
            x["lp1_name"] or x["name"], x["lp2_address"], x["lp2_name"]))
        for g, col in (("lp1", "lp1_address"), ("lp2", "lp2_address")):
            l = body(g, x[col])
            print("  [%s %d lines] " % (g.upper(), len(l)) + " | ".join(l[:n]))


def tally():
    cur = {r["lp1_address"]: r for r in rd(PAIRS)}
    agg = collections.defaultdict(collections.Counter)
    for v in rd(os.path.join(R.SCR, "validation.csv")):
        c = cur.get(v["lp1_address"])
        b = c["band"] if c and c["lp2_address"] == v["lp2_address"] else "dropped"
        agg[b][v["verdict"]] += 1
    for b in ("high", "medium", "low", "dropped"):
        t = sum(agg[b].values())
        bad = agg[b]["wrong"]
        print("%-8s %3d checked: %s; wrong %d, doubtful %d" % (b, t, dict(agg[b]), bad, agg[b]["doubtful"]))


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "sample":
        sample(sys.argv[2], *map(int, sys.argv[3:6]), *(map(int, sys.argv[6:7])))
    elif cmd == "decomp":
        decomp(sys.argv[2])
    elif cmd == "show":
        args = list(map(int, sys.argv[3:6]))
        show(sys.argv[2], *args)
    elif cmd == "tally":
        tally()
