"""LP1 target marks and LP1 mission rank data (Results, 2026-11-08) -> game\\LP2\\nativePC\\lpc\\lp1_marks.json.

python lp1_marks.py [--out <game>\\nativePC\\lpc] [--dry]

LP1's target marks (Chris: "the coins around LP1") are uOm7003 objects: shooting one runs uOm7003::vfunc_63 (LP1
0x008C4090), which after 1 s sets bit userData[1] in cInfoGame +0x2B4 (0x008C3BF0) and removes the mark. Each mission
has a word, one letter per mark (bit n = letter n, 1-based): LP1 table 0x00B581F0, 12 x {u16 count, char* word}:
EXTREME EARTH STORM MIRAGE METEOR AURORA THUNDER TORNADO VOLCANO RAINBOW BLIZZARD STARDUST (mission 0 = s223 places
none). The results screen (uIdResult00, 0x00993ED0) shows one tile per letter: found before (cInfoGame +0x694 +
(level + mission * 0x10) * 2, per mission and difficulty) or found now (+0x2B4). userData[15] = difficulty mask
(1 << level, 0 Easy .. 3 Extreme; 0 = every level; LP1 spawn test 0x009AB110): each level has its own set, and every
level's set spells the whole word across the mission's stages. Our converter (lp1_osf.py) moves the mask to the record's
spare byte +0xB4 and Match's lp1_match.cpp spawns only the current level's set. LP2 has the same class: uOm7003::
vfunc_96 (0x00D49E90) sets bit userData[1] in sInfoManager +0x734 (0x00D48E20) - ours counts there (lp1_marks.cpp).

Output (a new generated file, never Capcom's): per mission the word, its stages (LP1's order, mission_tables.csv),
and the rank data per LP1 level: what the mission holds in our converted ObjSets (enemy records by kind, data posts,
marks) and the score a perfect run would get (`potential`, our LP1 rank formula, see lp1_marks.cpp); per stage the
marks (letter, level mask, position) as our ObjSet_lp1.osf places them.
"""
import argparse, csv, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf"))
import osf

EXE1 = os.path.join(mtlib.ROOT, "source-files", "LP1", "LostPlanetDX10.exe")
TABLES = os.path.join(mtlib.WORK, "structure", "lp1", "mission_tables.csv")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
WORDS_VA, WORDS_N = 0x00B581F0, 12

# our LP1 rank formula (also in lp1_marks.cpp; keep both in step): survival bonus by deaths (LP2's table 0x0162A904:
# 500 200 100 0 then -100 per death), per kill by kind, per data post, per target mark found this run
KILL_PTS = {"Ak": 20, "Hm": 40, "Vs": 100}
POST_PTS, MARK_PTS, SURVIVE = 100, 150, 500


def pe_reader(path):
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    opt = struct.unpack_from("<H", d, pe + 20)[0]
    base = struct.unpack_from("<I", d, pe + 24 + 28)[0]
    secs = []
    for i in range(nsec):
        o = pe + 24 + opt + i * 40
        vsz, vaddr, rsz, raw = struct.unpack_from("<IIII", d, o + 8)
        secs.append((base + vaddr, min(max(vsz, 1), rsz) if rsz else 0, raw))

    def at(va, n):
        for s, sz, raw in secs:
            if s <= va < s + sz:
                return d[raw + va - s: raw + va - s + n]
        raise ValueError("VA %08X not in a section" % va)
    return at


def words():
    at = pe_reader(EXE1)
    out = []
    for i in range(WORDS_N):
        n, p = struct.unpack("<II", at(WORDS_VA + i * 8, 8))
        w = at(p, 16).split(b"\0")[0].decode("ascii")
        if (n & 0xFFFF) != len(w):
            raise ValueError("mission %d: count %d != word %r" % (i, n, w))
        out.append(w)
    return out


def mission_stages():
    out = {}
    for r in csv.DictReader(open(TABLES)):
        if r["table"].startswith("stages:Mission"):
            part = r["table"][len("stages:Mission"):]            # "02", "06_0", "06_1"
            m = int(part.split("_")[0])
            sub = int(part.split("_")[1]) if "_" in part else 0
            out.setdefault(m, []).append(((sub, int(r["index"])), r["name"].replace("Stage", "s").lower()))
    return {m: [s for _, s in sorted(v)] for m, v in out.items()}


def stage_records(lpc, stage):
    p = os.path.join(lpc, stage, "ObjSet_lp1.osf")
    if not os.path.exists(p):
        return None
    return osf.to_json(open(p, "rb").read())["sets"]


def mask_of(r):
    pad = r.get("_padB4") or ""
    m = int(pad[:2], 16) if pad else 0
    return m


def on_level(mask, level):
    return mask == 0 or bool(mask & (1 << level))


def is_enemy(kind, r):
    """an enemy you can kill: an enemy think (cThinkEmHm.. / cThinkEmAk.. / cThinkEmVs..); empty VS you can board,
    squad NPCs and the VS pilot templates (groups 98 / 99) don't count"""
    if r.get("group", 0) in (98, 99):
        return False
    think = (r.get("control") or {}).get("think") or ""
    return isinstance(think, str) and think.startswith("cThinkEm") and r["unit"].get("enable", 1) == 1


def build(lpc):
    ws = words()
    ms = mission_stages()
    out = {"tool": "work\\lp1-port\\lp1_marks.py (Results 2026-11-08)", "formula": {
        "survive": SURVIVE, "kill": KILL_PTS, "post": POST_PTS, "mark": MARK_PTS,
        "deaths": "500 200 100 0, then -100 per death"}, "missions": {}, "stages": {}}
    for m, sts in sorted(ms.items()):
        if m >= len(ws):
            continue
        mi = {"word": ws[m], "stages": sts, "first": sts[0], "levels": []}
        per = [{"Ak": 0, "Hm": 0, "Vs": 0, "posts": 0, "marks": 0, "letters": 0} for _ in range(4)]
        seen_lv = [set() for _ in range(4)]
        for st in sts:
            sets = stage_records(lpc, st)
            if sets is None:
                continue
            marks = []
            for r in sets["Om"]:
                cls = r["unit"]["class"]
                if cls == "uOm7003":
                    marks.append({"letter": r["userData"][1], "mask": mask_of(r),
                                  "pos": [round(x, 1) for x in r["position"]], "id": r.get("id")})
            out["stages"][st] = {"mission": m, "marks": marks}
            # stages of one LP1 pack overlap (s105 / s106 hold the same records): count each record once per mission
            def fresh(k, r):
                key = (k, r["unit"]["class"], r.get("id"), tuple(round(x) for x in r["position"]))
                if key in seen:
                    return False
                seen.add(key)
                return True
            for lv in range(4):
                c = per[lv]
                seen = seen_lv[lv]
                for k in ("Hm", "Vs", "Ak"):
                    c[k] += sum(1 for r in sets[k] if on_level(mask_of(r), lv) and is_enemy(k, r) and fresh(k, r))
                c["posts"] += sum(1 for r in sets["Om"] if r["unit"]["class"] == "uOm7100" and on_level(mask_of(r), lv)
                                  and fresh("Om", r))
                c["marks"] += sum(1 for x in marks if on_level(x["mask"], lv)
                                  and fresh("Om", {"unit": {"class": "uOm7003"}, "id": x["id"], "position": x["pos"]}))
                for x in marks:
                    if on_level(x["mask"], lv) and 0 < x["letter"] < 16:
                        c["letters"] |= 1 << x["letter"]
        for lv in range(4):
            c = per[lv]
            pot = SURVIVE + sum(KILL_PTS[k] * c[k] for k in KILL_PTS) + POST_PTS * c["posts"] + MARK_PTS * len(ws[m])
            full = all(c["letters"] & (1 << i) for i in range(1, len(ws[m]) + 1))
            mi["levels"].append(dict(c, potential=pot, all_letters_placed=full))
        out["missions"][str(m)] = mi
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    j = build(a.out)
    for m, mi in j["missions"].items():
        lv = mi["levels"][1]
        print("mission %2s %-9s %-34s Normal: marks %d letters %s, Hm %d Ak %d Vs %d posts %d, potential %d" % (
            m, mi["word"], " ".join(mi["stages"]), lv["marks"], "all" if lv["all_letters_placed"] else "MISSING",
            lv["Hm"], lv["Ak"], lv["Vs"], lv["posts"], lv["potential"]))
    if not a.dry:
        p = os.path.join(a.out, "lp1_marks.json")
        with lpcio.open(p, "w", encoding="utf-8") as f:
            json.dump(j, f, indent=1)
        print("wrote", p)


if __name__ == "__main__":
    main()
