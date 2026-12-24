"""Twin: match LP1 functions to LP2 functions and transfer names both ways (pure Python, no Ghidra).

Inputs (made by run_twin.py, all under work\\scratch\\twin\\ unless noted):
  export\\lp1_funcs.tsv, export\\lp2_funcs.tsv          per-function features (TwinExport.java)
  bsim\\xml_<game>\\vec_*.tsv                           BSim feature vectors (TwinBSim.java sigs, template medium_32)
  bsim\\near_lp1_vs_lp2\\near_*.tsv, near_lp2_vs_lp1\\   BSim H2 nearest-neighbour results (optional but expected)
  work\\structure\\lp1\\dti.csv + dti_vtables.csv         LP1 MT classes (MtDTI) and vtables
  work\\function-map\\dti.csv + dti_vtables.csv + dti_classes.csv + function_map.csv   LP2 the same
  work\\ghidra-sync\\merged_lp2.csv / merged_lp1.csv    Ledger's one names source (falls back to function_map.csv /
                                                       lp1_names.csv when missing)
Passes (each accepts only one-to-one pairs; later passes see only still-unmatched functions):
  hand           (round 2) function-map\\twin_hand.csv: pairs teammates found by hand (seeds; left out with --no-hand)
  dti            getDTI / MyDTI::newInstance / ctor of the same MT class name
  vtable         per class, LP1 and LP2 vtables aligned by dynamic programming (slots may shift between versions);
                 a pair needs the majority of its votes on both sides
  exact_bytes    identical instruction bytes, unique on both sides (VT "exact function bytes")
  unique_string  a string only one function references in each game
  bsim           mutual best BSim neighbour among unmatched functions, with a margin over the runner-up
  exact_mnemonic identical mnemonic sequence, unique on both sides (VT "exact function mnemonics")
  callgraph      callees (DP-aligned in call order) and callers of matched pairs (VT "function reference")
  callgap        (round 2) the only unmatched callee between the same two matched calls, voted by >= 2 matched
                 callers, no similarity floor: catches functions LP2 rewrote (class/role check still applies)
  bsim_class     (round 2) BSim mutual best >= 0.5 inside the same MT class pair (medium / low only)
  vtgap          (round 2) vtable slots between two matched slots, same gap size on both sides, paired by position
  dataref        functions referencing the same matched globals (VT "data reference"); globals matched through pairs
  thunk          jump thunks whose targets are a matched pair
Library code (LP2 bucket msvc / havok / scaleform / dx_other / static_init) goes through the same passes with stricter
thresholds and is labelled with its bucket.
Outputs (work\\function-map\\): lp1_from_lp2.csv, lp2_from_lp1.csv, lp1_lp2_pairs.csv, lp1_lp2_classes.csv;
         report in scratch\\twin\\match_report.txt
Usage: python match.py [--no-hand]   (--no-hand: validation run without the hand seeds, pair list into scratch only)
"""
import collections, csv, glob, math, os, re, sys, time

ROOT = r"D:\Lost Planet Combined"
# the work tree this script lives in (main checkout or a teammate worktree); scratch is always the main one (gitignored)
WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCR = os.path.join(ROOT, "work", "scratch", "twin")
FM = os.path.join(WORK, "function-map")
SYNC = os.path.join(WORK, "ghidra-sync")
csv.field_size_limit(10 ** 9)
LIB = {"msvc", "havok", "scaleform", "dx_other", "static_init"}
DEFAULT_RE = re.compile(r"^(FUN|thunk_FUN|LAB|DAT|SUB|UNK|switchD|caseD|PTR)_[0-9a-fA-F]{6,8}$")
STRUCT_RE = re.compile(r"^(vfunc_\d+|shared_[0-9a-f]+|thunk_vfunc_\d+)$")
VF_RE = re.compile(r"^vfunc_(\d+)(_.*)?$")
T0 = time.time()
NO_HAND = "--no-hand" in sys.argv


def say(*a):
    print("[%6.1fs]" % (time.time() - T0), *a, flush=True)


def H(a):
    return int(a, 16)


# ---------------------------------------------------------------- loading
class Fn:
    __slots__ = ("addr", "name", "ns", "source", "size", "ninstr", "thunk", "bmd5", "mmd5", "callees", "strings",
                 "globals", "consts", "mnems", "vec", "norm", "selfsig", "grams", "gnorm", "callers")


def load_funcs(path):
    out = {}
    with open(path, encoding="utf-8") as f:
        f.readline()
        for line in f:
            p = line.rstrip("\n").split("\t")
            fn = Fn()
            fn.addr = H(p[0])
            fn.name, fn.ns, fn.source = p[1], p[2], p[3]
            fn.size, fn.ninstr = int(p[4]), int(p[5])
            fn.thunk = H(p[6]) if p[6].startswith("0x") else (p[6] or None)
            fn.bmd5, fn.mmd5 = p[7], p[8]
            fn.callees = [H(x) for x in p[9].split(",") if x.startswith("0x")]
            fn.strings = set(x for x in p[10].split("\x1f") if x) if p[10] else set()
            fn.globals = [H(x) for x in p[11].split(",") if x] if p[11] else []
            fn.consts = set(p[12].split(",")) if p[12] else set()
            fn.mnems = p[13].split(" ") if p[13] else []
            fn.vec, fn.norm, fn.selfsig, fn.grams, fn.gnorm = None, 0.0, 0.0, None, 0.0
            fn.callers = []
            out[fn.addr] = fn
    # resolve thunks in call lists, build callers
    for fn in out.values():
        res = []
        for c in fn.callees:
            t = out.get(c)
            if t is not None and isinstance(t.thunk, int) and t.thunk in out:
                c = t.thunk
            res.append(c)
        fn.callees = res
    for fn in out.values():
        for c in dict.fromkeys(fn.callees):
            t = out.get(c)
            if t is not None:
                t.callers.append(fn.addr)
    return out


def load_vectors(F, game):
    n = 0
    for p in sorted(glob.glob(os.path.join(SCR, "bsim", "xml_" + game, "vec_*.tsv"))):
        with open(p, encoding="utf-8") as f:
            for line in f:
                a, ss, ents = line.rstrip("\n").split("\t")
                fn = F.get(H(a))
                if fn is None or not ents:
                    continue
                v = {}
                for e in ents.split(","):
                    h, c = e.split(":")
                    v[h] = float(c)
                fn.vec = v
                fn.norm = math.sqrt(sum(c * c for c in v.values()))
                fn.selfsig = float(ss)
                n += 1
    return n


def load_near(game, other):
    near = collections.defaultdict(list)
    for p in sorted(glob.glob(os.path.join(SCR, "bsim", "near_%s_vs_%s" % (game, other), "near_*.tsv"))):
        with open(p, encoding="utf-8") as f:
            for line in f:
                q, qn, m, mn, s, sg = line.rstrip("\n").split("\t")
                near[H(q)].append((H(m), float(s), float(sg)))
    return near


def rd(path):
    with open(path, encoding="utf-8") as f:
        return list(csv.DictReader(f))


def load_names_lp2(F2):
    """address -> (namespace, name, origin). Ledger's merged_lp2.csv, else function_map.csv; plus the Ghidra export."""
    names = {}
    for a, fn in F2.items():
        if fn.source != "DEFAULT" and not DEFAULT_RE.match(fn.name):
            names[a] = (fn.ns, fn.name, "ghidra")
    p = os.path.join(SYNC, "merged_lp2.csv")
    src = p if os.path.exists(p) else os.path.join(FM, "function_map.csv")
    for r in rd(src):
        if r.get("kind", "function") != "function":
            continue
        nm = r["name"]
        if not nm or DEFAULT_RE.match(nm) or nm.startswith("thunk_FUN_") or "ledgerTest" in nm or r.get("origin") == "twin":
            continue
        names[H(r["address"])] = (r["namespace"], nm, os.path.basename(src))
    return names


def load_names_lp1(F1):
    names = {}
    for a, fn in F1.items():
        if fn.source != "DEFAULT" and not DEFAULT_RE.match(fn.name):
            names[a] = (fn.ns, fn.name, "ghidra")
    for p in [os.path.join(FM, "lp1_names.csv"), os.path.join(SYNC, "merged_lp1.csv")]:
        if os.path.exists(p):
            for r in rd(p):
                if (r.get("kind", "function") == "function" and r["name"] and "ledgerTest" not in r["name"]
                        and r.get("origin") != "twin"):  # our own earlier output must not count as an existing name
                    names[H(r["address"])] = (r["namespace"], r["name"], os.path.basename(p))
    return names


# ---------------------------------------------------------------- similarity
def grams(fn):
    if fn.grams is None:
        m = fn.mnems
        g = collections.Counter(zip(m, m[1:], m[2:])) if len(m) >= 3 else collections.Counter([tuple(m)])
        fn.grams = g
        fn.gnorm = math.sqrt(sum(c * c for c in g.values())) or 1.0
    return fn.grams


SIMC = {}


def sim(f1, f2):
    k = (f1.addr, f2.addr)
    s = SIMC.get(k)
    if s is not None:
        return s
    if f1.vec is not None and f2.vec is not None:
        a, b = (f1.vec, f2.vec) if len(f1.vec) <= len(f2.vec) else (f2.vec, f1.vec)
        d = 0.0
        for h, c in a.items():
            c2 = b.get(h)
            if c2 is not None:
                d += c * c2
        s = d / (f1.norm * f2.norm) if f1.norm and f2.norm else 0.0
    else:
        g1, g2 = grams(f1), grams(f2)
        if len(g1) > len(g2):
            g1, g2 = g2, g1
        d = sum(c * g2.get(k2, 0) for k2, c in g1.items())
        s = 0.9 * d / (f1.gnorm * f2.gnorm)
    if f1.mmd5 == f2.mmd5 and f1.ninstr == f2.ninstr:
        s = max(s, 0.97)
    SIMC[k] = s
    return s


# ---------------------------------------------------------------- MT structure
def tightened_slots(dti_rows, vt_rows, F):
    name_of = {d["dti"]: d["name"] for d in dti_rows}
    parent = {d["name"]: name_of.get(d["parent_dti"]) for d in dti_rows}
    for c in list(parent):
        if parent[c] == c:
            parent[c] = None
    children = collections.defaultdict(list)
    for c, p in parent.items():
        if p:
            children[p].append(c)
    slots = collections.defaultdict(dict)
    for r in vt_rows:
        slots[r["class"]][int(r["slot"])] = H(r["target"])
    length = {c: len(s) for c, s in slots.items()}

    def depth(c):
        n = 0
        while parent.get(c):
            c, n = parent[c], n + 1
            if n > 64:
                break
        return n

    for c in sorted(length, key=depth, reverse=True):
        ks = [k for k in children.get(c, []) if k in length]
        if not ks:
            continue
        upper = min(length[k] for k in ks)
        last = 0
        for k in ks:
            for i, t in slots[k].items():
                if i < length[k] and slots[c].get(i) == t and t in F and F[t].size > 8:
                    last = max(last, i + 1)
        length[c] = min(length[c], max(upper, last))
    out = {}
    for c, s in slots.items():
        n = length[c]
        out[c] = [s.get(i) for i in range(n)]
    return out, parent


def lp1_struct_names(dti1, slots1, parent1, F1):
    """Structural names (introducing class + slot), same rules as work\\py\\dti_names.py; used for LP1 and LP2.
    Returns addr -> (class namespace, name, priority, evidence)."""
    SLOT_NAMES = {0: "dtor", 3: "createProperty", 4: "getDTI"}
    names = {}

    def add(a, ns, nm, prio, ev):
        if not a or a not in F1:
            return
        o = names.get(a)
        if o and o[2] >= prio:
            return
        names[a] = (ns, nm, prio, ev)

    def chain(c):
        out = []
        while c and len(out) < 64:
            out.append(c)
            c = parent1.get(c)
        return out

    for d in dti1:
        c = d["name"]
        if d["new_instance"] and d["dti_vtable"]:
            add(H(d["new_instance"]), c + "::MyDTI", "newInstance", 8, "LP1 MyDTI vtable slot 1")
        if d["ctor"]:
            add(H(d["ctor"]), c, c.split("::")[-1], 7, "LP1 ctor called by newInstance")
        if d["getdti"]:
            add(H(d["getdti"]), c, "getDTI", 8, "LP1 mov eax,&DTI; ret")
    uses = collections.defaultdict(set)
    for c, sl in slots1.items():
        for i, t in enumerate(sl):
            if t is None:
                continue
            own, p = c, parent1.get(c)
            while p and i < len(slots1.get(p, [])) and slots1[p][i] == t:
                own, p = p, parent1.get(p)
            uses[t].add((own, i))
    for t, owners in uses.items():
        cls = {o for o, _ in owners}
        idx = sorted({i for _, i in owners})
        if len(cls) == 1:
            c = next(iter(cls))
            add(t, c, SLOT_NAMES.get(idx[0], "vfunc_%02d" % idx[0]) if len(idx) == 1 else "shared_%x" % t, 5,
                "LP1 vtable slot %s of %s" % (",".join(map(str, idx)), c))
        else:
            common = chain(next(iter(cls)))
            for c in cls:
                s = set(chain(c))
                common = [x for x in common if x in s]
            a = common[0] if common else None
            if (a is None or a == "MtObject") and t in F1 and F1[t].size <= 8:
                continue
            add(t, a or "MtObject", SLOT_NAMES.get(idx[0], "vfunc_%02d" % idx[0]) if len(idx) == 1 else "shared_%x" % t,
                4, "LP1 shared by %d classes" % len(cls))
    return names


# ---------------------------------------------------------------- matcher
STRONG = {"dti", "vtable", "exact_bytes", "unique_string", "thunk", "hand"}
TEMPLATE_ROLES = {"dtor", "newInstance", "ctor", "getDTI"}


def role_of(st):
    if not st:
        return None
    ns, nm = st[0], st[1]
    if nm in ("dtor", "getDTI", "newInstance", "createProperty"):
        return nm
    if nm.startswith(("vfunc_", "shared_")):
        return "vfunc"
    if nm == ns.split("::")[-1]:
        return "ctor"
    return None


def cls_of(st):
    if not st:
        return None
    c = st[0].split("::MyDTI")[0]
    return c if c and c != "MtObject" else None


class Matcher:
    def __init__(self, F1, F2, bucket2, struct1, struct2, parent1, parent2):
        self.F1, self.F2, self.bucket2 = F1, F2, bucket2
        self.struct1, self.struct2 = struct1, struct2
        self.parent1, self.parent2 = parent1, parent2
        self.m12, self.m21 = {}, {}
        self.info = {}  # lp1 addr -> (method, sim, support, conf)
        self.classmap = {}  # LP1 class -> LP2 class (identical names, plus learned renames)
        self.mapped2 = set()  # LP2 classes some LP1 class maps to (kept in sync by set_class)
        self.fid1, self.fid2 = {}, {}  # Ghidra Function ID / demangler names, normalised
        self.rejected = collections.Counter()

    def free1(self, a):
        return a not in self.m12

    def free2(self, b):
        return b not in self.m21

    def lib(self, b):
        return self.bucket2.get(b, "game") in LIB

    def anc(self, parent, c):
        out = []
        while c and c not in out and len(out) < 64:
            out.append(c)
            c = parent.get(c)
        return out

    def consistent(self, a, b):
        """class and role of LP1 a and LP2 b (from each game's own MT vtables) must not contradict"""
        s1, s2 = self.struct1.get(a), self.struct2.get(b)
        r1, r2 = role_of(s1), role_of(s2)
        if r1 and r2 and r1 != r2:
            return False
        c1, c2 = cls_of(s1), cls_of(s2)
        # both carry a Function ID / library name and they differ (e.g. __ceil_default vs __floor_default)
        n1, n2 = self.fid1.get(a), self.fid2.get(b)
        if n1 and n2 and n1 != n2:
            return False
        if not c1 or not c2:
            # a template-like function (dtor/newInstance/ctor/getDTI) must have a class on both sides
            return not ((r1 in TEMPLATE_ROLES) or (r2 in TEMPLATE_ROLES))
        A1 = [self.classmap.get(x, x) for x in self.anc(self.parent1, c1)]
        A2 = self.anc(self.parent2, c2)
        m1 = self.classmap.get(c1, c1)
        if m1 == c2:
            return True
        if r1 in TEMPLATE_ROLES or r2 in TEMPLATE_ROLES:
            return False  # these exist once per class: the classes must correspond exactly
        return m1 in A2 or c2 in A1

    def conf(self, method, s, support, f1, f2):
        small = min(f1.ninstr, f2.ninstr)
        sig = min(f1.selfsig, f2.selfsig) if f1.vec is not None and f2.vec is not None else 0
        if method == "dti":
            return 0.99
        if method == "hand":
            return 0.99
        if method == "thunk":
            return 0.97
        if method == "exact_bytes":
            return 0.98 if small >= 8 else 0.9
        if method == "vtable":
            # calibrated on the hand-checked sample: aligned slots at similarity >= 0.6 were all right,
            # the ones just above the DP threshold (0.45-0.5) were doubtful
            if s >= 0.6:
                return min(0.99, 0.90 + 0.09 * (s - 0.6) / 0.4)
            return 0.70 + 0.4 * (s - 0.45)
        if method == "unique_string":
            if support >= 2:
                return min(0.99, 0.90 + 0.03 * support + 0.05 * max(0.0, s - 0.3))
            return 0.92 if s >= 0.8 else (0.8 if s >= 0.5 else 0.7)
        if method == "bsim_class":
            return max(0.0, min(0.89, 0.6 + 0.6 * (s - 0.5)))  # never applied by itself (medium at best)
        if method in ("callgap", "vtgap"):
            # Twin round 2: the only candidate in the same gap between already-matched calls, voted by several
            # matched callers; code may have changed a lot (hand-found pairs like the sSound SE requests)
            c = 0.55 + 0.1 * min(support, 4) + 0.15 * max(0.0, s - 0.5)
            if small < 6:
                c -= 0.1
            return max(0.0, min(0.97, c))
        base = {"bsim": 0.55, "exact_mnemonic": 0.7, "callgraph": 0.5, "dataref": 0.5}.get(method, 0.5)
        c = base + 0.45 * max(0.0, (s - 0.6) / 0.4)
        if method in ("callgraph", "dataref"):
            c += 0.05 * min(3, support - 1)
        if sig and sig < 20:
            c -= 0.1
        if small < 6:
            c -= 0.1
        return max(0.0, min(0.99, c))

    def one_sided_virtual(self, a, b):
        """virtual in one game only, for a class both games have. Usually a look-alike in the wrong place
        (cStageBase::changeScr vs uHuman::vfunc_12, identical shape), sometimes real (LP1 uCharacter::requestAction
        became LP2's virtual vfunc_58_setActionRequest): costs confidence, no veto."""
        s1, s2 = self.struct1.get(a), self.struct2.get(b)
        c1, c2 = cls_of(s1), cls_of(s2)
        return bool((s2 and not s1 and c2 and c2 in self.mapped2) or (s1 and not s2 and c1 and c1 in self.classmap))

    def accept(self, a, b, method, s, support=1, check=True):
        if a in self.m12 or b in self.m21:
            return False
        if check and not self.consistent(a, b):
            self.rejected[method] += 1
            return False
        f1, f2 = self.F1[a], self.F2[b]
        if method in ("callgap", "vtgap"):
            lo, hi = sorted((max(f1.size, 1), max(f2.size, 1)))
            if hi > 6 * lo or (lo <= 8 and hi > 24):  # a getter vs a big function: not the same thing
                self.rejected[method + "_size"] += 1
                return False
        m = ("lib_" + method) if self.lib(b) else method
        c = self.conf(method, s, support, f1, f2)
        if method != "hand" and self.one_sided_virtual(a, b):
            c = min(c, 0.84)  # never applied automatically (medium at best)
            m += "_1v"
        self.m12[a], self.m21[b] = b, a
        self.info[a] = (m, s, support, c)
        return True

    def weak_taken1(self, a):
        return a in self.m12 and self.info[a][0].replace("lib_", "") not in STRONG

    def weak_taken2(self, b):
        return b in self.m21 and self.weak_taken1(self.m21[b])

    def resolve(self, cands, method, min_sim, margin=0.0, min_support=1, lib_extra=0.05):
        """one-to-one mutual best among candidates {(a,b): (sim, support)}; the margin to the runner-up counts
        runners-up that are free or only weakly matched (so greedy order cannot hide a near-tie)"""
        best1 = collections.defaultdict(list)
        best2 = collections.defaultdict(list)
        for (a, b), (s, sup) in cands.items():
            if not self.consistent(a, b):
                continue
            ok1 = self.free1(a) or self.weak_taken1(a)
            ok2 = self.free2(b) or self.weak_taken2(b)
            if ok1 and ok2:
                best1[a].append((s, sup, b))
                best2[b].append((s, sup, a))
        n = 0
        for a, lst in best1.items():
            if not self.free1(a):
                continue
            lst.sort(reverse=True)
            s, sup, b = lst[0]
            if not self.free2(b):
                continue
            need = min_sim + (lib_extra if self.lib(b) else 0)
            if s < need or sup < min_support:
                continue
            if len(lst) > 1 and s - lst[1][0] < margin:
                continue
            l2 = sorted(best2[b], reverse=True)
            if l2[0][2] != a:
                continue
            if len(l2) > 1 and s - l2[1][0] < margin:
                continue
            if self.accept(a, b, method, s, sup):
                n += 1
        return n

    def learn_classes(self, extra=()):
        """LP1 class -> LP2 class (renamed classes, e.g. LP1 uShellModel06 -> LP2 uShell06) from weighted votes:
        accepted non-template matches (conf >= 0.85, weight 1) plus unconstrained strong evidence `extra`
        [(a, b, weight)]. Needs weight 3+ and 75% of both classes' weight; an LP2 class is claimed once."""
        votes = collections.Counter()
        ev = [(a, b, 1) for a, b in self.m12.items() if self.info[a][3] >= 0.85] + list(extra)
        for a, b, w in ev:
            s1, s2 = self.struct1.get(a), self.struct2.get(b)
            if role_of(s1) in TEMPLATE_ROLES or role_of(s2) in TEMPLATE_ROLES:
                continue
            c1, c2 = cls_of(s1), cls_of(s2)
            if c1 and c2:
                votes[(c1, c2)] += w
        t1 = collections.Counter()
        t2 = collections.Counter()
        for (c1, c2), k in votes.items():
            t1[c1] += k
            t2[c2] += k
        new = {}
        for (c1, c2), k in votes.items():
            if c1 in self.classmap:
                continue
            if k >= 3 and k * 4 >= t1[c1] * 3 and k * 4 >= t2[c2] * 3:
                new[c1] = c2
        taken = set(self.classmap.values())
        added = {}
        for c1, c2 in new.items():
            if c2 not in taken:
                added[c1] = c2
                taken.add(c2)
        self.classmap.update(added)
        self.mapped2 = set(self.classmap.values())
        return added


def learn_renames(M, extra, slots1, slots2, F1, F2, names1c, names2c):
    """Renamed classes: LP1-only class c1 <-> LP2-only class c2, proposed by any vote (weight >= 1) and verified on
    structure: c1's parent must map to an ancestor of c2, and >= 50% of the slots c1 itself overrides must align
    (DP) with c2's vtable at similarity >= 0.7 (>= 70% when there is a single vote)."""
    votes = collections.Counter()
    ev = [(a, b, 1) for a, b in M.m12.items() if M.info[a][3] >= 0.85] + list(extra)
    for a, b, w in ev:
        s1, s2 = M.struct1.get(a), M.struct2.get(b)
        c1, c2 = cls_of(s1), cls_of(s2)
        if c1 and c2 and c1 not in names2c and c2 not in names1c and c1 not in M.classmap:
            votes[(c1, c2)] += w
    by1 = collections.defaultdict(list)
    for (c1, c2), k in votes.items():
        by1[c1].append((k, c2))
    taken = set(M.classmap.values())
    added = {}
    for c1, lst in sorted(by1.items()):
        lst.sort(reverse=True)
        k, c2 = lst[0]
        if len(lst) > 1 and lst[1][0] * 2 > k:
            continue
        if c2 in taken:
            continue
        p1 = M.parent1.get(c1)
        mp = M.classmap.get(p1) if p1 else None
        if mp is not None and mp not in M.anc(M.parent2, c2):
            continue  # parent known and not an ancestor of c2
        A, B = slots1.get(c1, []), slots2.get(c2, [])
        own = [i for i, t in enumerate(A) if t is not None and cls_of(M.struct1.get(t)) == c1]
        if not own or not B:
            continue
        al = {i: s for i, j, s in dp_align(A, B, F1, F2, 0.45)}
        good = sum(1 for i in own if al.get(i, 0) >= 0.7)
        if c1 in os.environ.get("TWIN_DEBUG", "").split(","):
            say("debug rename %s -> %s: votes %s, parent %s->%s, own %d, aligned>=0.7 %d" % (c1, c2, lst[:3], p1, mp, len(own), good))
        if mp is None:
            ok = k >= 2 and len(own) >= 3 and good * 10 >= len(own) * 7  # parent unknown: stricter
        else:
            ok = good * 2 >= len(own) and (k >= 2 or good * 10 >= len(own) * 7)
        if ok:
            added[c1] = c2
            taken.add(c2)
    M.classmap.update(added)
    M.mapped2 = set(M.classmap.values())
    return added


def vtable_pass(M, pairs, slots1, slots2, F1, F2):
    votes = collections.Counter()
    vs = {}
    for c1, c2 in pairs:
        A, B = slots1.get(c1, []), slots2.get(c2, [])
        if not A or not B:
            continue
        for i, j, s in dp_align(A, B, F1, F2, 0.45):
            a, b = A[i], B[j]
            if a is None or b is None:
                continue
            votes[(a, b)] += 1
            vs[(a, b)] = s
    tot1 = collections.Counter()
    tot2 = collections.Counter()
    for (a, b), k in votes.items():
        tot1[a] += k
        tot2[b] += k
    n = 0
    for (a, b), k in sorted(votes.items(), key=lambda x: (-x[1], -vs[x[0]])):
        if k * 10 >= tot1[a] * 6 and k * 10 >= tot2[b] * 6:
            if M.accept(a, b, "vtable", vs[(a, b)], k):
                n += 1
    return n, len(votes)


def dp_align(A, B, F1, F2, thr):
    """Monotone alignment of two address lists maximising sum(sim - thr); returns [(i, j, sim)]."""
    n, m = len(A), len(B)
    if n == 0 or m == 0:
        return []
    NEG = -1e9
    W = [[NEG] * m for _ in range(n)]
    for i, a in enumerate(A):
        fa = F1.get(a) if a is not None else None
        if fa is None:
            continue
        for j, b in enumerate(B):
            fb = F2.get(b) if b is not None else None
            if fb is None:
                continue
            s = sim(fa, fb)
            if s >= thr:
                W[i][j] = s
    D = [[0.0] * (m + 1) for _ in range(n + 1)]
    for i in range(1, n + 1):
        Wi = W[i - 1]
        Di, Dp = D[i], D[i - 1]
        for j in range(1, m + 1):
            v = Dp[j] if Dp[j] > Di[j - 1] else Di[j - 1]
            w = Wi[j - 1]
            if w > NEG:
                d = Dp[j - 1] + (w - thr) + 1e-6
                if d > v:
                    v = d
            Di[j] = v
    out = []
    i, j = n, m
    while i > 0 and j > 0:
        w = W[i - 1][j - 1]
        if w > NEG and abs(D[i][j] - (D[i - 1][j - 1] + (w - thr) + 1e-6)) < 1e-9:
            out.append((i - 1, j - 1, w))
            i, j = i - 1, j - 1
        elif D[i][j] == D[i - 1][j]:
            i -= 1
        else:
            j -= 1
    out.reverse()
    return out




def vtgap_votes(M, slots1, slots2, F1, F2):
    """Twin round 2: per class pair, both vtables aligned on slots whose functions are already a pair; a gap
    between two such anchors with the same number (1..4) of slots on both sides pairs its free slots by position.
    Votes from every class pair (inherited slots vote in many classes), purity 60% like the vtable pass."""
    votes = collections.Counter()
    tot1, tot2 = collections.Counter(), collections.Counter()
    for c1, c2 in M.classmap.items():
        A, B = slots1.get(c1, []), slots2.get(c2, [])
        if not A or not B:
            continue
        pos2 = {}
        for j, y in enumerate(B):
            pos2.setdefault(y, j)
        anchors, last = [], -1
        for i, x in enumerate(A):
            y = M.m12.get(x) if x is not None else None
            j = pos2.get(y) if y is not None else None
            if j is not None and j > last:
                anchors.append((i, j))
                last = j
        if not anchors:
            continue
        anchors.append((len(A), len(B)))
        for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
            if i1 - i0 != j1 - j0 or not 2 <= i1 - i0 <= 5:
                continue
            for x, y in zip(A[i0 + 1:i1], B[j0 + 1:j1]):
                if x is None or y is None or x not in F1 or y not in F2:
                    continue
                tot1[x] += 1
                tot2[y] += 1
                if M.free1(x) and M.free2(y):
                    votes[(x, y)] += 1
    out = {}
    for (x, y), k in votes.items():
        if k * 10 >= tot1[x] * 6 and k * 10 >= tot2[y] * 6:
            out[(x, y)] = (sim(F1[x], F2[y]), k + 1)  # +1: the slot position itself is evidence
    return out


def callgap_votes(M, F1, F2, min_conf=0.75):
    """Twin round 2 (VT "function reference" without a similarity floor): for every matched pair whose
    confidence is >= min_conf, align both callee lists on their already-matched callees; where a gap between two
    anchors holds the same number (1..3) of unmatched callees on both sides, they pair up by position. Returns
    {(a, b): (sim, votes)} with votes counted once per voting pair, plus the total votes per side for purity."""
    votes = collections.Counter()
    tot1, tot2 = collections.Counter(), collections.Counter()
    for a, b in list(M.m12.items()):
        if M.info[a][3] < min_conf:
            continue
        A = [x for x in dict.fromkeys(F1[a].callees) if x in F1]
        B = [y for y in dict.fromkeys(F2[b].callees) if y in F2]
        if not A or not B:
            continue
        pos2 = {y: j for j, y in enumerate(B)}
        anchors, last = [], -1
        for i, x in enumerate(A):
            y = M.m12.get(x)
            j = pos2.get(y) if y is not None else None
            if j is not None and j > last:
                anchors.append((i, j))
                last = j
        anchors = [(-1, -1)] + anchors + [(len(A), len(B))]
        seen = set()
        for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
            U1 = [x for x in A[i0 + 1:i1] if M.free1(x)]
            U2 = [y for y in B[j0 + 1:j1] if M.free2(y)]
            if not U1 or not U2:
                continue
            if len(U1) == len(U2) and len(U1) <= 3:
                for x, y in zip(U1, U2):
                    if (x, y) not in seen:
                        seen.add((x, y))
                        votes[(x, y)] += 1
            for x in U1:
                tot1[x] += 1
            for y in U2:
                tot2[y] += 1
    out = {}
    for (x, y), k in votes.items():
        if k >= 2 and k * 10 >= tot1[x] * 6 and k * 10 >= tot2[y] * 6:
            out[(x, y)] = (sim(F1[x], F2[y]), k)
    return out


def main():
    say("loading exports")
    F1 = load_funcs(os.path.join(SCR, "export", "lp1_funcs.tsv"))
    F2 = load_funcs(os.path.join(SCR, "export", "lp2_funcs.tsv"))
    say("LP1 %d, LP2 %d functions; vectors LP1 %d, LP2 %d" % (len(F1), len(F2), load_vectors(F1, "lp1"), load_vectors(F2, "lp2")))
    near12 = load_near("lp1", "lp2")
    near21 = load_near("lp2", "lp1")
    say("BSim near: LP1 queried %d, LP2 queried %d" % (len(near12), len(near21)))
    fmap = rd(os.path.join(FM, "function_map.csv"))
    bucket2 = {H(r["address"]): r["bucket"] for r in fmap}
    names2 = load_names_lp2(F2)
    names1 = load_names_lp1(F1)
    say("names: LP2 %d, LP1 %d" % (len(names2), len(names1)))

    dti1 = rd(os.path.join(WORK, "structure", "lp1", "dti.csv"))
    dti2 = rd(os.path.join(FM, "dti.csv"))
    slots1, parent1 = tightened_slots(dti1, rd(os.path.join(WORK, "structure", "lp1", "dti_vtables.csv")), F1)
    slots2, parent2 = tightened_slots(dti2, rd(os.path.join(FM, "dti_vtables.csv")), F2)
    struct1 = lp1_struct_names(dti1, slots1, parent1, F1)
    struct2 = lp1_struct_names(dti2, slots2, parent2, F2)
    say("structural names from each game's DTI: LP1 %d, LP2 %d" % (len(struct1), len(struct2)))

    M = Matcher(F1, F2, bucket2, struct1, struct2, parent1, parent2)
    stats = collections.OrderedDict()

    # ---- pass dti: same class name -> getDTI, newInstance, ctor
    d1 = {d["name"]: d for d in dti1}
    d2 = {d["name"]: d for d in dti2}
    common = sorted(set(d1) & set(d2))
    for c in common:
        M.classmap[c] = c
    M.mapped2 = set(M.classmap.values())

    def fidname(fn):
        if fn.source in ("ANALYSIS", "IMPORTED") and not DEFAULT_RE.match(fn.name):
            n = fn.name.replace("FID_conflict:", "").lstrip("_")
            return n or None
        return None

    for F, D in ((F1, M.fid1), (F2, M.fid2)):
        for f in F.values():
            n = fidname(f)
            if n:
                D[f.addr] = n
    cand = collections.Counter()
    for c in common:
        for col in ("getdti", "new_instance", "ctor"):
            a, b = d1[c][col], d2[c][col]
            if a and b and H(a) in F1 and H(b) in F2:
                cand[(H(a), H(b))] += 1
    use1 = collections.Counter(a for a, _ in cand)
    use2 = collections.Counter(b for _, b in cand)
    n = 0
    for (a, b), k in cand.items():
        if use1[a] == 1 and use2[b] == 1 and M.accept(a, b, "dti", sim(F1[a], F2[b]), k):
            n += 1
    stats["dti"] = n
    say("dti: %d" % n)

    # ---- pass hand (Twin round 2): pairs teammates verified by hand (function-map/twin_hand.csv, kind exact);
    # they seed the call-graph passes. `python match.py --no-hand` leaves them out (twins.py measures precision on
    # that run: scratch/twin/pairs_nohand.csv)
    n = 0
    if not NO_HAND and os.path.exists(os.path.join(FM, "twin_hand.csv")):
        for r in rd(os.path.join(FM, "twin_hand.csv")):
            a, b = H(r["lp1_addr"]), H(r["lp2_addr"])
            if r.get("kind") == "exact" and a in F1 and b in F2 and M.accept(a, b, "hand", sim(F1[a], F2[b]), 1, check=False):
                n += 1
    stats["hand"] = n

    # ---- pass vtable (same class names)
    n, nv = vtable_pass(M, [(c, c) for c in common], slots1, slots2, F1, F2)
    stats["vtable"] = n
    say("vtable: %d (pairs voted %d)" % (n, nv))

    # ---- pass exact_bytes
    def uniq(attr, F, minin):
        c = collections.defaultdict(list)
        for f in F.values():
            if f.ninstr >= minin and not f.thunk:
                c[getattr(f, attr)].append(f.addr)
        return {k: v[0] for k, v in c.items() if len(v) == 1}

    u1, u2 = uniq("bmd5", F1, 8), uniq("bmd5", F2, 8)
    n = 0
    for h, a in u1.items():
        b = u2.get(h)
        if b is not None and M.accept(a, b, "exact_bytes", 1.0):
            n += 1
    stats["exact_bytes"] = n
    say("exact_bytes: %d" % n)

    # ---- pass unique_string
    def sidx(F):
        ix = collections.defaultdict(set)
        for f in F.values():
            for s in f.strings:
                if len(s) >= 4:
                    ix[s].add(f.addr)
        return ix

    si1, si2 = sidx(F1), sidx(F2)
    sv = collections.Counter()
    for s, A in si1.items():
        B = si2.get(s)
        if B and len(A) == 1 and len(B) == 1:
            sv[(next(iter(A)), next(iter(B)))] += 1
    t1 = collections.Counter()
    t2 = collections.Counter()
    for (a, b), k in sv.items():
        t1[a] += k
        t2[b] += k
    n = 0
    for (a, b), k in sorted(sv.items(), key=lambda x: -x[1]):
        if k == t1[a] and k == t2[b]:
            s = sim(F1[a], F2[b])
            if (k >= 2 and s >= 0.3) or k >= 4 or s >= 0.5:
                if M.accept(a, b, "unique_string", s, k):
                    n += 1
    stats["unique_string"] = n
    say("unique_string: %d" % n)

    # unconstrained strong evidence for class renames: mutual unique strings, unique exact bytes, BSim mutual top-1
    extra = []
    for (a, b), k in sv.items():
        if k == t1[a] and k == t2[b]:
            extra.append((a, b, 3 if k >= 3 else 1))
    for h, a in u1.items():
        if h in u2:
            extra.append((a, u2[h], 2))
    top21 = {b: max(l, key=lambda x: x[1]) for b, l in near21.items() if l}
    for a, l in near12.items():
        if not l:
            continue
        b, s, sg = max(l, key=lambda x: x[1])
        if s >= 0.9 and a in F1 and F1[a].selfsig >= 30 and top21.get(b, (None,))[0] == a:
            extra.append((a, b, 1))

    def unique_string_pass():
        n = 0
        for (a, b), k in sorted(sv.items(), key=lambda x: -x[1]):
            if k == t1[a] and k == t2[b] and M.free1(a) and M.free2(b):
                s = sim(F1[a], F2[b])
                if (k >= 2 and s >= 0.3) or k >= 4 or s >= 0.5:
                    if M.accept(a, b, "unique_string", s, k):
                        n += 1
        stats["unique_string"] = stats.get("unique_string", 0) + n
        return n

    names1c, names2c = set(d1), set(d2)

    def learn():
        added = M.learn_classes(extra)
        while True:
            more = learn_renames(M, extra, slots1, slots2, F1, F2, names1c, names2c)
            if not more:
                break
            added.update(more)
        if added:
            k, _ = vtable_pass(M, sorted(added.items()), slots1, slots2, F1, F2)
            stats["vtable_renamed"] = stats.get("vtable_renamed", 0) + k
            k2 = unique_string_pass()
            say("learned %d class renames (e.g. %s), vtable pass on them: %d, unique strings now: %d" %
                (len(added), ", ".join("%s->%s" % kv for kv in list(added.items())[:4]), k, k2))

    learn()

    # ---- iterate: bsim mutual best, exact mnemonic, callgraph, dataref
    for it in range(15):
        before = len(M.m12)
        cand = {}
        for a, lst in near12.items():
            if a not in F1 or F1[a].selfsig < 12:
                continue
            for b, s, sg in lst:
                if b in F2:
                    cand[(a, b)] = (s, 1)
        for b, lst in near21.items():
            if b not in F2 or F2[b].selfsig < 12:
                continue
            for a, s, sg in lst:
                if a in F1 and (a, b) not in cand:
                    cand[(a, b)] = (s, 1)
        nb = M.resolve(cand, "bsim", 0.70, margin=0.04)
        stats["bsim"] = stats.get("bsim", 0) + nb
        # Twin round 2: weaker BSim mutual best when both functions sit in the SAME MT class (by each game's own
        # vtables, through the class map): the class narrows the field, so 0.5 similarity is enough (medium / low)
        candc = {}
        for (a, b), v in cand.items():
            c1, c2 = cls_of(struct1.get(a)), cls_of(struct2.get(b))
            if c1 and c2 and M.classmap.get(c1) == c2 and min(F1[a].ninstr, F2[b].ninstr) >= 8:
                candc[(a, b)] = v
        nbc = M.resolve(candc, "bsim_class", 0.50, margin=0.05, lib_extra=0.0)
        stats["bsim_class"] = stats.get("bsim_class", 0) + nbc
        nb += nbc
        if it == 0:
            mn1, mn2 = uniq("mmd5", F1, 12), uniq("mmd5", F2, 12)
            n = 0
            for h, a in mn1.items():
                b = mn2.get(h)
                if b is not None and M.accept(a, b, "exact_mnemonic", sim(F1[a], F2[b])):
                    n += 1
            stats["exact_mnemonic"] = n
        # callgraph propagation (callees aligned in call order, callers by best similarity)
        cand = {}
        for a, b in list(M.m12.items()):
            f1, f2 = F1[a], F2[b]
            A = [x for x in dict.fromkeys(f1.callees) if x in F1 and (M.free1(x) or M.weak_taken1(x))]
            B = [y for y in dict.fromkeys(f2.callees) if y in F2 and (M.free2(y) or M.weak_taken2(y))]
            if A and B and len(A) * len(B) <= 4000:
                for i, j, s in dp_align(A, B, F1, F2, 0.5):
                    k = (A[i], B[j])
                    o = cand.get(k)
                    cand[k] = (s, (o[1] + 1) if o else 1)
            A = [x for x in f1.callers if M.free1(x) or M.weak_taken1(x)]
            B = [y for y in f2.callers if M.free2(y) or M.weak_taken2(y)]
            if A and B and len(A) * len(B) <= 2500:
                for x in A:
                    fx = F1[x]
                    bestl = sorted(((sim(fx, F2[y]), y) for y in B), reverse=True)
                    if bestl and bestl[0][0] >= 0.5 and (len(bestl) == 1 or bestl[0][0] - bestl[1][0] >= 0.02):
                        k = (x, bestl[0][1])
                        o = cand.get(k)
                        cand[k] = (bestl[0][0], (o[1] + 1) if o else 1)
        nc = M.resolve(cand, "callgraph", 0.62, margin=0.02)
        cand2 = {k: v for k, v in cand.items() if v[1] >= 2}
        nc += M.resolve(cand2, "callgraph", 0.5, margin=0.0, min_support=2)
        stats["callgraph"] = stats.get("callgraph", 0) + nc
        ng = M.resolve(callgap_votes(M, F1, F2), "callgap", 0.0, margin=0.0, min_support=2, lib_extra=0.0)
        stats["callgap"] = stats.get("callgap", 0) + ng
        nv = M.resolve(vtgap_votes(M, slots1, slots2, F1, F2), "vtgap", 0.3, margin=0.0, min_support=2, lib_extra=0.0)
        stats["vtgap"] = stats.get("vtgap", 0) + nv
        nc += nv
        nc += ng
        # dataref: globals matched through pairs (same-length global lists), then functions sharing them
        gv = collections.Counter()
        for a, b in M.m12.items():
            if M.info[a][3] < 0.8:
                continue
            G1 = list(dict.fromkeys(F1[a].globals))
            G2 = list(dict.fromkeys(F2[b].globals))
            if G1 and len(G1) == len(G2):
                for g1, g2 in zip(G1, G2):
                    gv[(g1, g2)] += 1
        gt1, gt2 = collections.Counter(), collections.Counter()
        for (g1, g2), k in gv.items():
            gt1[g1] += k
            gt2[g2] += k
        gmap = {g1: g2 for (g1, g2), k in gv.items() if k >= 2 and k * 10 >= gt1[g1] * 8 and k * 10 >= gt2[g2] * 8}
        users2 = collections.defaultdict(set)
        for f in F2.values():
            if M.free2(f.addr) or M.weak_taken2(f.addr):
                for g in f.globals:
                    users2[g].add(f.addr)
        cand = {}
        for f in F1.values():
            if not M.free1(f.addr):
                continue
            mg = [gmap[g] for g in dict.fromkeys(f.globals) if g in gmap]
            if not mg:
                continue
            cnt = collections.Counter()
            for g in mg:
                us = users2.get(g, ())
                if len(us) <= 30:
                    for y in us:
                        cnt[y] += 1
            for y, k in cnt.most_common(5):
                cand[(f.addr, y)] = (sim(f, F2[y]), k)
        nd = M.resolve(cand, "dataref", 0.65, margin=0.03)
        stats["dataref"] = stats.get("dataref", 0) + nd
        say("iter %d: bsim %d, callgraph %d, dataref %d (globals mapped %d) -> %d matched" %
            (it, nb, nc, nd, len(gmap), len(M.m12)))
        learn()
        if len(M.m12) - before < 20:
            break

    # ---- thunks
    n = 0
    th1 = collections.defaultdict(list)
    th2 = collections.defaultdict(list)
    for f in F1.values():
        if isinstance(f.thunk, int) and M.free1(f.addr):
            th1[f.thunk].append(f.addr)
    for f in F2.values():
        if isinstance(f.thunk, int) and M.free2(f.addr):
            th2[f.thunk].append(f.addr)
    for t1a, l1 in th1.items():
        t2a = M.m12.get(t1a)
        if t2a is not None and len(l1) == 1 and len(th2.get(t2a, [])) == 1:
            if M.accept(l1[0], th2[t2a][0], "thunk", 1.0):
                n += 1
    stats["thunk"] = n
    say("thunk: %d; total matched %d; rejected by class/role check: %s" % (n, len(M.m12), dict(M.rejected)))
    if NO_HAND:  # validation run: only the pair list, into scratch
        wcsv(os.path.join(SCR, "pairs_nohand.csv"), ["lp1_address", "lp2_address", "method", "similarity", "confidence", "band"],
             [{"lp1_address": "0x%08X" % a, "lp2_address": "0x%08X" % b, "method": M.info[a][0],
               "similarity": "%.3f" % M.info[a][1], "confidence": "%.2f" % M.info[a][3], "band": band(M.info[a][3])}
              for a, b in sorted(M.m12.items())])
        say("--no-hand: wrote %s only" % os.path.join(SCR, "pairs_nohand.csv"))
        return
    write_classmap(M, set(common))
    write_outputs(M, F1, F2, names1, names2, struct1, bucket2, stats, slots1, slots2)


def write_classmap(M, common):
    rows = [{"lp1_class": c1, "lp2_class": c2, "how": "same name" if c1 in common else "learned"}
            for c1, c2 in sorted(M.classmap.items())]
    wcsv(os.path.join(FM, "lp1_lp2_classes.csv"), ["lp1_class", "lp2_class", "how"], rows)


def names_ok(method, c, s):
    """a name moves across only at high confidence; a gap-voted pair (callgap / vtgap) whose code differs a lot
    (similarity < 0.5) is the right twin but may do something else now (LP1 MT19937 vs LP2 xorshift128 rand):
    no name transfer, the pair stays in twins.csv"""
    if c < 0.9:
        return False
    return not (("callgap" in method or "vtgap" in method) and s < 0.5)


def band(c):
    return "high" if c >= 0.9 else ("medium" if c >= 0.75 else "low")


def lp1_name_for(n2, st1):
    """Name for an LP1 function from its LP2 match n2=(ns, name, origin) and LP1's own structural name st1.
    LP1's class and slot number win (they describe LP1's vtables); LP2 contributes the meaning:
    LP2 vfunc_09_load + LP1 vfunc_08 -> vfunc_08_load; LP2 mouseToStick on an LP1 vfunc_12 -> vfunc_12_mouseToStick."""
    if not n2:
        return (st1[0], st1[1], "lp1_dti") if st1 else ("", "", "")
    ns2, nm2 = n2[0], n2[1]
    if not st1:
        return ns2, nm2, "lp2"
    ns1, nm1 = st1[0], st1[1]
    m1 = VF_RE.match(nm1)
    mv = VF_RE.match(nm2)
    sh = re.match(r"^shared_[0-9a-f]+(_.*)?$", nm2)
    if mv:
        suffix = mv.group(2) or ""
    elif sh:
        suffix = sh.group(1) or ""
    elif nm2 in ("dtor", "getDTI", "newInstance", "createProperty") or nm2 == ns2.split("::")[-1]:
        suffix = ""
    else:
        suffix = "_" + nm2
    if m1 or nm1.startswith("shared_"):
        base = nm1.split("_")[0] + "_" + nm1.split("_")[1]
        return ns1, base + suffix, ("lp2+lp1slot" if suffix else "lp1_dti")
    return ns1, nm1, "lp1_dti"  # dtor / ctor / getDTI / newInstance / createProperty: LP1's own


def write_outputs(M, F1, F2, names1, names2, struct1, bucket2, stats, slots1, slots2):
    rows, rows_all, rev = [], [], []
    for a, b in sorted(M.m12.items()):
        method, s, sup, c = M.info[a]
        n2 = names2.get(b)
        st1 = struct1.get(a)
        bk = bucket2.get(b, "")
        ns, name, src = lp1_name_for(n2, st1)
        r = {"lp1_address": "0x%08X" % a, "lp2_address": "0x%08X" % b, "name": name, "namespace": ns,
             "method": method, "similarity": "%.3f" % s, "confidence": "%.2f" % c, "band": band(c),
             "support": sup, "bucket": bk, "name_source": src, "lp2_name": ("%s::%s" % n2[:2]) if n2 else "",
             "lp1_name": ("%s::%s" % names1[a][:2]) if a in names1 else "", "apply": "yes" if names_ok(method, c, s) else "no"}
        if r["apply"] == "no" and st1:
            # the pair is not sure enough to carry LP2's meaning, but LP1's own MT structure is true whatever the
            # pair's band (round 1 applied these too)
            r["name"], r["namespace"], r["name_source"], r["apply"] = st1[1], st1[0], "lp1_dti", "yes"
        elif src == "lp1_dti":
            r["apply"] = "yes"
        rows_all.append(r)
        if name and not (a in names1 and not DEFAULT_RE.match(names1[a][1])):
            rows.append(r)  # LP1 names that already exist stay (Ledger's merge decides on conflicts)
        # reverse: LP1 has a real name, LP2 has default or structural only
        n1 = names1.get(a)
        if n1 and not DEFAULT_RE.match(n1[1]) and not n1[1].startswith("FID_conflict") and c >= 0.75:
            q2 = 0 if not n2 else (1 if STRUCT_RE.match(n2[1]) else 2)
            m1 = VF_RE.match(n1[1])
            sem = (m1.group(2) or "").lstrip("_") if m1 else n1[1]
            if q2 < 2 and sem and not STRUCT_RE.match(n1[1]) and n1[1] not in ("dtor", "getDTI", "createProperty"):
                nm, ns2 = sem, n1[0]
                if q2 == 1 and VF_RE.match(n2[1]):
                    nm = "%s_%s" % (n2[1], sem)  # keep LP2's slot number (add_names.py convention)
                    ns2 = n2[0] or n1[0]
                elif q2 == 1:
                    ns2 = n2[0] or n1[0]
                    nm = "%s_%s" % (n2[1], sem)
                rev.append({"lp2_address": "0x%08X" % b, "lp1_address": "0x%08X" % a, "name": nm, "namespace": ns2,
                            "method": method, "similarity": "%.3f" % s, "confidence": "%.2f" % c, "band": band(c),
                            "apply": "yes" if names_ok(method, c, s) else "no",
                            "lp2_current": ("%s::%s" % n2[:2]) if n2 else F2[b].name, "lp1_origin": n1[2]})
    # LP1-only structural names (classes LP2 lacks or functions not matched)
    for a, st in sorted(struct1.items()):
        if a in M.m12 or a in names1:
            continue
        rows.append({"lp1_address": "0x%08X" % a, "lp2_address": "", "name": st[1], "namespace": st[0],
                     "method": "lp1_dti", "similarity": "", "confidence": "0.95" if st[2] >= 8 else "0.90",
                     "band": "high", "support": "", "bucket": "game", "name_source": "lp1_dti", "lp2_name": "",
                     "lp1_name": "", "apply": "yes"})
    # pairs that were read and are wrong (function-map\false_pairs.csv) never come back
    bad = {(r["lp1_address"].lower(), r["lp2_address"].lower()) for r in rd(os.path.join(FM, "false_pairs.csv"))}
    rows, rows_all, rev = ([r for r in t if (r["lp1_address"].lower(), r["lp2_address"].lower()) not in bad] for t in (rows, rows_all, rev))
    rows.sort(key=lambda r: r["lp1_address"])
    cols = ["lp1_address", "lp2_address", "name", "namespace", "method", "similarity", "confidence", "band", "apply",
            "support", "bucket", "name_source", "lp2_name", "lp1_name"]
    wcsv(os.path.join(FM, "lp1_from_lp2.csv"), cols, rows)
    wcsv(os.path.join(FM, "lp1_lp2_pairs.csv"), cols, rows_all)
    wcsv(os.path.join(FM, "lp2_from_lp1.csv"), ["lp2_address", "lp1_address", "name", "namespace", "method", "similarity",
                                                "confidence", "band", "apply", "lp2_current", "lp1_origin"], rev)
    # ready for Ledger's names_merge.py: the names_to_apply.csv / lp1_names.csv layout, apply=yes rows only
    acols = ["address", "kind", "namespace", "name", "confidence", "evidence"]

    def ev1(r):
        if r["method"] == "lp1_dti":
            return "twin: LP1 MT vtables (structural, introducing class + slot)"
        return "twin: %s sim %s conf %s, LP2 %s %s" % (r["method"], r["similarity"], r["confidence"], r["lp2_address"],
                                                     r["lp2_name"] or "(unnamed)")

    wcsv(os.path.join(FM, "lp1_from_lp2_apply.csv"), acols, [
        {"address": r["lp1_address"], "kind": "function", "namespace": r["namespace"], "name": r["name"],
         "confidence": "high" if r["method"] == "lp1_dti" or float(r["confidence"]) >= 0.95 else "medium",
         "evidence": ev1(r)} for r in rows if r["apply"] == "yes"])
    wcsv(os.path.join(FM, "lp2_from_lp1_apply.csv"), acols, [
        {"address": r["lp2_address"], "kind": "function", "namespace": r["namespace"], "name": r["name"],
         "confidence": "high" if float(r["confidence"]) >= 0.95 else "medium",
         "evidence": "twin: %s sim %s conf %s, LP1 %s (%s)" % (r["method"], r["similarity"], r["confidence"],
                                                              r["lp1_address"], r["lp1_origin"])}
        for r in rev if r["apply"] == "yes"])
    # report
    named_before = set(a for a, v in names1.items() if a in F1 and not DEFAULT_RE.match(v[1]))
    named_after = set(named_before) | set(H(r["lp1_address"]) for r in rows if r["name"] and r["apply"] == "yes")
    named_any = set(named_before) | set(H(r["lp1_address"]) for r in rows if r["name"])
    lines = []
    lines.append("LP1 functions %d, LP2 functions %d" % (len(F1), len(F2)))
    lines.append("matched pairs %d (%.1f%% of LP1)" % (len(M.m12), 100.0 * len(M.m12) / len(F1)))
    for k, v in stats.items():
        lines.append("  pass %-15s %d" % (k, v))
    mc = collections.Counter(M.info[a][0] for a in M.m12)
    lines.append("by method: " + ", ".join("%s %d" % kv for kv in mc.most_common()))
    bc = collections.Counter(band(M.info[a][3]) for a in M.m12)
    lines.append("by band: " + ", ".join("%s %d" % kv for kv in bc.most_common()))
    lines.append("LP1 named before %d (%.1f%%), after (apply=yes: high band + LP1 DTI) %d (%.1f%%), incl. medium/low %d (%.1f%%)" % (
        len(named_before), 100.0 * len(named_before) / len(F1), len(named_after), 100.0 * len(named_after) / len(F1),
        len(named_any), 100.0 * len(named_any) / len(F1)))
    sem = sum(1 for r in rows if r["apply"] == "yes" and r["name_source"] in ("lp2", "lp2+lp1slot"))
    lines.append("  of the applied LP1 names: %d carry LP2 meaning (lp2 / lp2+lp1slot), %d are LP1 structure only" % (
        sem, sum(1 for r in rows if r["apply"] == "yes") - sem))
    lines.append("LP2 gains (lp2_from_lp1, apply=yes): %d of %d rows" % (sum(1 for r in rev if r["apply"] == "yes"), len(rev)))
    lines.append("rows lp1_from_lp2 %d (with LP2 name %d, LP1 own DTI name %d); lp2_from_lp1 %d" % (
        len(rows), sum(1 for r in rows if r["name_source"].startswith("lp2")),
        sum(1 for r in rows if r["name_source"] == "lp1_dti"), len(rev)))
    open(os.path.join(SCR, "match_report.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    for l in lines:
        say(l)


def wcsv(path, cols, rows):
    tmp = path + ".tmp"
    with open(tmp, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    os.replace(tmp, path)


if __name__ == "__main__":
    main()
