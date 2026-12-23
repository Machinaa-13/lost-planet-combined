r"""Which scenarios can a change affect? (Turbo, 2026-11-29) - `gate.py --scenarios auto` and the trains use this.

    python work\scenarios\depmap.py select [--base main] [--head HEAD] [--repo <checkout>] [--files a,b] [--explain]
                                           [--suite <suite dir>] [--json]
    python work\scenarios\depmap.py explain <scenario.py | source file>     what links them (both directions)
    python work\scenarios\depmap.py stats                                   map size, broad files, coverage age

A train then runs the smoke's level stops + the CORE scenarios + what `select` picks for the members' diff against
main, instead of every scenario a tag names; the whole suite runs nightly (tools\nightly.py). Explicit tags keep
working next to it (gate.py <Name> --queue --scenarios auto,crumble = auto + every crumble scenario).

How a scenario is linked to source files (all computed on the fly from the trees, < 1 s):
  1. ini keys it sets (`ini:Section.Key`, s.ini("Section.Key")) -> the .cpp files that read that key's literal
  2. door fields it reads / writes ("lp1.hintState", "squad.fires") -> the getter / setter named in door\fields.cpp
     -> the files that define the functions those call; door commands it sends (s.call("vsmodel", ...)) -> the
     function door.cpp dispatches to -> its file
  3. text it looks for in log lines / events (string literals of 8+ characters) -> the .cpp files with that text
  4. the stages it plays (NEEDS, warps: "lp1 223") -> stage files (stage_s223.cpp, lp1_s223_extra.cpp, ...)
  5. run time: the LPC.log tags written while it ran ("lp1 squad", "lp1 mission/doors"; scenarios\run.py records
     them since 2026-11-29 into every result JSON, nightly runs keep them fresh) -> the files that log that tag
  6. its helpers (`from _squad3 import ...`): a change to the helper picks every scenario that imports it
A changed file then picks:
  - a scenario file: itself; a helper: its importers
  - a .cpp / .h linked to <= BROAD_SHARE of the scenarios: every linked scenario ("specific")
  - a broad file (door, warp, mission.cpp, lpc.h, ...: linked to more than that): the scenarios whose tokens appear in
    the changed lines themselves (ini keys, field names, log text in the diff hunks), plus a SAMPLE: the cheapest
    passing scenarios per stage. The rest waits for the nightly full run (printed as "deferred").
  - a converter (lp1-port\*.py): the data files it names -> the .cpp files reading them -> their scenarios; else
    the scenarios of the stages it names
  - harness files (scenarios\lib.py, run.py, door\door.py, merge\smoke.py, gamecopy\*.ps1): the sample
  - anything else (notes, tools, lp1ref, merge, function-map, ...): nothing beyond the core
"""
import argparse
import glob
import json
import math
import os
import re
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.dirname(HERE)                   # the work tree this file is in (main checkout or a worktree)
ROOT = os.path.dirname(TREE)
SCRATCH = os.path.join(ROOT, "work", "scratch")
CORE = ("door_probe.py", "crash_warploop_lite.py")   # always (when the suite has them): door sanity + warp loop
BROAD_SHARE = 0.35            # a source linked to more than this share of the scenarios is "broad"
SAMPLE_PER_STAGE = 1
HARNESS = re.compile(r"^(scenarios/(lib|run)\.py|door/door\.py|merge/smoke\.py|gamecopy/[^/]+\.ps1|dll/build\.bat)$", re.I)
NO_GAME = re.compile(r"^(notes/|tools/|lp1ref/|merge/|function-map/|ghidra|packs/|structure/|rebuild/tracker|"
                     r"scenarios/(baselines|README|depmap\.py)|gamecopy/(pool|ini_sync|warm)\.py|door/test_|.*\.md$)", re.I)
DATA_EXT = r"(?:txt|ini|json|lmt|mod|arc|sbc|tex|xfs|efl|esl|osf|hkx|csv|bin|dat)"
STR = re.compile(r'L?"((?:[^"\\\n]|\\.)*)"')


def _read(p):
    try:
        with open(p, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def _rel(tree, p):
    return os.path.relpath(p, tree).replace("\\", "/")


# ---------------------------------------------------------------- source index
class Sources:
    def __init__(self, tree):
        self.tree = tree
        self.files = {}          # rel -> text
        for p in glob.glob(os.path.join(tree, "dll", "src", "**", "*.*"), recursive=True):
            if p.lower().endswith((".cpp", ".h")):
                self.files[_rel(tree, p)] = _read(p)
        self.lits = {f: set(STR.findall(t)) for f, t in self.files.items()}
        self.defs = {}           # function name -> {files defining it}
        rx = re.compile(r"^(?:[\w:<>,\*&~]+[ \t]+)+[\*&]?(\w+)\s*\([^;{]*\)\s*(?:const\s*)?\{", re.M)
        for f, t in self.files.items():
            if f.endswith(".cpp"):
                for m in rx.finditer(t):
                    self.defs.setdefault(m.group(1), set()).add(f)
        self.tags = {}           # log tag -> files
        for f, t in self.files.items():
            for m in re.finditer(r'\b(?:Log|LogF)\(\s*"([A-Za-z][A-Za-z0-9 _/.-]{1,30}?):\s', t):
                self.tags.setdefault(m.group(1).lower(), set()).add(f)
            for m in re.finditer(r'\bLp1MissionLog\(\s*"([a-z][a-z0-9 _-]{1,24}):\s', t):
                self.tags.setdefault("lp1 mission/" + m.group(1).lower(), set()).add(f)
        self.cmds = {}           # door command -> files
        door = self.files.get("dll/src/door/door.cpp", "")
        for m in re.finditer(r'cmd == "([a-z0-9-]+)"[^\n]*?return (\w+)\(', door):
            self.cmds.setdefault(m.group(1), set()).update(self.defs.get(m.group(2), set()) or {"dll/src/door/door.cpp"})
        md = self.files.get("dll/src/lp1/mission_door.cpp", "").splitlines()   # `mission <sub>` -> its file
        base = {os.path.basename(f): f for f in self.files}
        for i, l in enumerate(md):
            for sub in re.findall(r'sub == "([a-z0-9_-]+)"', l):
                if "mission " + sub in self.cmds:
                    continue
                win = "\n".join(md[i:i + 12])
                fs = set(base[x] for x in re.findall(r"(\w+\.cpp)", l) if x in base)
                m = re.search(r"return (\w+)\(", win)
                if m:
                    fs |= self.defs.get(m.group(1), set())
                fs.discard("dll/src/lp1/mission_door.cpp")
                if fs:
                    self.cmds["mission " + sub] = fs
        self.fields = {}         # door field -> files
        fl =self.files.get("dll/src/door/fields.cpp", "")
        for m in re.finditer(r'\{"([a-zA-Z0-9]+\.[A-Za-z0-9_.]+)",[^\n]*?,\s*(\w+),\s*(\w+)\},', fl):
            files = set()
            for fn in (m.group(2), m.group(3)):
                if fn in ("NoSet",):
                    continue
                body = self._body(fl, fn)
                for callee in set(re.findall(r"\b([A-Z]\w{3,})\(", body)) - {fn}:
                    files |= {x for x in self.defs.get(callee, ()) if x != "dll/src/door/fields.cpp"}
            self.fields[m.group(1)] = files or {"dll/src/door/fields.cpp"}
        owners = {"feel": "dll/src/feel/feel.cpp", "cfg": "dll/src/config.cpp"}   # struct fields of our own settings
        for m in re.finditer(r'\{"([a-zA-Z0-9]+\.[A-Za-z0-9_.]+)",\s*"(\w+)",', fl):
            if m.group(2) in owners and m.group(1) not in self.fields:
                self.fields[m.group(1)] = {owners[m.group(2)]}

    @staticmethod
    def _body(text, fn):
        i = text.find(" " + fn + "(")
        if i < 0:
            return ""
        j = text.find("{", i)
        if j < 0 or j - i > 300:
            return ""
        depth, k = 0, j
        while k < len(text):
            if text[k] == "{":
                depth += 1
            elif text[k] == "}":
                depth -= 1
                if depth == 0:
                    break
            k += 1
        return text[j:k][:3000]

    def with_literal(self, s, exact=True):
        if exact:
            return {f for f, ls in self.lits.items() if s in ls}
        return {f for f, ls in self.lits.items() if any(s in x for x in ls)}


# ---------------------------------------------------------------- scenarios
def load_scenarios(suite):
    out = {}
    for p in sorted(glob.glob(os.path.join(suite, "*.py"))):
        b = os.path.basename(p)
        t = _read(p)
        out[b] = {"text": t, "helper": b.startswith("_"),
                  "imports": set(re.findall(r"^\s*(?:from|import)\s+(_\w+)", t, re.M))}
    return out


def py_strings(text):
    """the string literals of a Python source (tokenize: quotes paired the way Python pairs them)"""
    import ast
    import io
    import tokenize
    out = []
    try:
        for t in tokenize.generate_tokens(io.StringIO(text).readline):
            if t.type == tokenize.STRING:
                try:
                    v = ast.literal_eval(t.string)
                except (ValueError, SyntaxError):
                    continue
                if isinstance(v, str):
                    out.append(v)
    except (tokenize.TokenError, IndentationError, SyntaxError):
        pass
    return out


def tokens(text):
    tk = {"ini": set(), "fields": set(), "cmds": set(), "frags": set(), "stages": set(), "tags": set()}
    m = re.search(r'^TAGS\s*=\s*\(([^)]*)\)', text, re.M)   # Roar4 2026-12-22: a TAGS entry naming a converter
    if m:
        tk["tags"] = set(re.findall(r'"([\w\-]+)"', m.group(1)))
    for m in re.finditer(r'ini:(\w+)\.(\w+)', text):
        tk["ini"].add(m.group(2))
    for m in re.finditer(r'\.ini\(\s*"(\w+)\.(\w+)"', text):
        tk["ini"].add(m.group(2))
    for m in re.finditer(r'\b(?:read|write|wait)\(\s*"([a-zA-Z][A-Za-z0-9]*\.[A-Za-z][A-Za-z0-9_.]*)"', text):
        tk["fields"].add(m.group(1))
    for m in re.finditer(r'\b(?:call|ok)\(\s*"([a-z][a-z0-9-]*)"(?:,\s*"([a-z][a-z0-9_-]*)")?', text):
        tk["cmds"].add(m.group(1))
        if m.group(1) == "mission" and m.group(2):
            tk["cmds"].add("mission " + m.group(2))
    for m in re.finditer(r'"lp1",\s*"?(\d{3})|lp1 (\d{3})|\bs(\d{3})\b', text):
        tk["stages"].add("s" + next(g for g in m.groups() if g))
    if re.search(r'"dev"|NEEDS = "dev', text):
        tk["stages"].add("dev")
    if re.search(r'"lp2 \d+ \d+"|"lp2", ', text):
        tk["stages"].add("lp2")
    for lit in py_strings(text):
        if len(lit) > 120 or "\n" in lit or re.search(r"^\w+\.\w+$|%[sd]", lit):
            continue
        frag = re.split(r"[\\\*\(\[\|\^\$\+\?\{]", lit)[0].strip()   # the plain text before any regex / glob part
        if len(frag) >= 6 and re.search(r"[a-z]{3}|[a-z]{2}\d+ #", frag) and (" " in frag or "#" in frag):
            tk["frags"].add(frag)
    return tk


def runtime_coverage(max_files=400):
    """{scenario: {log tag: runs seen}} from run.py result JSONs that have log_tags (newest max_files)."""
    pats = [os.path.join(SCRATCH, "merge", "scenarios-*.json"), os.path.join(SCRATCH, "scenarios", "*.json"),
            os.path.join(SCRATCH, "nightly", "**", "*.json"), os.path.join(SCRATCH, "turbo", "**", "*.json")]
    files = []
    for p in pats:
        files += glob.glob(p, recursive=True)
    files = sorted(set(files), key=lambda p: os.path.getmtime(p))[-max_files:]
    cov, newest = {}, 0
    for p in files:
        try:
            with open(p, encoding="utf-8") as f:
                j = json.load(f)
        except (OSError, ValueError):
            continue
        for r in (j.get("results") or []) if isinstance(j, dict) else []:
            if isinstance(r, dict) and r.get("log_tags") and r.get("scenario"):
                d = cov.setdefault(r["scenario"], {})
                for t in r["log_tags"]:
                    d[t] = d.get(t, 0) + 1
                newest = max(newest, os.path.getmtime(p))
    return cov, newest


def durations():
    seen = {}
    for p in sorted(glob.glob(os.path.join(SCRATCH, "merge", "scenarios-*.json")), key=os.path.getmtime)[-300:]:
        try:
            with open(p, encoding="utf-8") as f:
                j = json.load(f)
        except (OSError, ValueError):
            continue
        for r in j.get("results", []):
            if r.get("scenario") and isinstance(r.get("seconds"), (int, float)):
                seen.setdefault(r["scenario"], []).append(r["seconds"])
    return {k: statistics.median(v) for k, v in seen.items()}


def last_verdicts():
    out = {}
    for p in sorted(glob.glob(os.path.join(SCRATCH, "merge", "scenarios-*.json")), key=os.path.getmtime)[-300:]:
        try:
            with open(p, encoding="utf-8") as f:
                j = json.load(f)
        except (OSError, ValueError):
            continue
        for r in j.get("results", []):
            if r.get("scenario"):
                out[r["scenario"]] = r.get("verdict")
    return out


class DepMap:
    def __init__(self, tree=TREE, suite=None):
        self.tree = tree
        self.suite = suite or os.path.join(tree, "scenarios", "suite")
        self.src = Sources(tree)
        self.scen = load_scenarios(self.suite)
        self.cov, self.cov_t = runtime_coverage()
        self.links = {}          # scenario -> {source file: [why]}
        self.tok = {}
        helpers = {b[:-3]: v for b, v in self.scen.items() if v["helper"]}
        for b, v in self.scen.items():
            if v["helper"]:
                continue
            text = v["text"] + "".join(helpers[h]["text"] for h in v["imports"] if h in helpers)
            tk = tokens(text)
            # an OPT_IN / NEEDS line is part of the text already
            self.tok[b] = tk
            L = self.links.setdefault(b, {})

            def add(files, why):
                for f in files:
                    L.setdefault(f, []).append(why)
            for k in tk["ini"]:
                fs = self.src.with_literal(k)
                if 0 < len(fs) <= 4:
                    add(fs, "ini key " + k)
            for k in tk["fields"]:
                add(self.src.fields.get(k, ()), "door field " + k)
            for k in tk["cmds"]:
                add(self.src.cmds.get(k, ()), "door command " + k)
            for k in tk["frags"]:
                fs = self.src.with_literal(k, exact=False)
                if 0 < len(fs) <= 3:
                    add(fs, "text '%s'" % k[:40])
            for st in tk["stages"]:
                if st.startswith("s"):
                    add({f for f in self.src.files if re.search(r"(?<![0-9])%s(?![0-9])" % st[1:], os.path.basename(f))},
                        "stage " + st)
            for t, n in (self.cov.get(b) or {}).items():
                fs = self.src.tags.get(t, set())
                if 0 < len(fs) <= 4:
                    add(fs, "logged '%s' while it ran" % t)
        self.by_file = {}
        for b, L in self.links.items():
            for f in L:
                self.by_file.setdefault(f, set()).add(b)
        n = max(1, len([b for b, v in self.scen.items() if not v["helper"]]))
        self.broad = {f for f, s in self.by_file.items() if len(s) > BROAD_SHARE * n}
        for f in ("dll/src/lpc.h", "dll/src/door/door_internal.h", "dll/src/lp1/mission.h", "dll/src/main.cpp",
                  "dll/src/hooks.cpp", "dll/src/log.cpp", "dll/src/config.cpp", "dll/src/crash.cpp",
                  "dll/src/door/door.cpp", "dll/src/door/gate.cpp", "dll/src/door/probe.cpp",
                  "dll/src/door/fields.cpp", "dll/src/dev/warp.cpp", "dll/src/lp1/mission.cpp",
                  "dll/src/lp1/mission_door.cpp", "dll/src/module/modhost.cpp", "dll/src/lp2_locks.cpp"):
            self.broad.add(f)

    # ------------------------------------------------------------ selection
    def sample(self, durs, verdicts):
        """the cheapest scenarios that passed last time, SAMPLE_PER_STAGE per stage group"""
        groups = {}
        for b, tk in self.tok.items():
            if "OPT_IN = True" in self.scen[b]["text"] or verdicts.get(b) not in (None, "PASS"):
                continue
            st = tk["stages"]
            g = next((x for x in ("s223", "s104", "s111") if x in st), None) or \
                ("lp1 other" if any(x.startswith("s") for x in st) else "dev / lp2 / none")
            if b in CORE or durs.get(b, 999.0) > 60.0:   # known and short only
                continue
            groups.setdefault(g, []).append(b)
        out = []
        for g, bs in sorted(groups.items()):
            out += sorted(bs, key=lambda b: durs.get(b, 60.0))[:SAMPLE_PER_STAGE]
        return out

    def link_weight(self, why):
        """how specific one link reason is (text / ini / field = the scenario looks at exactly that code)"""
        if why.startswith(("text ", "ini key ", "logged ")):
            return 3.0
        if why.startswith("door field "):
            return 2.0
        if why.startswith("door command mission "):
            return 1.5
        if why.startswith("door command "):
            return 1.0
        return 0.5   # stage

    def file_links(self, x):
        """{scenario: score} for one (non-broad) source file: link weights / how many scenarios the file links"""
        n = len(self.by_file.get(x, ()))
        spec = 1.0 / math.log2(2 + n)
        return {b: max(self.link_weight(w) for w in self.links[b][x]) * spec for b in self.by_file.get(x, ())}

    def select(self, changed, hunks=None, budget_s=None, must=(), within=()):
        """changed: [repo-relative paths, '/' separators, relative to the work tree]. hunks: {path: changed lines}.
        Every linked scenario gets a score (how specific its links to the change are); the picks are the scenarios
        that must run (changed / helper importers / `must`, e.g. the member's own explicit tags) plus the best
        scores by score per second until budget_s of past median run time (None = no budget). The rest of the
        linked scenarios are "deferred" (the nightly full run has them).
        Returns {"pick": {scenario: [reasons]}, "deferred", "core", "unmapped", "estimate_s", "score"}"""
        durs, verdicts = durations(), last_verdicts()
        score, why_of, forced = {}, {}, set(must)
        unmapped, sample_for = [], []
        helpers = {b: v for b, v in self.scen.items() if v["helper"]}

        def take(b, why, w):
            if b in self.tok:
                score[b] = score.get(b, 0.0) + w
                why_of.setdefault(b, []).append(why)
        for b in must:
            take(b, "asked for (explicit tag)", 0.0)
        within = set(within) - set(must)   # scenarios of a broad explicit tag: taken when the diff links them at all
        for f in changed:
            f = f.replace("\\", "/")
            base = os.path.basename(f)
            if f.startswith("scenarios/suite/"):
                if base in self.tok:
                    take(base, "changed scenario", 0.0)
                    forced.add(base)
                elif base in helpers:
                    for b, v in self.scen.items():
                        if base[:-3] in v["imports"] and not v["helper"]:
                            take(b, "imports changed helper " + base, 0.0)
                            forced.add(b)
                continue
            if HARNESS.match(f):
                sample_for.append(f)
                continue
            if f.startswith("dll/src/"):
                files = {f}
                if f.endswith(".h") and f not in self.broad:   # a header: its .cpp (and the .cpp files with its stem)
                    stem = f[:-2]
                    files |= {x for x in self.src.files if x.startswith(stem) and x.endswith(".cpp")}
                if any(x in self.broad for x in files):
                    lines = (hunks or {}).get(f, "")
                    lits = set(STR.findall(lines)) | set(re.findall(r"\b[A-Z][A-Za-z0-9]{4,}\b", lines))
                    for b, tk in self.tok.items():
                        why = None
                        for k in tk["ini"]:
                            if k in lits:
                                why = "changed lines use ini key " + k
                        for k in tk["fields"]:
                            if k in lits:
                                why = "changed lines name door field " + k
                        for k in tk["frags"]:
                            if any(k in x for x in lits if len(x) >= 8):
                                why = "changed lines have its text '%s'" % k[:30]
                        if why:
                            take(b, "%s (%s)" % (why, base), 3.0)
                    # functions the changed lines call / define that live in a specific file (a broad file's one
                    # marked line `Lp1SoundLoopInstall();` -> lp1_soundloop.cpp -> its scenarios)
                    for ident in set(re.findall(r"\b([A-Z]\w{4,})\s*\(", lines)):
                        if len(self.src.defs.get(ident, ())) > 2:   # Event(), Log() ...: defined everywhere
                            continue
                        for x in self.src.defs.get(ident, ()):
                            if x in self.broad or x in files:
                                continue
                            for b, w in self.file_links(x).items():
                                take(b, "changed lines in %s call %s (%s)" % (base, ident, os.path.basename(x)), w * 0.5)
                    for x in files:
                        for b, w in self.file_links(x).items():
                            take(b, "%s (broad): %s" % (os.path.basename(x), sorted(set(self.links[b][x]))[0]), w * 0.3)
                    sample_for.append(f)
                    continue
                hit = False
                for x in files:
                    for b, w in self.file_links(x).items():
                        take(b, "%s: %s" % (os.path.basename(x), "; ".join(sorted(set(self.links[b][x]))[:2])), w)
                        hit = True
                if not hit:
                    unmapped.append(f)
                continue
            if f.startswith("lp1-port/") and f.endswith(".py"):
                # Roar4 2026-12-22: a scenario whose TAGS name the converter (e.g. "lp1_doors") always runs when it
                # changes (final_s111_iris missed lp1_doors.py's s111 dome hull: the data links alone deferred it)
                for b, tk in self.tok.items():
                    if base[:-3] in tk.get("tags", ()):
                        take(b, "tagged %s (the converter changed)" % base[:-3], 1.0)
                        forced.add(b)
                text = _read(os.path.join(self.tree, f))
                names_out = set(m.group(1) for m in re.finditer(r'([\w\-]+\.' + DATA_EXT + r')\b', text))
                readers = set()
                for n in names_out:
                    readers |= {x for x, ls in self.src.lits.items() if any(n in s for s in ls)}
                hit = False
                for x in readers:
                    if x in self.broad:
                        continue
                    for b, w in self.file_links(x).items():
                        take(b, "%s writes data %s reads" % (base, os.path.basename(x)), w * 0.8)
                        hit = True
                if not hit:
                    stages = set("s" + s for s in re.findall(r"\bs(\d{3})\b", text))
                    if 0 < len(stages) <= 3:
                        for b, tk in self.tok.items():
                            if tk["stages"] & stages:
                                take(b, "%s names stage %s" % (base, "/".join(sorted(tk["stages"] & stages))), 0.1)
                        sample_for.append(f)
                    else:
                        unmapped.append(f)
                continue
            if NO_GAME.match(f):
                continue
            unmapped.append(f)
        if sample_for:
            for b in self.sample(durs, verdicts):
                take(b, "sample for broad change(s): " + ", ".join(os.path.basename(x) for x in sample_for[:3]), 0.25)
                forced.add(b)
        core = [c for c in CORE if c in self.tok]
        cost = lambda b: max(5.0, durs.get(b, 60.0))  # noqa: E731
        pick = {b: why_of[b] for b in forced if b in why_of}
        spent = sum(cost(b) for b in pick) + sum(cost(b) for b in core)
        deferred = []
        for b in sorted(within):
            if b in score and score[b] > 0 and b not in pick and b not in core:
                pick[b] = why_of[b] + ["(in an explicit broad tag)"]
                spent += cost(b)
        for b in sorted((b for b in score if b not in pick and b not in core),
                        key=lambda b: (-score[b] / math.sqrt(cost(b)), cost(b))):
            if budget_s is None or spent + cost(b) <= budget_s:
                pick[b] = why_of[b]
                spent += cost(b)
            else:
                deferred.append(b)
        return {"pick": pick, "core": core, "deferred": sorted(deferred), "unmapped": unmapped,
                "estimate_s": round(spent), "changed": len(changed), "score": {b: round(v, 2) for b, v in score.items()}}


def changed_files(repo, base, head):
    """repo-relative changed files and their changed lines between base...head (merge-base diff)."""
    mb = subprocess.run(["git", "-C", repo, "merge-base", base, head], capture_output=True, text=True).stdout.strip() or base
    files = subprocess.run(["git", "-C", repo, "diff", "--name-only", mb, head], capture_output=True, text=True,
                           encoding="utf-8", errors="replace").stdout.split()
    hunks = {}
    diff = subprocess.run(["git", "-C", repo, "diff", "-U0", mb, head, "--", "dll/src"], capture_output=True,
                          text=True, encoding="utf-8", errors="replace").stdout
    cur = None
    for l in diff.splitlines():
        if l.startswith("+++ b/"):
            cur = l[6:]
        elif cur and (l.startswith("+") or l.startswith("-")) and not l.startswith(("+++", "---")):
            hunks[cur] = hunks.get(cur, "") + l[1:] + "\n"
    return files, hunks


def ordered(dm, sel):
    """the scenarios to run, core first, then picks in suite order"""
    return list(sel["core"]) + [b for b in sorted(dm.tok) if b in sel["pick"] and b not in sel["core"]]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["select", "explain", "stats"])
    ap.add_argument("what", nargs="?")
    ap.add_argument("--repo", default=TREE)
    ap.add_argument("--base", default="main")
    ap.add_argument("--head", default="HEAD")
    ap.add_argument("--files", help="comma list instead of a git diff")
    ap.add_argument("--suite")
    ap.add_argument("--explain", action="store_true")
    ap.add_argument("--budget", type=float, default=180.0, help="seconds of past median scenario time for the scored "
                    "picks (changed scenarios, helper importers, core, sample always run); default 180 = the trains'; 1e9 = all")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    t0 = time.time()
    dm = DepMap(a.repo, a.suite)
    if a.cmd == "stats":
        n = len(dm.tok)
        linked = sum(1 for b in dm.tok if dm.links.get(b))
        print("%d scenarios, %d linked to at least one source file, %d source files linked, %d broad; runtime "
              "coverage for %d scenarios (newest %s); built in %.2f s" % (
                  n, linked, len(dm.by_file), len(dm.broad), len(dm.cov),
                  time.strftime("%Y-%m-%d %H:%M", time.localtime(dm.cov_t)) if dm.cov_t else "none", time.time() - t0))
        print("broad:", ", ".join(sorted(os.path.basename(f) for f in dm.broad)))
        print("unlinked scenarios:", ", ".join(b for b in sorted(dm.tok) if not dm.links.get(b)))
        return 0
    if a.cmd == "explain":
        w = (a.what or "").replace("\\", "/")
        if w.endswith(".py") and os.path.basename(w) in dm.links:
            for f, why in sorted(dm.links[os.path.basename(w)].items()):
                print("%-45s %s%s" % (f, "; ".join(sorted(set(why))[:4]), "  [broad]" if f in dm.broad else ""))
        else:
            hits = [f for f in dm.by_file if f.endswith(w)]
            for f in hits:
                print("%s%s: %d scenario(s)" % (f, " [broad]" if f in dm.broad else "", len(dm.by_file[f])))
                for b in sorted(dm.by_file[f]):
                    print("  %-40s %s" % (b, "; ".join(sorted(set(dm.links[b][f]))[:3])))
        return 0
    if a.files:
        files, hunks = [x.strip() for x in a.files.split(",") if x.strip()], {}
    else:
        files, hunks = changed_files(a.repo, a.base, a.head)
    sel = dm.select(files, hunks, a.budget)
    if a.json:
        print(json.dumps({"run": ordered(dm, sel), **sel}, indent=1, default=list))
        return 0
    run = ordered(dm, sel)
    print("%d changed file(s) -> %d scenario(s) (core %d), ~%d s by past medians; %d deferred to the nightly full run; "
          "%.2f s" % (sel["changed"], len(run), len(sel["core"]), sel["estimate_s"], len(sel["deferred"]), time.time() - t0))
    for b in run:
        print("  %-42s %s" % (b, "core" if b in sel["core"] else "; ".join(sel["pick"][b][:2] if a.explain else sel["pick"][b][:1])))
    if sel["unmapped"]:
        print("  unmapped (no scenario links them; nightly covers them):", ", ".join(sel["unmapped"][:12]))
    if a.explain and sel["deferred"]:
        print("  deferred:", ", ".join(sel["deferred"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
