"""One names source: merges every place a function/global name lives into one list per game.

LP2 sources, in this order (later ones may improve a name, never drop one):
  1. work\\function-map\\function_map.csv     all 60,846 functions (what LPC.sym always had)
  2. work\\function-map\\names_to_apply.csv   names added by add_names.py and teammates (functions + labels)
  3. work\\ghidra-sync\\harvest\\<copy>.csv     names found only in a teammate's Ghidra copy (not flagged in candidates.csv)
  4. work\\ghidra-sync\\resolved.csv           the lead's decisions on conflicts.csv rows (always win)
LP1 sources: work\\function-map\\lp1_names.csv, then harvest, then resolved.csv.

Rule per address (decide()): an equal name is nothing; a name that extends the current one (vfunc_11 -> vfunc_11_getResource)
or a better kind of name (FUN_ < vfunc_NN/shared_ < real name) replaces it; a worse or less specific one is ignored;
two different names of the same kind are a CONFLICT: the current name stays, both go to conflicts.csv.
A name with confidence "does" (it only says what the code does, the purpose is not known) gives way to any purpose name.

Outputs (write()): merged_lp2.csv / merged_lp1.csv (address,kind,namespace,name,origin,confidence,evidence; non-default
names only; what ApplySync.java applies to the main Ghidra projects) and conflicts.csv. gen_symbols.py uses merge().
Names and addresses only; no code.
"""
import csv, os, re

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FMAP = os.path.join(WORK, "function-map")
SYNC = os.path.join(WORK, "ghidra-sync")
HARV = os.path.join(SYNC, "harvest")
csv.field_size_limit(10**8)

DEFAULT_RE = re.compile(r"^(FUN|thunk_FUN|LAB|DAT|SUB|UNK|switchD|caseD|PTR|s|u)_[0-9a-fA-F]{6,8}$")
STRUCT_RE = re.compile(r"^(vfunc_\d+|shared_[0-9a-f]+|thunk_vfunc_\d+)$")


def quality(name):
    """0 = default (FUN_...), 1 = structural (vfunc_NN, shared_xxxx), 2 = a real name"""
    if not name or DEFAULT_RE.match(name):
        return 0
    if STRUCT_RE.match(name):
        return 1
    return 2


class Name:
    __slots__ = ("address", "kind", "namespace", "name", "origin", "confidence", "evidence", "bucket")

    def __init__(self, address, kind, namespace, name, origin, confidence="", evidence="", bucket="game"):
        self.address, self.kind, self.namespace, self.name = address, kind, namespace or "", name
        self.origin, self.confidence, self.evidence, self.bucket = origin, confidence, evidence, bucket

    @property
    def quality(self):
        return quality(self.name)

    @property
    def full(self):
        return (self.namespace + "::" if self.namespace else "") + self.name

    def row(self):
        return dict(address="0x%08x" % self.address, kind=self.kind, namespace=self.namespace, name=self.name,
                    origin=self.origin, confidence=self.confidence,
                    evidence=" ".join((self.evidence or "").split()))


def decide(cur, cand):
    """'same' | 'take' | 'keep' | 'conflict'"""
    if cur is None:
        return "take"
    if (cur.namespace, cur.name) == (cand.namespace, cand.name):
        return "same"
    qc, qn = cur.quality, cand.quality
    if qc == qn == 2 and (cur.confidence == "does") != (cand.confidence == "does"):
        return "take" if cur.confidence == "does" else "keep"
    if cand.name.startswith(cur.name + "_") and (cand.namespace == cur.namespace or qc < 2):
        return "take"
    if cur.name.startswith(cand.name + "_"):
        return "keep"
    if qn > qc:
        return "take"
    if qn < qc:
        return "keep"
    if qn == 0:
        return "keep"
    if cur.name == cand.name and (not cur.namespace or not cand.namespace):
        return "take" if not cur.namespace else "keep"
    return "conflict"


def _rows(path):
    if not os.path.exists(path):
        return []
    # lead 2026-11-30: tolerate a repeated header row and exact duplicate rows (two merges duplicated
    # names_to_apply.csv; a second header made int(r["address"], 16) fail and LPC.sym silently stale)
    out, seen = [], set()
    for r in csv.DictReader(open(path, encoding="utf-8")):
        if all((v or "") == k for k, v in r.items() if k is not None):
            continue
        key = tuple(sorted((k, v) for k, v in r.items() if k is not None))
        if key in seen:
            continue
        seen.add(key)
        out.append(r)
    return out


def harvested(game):
    """non-flagged function/label rows from candidates.csv (flagged ones go to conflicts.csv)"""
    out = []
    for r in _rows(os.path.join(SYNC, "candidates.csv")):
        if r["game"] != game or r["kind"] not in ("function", "label"):
            continue
        out.append((r, bool(r["conflict"])))
    return out


def merge(game, use_harvest=True):
    """-> (functions {addr: Name}, labels {(addr, ns, name): Name}, conflicts [dict], stats dict)"""
    funcs, labels, conflicts = {}, {}, []
    stats = dict(base=0, improved=0, kept=0, conflicts=0, new=0, labels=0, harvest_taken=0, resolved=0)
    evidence = {}  # (addr, ns, name) -> (confidence, evidence) for traceability

    def offer(cand, ctype):
        cur = funcs.get(cand.address)
        d = decide(cur, cand)
        if d == "same" and cand.confidence and "does" in (cand.confidence, cur.confidence):
            cur.confidence = cand.confidence      # function_map.csv has the name without its mark
        if d == "take":
            if cur is None:
                stats["new"] += 1
            else:
                cand.bucket = cur.bucket
                stats["improved"] += 1
            if not cand.evidence and cur is not None:
                cand.evidence = cur.evidence
            funcs[cand.address] = cand
            return True
        if d == "keep":
            stats["kept"] += 1
        elif d == "conflict":
            stats["conflicts"] += 1
            ce = evidence.get((cur.address, cur.namespace, cur.name), (cur.confidence, cur.evidence))
            conflicts.append(dict(game=game, address="0x%08x" % cand.address, kind="function",
                                  type=("namespace" if cand.name == cur.name else
                                        "semantic" if cand.quality == 2 else "structural"),
                                  kept=cur.full, kept_origin=cur.origin, kept_confidence=ce[0], kept_evidence=ce[1],
                                  candidate=cand.full, cand_origin=cand.origin, cand_confidence=cand.confidence,
                                  cand_evidence=cand.evidence))
        return False

    if game == "LP2":
        for r in _rows(os.path.join(FMAP, "function_map.csv")):
            a = int(r["address"], 16)
            funcs[a] = Name(a, "function", r["namespace"], r["name"], "function_map", "", "", r["bucket"])
            stats["base"] += 1
        lists = [("names_to_apply.csv", "names_to_apply"), ("lp2_from_lp1_apply.csv", "twin")]
    else:
        # lead 2026-11-06: Twin's matched names first, so hand names in lp1_names.csv can refine them
        lists = [("lp1_from_lp2_apply.csv", "twin"), ("lp1_names.csv", "lp1_names")]
    explicit = []
    for fn, org in lists:
        p = os.path.join(FMAP, fn)
        if os.path.exists(p):
            explicit += [(r, org) for r in _rows(p)]
    for r, _ in explicit:
        if r["kind"] == "function":
            evidence[(int(r["address"], 16), r["namespace"], r["name"])] = (r["confidence"], r["evidence"])
    # explicit list: every row is offered in file order (later rows can refine earlier ones)
    for r, origin in explicit:
        a = int(r["address"], 16)
        n = Name(a, r["kind"], r["namespace"], r["name"], origin, r["confidence"], r["evidence"])
        if r["kind"] == "function":
            offer(n, "explicit")
        else:
            labels[(a, n.namespace, n.name)] = n
    if use_harvest:
        for r, flagged in harvested(game):
            a = int(r["address"], 16)
            n = Name(a, r["kind"], r["namespace"], r["name"], "harvest:" + r["copy"], "medium",
                     "Ghidra copy %s (%s), not in main project" % (r["copy"], r["copy_modified"]))
            if flagged:
                cur = funcs.get(a)
                stats["conflicts"] += 1
                conflicts.append(dict(game=game, address=r["address"], kind=r["kind"], type="harvest:" + r["conflict"],
                                      kept=(cur.full if cur else r["main"]), kept_origin=(cur.origin if cur else "main project"),
                                      kept_confidence=(cur.confidence if cur else ""), kept_evidence=(cur.evidence if cur else ""),
                                      candidate=n.full, cand_origin=n.origin, cand_confidence="", cand_evidence=n.evidence))
                continue
            if r["kind"] == "function":
                if offer(n, "harvest"):
                    stats["harvest_taken"] += 1
            elif (a, n.namespace, n.name) not in labels:
                labels[(a, n.namespace, n.name)] = n
                stats["harvest_taken"] += 1
    for r in _rows(os.path.join(SYNC, "resolved.csv")):
        if r.get("game") != game:
            continue
        a = int(r["address"], 16)
        n = Name(a, r["kind"], r["namespace"], r["name"], "resolved", "high", r.get("note", ""))
        if r["kind"] == "function":
            if a in funcs:
                n.bucket = funcs[a].bucket
            funcs[a] = n
        else:
            labels[(a, n.namespace, n.name)] = n
        stats["resolved"] += 1
        conflicts = [c for c in conflicts if not (c["address"] == "0x%08x" % a and c["kind"] == r["kind"])]
    stats["labels"] = len(labels)
    stats["conflicts"] = len(conflicts)
    return funcs, labels, conflicts, stats


def load_base(game):
    """current names without harvest (what is committed): {addr: Name} of functions"""
    return merge(game, use_harvest=False)[0]


CONFLICT_FIELDS = ["game", "address", "kind", "type", "kept", "kept_origin", "kept_confidence", "kept_evidence",
                   "candidate", "cand_origin", "cand_confidence", "cand_evidence"]
MERGED_FIELDS = ["address", "kind", "namespace", "name", "origin", "confidence", "evidence"]


def _write(path, rows, fields):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fields, lineterminator="\r\n")
        w.writeheader()
        w.writerows(rows)
    os.replace(tmp, path)


def _default_field(n):
    return not n or n.startswith("field_0x") or n.startswith("field0x")


def _sig(detail):
    """'struct|size|off:name:type;...' -> (kind, size, {off: (name, type)})"""
    kind, size, sig = (detail.split("|", 2) + ["", ""])[:3]
    comps = {}
    for c in sig.split(";"):
        if c.count(":") >= 2:
            off, name, typ = c.split(":", 2)
            comps[off] = (name, typ)
    return kind, size, comps


def harvested_extras(game, conflicts):
    """comments and struct field names from harvest\\<copy>.csv -> (comment rows, field rows); the rest -> conflicts"""
    comments, fields, seen = [], [], set()
    if not os.path.isdir(HARV):
        return comments, fields
    for fn in sorted(os.listdir(HARV)):
        if not fn.endswith(".csv") or fn == "summary.csv":
            continue
        copy = fn[:-4]
        for r in _rows(os.path.join(HARV, fn)):
            if r["game"] != game:
                continue
            if r["kind"] == "comment":
                key = (r["address"], r["name"])
                if key in seen:
                    continue
                seen.add(key)
                if not r["main"] and len(r["detail"]) <= 500:
                    comments.append(dict(address=r["address"], type=r["name"], text=r["detail"], origin=copy))
                else:
                    conflicts.append(dict(game=game, address=r["address"], kind="comment", type="comment",
                                          kept=r["main"][:200], kept_origin="main project", kept_confidence="", kept_evidence="",
                                          candidate=r["detail"][:200], cand_origin="harvest:" + copy, cand_confidence="",
                                          cand_evidence="comment differs from the main project's (or longer than 500 chars)"))
            elif r["kind"] == "datatype":
                ck, cs, cc = _sig(r["detail"])
                mk, ms, mc = _sig(r["main"]) if r["main"] else ("", "", {})
                named = 0
                if r["main"] and ck == mk == "struct":
                    for off, (nm_, typ) in cc.items():
                        if off in mc and mc[off][1] == typ and nm_ != mc[off][0] and _default_field(mc[off][0]) and nm_:
                            fields.append(dict(struct=r["name"], offset="0x" + off, name=nm_, origin=copy))
                            named += 1
                rest = (not r["main"]) or ck != mk or cs != ms or any(
                    off not in mc or mc[off][1] != typ or (nm_ != mc[off][0] and not _default_field(mc[off][0]))
                    for off, (nm_, typ) in cc.items())
                if rest:
                    conflicts.append(dict(game=game, address="", kind="datatype", type="datatype-manual",
                                          kept=r["main"][:300], kept_origin="main project", kept_confidence="", kept_evidence="",
                                          candidate=(r["name"] + " " + r["detail"])[:300], cand_origin="harvest:" + copy,
                                          cand_confidence="", cand_evidence="new or changed data type: bring it over by hand (Ghidra Data Type Manager)"))
    return comments, fields


NOTE_RE = re.compile(r"^\w+ 2026-[\d-]+ \((code only|automatic by its slot|only what it does)[^)]*\): (.+?)(?: \[[^\[\]]*\])?$")


def naming_notes(path, comments, funcs=None):
    """The one-line notes of the naming batches (Names1 and the others, 2026-12-23) as plate comments, so they show in every
    decompile, in ask.py where and in the search index. ApplySync only sets them where there is no comment yet.
    One note per address: the one that came with the valid name, else the last."""
    have = {(int(c["address"], 16), c["type"]) for c in comments}
    at = {}
    for r in _rows(path):
        m = NOTE_RE.match(" ".join((r.get("evidence") or "").split()))
        a = int(r["address"], 16) if m else 0
        if m and (a, "plate") not in have:
            how = {"code only": "read from the code", "only what it does": "only what the code does, purpose not known"}
            valid = bool(funcs) and a in funcs and funcs[a].evidence == r.get("evidence")
            if a in at and at[a][0] and not valid:
                continue
            at[a] = (valid, dict(address="0x%08x" % a, type="plate", origin="names", text="%s  (%s, not checked in the game)" % (
                m.group(2), how.get(m.group(1), "automatic, by its slot"))))
    comments += [c for _, c in at.values()]


FIELD_TYPE = re.compile(r"^(u8|s8|bool|u16|s16|u32|s32|f32|vec3|vec4|quat|ptr|(ptr|obj):[A-Za-z_][\w:]*)$")


def named_fields(game, fields):
    """structure\\field_names_<game>.csv (field meanings read from the code, by hand; the game's own names stay in
    class_fields.csv) -> field rows with type, count and comment, which ApplySync puts into the class structs.
    A broken table stops the merge: a wrong offset or a double name must not reach the project."""
    path = os.path.join(WORK, "structure", "field_names_%s.csv" % game.lower())
    if not os.path.exists(path):
        return
    at, names, bad = set(), set(), []
    for i, r in enumerate(_rows(path), 2):
        c, n, t = r["class"], r["name"], r["type"]
        try:
            off, cnt = int(r["offset"], 16), int(r["count"] or 1)
        except ValueError:
            bad.append("%d: offset or count" % i)
            continue
        if not c or not re.match(r"^(m[A-Za-z]|[A-Z]\w*_)\w*$", n) or not FIELD_TYPE.match(t) or cnt < 1:
            bad.append("%d: %s %s %s x %s" % (i, c, n, t, r["count"]))
        if (c, off) in at or (c, n) in names:
            bad.append("%d: double %s +0x%x %s" % (i, c, off, n))
        at.add((c, off))
        names.add((c, n))
        text = " ".join(((r["values"] + ". " if r["values"] else "") + r["meaning"]).split())
        checked = "" if r["confidence"] == "checked" else " (read from the code, %s)" % r["confidence"]
        fields.append(dict(struct=c, offset="0x%x" % off, name=n, origin="fields", type=t, count=cnt, comment=text + checked))
    if bad:
        raise SystemExit("field_names_%s.csv: %s" % (game.lower(), "; ".join(bad[:10])))


def write():
    allc, report = [], {}
    for game in ("LP2", "LP1"):
        funcs, labels, conflicts, stats = merge(game)
        comments, fields = harvested_extras(game, conflicts)
        naming_notes(os.path.join(FMAP, "names_to_apply.csv" if game == "LP2" else "lp1_names.csv"), comments, funcs)
        _write(os.path.join(SYNC, "comments_%s.csv" % game.lower()), comments, ["address", "type", "text", "origin"])
        named_fields(game, fields)
        _write(os.path.join(SYNC, "fields_%s.csv" % game.lower()), fields,
               ["struct", "offset", "name", "origin", "type", "count", "comment"])
        stats["comments"], stats["fields"] = len(comments), len(fields)
        # every non-default function name (library names Ghidra found itself are included; ApplySync leaves those alone)
        rows = [n.row() for a, n in sorted(funcs.items()) if n.quality > 0]
        rows += [n.row() for k, n in sorted(labels.items())]
        _write(os.path.join(SYNC, "merged_%s.csv" % game.lower()), rows, MERGED_FIELDS)
        allc += conflicts
        stats["merged_rows"] = len(rows)
        report[game] = stats
    _write(os.path.join(SYNC, "conflicts.csv"), allc, CONFLICT_FIELDS)
    if not os.path.exists(os.path.join(SYNC, "resolved.csv")):
        _write(os.path.join(SYNC, "resolved.csv"), [], ["game", "address", "kind", "namespace", "name", "note"])
    return report


if __name__ == "__main__":
    for g, s in write().items():
        print(g, s)
