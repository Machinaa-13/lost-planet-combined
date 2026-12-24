"""Rebuild ALL of nativePC\\lpc (every generated LP1 / LPC file the game loads) from a player's own LP1 + LP2 installs,
with one command (BuildAll, 2026-12-04). Notes: notes\\shell.md "build_all". Python 3.10+ and numpy (Pillow optional).

  python lp1-port\\build_all.py --lp1 <LP1 install> --lp2 <LP2 game folder> --out <game folder>\\nativePC\\lpc
                               [--stages all|m0m1] [--resume] [--work <dir>] [--inputs <dir>]
  options: --only osf,walk (redone) / --skip demo   step names (--list shows them)   --dry-run   the plan only
           --compare <lpc>   after the build (or alone with --compare-only): file-by-file hash compare of --out
                             against <lpc>; report in <work>\\compare.txt / .json
           --fresh           empty --out and the work folder first (a non-empty --out is refused without --resume)

--lp1   an LP1 install (LostPlanetDX10.exe + nativePC\\ZZPack1, ZZPack2, message, movie), or a flat folder like
        source-files\\LP1 (stage / mission packs + core*.arc + the exe + message\\; no cut-scenes, no menu videos then)
--lp2   the LP2 game folder (LP2DX11.exe, wrapped or unwrapped, + nativePC\\). Only read.
--out   where the files go: <game folder>\\nativePC\\lpc. Never Chris's game\\LP2 (refused).
--work  scratch for this build (default: <out>\\..\\..\\lpc_build): LP2 archives unpacked here (lp2src\\), the
        converters' caches (side\\), logs\\, progress.json. Delete it after a good build if you need the space.
--inputs  optional non-game inputs (the dev team's shared-inputs layout: mirror_faces\\<stage>\\...). Without it
        the steps that need one are skipped with a warning (see INPUT-FREE FALLBACKS below).

How it works. Every converter runs unchanged in its own Python process under lpc_sandbox.py, which maps the paths the
converters were written against onto the given folders:
  <root>\\game\\LP2\\nativePC\\lpc  -> --out          <root>\\game\\LP2    -> --lp2
  <root>\\source-files\\LP2       -> <work>\\lp2src  (the LP2 archives the converters read, copied from --lp2 and
                                     unpacked the way ARCtool does: <entry path>.<type id hex>)
  <root>\\source-files\\LP1 / game\\LP1ref -> --lp1   D:\\Steam\\...\\Lost Planet 2 / lost planet extreme condition
                                     -> --lp2 / --lp1 (any other D:\\Steam path is refused)
  --lp1 may be the LP1 folder in a Steam library: it is only read, and writes under it are refused. --lp2 and --out
  must not lie in a steamapps folder (--out is written; --lp2 is the game folder it belongs to).
  work\\scratch (the converters' dev caches) -> <work>\\side;  shared-inputs -> --inputs (or nothing)
  anything else under <root>\\game or <root>\\source-files: denied (looks missing; reported per step)
Writes go only to --out and --work. <root> = the folder above this checkout's work folder; nothing there needs to
exist (our XFS / OSF libraries come from <root>\\tools\\xfs|osf when there, else from git's work\\xfs, work\\osf).

Resumable: <work>\\progress.json, one entry per (step, stage); --resume skips entries that finished OK. Between two
entries it stops cleanly (exit 3) when a STOP file exists: <work>\\STOP, or work\\STOP of this checkout / the project.
Exit code: 0 all OK, 1 some steps failed (listed at the end; warnings = optional steps), 2 bad arguments / inputs,
3 stopped.

INPUT-FREE FALLBACKS (inputs the dev build had that a tester does not):
  mirror floors s222 / s223  lp1_mirror.py build needs room captures from our running game (shared-inputs\\
                             mirror_faces); without --inputs the floors stay matte (LP2's template cube): skipped
  crumble motion             lp1_crumble.py uses LP1 recordings (lp1-port\\crumble_data, git-ignored) when present,
                             else its deterministic APPROXIMATE break (the normal tester path)
  LP1 chapter pictures       chapter_pictures.py takes LP1 title-movie frames from work\\scratch\\thermal\\ref (dev
                             only); without them LP1 stages show the menu placeholder (LP2 pictures are made)
"""
import argparse, hashlib, json, os, re, shutil, struct, subprocess, sys, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)                  # this checkout's work folder
ROOT = os.path.dirname(WORK)                  # what the converters call mtlib.ROOT
DEV = r"D:\Lost Planet Combined"              # the dev PC's project folder (guards only)
GAME_LPC = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc")     # the path the converters compute (virtual)
GAME_NAT = os.path.join(ROOT, "game", "LP2", "nativePC")

# LP1 campaign order (convert_all.ORDER: work\structure\lp1\mission_tables.csv), s223 last
ORDER = ("104 111 102 105 106 121 124 123 131 201 202 204 205 211 112 113 221 222 224 132 151 141 "
         "401 402 501 502 413 411 412 601 602 603 611 612 621 622 223").split()
ALL = ["s" + s for s in ORDER]
M0M1 = ["s104", "s111", "s223"]
# per-stage extras the dev game has for Missions 0-3 only (doors, effects, LP1 look / interiors): the same set here
MIS03 = ["s102", "s104", "s105", "s106", "s111", "s121", "s123", "s124", "s223"]   # = lp1_look_fit.json's stages
DOOR_STAGES = ["s102", "s104", "s105", "s111", "s123", "s124", "s223"]
# effects: Missions 2-3 first, then s223 s111 s104 (the order of the dev game's last runs: shared lists are last-wins)
FX_STAGES = ["s102", "s105", "s106", "s121", "s123", "s124", "s223", "s111", "s104"]
SQUAD = ["s223"]
AREA = "aArea_1_08"
LPC = GAME_LPC        # shorthand for converters whose --out is required: pass the virtual path, the sandbox maps it


def P(*a):
    return os.path.join(*a)


# ------------------------------------------------------------------ the steps
# (name, scope, script (relative to the work folder) or "module:function", args, stages, why)
#   scope "stage": once per stage (args = function of the stage); "set": once for the given stages (args gets the
#   list); "once": once. stages: None = every selected stage, else that list (intersected with the selection).
#   Order = install.py's ranks (stage_mod/build_stage -> env_mod -> lp1_doors -> others -> lp1_char -> demos -> fx)
#   inside convert_all.py's per-stage chain (osf -> walk -> scenery -> walk2 -> env -> sound -> stages -> mission).
def _stage_args(flag):
    return lambda ss: [flag] + ss


STEPS = [
    # --- per stage: the walk / scenery / environment / sound / mission chain (convert_all.py)
    ("osf", "stage", "lp1-port/lp1_osf.py", lambda s: [s, "--probe", "all"], None,
     "objects / enemies: ObjSet_lp1.osf, AreaSet_lp1.asl, lp1_units.arc, objset_manifest.json, probe\\"),
    ("walk", "stage", "lp1-port/build_stage.py", lambda s: ["--stage", s], None,
     "textures, SBC collision, Havok floor (LP1 MOPP), nav mesh, ScrList / InitPos, walk tables"),
    ("scenery", "stage", "lp1-port/stage_mod.py", lambda s: ["--stage", s, "--area", AREA], None,
     "scenery MOD, baked lightmaps (point lights, deep snow, LOD cull), Scr scheduler, visible tables"),
    ("walk2", "stage", "lp1-port/build_stage.py", lambda s: ["--stage", s], None,
     "again: copies scenery's visible table into the walk+visible tables"),
    ("env", "stage", "lp1-port/env_mod.py", lambda s: ["--stage", s, "--area", AREA], None,
     "fog / lights / weather schedulers, redirect_env*_<s>.txt (the tables Warp loads)"),
    ("sound", "stage", "lp1-port/lp1_sound.py", lambda s: [s, "--force"], None,
     "music, ambience, seg zones, reverb, redirect_sound_<s>"),
    ("stages", "once", "lp1-port/batch_mod:write_stage_list", [], None, "stages.txt (Warp's / the menu's stage list)"),
    ("mission", "stage", "lp1-port/lp1_mission.py", lambda s: [s], None,
     "mission.json, mission\\AreaSet_none.asl (+ .sbc), redirect_mission_<s>"),
    # --- characters before the squad: lp1_squad points the leader at lpc\char\hm44 only when it exists
    ("char", "once", "lp1-port/lp1_char.py", ["build"], None, "LP1 character models on LP2's skeleton"),
    # --- after env (env_mod rewrites redirect_env_full_<s>.txt; doors append to it)
    ("doors", "set", "lp1-port/lp1_doors.py", lambda ss: ss, DOOR_STAGES,
     "LP1-only doors / objects as scenery stand-ins, flipbooks (lp1_iris), doors.txt"),
    # --- the rest (install.py rank 50), in dependency order
    ("squad", "set", "lp1-port/lp1_squad.py", lambda ss: ss, SQUAD, "Wayne's squad (uCtrlNpc humans)"),
    ("grapple", "stage", "lp1-port/lp1_grapple.py", lambda s: [s], SQUAD, "grapple links in the nav mesh"),
    ("squadnav", "stage", "lp1-port/lp1_squadnav.py", lambda s: [s], SQUAD, "the squad's walk graph (reads grapple)"),
    ("events", "once", "lp1-port/lp1_events.py", [], None, "lp1_events.json (real-time events, NPC scripts)"),
    ("voice", "once", "lp1-port/lp1_voice.py", ["--force"], None, "radio voices, SE banks, cues (needs sound, mission)"),
    ("ak10_model", "once", "lp1-port/lp1_ak10_model.py", ["build"], ["s223"], "uAk10 (Green Eye) model + motions"),
    ("ak10", "once", "lp1-port/lp1_ak10.py", [], ["s223"], "s223 uAk10 ObjSets (needs squad, osf, ak10_model)"),
    ("ak10_foot", "once", "lp1-port/lp1_ak10_foot.py", [], ["s223"], "the Green Eye's foot shapes"),
    ("crumble", "set", "lp1-port/lp1_crumble.py", lambda ss: ["all"] + ss, ["s223", "s104"],
     "break / collapse flipbooks + effects (reads doors.txt)"),
    ("crumble_live", "set", "lp1-port/lp1_crumble.py", lambda ss: ["live"] + ss, ["s223"], "live-Havok link pieces"),
    ("hazard", "set", "lp1-port/lp1_hazard.py", lambda ss: ss, ["s124"], "invisible damage zones"),
    ("spin", "set", "lp1-port/lp1_spin.py", lambda ss: ss, ["s123"], "windmill rotor flipbooks"),
    ("interior", "set", "lp1-port/lp1_interior.py", _stage_args("--stage"), MIS03, "interior grids / filters"),
    ("look", "set", "lp1-port/lp1_look.py", _stage_args("--stage"), MIS03, "LP1 look curves per stage"),
    # (its default s223 s104 s111: a bank shared by stages is packed under the first stage that has it)
    ("unitsfx", "once", "lp1-port/lp1_unitsfx.py", [], M0M1, "unit sounds: footsteps, class banks"),
    ("doorsfx", "once", "lp1-port/lp1_doorsfx.py", [], ["s223"], "s223 door SE banks"),
    ("drips", "once", "lp1-port/lp1_drips.py", [], ["s111"], "s111 water drips as sound emitters"),
    ("se3d", "once", "lp1-port/lp1_se3d.py", [], M0M1, "positional SE banks"),
    ("audit", "once", "lp1-port/lp1_audit.py", [], ["s104"], "s104 roof Akrid entrance effects + SE bank"),
    ("wp03", "once", "lp1-port/lp1_wp03.py", [], None, "LP1 Energy Gun textures / effects / sounds"),
    ("casing", "once", "lp1-port/lp1_casing.py", [], None, "cartridge-case models"),
    ("toughness", "once", "lp1-port/lp1_toughness.py", [], None, "enemy toughness table"),
    ("loadout", "once", "lp1-port/lp1_loadout.py", [], None, "LP1's start loadout per mission / stage (Loadout1)"),
    ("marks", "once", "lp1-port/lp1_marks.py", [], None, "target marks + mission rank data"),
    ("objectives", "once", "lp1-port/lp1_objectives.py", [], None, "objectives for the Tab / Start screens"),
    ("hints", "once", "lp1-port/lp1_hints.py", [], None, "LP1 hint screens"),
    ("postarrow", "once", "lp1-port/lp1_postarrow.py", [], None, "LP1 arrow to the next data post (PostArrow)"),
    ("hudart", "once", "lp1-port/lp1_hud.py", [], None, "LP1's classic HUD: pictures + tables (HudArt)"),
    ("intermission", "once", "lp1-port/lp1_intermission.py", [], None, "InterMission picture"),
    ("enemy_names", "once", "lp1-port/lp1_enemy_names.py", [], None, "enemy display names"),
    ("vs08", "once", "lp1-port/lp1_vs08.py", [], None, "the squad leader's VS (uVs08 on uVs00)"),
    ("vs00", "once", "lp1-port/lp1_vs08.py", ["--model", "vs00"], None, "LP1's own vs00"),
    ("vs05", "once", "lp1-port/lp1_vs08.py", ["--model", "vs05"], None, "LP1's uVs05"),
    ("vs04", "once", "lp1-port/lp1_vs08.py", ["--model", "vs04"], None, "LP1's uVs04"),
    ("vse3", "once", "lp1-port/lp1_vs08.py", ["--model", "vse3"], None, "LP1's uVsE3"),
    ("vsboard", "once", "lp1-port/lp1_vsboard.py", ["--out", LPC], None, "VS entry motions"),
    ("wademot", "once", "lp1-port/lp1_wademot.py", [], None, "Wayne's deep-snow walk motions"),
    ("leadermot", "once", "lp1-port/lp1_leadermot.py", [], ["s223"], "the squad leader's gestures"),
    ("wiremot", "once", "lp1-port/lp1_wiremot.py", [], None, "the wire pirates' LP1 motion (Pirate2)"),
    ("basemaps", "once", "lp1-port/lp1_basemaps.py", ["--out", LPC], None, "per-placement base maps"),
    ("boss", "once", "lp1-port/lp1_boss.py", [], ["s111"], "s111 boss arena rocks / skins"),
    ("akrid", "once", "lp1-port/lp1_akrid.py", ["build"], None, "LP1's own Akrid looks"),
    # Kit2 2026-12-05: data steps main's install runs (install.log 20261205-175818) that the kit had no step for;
    # install.py rank 50 in its order (akspec, fxtwin, postfx, ak0b_ai, akrid_ai; ak40_fx is rank 82: last). No --out:
    # each defaults to game\\LP2\\nativePC(\\lpc), which the sandbox maps to --out.
    ("akspec", "once", "lp1-port/lp1_akspec.py", [], None, "LP1 Akrid sheen: spec cube + redirect table"),
    ("fxtwin", "once", "lp1-port/lp1_fxtwin.py", [], None, "LP1 unit effect twins (lpc\\fx\\twin)"),
    ("postfx", "once", "lp1-port/lp1_postfx.py", [], None, "LP1 data post idle glow (lpc\\fx\\unit)"),
    ("ak0b_ai", "once", "lp1-port/lp1_ak0b_ai.py", [], None, "LP1 Akrid AI incl. uAk0b (akrid_think.bin)"),
    ("akrid_ai", "once", "lp1-port/lp1_akrid_ai.py", [], None, "LP1 Akrid AI scripts (akrid_think.bin)"),
    ("routenodes", "once", "lp1-port/lp1_routenodes.py", [], None, "LP1 marked route nodes (route_nodes.bin, Squad7)"),
    ("snowmound", "once", "lp1-port/snow_mound.py", [], None, "snow-coloured dig mounds"),
    ("objfmt", "once", "lp1-port/qa_objfmt.py", [], None, "unit textures LP2's object shader can draw"),
    ("objmask", "once", "lp1-port/qa_objmask.py", [], None, "LP1's real object mask textures"),
    ("devroom", "once", "lp1-port/dev_room.py", [], None, "the dev room (our own test level)"),
    ("upperbody", "once", "motion/upper_body.py", [], None, "upper-body swap motions + redirect_motion.txt"),
    # (no --lp1: with it menu_music adds every unused LP1 music archive track (31 more); the dev game has none)
    ("menumusic", "once", "menu-music/menu_music.py", [], None, "menu music pool"),
    ("radarmaps", "once", "ui-assets/radar_maps.py", [], None, "hold-Tab map pictures"),
    ("missionmap", "once", "ui-assets/mission_map.py", [], None, "campaign world map"),
    ("chapters", "once", "ui-assets/chapter_pictures.py", [], None, "chapter pictures (needs stages.txt)"),
    ("movies", "once", ":copy_movies", [], None, "LP1 menu videos titlemenu1-3.wmv (plain copy)"),
    ("mirror_s222", "once", "lp1-port/lp1_mirror.py", ["build", "--stage", "s222"], ["s222"],
     "s222 mirror cubes (OPTIONAL: needs --inputs mirror_faces)"),
    ("mirror_s223", "once", "lp1-port/lp1_mirror.py", ["build", "--stage", "s223"], ["s223"],
     "s223 mirror cubes (OPTIONAL: needs --inputs mirror_faces)"),
    # --- cut-scenes (install.py ranks 70..75)
    ("demo_scenery_d22x00", "once", "lp1-port/lp1_demo_scenery.py", ["d22x00", "--force"], ["s223"], "d22x00 set"),
    ("demo_scenery_d11x00", "once", "lp1-port/lp1_demo_scenery.py", ["d11x00", "--force", "--only", "s700"], M0M1, "d11x00 set (s700)"),
    ("demo_scenery_d70000", "once", "lp1-port/lp1_demo_scenery.py", ["d70000", "--force", "--only", "s700"], M0M1, "d70000 set (s700)"),
    ("demo", "once", "lp1-port/lp1_demo.py", ["build"], M0M1, "Missions 0/1 cut-scenes (writes fx_sets.txt)"),
    ("demo_fx", "once", "lp1-port/lp1_demo_fx.py", [], M0M1, "cut-scene effect lists"),
    ("demo2", "once", "lp1-port/lp1_demo.py", ["build"], M0M1, "again: writes the effect records"),
    ("demo_fog", "once", "lp1-port/lp1_demo_fog.py", [], M0M1, "cut-scene fog keys"),
    ("demo_post", "once", "lp1-port/lp1_demo_post.py", ["--out", LPC], M0M1, "cut-scene post filters"),
    ("cloth", "once", "lp1-port/lp1_cloth.py", [], M0M1, "cut-scene cloth"),
    # --- effects last (install.py ranks 80..82; lp1_doorlamps is rank 50 there)
    ("doorlamps", "once", "lp1-port/lp1_doorlamps.py", [], ["s223"], "s223 door warning lamps"),
    ("effects", "set", "lp1-port/lp1_effects.py", lambda ss: ["--stage", ",".join(ss)], FX_STAGES,
     "stage effect sets -> lpc\\fx\\<stage>"),
    ("event_fx", "once", "lp1-port/lp1_event_fx.py", [], None, "real-time event effect table"),
    ("ak10_fx", "once", "lp1-port/lp1_ak10_fx.py", [], ["s223"], "Green Eye weak-point effects"),
    ("ak40_fx", "once", "lp1-port/lp1_ak40_fx.py", [], None, "LP1 uAk40 death effect (lpc\\fx\\ak40)"),
]
STEP_NAMES = [s[0] for s in STEPS]
SCOPE = {s[0]: s[1] for s in STEPS}
OPTIONAL = {"mirror_s222", "mirror_s223", "movies"}   # a failure is a warning (inputs a tester may not have)

# ------------------------------------------------------------------ LP2 archives the converters read (source-files\LP2)
# relative path under source-files\LP2 -> relative path under <LP2 game folder>; X = also unpacked ARCtool-style
LP2_VARIABLE = ["1_%02d" % i for i in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14)] + \
    ["2_%02d" % i for i in (1, 2, 3, 4, 10, 11, 12, 13, 14, 18)] + ["3_%02d" % i for i in range(1, 6)] + \
    ["4_%02d" % i for i in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13)] + ["5_%02d" % i for i in range(1, 6)] + \
    ["6_%02d" % i for i in range(1, 29)]
LP2_SRC = [("aArea_%s_v.arc" % a, P("nativePC", "arcXmlTmpPC", "variable", "aArea_%s_v.arc" % a), True)
           for a in LP2_VARIABLE] + [
    (P("arcXmlTmpPC", "aArea_%s.arc" % a), P("nativePC", "arcXmlTmpPC", "aArea_%s.arc" % a), a != "1_08")
    for a in ("1_01", "1_02", "1_08", "4_08", "4_10", "6_19")] + [
    (P("autoArc", "aArea_1_01.arc"), P("nativePC", "arcLp2Xml", "autoArc", "aArea_1_01.arc"), True)] + [
    (P("nativePC", "arcLp2Xml", "autoArc", n), P("nativePC", "arcLp2Xml", "autoArc", n), False)
    for n in ("aArea_1_01_scr.arc", "aArea_1_08.arc", "aArea_1_08_scr.arc")] + [
    (P("sa", "DX11", "Lost2", "Game", "Episode_1", *r, "package.arc"),
     P("nativePC", "sa", "DX11", "Lost2", "Game", "Episode_1", *r, "package.arc"), False)
    for r in (("Area_1_01", "Event"), ("Area_1_01",), ("Area_1_08",), ("Area_1_14",), ("CampaignResult",), ())]


def arctool_extract(arc_path, out_dir):
    """Unpack an MT .arc the way ARCtool does (what source-files\\LP2 holds): <entry name>.<type id %08X>, data
    inflated only when the stored size differs from the real size. Empty archives give nothing. Returns file count."""
    d = open(arc_path, "rb").read()
    n = struct.unpack_from("<H", d, 6)[0] if len(d) >= 8 else 0
    cnt = 0
    for i in range(n):
        o = 8 + 0x50 * i
        name = d[o:o + 64].split(b"\0")[0].decode("latin1")
        typ, cs, sz, off = struct.unpack_from("<IIII", d, o + 64)
        ds = sz & 0x1FFFFFFF
        raw = d[off:off + cs]
        data = zlib.decompress(raw) if cs != ds else raw
        p = os.path.join(out_dir, name.replace("/", "\\") + ".%08X" % typ)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p + ".tmp", "wb") as f:
            f.write(data)
        os.replace(p + ".tmp", p)
        cnt += 1
    return cnt


def prepare_lp2src(a, say):
    """<work>\\lp2src = the virtual source-files\\LP2 (copies + ARCtool-style unpacks of the player's LP2)."""
    dst = os.path.join(a.work, "lp2src")
    mark = os.path.join(dst, "lp2src.done.json")
    want = {"lp2": os.path.normcase(a.lp2), "files": len(LP2_SRC), "v": 1}
    try:
        if json.load(open(mark, encoding="utf-8")) == want:
            say("lp2src: already unpacked (%s)" % dst)
            return 0
    except (OSError, ValueError):
        pass
    t0 = time.time()
    nfiles = 0
    for rel, src_rel, unpack in LP2_SRC:
        src = os.path.join(a.lp2, src_rel)
        out = os.path.join(dst, rel)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        shutil.copyfile(src, out + ".tmp")
        os.replace(out + ".tmp", out)
        if unpack:
            nfiles += arctool_extract(out, out[:-4])
    exe = os.path.join(a.lp2, "LP2DX11.exe")
    shutil.copyfile(exe, os.path.join(dst, "LP2DX11.exe.unpacked.exe"))   # lp1_osf reads only .rdata / .data
    json.dump(want, open(mark, "w", encoding="utf-8"))
    say("lp2src: %d archives copied, %d files unpacked in %.0f s (%s)" % (len(LP2_SRC), nfiles, time.time() - t0, dst))
    return 0


# ------------------------------------------------------------------ inputs
def lp1_layout(root):
    """('flat', dir) for a source-files style folder, ('install', root, nativePC) for an LP1 install."""
    root = os.path.abspath(root)
    if os.path.exists(os.path.join(root, "s223.arc")):
        return ("flat", root)
    for b in (root, os.path.dirname(root)):
        nat = os.path.join(b, "nativePC")
        if os.path.isdir(os.path.join(nat, "ZZPack1")):
            return ("install", b, nat)
    return None


def lp1_flat_view(root, nat):
    """The flat LP1 folder the converters were written against (= source-files\\LP1: every stage and mission pack of
    ZZPack1, core / core_eng / d71003 of ZZPack2, the exe, message\\) as {name: real path} (convert_all.py's view:
    other archives change what some converters scan)."""
    out = {}
    z1 = os.path.join(nat, "ZZPack1")
    for n in sorted(os.listdir(z1)) if os.path.isdir(z1) else []:
        if re.fullmatch(r"(s\d{3}|m[0-9a-b]0_s\d{3}(boss)?)\.arc", n, re.I):
            out[n] = os.path.join(z1, n)
    for n in ("core.arc", "core_eng.arc", "d71003.arc"):
        out[n] = os.path.join(nat, "ZZPack2", n)
    out["LostPlanetDX10.exe"] = os.path.join(root, "LostPlanetDX10.exe")
    out["message"] = os.path.join(nat, "message")
    return out


LP1_NEED = ["s%s.arc" % s for s in ORDER] + ["m00_s220.arc", "m10_s100.arc", "m10_s110.arc", "core.arc",
                                             "core_eng.arc", "LostPlanetDX10.exe"]
LP1_OPTIONAL = ["d22x06.arc", "d22x00.arc", "d22x01.arc", "d22x02.arc", "d70000.arc", "d11x00.arc",
                "InterMission.arc", "StaffRoll.arc"]


def check_inputs(a):
    """Name exactly what is missing. Returns (blocking problems, warnings)."""
    miss, warn = [], []
    lay = a.lay
    if lay is None:
        return ["--lp1 %s: not an LP1 install (no nativePC\\ZZPack1) and not a flat folder (no s223.arc)" % a.lp1], warn
    if lay[0] == "flat":
        miss += [os.path.join(lay[1], n) for n in LP1_NEED if not os.path.exists(os.path.join(lay[1], n))]
        if not os.path.isdir(os.path.join(lay[1], "message", "mes_usa")):
            miss.append(os.path.join(lay[1], "message", "mes_usa"))
        warn.append("--lp1 is a flat folder: no cut-scenes (ZZPack2\\dNNxNN.arc), no menu videos, no InterMission / "
                    "staff-roll music; use the LP1 install folder for a full build")
    else:
        root, nat = lay[1], lay[2]
        for n in LP1_NEED:
            p = os.path.join(root, n) if n.endswith(".exe") else os.path.join(
                nat, "ZZPack2" if n.startswith("core") else "ZZPack1", n)
            if not os.path.exists(p):
                miss.append(p)
        if not os.path.isdir(os.path.join(nat, "message", "mes_usa")):
            miss.append(os.path.join(nat, "message", "mes_usa"))
        for n in LP1_OPTIONAL:
            if not os.path.exists(os.path.join(nat, "ZZPack2", n)):
                warn.append("LP1 %s missing: the steps that use it will fail or skip" % os.path.join(nat, "ZZPack2", n))
    for rel, src_rel, _ in LP2_SRC:
        if not os.path.exists(os.path.join(a.lp2, src_rel)):
            miss.append(os.path.join(a.lp2, src_rel))
    for n in ("LP2DX11.exe", os.path.join("nativePC", "arcXmlTmpPC", "aPowerOn.arc")):
        if not os.path.exists(os.path.join(a.lp2, n)):
            miss.append(os.path.join(a.lp2, n))
    for sub, f in (("xfs", "xfs8.py"), ("osf", "osf.py"), ("osf", "osf_classes.csv")):
        if not any(os.path.exists(os.path.join(d, sub, f)) for d in (os.path.join(ROOT, "tools"), WORK)):
            miss.append(os.path.join(WORK, sub, f) + "  (our XFS / OSF library, in git as work\\%s)" % sub)
    def has(mod):       # as the steps run (python -E: user site-packages count, PYTHON* variables don't)
        return subprocess.run([sys.executable, "-E", "-c", "import " + mod], capture_output=True,
                              creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)).returncode == 0
    if not has("numpy"):
        miss.append("Python package numpy (pip install numpy): the Havok floor (lp1_mopp) and the light bakes need it")
    if a.inputs and not has("PIL"):
        warn.append("Python package Pillow missing: the mirror-floor steps will be skipped")
    return miss, warn


def sandbox_cfg(a, step, stage):
    lay = a.lay
    deny = a.work.rstrip("\\") + "_denied"          # never exists, outside every writable folder
    rules = [
        dict(kind="lpc", **{"from": GAME_LPC, "to": a.out}),
        dict(kind="lp2", **{"from": P(ROOT, "game", "LP2"), "to": a.lp2}),
        dict(kind="deny", **{"from": P(ROOT, "game"), "to": P(deny, "game")}),
        dict(kind="lp2src", **{"from": P(ROOT, "source-files", "LP2"), "to": P(a.work, "lp2src")}),
        dict(kind="deny", **{"from": P(ROOT, "source-files"), "to": P(deny, "source-files")}),
        dict(kind="scratch", **{"from": P(WORK, "scratch"), "to": P(a.work, "side")}),
        dict(kind="shared", **{"from": P(ROOT, "shared-inputs"), "to": a.inputs or P(deny, "shared-inputs")}),
        dict(kind="steam", **{"from": r"D:\Steam\steamapps\common\Lost Planet 2", "to": a.lp2}),
        dict(kind="block", **{"from": r"D:\Steam"}),
    ]
    dev = DEV      # the dev PC's project folder: a converter that hard-codes it (lp1_squadnav did)
    if os.path.normcase(ROOT) != os.path.normcase(dev):    # must never read Chris's files from a kit on this PC
        reals = [os.path.normcase(r) + "\\" for r in (a.out, a.work, a.lp1, a.lp2, a.inputs) if r]
        for sub in ("game", "source-files", "shared-inputs", P("work", "scratch")):
            d = os.path.normcase(P(dev, sub)) + "\\"
            if not any(r.startswith(d) for r in reals):      # (a test build may itself lie in one of them)
                rules.append(dict(kind="deny", **{"from": P(dev, sub), "to": P(deny, "devpc", sub)}))
    if os.path.normcase(P(ROOT, "work")) != os.path.normcase(WORK):
        rules.append(dict(kind="scratch", **{"from": P(ROOT, "work", "scratch"), "to": P(a.work, "side")}))
    # one-file caches every stage of a step reads and rewrites whole: each entry gets its own copy, so entries of
    # different stages can run side by side (in a fresh build no entry reuses another stage's entries anyway)
    for rel in PRIVATE_SIDE:
        for base in {os.path.normcase(P(WORK, "scratch")), os.path.normcase(P(ROOT, "work", "scratch"))}:
            rules.append(dict(kind="scratch", **{"from": P(base, rel),
                                                 "to": P(a.work, "side", "private", "%s_%s" % (step, stage), rel)}))
    vflat = None
    if lay[0] == "flat":
        flat = lay[1]
        rules += [dict(kind="lp1src", **{"from": P(ROOT, "source-files", "LP1"), "to": flat}),
                  dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref", "nativePC", "ZZPack1"), "to": flat}),
                  dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref", "nativePC", "ZZPack2"), "to": flat}),
                  dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref", "nativePC", "message"),
                                         "to": P(flat, "message")}),
                  dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref", "LostPlanetDX10.exe"),
                                         "to": P(flat, "LostPlanetDX10.exe")}),
                  dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref"), "to": P(deny, "LP1")})]
        lp1_root = flat
    else:
        root, nat = lay[1], lay[2]
        rules.append(dict(kind="vflat", **{"from": P(ROOT, "source-files", "LP1")}))
        vflat = dict(root=root, dirs=[], extra=lp1_flat_view(root, nat))
        rules.append(dict(kind="lp1ref", **{"from": P(ROOT, "game", "LP1ref"), "to": root}))
        lp1_root = root
    rules.append(dict(kind="steam", **{"from": r"D:\Steam\steamapps\common\lost planet extreme condition",
                                       "to": lp1_root}))
    # the real folders map to themselves (they may lie under a mapped prefix, e.g. a test build in work\scratch)
    rules.append(dict(kind="work", **{"from": WORK, "to": WORK}))     # records what a step reads of the scripts
    for real in (a.out, a.work, a.lp1, a.lp2, a.inputs):
        if real:
            rules.append(dict(kind="keep", **{"from": real, "to": real}))
    rep = os.path.join(a.work, "logs", step, (stage or "all") + ".sandbox.json")
    return dict(rules=rules, vflat=vflat, write_ok=[a.out, a.work], write_deny=[a.lp1], live_lpc=None, report=rep,
                out=a.out, side=os.path.join(a.work, "side"))


# ------------------------------------------------------------------ the step process
def run_step(argv):
    """python -E build_all.py --_step <script|module:function> <args...> (env LPC_SANDBOX)"""
    sys.path.insert(0, HERE)
    import safeargs
    safeargs.check(__doc__, options="", argv=argv[:1])   # what follows is the step's own
    cfg = json.loads(os.environ["LPC_SANDBOX"])
    import lpc_sandbox
    target = argv[0]
    if target.startswith(":"):                    # build_all's own steps
        lpc_sandbox.install(cfg)
        r = globals()[target[1:]](cfg, argv[1:])
        sys.exit(r or 0)
    path, _, fn = target.partition(":")
    script = os.path.join(WORK, path.replace("/", os.sep) + ("" if path.endswith(".py") else ".py"))
    sys.path.insert(0, os.path.dirname(script))
    # the converters put <root>\tools\xfs / osf first on sys.path; in a kit without them, git's copies serve
    sys.path += [os.path.join(WORK, "xfs"), os.path.join(WORK, "osf")]
    lpc_sandbox.install(cfg)
    sys.argv = [script] + argv[1:]
    if fn:
        m = __import__(os.path.splitext(os.path.basename(script))[0])
        r = getattr(m, fn)()
        print("%s() -> %r" % (fn, r))
        sys.exit(0)
    import runpy
    prof = os.environ.get("LPC_PROFILE")      # dev: <dir> -> a cProfile dump per step (finding slow steps)
    try:
        if prof:
            import cProfile
            pr = cProfile.Profile()
            try:
                pr.runcall(runpy.run_path, script, run_name="__main__")
            finally:
                os.makedirs(prof, exist_ok=True)
                pr.dump_stats(os.path.join(prof, os.path.basename(script) + ".prof"))
        else:
            runpy.run_path(script, run_name="__main__")
        r = 0
    except SystemExit as e:
        r = e.code
    if r is None:
        r = 0
    if not isinstance(r, int):
        print(r, file=sys.stderr)
        r = 1
    sys.exit(r)


def early_stages(cfg, args):
    """Kit 2026-12-04: stages.txt with a row for every selected stage before their tables exist (the game reads it
    once per launch and greys the rows ready.txt doesn't list yet). The 'stages' step rewrites it from what was built."""
    sys.path.insert(0, HERE)
    import batch_mod
    tables = {os.path.normcase(os.path.join(batch_mod.LPC, batch_mod.full_table(s))) for s in args}
    real = os.path.exists
    os.path.exists = lambda p: (isinstance(p, (str, os.PathLike)) and os.path.normcase(os.fspath(p)) in tables) or real(p)
    try:
        n = batch_mod.write_stage_list()
    finally:
        os.path.exists = real
    print("early stages.txt: %d rows" % n)
    return 0


def copy_movies(cfg, args):
    """The LP1 menu videos, unchanged (Reel: notes\\new-ui.md 'Title video per game')."""
    src = os.path.join(ROOT, "game", "LP1ref", "nativePC", "movie")      # -> the LP1 install (sandbox)
    dst = os.path.join(GAME_LPC, "movie")
    os.makedirs(dst, exist_ok=True)
    n = 0
    for f in ("titlemenu1.wmv", "titlemenu2.wmv", "titlemenu3.wmv"):
        s = os.path.join(src, f)
        if not os.path.exists(s):
            print("missing %s (the menu shows LP2's title video for LP1)" % f)
            continue
        shutil.copyfile(s, os.path.join(dst, f + ".tmp"))
        os.replace(os.path.join(dst, f + ".tmp"), os.path.join(dst, f))
        n += 1
    print("%d menu videos copied" % n)
    return 0 if n == 3 else 1


# ------------------------------------------------------------------ plan / progress
def plan(a):
    sel = [s for s in ALL if s in a.stages]
    out = []
    for name, scope, script, args, stages, why in STEPS:
        if a.only and name not in a.only or name in a.skip:
            continue
        # a step's own stage list keeps its order (lp1_crumble all s223 s104, the effects order); else campaign order
        ss = sel if stages is None else [s for s in stages if s in sel]
        if stages is not None and not ss:
            continue
        if scope == "stage":
            out += [(name, s, [script] + args(s)) for s in ss]
        elif scope == "set":
            out.append((name, ",".join(ss), [script] + args(ss)))
        else:
            out.append((name, "", [script] + list(args)))
    return out


def stop_file(a):
    for p in (os.path.join(a.work, "STOP"), os.path.join(WORK, "STOP"), os.path.join(ROOT, "work", "STOP")):
        if os.path.exists(p):
            return p
    return None


def load_json(p, default):
    try:
        return json.load(open(p, encoding="utf-8"))
    except (OSError, ValueError):
        return default


def save_json(p, d):
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(d, f, indent=1)
    os.replace(tmp, p)


# ------------------------------------------------------------------ compare
VOLATILE = {"time", "built", "date", "started", "done", "finished", "stamp", "timestamp", "elapsed", "when", "generated",
            "generated_at", "seconds", "stage_seconds", "env_seconds", "build_seconds"}


def _vfree(o):
    if isinstance(o, dict):
        return {k: _vfree(v) for k, v in o.items() if k.lower() not in VOLATILE}
    if isinstance(o, list):
        return [_vfree(v) for v in o]
    return o


def md5(p):
    h = hashlib.md5()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def producers(work):
    """{rel path lower: ["step stage", ...]} from the steps' sandbox reports (every file a step wrote under --out)."""
    out = {}
    logs = os.path.join(work, "logs")
    for step in sorted(os.listdir(logs)) if os.path.isdir(logs) else []:
        for f in sorted(os.listdir(os.path.join(logs, step))):
            if f.endswith(".sandbox.json"):
                for w in load_json(os.path.join(logs, step, f), {}).get("writes", []):
                    out.setdefault(w.lower(), []).append("%s %s" % (step, f[:-len(".sandbox.json")]))
    return out


LPCBAKE_M = re.compile(rb"_lpcbake_m[0-9a-f]{6}", re.I)     # FastConv: stage_mod names s111 / s223 per-material
                                                            # lightmaps by an md5 that includes a source file's mtime


def _masked_md5(p):
    with open(p, "rb") as f:
        return hashlib.md5(LPCBAKE_M.sub(b"_lpcbake_mXXXXXX", f.read())).hexdigest()


def compare(new, live, report_dir):
    """File-by-file hash compare. Classes: identical / volatile (JSON equal without run-time keys) / masked (equal
    once the mtime-dependent _lpcbake_m<6 hex> lightmap names are masked, in names and contents) / different /
    missing (only in live) / extra (only in new)."""
    t0 = time.time()

    def walk(r):
        d = {}
        for dp, _, fs in os.walk(r):
            for f in fs:
                if f.endswith(".tmp") or (dp == r and f.lower() == "ready.txt"):
                    continue
                p = os.path.join(dp, f)
                d[os.path.relpath(p, r).lower()] = os.path.relpath(p, r)
        return d
    A, B = walk(new), walk(live)
    res = {"identical": [], "volatile": [], "masked": [], "different": [], "missing": [], "extra": []}
    for k, rel in sorted(A.items()):
        if k not in B:
            res["extra"].append(rel)
            continue
        p, q = os.path.join(new, rel), os.path.join(live, B[k])
        if os.path.getsize(p) == os.path.getsize(q) and md5(p) == md5(q):
            res["identical"].append(rel)
            continue
        kind = "different"
        if _masked_md5(p) == _masked_md5(q):
            res["masked"].append(rel)
            continue
        if rel.lower().endswith(".json"):
            try:
                if _vfree(json.load(open(p, encoding="utf-8"))) == _vfree(json.load(open(q, encoding="utf-8"))):
                    kind = "volatile"
            except (ValueError, UnicodeDecodeError):
                pass
        res[kind].append(rel)
    res["missing"] = sorted(B[k] for k in B if k not in A)
    # renamed lightmaps: match extra / missing files by masked name and masked contents
    def grp(lst, root):
        g = {}
        for rel in lst:
            mk = LPCBAKE_M.sub(b"_lpcbake_mXXXXXX", rel.lower().encode()).decode()
            if mk != rel.lower():
                g.setdefault(mk, []).append((_masked_md5(os.path.join(root, rel)), rel))
        return g
    gx, gm = grp(res["extra"], new), grp(res["missing"], live)
    for mk in set(gx) & set(gm):
        if sorted(h for h, _ in gx[mk]) == sorted(h for h, _ in gm[mk]):
            res["masked"] += [r for _, r in gx[mk]]
            res["extra"] = [r for r in res["extra"] if r not in {x for _, x in gx[mk]}]
            res["missing"] = [r for r in res["missing"] if r not in {x for _, x in gm[mk]}]
    summ = {k: len(v) for k, v in res.items()}
    res["summary"] = summ
    res["seconds"] = round(time.time() - t0, 1)
    os.makedirs(report_dir, exist_ok=True)
    save_json(os.path.join(report_dir, "compare.json"), res)
    lines = ["new %s vs %s: %s" % (new, live, summ)]
    for k in ("different", "missing", "extra", "volatile", "masked"):
        c = {}
        for r in res[k]:
            pat = re.sub(r"s\d{3}", "sNNN", r)
            pat = re.sub(r"\\[^\\]*$", lambda m: "\\*" + os.path.splitext(m.group(0))[1], pat) if "\\" in pat else pat
            c[pat] = c.get(pat, 0) + 1
        lines.append("\n== %s (%d), by pattern" % (k, len(res[k])))
        lines += ["%6d  %s" % (n, p) for p, n in sorted(c.items())]
    prod = producers(report_dir)
    res["producers"] = {r: prod.get(r.lower(), []) for k in ("different", "extra", "volatile") for r in res[k]}
    save_json(os.path.join(report_dir, "compare.json"), res)
    for k in ("different", "missing", "extra"):
        lines.append("\n== %s (%d), files (with the step that wrote them)" % (k, len(res[k])))
        lines += ["%s  [%s]" % (r, ", ".join(prod.get(r.lower(), []))) for r in res[k]]
    with open(os.path.join(report_dir, "compare.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return summ


# ------------------------------------------------------------------ parallel scheduler (--jobs)
# The step graph: build_all_deps.json (made by --make-deps from a sequential run's sandbox reports: every access to
# --out and the side scratch). B must wait for A (A before B in the sequential order) when they touch one path and
# one of them writes it (read-after-write, write-after-read, write-after-write), a new folder counts as a write of
# that folder, a listing of a folder as a read of all its entries. A step missing from the file waits for every
# step before it and every step after it waits for it (a barrier), so a new converter is always safe.
DEPS_FILE = os.path.join(HERE, "build_all_deps.json")
# work\scratch files that are per-entry under build_all (see sandbox_cfg); make-deps lists any further candidate
# NOT stage_mod's lp1port-Bake_cache.json: a stage whose lightmaps go into another stage's folder (s124 -> s121,
# s412 -> s411 ...) skips baking a file the earlier stage baked (its cache entry, with point lights, covers it);
# with a private cache it re-baked it differently (BuildAll 2026-12-04, 85 files). The step graph orders scenery.
PRIVATE_SIDE = [P("echo", "sound_progress.json"),
                P("thermal", "osf_cache")]     # (lp1_osf: fp_<stage>.json of other stages, the bbox cache, summary)
M0M1_LINE = "M0M1 READY"
RAM_PER_JOB_GB = 1.5            # measured: see notes\shell.md "build_all" (peak working set per step)


def dkey(name, st):
    return "%s|%s" % (name, st) if SCOPE.get(name) == "stage" else name


def _acc_events(acc):
    """{path: modes} -> [(key, mode)]. A file / folder: r read, w write (a new folder too; a write also reads the
    parent folder: it needs it to exist). A folder's entry list 'D\\*': L listed, C an entry added / removed."""
    ev = []
    for k, m in acc.items():
        par = k.rsplit("\\", 1)[0] if "\\" in k else k[:2]
        if "w" in m or "d" in m:
            ev += [(k, "w"), (par + "\\*", "C")]
            if par != k:
                ev.append((par, "r"))
        elif "r" in m:
            ev.append((k, "r"))
        if "l" in m:
            ev.append((k + "\\*", "L"))
    return ev


def conflicts(units):
    """units: [(id, acc)] in the sequential order -> {(earlier id, later id)} that must keep their order.
    Readers / writers: r-after-w, w-after-r, w-after-w. Folder entry lists: a listing and an entry change keep their
    order (two entry changes don't: different files in one folder are independent)."""
    last_w, readers, edges = {}, {}, set()
    for uid, acc in units:
        for k, m in _acc_events(acc):
            m = {"L": "w", "C": "r"}.get(m, m)       # (for 'D\*' a listing orders against every change)
            w = last_w.get(k)
            if w is not None and w != uid:
                edges.add((w, uid))
            if m == "w":
                for r in readers.get(k, ()):
                    if r != uid:
                        edges.add((r, uid))
                readers[k] = set()
                last_w[k] = uid
            else:
                readers.setdefault(k, set()).add(uid)
    return edges


def make_deps(a, say):
    """--make-deps: the step graph from <work>'s sandbox reports of a sequential run of every stage."""
    a.stages = list(ALL)
    order, units, secs, peaks = [], [], {}, {}
    priv = {"s:" + r.lower() for r in PRIVATE_SIDE}
    prog = load_json(os.path.join(a.work, "progress.json"), {})
    for name, st, cmd in plan(a):
        tag = st.replace(",", "_") or "all"
        rep = load_json(os.path.join(a.work, "logs", name, tag + ".sandbox.json"), None)
        k = dkey(name, st)
        e = prog.get("%s|%s" % (name, st), {})
        if rep is None or "acc" not in rep:
            if e.get("skipped"):
                continue
            say("make-deps: no access record for %s %s (left out: it becomes a barrier)" % (name, st))
            continue
        order.append(k)
        units.append((k, {x: m for x, m in rep["acc"].items()
                          if not any(x == q or x.startswith(q + "\\") for q in priv)}))
        secs[k] = e.get("seconds", 0)
        if e.get("peak_mb"):
            peaks[k] = e["peak_mb"]
    edges = conflicts(units)
    # candidates for PRIVATE_SIDE: side files that entries of one step for different stages all write
    wr = {}
    for k, acc in units:
        if "|" in k:
            for x, m in acc.items():
                if x.startswith("s:") and ("w" in m) and not x.endswith(".tmp"):
                    wr.setdefault(x, set()).add(k)
    for x, ks in sorted(wr.items()):
        if len({q.split("|")[1] for q in ks}) > 1:
            say("make-deps: side file %s is written by %d stages' entries (%s): a PRIVATE_SIDE candidate" % (
                x, len(ks), " ".join(sorted({q.split("|")[0] for q in ks}))))
    pred = {k: set() for k in order}
    for x, y in edges:
        pred[y].add(x)
    # transitive reduction (the file stays small; reachability is what counts)
    idx = {k: i for i, k in enumerate(order)}
    anc = {}
    for k in order:
        s = set()
        for p in pred[k]:
            s |= anc[p] | {p}
        anc[k] = s
    red = {}
    for k in order:
        ps = sorted(pred[k], key=idx.get)
        red[k] = [p for p in ps if not any(p in anc[q] for q in ps if q != p)]
    d = dict(version=1, made=time.strftime("%Y-%m-%d %H:%M"), units=len(order), edges=len(edges),
             order=order, pred=red, seconds=secs, peak_mb=peaks)
    save_json(DEPS_FILE, d)
    say("make-deps: %d steps, %d conflicts -> %d edges after reduction: %s" % (
        len(order), len(edges), sum(len(v) for v in red.values()), DEPS_FILE))
    return 0


def plan_graph(steps, mode="auto"):
    """For the plan's entries: {i: set(j < i)} the entries entry i waits for, + the deps file (or {}).
    mode: deps (build_all_deps.json; auto when it exists), chains (no file: each stage's own chain in order, stages
    side by side, every shared step a barrier), serial (the plan order, one at a time in effect)."""
    if mode == "auto":
        mode = "deps" if os.path.exists(DEPS_FILE) else "serial"     # (chains only on request until proven)
    keys = [dkey(n, st) for n, st, _ in steps]
    if mode in ("chains", "serial"):
        waits = {}
        for i, (nm, st, _) in enumerate(steps):
            if mode == "chains" and SCOPE[nm] == "stage":
                waits[i] = {j for j in range(i) if SCOPE[steps[j][0]] != "stage" or steps[j][1] == st}
            else:
                waits[i] = set(range(i))
        return waits, {"mode": mode}
    deps = load_json(DEPS_FILE, {})
    deps["mode"] = mode
    pred = {k: set(v) for k, v in deps.get("pred", {}).items()}
    anc = {}

    def ancestors(k):
        if k not in anc:
            anc[k] = set()          # (no cycles: edges only go forward in the sequential order)
            s = set()
            for p in pred.get(k, ()):
                s |= ancestors(p) | {p}
            anc[k] = s
        return anc[k]
    waits = {}
    barriers = [i for i, k in enumerate(keys) if k not in pred]
    for i, k in enumerate(keys):
        if k not in pred:
            waits[i] = set(range(i))
            continue
        an = ancestors(k)
        w = {j for j in range(i) if keys[j] in an}
        w |= {j for j in barriers if j < i}
        waits[i] = w
    return waits, deps


def closure(waits, seeds):
    out, todo = set(), list(seeds)
    while todo:
        i = todo.pop()
        if i in out:
            continue
        out.add(i)
        todo += list(waits[i])
    return out


def mem_free_gb():
    try:
        import ctypes

        class MS(ctypes.Structure):
            _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                        ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                        ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                        ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                        ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
        m = MS()
        m.dwLength = ctypes.sizeof(MS)
        ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
        return m.ullAvailPhys / 2 ** 30
    except Exception:  # noqa
        return 8.0


def peak_mb(popen):
    """Peak working set of a finished child (its handle is still open until the Popen object goes)."""
    try:
        import ctypes
        from ctypes import wintypes

        class PMC(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD),
                        ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                        ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]
        c = PMC()
        c.cb = ctypes.sizeof(PMC)
        if ctypes.windll.psapi.GetProcessMemoryInfo(wintypes.HANDLE(int(popen._handle)), ctypes.byref(c), c.cb):
            return round(c.PeakWorkingSetSize / 2 ** 20)
    except Exception:  # noqa
        pass
    return None


def default_jobs():
    cores = os.cpu_count() or 2
    return max(1, min(cores - 1, int(mem_free_gb() / RAM_PER_JOB_GB), 8))


def write_ready(a, header, ready):
    """<out>\\ready.txt for the game / launcher (Kit): '# building' or '# done', then one complete stage per line."""
    p = os.path.join(a.out, "ready.txt")
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\r\n") as f:
        f.write("# %s\n" % header)
        for s in ALL:
            if s in ready:
                f.write(s + "\n")
    os.replace(tmp, p)


def _prio(steps, waits, deps, first=()):
    """(first set, longest remaining chain by recorded seconds, plan order) per entry."""
    n = len(steps)
    secs = deps.get("seconds", {})
    dur = [secs.get(dkey(nm, st), 30.0) for nm, st, _ in steps]
    succ = {i: [] for i in range(n)}
    for i, w in waits.items():
        for j in w:
            succ[j].append(i)
    chain = [0.0] * n
    for i in reversed(range(n)):
        chain[i] = dur[i] + max((chain[k] for k in succ[i]), default=0.0)
    return {i: (0 if i in first else 1, -chain[i], i) for i in range(n)}


def stage_needs(steps, waits, stages):
    """{stage: entries that must be complete for it}: its own entries, the shared ones, and what they wait for."""
    seeds = {s: [] for s in stages}
    for i, (nm, st, _) in enumerate(steps):
        ss = [st] if SCOPE[nm] == "stage" else (st.split(",") if st else list(stages))
        for s in ss:
            if s in seeds:
                seeds[s].append(i)
    return {s: closure(waits, v) for s, v in seeds.items()}


def run_plan(a, steps, prog, prog_path, say):
    """Run the plan's entries, up to a.jobs at a time, in the step graph's order. -> (failed, warned, ran, stopped)

    Two phases when the selection holds M0/M1 and more (and the graph is not serial): phase 1 builds exactly what
    `--stages m0m1` builds (keys 'm0m1:<step>|<stage>' in progress.json), then M0M1 READY; phase 2 builds the full
    plan, keeping each M0/M1 per-stage entry from phase 1 whose inputs phase 2 can't change (it waits, in the full
    step graph, only for kept entries) and re-running everything else, so the end result is the full plan's."""
    waits, deps = plan_graph(steps, a.graph)
    mode = deps["mode"]
    n = len(steps)
    keys = ["%s|%s" % (nm, st) for nm, st, _ in steps]

    def okk(k, name):
        e = prog.get(k, {})
        return e.get("rc") == 0 or (e.get("rc") is not None and name in OPTIONAL)
    def early_list():
        if "stages|" in keys and not okk("stages|", "stages"):
            r = start_entry(a, "early_stages", "", [":early_stages"] + list(a.stages))
            r["p"].wait()
            rc, sec, _, tail, lp, _ = finish_entry(a, r, "early_stages", "", [":early_stages"])
            say("early stages.txt (every selected stage, greyed until ready.txt lists it): %s" % (
                "ok" if rc == 0 else "FAILED rc %d %s (log %s)" % (rc, tail, lp)))
    early_list()
    sel = list(a.stages)
    need = stage_needs(steps, waits, sel)
    ready_st = {s for s in sel if all(okk(keys[i], steps[i][0]) for i in need[s])}
    m0m1 = [s for s in M0M1 if s in sel]
    m_flag = os.path.join(a.work, "m0m1.ready")
    state = dict(m_done=False)

    def m0m1_ready(text):
        if not state["m_done"]:
            state["m_done"] = True
            with open(m_flag, "w") as f:
                f.write(time.strftime("%Y-%m-%d %H:%M:%S\n"))
            say(M0M1_LINE + text)
    two = bool(m0m1) and len(sel) > len(m0m1) and mode != "serial" and a.jobs > 1 and not a.only
    failed, warned, ran = [], [], 0
    if two:
        a2 = argparse.Namespace(**vars(a))
        a2.stages = list(m0m1)
        stepsA = plan(a2)
        keysA = ["m0m1:%s|%s" % (nm, st) for nm, st, _ in stepsA]
        doneA = all(okk(k, s[0]) for k, s in zip(keysA, stepsA))
        if not doneA:
            wA, _ = plan_graph(stepsA, a.graph)
            write_ready(a, "building", ready_st)
            say("phase 1 of 2: Missions 0 and 1 (%s), %d entries, jobs %d, step graph %s" % (
                " ".join(m0m1), len(stepsA), a.jobs, mode))
            f1, w1, r1, stopped = schedule(a, stepsA, keysA, wA, _prio(stepsA, wA, deps), prog, prog_path, say)
            failed += f1
            warned += w1
            ran += r1
            if stopped:
                return failed, warned, ran, stopped
            doneA = all(okk(k, s[0]) for k, s in zip(keysA, stepsA))
            # Kit 2026-12-05: phase 1's own 'stages' step rewrote stages.txt with the M0/M1 rows only; give the game
            # every selected row again (greyed until ready.txt lists it) before m0m1.ready lets the player in
            early_list()
        if doneA:
            ready_st |= set(m0m1)
            write_ready(a, "building", ready_st)
            m0m1_ready(": Missions 0 and 1 (%s) are playable; the rest keeps building" % " ".join(m0m1))
            # keep the phase-1 entries the full plan would compute the same way
            kept = set()
            for i, (nm, st, _) in enumerate(steps):
                if SCOPE[nm] == "stage" and st in m0m1 and okk("m0m1:" + keys[i], nm) and waits[i] <= kept:
                    kept.add(i)
                    if not okk(keys[i], nm):
                        prog[keys[i]] = dict(prog["m0m1:" + keys[i]], kept="phase 1")
            save_json(prog_path, prog)
            a.low_prio = True          # the player may be in the game now: the rest yields the CPU to it
            say("phase 2 of 2: the full plan; %d M0/M1 entries kept from phase 1, the rest runs at below-normal "
                "priority" % len(kept))
        else:
            say("phase 1 had failures: no M0M1 READY; phase 2 builds the full plan")
    elif m0m1 and all(okk(keys[i], steps[i][0]) for s in m0m1 for i in need[s]):
        m0m1_ready(" (already built)")
    m_need = set().union(*[need[s] for s in m0m1]) if m0m1 else set()
    prio = _prio(steps, waits, deps, first=m_need)
    if a.jobs == 1:
        prio = {i: (i,) for i in range(n)}       # --jobs 1: exactly the sequential order
    write_ready(a, "building", ready_st)

    def on_done(i):
        new = {s for s in sel if s not in ready_st and all(okk(keys[j], steps[j][0]) for j in need[s])}
        if new:
            ready_st.update(new)
            write_ready(a, "building", ready_st)
            say("stage(s) complete: %s" % " ".join(s for s in ALL if s in new))
        if m0m1 and all(okk(keys[j], steps[j][0]) for j in m_need):
            m0m1_ready(": Missions 0 and 1 (%s) are playable; the rest keeps building" % " ".join(m0m1))
    say("jobs %d, step graph %s; the M0/M1 set is %d of %d entries" % (a.jobs, mode, len(m_need), n))
    f2, w2, r2, stopped = schedule(a, steps, keys, waits, prio, prog, prog_path, say, on_done)
    failed += f2
    warned += w2
    ran += r2
    if not stopped:
        write_ready(a, "done", ready_st)
    check_order(a, steps, keys, prog, say)
    return failed, warned, ran, stopped


def schedule(a, steps, keys, waits, prio, prog, prog_path, say, on_done=None):
    """Run steps[i] (progress key keys[i]) whose entry isn't ok yet (or is named by --only), a.jobs at a time; an
    entry starts when every entry it waits for has finished (ok or not, as in a sequential run)."""
    n = len(steps)
    todo = [i for i in range(n) if not (prog.get(keys[i], {}).get("rc") == 0 and steps[i][0] not in a.only)]
    finished = set(range(n)) - set(todo)
    failed, warned, running, ran, stopped = [], [], {}, 0, None
    pending = sorted(todo, key=prio.get)
    while pending or running:
        if not stopped:
            sf = stop_file(a)
            if sf:
                stopped = sf
                say("STOP file %s: starting nothing more; waiting for %d running entries" % (sf, len(running)))
        while not stopped and pending and len(running) < a.jobs:
            if running and mem_free_gb() < RAM_PER_JOB_GB:
                break
            pick = next((i for i in pending if waits[i] <= finished), None)
            if pick is None:
                break
            pending.remove(pick)
            name, st, cmd = steps[pick]
            key = keys[pick]
            if name.startswith("mirror_") and not (a.inputs and os.path.isdir(
                    os.path.join(a.inputs, "mirror_faces", cmd[-1]))):
                prog[key] = dict(rc=0, skipped="no mirror_faces input", finished=time.strftime("%Y-%m-%d %H:%M:%S"))
                save_json(prog_path, prog)
                warned.append("%s: skipped (no --inputs mirror_faces\\%s): matte floors" % (key, cmd[-1]))
                say("[%3d/%d] %-20s %-10s skipped: no mirror_faces input (floors stay matte)" % (
                    len(finished) + 1, n, name, st))
                finished.add(pick)
                continue
            running[pick] = start_entry(a, name, st, cmd)
        for i in list(running):
            r = running[i]
            if r["p"].poll() is None:
                continue
            del running[i]
            name, st, cmd = steps[i]
            rc, sec, notes, tail, lp, pk = finish_entry(a, r, name, st, cmd)
            prog[keys[i]] = dict(rc=rc, seconds=sec, finished=time.strftime("%Y-%m-%d %H:%M:%S"), log=lp,
                                 start=round(r["t0"], 1), end=round(time.time(), 1), peak_mb=pk)
            save_json(prog_path, prog)
            finished.add(i)
            ran += 1
            status = "ok" if rc == 0 else ("WARN rc %d" % rc if name in OPTIONAL else "FAILED rc %d" % rc)
            say("[%3d/%d] %-20s %-10s %7.1f s  %s%s%s" % (len(finished), n, name, st or "-", sec, status,
                                                       (" (" + ", ".join(notes) + ")") if notes else "",
                                                       (": " + tail[0][:160]) if tail else ""))
            if rc:
                (warned if name in OPTIONAL else failed).append("%s (rc %d, log %s)" % (keys[i], rc, lp))
            if on_done:
                on_done(i)
        if running or (pending and not stopped):
            time.sleep(0.2)
        if stopped and not running:
            break
    return failed, warned, ran, stopped


def start_entry(a, name, st, cmd):
    ldir = os.path.join(a.work, "logs", name)
    os.makedirs(ldir, exist_ok=True)
    tag = st.replace(",", "_") or "all"
    env = dict(os.environ, LPC_SANDBOX=json.dumps(sandbox_cfg(a, name, tag)), PYTHONIOENCODING="utf-8",
               PYTHONUTF8="1")
    for k in [k for k in env if k.upper().startswith("LP1FX_")]:
        env.pop(k)        # lp1_effects' A/B switches from a dev shell: never in a tester's build
    fo = open(os.path.join(ldir, tag + ".stdout.tmp"), "w+", encoding="utf-8", errors="replace")
    fe = open(os.path.join(ldir, tag + ".stderr.tmp"), "w+", encoding="utf-8", errors="replace")
    # -E: no PYTHON* variables from the user's shell; not -I: numpy is often a --user install (user site)
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    if getattr(a, "low_prio", False):
        flags |= getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    p = subprocess.Popen([sys.executable, "-E", "-X", "utf8", os.path.abspath(__file__), "--_step"] + cmd, cwd=HERE,
                         env=env, stdout=fo, stderr=fe, stdin=subprocess.DEVNULL, creationflags=flags)
    return dict(p=p, t0=time.time(), fo=fo, fe=fe, ldir=ldir, tag=tag)


def finish_entry(a, r, name, st, cmd):
    p = r["p"]
    rc = p.returncode
    pk = peak_mb(p)
    outs = []
    for f in (r["fo"], r["fe"]):
        f.flush()
        f.seek(0)
        outs.append(f.read())
        f.close()
        os.remove(f.name)
    lp = os.path.join(r["ldir"], r["tag"] + ".log")
    with open(lp, "w", encoding="utf-8") as f:
        f.write("$ %s\n%s\n--- stderr\n%s" % (" ".join(cmd), outs[0], outs[1]))
    sec = round(time.time() - r["t0"], 1)
    rep = load_json(os.path.join(r["ldir"], r["tag"] + ".sandbox.json"), {})
    notes = []
    if rep.get("missing_inputs"):
        notes.append("%d missing inputs" % len(rep["missing_inputs"]))
    if rep.get("denied"):
        notes.append("%d denied paths" % len(rep["denied"]))
    if rep.get("outside_writes"):
        notes.append("%d refused writes" % len(rep["outside_writes"]))
    tail = (outs[1].strip() or outs[0].strip()).splitlines()[-1:] if rc else []
    return rc, sec, notes, tail, lp, pk


def check_order(a, steps, keys, prog, say):
    """After a parallel run: two entries that touched one path (one writing) must not have overlapped in time or run
    against the sequential order. Any such pair means the step graph missed something: warn (rebuild with --jobs 1
    and run --make-deps to be safe)."""
    units = []
    for i, (name, st, _) in enumerate(steps):
        e = prog.get(keys[i], {})
        if "start" not in e:
            continue
        rep = load_json(os.path.join(a.work, "logs", name, (st.replace(",", "_") or "all") + ".sandbox.json"), {})
        if "acc" in rep:
            units.append((i, rep["acc"], e["start"], e["end"]))
    bad = []
    for x, y in conflicts([(u[0], u[1]) for u in units]):
        ux = next(u for u in units if u[0] == x)
        uy = next(u for u in units if u[0] == y)
        if not ux[3] <= uy[2] + 0.05:
            bad.append("%s / %s" % (keys[x], keys[y]))
    if bad:
        say("WARNING order: %d pair(s) of entries touched the same files without waiting for each other: %s" % (
            len(bad), "; ".join(bad[:20])))
    elif units:
        say("order check: no two entries touched the same files out of order (%d entries)" % len(units))
    return bad


# ------------------------------------------------------------------ main
def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--_step":
        return run_step(sys.argv[2:])
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lp1", required=False)
    ap.add_argument("--lp2", required=False)
    ap.add_argument("--out", required=True)
    ap.add_argument("--stages", default="all", help="all | m0m1 | a comma list (s104,s111)")
    ap.add_argument("--resume", action="store_true")
    ap.add_argument("--fresh", action="store_true")
    ap.add_argument("--work", default=None)
    ap.add_argument("--inputs", default=None)
    ap.add_argument("--only", default="")
    ap.add_argument("--skip", default="")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--compare", default=None)
    ap.add_argument("--compare-only", action="store_true")
    ap.add_argument("--jobs", type=int, default=0, help="entries at a time (0 = min(cores-1, free RAM / %.1f GB, 8))"
                    % RAM_PER_JOB_GB)
    ap.add_argument("--graph", default="auto", choices=["auto", "deps", "chains", "serial"],
                    help="step order graph (auto: build_all_deps.json when present, else serial)")
    ap.add_argument("--make-deps", action="store_true", help="dev: write build_all_deps.json from --work's reports")
    a = ap.parse_args()
    a.out = os.path.abspath(a.out)
    a.work = os.path.abspath(a.work or os.path.join(os.path.dirname(os.path.dirname(a.out)), "lpc_build"))
    a.only = [s for s in a.only.split(",") if s]
    a.skip = [s for s in a.skip.split(",") if s]
    for s in a.only + a.skip:
        if s not in STEP_NAMES:
            print("unknown step %s (steps: %s)" % (s, " ".join(STEP_NAMES)))
            return 2
    if a.stages == "all":
        a.stages = list(ALL)
    elif a.stages == "m0m1":
        a.stages = list(M0M1)
    else:
        a.stages = ["s" + s.strip().lstrip("sS") for s in a.stages.split(",") if s.strip()]
        bad = [s for s in a.stages if s not in ALL]
        if bad:
            print("unknown stage(s) %s" % " ".join(bad))
            return 2
    if a.list:
        for name, scope, script, args, stages, why in STEPS:
            print("%-20s %-5s %-34s %s%s" % (name, scope, script, why, "" if stages is None else
                                            "  [stages: %s]" % " ".join(stages)))
        return 0
    if os.path.basename(a.out).lower() != "lpc" or os.path.basename(os.path.dirname(a.out)).lower() != "nativepc":
        print("--out must be <game folder>\\nativePC\\lpc (got %s)" % a.out)
        return 2
    if os.path.normcase(a.out) == os.path.normcase(GAME_LPC) or \
            os.path.normcase(a.out) == os.path.normcase(os.path.join(os.path.dirname(WORK), "game", "LP2", "nativePC", "lpc")):
        print("refusing --out %s: that is Chris's game (build into a fresh folder)" % a.out)
        return 2
    os.makedirs(a.work, exist_ok=True)
    say_log = os.path.join(a.work, "build_all.log")

    def say(s):
        line = time.strftime("%H:%M:%S ") + s
        print(line, flush=True)
        with open(say_log, "a", encoding="utf-8") as f:
            f.write(line + "\n")
    if a.make_deps:
        return make_deps(a, say)
    if a.compare_only:
        if not a.compare:
            print("--compare-only needs --compare <lpc>")
            return 2
        summ = compare(a.out, os.path.abspath(a.compare), a.work)
        say("compare: %s (report %s)" % (summ, os.path.join(a.work, "compare.txt")))
        return 0
    if not a.lp1 or not a.lp2:
        print("--lp1 and --lp2 are required")
        return 2
    a.lp1, a.lp2 = os.path.abspath(a.lp1), os.path.abspath(a.lp2)
    a.inputs = os.path.abspath(a.inputs) if a.inputs else None
    def under(p, d):
        p, d = os.path.normcase(p).rstrip("\\") + "\\", os.path.normcase(d).rstrip("\\") + "\\"
        return p.startswith(d)
    for name, p in (("--lp2", a.lp2), ("--out", a.out)):      # written to (--lp2 = the game folder --out lies in)
        if "\\steamapps\\" in os.path.normcase(p) + "\\":
            print("refusing %s %s: it lies in a Steam library. Copy the LP2 folder out of Steam first "
                  "(copy, never move) and build into the copy" % (name, p))
            return 2
    if os.path.isdir(os.path.join(DEV, "game", "LP2")) and under(a.lp1, r"D:\Steam"):
        print("refusing --lp1 %s: on the dev PC D:\\Steam stays untouched; use a copy (game\\LP1ref)" % a.lp1)
        return 2
    for p in (a.out, a.work):
        if under(p, a.lp1) or under(a.lp1, p):
            print("refusing: %s and --lp1 %s overlap (--lp1 is only read)" % (p, a.lp1))
            return 2
    if "\\steamapps\\" in os.path.normcase(a.lp1) + "\\":
        say("LP1 is read from a Steam library (%s): only read, never written" % a.lp1)
    a.lay = lp1_layout(a.lp1)
    miss, warn = check_inputs(a)
    for w in warn:
        say("WARNING " + w)
    if miss:
        say("missing (nothing was built):\n  " + "\n  ".join(miss))
        return 2
    prog_path = os.path.join(a.work, "progress.json")
    if a.fresh:
        for p in (a.out, a.work):
            if os.path.isdir(p) and p != a.work:
                shutil.rmtree(p)
        for f in ("progress.json", "m0m1.ready"):
            if os.path.exists(os.path.join(a.work, f)):
                os.remove(os.path.join(a.work, f))
        for d in ("side", "logs"):
            shutil.rmtree(os.path.join(a.work, d), ignore_errors=True)
    if os.path.isdir(a.out) and os.listdir(a.out) and not a.resume and not a.dry_run:
        print("--out %s is not empty: --resume to go on with an earlier build, --fresh to start over" % a.out)
        return 2
    prog = load_json(prog_path, {}) if a.resume else {}
    steps = plan(a)
    if a.dry_run:
        say("plan: LP1 %s (%s), LP2 %s -> %s, work %s, %d entries" % (a.lp1, a.lay[0], a.lp2, a.out, a.work, len(steps)))
        for name, st, cmd in steps:
            done = prog.get("%s|%s" % (name, st), {}).get("rc") == 0
            print("  %-8s %-20s %-10s %s" % ("done" if done else "pending", name, st or "-", " ".join(cmd)))
        return 0
    os.makedirs(a.out, exist_ok=True)
    t_all = time.time()
    say("build_all: LP1 %s (%s), LP2 %s -> %s; %d stages, %d entries; work %s" % (
        a.lp1, a.lay[0], a.lp2, a.out, len(a.stages), len(steps), a.work))
    if prog.get("prepare|", {}).get("rc") != 0:
        prepare_lp2src(a, say)
        prog["prepare|"] = dict(rc=0, finished=time.strftime("%Y-%m-%d %H:%M:%S"))
        save_json(prog_path, prog)
    a.jobs = a.jobs if a.jobs > 0 else default_jobs()
    failed, warned, ran, stopped = run_plan(a, steps, prog, prog_path, say)
    if stopped:
        say("stopped (STOP file %s) after %.0f s: run again with --resume to go on" % (stopped, time.time() - t_all))
        return 3
    say("build_all done in %.0f s: %d entries run, %d failed, %d warnings" % (time.time() - t_all, ran, len(failed),
                                                                           len(warned)))
    for f in failed:
        say("  FAILED  " + f)
    for w in warned:
        say("  WARNING " + w)
    if a.compare:
        summ = compare(a.out, os.path.abspath(a.compare), a.work)
        say("compare: %s (report %s)" % (summ, os.path.join(a.work, "compare.txt")))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
