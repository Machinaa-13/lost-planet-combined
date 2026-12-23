"""twin.py: LP1 <-> LP2 twin of a function (Twin's matcher, work\\function-map\\twins.csv).

  python work\\tools\\twin.py 0x00863900            both games: an LP1 or an LP2 address (any address inside a function)
  python work\\tools\\twin.py 0x00CE3FE0 --lp2      only as an LP2 address
  python work\\tools\\twin.py uAk40::vfunc_94       a name (case-insensitive substring of either game's name)
  python work\\tools\\twin.py "^uOm862e::" --lp1    a regex (anything with ^ $ [ ( * + ?) over LP1 names
  options: --lp1 / --lp2 (which side the query is), -n N (max rows for a name, default 20), --cand (BSim candidates
           even when a twin exists)

Per hit: both addresses and names, class / vtable slot in each game, score (0-1) + band + method, BSim similarity,
sizes, and the changed-twin note (what LP2 changed: size, calls added / dropped, strings). A function without a twin
lists its nearest BSim candidates (not a match: read both decompiles before trusting one).
Bands: high (>= 0.90; hand-checked: no false pair seen) / medium (0.75-0.90) / low (< 0.75: right more often than not
on the hand-found pairs, but check). Data: run `python work\\ghidra-sync\\twin\\match.py` + `twins.py` to refresh.
"""
import bisect, csv, glob, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
FM = os.path.join(WORK, "function-map")
SCR = os.path.join(ROOT, "work", "scratch", "twin")
csv.field_size_limit(10 ** 9)


def H(a):
    a = a.strip()
    if a.upper().startswith(("FUN_", "LAB_", "SUB_")):
        a = a[4:]
    return int(a, 16)


def rd(p):
    if not os.path.exists(p):
        return []
    with open(p, encoding="utf-8") as f:
        return list(csv.DictReader(f))


class Side:
    def __init__(self, game):
        self.game = game
        self.starts, self.size, self._loaded = [], {}, False

    def load_bounds(self):
        if self._loaded:
            return
        self._loaded = True
        p = os.path.join(SCR, "export", "%s_funcs.tsv" % self.game)
        if not os.path.exists(p):
            return
        with open(p, encoding="utf-8") as f:
            f.readline()
            for line in f:
                q = line.split("\t", 6)
                a = int(q[0], 16)
                self.size[a] = int(q[4])
        self.starts = sorted(self.size)

    def containing(self, a):
        self.load_bounds()
        if a in self.size:
            return a
        i = bisect.bisect_right(self.starts, a) - 1
        if i >= 0 and a < self.starts[i] + max(1, self.size[self.starts[i]]):
            return self.starts[i]
        return None


def load_names():
    n1, n2 = {}, {}
    for p, d in [(os.path.join(WORK, "ghidra-sync", "merged_lp1.csv"), n1), (os.path.join(FM, "lp1_names.csv"), n1),
                 (os.path.join(FM, "function_map.csv"), n2), (os.path.join(WORK, "ghidra-sync", "merged_lp2.csv"), n2)]:
        for r in rd(p):
            if r.get("kind", "function") != "function" or not r.get("name"):
                continue
            if re.match(r"^(FUN|thunk_FUN)_[0-9a-fA-F]{8}$", r["name"]):
                continue
            ns = r.get("namespace", "")
            d[int(r["address"], 16)] = ("%s::%s" % (ns, r["name"])) if ns else r["name"]
    return n1, n2


def near(game, other, a):
    """top BSim neighbours of a (game) in the other game, from the matcher's BSim H2 queries"""
    out = []
    for p in sorted(glob.glob(os.path.join(SCR, "bsim", "near_%s_vs_%s" % (game, other), "near_*.tsv"))):
        key = "0x%08x" % a
        with open(p, encoding="utf-8") as f:
            for line in f:
                if line[:10].lower() != key:
                    continue
                q = line.rstrip("\n").split("\t")
                out.append((int(q[2], 16), float(q[4])))
    out.sort(key=lambda x: -x[1])
    return out[:4]


def fmt_hit(r, n1, n2):
    l1 = "%s%s" % (r["lp1_class"] and "%s slot %s" % (r["lp1_class"], r["lp1_slot"]) or "", "")
    l2 = "%s%s" % (r["lp2_class"] and "%s slot %s" % (r["lp2_class"], r["lp2_slot"]) or "", "")
    a1, a2 = int(r["lp1_addr"], 16), int(r["lp2_addr"], 16)
    name1 = n1.get(a1) or r["lp1_name"]
    name2 = n2.get(a2) or r["lp2_name"]
    s = ["LP1 %s %-44s <-> LP2 %s %s" % (r["lp1_addr"], name1, r["lp2_addr"], name2),
         "    score %s %s (%s), BSim sim %s, size %s / %s bytes%s%s" % (
             r["score"], r["band"], r["method"], r["similarity"], r["lp1_size"], r["lp2_size"],
             ("; LP1 " + l1) if l1 else "", ("; LP2 " + l2) if l2 else "")]
    if r["changed"]:
        s.append("    CHANGED in LP2: " + r["change_note"])
    elif r["change_note"]:
        s.append("    note: " + r["change_note"])
    return "\n".join(s)


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        return
    only = "lp1" if "--lp1" in args else ("lp2" if "--lp2" in args else None)
    cand = "--cand" in args
    lim = 20
    if "-n" in args:
        lim = int(args[args.index("-n") + 1])
        args.pop(args.index("-n") + 1)
    q = [x for x in args if not x.startswith("-")]
    if not q:
        print(__doc__)
        return
    q = q[0]
    rows = rd(os.path.join(FM, "twins.csv"))
    if not rows:
        print("no twins.csv: run python work\\ghidra-sync\\twin\\match.py and twins.py")
        return
    by1 = {int(r["lp1_addr"], 16): r for r in rows}
    by2 = {int(r["lp2_addr"], 16): r for r in rows}
    n1, n2 = load_names()
    S = {"lp1": Side("lp1"), "lp2": Side("lp2")}
    is_addr = re.match(r"^(0x)?(FUN_)?[0-9a-fA-F]{6,8}$", q) is not None
    out = []
    if is_addr:
        a = H(q)
        games = [only] if only else ["lp1", "lp2"]
        exact = [g for g in games if S[g].containing(a) == a]
        for g in games:
            f = S[g].containing(a)
            if f is None or (exact and g not in exact):
                continue  # an exact function start in one game hides "inside" hits in the other (use --lp1 / --lp2)
            idx, names, other = (by1, n1, "lp2") if g == "lp1" else (by2, n2, "lp1")
            inside = "" if f == a else " (inside %s 0x%08X, +0x%X)" % (g.upper(), f, a - f)
            r = idx.get(f)
            if r is not None:
                out.append(("as %s address%s:\n" % (g.upper(), inside)) + fmt_hit(r, n1, n2))
                if not cand:
                    continue
            elif not S[g].size and f not in names:
                continue  # no export here and no name: unknown address for this game
            nb = near(g, other, f)
            on = n2 if other == "lp2" else n1
            oidx = by2 if other == "lp2" else by1
            head = "as %s address%s: %s 0x%08X %s" % (g.upper(), inside, g.upper(), f, names.get(f, "FUN_%08x" % f))
            if r is None:
                head += " -- no twin found"
            lines = [head]
            for b, s in nb:
                taken = oidx.get(b)
                tk = ""
                if taken is not None:
                    tk = "  (already the twin of %s %s)" % (g.upper(), taken["lp1_addr"] if other == "lp2" else taken["lp2_addr"])
                lines.append("    BSim candidate %s 0x%08X %-40s sim %.2f%s" % (other.upper(), b, on.get(b, "FUN_%08x" % b), s, tk))
            if not nb and r is None:
                lines.append("    no BSim neighbour >= 0.5 (LP1-only / LP2-only code, or rewritten)")
            out.append("\n".join(lines))
    else:
        rx = re.compile(q if re.search(r"[\^\$\[\(\*\+\?]", q) else re.escape(q), re.I)
        seen = 0
        for r in rows:
            a1, a2 = int(r["lp1_addr"], 16), int(r["lp2_addr"], 16)
            hit1 = only != "lp2" and (rx.search(n1.get(a1, "")) or rx.search(r["lp1_name"]))
            hit2 = only != "lp1" and (rx.search(n2.get(a2, "")) or rx.search(r["lp2_name"]))
            if hit1 or hit2:
                out.append(fmt_hit(r, n1, n2))
                seen += 1
                if seen >= lim:
                    out.append("... (more; -n N or a narrower name)")
                    break
        if seen < lim:  # named functions without a twin
            for g, names, idx in (("lp1", n1, by1), ("lp2", n2, by2)):
                if only and only != g:
                    continue
                for a, nm in sorted(names.items()):
                    if a not in idx and rx.search(nm):
                        out.append("%s 0x%08X %s -- no twin found (python work\\tools\\twin.py 0x%08X --%s for BSim candidates)" % (
                            g.upper(), a, nm, a, g))
                        seen += 1
                        if seen >= lim:
                            break
    print("\n".join(out) if out else "nothing found for %s" % q)


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
