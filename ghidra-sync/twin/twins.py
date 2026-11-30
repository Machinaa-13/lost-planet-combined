"""Twin round 2: one LP1 <-> LP2 twin table for agents, plus changed twins, coverage by class and precision on the
hand-found pairs. Pure Python, no Ghidra; run after match.py (~20 s).

Inputs:
  work\\function-map\\lp1_lp2_pairs.csv        match.py's pairs (method, similarity, confidence, band)
  work\\function-map\\twin_hand.csv            pairs teammates found by hand (validation only, never an input to matching)
  work\\scratch\\twin\\export\\lp*_funcs.tsv     per-function features (TwinExport.java; this PC only)
  work\\structure\\lp1\\dti*.csv, work\\function-map\\dti*.csv   MT classes + vtables (class / slot of a function)
  work\\ghidra-sync\\merged_lp1.csv / merged_lp2.csv, work\\function-map\\lp1_names.csv / function_map.csv   names
Outputs (work\\function-map\\):
  twins.csv           lp1_addr, lp2_addr, score, method, lp1_name, lp2_name, band, lp1_class, lp1_slot, lp2_class,
                      lp2_slot, lp1_size, lp2_size, bucket, changed, change_note
  twins_changed.csv   the matched pairs whose code differs notably (a hint where LP2 changed LP1's logic), sorted
  twins_coverage.csv  per LP1 class: functions, matched high / medium / low, unmatched
  twins_report.txt    totals, coverage, precision on the hand-found pairs
Usage: python match.py --no-hand && python match.py && python twins.py
"""
import collections, csv, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import match as M  # noqa: E402  (paths, loaders)

FM, SCR, WORK, SYNC = M.FM, M.SCR, M.WORK, M.SYNC
H = M.H
DEFAULT_RE = M.DEFAULT_RE


def class_slots(dti_path, vt_path):
    """function -> (class, slot, classes using it): the shallowest class whose vtable holds it (the introducer or
    the first override), with the slot there"""
    dti = M.rd(dti_path)
    parent = {d["name"]: d["parent"] for d in dti}

    def depth(c):
        n = 0
        while parent.get(c) and parent[c] != c and n < 64:
            c, n = parent[c], n + 1
        return n

    dep = {c: depth(c) for c in parent}
    best, users = {}, collections.Counter()
    for r in M.rd(vt_path):
        t = H(r["target"])
        c, s = r["class"], int(r["slot"])
        users[t] += 1
        k = (dep.get(c, 99), c)
        if t not in best or k < best[t][0]:
            best[t] = (k, c, s)
    return {t: (v[1], v[2], users[t]) for t, v in best.items()}


def names_lp1():
    out = {}
    p = os.path.join(SYNC, "merged_lp1.csv")
    if os.path.exists(p):
        for r in M.rd(p):
            if r.get("kind", "function") == "function" and r["name"]:
                out[H(r["address"])] = (r["namespace"], r["name"], r.get("origin", ""))
    for r in M.rd(os.path.join(FM, "lp1_names.csv")):  # hand names win
        if r.get("kind", "function") == "function" and r["name"]:
            out[H(r["address"])] = (r["namespace"], r["name"], "lp1_names")
    return out


def names_lp2():
    out = {}
    for r in M.rd(os.path.join(FM, "function_map.csv")):
        if r["name"] and not DEFAULT_RE.match(r["name"]):
            out[H(r["address"])] = (r["namespace"], r["name"], "function_map")
    p = os.path.join(SYNC, "merged_lp2.csv")
    if os.path.exists(p):
        for r in M.rd(p):
            if r.get("kind", "function") == "function" and r["name"] and not DEFAULT_RE.match(r["name"]):
                out[H(r["address"])] = (r["namespace"], r["name"], r.get("origin", ""))
    return out


def full(n, a):
    if not n:
        return "FUN_%08x" % a
    return ("%s::%s" % (n[0], n[1])) if n[0] else n[1]


def short(n, a):
    s = full(n, a)
    return s if len(s) <= 48 else s[:45] + "..."


def change_of(f1, f2, m12, m21, N1, N2, sim):
    """what differs between twins: size, calls (through the pair map), strings. Returns (changed, note, weight)."""
    notes, w = [], 0.0
    r = (f2.ninstr + 1.0) / (f1.ninstr + 1.0)
    if r >= 1.25 or r <= 0.8:
        notes.append("LP2 %+d instr (%d -> %d)" % (f2.ninstr - f1.ninstr, f1.ninstr, f2.ninstr))
        w += min(2.0, abs(r - 1.0))
    c1 = list(dict.fromkeys(f1.callees))
    c2 = list(dict.fromkeys(f2.callees))
    s2 = set(c2)
    s1img = set(m12[x] for x in c1 if x in m12)
    removed = [x for x in c1 if x in m12 and m12[x] not in s2]
    added = [y for y in c2 if y in m21 and y not in s1img]
    new_unm = [y for y in c2 if y not in m21]
    old_unm = [x for x in c1 if x not in m12]
    if added:
        notes.append("LP2 adds calls to " + ", ".join(short(N2.get(y), y) for y in added[:4]) +
                     (" +%d" % (len(added) - 4) if len(added) > 4 else ""))
        w += min(2.0, 0.5 * len(added))
    if removed:
        notes.append("LP2 drops calls to (LP1) " + ", ".join(short(N1.get(x), x) for x in removed[:4]) +
                     (" +%d" % (len(removed) - 4) if len(removed) > 4 else ""))
        w += min(2.0, 0.5 * len(removed))
    if len(new_unm) > len(old_unm):
        notes.append("%d more calls to unmatched functions (%d vs %d)" % (len(new_unm) - len(old_unm), len(old_unm), len(new_unm)))
        w += 0.25 * (len(new_unm) - len(old_unm))
    sa, sb = f1.strings, f2.strings
    if sa != sb and (sa or sb):
        plus, minus = sorted(sb - sa), sorted(sa - sb)
        # counts only: the strings themselves are game content and twins.csv is in git
        # (see them with ask.py ... decompile --strings)
        if plus or minus:
            notes.append("strings: LP2 +%d new, LP1 -%d gone" % (len(plus), len(minus)))
        w += min(2.0, 0.3 * (len(plus) + len(minus)))
    if sim < 0.8:
        w += (0.8 - sim) * 2
        if not notes:
            notes.append("same calls / size, body differs (similarity %.2f)" % sim)
    changed = w >= 1.0
    return changed, " | ".join(notes), w


def main():
    pairs = M.rd(os.path.join(FM, "lp1_lp2_pairs.csv"))
    F1 = M.load_funcs(os.path.join(SCR, "export", "lp1_funcs.tsv"))
    F2 = M.load_funcs(os.path.join(SCR, "export", "lp2_funcs.tsv"))
    cs1 = class_slots(os.path.join(WORK, "structure", "lp1", "dti.csv"), os.path.join(WORK, "structure", "lp1", "dti_vtables.csv"))
    cs2 = class_slots(os.path.join(FM, "dti.csv"), os.path.join(FM, "dti_vtables.csv"))
    N1, N2 = names_lp1(), names_lp2()
    bucket2 = {H(r["address"]): r["bucket"] for r in M.rd(os.path.join(FM, "function_map.csv"))}
    m12 = {H(r["lp1_address"]): H(r["lp2_address"]) for r in pairs}
    m21 = {b: a for a, b in m12.items()}

    rows, changed_rows = [], []
    for r in pairs:
        a, b = H(r["lp1_address"]), H(r["lp2_address"])
        f1, f2 = F1.get(a), F2.get(b)
        s = float(r["similarity"])
        ch, note, w = (False, "", 0.0)
        if f1 is not None and f2 is not None:
            ch, note, w = change_of(f1, f2, m12, m21, N1, N2, s)
        n1 = N1.get(a)
        if not n1 and r["name"] and r["apply"] == "yes":
            n1 = (r["namespace"], r["name"], "twin")
        c1, c2 = cs1.get(a), cs2.get(b)
        row = {"lp1_addr": "0x%08X" % a, "lp2_addr": "0x%08X" % b, "score": r["confidence"], "method": r["method"],
               "lp1_name": full(n1, a), "lp2_name": full(N2.get(b), b), "band": r["band"],
               "lp1_class": c1[0] if c1 else "", "lp1_slot": c1[1] if c1 else "",
               "lp2_class": c2[0] if c2 else "", "lp2_slot": c2[1] if c2 else "",
               "lp1_size": f1.size if f1 else "", "lp2_size": f2.size if f2 else "",
               "similarity": r["similarity"], "bucket": bucket2.get(b, r.get("bucket", "")),
               "changed": "yes" if ch else "", "change_note": note}
        rows.append(row)
        if ch and r["band"] in ("high", "medium"):
            changed_rows.append((w, row))
    cols = ["lp1_addr", "lp2_addr", "score", "method", "lp1_name", "lp2_name", "band", "lp1_class", "lp1_slot",
            "lp2_class", "lp2_slot", "lp1_size", "lp2_size", "similarity", "bucket", "changed", "change_note"]
    rows.sort(key=lambda x: x["lp1_addr"])
    M.wcsv(os.path.join(FM, "twins.csv"), cols, rows)
    changed_rows.sort(key=lambda x: (x[1]["bucket"] != "game", x[1]["band"] != "high", -x[0]))
    M.wcsv(os.path.join(FM, "twins_changed.csv"), ["weight"] + cols,
           [dict(row, weight="%.2f" % w) for w, row in changed_rows])

    # ---- coverage by LP1 class (owner class from LP1's vtables, else the LP1 name's namespace)
    band_of = {H(r["lp1_address"]): r["band"] for r in pairs}
    m12_all = dict(m12)
    cov = collections.defaultdict(collections.Counter)
    for a, f in F1.items():
        if isinstance(f.thunk, int) or f.ninstr < 2:
            continue
        c = cs1.get(a)
        cls = c[0] if c else (N1.get(a) or ("", "", ""))[0]
        if not cls and a in m12_all:  # a non-virtual function: its LP2 twin's class, else LP2's code bucket
            b = m12_all[a]
            c2 = cs2.get(b)
            cls = c2[0] if c2 else ((N2.get(b) or ("", "", ""))[0] or
                                    ("(%s)" % bucket2[b] if bucket2.get(b, "game") != "game" else ""))
        cls = cls or "(no class)"
        cov[cls]["functions"] += 1
        cov[cls][band_of.get(a, "unmatched")] += 1
    crow = []
    for cls, k in cov.items():
        m = k["high"] + k["medium"] + k["low"]
        crow.append({"lp1_class": cls, "functions": k["functions"], "high": k["high"], "medium": k["medium"],
                     "low": k["low"], "unmatched": k["unmatched"], "matched_pct": "%.0f" % (100.0 * m / k["functions"]),
                     "high_pct": "%.0f" % (100.0 * k["high"] / k["functions"])})
    crow.sort(key=lambda x: -x["functions"])
    M.wcsv(os.path.join(FM, "twins_coverage.csv"), ["lp1_class", "functions", "high", "medium", "low", "unmatched",
                                                     "matched_pct", "high_pct"], crow)

    # ---- precision / recall on the hand-found pairs
    lines = []
    tot = collections.Counter(r["band"] for r in pairs)
    real = [f for f in F1.values() if not isinstance(f.thunk, int) and f.ninstr >= 2]
    lines.append("LP1 functions %d (non-thunk %d); pairs %d: high %d, medium %d, low %d; changed twins (high/medium) %d" % (
        len(F1), len(real), len(pairs), tot["high"], tot["medium"], tot["low"], len(changed_rows)))
    lines.append("LP1 coverage: high %.1f%%, any band %.1f%% (of all LP1 functions)" % (
        100.0 * tot["high"] / len(F1), 100.0 * len(pairs) / len(F1)))
    gm = sum(1 for r in pairs if r["bucket"] == "game" or r["bucket"] == "")
    lines.append("by method: " + ", ".join("%s %d" % kv for kv in collections.Counter(r["method"] for r in pairs).most_common()))
    hand = M.rd(os.path.join(FM, "twin_hand.csv"))
    res = collections.Counter()
    # the hand pairs seed match.py, so precision is measured on the run without them (match.py --no-hand)
    nh = os.path.join(SCR, "pairs_nohand.csv")
    vpairs = M.rd(nh) if os.path.exists(nh) else pairs
    m12 = {H(r["lp1_address"]): H(r["lp2_address"]) for r in vpairs}
    m21 = {b: a for a, b in m12.items()}
    pairs = vpairs
    lines.append("")
    lines.append("hand-found pairs (twin_hand.csv), judged on %s: verdict per pair" % (
        "the run without hand seeds (match.py --no-hand)" if vpairs is not pairs or os.path.exists(nh) else "the final run"))
    for h in hand:
        a, b = H(h["lp1_addr"]), H(h["lp2_addr"])
        got = m12.get(a)
        rb = next((r for r in pairs if H(r["lp1_address"]) == a), None)
        if got is None:
            v = "missed" if m21.get(b) is None else "missed (LP2 side paired elsewhere)"
        elif got == b:
            v = "right"
        else:
            v = "WRONG"
        res[(h["kind"], v.split(" ")[0], rb["band"] if rb else "-")] += 1
        lines.append("  %-6s %s <-> %s  %-6s %s %s  (%s, %s)" % (h["kind"], h["lp1_addr"], h["lp2_addr"], v,
                     rb["band"] if rb else "", rb["method"] if rb else "", h["source"], h["what"]))
    ex = [h for h in hand if h["kind"] == "exact"]
    right = sum(v for (k, vv, bd), v in res.items() if k == "exact" and vv == "right")
    wrong = sum(v for (k, vv, bd), v in res.items() if k == "exact" and vv == "WRONG")
    lines.append("exact hand pairs %d: right %d, wrong %d, missed %d -> precision %.0f%%, recall %.0f%%" % (
        len(ex), right, wrong, len(ex) - right - wrong, 100.0 * right / max(1, right + wrong), 100.0 * right / max(1, len(ex))))
    for bd in ("high", "medium", "low"):
        r_ = sum(v for (k, vv, b), v in res.items() if k == "exact" and vv == "right" and b == bd)
        w_ = sum(v for (k, vv, b), v in res.items() if k == "exact" and vv == "WRONG" and b == bd)
        lines.append("  band %-6s right %d wrong %d" % (bd, r_, w_))
    open(os.path.join(FM, "twins_report.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
