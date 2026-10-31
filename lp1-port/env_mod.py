"""LP1 stage environment (fog, sun, ambient, shadow direction, weather) -> LP2 area schedulers (track B, job 05).
Python 3 stdlib only.

python env_mod.py [--stage s112] [--area aArea_1_08] [--out <game>\\nativePC\\lpc] [--light-scale 1.0] [--keep-weather]

Where the settings live
  LP1 (LostPlanetDX10.exe, cStageBase): per mission and *area* (stage & 0xFF0, so s112 uses s110's) two SDL v9
  schedulers in the mission pack ZZPack1\\m<mission>0_s<area>.arc (format strings at 0x009CA7AC / 0x009CA7F4):
    toolPC\\mission50\\s110env     uToneMapFilter, uLevelCorrectFilter, Camera fog (mFogStart / mFogEnd / mFogColor)
    toolPC\\mission50\\s110envobj  uHemiSphereLight x2, uInfiniteLight (sun), uShadow (shadow light direction)
  Both are *paused* and parked on frame 60 x N, where N comes from the stage's rAreaHitLayout zones ("FILETR SET1/2"
  -> cEventExecChangeFilter -> cStageBase +0x20/+0x24; FUN_009C9370 steps the frame toward SET2 x 60, or jumps when
  SET1 == SET2). s112's start zone sets 1/1, so s112 sits at frame 60; the zone by the upper exit moves it to 120.
  Per stage: tool\\mission50\\s112scr08 (one uHemiSphereLight, group 0x100), toolPC\\mission50\\s112obj (point lights),
  tool\\mission50\\s112 rSceneBoxLayout (49 zones; s112's only set the particle "effect colour" and weather on/off).
  LP1 s112 has no sky model.

  LP2: per area, SDL v20 schedulers in arcXmlTmpPC\\<area>.arc, requested as tool\\scheduler\\<kind>\\<area>_<kind>_windows:
    Light   uInfiniteLight OBJ_Light (sun, group 0x2000), uHemiSphereLight, uInGameLightSpaceShadow (mLightDir),
            SceneBox2 ambient, HM_Light rigs for VS / humans
    Filter  uPlanetColorCorrectFilter, uDOFFilter, uToneMapControl, uBloomFilter, SceneBox2 Layout[n].mFogData
            (mFogStart / mFogEnd / mFogColor / height fog); Layout n is picked by the area's rSceneBox2 zones
    Effect  (<area>_Efc_360) weather: uPlanetEffectVFR objects (1-08: three "fubuki" blizzard emitters)
    Scr     scenery incl. sky domes (stage_mod.py)
  LP2 light directions point *toward* the light (y > 0 for a sun); LP1's point along the light (y < 0): negated.

Output (new files): lpc\\<stage>\\env\\Light_<area>.sdl, Filter_<area>.sdl, Efc_<area>.sdl, lpc\\<stage>\\Scr_<area>_nosky.sdl,
lpc\\redirect_env.txt, lpc\\redirect_env_nosky.txt, lpc\\<stage>\\env\\env_report.json
"""
import argparse, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, stage_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


# ------------------------------------------------------------------ LP1 SDL v9 reader with key evaluation
class Sdl9:
    """'SDL\\0' u16 9, u16 n, u32 frames, u32 0, u32 strOff, n records x 0x18 from 0x14 (kind, owner, name, class,
    keyOff, valOff). kind = keyCount << 16 | flags << 8 | type; a key is u32 frame:24 | interpolation:8."""
    SIZES = {0x07: 16, 0x08: 4, 0x06: 4, 0x09: 1, 0x0A: 4}

    def __init__(self, d):
        if d[:4] != b"SDL\0" or struct.unpack_from("<H", d, 4)[0] != 9:
            raise ValueError("not an LP1 SDL v9")
        self.d = d
        self.n = struct.unpack_from("<H", d, 6)[0]
        self.strs = d[struct.unpack_from("<I", d, 0x10)[0]:]
        self.recs = [struct.unpack_from("<6I", d, 0x14 + 0x18 * i) for i in range(self.n)]

    def name(self, r):
        return self.strs[r[2]:self.strs.index(b"\0", r[2])].decode("latin1")

    def objects(self):
        out, cur = {}, None
        for r in self.recs:
            if r[0] == 2:
                cur = self.name(r)
                key = cur
                k = 2
                while key in out:
                    key = "%s#%d" % (cur, k)
                    k += 1
                cur = key
                out[cur] = {}
            elif cur and r[0] not in (1, 2, 3):
                out[cur][self.name(r)] = r
        return out

    def value(self, r, frame):
        n, t = r[0] >> 16, r[0] & 0xFF
        if not n or t not in (0x07, 0x08, 0x06):
            return None
        sz = self.SIZES[t]
        keys = [struct.unpack_from("<I", self.d, r[4] + 4 * i)[0] for i in range(n)]
        frames = [k & 0xFFFFFF for k in keys]
        fmt = "<4f" if t == 0x07 else ("<f" if t == 0x08 else "<i")
        vals = [struct.unpack_from(fmt, self.d, r[5] + sz * i) for i in range(n)]
        if frame <= frames[0]:
            return vals[0]
        if frame >= frames[-1]:
            return vals[-1]
        for i in range(n - 1):
            if frames[i] <= frame <= frames[i + 1]:
                if (keys[i] >> 24) == 0 or t == 0x06:          # step
                    return vals[i]
                a = (frame - frames[i]) / (frames[i + 1] - frames[i])
                return tuple(x + (y - x) * a for x, y in zip(vals[i], vals[i + 1]))


def lp1_env(stage, frame):
    """Environment values of an LP1 stage at a given env-scheduler frame."""
    st = int(stage[1:], 16)
    area = st & 0xFF0
    # mission number: the stage tables put s112 in Mission05 -> pack m50_s110 (mission%x0)
    pack = os.path.join(SRC1, "m50_s%03x.arc" % area)
    env = envobj = None
    for e in mtlib.Arc(pack).entries:
        if e.name.lower().endswith("s%03xenv" % area):
            env = Sdl9(e.data)
        elif e.name.lower().endswith("s%03xenvobj" % area):
            envobj = Sdl9(e.data)
    E, O = env.objects(), envobj.objects()
    cam = E.get("Camera") or {}
    out = dict(source=os.path.basename(pack), frame=frame)
    # Camera fog lives under the 'Camera' group record in env
    fog = {}
    for r in env.recs:
        nm = env.name(r)
        if nm in ("mFogStart", "mFogEnd", "mFogColor"):
            fog[nm] = env.value(r, frame)
    out["fog"] = dict(start=fog["mFogStart"][0], end=fog["mFogEnd"][0], color=list(fog["mFogColor"]))
    hemis = [O[k] for k in O if k.startswith("HemiSphereLight")]
    sky = next(h for h in hemis if envobj.value(h["mGroup"], frame)[0] != 0x4000)   # the scene hemisphere, not the 1.5 one
    out["hemi"] = dict(color=list(envobj.value(sky["mColor"], frame)), rev=list(envobj.value(sky["mRevColor"], frame)),
                       dir=list(envobj.value(sky["mDir"], frame)), group=envobj.value(sky["mGroup"], frame)[0])
    sun = O["InfiniteLight"]
    out["sun"] = dict(color=list(envobj.value(sun["mColor"], frame)), dir=list(envobj.value(sun["mDir"], frame)),
                      diffuse=envobj.value(sun["mDiffuseFactor"], frame)[0], group=envobj.value(sun["mGroup"], frame)[0])
    sh = O["Shadow"]
    out["shadow"] = dict(dir=list(envobj.value(sh["mInfiniteLightDir"], frame)),
                         view_distance=envobj.value(sh["mShadowViewDistance"], frame)[0])
    tm = E.get("ToneMapFilter", {})
    out["tonemap"] = {k: envobj and env.value(tm[k], frame)[0] for k in ("mMiddleGray", "mMinLimit", "mMaxLimit") if k in tm}
    return out


# ------------------------------------------------------------------ LP2 scheduler patching
def f4(*v):
    return struct.pack("<4f", *v)


def neg_dir(d):
    x, y, z = d[:3]
    L = (x * x + y * y + z * z) ** 0.5 or 1.0
    return (-x / L, -y / L, -z / L, 0.0)


def find(s, obj_name=None, obj_class=None, field=None, nth=0):
    """Record index of `field` in the nth object matching name/class (LP2 Sdl)."""
    cls = mtlib.lp2_classes()
    hits = []
    for oi, name, fields in s.objects():
        cname = cls.get(s.recs[oi][3], {}).get("name")
        if (obj_name is None or name == obj_name) and (obj_class is None or cname == obj_class):
            hits.append((oi, fields))
    oi, fields = hits[nth]
    if field is None:
        return oi
    return next(f for f in fields if s.name(s.recs[f]) == field)


def patch_light(d, env, scale):
    s = stage_mod.Sdl(d)
    setval, log = {}, []
    sun = find(s, "OBJ_Light", "uInfiniteLight")
    c = [x * scale for x in env["sun"]["color"][:3]]
    setval[find(s, "OBJ_Light", "uInfiniteLight", "mColor")] = f4(*c, 0.0)
    setval[find(s, "OBJ_Light", "uInfiniteLight", "mDir")] = f4(*neg_dir(env["sun"]["dir"]))
    log.append("sun OBJ_Light: colour %s dir %s (LP1 dir negated) diffuse %.3f" % (
        [round(x, 3) for x in c], [round(x, 3) for x in neg_dir(env["sun"]["dir"])], env["sun"]["diffuse"]))
    hemi_c = [x * scale for x in env["hemi"]["color"][:3]]
    hemi_r = [x * scale for x in env["hemi"]["rev"][:3]]
    setval[find(s, "HemiSphereLight", "uHemiSphereLight", "mColor")] = f4(*hemi_c, 0.0)
    setval[find(s, "HemiSphereLight", "uHemiSphereLight", "mRevColor")] = f4(*hemi_r, 0.0)
    log.append("hemisphere: sky %s ground %s" % ([round(x, 3) for x in hemi_c], [round(x, 3) for x in hemi_r]))
    sd = neg_dir(env["shadow"]["dir"])
    setval[find(s, "LightSpaceShadow", "uInGameLightSpaceShadow", "mLightDir")] = f4(*sd)
    setval[find(s, "LightSpaceShadow", "uInGameLightSpaceShadow", "mShadowViewDistance")] = struct.pack("<f", env["shadow"]["view_distance"])
    log.append("shadow light dir %s, view distance %g" % ([round(x, 3) for x in sd], env["shadow"]["view_distance"]))
    # LP1's sun has an almost-zero diffuse factor inside s112's caves: add mDiffuseFactor to OBJ_Light (cloned from
    # the HM_Light uInfiniteLight that has the field)
    src = next(f for oi, name, fields in s.objects() for f in fields if s.name(s.recs[f]) == "mDiffuseFactor")
    keep = []
    sun_fields = [f for oi, n, fields in s.objects() if oi == sun for f in fields]
    for i in range(s.n):
        keep.append(i)
        if i == sun_fields[-1]:
            keep.append(dict(src=src, owner=sun, val=struct.pack("<f", env["sun"]["diffuse"])))
    return s.encode(keep, setval=setval), log


def patch_filter(d, env):
    s = stage_mod.Sdl(d)
    setval, log = {}, []
    fc = env["fog"]["color"]
    n = 0
    for i, r in enumerate(s.recs):
        nm = s.name(r)
        if nm == "mFogStart":
            setval[i] = struct.pack("<f", env["fog"]["start"]); n += 1
        elif nm == "mFogEnd":
            setval[i] = struct.pack("<f", env["fog"]["end"])
        elif nm == "mFogColor":
            setval[i] = f4(fc[0], fc[1], fc[2], min(1.0, fc[3]))
        elif nm == "mHeightColor":
            old = struct.unpack("<4f", s.blocks[r[5]])
            setval[i] = f4(fc[0], fc[1], fc[2], old[3])
    log.append("fog (all %d SceneBox layouts): start %g end %g colour %s; height-fog colour = fog colour" % (
        n, env["fog"]["start"], env["fog"]["end"], [round(x, 3) for x in fc]))
    return s.encode(setval=setval), log


def patch_effect(d):
    """Drop the weather emitters (uPlanetEffectVFR objects that play effect\\efl_SCR\\...), keep the rest."""
    s = stage_mod.Sdl(d)
    cls = mtlib.lp2_classes()
    drop = set()
    log = []
    for oi, name, fields in s.objects():
        refs = [s.resref(s.recs[f])[1] for f in fields if (s.recs[f][0] & 0xFF) == 0x0B]
        if cls.get(s.recs[oi][3], {}).get("name") == "uPlanetEffectVFR" and any("efl_SCR" in p for p in refs):
            drop |= {oi, *fields}
            log.append("weather emitter %s (%s) removed" % (name, refs[0]))
    keep = [i for i in range(s.n) if i not in drop]
    return s.encode(keep), log


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s112")
    ap.add_argument("--area", default="aArea_1_08")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--frame", type=int, default=60, help="LP1 env frame (60 x FILETR SET2 of the start zone)")
    ap.add_argument("--light-scale", type=float, default=1.0)
    ap.add_argument("--keep-weather", action="store_true")
    ap.add_argument("--walk-table", default="redirect_walk_keep_notrig_hk_nav_visible.txt",
                    help="track A's walk+visible table to prepend in redirect_env_full*.txt")
    a = ap.parse_args()
    env = lp1_env(a.stage, a.frame)
    root = os.path.dirname(a.out)
    area_arc = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", a.area + ".arc"))
    sch = {e.name.lower(): e for e in area_arc.entries if e.type == mtlib.type_id("rScheduler")}

    def tpl(kind, suffix):
        return sch["tool\\scheduler\\%s\\%s_%s" % (kind.lower(), a.area.lower(), suffix.lower())]
    rep = dict(lp1=env, files=[], log=[])
    lines = ["# LPC resource redirects (track B, job 05): LP1 %s environment (fog, sun, ambient, shadow direction, weather)" % a.stage,
             "# in %s. Generated by work\\lp1-port\\env_mod.py. Append after redirect_visible / the walk table." % a.area]
    outs = []
    lt = tpl("Light", "Light_windows")
    data, log = patch_light(lt.data, env, a.light_scale)
    outs.append((lt.name, "lpc\\%s\\env\\Light_%s" % (a.stage, a.area), data)); rep["log"] += log
    ft = tpl("Filter", "Filter_windows")
    data, log = patch_filter(ft.data, env)
    outs.append((ft.name, "lpc\\%s\\env\\Filter_%s" % (a.stage, a.area), data)); rep["log"] += log
    if not a.keep_weather:
        et = tpl("Effect", "Efc_360")
        data, log = patch_effect(et.data)
        outs.append((et.name, "lpc\\%s\\env\\Efc_%s" % (a.stage, a.area), data)); rep["log"] += log
    for lp2_name, rel, data in outs:
        stage_mod.Sdl(data)                     # parses back
        stage_mod.write(os.path.join(root, rel + ".sdl"), data)
        lines.append("rScheduler\t%s\t%s" % (lp2_name, rel))
        rep["files"].append(rel + ".sdl")
    stage_mod.write(os.path.join(a.out, "redirect_env.txt"), ("\r\n".join(lines) + "\r\n").encode())
    # no-sky variant: the Scr scheduler without LP2's sky domes (LP1 s112 has no sky model)
    scr = mtlib.Arc(os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.area + "_scr.arc"))
    st = next(e for e in scr.entries if e.name.lower() == ("tool\\scheduler\\scr\\%s_scr_windows" % a.area).lower())
    sdl, info = stage_mod.patch_scr(st.data, "lpc\\scr\\stage1\\%s\\%s" % (a.stage, a.stage), keep_names=("\0",))
    nosky = "lpc\\%s\\Scr_%s_windows_nosky" % (a.stage, a.area)
    stage_mod.write(os.path.join(root, nosky + ".sdl"), sdl)
    rep["files"].append(nosky + ".sdl")
    stage_mod.write(os.path.join(a.out, "redirect_env_nosky.txt"), ("\r\n".join(
        lines + ["# no LP2 sky domes (LP1 s112 has none): overrides redirect_visible's Scr line, so append this LAST",
                 "rScheduler\t%s\t%s" % (st.name, nosky)]) + "\r\n").encode())
    # ready-made combined tables: the walk + visible table (build_stage.py) followed by ours (the DLL keeps the LAST
    # line for a repeated key, so the env lines and the no-sky Scr line win)
    walk = os.path.join(a.out, a.walk_table)
    if os.path.exists(walk):
        base = open(walk, "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")
        env_lines = open(os.path.join(a.out, "redirect_env.txt"), "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")
        nosky_lines = open(os.path.join(a.out, "redirect_env_nosky.txt"), "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")
        for name, extra in (("redirect_env_full.txt", env_lines), ("redirect_env_full_nosky.txt", nosky_lines)):
            stage_mod.write(os.path.join(a.out, name), ("\r\n".join(
                ["# = %s + %s (generated by env_mod.py; re-run it after build_stage.py)" % (a.walk_table, name.replace("_full", ""))]
                + base + extra) + "\r\n").encode())
            rep["files"].append("lpc\\" + name)
    stage_mod.write(os.path.join(a.out, a.stage, "env", "env_report.json"), json.dumps(rep, indent=1).encode())
    print(json.dumps(env, indent=1))
    print("\n".join(rep["log"]))
    print("files", rep["files"])


if __name__ == "__main__":
    main()
