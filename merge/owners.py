"""Who wrote which uncommitted change, and a per-teammate patch for a clean worktree (Merge, 2026-11-06).

  python work\\merge\\owners.py                        every uncommitted hunk (git diff HEAD, -U0) + untracked file,
                                                      grouped by owner; unmarked / ambiguous ones listed
  python work\\merge\\owners.py --stage Stride2 --into work\\scratch\\merge\\wt
                                                      that teammate's hunks only, as a patch applied in the worktree
  options: --repo <main checkout>  --json out.json  --strict (only marked hunks / own files)  --split (cut a mixed
           pure-addition hunk at its marks)  --assign file:line=Name (override, repeatable)  --patch-out file
           --check (git apply --check only)  --paths dll/src lp1-port ...

The main checkout is only read (git diff / ls-files / the files). The patch is applied with `git apply` inside
--into, which must be a clean worktree at the same HEAD and not the main checkout.

How a hunk gets its owner (first rule that gives one), see notes\\merge.md:
  mark        a '<Name> 2026-11-0x' / '// Name:' mark that the change adds (marks also on the removed lines are
              someone's older work, not the editor)
  own file    a new (untracked) file: its marks; or the brief's teammates table
  mention     a teammate's name in the added text ("... (Stride2)")
  header      a marked comment line just above the hunk in the new file
  file        the only owner of the other marked hunks in the same file
  brief       the file belongs to one teammate in the brief's teammates table
  near        the closest marked hunk in the same file, within 40 lines (weak)
  kept mark   only a mark that was already on the line (weak)
strong = mark / own file; medium = mention / header / file / brief; weak = near / kept mark. --strict stages strong
and medium only. A hunk whose added marks name two teammates is mixed: --stage stops on it (exit 2) unless --split
can cut it (pure additions only, every piece brace-balanced).
"""
import argparse
import json
import os
import re
import subprocess
import sys
from collections import defaultdict, OrderedDict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mergelib as ml  # noqa: E402

# the whole repo: teammates also edit door\, gamecopy\, ghidra-sync\, packs\, scenarios\, dll\tools ... (merge\ is never
# anyone's hunk; untracked files that aren't anybody's, like the root's m1.png / ui_game.cpp, show as UNASSIGNED)
DEFAULT_PATHS = ["."]
NEVER = ("merge/",)  # this tool's own files are never someone's hunks
STRONG, MEDIUM, WEAK = "strong", "medium", "weak"
CONF = {"mark": STRONG, "own file": STRONG, "assigned": STRONG, "mention": MEDIUM, "header": MEDIUM,
        "file": MEDIUM, "brief": MEDIUM, "near": WEAK, "kept mark": WEAK, "split": STRONG}


# ---------------------------------------------------------------- diff parsing (bytes: CRLF and EOF markers kept)
class Hunk:
    def __init__(self, path, header, a, b, c, d):
        self.path, self.header = path, header
        self.a, self.b, self.c, self.d = a, b, c, d      # old start/count, new start/count
        self.lines = []                                   # raw byte lines incl. '\n', starting with ' ', '-', '+', '\\'
        self.owner, self.how, self.mixed, self.cands = None, "", [], []
        self.new_file = False
        self.id = ""
        self.unknown = []                                 # unknown '<Word> 2026-..' marks it adds (Branch 2026-11-08)

    def plus(self):
        return b"".join(l[1:] for l in self.lines if l.startswith(b"+")).decode("utf-8", "replace")

    def minus(self):
        return b"".join(l[1:] for l in self.lines if l.startswith(b"-")).decode("utf-8", "replace")

    def pure_add(self):
        return self.b == 0

    def first_text(self):
        for want in (b"+", b"-"):
            for l in self.lines:
                if l[:1] == want and l[1:].strip():
                    return (l[:1] + l[1:].strip()[:110]).decode("utf-8", "replace")
        return ""

    @property
    def conf(self):
        return CONF.get(self.how, WEAK) if self.owner else None

    def to_dict(self):
        return {"id": self.id, "file": self.path, "old": [self.a, self.b], "new": [self.c, self.d],
                "owner": self.owner, "how": self.how, "confidence": self.conf, "mixed": self.mixed,
                "candidates": self.cands, "new_file": self.new_file, "first": self.first_text(),
                "unknown_marks": [m for _, m in self.unknown]}


class FilePatch:
    def __init__(self, path):
        self.path = path
        self.header = []        # raw header lines (diff --git, index, ---, +++, mode lines)
        self.hunks = []
        self.binary = False
        self.new_file = False
        self.deleted = False


def lines_of(data):
    """Split at LF only (bytes.splitlines also splits at a lone CR, and a stray CR inside a comment broke a patch)."""
    out = data.split(b"\n")
    last = out.pop()
    out = [l + b"\n" for l in out]
    if last:
        out.append(last)
    return out


HUNK_RX = re.compile(rb"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


def parse_diff(data):
    files, cur, hunk = [], None, None
    for line in lines_of(data):
        if line.startswith(b"diff --git "):
            m = re.match(rb"diff --git a/(.*?) b/(.*)\r?\n?$", line)
            cur = FilePatch(m.group(2).decode("utf-8", "replace") if m else "?")
            cur.header.append(line)
            files.append(cur)
            hunk = None
            continue
        if cur is None:
            continue
        m = HUNK_RX.match(line)
        if m:
            a, b, c, d = m.group(1), m.group(2), m.group(3), m.group(4)
            hunk = Hunk(cur.path, line, int(a), 1 if b is None else int(b), int(c), 1 if d is None else int(d))
            cur.hunks.append(hunk)
            continue
        if hunk is None:
            cur.header.append(line)
            if line.startswith(b"new file mode"):
                cur.new_file = True
            if line.startswith(b"deleted file mode"):
                cur.deleted = True
            if line.startswith(b"Binary files") or line.startswith(b"GIT binary patch"):
                cur.binary = True
        else:
            hunk.lines.append(line)
    return files


def untracked_patch(repo, path):
    with open(os.path.join(repo, path), "rb") as f:
        data = f.read()
    fp = FilePatch(path)
    fp.new_file = True
    if b"\0" in data[:8000]:
        fp.binary = True
        return fp
    lines = lines_of(data)
    fp.header = [b"diff --git a/%s b/%s\n" % (path.encode(), path.encode()), b"new file mode 100644\n",
                 b"--- /dev/null\n", b"+++ b/%s\n" % path.encode()]
    h = Hunk(path, b"@@ -0,0 +1,%d @@\n" % len(lines), 0, 0, 1, len(lines))
    for l in lines:
        h.lines.append(b"+" + l)
    if lines and not lines[-1].endswith(b"\n"):
        h.lines[-1] += b"\n"
        h.lines.append(b"\\ No newline at end of file\n")
    h.new_file = True
    fp.hunks = [h] if lines else []
    if not lines:  # empty new file
        fp.header = fp.header[:2]
    return fp


def collect(repo, paths):
    data = ml.git(repo, "diff", "HEAD", "-U0", "--no-color", "--no-ext-diff", "--no-renames", "--", *paths, binary=True)
    files = [f for f in parse_diff(data) if not f.path.startswith(NEVER)]
    for p in ml.git(repo, "ls-files", "--others", "--exclude-standard", "--", *paths).splitlines():
        if p and not p.startswith(NEVER) and os.path.isfile(os.path.join(repo, p)):
            files.append(untracked_patch(repo, p))
    n = 0
    for f in files:
        for i, h in enumerate(f.hunks):
            h.id = "%s#%d" % (f.path, i + 1)
            n += 1
    return files


# ---------------------------------------------------------------- attribution
def all_marks(text, names):
    out = ml.marks_in(text, names, short=False)
    for m in ml.MARK_SHORT.finditer(text):
        n = ml.canon(m.group(1), names)
        if n and n not in out:
            out.append(n)
    return out


def mentions(text, names):
    out = []
    for n in sorted(names, key=len, reverse=True):
        if re.search(r"(?<![A-Za-z0-9])%s(?![A-Za-z0-9])" % re.escape(n), text):
            out.append(n)
    # 'Stride' is inside 'Stride2': keep the longer name only when both match at the same spots
    return [n for n in out if not any(o != n and o.startswith(n) and
                                      len(re.findall(r"(?<![A-Za-z0-9])%s(?![A-Za-z0-9])" % re.escape(n), text)) ==
                                      len(re.findall(r"(?<![A-Za-z0-9])%s" % re.escape(o), text)) for o in out)]


def attribute(repo, files, assigns=()):
    names = ml.known_names()
    newtext = {}

    def new_lines(path):
        if path not in newtext:
            try:
                newtext[path] = open(os.path.join(repo, path), "rb").read().decode("utf-8", "replace").split("\n")
            except OSError:
                newtext[path] = []
        return newtext[path]

    for f in files:
        for h in f.hunks:
            plus, minus = h.plus(), h.minus()
            pm, mm = all_marks(plus, names), all_marks(minus, names)
            # Branch 2026-11-08: a '<Word> date' mark of no teammate (11-07: 'Fix 2026-11-07' made 'Fix' the owner and
            # the gate dropped Match's crash fix) is never an owner; reported loudly, the hunk goes through the rules
            gone = set(ml.unknown_marks(minus, names))
            h.unknown = [m for m in ml.unknown_marks(plus, names) if m not in gone]
            new = [n for n in pm if n not in mm]
            h.cands = new or pm
            if f.new_file:
                own = ml.marks_in(plus, names, short=False)
                counts = defaultdict(int)
                for n in own:
                    counts[n] += len(re.findall(r"(?<![A-Za-z0-9])%s(?![A-Za-z0-9])" % re.escape(n), plus))
                hdr = ml.marks_in("\n".join(plus.split("\n")[:15]), names, short=False)
                if hdr:
                    h.owner, h.how = hdr[0], "own file"
                elif counts:
                    h.owner, h.how = max(counts, key=counts.get), "own file"
                else:
                    o = ml.file_owner_from_brief(f.path)
                    if o:
                        h.owner, h.how = o, "own file"
                continue
            if len(new) >= 2:
                h.mixed = new
                continue
            if len(new) == 1:
                h.owner, h.how = new[0], "mark"
    # second pass: inference for the rest
    for f in files:
        marked = [h for h in f.hunks if h.owner and h.how in ("mark", "own file")]
        file_owners = sorted({h.owner for h in marked})
        brief = ml.file_owner_from_brief(f.path)
        nl = new_lines(f.path)
        for h in f.hunks:
            if h.owner or h.mixed:
                continue
            plus = h.plus()
            men = mentions(plus, names)
            if len(men) == 1:
                h.owner, h.how = men[0], "mention"
                continue
            # header: a comment line with a mark just above the hunk in the new file (no code line between)
            k = (h.c if h.d else h.c + 1) - 2
            hdr = None
            for step in range(12):
                if k < 0 or k >= len(nl):
                    break
                s = nl[k].strip()
                if s.startswith(("//", "#")):
                    mk = ml.marks_in(s, names)
                    if mk:
                        hdr = mk[-1]
                        break
                elif s:
                    break
                k -= 1
            if hdr:
                h.owner, h.how = hdr, "header"
                continue
            if len(file_owners) == 1:
                h.owner, h.how = file_owners[0], "file"
                continue
            if brief and not file_owners:
                h.owner, h.how = brief, "brief"
                continue
            best = None
            for o in marked:
                dist = min(abs(o.c - h.c), abs((o.c + o.d) - h.c), abs(o.a - h.a))
                if dist <= 40 and (best is None or dist < best[0]):
                    best = (dist, o.owner)
            if best:
                h.owner, h.how = best[1], "near"
                continue
            if h.cands:
                h.owner, h.how = h.cands[-1], "kept mark"
    # manual overrides: file:line=Name (line in the hunk's new or old range)
    for spec in assigns:
        m = re.match(r"^(.*):(\d+)=(\w+)$", spec)
        if not m:
            raise SystemExit("bad --assign %r (want file:line=Name)" % spec)
        p, ln, who = m.group(1).replace("\\", "/"), int(m.group(2)), m.group(3)
        hit = False
        for f in files:
            if not (f.path == p or f.path.endswith("/" + p)):
                continue
            for h in f.hunks:
                if h.c <= ln < h.c + max(h.d, 1) or h.a <= ln < h.a + max(h.b, 1):
                    h.owner, h.how, h.mixed, hit = who, "assigned", [], True
        if not hit:
            raise SystemExit("--assign %s: no hunk at that line" % spec)
    return files


# ---------------------------------------------------------------- mixed pure-addition hunks: cut at the marks
def balanced(lines):
    t = "".join(l.decode("utf-8", "replace") for l in lines)
    t = re.sub(r"//[^\n]*|#[^\n]*$", "", t, flags=re.M)
    t = re.sub(r'"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)\'', '""', t)
    return all(t.count(o) == t.count(c) for o, c in ("{}", "()", "[]"))


def split_hunk(h, names):
    """Pieces [(owner, lines)] of a pure-addition hunk; None when it can't be cut cleanly."""
    if not h.pure_add():
        return None
    body = [l for l in h.lines if l.startswith(b"+")]
    tail = [l for l in h.lines if l.startswith(b"\\")]
    if tail:
        return None
    own = [None] * len(body)
    for i, l in enumerate(body):
        mk = all_marks(l[1:].decode("utf-8", "replace"), names)
        if len(mk) > 1:
            return None
        own[i] = mk[0] if mk else None
    if not any(own):
        return None
    for direction in ("back", "forward"):
        o = list(own)
        if direction == "back":
            cur = next(x for x in o if x)
            for i in range(len(o)):
                cur = o[i] or cur
                o[i] = cur
        else:
            cur = next(x for x in reversed(o) if x)
            for i in range(len(o) - 1, -1, -1):
                cur = o[i] or cur
                o[i] = cur
        pieces, last = [], None
        for i, l in enumerate(body):
            if o[i] != last:
                pieces.append((o[i], []))
                last = o[i]
            pieces[-1][1].append(l)
        if all(balanced(ls) for _, ls in pieces):
            return pieces
    return None


# ---------------------------------------------------------------- patch writing
class AnchorError(Exception):
    pass


def find_all(lines, seq):
    out, n = [], len(seq)
    if n == 0:
        return out
    first = seq[0]
    for i in range(len(lines) - n + 1):
        if lines[i] == first and lines[i:i + n] == seq:
            out.append(i)
    return out


def build_anchored(repo, files, chosen, w=sys.stdout.write, min_ctx=3, max_ctx=12):
    """The staged files built in memory from HEAD, each chosen hunk placed by its context, not by line numbers alone
    (lead 2026-11-06: zero-context line numbers put Gate's fields.cpp rows after TypeName() once the other
    teammates' earlier hunks were left out). For every hunk: the HEAD lines it removes plus 3 (up to 12, until
    unique) context lines on each side must occur exactly once in the HEAD file, at the hunk's own position;
    otherwise AnchorError. Then a normal patch (git diff --no-index -U3) of HEAD -> staged, so git apply checks the
    context once more. Returns (patch bytes, {path: staged bytes})."""
    import shutil
    tmp = os.path.join(ml.SCRATCH, "tmp", "stage")
    if os.path.isdir(tmp):
        shutil.rmtree(tmp)
    out, staged = [], {}
    for f in files:
        hs = sorted([h for h in f.hunks if h.id in chosen], key=lambda h: h.a)
        if not hs:
            continue
        if f.binary:
            raise AnchorError("%s is binary: stage it by hand" % f.path)
        if f.deleted:
            raise AnchorError("%s is deleted in the main checkout: stage the deletion by hand" % f.path)
        if f.new_file and all(h.new_file for h in hs):  # an untracked file: the whole file
            body = b"".join(l[1:] for piece in chosen[hs[0].id] for l in piece if l.startswith(b"+"))
            if any(l.startswith(b"\\") for piece in chosen[hs[0].id] for l in piece):
                body = body[:-1] if body.endswith(b"\n") else body
            staged[f.path] = body
            out.extend(f.header)
            for piece in chosen[hs[0].id]:
                out.append(b"@@ -0,0 +1,%d @@\n" % sum(1 for l in piece if l.startswith(b"+")))
                out.extend(piece)
            continue
        rc, base, err = ml.git_rc_bytes(repo, "show", "HEAD:" + f.path)
        if rc:
            raise AnchorError("%s: not in HEAD (%s)" % (f.path, err.strip()))
        bl = lines_of(base)
        edits = []
        for h in hs:
            minus = [l[1:] for l in h.lines if l.startswith(b"-")]
            # '\ No newline at end of file' after a removed last line: HEAD's last line has no '\n'
            for i, l in enumerate(h.lines):
                if l.startswith(b"\\") and i > 0 and h.lines[i - 1].startswith(b"-") and minus:
                    minus[-1] = minus[-1][:-1] if minus[-1].endswith(b"\n") else minus[-1]
            idx = h.a - 1 if h.b else h.a          # first removed line / insertion point (0-based)
            if bl[idx:idx + h.b] != minus:
                raise AnchorError("%s:%d (%s): the lines this hunk removes aren't at HEAD line %d any more" % (
                    f.path, h.c, h.owner or "?", h.a))
            where = None
            for k in range(min_ctx, max_ctx + 1):
                lo, hi = max(0, idx - k), min(len(bl), idx + h.b + k)
                seq = bl[lo:hi]
                if not seq:
                    break
                hits = find_all(bl, seq)
                if len(hits) == 1:
                    where = hits[0] + (idx - lo)
                    break
                if not hits:
                    break
            if where != idx:
                raise AnchorError("%s:%d (%s): its %d..%d lines of HEAD context don't occur exactly once at its own place "
                                  "(found at %s): stage it by hand" % (f.path, h.c, h.owner or "?", min_ctx, max_ctx,
                                                                      where))
            for piece in chosen[h.id]:
                plus = [l[1:] for l in piece if l.startswith(b"+")]
                if any(l.startswith(b"\\") for l in piece) and plus and plus[-1].endswith(b"\n"):
                    plus[-1] = plus[-1][:-1]
                edits.append((idx, h.b, plus))
                # (pieces of one split hunk are all pure additions at the same point, kept in order)
        new = list(bl)
        groups = {}
        for idx, b, plus in edits:
            g = groups.setdefault((idx, b), [])
            g.extend(plus)
        for (idx, b) in sorted(groups, reverse=True):
            new[idx:idx + b] = groups[(idx, b)]
        # a last line without '\n' that now has lines after it needs one
        for i in range(len(new) - 1):
            if not new[i].endswith(b"\n"):
                new[i] += b"\n"
        content = b"".join(new)
        staged[f.path] = content
        a_p, b_p = os.path.join(tmp, "a", f.path), os.path.join(tmp, "b", f.path)
        for p, data in ((a_p, base), (b_p, content)):
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as fo:
                fo.write(data)
        r = subprocess.run(["git", "-c", "core.autocrlf=false", "diff", "--no-index", "--no-color", "--no-ext-diff",
                            "-U3", "--", "a/" + f.path, "b/" + f.path], cwd=tmp, capture_output=True)
        if r.returncode not in (0, 1):
            raise AnchorError("git diff --no-index failed for %s: %s" % (f.path, r.stderr.decode("utf-8", "replace")))
        d = r.stdout.replace(b"a/a/" + f.path.encode(), b"a/" + f.path.encode()) \
                    .replace(b"b/b/" + f.path.encode(), b"b/" + f.path.encode())
        out.append(d)
    return b"".join(out), staged


def selftest(repo, files, w=sys.stdout.write):
    """Every hunk chosen must rebuild every file exactly as it is in the main checkout (checks the parser and the
    anchored placement on today's real tree)."""
    chosen = {h.id: [h.lines] for f in files for h in f.hunks}
    bad = 0
    for f in files:
        if f.binary or f.deleted or not f.hunks:
            continue
        try:
            _, staged = build_anchored(repo, [f], chosen, w)
        except AnchorError as e:
            w("  ANCHOR %s\n" % e)
            bad += 1
            continue
        cur = open(os.path.join(repo, f.path), "rb").read()
        if staged.get(f.path) != cur:
            w("  DIFFERS %s\n" % f.path)
            bad += 1
    w("selftest: %d files rebuilt from HEAD + all their hunks, %d problems\n" % (
        sum(1 for f in files if f.hunks and not f.binary and not f.deleted), bad))
    return bad


def ensure_worktree(wt, repo):
    wt = os.path.abspath(wt)
    if not os.path.isdir(wt):
        raise SystemExit("--into %s: no such folder (git -C <repo> worktree add --detach <wt> HEAD)" % wt)
    top = ml.git(wt, "rev-parse", "--show-toplevel").strip().replace("/", "\\").lower()
    main_top = ml.git(repo, "rev-parse", "--show-toplevel").strip().replace("/", "\\").lower()
    if top == main_top or os.path.normcase(wt) == os.path.normcase(os.path.abspath(repo)):
        raise SystemExit("--into is the main checkout %s: refused (only a separate worktree)" % wt)
    if ml.head_commit(wt) != ml.head_commit(repo):
        raise SystemExit("worktree %s is at %s, the main checkout at %s: reset the worktree to HEAD first" % (
            wt, ml.head_commit(wt)[:7], ml.head_commit(repo)[:7]))
    st = ml.git(wt, "status", "--porcelain", "--untracked-files=all").strip()
    if st:
        raise SystemExit("worktree %s isn't clean:\n%s" % (wt, st[:2000]))
    return wt


# ---------------------------------------------------------------- report
def report(files, w=sys.stdout.write):
    by = OrderedDict()
    trouble = []
    for f in files:
        for h in f.hunks:
            if h.mixed:
                trouble.append((h, "MIXED: marks of %s in one hunk" % " + ".join(h.mixed)))
                continue
            if not h.owner:
                trouble.append((h, "UNASSIGNED"))
                continue
            by.setdefault(h.owner, []).append(h)
            if h.conf == WEAK:
                trouble.append((h, "WEAK: %s by '%s'" % (h.owner, h.how)))
        if f.binary:
            trouble.append((Hunk(f.path, b"", 0, 0, 0, 0), "BINARY file: not handled"))
    total = sum(len(f.hunks) for f in files)
    w("owners.py: %d files, %d hunks (git diff HEAD -U0 + untracked)\n" % (len(files), total))
    for o in sorted(by, key=lambda o: -len(by[o])):
        hs = by[o]
        fl = OrderedDict()
        for h in hs:
            fl.setdefault(h.path, []).append(h)
        conf = defaultdict(int)
        for h in hs:
            conf[h.conf] += 1
        w("  %-10s %3d hunks (%s) in %d files\n" % (o, len(hs), ", ".join("%d %s" % (conf[c], c) for c in
                                                                        (STRONG, MEDIUM, WEAK) if conf[c]), len(fl)))
        for p, l in fl.items():
            how = defaultdict(int)
            for h in l:
                how[h.how] += 1
            w("      %-40s %2d  (%s)\n" % (p, len(l), ", ".join("%s %d" % kv for kv in how.items())))
    if trouble:
        w("check these:\n")
        for h, why in trouble:
            w("  %-44s %s\n" % ("%s:%d" % (h.path, h.c), why))
            w("  %-44s   %s\n" % ("", h.first_text()))
    warn_unknown(files, w=w)
    return by, trouble


def warn_unknown(files, staged_ids=None, w=sys.stdout.write):
    """Loud list of hunks that add a '<Word> date' mark of no teammate in the brief's table / shared notes (Branch
    2026-11-08). Such a word never becomes an owner: the hunk's owner (if any) came from the other rules. With
    staged_ids: whether this stage run took the hunk."""
    hs = [h for f in files for h in f.hunks if h.unknown]
    if not hs:
        return 0
    w("!!! %d hunk(s) add a '<Word> date' mark of NO known teammate (team-brief table + shared <Name>.md notes).\n"
      "!!! Not treated as an owner; check who wrote each one (--assign file:line=Name), or add the teammate to the\n"
      "!!! brief's table if it's a real one:\n" % len(hs))
    for h in hs:
        took = ""
        if staged_ids is not None:
            took = "  [STAGED in this run]" if h.id in staged_ids else "  [not staged]"
        w("!!!   %-40s marks %s -> owner %s%s%s\n" % (
            "%s:%d" % (h.path, h.c), ", ".join("'%s'" % m for _, m in h.unknown),
            h.owner or ("MIXED " + "+".join(h.mixed) if h.mixed else "NONE"), (" (%s)" % h.how) if h.owner else "", took))
        w("!!!   %-40s   %s\n" % ("", h.first_text()))
    return len(hs)


def stage(repo, files, name, into, strict=False, split=False, patch_out=None, check_only=False, w=sys.stdout.write):
    names = ml.known_names()
    if not ml.canon(name, names):
        w("STOP: '%s' is no teammate in the brief's table or the shared notes (%s): refused (Branch 2026-11-08)\n" % (
            name, ml.SHARED_NOTES))
        return 5, None
    name = ml.canon(name, names)
    chosen, picked, skipped_weak, blockers, split_notes = {}, [], [], [], []
    for f in files:
        for h in f.hunks:
            if h.mixed and name in h.mixed:
                pieces = split_hunk(h, names) if split else None
                if pieces:
                    mine = [ls for o, ls in pieces if o == name]
                    if mine:
                        chosen[h.id] = mine
                        picked.append(h)
                        split_notes.append("%s:%d split %s: %s gets %d of %d added lines" % (
                            h.path, h.c, "/".join(o for o, _ in pieces), name, sum(len(x) for x in mine),
                            sum(len(ls) for _, ls in pieces)))
                    continue
                blockers.append(h)
                continue
            if h.owner != name:
                continue
            if strict and h.conf == WEAK:
                skipped_weak.append(h)
                continue
            chosen[h.id] = [h.lines]
            picked.append(h)
        if f.binary and any(h.owner == name for h in f.hunks):
            blockers.append(Hunk(f.path, b"", 0, 0, 0, 0))
    warn_unknown(files, set(chosen), w)
    if blockers:
        w("STOP: %d hunk(s) mix %s with someone else (whole hunks only%s):\n" % (
            len(blockers), name, "; --split couldn't cut them" if split else "; try --split for pure additions"))
        for h in blockers:
            w("  %s:%d  marks %s  %s\n" % (h.path, h.c, " + ".join(h.mixed) or "?", h.first_text()))
        w("  resolve: --assign file:line=Name for the whole hunk, or stage by hand\n")
        return 2, None
    if not chosen:
        w("nothing owned by %s in the uncommitted changes\n" % name)
        return 1, None
    try:
        patch, staged = build_anchored(repo, files, chosen, w)
    except AnchorError as e:
        w("STOP: %s\n" % e)
        return 4, None
    os.makedirs(os.path.join(ml.SCRATCH, "patches"), exist_ok=True)
    patch_out = patch_out or os.path.join(ml.SCRATCH, "patches", "%s.patch" % name)
    with open(patch_out, "wb") as fo:
        fo.write(patch)
    nf = len({h.path for h in picked})
    w("%s: %d hunks in %d files -> %s\n" % (name, len(picked), nf, patch_out))
    weak = [h for h in picked if h.conf == WEAK]
    for h in weak:
        w("  included by inference (%s): %s:%d  %s\n" % (h.how, h.path, h.c, h.first_text()))
    for h in skipped_weak:
        w("  left out (--strict, %s): %s:%d  %s\n" % (h.how, h.path, h.c, h.first_text()))
    for s in split_notes:
        w("  %s\n" % s)
    if into:
        into = ensure_worktree(into, repo)
        # a normal patch with 3+ lines of context: git apply checks every hunk's context in the worktree
        rc, out, err = ml.git_rc(into, "apply", "--check", "--whitespace=nowarn", patch_out)
        if rc:
            w("git apply --check FAILED in %s:\n%s\n" % (into, (out + err).strip()))
            return 3, patch_out
        if check_only:
            w("git apply --check: ok (not applied)\n")
            return 0, patch_out
        rc, out, err = ml.git_rc(into, "apply", "--whitespace=nowarn", patch_out)
        if rc:
            w("git apply FAILED in %s:\n%s\n" % (into, (out + err).strip()))
            return 3, patch_out
        st = ml.git(into, "status", "--porcelain", "--untracked-files=all")
        w("applied in %s:\n%s" % (into, "".join("  " + l + "\n" for l in st.splitlines())))
        for p, content in staged.items():  # what git apply wrote must be exactly what we built
            got = open(os.path.join(into, p), "rb").read() if os.path.exists(os.path.join(into, p)) else None
            if got != content:
                w("  ERROR: %s in the worktree isn't the staged content after git apply\n" % p)
                return 3, patch_out
        # the staged files must equal the main checkout's where every hunk of the file is this teammate's
        for p in sorted({h.path for h in picked}):
            f = next(x for x in files if x.path == p)
            if all(h.id in chosen and len(chosen[h.id]) == 1 and chosen[h.id][0] is h.lines for h in f.hunks):
                a = open(os.path.join(repo, p), "rb").read()
                b = open(os.path.join(into, p), "rb").read()
                if a != b:
                    w("  WARNING: %s differs from the main checkout although every hunk is %s's\n" % (p, name))
    return 0, patch_out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=ml.WORK)
    ap.add_argument("--paths", nargs="*", default=DEFAULT_PATHS)
    ap.add_argument("--stage", metavar="NAME")
    ap.add_argument("--into", metavar="WORKTREE")
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--split", action="store_true")
    ap.add_argument("--assign", action="append", default=[])
    ap.add_argument("--patch-out")
    ap.add_argument("--check", action="store_true", help="with --into: git apply --check only")
    ap.add_argument("--json")
    ap.add_argument("--selftest", action="store_true", help="rebuild every changed file from HEAD + all its hunks")
    a = ap.parse_args()
    repo = os.path.abspath(a.repo)
    files = attribute(repo, collect(repo, a.paths), a.assign)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump([h.to_dict() for fp in files for h in fp.hunks], f, indent=1)
    if a.selftest:
        sys.exit(1 if selftest(repo, files) else 0)
    if a.stage:
        rc, _ = stage(repo, files, a.stage, a.into, a.strict, a.split, a.patch_out, a.check)
        sys.exit(rc)
    report(files)


if __name__ == "__main__":
    main()
