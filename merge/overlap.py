"""Branch overlap early warning (Pipeline2, 2026-12-02): which unmerged team branches touch the same things, so the
teammates talk BEFORE a train drops one of them.

    python work\\merge\\overlap.py                     every pair of team/* branches with commits main doesn't have
    python work\\merge\\overlap.py --branch team/x     only the pairs with team/x (gate.py --queue prints this)
      [--days 14] (branches whose last commit is older are left out; --all keeps them) [--no-hooks] [--json]

For each branch: what it would change on main now (git merge-tree main + branch, then diff against main: files and
hunks in MAIN's line numbers, so branches cut from different mains compare), and the hook / rebuild addresses it adds
(hooks.py scan of the merged dll\\src against main's). For each pair, the worst of:
  CONFLICT   git can't merge the second onto main + the first (what a train does: merge-tree on a merge of main and
             the first): the second one is dropped from the train
  HOOK       both add a hook / rebuild at the same address (they build and may merge, but only one detour wins)
  HUNKS      both change the same lines (within 3 lines of each other) of a file: merges if git can, but check logic
  FILE       both change the same file in different places (usually fine: FYI)
Results per branch tip are cached in scratch\\merge\\overlap-cache.json (a branch is rescanned when its tip or main
moves). Exit code 0 (it only reports), 2 usage.
"""
import argparse
import datetime
import json
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

CACHE = os.path.join(ml.SCRATCH, "overlap-cache.json")
NEAR = 3          # hunks this close count as the same place (git conflicts on adjacent changes too)
HOOK_PATHS = None  # filled lazily: [hooks.SRC, "dll/build.bat"]
LEVELS = ("CONFLICT", "HOOK", "HUNKS", "FILE")


def _read(p, default):
    try:
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def _write(p, obj):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = "%s.tmp%d" % (p, os.getpid())
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f)
    os.replace(tmp, p)


def branches(days=14, include_all=False, main=None):
    """[(branch, tip, ahead, last commit date)] of team/* branches with commits main doesn't have."""
    main = main or ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
    out = []
    horizon = time.time() - days * 86400
    rc, txt, _ = ml.git_rc(ml.WORK, "for-each-ref", "--format=%%(refname:short) %%(objectname) %%(committerdate:unix) "
                           "%%(ahead-behind:%s)" % main, "refs/heads/" + ml.TEAM_PREFIX)
    fast = rc == 0
    if not fast:   # git older than 2.41: no ahead-behind atom
        txt = ml.git(ml.WORK, "for-each-ref", "--format=%(refname:short) %(objectname) %(committerdate:unix)",
                     "refs/heads/" + ml.TEAM_PREFIX)
    for l in txt.splitlines():
        parts = l.split()
        if len(parts) < 3:
            continue
        br, tip, t = parts[0], parts[1], int(parts[2])
        if not include_all and t < horizon:
            continue
        if fast and len(parts) >= 4:
            ahead = int(parts[3])
        else:
            ahead = int(ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (main, tip)).strip() or 0)
        if ahead:
            out.append((br, tip, ahead, t))
    return out


def hunks_of(main, tree):
    """{file: [(start, end)]} of what tree changes against main, in main's line numbers (end exclusive; a pure
    insertion is the one line it goes after). New files: [(0, 0)] and listed as added."""
    out, added = {}, set()
    txt = ml.git(ml.WORK, "diff", "-U0", "--no-renames", "--no-color", main, tree)
    cur = None
    for l in txt.splitlines():
        if l.startswith("diff --git "):
            m = re.match(r"diff --git a/(.+?) b/(.+)$", l)
            cur = m.group(2) if m else None
            if cur:
                out.setdefault(cur, [])
        elif l.startswith("new file mode") and cur:
            added.add(cur)
        elif l.startswith("@@") and cur:
            m = re.match(r"@@ -(\d+)(?:,(\d+))? \+", l)
            if m:
                a, b = int(m.group(1)), int(m.group(2) if m.group(2) is not None else 1)
                out[cur].append((a, a + b) if b else (a, a + 1))
    return out, sorted(added)


def merged_tree(main, tip):
    """(tree of main + tip, conflicting files with main)."""
    rc, out, err = ml.git_rc(ml.WORK, "merge-tree", "--write-tree", "--name-only", "--no-messages", main, tip)
    lines = [l for l in out.splitlines() if l.strip()]
    if not lines:
        return None, [err.strip()[:200] or "merge-tree failed"]
    return lines[0].strip(), ([] if rc == 0 else lines[1:])


def hook_addrs(tree, base_sigs, fmap):
    import hooks
    paths = [hooks.SRC, "dll/build.bat"]
    out = {}
    for s in hooks.scan(ml.head_files(ml.WORK, paths, tree), fmap):
        if s["kind"] in ("hook", "rebuild") and s["address"] is not None and repr(hooks.site_sig(s)) not in base_sigs:
            out.setdefault("0x%08X" % s["address"], []).append("%s:%d" % (s["file"], s["line"]))
    return out


class Scan:
    def __init__(self, with_hooks=True):
        self.main = ml.rev(ml.WORK, "refs/heads/" + ml.MAIN_BRANCH)
        self.cache = _read(CACHE, {})
        if self.cache.get("main") != self.main:
            self.cache = {"main": self.main, "branches": {}, "pairs": {}}
        self.with_hooks = with_hooks
        self._base_sigs = None
        self._fmap = None

    def base_sigs(self):
        """repr(hooks.site_sig) of main's hook sites (cached with main's sha)."""
        if self._fmap is None:
            self._fmap = ml.FunctionMap(ml.WORK)
        if self._base_sigs is None:
            if self.cache.get("base_sigs") is not None:
                self._base_sigs = set(self.cache["base_sigs"])
            else:
                import hooks
                self._base_sigs = {repr(hooks.site_sig(b)) for b in hooks.scan(
                    ml.head_files(ml.WORK, [hooks.SRC, "dll/build.bat"], self.main), self._fmap)}
                self.cache["base_sigs"] = sorted(self._base_sigs)
        return self._base_sigs

    def info(self, br, tip, hooks=None):
        want_hooks = self.with_hooks if hooks is None else hooks
        c = self.cache["branches"].get(br)
        if c and c.get("tip") == tip and (c.get("hooks") is not None or not want_hooks):
            return c
        tree, conf = merged_tree(self.main, tip)
        h, added = hunks_of(self.main, tree) if tree else ({}, [])
        c = {"tip": tip, "tree": tree, "conflicts_main": conf, "hunks": h, "added": added, "hooks": None}
        if want_hooks and tree and any(f.startswith("dll/") for f in h):
            try:
                sigs = self.base_sigs()
                c["hooks"] = hook_addrs(tree, sigs, self._fmap)
            except Exception as e:  # noqa: BLE001
                c["hooks"] = {}
                c["hook_error"] = str(e)
        elif want_hooks:
            c["hooks"] = {}
        self.cache["branches"][br] = c
        return c

    def pair_conflict(self, a, ia, b, ib):
        """Files git can't merge when b goes onto main + a (a train with a before b)."""
        key = "%s|%s" % (ia["tip"], ib["tip"])
        if key in self.cache["pairs"]:
            return self.cache["pairs"][key]
        res = []
        if ia.get("tree") and not ia.get("conflicts_main"):
            msg = "overlap.py: main + %s (scratch)" % a
            c = ml.git(ml.WORK, "commit-tree", ia["tree"], "-p", self.main, "-p", ia["tip"], "-m", msg).strip()
            rc, out, _ = ml.git_rc(ml.WORK, "merge-tree", "--write-tree", "--name-only", "--no-messages", c, ib["tip"])
            if rc == 1:
                res = [l for l in out.splitlines()[1:] if l.strip()]
            elif rc != 0:
                res = ["(merge-tree failed)"]
        self.cache["pairs"][key] = res
        return res

    def save(self):
        try:
            _write(CACHE, self.cache)
        except OSError:
            pass


_UNION = {}


def union_merged(path):
    """.gitattributes merge=union (append-only lists: names_to_apply.csv, lp1_names.csv, hooks.csv): git keeps both
    sides, so the same lines there are no conflict."""
    if path not in _UNION:
        out = ml.git_rc(ml.WORK, "check-attr", "merge", "--", path)[1]
        _UNION[path] = out.strip().endswith(": union")
    return _UNION[path]


def near(r1, r2):
    return r1[0] < r2[1] + NEAR and r2[0] < r1[1] + NEAR


def compare(sc, a, ia, b, ib):
    """[(level, text)] for the pair, worst first."""
    out = []
    fa, fb = set(ia["hunks"]), set(ib["hunks"])
    both = sorted(fa & fb)
    if both:
        conf = sc.pair_conflict(a, ia, b, ib)
        if conf:
            out.append(("CONFLICT", "git conflict in %s (the later one in a train is dropped: merge the other's "
                                    "branch first or split the change)" % ", ".join(conf)))
    if sc.with_hooks:
        ha, hb = ia.get("hooks") or {}, ib.get("hooks") or {}   # None = not scanned (no hooks on the asked branch)
        for addr in sorted(set(ha) & set(hb)):
            out.append(("HOOK", "%s hooked by both: %s / %s" % (addr, ", ".join(ha[addr][:2]), ", ".join(hb[addr][:2]))))
    same, files_only = [], []
    for f in both:
        if union_merged(f):
            files_only.append(f + " (merge=union)")
            continue
        if f in ia["added"] and f in ib["added"]:
            same.append("%s (both add it)" % f)
            continue
        hits = [(x, y) for x in ia["hunks"][f] for y in ib["hunks"][f] if near(x, y)]
        if hits:
            lines = sorted({"%d-%d" % (min(x[0], y[0]), max(x[1], y[1]) - 1) for x, y in hits})
            same.append("%s lines %s" % (f, ", ".join(lines[:4]) + (" ..." if len(lines) > 4 else "")))
        else:
            files_only.append(f)
    if same:
        out.append(("HUNKS", "same lines: " + "; ".join(same[:6]) + (" ..." if len(same) > 6 else "")))
    if files_only:
        out.append(("FILE", "same file(s), other places: " + ", ".join(files_only[:8]) +
                    (" ..." if len(files_only) > 8 else "")))
    return out


def run(branch=None, days=14, include_all=False, with_hooks=True):
    """{"main", "branches": [...], "pairs": [{a, b, level, items}]}."""
    sc = Scan(with_hooks)
    brs = branches(days, include_all, sc.main)
    if branch:
        if not branch.startswith(ml.TEAM_PREFIX):
            branch = ml.team_branch(branch)
        tip = ml.rev(ml.WORK, "refs/heads/" + branch)
        if tip and branch not in [b[0] for b in brs]:
            ahead = int(ml.git(ml.WORK, "rev-list", "--count", "%s..%s" % (sc.main, tip)).strip() or 0)
            if ahead:
                brs.append((branch, tip, ahead, int(time.time())))
    # --branch: the other branches' hooks are scanned only when this one adds hooks (no HOOK pair is possible
    # otherwise; keeps gate.py --queue quick after main moved)
    others_hooks = None
    if branch and with_hooks:
        me = next((x for x in brs if x[0] == branch), None)
        if me:
            others_hooks = bool(sc.info(me[0], me[1], hooks=True).get("hooks"))
    infos = {b: sc.info(b, tip, None if (not branch or b == branch) else others_hooks) for b, tip, _, _ in brs}
    meta = {b: {"tip": tip, "ahead": n, "last": datetime.datetime.fromtimestamp(t).strftime("%m-%d %H:%M")}
            for b, tip, n, t in brs}
    pairs = []
    names = sorted(infos)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            if branch and branch not in (a, b):
                continue
            # train order: the one asked about goes second (it's the newcomer); else alphabetical
            first, second = (b, a) if branch == a else (a, b)
            items = compare(sc, first, infos[first], second, infos[second])
            if items:
                lvl = min(items, key=lambda x: LEVELS.index(x[0]))[0]
                pairs.append({"a": first, "b": second, "level": lvl, "items": items})
    sc.save()
    pairs.sort(key=lambda p: (LEVELS.index(p["level"]), p["a"], p["b"]))
    return {"main": sc.main, "branches": meta, "pairs": pairs,
            "conflicts_main": {b: infos[b]["conflicts_main"] for b in infos if infos[b]["conflicts_main"]},
            "queued": queued()}


def queued():
    q = os.path.join(ml.SCRATCH, "queue")
    out = {}
    if os.path.isdir(q):
        for f in os.listdir(q):
            if f.endswith(".json"):
                d = _read(os.path.join(q, f), {})
                if d.get("branch"):
                    out[d["branch"]] = d.get("status", "queued")
    return out


def lines(res, branch=None, levels=LEVELS):
    out = []
    q = res.get("queued") or {}

    def tag(b):
        m = res["branches"].get(b, {})
        return "%s (%d ahead, last %s%s)" % (b, m.get("ahead", 0), m.get("last", "?"),
                                              ", queued" if q.get(b) == "queued" else "")
    shown = [p for p in res["pairs"] if p["level"] in levels]
    for b, files in sorted(res.get("conflicts_main", {}).items()):
        if not branch or b == branch or b == ml.team_branch(branch):
            out.append("MAIN-CONFLICT %s conflicts with main itself in %s: team.ps1 update first" % (tag(b), ", ".join(files)))
    for p in shown:
        out.append("%-8s %s  <->  %s" % (p["level"], tag(p["a"]), tag(p["b"])))
        for lvl, txt in p["items"]:
            out.append("           %s: %s" % (lvl, txt))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--branch", help="only pairs with this branch (team/x or the teammate's name)")
    ap.add_argument("--days", type=float, default=14.0, help="leave out branches whose last commit is older")
    ap.add_argument("--all", action="store_true", help="every branch ahead of main, however old")
    ap.add_argument("--no-hooks", action="store_true", help="skip the hook address scan (faster)")
    ap.add_argument("--min", choices=LEVELS, default="FILE", help="show pairs at this level or worse")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    t0 = time.time()
    res = run(a.branch, a.days, a.all, not a.no_hooks)
    if a.json:
        print(json.dumps(res, indent=1))
        return 0
    levels = LEVELS[:LEVELS.index(a.min) + 1]
    out = lines(res, a.branch, levels)
    nb = len(res["branches"])
    print("overlap.py: main %s, %d unmerged team branch(es)%s, %d pair(s) touching the same things (%.0f s)" % (
        res["main"][:7], nb, "" if a.all else " with commits in the last %g days" % a.days,
        len([p for p in res["pairs"] if p["level"] in levels]), time.time() - t0))
    for l in out:
        print(l)
    if not out:
        print("  no overlaps%s" % ((" for " + a.branch) if a.branch else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
