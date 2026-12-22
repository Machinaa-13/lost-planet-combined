r"""redirect_check.py [--root <nativePC>] [--stage s223] [--json out]: are the redirect tables and the files they name in step?
Guard1 2026-12-22, after s223's reflection cube: a model asks for its textures with flag 0x80 (cache only), so a loose
lpc\ texture loads ONLY when a table row names it (dll\src\lp1_redirect.cpp LoadFlags). Lumen20 fitted s223's look in a
copy that had the cube file but no row; the install had the row, and the stage came out 30 % brighter.
Reads files only, no game. Per stage, with the tables Warp loads (redirect_env_full_<s>.txt + redirect_sound_<s>.txt):
  A  a row's lpc\ target has no file                                    -> the resource is missing in the game
  B  a listed model uses an lpc\ texture that no row names, file exists -> written but never loaded (the s223 bug)
  C  same, and there is no file either                                  -> missing texture
and over everything: D lpc\ textures / models that no table, model or text / data file names (left-overs, or named by
code). Exit 1 when A, B or C found something."""
import argparse
import collections
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1_mod  # noqa: E402


def rows(path):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.rstrip("\r\n ")
        if not line or line[0] == "#":
            continue
        c = [x.strip() for x in line.split("\t") if x.strip()]
        if len(c) >= 3:
            out.append((c[0].lower(), c[1].lower().replace("/", "\\"), c[2].lower().replace("/", "\\")))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.path.join(HERE, "..", "..", "game", "LP2", "nativePC"))
    ap.add_argument("--stage")
    ap.add_argument("--json")
    a = ap.parse_args()
    root = os.path.abspath(a.root)
    lpc = os.path.join(root, "lpc")
    files = collections.defaultdict(list)          # path without extension -> [real files]
    for dp, _, fs in os.walk(lpc):
        for f in fs:
            p = os.path.join(dp, f)
            files[os.path.relpath(p, root).lower().rsplit(".", 1)[0]].append(p)
    tables = {os.path.basename(p): rows(p) for p in glob.glob(os.path.join(lpc, "**", "*.txt"), recursive=True)
              if os.path.basename(p).startswith("redirect")}
    st = re.compile(r"_s\d{3}[_.]")
    common = {(c, k) for n, r in tables.items() if not st.search(n) for c, k, _ in r}   # character, object, always tables
    cache = {}

    def textures(mod):
        if mod not in cache:
            try:
                cache[mod] = [t.lower().replace("/", "\\") for t in lp1_mod.Lp2Model(open(mod, "rb").read()).textures]
            except Exception as e:
                cache[mod] = e
        return cache[mod]
    A, B, C, unread = [], [], [], []
    stages = [a.stage] if a.stage else sorted(re.search(r"s\d{3}", n).group() for n in tables if re.fullmatch(r"redirect_env_full_s\d{3}\.txt", n))
    for s in stages:
        rs = tables.get("redirect_env_full_%s.txt" % s, []) + tables.get("redirect_sound_%s.txt" % s, [])
        keys = {(c, k) for c, k, _ in rs} | common
        for c, k, t in rs:
            if t.startswith("lpc\\") and t not in files:
                A.append((s, c, k, t))
        for t in sorted({t for c, _, t in rs if c == "rmodel"}):
            for m in [p for p in files.get(t, []) if p.lower().endswith(".mod")]:
                tx = textures(m)
                if isinstance(tx, Exception):
                    unread.append((s, t, str(tx)[:80]))
                    continue
                for x in sorted(set(tx)):
                    if x.startswith("lpc\\") and ("rtexture", x) not in keys:
                        (B if x in files else C).append((s, t, x))
    named = {t for r in tables.values() for _, k, t in r} | {k for r in tables.values() for _, k, _ in r}
    pat = re.compile(rb"lpc[\\/][ -~]{3,120}", re.I)
    for ps in files.values():
        for p in ps:
            if p.lower().endswith((".tex", ".sngw", ".wmv", ".npz", ".bak")) or os.path.basename(p).startswith("redirect"):
                continue
            for m in pat.findall(open(p, "rb").read()):
                x = re.split(r'[\t"\';,|]', m.decode("latin1").lower().replace("/", "\\").replace("\\\\", "\\"))[0].strip()
                named.add(x)
                named.add(x.rsplit(".", 1)[0])
    D = collections.Counter()
    ex = {}
    for k, ps in files.items():
        if k not in named and any(p.lower().endswith((".tex", ".mod")) for p in ps):
            d = "\\".join(k.split("\\")[:4])
            D[d] += 1
            ex.setdefault(d, k)
    for name, L in (("A row's file missing", A), ("B file exists, model uses it, no row", B), ("C model's texture: no row, no file", C),
                    ("model not readable", unread)):
        print("%s: %d in %d stage(s)" % (name, len(L), len({x[0] for x in L})))
        for x in L[:25]:
            print("   ", *x)
        if len(L) > 25:
            print("    ... per stage", dict(collections.Counter(x[0] for x in L)))
    print("D textures / models nothing names: %d" % sum(D.values()))
    for d, n in D.most_common(20):
        print("    %5d  %s   e.g. %s" % (n, d, ex[d]))
    print("stages %d, tables %d, models read %d" % (len(stages), len(tables), len(cache)))
    if a.json:
        json.dump({"A": A, "B": B, "C": C, "D": dict(D)}, open(a.json, "w"), indent=1)
    return 1 if (A or B or C) else 0


if __name__ == "__main__":
    sys.exit(main())
