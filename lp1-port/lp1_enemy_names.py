"""Enemy display names for the death notice and the boss bar (Obit, 2026-11-06). Stdlib only; reads the player's own
LP1 / LP2 files, writes game\\LP2\\nativePC\\lpc\\enemy_names.ini (a generated file, never in git), which the DLL reads
(work\\dll\\src\\ui\\enemy_names.cpp; built-in names are its fallback).

Which class is which Akrid was checked in game (LP2c s104, door spawn + free camera: game\\LP2c\\shots\\obit_id_*.png):
uAk00 Chryatis, uAk09 Dongo, uAk0B Sepia (ground swarm), uAk01 Trilid (flying swarm, s111), uAk0D / uAk0E Akrid Nest (LP2's egg-pod model), uAk40 the s111 boss (LP1
Mission 1's giant armoured Dongo), uAk10 Green Eye (s223; runs on an LP2 uAk20 body). The NAMES are taken from the
player's own text wherever LP1 or LP2 uses them (the regexes below); the script prints where it found each one.
Species neither game writes out (Chryatis, Sepia) and our own words (Akrid Nest, Giant, Falling Rock) stay built-in only.

    python lp1_enemy_names.py [--out game\\LP2\\nativePC\\lpc\\enemy_names.ini] [--dry]
Then relink your copy (work\\scratch\\drift\\relink.py LP2x) or copy the file into game\\LP2x\\nativePC\\lpc.
"""
import argparse, json, os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_mission

LP2_FCORE = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcLp2Xml", "ID_FCORE_EN_PC.arc")
LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")

# (section, key, game, where, regex, how): the name = the regex match, title-cased / singular as `how` says
FROM_TEXT = [
    ("Any", "uAk10", "lp1", 0, r"Green Eye", "as is"),                   # mission title "Green Eye Returns"
    ("LP1", "uAk20", "lp1", 0, r"Green Eye", "as is"),                   # s223: uAk10 on a uAk20 body
    ("LP1", "Human", "lp1", 0, r"Snow Pirates", "singular"),             # "Stronghold Assault -Snow Pirates-"
    ("Any", "uAk01", "lp2", "MsgEventEP0", r"\bTrilid\b", "as is"),     # "We've got something bigger than Trilid"
    ("Any", "uAk09", "lp2", "MsgNickname", r"\bDongo\b", "as is"),      # title "Dongo Jockey"
    ("Any", "uAk40", "lp2", "MsgNickname", r"\bDongo\b", "Giant {}"),   # LP1 Mission 1's giant armoured Dongo
    ("LP2", "Human.Ep1", "lp2", "MsgMyPage", r"\bJungle Pirate\b", "as is"),   # "Jungle Pirate A" (EP1's enemies)
]
COMMENTS = {
    "uAk00": "Chryatis (no LP1 / LP2 text names it: built-in)",
    "uAk0B": "Sepia (built-in)",
    "uAk0D": "Akrid Nest (built-in)", "uAk0E": "Akrid Nest (built-in)",
}
STAGES = ["s223", "s104", "s111"]   # LP1 Missions 0 / 1


def lp2_tables(path):
    """rFlashMessage (MES) files of an ID_FCORE arc -> {table: [English strings]}"""
    out = {}
    for e in mtlib.Arc(path).entries:
        d = e.data
        if d[:4] != b"MES\0":
            continue
        nl = struct.unpack_from("<I", d, 8)[0]
        o = 12 + nl + 1
        while o + 8 <= len(d):
            lang, cnt = struct.unpack_from("<II", d, o)
            o += 8
            strs = []
            for _ in range(cnt):
                ln = struct.unpack_from("<I", d, o)[0]
                strs.append(d[o + 4:o + 4 + ln].decode("utf-8", "replace"))
                o += 4 + ln + 1
            if lang == 1:
                out[e.name.split("\\")[-1]] = strs
    return out


def lp1_strings(n):
    return ["".join(c for c in m if isinstance(c, str)) for m in lp1_mission.msg_file(n)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(LPC, "enemy_names.ini"))
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lp2 = lp2_tables(LP2_FCORE) if os.path.exists(LP2_FCORE) else {}
    lp1 = {}
    names = {}
    for sec, key, game, where, rx, how in FROM_TEXT:
        if game == "lp1":
            if where not in lp1:
                try:
                    lp1[where] = lp1_strings(where)
                except OSError as e:
                    print("LP1 text missing (%s): %s" % (e, key))
                    lp1[where] = []
            src = [("msg_eng_%02d #%d" % (where, i), s) for i, s in enumerate(lp1[where])]
        else:
            src = [("%s #%d" % (where, i), s) for i, s in enumerate(lp2.get(where, []))]
        hit = next(((w, re.search(rx, s, re.I)) for w, s in src if re.search(rx, s, re.I)), None)
        if not hit:
            print("%-10s %-5s not found in %s %s: built-in name stays" % (key, sec, game, where))
            continue
        w, m = hit
        nm = m.group(0)
        nm = " ".join(x[:1].upper() + x[1:] for x in nm.split())
        if how == "singular" and nm.endswith("s"):
            nm = nm[:-1]
        elif "{}" in how:
            nm = how.format(nm)
        names[(sec, key)] = (nm, "%s %s" % (game.upper(), w))
        print("%-10s %-5s %-14s from %s %s" % (key, sec, nm, game.upper(), w))
    # which enemy classes the LP1 Mission 0 / 1 stages place (coverage check)
    for st in STAGES:
        mf = os.path.join(LPC, st, "objset_manifest.json")
        if not os.path.exists(mf):
            continue
        cb = json.load(open(mf))["report"]["counts_by_class"]
        cls = sorted(set(cb.get("Ak", {})) | set(cb.get("Hm", {})))
        print("%s enemies: %s" % (st, ", ".join("%s=%s" % (c, (names.get(("Any", c)) or names.get(("LP1", c)) or
                                                              (COMMENTS.get(c, "built-in / generic"),))[0]) for c in cls)))
    lines = ["; Enemy display names, generated by work\\lp1-port\\lp1_enemy_names.py from this PC's own LP1 / LP2 text.",
             "; Read by the DLL (src\\ui\\enemy_names.cpp): [Any] both games, [LP1] LP1 stages, [LP2] LP2 chapters;",
             "; key = class name (uAk09), Human (enemy soldiers), Human.Ep<N> (LP2 episode N). Edit freely; regenerate to reset."]
    for k, v in sorted(COMMENTS.items()):
        lines.append("; %s = %s" % (k, v))
    for sec in ("Any", "LP1", "LP2"):
        lines.append("[%s]" % sec)
        for (s, k), (nm, w) in sorted(names.items()):
            if s == sec:
                lines.append("%s=%s" % (k, nm))
    text = "\r\n".join(lines) + "\r\n"
    if a.dry:
        print(text)
        return
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    tmp = a.out + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    os.replace(tmp, a.out)   # temp + replace: never writes through a hard link into another copy
    print("wrote %s (%d names)" % (a.out, len(names)))


if __name__ == "__main__":
    main()
