"""LP1 objectives for our Tab scoreboard and Start menu (Brief, 2026-11-07). Stdlib only.

    python lp1_objectives.py [--out game\\LP2\\nativePC\\lpc\\lp1_objectives.json] [--dry]

Reads the player's own LP1 files (source-files\\LP1: LostPlanetDX10.exe + message\\mes_usa\\msg_eng_00.msg / _02.msg,
read only) and lpc\\<stage>\\mission.json (lp1_mission.py), writes ONE generated file (never in git: it holds LP1 text):
  lpc\\lp1_objectives.json   per mission: LP1's own PDA text (title, "Mission Objectives", "Destination", "Other")
                            per stage:   the objective steps our runtime advances (src\\lp1\\lp1_objectives.cpp)

What LP1 itself has (LP1 exe, notes\\engine\\lp1.md "Objectives"):
  - Its PDA (uIdPda00, page draw 0x00988ED0) shows per MISSION, not per stage: "Mission Objectives" (4 lines),
    "Destination" (1 line), "Other" (4 lines). The ids come from the table at 0x00C1AF58: 12 missions x 9 u16, each an
    index added to 0x1A4 in msg_eng_00 (-1 = empty). Mission = (g_curStageWord >> 20) & 0xF. Mission 0 (the prologue,
    s223) draws nothing. Mission 7 outside stage 0x132 uses fixed indices 0x69..0x6D instead (only a destination +
    "Other"; coded in 0x00988ED0, mirrored below).
  - Mission titles: msg_eng_00 0x154 + table 0x00C1B548[m] (= #359 + m; uIdMissionSelect00).
  - LP1 never advances an objective during a mission: no "objective updated" text exists. So the STEPS below are ours:
    short lines we wrote from what LP1's radio says at that point (the radio line is copied in at convert time as the
    step's "radio" context, from the player's own msg_eng_02), advanced by LP1's own flags / zones / boss / clear.

Intermission rundown (Brief, 2026-11-08; Chris: "have the intermission rundowns in objectives, also on Tab"):
  LP1's intermission screen between missions (uIdInterMission00, text draw 0x0095AD60) shows "Mission NN" (sprite
  digits, mission = g_curStageWord >> 20 & 0xF at the InterMissionNN row) and the SAME 9 lines from the table
  0x00C1AF58 under the headings Mission Objectives / Destination / Other (headings are art; their words are
  msg_eng_00 #422 / #423 / #425). Checked against real LP1 (game\\LP1o, InterMission01 -> "Mission 01", Akrid Hive).
  So "languages" below carries every language LP1 ships (message\\mes_<xxx>\\msg_<lang>_00.msg): titles, headings and
  the rundown per mission; the DLL picks the player's ([General] Language). InterMission01..11 = missions 1..11; the
  prologue (mission 0) has none.

Step conditions (evaluated by lp1_objectives.cpp every 0.25 s while the stage's mission data is loaded):
  {"flag": [kind, no]}   LP1 flag set (mission.h KIND numbering: 8..23 = mission[0..15]; 16 = radio bits [8])
  {"zone": "h3"}         that AreaHit (h) / AreaSet (s) zone has fired
  {"clear": 1}           mission clear (mission [7] bit 0x1)
  {"bosses_down": 1}     every boss of the stage was seen alive and is down now
  {"any": [...]} / {"all": [...]}
  "show" = when the row appears (missing = from the start), "done" = when it is ticked. The current objective is the
  first shown, not done, not optional row. A ticked row stays ticked until the stage loads again.
"""
import argparse, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib, lp1_mission

LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
PDA_TABLE = 0x00C1AF58      # 12 x 9 u16 (uIdPda00 page 0x00988ED0)
PDA_BASE = 0x1A4            # msg_eng_00 index base of that page
M7_OTHER = [-1, -1, -1, -1, 0x69, 0x6A, 0x6B, 0x6C, 0x6D]   # mission 7, stage != 0x132 (0x00988ED0)
TITLE_BASE = 0x154          # uIdMissionSelect00: 0x154 + table 0x00C1B548[m]
TITLE_TABLE = 0x00C1B548

# Our objective steps (text = ours; "msg" = the LP1 radio line it is based on, copied in at convert time).
STEPS = {
    "s223": [
        dict(text="Follow your squad leader", msg=0,
             done={"any": [{"flag": [14, 2]}, {"flag": [13, 16]}, {"flag": [13, 1]}]}),
        dict(text="Kill the Akrid", msg=4, show={"flag": [13, 16]},
             done={"any": [{"flag": [14, 1]}, {"flag": [13, 1]}, {"flag": [13, 10]}]}),
        dict(text="Activate the data post to find B Platoon's rendezvous point", msg=3,
             show={"any": [{"flag": [14, 1]}, {"zone": "h12"}]},
             done={"any": [{"flag": [13, 1]}, {"flag": [13, 27]}, {"flag": [13, 10]}]}),
        dict(text="Survive the giant Akrid", show={"flag": [13, 1]},
             done={"flag": [13, 10]}),
        dict(text="Split up and regroup at the rendezvous point", msg=7, show={"flag": [13, 10]},
             done={"any": [{"flag": [13, 6]}, {"flag": [13, 23]}, {"clear": 1}]}),
        # End0 2026-11-08: boarding doesn't end Mission 0 (real LP1): the gate rises (13/8), you drive out through it
        # (h23 13/19) and the mission ends when Green Eye's script 12 reaches you (cmd 0x10 = requestMissionClear).
        dict(text="Get in a Vital Suit", msg=10, show={"any": [{"flag": [13, 6]}, {"flag": [13, 23]}]},
             done={"any": [{"flag": [13, 8]}, {"clear": 1}]}),
        dict(text="Move out through the gate", show={"flag": [13, 8]},
             done={"any": [{"flag": [13, 19]}, {"clear": 1}]}),
        dict(text="Intercept the Green Eye", msg=10, show={"flag": [13, 19]},
             done={"clear": 1}),
    ],
    "s104": [
        dict(text="Make your way through the frozen city", msg=45,
             done={"any": [{"zone": "h3"}, {"zone": "h4"}, {"zone": "h6"}, {"zone": "h5"}, {"zone": "h8"}]}),
        dict(text="Activate the data post", msg=58, optional=True, show={"zone": "h2"},
             done={"any": [{"flag": [16, 0]}, {"flag": [16, 1]}]}),
        dict(text="Find the entrance to the Akrid hive", show={"any": [{"zone": "h3"}, {"zone": "h4"}, {"zone": "h6"},
                                                                    {"zone": "h5"}, {"zone": "h8"}]},
             done={"clear": 1}),
    ],
    "s111": [
        dict(text="Push through the Akrid hive", msg=50,
             done={"any": [{"zone": "h2"}, {"zone": "s0"}, {"bosses_down": 1}, {"clear": 1}]}),
        dict(text="Defeat {boss}", show={"any": [{"zone": "h2"}, {"zone": "s0"}]},
             done={"any": [{"bosses_down": 1}, {"clear": 1}]}),
        dict(text="Clear out the hive", show={"any": [{"bosses_down": 1}, {"clear": 1}]},
             done={"clear": 1}),
    ],
}
BOSS_NAMES = {"uAk40": "the Giant Dongo", "uAk10": "Green Eye"}   # fallback when lpc\\enemy_names.ini has no name
PROPER = ("Green Eye",)                                             # names without "the"


def boss_name(cls):
    """lpc\\enemy_names.ini (lp1_enemy_names.py, the player's own text) [LP1] / [Any] -> 'the Giant Dongo'"""
    names, sec = {}, ""
    try:
        for ln in open(os.path.join(LPC, "enemy_names.ini"), encoding="utf-8", errors="replace"):
            ln = ln.strip()
            if ln.startswith("["):
                sec = ln.strip("[]")
            elif "=" in ln and not ln.startswith(";") and sec in ("Any", "LP1"):
                k, v = ln.split("=", 1)
                if sec == "LP1" or k.strip() not in names:
                    names[k.strip()] = v.strip()
    except OSError:
        pass
    n = names.get(cls)
    if not n:
        return BOSS_NAMES.get(cls, "the boss")
    return n if n in PROPER else "the " + n


LANGS = {"eng": "mes_usa", "fra": "mes_fra", "ger": "mes_ger", "ita": "mes_ita", "spa": "mes_spa", "jpn": "mes_jpn",
         "kra": "mes_kra"}


def msg_dirs():
    """message folders: the player's LP1 nativePC (game\\LP1ref, read only) first, then source-files\\LP1"""
    out = []
    for root in (os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "message"), os.path.join(lp1_mission.SRC1, "message")):
        if os.path.isdir(root):
            out.append(root)
    return out


def read_msg(path):
    """MSG1 file -> list of messages (cells), as lp1_mission.msg_file"""
    d = open(path, "rb").read()
    if d[:4] != b"MSG1":
        raise ValueError("not MSG1: " + path)
    hdr = struct.unpack_from("<I", d, 4)[0]
    out, cur = [], []
    for o in range(hdr, len(d) - 5, 6):
        c, g, w = struct.unpack_from("<3H", d, o)
        if w == 0x0400:
            if c == 1:
                out.append(cur)
                cur = []
            else:
                cur.append((c, g))
        else:
            cur.append(chr(c))
    return out


def text_of(msg):
    """MSG1 cells -> one line (new lines -> spaces, control codes dropped)"""
    out = ""
    for c in msg:
        if isinstance(c, str):
            out += c
        elif c[0] == 3:
            out += " "
    return " ".join(out.split())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(LPC, "lp1_objectives.json"))
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    pe = mtlib.PE(mtlib.LP1_EXE)
    sysmsg = lp1_mission.msg_file(0)
    radio = lp1_mission.msg_file(2)

    def m0(i):
        return text_of(sysmsg[i]) if 0 <= i < len(sysmsg) else ""

    tab = pe.raw(PDA_TABLE, 12 * 18)
    ttab = pe.raw(TITLE_TABLE, 12 * 2)
    if not tab or not ttab:
        sys.exit("LP1 exe tables not found (is source-files\\LP1\\LostPlanetDX10.exe the Steam build?)")
    missions = {}
    for m in range(12):
        ids = [x if x != 0xFFFF else -1 for x in struct.unpack_from("<9H", tab, m * 18)]

        def lines(idx):
            return " ".join(t for t in (m0(PDA_BASE + i) for i in idx if i >= 0) if t)
        title = m0(TITLE_BASE + struct.unpack_from("<H", ttab, m * 2)[0])
        e = dict(title=title, objective="" if m == 0 else lines(ids[0:4]),
                 destination="" if m == 0 else lines(ids[4:5]), other="" if m == 0 else lines(ids[5:9]),
                 source="LP1 PDA: msg_eng_00 0x%X + table 0x%08X[%d]" % (PDA_BASE, PDA_TABLE, m))
        if m == 7:
            e["other_stages"] = dict(destination=lines(M7_OTHER[4:5]), other=lines(M7_OTHER[5:9]), except_stage="s132")
        if m == 0:
            e["note"] = "LP1's PDA shows no objective text for mission 0 (the prologue)"
        missions[str(m)] = e
    languages = {}
    for code, folder in LANGS.items():
        path = next((os.path.join(r, folder, "msg_%s_00.msg" % code) for r in msg_dirs()
                     if os.path.exists(os.path.join(r, folder, "msg_%s_00.msg" % code))), None)
        if not path:
            continue
        sm = read_msg(path)

        def t(i, sm=sm):
            return text_of(sm[i]) if 0 <= i < len(sm) else ""
        ms = {}
        for m in range(12):
            ids = [x if x != 0xFFFF else -1 for x in struct.unpack_from("<9H", tab, m * 18)]

            def ln(idx, t=t):
                return " ".join(x for x in (t(PDA_BASE + i) for i in idx if i >= 0) if x)
            ms[str(m)] = dict(title=t(TITLE_BASE + struct.unpack_from("<H", ttab, m * 2)[0]),
                              objective="" if m == 0 else ln(ids[0:4]), destination="" if m == 0 else ln(ids[4:5]),
                              other="" if m == 0 else ln(ids[5:9]))
        languages[code] = dict(headings=dict(objectives=t(PDA_BASE + 2), destination=t(PDA_BASE + 3),
                                             data_posts=t(PDA_BASE + 4), other=t(PDA_BASE + 5)),
                               missions=ms, source=os.path.relpath(path, mtlib.ROOT))
    stages = {}
    for st in sorted(os.listdir(LPC)):
        mf = os.path.join(LPC, st, "mission.json")
        if not (st.startswith("s") and os.path.exists(mf)):
            continue
        mj = json.load(open(mf, encoding="utf-8"))
        mno = mj.get("mission", -1)
        bosses = [b["cls"] for b in mj.get("bosses", [])]
        if st in STEPS:
            steps = []
            for s in STEPS[st]:
                s = dict(s)
                s["ours"] = True
                if "{boss}" in s["text"]:
                    s["boss_class"] = bosses[0] if bosses else ""
                    s["text"] = s["text"].replace("{boss}", boss_name(s["boss_class"]))
                if "msg" in s:
                    no = s.pop("msg")
                    s["radio"] = text_of(radio[no]) if 0 <= no < len(radio) else ""
                    s["radio_ref"] = "msg_eng_02 #%d" % no
                steps.append(s)
            how = "hand-written steps (lp1_objectives.py STEPS)"
        else:   # generic: LP1's destination, then the bosses, then the clear
            dest = missions.get(str(mno), {}).get("destination", "")
            if mno == 7 and st != "s132":
                dest = missions["7"]["other_stages"]["destination"]
            steps = []
            for b in bosses:
                steps.append(dict(text="Defeat " + boss_name(b), boss_class=b, ours=True,
                                  done={"any": [{"bosses_down": 1}, {"clear": 1}]}))
            steps.append(dict(text=("Make for the destination: " + dest) if dest else "Make your way through the area", ours=True,
                              done={"clear": 1}))
            how = "generic (destination + bosses + clear)"
        stages[st] = dict(mission=mno, steps=steps, how=how)
    out = dict(generated_by="work\\lp1-port\\lp1_objectives.py",
               note="Generated from this PC's own LP1 files: never commit. Read by src\\lp1\\lp1_objectives.cpp.",
               language="English (msg_eng)", missions=missions, stages=stages,
               languages=languages)   # Brief 2026-11-08: the intermission rundown in every language LP1 ships
    for m, e in missions.items():
        print("mission %2s %-24s objective %3d chars, destination %r" % (m, e["title"], len(e["objective"]), e["destination"]))
    for st in ("s223", "s104", "s111"):
        if st in stages:
            print("%s: %s" % (st, " | ".join(s["text"] for s in stages[st]["steps"])))
    print("%d stages; rundown languages: %s" % (len(stages), ", ".join(languages)))
    if not a.dry:
        if os.path.exists(a.out):
            lpcio.copy2(a.out, a.out + ".bak")
        with lpcio.open(a.out, "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1, ensure_ascii=False)
        print("wrote", a.out)


if __name__ == "__main__":
    main()
