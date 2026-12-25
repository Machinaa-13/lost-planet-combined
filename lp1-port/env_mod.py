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
import argparse, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, stage_mod

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
# Object light gain on LP1 stages (OBJ_Light sun + 0x2000 hemisphere): see --light-scale in main()
# Doors1 2026-12-22: 1.0 = LP1's own colours. Tex's 0.5 (11-08), with SUN_HALF below, left the sun on every placed object
# at a quarter of LP1's (s104: car roof 134 / 255 against LP1's 246, boulders charcoal). LPC_OBJ_LIGHT=old = before.
OBJ_LIGHT_OLD = os.environ.get("LPC_OBJ_LIGHT", "") == "old"
LIGHT_SCALE = 0.5 if OBJ_LIGHT_OLD else 1.0
# LP2 stores a light as colour x (1 - 0.5 |mBalance|) (uInfiniteLight vfunc_07 0x00531B20, uPointLight 0x00532480), so a
# diffuse-only (balance 1, factor 2) or specular-only (-1) light already gives colour x 1: Lumen12's "colour / 2" was a
# second halving.
SUN_HALF = 2.0 if OBJ_LIGHT_OLD else 1.0
# Lumen12 2026-12-02: LP1's attr-8 specular sun as its own specular-only object light (OBJ_LightSpec) and LP2's human rig
# light 0x12000 kept off non-human units (0x10000: humans still match it). LPC_SPEC_SUN=0 / LPC_RIG_OFF_UNITS=0 = before.
SPEC_SUN = os.environ.get("LPC_SPEC_SUN", "1") != "0"
RIG_OFF_UNITS = os.environ.get("LPC_RIG_OFF_UNITS", "1") != "0"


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


def stage_mission(stage):
    """Mission number of an LP1 stage from the campaign tables (work\\structure\\lp1\\mission_tables.csv):
    'Stage112' in 'stages:Mission05' -> 5 (pack m50_s110, scheduler folders mission50)."""
    import csv
    p = os.path.join(mtlib.WORK, "structure", "lp1", "mission_tables.csv")
    for r in csv.DictReader(open(p, encoding="utf-8")):
        if r["table"].startswith("stages:") and r["name"].lower() == "stage" + stage[1:].lower():
            return int(r["table"].split("Mission")[1][:2])
    raise KeyError(stage)


# Look9 2026-12-24: stages without a filter zone at their start keep the frame LP1 left the stage before on (same pack, same
# scheduler). s105: s102's last zone on the way (5000..5450, -1375..-160, by the bridge) is SET 0 -> 1, and s105's own zones all
# start from set 1 on the way in. Frame 60 = mMiddleGray 0.6 (0: 0.5) and the denser, wider fog; at frame 0 its snow was 25-35 too dark.
ARRIVAL_FRAME = {"s105": 60}


def lp1_start_frame(arc, stage):
    """Env frame LP1 parks the env schedulers on at the stage start: 60 x FILETR SET2 of the rAreaHitLayout
    filter zone (SUCCESS & 0x100) that contains the start position (rScrList mType 5); 0 if there is none."""
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    start = None
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rScrList"):
            for r in xfs8.XFS(e.data).root["mpArray"]:
                if r and r.get("mType") == 5:
                    start = (r["mPara1"], r["mPara2"], r["mPara3"])
    if start is None:
        return 0, None
    def inside(poly, x, z):
        c = False
        for i in range(len(poly)):
            (x1, z1), (x2, z2) = poly[i], poly[(i + 1) % len(poly)]
            if (z1 > z) != (z2 > z) and x < (x2 - x1) * (z - z1) / (z2 - z1) + x1:
                c = not c
        return c
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rAreaHitLayout"):
            for o in xfs8.XFS(e.data).root["mpLayoutInfoList"]:
                if not o or not (o["SUCCESS"] & 0x100):
                    continue
                poly = [(o["p->mSetPos%d" % k][0], o["p->mSetPos%d" % k][2]) for k in range(4)]
                y0 = o["p->mPosY"]
                if inside(poly, start[0], start[2]) and y0 - 1 <= start[1] <= y0 + o["p->mHeight"]:
                    return 60 * o["FILETR SET2"], dict(start=start, set1=o["FILETR SET1"], set2=o["FILETR SET2"])
    if stage in ARRIVAL_FRAME:
        return ARRIVAL_FRAME[stage], dict(start=start, zone=None, arrival=True)
    return 0, dict(start=start, zone=None)


def lp1_ocean(stage):
    """LP1's OceanWater object of the stage's mission pack (s<area>env), or None. Job 06: s104's "pit" is LP1's dark
    sea plane at y -21000 (m10_s100), also in m20_s100 (s102, s105, s106), m30_s130 (s131), m70_s140 (s141).
    Returns the rectangle (mPos = corner, mSize_X/Z), height and one flat colour approximating LP1's NVIDIA-style
    ocean shader seen ~30 degrees down: lerp(deep, shallow, 0.5) * waterAmount + reflectionColour * amount *
    hdrMultiplier * fresnel(~0.1) * sky(~0.5)."""
    st = int(stage[1:], 16)
    area = st & 0xFF0
    pack = os.path.join(SRC1, "m%x0_s%03x.arc" % (stage_mission(stage), area))
    if not os.path.exists(pack):
        return None
    for e in mtlib.Arc(pack).entries:
        if not e.name.lower().endswith("s%03xenv" % area):
            continue
        env = Sdl9(e.data)
        o = env.objects().get("OceanWater")
        if not o:
            return None
        g = lambda k, d=None: list(env.value(o[k], 0)) if k in o else d
        pos, sx, sz = g("mPos"), g("mSize_X")[0], g("mSize_Z")[0]
        deep, shallow, refl = g("mDeepColor"), g("mShallowColor"), g("mReflectionColor")
        wa, ra, hdr = g("mWaterAmount", [1.0])[0], g("mReflectionAmount", [0.0])[0], g("mHdrMultiplier", [1.0])[0]
        col = [(deep[c] + shallow[c]) / 2 * wa + refl[c] * ra * hdr * 0.1 * 0.5 for c in range(3)]
        # Lumen2 2026-11-04: its wave normal map (mpNormalmapTex, e.g. scr\stage1\s104\waves2 in m10_s100): the
        # texture of the pack whose path appears in this scheduler's strings
        import re
        texs = {x.name.lower(): x.name for x in mtlib.Arc(pack).entries if x.type == mtlib.lp1_type_id("rTexture")}
        normal = next((texs[m.decode("latin1").lower()] for m in re.findall(rb"[A-Za-z0-9_\x5c]{4,}", e.data)
                       if m.decode("latin1").lower() in texs), None)
        return dict(x0=pos[0], z0=pos[2], x1=pos[0] + sx, z1=pos[2] + sz, y=pos[1], colour=[min(1.0, c) for c in col],
                    deep=deep[:3], shallow=shallow[:3], reflection=refl[:3], amounts=[wa, ra, hdr], pack=os.path.basename(pack),
                    normal=normal, tex_scale=[g("mTextureScale_X", [30.0])[0], g("mTextureScale_Z", [40.0])[0]],
                    bump_speed=[g("mBumpSpeed_X", [0.0])[0], g("mBumpSpeed_Z", [0.0])[0]],
                    bump=g("mBumpHeight", [0.518])[0])   # Lumen8 2026-11-29
    return None


def lp1_env(stage, frame=None):
    """Environment values of an LP1 stage at its env-scheduler frame (auto: the start zone's filter set).
    Fog: m<mission>0_s<area>.arc toolPC\\mission<m>0\\s<area>env (Camera). Lights: ...s<area>envobj, or, when that is
    empty (s210envobj, outdoor stages), the stage's own toolPC\\mission<m>0\\s<stage>obj."""
    st = int(stage[1:], 16)
    area = st & 0xFF0
    mis = stage_mission(stage)
    pack = os.path.join(SRC1, "m%x0_s%03x.arc" % (mis, area))
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    zone = None
    if frame is None:
        frame, zone = lp1_start_frame(arc, stage)
    env = envobj = None
    for e in mtlib.Arc(pack).entries:
        if e.name.lower().endswith("s%03xenv" % area):
            env = Sdl9(e.data)
        elif e.name.lower().endswith("s%03xenvobj" % area):
            envobj = Sdl9(e.data)
    lights, lights_src = envobj, "%s s%03xenvobj" % (os.path.basename(pack), area)
    if not lights or not any(k.startswith("InfiniteLight") for k in lights.objects()):
        for e in arc.entries:
            if e.name.lower().endswith("mission%x0\\s%03xobj" % (mis, st)) and e.type == mtlib.lp1_type_id("rScheduler"):
                lights, lights_src = Sdl9(e.data), "%s.arc %s" % (stage, e.name)
    out = dict(source=os.path.basename(pack), lights_source=lights_src, frame=frame, start_zone=zone)
    fog = {}
    for r in env.recs:
        nm = env.name(r)
        if nm in ("mFogStart", "mFogEnd", "mFogColor"):
            fog[nm] = env.value(r, frame)
    out["fog"] = dict(start=fog["mFogStart"][0], end=fog["mFogEnd"][0], color=list(fog["mFogColor"]))
    O = lights.objects()
    val = lambda r: lights.value(r, frame)
    # LP1 light groups (all 37 stages surveyed, job 06): 0x2000 = objects and characters (what LP2's OBJ_Light and
    # HemiSphereLight, both group 0x2000, light), 2 = scenery (its diffuse is in the lightmaps; its suns are
    # specular-only, mDiffuseFactor ~0), 0x4000 = effects (a white 1.5-2.0 hemisphere for particles), 0x8000 = rare.
    # Job 06 fix (s102): the old picks took the effects hemisphere (1.5, when no group-2 one exists) and the first
    # 0x2000 sun, which in m20_s100 is the specular-only one (colour 8-10, diffuse 0.02) instead of the 1.2-1.5 diffuse
    # sun next to it.
    def pick(objs, score, masks=(0x2000, 2)):
        for mask in masks:
            c = [o for o in objs if val(o["mGroup"])[0] & mask and score(o) > 0.1]
            if c:
                return max(c, key=score)
        c = [o for o in objs if not val(o["mGroup"])[0] & 0x4000]
        return max(c or objs, key=score)
    lum = lambda o: sum(val(o["mColor"])[:3])
    hemis = [O[k] for k in O if k.startswith("HemiSphereLight")]
    sky = pick(hemis, lambda h: lum(h) + sum(val(h["mRevColor"])[:3]))
    out["hemi"] = dict(color=list(val(sky["mColor"])), rev=list(val(sky["mRevColor"])), dir=list(val(sky["mDir"])),
                       group=val(sky["mGroup"])[0])
    suns = [O[k] for k in O if k.startswith("InfiniteLight")]
    dif = lambda s: val(s["mDiffuseFactor"])[0] if "mDiffuseFactor" in s else 1.0
    sun = pick(suns, lambda s: lum(s) * dif(s), masks=(0x2000,))                # the strongest diffuse object sun
    # LP2 has one object sun; LP1 lights objects with every 0x2000 sun (s104: a 10.0 x 0.05 one plus a 0.33-0.68 x 1.0
    # one). Its colour = the sum of their diffuse parts (colour x mDiffuseFactor), direction from the strongest,
    # diffuse factor 1. (Second s104 look, job 06: the strongest one alone left LP2's objects too dark.)
    objs = [s for s in suns if val(s["mGroup"])[0] & 0x2000] or [sun]
    tot = [sum(val(s["mColor"])[i] * dif(s) for s in objs) for i in range(3)]
    out["sun"] = dict(color=tot + [0.0], dir=list(val(sun["mDir"])), diffuse=1.0, group=val(sun["mGroup"])[0],
                      summed=len(objs))
    # Lumen12 2026-12-02: LP1's per-object light set-up (0x0044D590) takes a light by its mAttr bits: 2 = projected into
    # the object's SH at its full colour (diffuse only, mDiffuseFactor unused), 8 = one of the 4 per-pixel lights:
    # diffuse colour x mDiffuseFactor, SPECULAR the full colour (XfMaterialStandard: pow(N.H, power) x MM x fresnel).
    # LP1's 0x2000 suns: an attr-2 diffuse sun plus a strong attr-8 specular sun (s111 (5.0, 3.96, 3.0) x 0.05, s104
    # (10, 9.9, 9) x 0.05, s102 (8, 9.6, 10) x 0.02). The diffuse sum above stays; the attr-8 suns' full colours are the
    # specular part (patch_light: a second, specular-only object light).
    attr = lambda s: int(val(s["mAttr"])[0]) if "mAttr" in s else 2
    # Doors1 2026-12-22: every LP1 VS, human and object has light group 0x2002 (uCharacter::vfunc_52 0x0070A620, seen
    # live), so the scenery group's suns (2) light units too: s223's (4.77, 4.9, 5.7) x 0.1 per-pixel sun gives the doors
    # and Wayne their sheen; it was left out.
    unit = 0x2000 if OBJ_LIGHT_OLD else 0x2002
    lit = [s for s in suns if val(s["mGroup"])[0] & unit] or objs
    spec = [s for s in lit if attr(s) & 8 and val(s["mGroup"])[0] & unit]
    if spec:
        top = max(spec, key=lum)
        out["sun"]["spec"] = dict(color=[sum(val(s["mColor"])[i] for s in spec) for i in range(3)] + [0.0],
                                  dir=list(val(top["mDir"])), n=len(spec), group=int(val(top["mGroup"])[0]))
        # Doors1 2026-12-22: the diffuse share the attr-8 suns keep per pixel (colour x mDiffuseFactor)
        out["sun"]["spec"]["diffuse"] = sum(lum(s) * dif(s) for s in spec) / max(1e-6, sum(lum(s) for s in spec))
    soft = [s for s in lit if attr(s) & 2 and val(s["mGroup"])[0] & unit]
    if soft:   # Doors1: the attr-2 suns alone, full colour: they light units through the SH (no N.L, wraps round)
        top = max(soft, key=lum)
        out["sun"]["soft"] = dict(color=[sum(val(s["mColor"])[i] for s in soft) for i in range(3)] + [0.0],
                                  dir=list(val(top["mDir"])), n=len(soft), group=int(val(top["mGroup"])[0]))
    sh = O.get("Shadow")
    if sh:
        out["shadow"] = dict(dir=list(val(sh["mInfiniteLightDir"])), view_distance=val(sh["mShadowViewDistance"])[0])
        if "mShadowColor" in sh:   # Look8 2026-12-22: rgb, a: cast shadow = lit x (1 - a) + rgb x a (lp1_look.py)
            out["shadow"]["color"] = list(val(sh["mShadowColor"])[:4])
    else:   # no uShadow: the shadow light travels opposite to the sun direction
        d = out["sun"]["dir"]
        out["shadow"] = dict(dir=[-d[0], -d[1], -d[2], 0.0], view_distance=5000.0)
    E = env.objects()
    tm = E.get("ToneMapFilter", {})
    out["tonemap"] = {k: env.value(tm[k], frame)[0] for k in ("mMiddleGray", "mMinLimit", "mMaxLimit", "mBloomThreshold",
                                                              "BloomScale") if k in tm}
    if "mBloomColor" in tm:
        out["tonemap"]["mBloomColor"] = list(env.value(tm["mBloomColor"], frame)[:3])
    # LP1's colour grade (Lumen, notes\lp1-look.md §4): uLevelCorrectFilter, 0-255 units, per channel
    lc = E.get("LevelCorrectFilter")
    if lc and all(k in lc for k in ("mInputBlack", "mInputGamma", "mInputWhite", "mOutputBlack", "mOutputWhite")):
        out["levels"] = {k: list(env.value(lc[k], frame)[:3]) for k in
                         ("mInputBlack", "mInputGamma", "mInputWhite", "mOutputBlack", "mOutputWhite")}
    return out


# ------------------------------------------------------------------ LP2 scheduler patching
def f4(*v):
    return struct.pack("<4f", *v)


def unit(d):
    x, y, z = d[:3]
    L = (x * x + y * y + z * z) ** 0.5 or 1.0
    return (x / L, y / L, z / L, 0.0)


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


def lp1_stage_lights(stage, frame=0):
    """LP1 per-stage lights (job 06):
      point lights: uPointLight objects of toolPC\\mission<m>0\\s<stage>obj (mGroup, mColor, mPos, mStart, mEnd);
      effect hemisphere: the uHemiSphereLight of tool\\mission<m>0\\s<stage>scr08 (group 0x100, lights particles).
    Capsule / point *shadow* lights and spot lights are not converted."""
    mis = stage_mission(stage)
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    out = dict(points=[], effect_hemi=None, spots=[], shadows=[])
    # Lumen10 2026-12-02: also LP1's uSpotLight (characters only, group 0x2000: s223's hangar light) and the shadow
    # lights (uPoint / uCapsule / uCuboidShadowLight: LP1 0x0044D590 dims every light of the shadow's group bits on an
    # object by intensity x falloff at the object's centre; written to shadowlights.txt for lp1_shadowlights.cpp)
    SHADOW = {mtlib.lp1_type_id(c): c for c in ("uPointShadowLight", "uCapsuleShadowLight", "uCuboidShadowLight",
                                                "uSpotShadowLight")}
    # Doors1 2026-12-22: LP1 also runs its area's light scheduler (m<mission>0_s<area>.arc s<area>envobj, where lp1_env
    # finds the suns of 28 stages). It was not read here, so s104 had none of its 20 shadow lights (garage, hall, canyon:
    # everything there stayed as bright as in the sun) and none of its 14 lamps.
    area = int(stage[1:], 16) & 0xFF0
    entries = list(arc.entries)
    if not OBJ_LIGHT_OLD:
        entries += [e for e in mtlib.Arc(os.path.join(SRC1, "m%x0_s%03x.arc" % (mis, area))).entries
                    if e.name.lower().endswith("s%03xenvobj" % area)]
    for e in entries:
        if e.type != mtlib.lp1_type_id("rScheduler"):
            continue
        nm = e.name.lower()
        if nm.endswith("mission%x0\\%sobj" % (mis, stage)) or nm.endswith("s%03xenvobj" % area):
            s9 = Sdl9(e.data)
            cur = None
            for r in s9.recs:
                if r[0] == 2:
                    cur = {} if r[3] == mtlib.lp1_type_id("uPointLight") else None
                    if cur is not None:
                        out["points"].append(cur)
                    elif r[3] == mtlib.lp1_type_id("uSpotLight"):   # Lumen10 2026-12-02
                        cur = {}
                        out["spots"].append(cur)
                    elif r[3] in SHADOW:   # Lumen10 2026-12-02
                        cur = {"class": SHADOW[r[3]]}
                        out["shadows"].append(cur)
                elif cur is not None and r[0] not in (1, 3):
                    v = s9.value(r, frame)
                    if v is not None:
                        cur[s9.name(r)] = v
        elif nm.endswith("mission%x0\\%sscr08" % (mis, stage)):
            s9 = Sdl9(e.data)
            O = s9.objects()
            h = next((O[k] for k in O if k.startswith("HemiSphereLight")), None)
            if h:
                out["effect_hemi"] = dict(color=list(s9.value(h["mColor"], frame)), rev=list(s9.value(h["mRevColor"], frame)),
                                          group=s9.value(h["mGroup"], frame)[0])
    out["points"] = [p for p in out["points"] if "mPos" in p and "mColor" in p]
    out["spots"] = [p for p in out["spots"] if "mPos" in p and "mColor" in p]   # Lumen10 2026-12-02
    return out


# Lumen10 2026-12-02 (s223-VI06): LP1's spot lights as LP2 uSpotLight objects. No LP2 Light scheduler has one, so the
# object is the 4-10 uPointLight template with uSpotLight's class ID, keeping the shared fields (mGroup / mAttr / mColor
# / mBalance / ShadowGroup0 / 1 / mPos / mStart / mEnd; uSpotLight's property table has the same names) and adding
# mDir / mTargetPos (cloned vector records) and mCone / mSpread (cloned floats). LP2's cone math (uSpotLight 0x00533DE0)
# = LP1's: half angle mCone / 2 degrees, full inside (mCone - mSpread) / 2. LP1 lights per object, LP2 per pixel.
SPOT_LIGHT_STAGES = {"s223"}


def spot_light_items(spots, pos_base, scale=1.0):
    tpl, oi, fields = point_light_template()
    by = {tpl.name(tpl.recs[f]): f for f in fields}
    items = []
    for p in spots:
        pos = pos_base + len(items)
        items.append(dict(foreign=(tpl, oi), cls=mtlib.type_id("uSpotLight"), name="SpotLight"))
        def fld(src, val, name=None):
            it = dict(foreign=(tpl, by[src]), owner_pos=pos, val=val)
            if name:
                it["name"] = name
            items.append(it)
        fld("mGroup", struct.pack("<I", int(p.get("mGroup", (0x2000,))[0]) & 0xFFFFFFFF))
        fld("mAttr", struct.pack("<I", int(p.get("mAttr", (0x48,))[0]) & 0xFFFFFFFF))
        c = p["mColor"]
        fld("mColor", f4(c[0] * scale, c[1] * scale, c[2] * scale, 0.0))
        fld("mBalance", struct.pack("<f", 0.0))
        fld("ShadowGroup0", tpl.blocks[tpl.recs[by["ShadowGroup0"]][5]])
        fld("ShadowGroup1", tpl.blocks[tpl.recs[by["ShadowGroup1"]][5]])
        fld("mPos", f4(*p["mPos"][:3], 0.0))
        d = unit(p.get("mDir", (0.0, -1.0, 0.0)))
        fld("mPos", f4(d[0], d[1], d[2], 0.0), "mDir")
        t = p.get("mTargetPos", p["mPos"])
        fld("mPos", f4(t[0], t[1], t[2], 0.0), "mTargetPos")
        fld("mStart", struct.pack("<f", p.get("mStart", (100.0,))[0]))
        fld("mEnd", struct.pack("<f", p.get("mEnd", (3000.0,))[0]))
        fld("mStart", struct.pack("<f", p.get("mCone", (30.0,))[0]), "mCone")
        fld("mStart", struct.pack("<f", p.get("mSpread", (10.0,))[0]), "mSpread")
    return items


def own_group_lines(env, points):
    """Doors1 2026-12-23: LP1's own group of every light that we give LP2's unit bit 0x2000 (LP1's units have 0x2002, so
    its group-2 lights reach them). A 0x2000 shadow light must not dim those: LP1 matches it with the light's own bits.
    s223's NEVEC door at (6512, 2371, -60479) went black that way. Real LP1, each light off in turn: 56 -> 27 without the
    group-2 sun, 56 -> 40 without the hemisphere (group 2 too), 56 -> 54 without the 0x2000 sun.
    hemi <group> 0 0 0 | sun <group> dir x y z | lamp <group> x y z"""
    out = []
    if not env["hemi"]["group"] & 0x2000:
        out.append("hemi %d 0 0 0" % env["hemi"]["group"])
    for k in ("spec", "soft"):
        s = env["sun"].get(k)
        if s and not s["group"] & 0x2000:
            out.append("sun %d %.6g %.6g %.6g" % ((s["group"],) + tuple(unit(s["dir"])[:3])))
    for p in points:
        g = int(p.get("mGroup", (0x2000,))[0]) & 0xFFFFFFFF
        if g & 2 and not g & 0x2000:
            out.append("lamp %d %.6f %.6f %.6f" % ((g,) + tuple(p["mPos"][:3])))
    return out


def light_point_lines(stage):
    """Doors1 2026-12-23: LP1 lights a unit at the centre of its bounding sphere (unit +0x2A0). Read live on s223 this is the
    body's middle for people, VSs and props, as in LP2, but for the NEVEC doors uOm8317 the joint at the hinge edge: 148.6
    along the door's +x, floor height (LP2: the door's middle, 174.5 up).
    centre <LP2's centre x y z> <LP1's light point x y z>"""
    import lp1_doorlamps
    out = []
    for r in lp1_doorlamps.door_records(stage):
        x, y, z = r["pos"][:3]
        t = math.radians(r["yaw"])
        out.append("centre %.1f %.1f %.1f %.1f %.1f %.1f" % (x, y + 174.5, z, x + 148.6 * math.cos(t), y, z - 148.6 * math.sin(t)))
    return out


def shadow_lights_txt(shadows, scale=1.0, own=()):
    """Lumen10 2026-12-02: lpc/<stage>/env/shadowlights.txt for lp1_shadowlights.cpp, one light a line:
    point <group> <intensity> x y z start end | capsule <group> <intensity> ax ay az bx by bz start end |
    cuboid <group> <intensity> cx cy cz yaw top bottom front back left right dx dy dz (mDecayStart)"""
    out = ["# LP1 shadow lights (env_mod.py, Lumen10): a light of these group bits on an object near one is dimmed by"
           " intensity x falloff (LP1 0x0044D590, falloff = the light's vfunc_13)"]
    for p in shadows:
        g, k = int(p.get("mGroup", (0x2000,))[0]) & 0xFFFFFFFF, p.get("mIntensity", (1.0,))[0] * scale
        if p["class"] == "uPointShadowLight":
            out.append("point %d %g %g %g %g %g %g" % ((g, k) + tuple(p["mPos"][:3]) + (p["mStart"][0], p["mEnd"][0])))
        elif p["class"] == "uCapsuleShadowLight":
            out.append("capsule %d %g %g %g %g %g %g %g %g %g" % ((g, k) + tuple(p["mPosA"][:3]) + tuple(p["mPosB"][:3]) +
                                                              (p["mStart"][0], p["mEnd"][0])))
        elif p["class"] == "uCuboidShadowLight":
            ds = p.get("mDecayStart", (0.8, 0.8, 0.8, 0))
            out.append("cuboid %d %g %g %g %g %g %g %g %g %g %g %g %g %g %g" % (
                (g, k) + tuple(p["mCenter"][:3]) + (p.get("mAngle", (0, 0, 0, 0))[1],) +
                tuple(p[f][0] for f in ("mTopFace", "mBottomFace", "mFrontFace", "mBackFace", "mLeftFace", "mRightFace")) +
                tuple(ds[:3])))
    return "\n".join(out + list(own)) + "\n"


def point_light_template():
    """A complete LP2 uPointLight (all ten fields) from aArea_4_10's Light scheduler, which has 56 of them."""
    arc = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", "aArea_4_10.arc"))
    e = next(e for e in arc.entries if e.name.lower() == "tool\\scheduler\\light\\aarea_4_10_light_windows")
    s = stage_mod.Sdl(e.data)
    cls = mtlib.lp2_classes()
    best = max(((oi, f) for oi, n, f in s.objects() if cls.get(s.recs[oi][3], {}).get("name") == "uPointLight"),
               key=lambda x: len(x[1]))
    return s, best[0], best[1]


# Lumen8 2026-11-29: LP1's group-2 point lights light LP1's units (Hive3's door pokes in real LP1: x30 lit the egg pods,
# the VSs and the boss sac, no scenery). Our units carry LP2's object bit 0x2000 (eggs 0x2000, nests 0x1002000, humans /
# LP1-model VSs 0x12000), not LP1's 2, so a group-2 light reached nothing (LP2's lightmapped scenery ignores point
# lights anyway, Horizon). On these stages the lights also get 0x2000: the s111 eggs at s0 +17 % (120 / 51 / 18 ->
# 140 / 60 / 22), the VSs and Wayne in the chamber lit the same way. Checked against LP1 on s111 only.
# Doors1 2026-12-22: LP1's units have light group 0x2002 on every stage, so group-2 lamps light them everywhere.
UNIT_POINT_LIGHT_STAGES = {"s111"}   # the old data only (LPC_OBJ_LIGHT=old)
SPOT_LIGHTS = os.environ.get("LPC_SPOT_LIGHTS", "1") != "0"   # Lumen10 2026-12-02: 0 = no uSpotLight (A/B)


def point_light_items(points, pos_base, scale=1.0, unit_bit=False):
    """Records (Sdl.encode 'foreign' items) for LP1 point lights, appended at output position pos_base. scale: the
    object light gain (Lumen4 2026-11-24: LIGHT_SCALE, as the sun / hemisphere). unit_bit: LP1 group 2 also as LP2's
    unit group 0x2000 (UNIT_POINT_LIGHT_STAGES)."""
    tpl, oi, fields = point_light_template()
    items = []
    for p in points:
        pos = pos_base + len(items)
        items.append(dict(foreign=(tpl, oi)))
        for f in fields:
            nm = tpl.name(tpl.recs[f])
            it = dict(foreign=(tpl, f), owner_pos=pos)
            if nm == "mGroup" and "mGroup" in p:
                g = int(p["mGroup"][0]) & 0xFFFFFFFF
                if unit_bit and g & 2:   # Lumen8 2026-11-29
                    g |= 0x2000
                it["val"] = struct.pack("<I", g)
            elif nm == "mAttr" and "mAttr" in p and not OBJ_LIGHT_OLD:   # Doors1 2026-12-22: LP1's 2 (SH) / 8 (per pixel)
                a = struct.unpack("<I", tpl.blocks[tpl.recs[f][5]][:4])[0]
                it["val"] = struct.pack("<I", (a & ~0xA) | (int(p["mAttr"][0]) & 0xA))
            elif nm == "mColor":
                it["val"] = f4(p["mColor"][0] * scale, p["mColor"][1] * scale, p["mColor"][2] * scale, 0.0)
            elif nm == "mPos":
                it["val"] = f4(p["mPos"][0], p["mPos"][1], p["mPos"][2], 0.0)
            elif nm in ("mStart", "mEnd") and nm in p:
                it["val"] = struct.pack("<f", p[nm][0])
            items.append(it)
    return items


def lp2_balance(d):
    """LP1 light (colour C, mDiffuseFactor d: diffuse C d, specular C) -> LP2 (factor b, colour gain k). LP2 gives
    diffuse C k (1 - 0.5 |b - 1|) b and specular C k (1 - 0.5 |b - 1|) (2 - b) (0x00531B20 and the unit shader)."""
    b = 2.0 * d / (1.0 + d)
    return b, 1.0 / ((1.0 - 0.5 * abs(b - 1.0)) * (2.0 - b))


def patch_light(d, env, scale, points=(), point_scale=1.0, unit_bit=False, spots=()):
    s = stage_mod.Sdl(d)
    setval, log = {}, []
    sun = find(s, "OBJ_Light", "uInfiniteLight")
    c = [x * scale for x in env["sun"]["color"][:3]]
    setval[find(s, "OBJ_Light", "uInfiniteLight", "mColor")] = f4(*c, 0.0)
    setval[find(s, "OBJ_Light", "uInfiniteLight", "mDir")] = f4(*unit(env["sun"]["dir"]))
    log.append("sun OBJ_Light: colour %s dir %s (toward the light, as LP1's) diffuse %.3f" % (
        [round(x, 3) for x in c], [round(x, 3) for x in unit(env["sun"]["dir"])], env["sun"]["diffuse"]))
    hemi_c = [x * scale for x in env["hemi"]["color"][:3]]
    hemi_r = [x * scale for x in env["hemi"]["rev"][:3]]
    setval[find(s, "HemiSphereLight", "uHemiSphereLight", "mColor")] = f4(*hemi_c, 0.0)
    setval[find(s, "HemiSphereLight", "uHemiSphereLight", "mRevColor")] = f4(*hemi_r, 0.0)
    setval[find(s, "HemiSphereLight", "uHemiSphereLight", "mDir")] = f4(*unit(env["hemi"]["dir"]))  # job 06: s211's points down
    log.append("hemisphere: colour %s reverse %s dir %s" % ([round(x, 3) for x in hemi_c], [round(x, 3) for x in hemi_r], [round(x, 3) for x in env["hemi"]["dir"][:3]]))
    sd = neg_dir(env["shadow"]["dir"])
    setval[find(s, "LightSpaceShadow", "uInGameLightSpaceShadow", "mLightDir")] = f4(*sd)
    setval[find(s, "LightSpaceShadow", "uInGameLightSpaceShadow", "mShadowViewDistance")] = struct.pack("<f", env["shadow"]["view_distance"])
    log.append("shadow light dir %s, view distance %g" % ([round(x, 3) for x in sd], env["shadow"]["view_distance"]))
    # LP1's sun has an almost-zero diffuse factor inside s112's caves: add mDiffuseFactor to OBJ_Light (cloned from
    # the HM_Light uInfiniteLight that has the field)
    src = next(f for oi, name, fields in s.objects() for f in fields if s.name(s.recs[f]) == "mDiffuseFactor")
    keep = []
    sun_fields = [f for oi, n, fields in s.objects() if oi == sun for f in fields]
    # Lumen12 2026-12-02 (SPEC_SUN): LP2's light shader splits a light by its diffuse factor b (uLight +0x2C + 1):
    # diffuse colour x b, specular colour x (2 - b). LP1's attr-2 suns are diffuse only (b 2) and its
    # attr-8 suns are a second light (lp1_env "spec"); without it LP1's warm specular sun was lost on every unit.
    sp = env["sun"].get("spec") if SPEC_SUN else None
    sun_diffuse = env["sun"]["diffuse"]
    # Doors1 2026-12-22: LP1's attr-2 suns stay attr 2. LP2's scheduler lights know the same bits (its own HM_Light /
    # HemiSphereLight use 2), and an attr-2 light goes into the unit's SH in both games, so upright faces under an
    # overhead sun (s223's doors, the data posts) get LP1's light; as attr 8 (hard N.L) they stayed near black.
    soft = None if OBJ_LIGHT_OLD else env["sun"].get("soft")
    if soft:
        setval[find(s, "OBJ_Light", "uInfiniteLight", "mAttr")] = struct.pack("<I", 2)
        setval[find(s, "OBJ_Light", "uInfiniteLight", "mColor")] = f4(*[x * scale for x in soft["color"][:3]], 0.0)
        setval[find(s, "OBJ_Light", "uInfiniteLight", "mDir")] = f4(*unit(soft["dir"]))
        log.append("sun OBJ_Light: LP1's attr-2 sun%s through the SH (mAttr 2): colour %s" % (
            "s" if soft["n"] > 1 else "", [round(x * scale, 3) for x in soft["color"][:3]]))
    spec_f, spec_k = 0.0, 1.0 / SUN_HALF
    if sp and not OBJ_LIGHT_OLD:   # LP1 light (C, d) as LP2's (colour C k, factor b): diffuse C d, specular C
        spec_f, spec_k = lp2_balance(sp["diffuse"])
    if sp and not soft and not OBJ_LIGHT_OLD:   # only attr-8 suns: OBJ_Light is that light itself
        sun_diffuse = spec_f
        setval[find(s, "OBJ_Light", "uInfiniteLight", "mColor")] = f4(*[x * scale * spec_k for x in sp["color"][:3]], 0.0)
        if not sp["group"] & 0x2000:   # Doors1 2026-12-23: as below
            setval[find(s, "OBJ_Light", "uInfiniteLight", "ShadowGroup0")] = struct.pack("<f", 0.0)
        log.append("sun OBJ_Light: LP1's attr-8 sun itself, diffuse share %.3f" % sp["diffuse"])
        sp = None
    if sp and OBJ_LIGHT_OLD:
        sun_diffuse = 2.0
        setval[find(s, "OBJ_Light", "uInfiniteLight", "mColor")] = f4(*[x / SUN_HALF for x in c], 0.0)
        log.append("sun OBJ_Light: diffuse only (factor 2, colour / %g): LP1's attr-2 sun(s) light units through the SH" % SUN_HALF)
    for i in range(s.n):
        keep.append(i)
        if i == sun_fields[-1]:
            keep.append(dict(src=src, owner=sun, val=struct.pack("<f", sun_diffuse)))
    if sp:   # the specular sun: a copy of OBJ_Light (same fields) + its diffuse factor (old data: 0 = specular only)
        pos = len(keep)
        keep.append(dict(foreign=(s, sun), name="OBJ_LightSpec"))
        cs = [x * scale * spec_k for x in sp["color"][:3]]
        for f in sun_fields:
            nm = s.name(s.recs[f])
            v = {"mColor": f4(*cs, 0.0), "mDir": f4(*unit(sp["dir"]))}.get(nm)
            # Doors1 2026-12-23: ShadowGroup0 = the share LP2's cast shadow takes (OBJ_Light 0.82). LP1's scenery sun (group
            # 2) gets none: s223's NEVEC door under its roof 34 with 0.82, 56.4 with 0, LP1 56.6
            if nm == "ShadowGroup0" and not OBJ_LIGHT_OLD and not sp["group"] & 0x2000:
                v = struct.pack("<f", 0.0)
            keep.append(dict(foreign=(s, f), owner_pos=pos, **({"val": v} if v else {})))
        keep.append(dict(foreign=(s, src), owner_pos=pos, val=struct.pack("<f", spec_f)))
        log.append("specular sun OBJ_LightSpec (LP1's attr-8 0x2000 sun%s, diffuse factor %.3f): colour %s dir %s" % (
            "s" if sp["n"] > 1 else "", spec_f, [round(x, 3) for x in cs], [round(x, 3) for x in unit(sp["dir"])]))
    if RIG_OFF_UNITS:   # Lumen12: LP2's human rig light 0x12000 (specular only) also hit Akrid / VSs / objects
        for oi, name, fields in s.objects():
            if name != "HM_Light":
                continue
            g = next((f for f in fields if s.name(s.recs[f]) == "mGroup"), None)
            if g is not None and struct.unpack("<I", s.blocks[s.recs[g][5]][:4])[0] == 0x12000:
                setval[g] = struct.pack("<I", 0x10000)
                log.append("human rig light HM_Light 0x12000 -> 0x10000 (humans keep it; Akrid / VSs / objects with "
                           "LP2's 0x2000 bit no longer get LP2's rig, LP1 has none)")
    if points:
        keep += point_light_items(points, len(keep), point_scale, unit_bit)
        log.append("point lights: %d from LP1 (uPointLight objects copied from 4-10's Light scheduler), colour x %g%s" % (
            len(points), point_scale, ", group 2 also lights units (0x2000)" if unit_bit else ""))
    if spots:   # Lumen10 2026-12-02
        keep += spot_light_items(spots, len(keep), scale)
        log.append("spot lights: %d from LP1 (uSpotLight made from the uPointLight template), colour x %g" % (len(spots), scale))
    return s.encode(keep, setval=setval), log


def lp1_level_curve(lv, c, n=8):
    """LP1 uLevelCorrectFilter for channel c (XfFilter ps: saturate((x - inB) / (inW - inB) * (outW - outB) + outB)
    ^ (1 / gamma), 0-255 units) sampled at n points x = i / (n - 1) -> (xs, ys) in 0-1."""
    inB, inW = lv["mInputBlack"][c] / 255.0, lv["mInputWhite"][c] / 255.0
    outB, outW, g = lv["mOutputBlack"][c] / 255.0, lv["mOutputWhite"][c] / 255.0, lv["mInputGamma"][c] or 1.0
    xs = [i / (n - 1) for i in range(n)]
    ys = []
    for x in xs:
        y = (x - inB) / max(1e-6, inW - inB) * (outW - outB) + outB
        ys.append(max(0.0, min(1.0, y)) ** (1.0 / g))
    return xs, ys


def curve_val(xs, ys):
    """MtHermiteCurve value: x[8] then y[8] (unused points padded with 1.0, as LP2's own curves)."""
    xs = list(xs) + [1.0] * (8 - len(xs))
    ys = list(ys) + [1.0] * (8 - len(ys))
    return struct.pack("<16f", *(xs + ys))


IDENTITY_CURVE = curve_val([0.0, 1 / 3, 2 / 3, 1.0], [0.0, 1 / 3, 2 / 3, 1.0])

# ------------------------------------------------------------------ LP1 look, measured against real LP1 (Lumen2 2026-11-03)
# filters "lp1": LP1's own post chain rebuilt on LP2's filters, tuned at 10 matched s223 views of real LP1 (game\LP1run,
# work\lp1ref; notes\lp1-look.md "s223 lighting and effects (Lumen2)"):
#   - LP1 uLevelCorrectFilter (shader: pow(saturate((c - inB) / (inW - inB) * (outW - outB) + outB), 1 / gamma), 0-255
#     units; LP1 0x00582CF0 passes 1 / gamma) as LP2's per-channel tone curves, sampled densely in the darks where
#     most pixels are, then LP1_LOOK_CORR (the measured remainder, display 0-255, identity above its last point);
#   - LP2 exposure: middle grey = LP1 mMiddleGray x LP1_LOOK_EXPOSURE (s223: 0.25 -> 0.62);
#   - fog: LP1's linear start / end (LP2 mDistanceCurve made linear) with the colour x LP1_LOOK_FOG_GAIN (LP2's fog is
#     a post pass on its HDR scene; LP1 adds it in the material before its x0.5 HDR encode);
#   - bloom: LP1's white colour x BloomScale (<= 1.2) and LP1's threshold.
# Measured result (mean RGB of the views, LP1 vs ours): notes. Stages in LP1_LOOK_STAGES get it by default.
# Chris, 2026-11-05: "just remove the filter and make the exposure not too bright, that hurts my eyes": no stage gets
# the LP1 filter by default any more (--filters lp1 still builds it); LP2's own colour pipeline stays neutral
# ("off"). EXPOSURE_FIX keeps a fixed exposure (tone map luminance min = max, so the view direction changes nothing)
# and a comfortable middle grey per stage: outdoor snow below clipping with its texture visible, interiors dark.
LP1_LOOK_STAGES = set()
EXPOSURE_FIX = {
    # luminance L fixed (brightness ~ middle grey x L); measured in LP2t at the matched views (Lumen2 2026-11-05):
    # s104 L 3.0 left the snow slope 32 % clipped (glare); 2.3: snow p95 ~243, nothing clipped, interiors as dark as
    # real LP1. s223 3.0 = real LP1's mean (41 vs 43). s111 3.0 was 1.5x LP1 (89 vs ~58); 2.0 brings it near.
    "s223": dict(lum=3.0, midgray=0.45),
    "s104": dict(lum=2.3, midgray=0.45),
    "s111": dict(lum=2.0, midgray=0.45),
}
# Lumen4 2026-11-24: LP1's own fog on these stages ("off" filters otherwise keep 1-08's eased distance curve and the
# fog colour x1). LP1 fogs per pixel in XfMaterialStandard: f = clamp((d - start) / (end - start), 0, density), colour
# lerp before its x0.5 HDR encode (LP1 ps: min(t, gXfFogColor.w); sCamera::Viewport vfunc_05 0x0042FC5D sets
# gXfFogFactor = (start, 0, 1 / (end - start)) and gXfFogColor = (rgb, density)): a linear ramp that stops at the
# density, where 1-08's ease curve x density reaches it only at the far end. LP2's post fog needs the colour x2
# (Lumen2, s223). Measured on s104's 31 look views (fit residual against real LP1, work\scratch\lumen4\fogeval):
# top-quarter (sky / distance) error 23.6 -> 17.9 levels, luma 12.5 -> 12.2. s223 (dense teal fog starting 50 m
# behind the camera) came out worse with it (luma 6.5 -> 10.5 on its 9 views), s111 (density 0.25) the same, so only
# s104 has it. Changing it changes the stage's neutral image, so its LP1 look (lp1_look_fit.json) is refitted with it;
# Mission 2 stages keep theirs (Chris 2026-11-24: Missions 0 / 1 first, others no worse).
LP1_FOG_STAGES = {"s104", "s102", "s105", "s106", "s121", "s123", "s124"}   # Look9 2026-12-24: + Mission 2, whose look is LP1's own exposure and curve now, no fit
# Lumen7 2026-11-28: what fogs s104 is LP2's MATERIAL fog (the fog table every scenery / sea / backdrop / sprite shader
# reads; hiding uColorFog's post pass changes nothing), and the table variants never read fFogDensity (Fog's shader
# reflection): the amount is the curve itself. min(t / density, 1) therefore reached 1.0 at 130 m and stayed there,
# with the colour x2 brighter than the lit snow: the far sea and the icebergs went white within ~300 m. LP1 is
# f = min(t, density) of its plain colour, mixed before its x0.5 HDR encode. s104's scenery is lightmap-lit, and our
# lightmap path has no x0.5 (--light-scale only scales the dynamic lights), so LP1's own colour x1 keeps LP1's fog /
# scenery ratio. Measured (25 review views, LP1 grade, work\scratch\lumen7): x0.5 left the far sea / sky too dark
# (z_roof_top luma 120, LP1 154), x1 134 with the iceberg and grey sea as LP1's; x2 + the old curve: white.
# LP1_FOG_OLD=1 = Lumen4's curve / colour x2; LP1_FOG_GAIN overrides the colour gain.
# Lumen19 2026-12-06: 1-08's fog layouts carry colour curves mRCurve / mGCurve / mBCurve = x [0, 1, 1 ..], y [0, 1, 1 ..]:
# a ramp from 0 to 1 over the fog distance, and LP2's table fog colour is curve(t) x mFogColor, so its fog colour fades in
# from BLACK with distance (s104: at 90 m, t 0.43, the fog mixed in 43 % of LP1's colour and added ~1 level). LP1's fog
# colour is flat. Measured in the s104 warehouse looking out of the doorway (a_roof_in, identity look, effects off): ramp
# (50, 56, 62), flat 1 (73, 81, 91), LP1 (nofx) far brighter / whiter; the doorway was "the outside 3x darker from inside"
# (Lumen17). LP1_FOG_FLAT_COLOR=0 keeps the ramp.
# Stages that get the flat colour: every LP1_FOG_STAGES stage, plus these (1-08's eased distance curve kept, colour
# flat). s223 (Lumen19 2026-12-08): the stairwell s7 at its gameplay pose went -9.7 -> -0.9 luma vs LP1, but the old
# look drew the route views ~+8 brighter with it; the look is refitted on flat-fog identity shots in the same change
# (lp1_look_fit.json s223: route + v01..v10 mean block |dY| 14.3 ramp -> 13.3 flat + refit).
LP1_FOG_FLAT_COLOR = os.environ.get("LP1_FOG_FLAT_COLOR", "1") != "0"
FOG_FLAT_COLOR_STAGES = {"s223"}
LP1_FOG_OLD = os.environ.get("LP1_FOG_OLD") == "1"
LP1_FOG_GAIN = 2.0 if LP1_FOG_OLD else float(os.environ.get("LP1_FOG_GAIN", "1.0"))
LP1_LOOK_EXPOSURE = 2.48
LP1_LOOK_FOG_GAIN = 2.0
LP1_LOOK_XS = [0.0, 0.02, 0.05, 0.09, 0.14, 0.22, 0.4, 1.0]
LP1_LOOK_CORR = {0: [(0, 0), (8, 5), (16, 8), (32, 24), (48, 42), (64, 64)],
                 1: [(0, 3), (8, 13), (16, 21), (32, 33), (48, 47), (64, 66)],
                 2: [(0, 2), (8, 13), (16, 21), (32, 33), (48, 45), (64, 62)]}


# per-stage tuning measured against real LP1 (missing keys: the s223 values above). s104 / s111 (Lumen2 2026-11-03,
# 8 matched views each): LP1's levels formula didn't carry over (s104's out white 180 / gamma 0.5 would cap the snow at
# about 125, while real LP1's snow is 230-255), so their tone curves are the measured transfer from our "filters off"
# image (LP2 middle grey 0.45; s104 with its _OM occlusion baked, stage_mod.OM_STAGES) to LP1's, over all views
# (s111 without view b06, where LP1 doesn't draw the boss chamber from outside). work\scratch\lumen2\fit.py.
LP1_LOOK_TUNE = {
    # Lumen2 2026-11-04 (Chris: "LP1 outside is super bright", "brighter in certain directions"): the 2026-11-03
    # curves were fitted on shots taken 0.3-0.8 s after each camera cut, before either game's exposure had settled, and
    # LP2's eye adaptation (mMinLuminance 0.1 .. mMaxLuminance 3.0, 1-08's) brightened the screen when looking at
    # some directions. Now: exposure fixed (lum = (L, L): no adaptation, nothing depends on the view direction;
    # brightness ~ mMidGray x L) and the curves refitted on settled shots (4 s after each cut, both games) of 16
    # gameplay-height 360 pans + the matched views, composed onto the previous curves (work\scratch\lumen2\fit.py
    # --prev). Views with LP1's blizzard haze (effects we don't have) are left out of s104's fit.
    "s223": dict(midgray=0.62, fog=2.0, lum=(3.0, 3.0), curve={0: [(0, 0.6), (16, 1.0), (32, 4.4), (48, 8.8), (64, 21.2), (96, 71.4), (144, 140.5), (255, 255.0)], 1: [(0, 8.5), (16, 12.7), (32, 20.3), (48, 28.5), (64, 38.7), (96, 83.5), (144, 166.1), (255, 255.0)], 2: [(0, 6.9), (16, 10.7), (32, 19.9), (48, 27.3), (64, 35.0), (96, 74.2), (144, 164.1), (255, 255.0)]}),
    # s104: LP1's bloom threshold 0.8 bloomed the white wreck at the start in LP2 (real LP1 shows no glow): 2.0 as s223
    "s104": dict(midgray=0.45, fog=1.0, bloom=2.0, lum=(2.6, 2.6), curve={0: [(0, 0.2), (16, 11.8), (40, 53.9), (64, 98.5), (96, 126.6), (128, 183.9), (176, 226.0), (255, 255.0)], 1: [(0, 1.4), (16, 17.0), (40, 79.0), (64, 128.1), (96, 167.9), (128, 203.2), (176, 244.3), (255, 245.8)], 2: [(0, 1.6), (16, 20.7), (40, 93.3), (64, 144.8), (96, 193.0), (128, 221.0), (176, 247.9), (255, 247.9)]}),
    "s111": dict(midgray=0.45, fog=1.0, lum=(3.1, 3.1), curve={0: [(0, 1.0), (16, 1.0), (40, 2.6), (64, 34.3), (96, 85.8), (128, 113.7), (176, 162.0), (255, 255.0)], 1: [(0, 0.3), (16, 0.3), (40, 1.9), (64, 32.3), (96, 78.2), (128, 109.8), (176, 150.5), (255, 255.0)], 2: [(0, 0.0), (16, 0.0), (40, 1.5), (64, 26.2), (96, 70.4), (128, 107.6), (176, 146.1), (255, 254.9)]}),
}


def lp1_look_apply_tune(stage, exposure=None, fog=None, corr=None):
    """set LP1_LOOK_EXPOSURE / FOG_GAIN / CORR for one stage: LP1_LOOK_TUNE[stage], then command-line overrides"""
    t = dict(LP1_LOOK_TUNE.get(stage, {}))
    if exposure is not None: t["exposure"] = exposure
    if fog is not None: t["fog"] = fog
    if corr is not None:
        for k in ("corr", "curve", "midgray"):
            if k in corr:
                t[k] = {int(c): [tuple(p) for p in v] for c, v in corr[k].items()} if k != "midgray" else corr[k]
        if "lum" in corr:
            t["lum"] = tuple(corr["lum"])
    g = globals()
    if "exposure" in t: g["LP1_LOOK_EXPOSURE"] = t["exposure"]
    if "fog" in t: g["LP1_LOOK_FOG_GAIN"] = t["fog"]
    if "corr" in t: g["LP1_LOOK_CORR"] = t["corr"]
    g["LP1_LOOK_CURVE"] = t.get("curve")      # measured transfer used as the tone curves (no levels formula)
    g["LP1_LOOK_MIDGRAY"] = t.get("midgray")  # absolute LP2 middle grey (else LP1's x LP1_LOOK_EXPOSURE)
    g["LP1_LOOK_BLOOM"] = t.get("bloom")      # bloom threshold override (else LP1's)
    g["LP1_LOOK_LUM"] = t.get("lum")          # (min, max) LP2 adaptation luminance limits (LP1 adapts far less)
    return t


LP1_LOOK_CURVE = None
LP1_LOOK_MIDGRAY = None
LP1_LOOK_LUM = None
LP1_LOOK_BLOOM = None


def lp1_look_curve(lv, c):
    """(xs, ys) of LP2 tone curve channel c for LP1 levels lv, with the measured correction; or, for stages tuned with
    a measured transfer (LP1_LOOK_TUNE[stage]["curve"], display 0-255 points), that transfer"""
    if LP1_LOOK_CURVE:
        pts = LP1_LOOK_CURVE[c]
        return [x / 255.0 for x, y in pts], [y / 255.0 for x, y in pts]
    inB, inW = lv["mInputBlack"][c], lv["mInputWhite"][c]
    outB, outW, g = lv["mOutputBlack"][c], lv["mOutputWhite"][c], lv["mInputGamma"][c] or 1.0
    ys = []
    for x in LP1_LOOK_XS:
        y = ((x * 255.0 - inB) / max(1e-6, inW - inB) * (outW - outB) + outB) / 255.0
        y = max(0.0, min(1.0, y)) ** (1.0 / g)
        v, t = y * 255.0, LP1_LOOK_CORR[c]
        if v < t[-1][0]:
            for (a, b), (a2, b2) in zip(t, t[1:]):
                if a <= v <= a2:
                    y = (b + (b2 - b) * (v - a) / (a2 - a)) / 255.0
                    break
        ys.append(y)
    return LP1_LOOK_XS, ys


def patch_filter(d, env, filters="off", midgray=None, lum=None, lp1_fog=False, flat_fog_color=None):
    """Fog (all SceneBox layouts) plus the post filters. filters: "off" (Chris, 2026-11-01: "just remove filters"):
    every filter in 1-08's Filter scheduler neutral: colour correctors' mEnable 0, tone curves and tone-map adjust
    curve identity, bloom threshold 1000, depth-of-field blur limits 0; the tone-mapping operator itself stays (LP2
    renders in HDR and needs it for exposure). "lp2": 1-08's filters as they are. "lp1grade": Lumen's LP1 levels in the
    tone curves, adjust curve identity, correctors off, LP1 bloom colour (notes\\lp1-look.md §4/§5)."""
    s = stage_mod.Sdl(d)
    setval, log = {}, []
    lp1_grade = white_bloom = filters == "lp1grade"
    if filters in ("off", "lp1"):   # Lumen2 2026-11-03: "lp1" starts from "off"
        names = []
        for i, r in enumerate(s.recs):
            nm = s.name(r)
            if nm == "mEnable":
                setval[i] = struct.pack("<I", 0)
            elif nm in ("mToneCurveR", "mToneCurveG", "mToneCurveB", "mAdjustCurve"):
                setval[i] = IDENTITY_CURVE
            elif nm == "mBloomThrethold":
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([1000.0] * (r[0] >> 16)))
            elif nm in ("mNearBlurLimit", "mFarBlurLimit"):
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([0.0] * (r[0] >> 16)))
            else:
                continue
            names.append(nm)
        log.append("post filters off: %s (tone-mapping operator kept)" % ", ".join(sorted(set(names))))
    if midgray:
        # Chris/Lumen 2026-11-01 ("the grey doesn't look right"): with the filters off, lit snow topped out near 190/255;
        # the tone map's middle grey (1-08: 0.35 / 0.38 / 0.385 keyed) goes to one value. 0.5-0.6 clipped 20 % of the image.
        for i, r in enumerate(s.recs):
            if s.name(r) == "mMidGray":
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([midgray] * (r[0] >> 16)))
                log.append("tone-map middle grey %.3f (all %d keys)" % (midgray, r[0] >> 16))
    # job 06 look fixes (Lumen): LP1's levels filter into LP2's per-channel tone curves, LP2 1-08's own grade (adjust
    # curve, contrast and saturation correctors) off; bloom colour LP1's (white x BloomScale, at most 1.2) instead
    # of 1-08's blue (0.73, 0.86, 0.98)
    lv = env.get("levels")
    if lp1_grade and lv:
        for i, r in enumerate(s.recs):
            nm = s.name(r)
            if nm in ("mToneCurveR", "mToneCurveG", "mToneCurveB"):
                setval[i] = curve_val(*lp1_level_curve(lv, "RGB".index(nm[-1])))
            elif nm == "mAdjustCurve":
                setval[i] = IDENTITY_CURVE
            elif nm == "mEnable" and s.name(s.recs[r[1]]) == "mCorrector":
                setval[i] = struct.pack("<I", 0)
        log.append("grade: LP1 levels %s -> tone curves R %s; adjust curve identity; correctors off" % (
            {k: v for k, v in lv.items()}, [round(y, 3) for y in lp1_level_curve(lv, 0)[1]]))
    elif lp1_grade:
        log.append("grade: no LP1 LevelCorrectFilter in this pack; LP2 1-08's grade kept")
    if white_bloom:
        tm = env.get("tonemap", {})
        k = min(1.2, tm.get("BloomScale", 1.0))
        bc = [x * k for x in tm.get("mBloomColor", [1.0, 1.0, 1.0])]
        i = next((i for i, r in enumerate(s.recs) if s.name(r) == "mBloomColor"), None)
        if i is not None:
            setval[i] = f4(*bc, 0.0)
            log.append("bloom colour %s (LP1 colour x BloomScale %.2f, capped at 1.2)" % ([round(x, 3) for x in bc], k))
    fog_gain = 1.0
    if filters == "lp1":   # Lumen2 2026-11-03: LP1's post chain, measured against real LP1 (LP1_LOOK_* above)
        tm = env.get("tonemap", {})
        k = min(1.2, tm.get("BloomScale", 1.0))
        thr = LP1_LOOK_BLOOM or tm.get("mBloomThreshold", 2.0)
        for i, r in enumerate(s.recs):
            nm = s.name(r)
            if nm in ("mToneCurveR", "mToneCurveG", "mToneCurveB") and (lv or LP1_LOOK_CURVE):
                setval[i] = curve_val(*lp1_look_curve(lv, "RGB".index(nm[-1])))
            elif nm == "mMidGray" and (LP1_LOOK_MIDGRAY or tm.get("mMiddleGray")):
                v = LP1_LOOK_MIDGRAY or tm["mMiddleGray"] * LP1_LOOK_EXPOSURE
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([v] * (r[0] >> 16)))
            elif nm == "mBloomThrethold":
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([thr] * (r[0] >> 16)))
            elif nm == "mBloomColor":
                setval[i] = f4(k, k, k, 0.0)
            elif nm == "mDistanceCurve":
                setval[i] = IDENTITY_CURVE
            elif nm in ("mMinLuminance", "mMaxLuminance") and LP1_LOOK_LUM:
                v = LP1_LOOK_LUM[0 if nm == "mMinLuminance" else 1]
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([v] * (r[0] >> 16)))
        fog_gain = LP1_LOOK_FOG_GAIN
        log.append("LP1 look: levels %s as tone curves (+ measured correction), middle grey %.3f (LP1 %.3f x %.2f), "
                   "bloom threshold %g colour %.2f, fog x%.1f, linear fog distance" % (
                       lv, LP1_LOOK_MIDGRAY or tm.get("mMiddleGray", 0) * LP1_LOOK_EXPOSURE, tm.get("mMiddleGray", 0), LP1_LOOK_EXPOSURE,
                       thr, k, fog_gain) + ("; exposure fixed: luminance %s" % (LP1_LOOK_LUM,) if LP1_LOOK_LUM else ""))
    fc = env["fog"]["color"]
    if lp1_fog and filters != "lp1":   # Lumen4 2026-11-24 (LP1_FOG_STAGES)
        fog_gain = LP1_FOG_GAIN
        D = min(1.0, max(0.05, fc[3]))
        xs = [0, D / 4, D / 2, 3 * D / 4, D, D + (1 - D) / 3, D + 2 * (1 - D) / 3, 1]
        ys = [min(x / D, 1.0) for x in xs] if LP1_FOG_OLD else [min(x, D) for x in xs]   # Lumen7 2026-11-28
        cv = curve_val(xs, ys)
        for i, r in enumerate(s.recs):
            if s.name(r) == "mDistanceCurve":
                setval[i] = cv
        log.append("LP1 fog: distance curve %s (LP1's clamp(t, 0, density); the table fog ignores the density), colour x%.1f" % (
            ("min(t / %.2f, 1)" if LP1_FOG_OLD else "min(t, %.2f)") % D, fog_gain))
    if flat_fog_color is None:
        flat_fog_color = lp1_fog
    if flat_fog_color and LP1_FOG_FLAT_COLOR and filters != "lp1":   # Lumen19 2026-12-06 (see LP1_FOG_FLAT_COLOR)
        for i, r in enumerate(s.recs):
            if s.name(r) in ("mRCurve", "mGCurve", "mBCurve"):
                setval[i] = curve_val([0.0, 1.0], [1.0, 1.0])
        log.append("fog colour curves flat 1 (1-08's ramp from black removed; LP1's fog colour is flat)")
    fc = [x * fog_gain for x in fc[:3]] + [fc[3]]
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
            # LP1 has no height fog. 1-08's layout 2 has height fog below y = -1000 (full at -10000, density 0.8);
            # most LP1 stages lie far lower (s102 at y = -15700), so they sat in thick pale haze (job 06, in game).
            # Density 0 switches it off.
            setval[i] = f4(fc[0], fc[1], fc[2], 0.0)
    log.append("fog (all %d SceneBox layouts): start %g end %g colour %s; height fog off (density 0)" % (
        n, env["fog"]["start"], env["fog"]["end"], [round(x, 3) for x in fc]))
    if lum:   # Lumen2 2026-11-05: fixed exposure (EXPOSURE_FIX / --fix-lum), any filter mode
        for i, r in enumerate(s.recs):
            if s.name(r) in ("mMinLuminance", "mMaxLuminance"):
                setval[i] = struct.pack("<%df" % (r[0] >> 16), *([lum] * (r[0] >> 16)))
        log.append("exposure fixed: tone-map luminance %g (min = max)" % lum)
    return s.encode(setval=setval), log


def patch_effect(d, drop_weather=True, effect_hemi=None, drop_rt_demo=True):
    """Drop the weather emitters (uPlanetEffectVFR objects that play effect\\efl_SCR\\...), keep the rest. With
    effect_hemi (LP1's sNNNscr08 hemisphere, group 0x100), set the effect hemisphere light's colours (job 06)."""
    s = stage_mod.Sdl(d)
    setval = {}
    cls = mtlib.lp2_classes()
    drop = set()
    log = []
    for oi, name, fields in s.objects():
        refs = [s.resref(s.recs[f])[1] for f in fields if (s.recs[f][0] & 0xFF) == 0x0B]
        if drop_weather and cls.get(s.recs[oi][3], {}).get("name") == "uPlanetEffectVFR" and any("efl_SCR" in p for p in refs):
            drop |= {oi, *fields}
            log.append("weather emitter %s (%s) removed" % (name, refs[0]))
        elif drop_rt_demo and any("efl_RT_DEMO" in p for p in refs):
            # 1-08's story effect (effect\efl_RT_DEMO\rt_a901\..., object 000_00): LP2 cutscene content in every LP1 stage
            drop |= {oi, *fields}
            log.append("LP2 cutscene effect %s (%s) removed" % (name, refs[0]))
    if effect_hemi:
        h = find(s, None, "uHemiSphereLight")
        setval[find(s, None, "uHemiSphereLight", "mColor")] = f4(*effect_hemi["color"][:3], 0.0)
        setval[find(s, None, "uHemiSphereLight", "mRevColor")] = f4(*effect_hemi["rev"][:3], 0.0)
        log.append("effect hemisphere light (particles): colour %s reverse %s (LP1 scr08)" % (
            [round(x, 3) for x in effect_hemi["color"][:3]], [round(x, 3) for x in effect_hemi["rev"][:3]]))
    keep = [i for i in range(s.n) if i not in drop]
    return s.encode(keep, setval=setval), log


def weather_on(o):
    """An LP1 SceneBox zone has falling weather: a weather type set and a particle rate above 0 (Horizon: s621/s622
    and some s106/s131 zones set the generator with rate 0 and colour 0, i.e. no particles)."""
    return bool(o["SUCCESS WEATHER TYPE GENERATOR"] or o["SUCCESS WEATHER TYPE SCROLL"]) and o["SUCCESS EFFECT RATE"] > 0


def lp1_weather(stage):
    """Weather (snow emitters) on or off for an LP1 stage, from its rSceneBoxLayout zones: for a sample of the walk
    collision's floor faces, the most specific zone (lowest PRIORITY number: s112's caves are 64/48 inside the 112 'world'
    zone) decides; weather is on if most of the walkable ground has SUCCESS WEATHER TYPE GENERATOR / SCROLL set.
    Returns (on, fraction, at_start). The SBL uses XFS types 15 (u8x4 colour) and 21 (f32x4 colour) that xfs8
    doesn't know; they are read as raw bytes here."""
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    import lp1_geo

    class X(xfs8.XFS):
        def _val(self, pr):
            if pr["type"] in (15, 21):
                v = self.d[self.pos:self.pos + pr["size"]]
                self.pos += pr["size"]
                return v
            return xfs8.XFS._val(self, pr)
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    _, info = lp1_start_frame(arc, stage)
    start = (info or {}).get("start")
    zones = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rSceneBoxLayout"):
            for o in X(e.data).root["mpLayoutInfoList"]:
                if o:
                    xs = [o["p->mSetPos%d" % k][0] for k in range(4)]
                    zs = [o["p->mSetPos%d" % k][2] for k in range(4)]
                    zones.append((o["PRIORITY"], min(xs), max(xs), min(zs), max(zs), o["p->mPosY"], o["p->mPosY"] + o["p->mHeight"],
                                  weather_on(o)))

    def at(p):
        best = None
        for z in zones:
            if z[1] <= p[0] <= z[2] and z[3] <= p[2] <= z[4] and z[5] - 1 <= p[1] <= z[6]:
                if best is None or z[0] < best[0]:
                    best = z
        return None if best is None else best[7]
    if not zones:
        return False, 0.0, None
    # sample walkable ground: centroids of the upward-facing faces of the walk collision (atari*), so a cave's
    # outer shell and roof don't count
    pts = []
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rCollision") and "atari" in e.name.lower():
            c = lp1_geo.Lp1Collision(e.data)
            step = max(1, len(c.faces) // 3000)
            for a_, b_, c_, attr in c.faces[::step]:
                A, B, C = c.verts[a_], c.verts[b_], c.verts[c_]
                u = [B[i] - A[i] for i in range(3)]; v = [C[i] - A[i] for i in range(3)]
                ny = u[2] * v[0] - u[0] * v[2]
                L = sum(x * x for x in (u[1] * v[2] - u[2] * v[1], ny, u[0] * v[1] - u[1] * v[0])) ** 0.5 or 1
                if abs(ny) / L > 0.5:
                    pts.append(tuple((A[i] + B[i] + C[i]) / 3 + (60 if i == 1 else 0) for i in range(3)))
    vals = [at(p) for p in pts]
    vals = [v for v in vals if v is not None]
    frac = sum(vals) / len(vals) if vals else 0.0
    return frac > 0.5, frac, (at(start) if start else None)


def write_weather_zones(stage, path, at_start):
    """Horizon (2026-11-02): LP1's weather zones for the DLL's per-zone switch (work\\dll\\src\\lp1_weather.cpp), as
    text: 'start <0|1>' and one 'zone <priority> <y0> <y1> <0|1> x0 z0 x1 z1 x2 z2 x3 z3' per rSceneBoxLayout zone
    (the four mSetPos corners in x/z; the DLL takes the lowest PRIORITY zone containing the camera). Returns the count."""
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8

    class X(xfs8.XFS):
        def _val(self, pr):
            if pr["type"] in (15, 21):
                v = self.d[self.pos:self.pos + pr["size"]]
                self.pos += pr["size"]
                return v
            return xfs8.XFS._val(self, pr)
    arc = mtlib.Arc(os.path.join(SRC1, stage + ".arc"))
    lines = ["# LP1 %s weather zones (rSceneBoxLayout, SUCCESS WEATHER TYPE GENERATOR / SCROLL); generated by env_mod.py" % stage,
             "start %d" % (1 if at_start else 0)]
    n = 0
    for e in arc.entries:
        if e.type == mtlib.lp1_type_id("rSceneBoxLayout"):
            for o in X(e.data).root["mpLayoutInfoList"]:
                if not o:
                    continue
                on = 1 if weather_on(o) else 0
                c = " ".join("%.1f %.1f" % (o["p->mSetPos%d" % k][0], o["p->mSetPos%d" % k][2]) for k in range(4))
                lines.append("zone %d %.1f %.1f %d %s" % (o["PRIORITY"], o["p->mPosY"], o["p->mPosY"] + o["p->mHeight"], on, c))
                n += 1
    stage_mod.write(path, ("\r\n".join(lines) + "\r\n").encode())
    return n


def merge_tables(groups):
    """Redirect tables -> one table with every key (class + LP2 path, case-insensitive) once. groups = [(label, lines)]
    in priority order; the first line for a key wins (the job-06 scoped DLL takes the first matching line).
    Comment lines are kept under a '# --- label' header; dropped duplicates are counted there."""
    seen, out = set(), []
    for label, lines in groups:
        body, dropped = [], 0
        for l in lines:
            if not l.strip() or l.startswith("#"):
                body.append(l)
                continue
            f = l.split("\t")
            key = (f[0].lower(), f[1].lower().replace("/", "\\")) if len(f) >= 2 else l
            if key in seen:
                dropped += 1
                continue
            seen.add(key)
            body.append(l)
        out.append("# --- %s%s" % (label, " (%d lines overridden above)" % dropped if dropped else ""))
        out += body
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default="s112")
    ap.add_argument("--area", default="aArea_1_08")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--frame", type=int, default=None, help="LP1 env frame (default: 60 x FILETR SET2 of the start zone)")
    # object light gain (sun + hemisphere). Tex 2026-11-08: 0.5 = LP1's own "x 0.5 HDR encode" (XfMaterialStandard
    # ends with colour x 0.5; lp1-look.md) applied to the light instead. Job 06's 1.5 was tuned against the then
    # over-bright scenery; after the _OM bake / LP1 look it drew objects and characters 3x too bright: flat-white
    # wrecks, rubble, barrels, Akrid (notes\visual-review.md P1). Matched against real LP1 in s123 / s104 (Tex.md).
    ap.add_argument("--light-scale", type=float, default=LIGHT_SCALE)
    ap.add_argument("--no-point-lights", action="store_true", help="leave LP1's point lights out (job 06 adds them)")
    # Lumen4 2026-11-24: LP1's x0.5 HDR encode ends every dynamic light's contribution, point lights included; Tex's
    # 0.5 covered only the sun / hemisphere, so the 0x2000 point lights (s223: 33, up to colour 10) stayed at x1 and
    # burned characters under them (s223 s3) while the sun / hemisphere left them dark elsewhere
    ap.add_argument("--lp1-fog", dest="lp1_fog", action="store_true", default=None, help="LP1's fog curve / colour (LP1_FOG_STAGES)")
    ap.add_argument("--no-lp1-fog", dest="lp1_fog", action="store_false", help="1-08's eased fog curve, colour x1")
    ap.add_argument("--point-light-scale", type=float, default=None, help="LP1 point light gain (default: --light-scale)")
    # job 06 look fixes (Lumen, notes\lp1-look.md §4-§6)
    ap.add_argument("--midgray", type=float, default=None,
                    help="tone-map middle grey (default 0.45 with --filters off, else 1-08's; 0 = keep 1-08's; "
                         "don't go above 0.5)")
    ap.add_argument("--filters", choices=("auto", "off", "lp2", "lp1grade", "lp1"), default="auto",
                    help="post filters of LP1 stages: auto (default: lp1 for LP1_LOOK_STAGES, else off), off (Chris 2026-11-01), "
                         "lp2 (1-08's grade, bloom, DOF as they are), lp1grade (LP1 levels in the tone curves, LP1 bloom "
                         "colour), lp1 (LP1's post chain measured against real LP1, Lumen2 2026-11-03)")
    ap.add_argument("--fix-lum", type=float, default=None, help="fixed tone-map luminance (min = max; Lumen2 2026-11-05)")
    ap.add_argument("--fix-midgray", type=float, default=None, help="middle grey with --fix-lum / EXPOSURE_FIX")
    ap.add_argument("--look-exposure", type=float, default=None, help="--filters lp1: LP2 middle grey / LP1 middle grey")
    ap.add_argument("--look-fog", type=float, default=None, help="--filters lp1: fog colour gain")
    ap.add_argument("--look-corr", default=None, help='--filters lp1: JSON {"corr"|"curve": {"0": [[x, y], ...], "1": ..., "2": ...}, "midgray": v}')
    ap.add_argument("--keep-rt-demo", dest="drop_rt_demo", action="store_false",
                    help="keep 1-08's rt_a901 cutscene effect object")
    ap.add_argument("--weather", choices=("auto", "keep", "off"), default="auto",
                    help="LP2's weather emitters: auto = as LP1's scene-box zone at the start position")
    ap.add_argument("--keep-weather", action="store_true", help="(job 05 spelling of --weather keep)")
    ap.add_argument("--walk-table", default=None,
                    help="walk+visible table to prepend in redirect_env_full*.txt (default: s112's job-05 table, or the "
                         "newest lpc\\redirect_walk*<stage>*visible*.txt)")
    ap.add_argument("--merge-only", action="store_true",
                    help="only rebuild redirect_env_full*<stage>.txt from the tables on disk (after build_stage.py)")
    a = ap.parse_args()
    if a.merge_only:
        return merge_only(a)
    env = lp1_env(a.stage, a.frame)
    sfx = "" if a.stage == "s112" else "_" + a.stage
    root = os.path.dirname(a.out)
    man_p = os.path.join(a.out, a.stage, "manifest_mod.json")
    man = json.load(open(man_p)) if os.path.exists(man_p) else {}
    models = [m["lp2"] for m in man.get("models", [])] or ["lpc\\scr\\stage1\\%s\\%s" % (a.stage, a.stage)]
    has_lp1_sky = len(models) > 1 and any(o.get("now") == models[1] for o in man.get("scheduler", {}).get("objects", []))
    weather = {"keep": True, "off": False}.get("keep" if a.keep_weather else a.weather)
    wx = lp1_weather(a.stage)
    if weather is None:      # auto: what LP1 shows at the start position (LP2's emitters can't follow LP1's zones)
        weather = bool(wx[2])
    area_arc = mtlib.Arc(os.path.join(SRC2, "arcXmlTmpPC", a.area + ".arc"))
    sch = {e.name.lower(): e for e in area_arc.entries if e.type == mtlib.type_id("rScheduler")}

    def tpl(kind, suffix):
        return sch["tool\\scheduler\\%s\\%s_%s" % (kind.lower(), a.area.lower(), suffix.lower())]
    rep = dict(lp1=env, weather=weather, weather_lp1=dict(on=wx[0], fraction=round(wx[1], 3), at_start=wx[2]), files=[], log=[])
    lines = ["# LPC resource redirects (track B, jobs 05/06): LP1 %s environment (fog, sun, ambient, shadow direction, weather)" % a.stage,
             "# in %s. Generated by work\\lp1-port\\env_mod.py. List it BEFORE redirect_visible / the walk table (first matching line wins), or use redirect_env_full*." % a.area]
    outs = []
    lt = tpl("Light", "Light_windows")
    sl = lp1_stage_lights(a.stage, env["frame"])
    rep["lp1_stage_lights"] = dict(points=len(sl["points"]), effect_hemi=sl["effect_hemi"])
    data, log = patch_light(lt.data, env, a.light_scale, [] if a.no_point_lights else sl["points"],
                            a.light_scale if a.point_light_scale is None else a.point_light_scale,
                            a.stage in UNIT_POINT_LIGHT_STAGES or not OBJ_LIGHT_OLD,
                            sl["spots"] if a.stage in SPOT_LIGHT_STAGES and SPOT_LIGHTS else ())   # Lumen10 2026-12-02
    rep["lp1_stage_lights"].update(spots=len(sl["spots"]), shadows=len(sl["shadows"]))
    centres = [] if OBJ_LIGHT_OLD else light_point_lines(a.stage)
    if sl["shadows"] or centres:   # Lumen10 2026-12-02: lp1_shadowlights.cpp reads it
        own = [] if OBJ_LIGHT_OLD else own_group_lines(env, sl["points"]) + centres
        stage_mod.write(os.path.join(a.out, a.stage, "env", "shadowlights.txt"), shadow_lights_txt(sl["shadows"], own=own).encode("ascii"))
        rep["files"].append("lpc\\%s\\env\\shadowlights.txt" % a.stage)
    outs.append((lt.name, "lpc\\%s\\env\\Light_%s" % (a.stage, a.area), data)); rep["log"] += log
    ft = tpl("Filter", "Filter_windows")
    if a.filters == "auto":   # Lumen2 2026-11-03: LP1's measured look where it was checked against real LP1
        a.filters = "lp1" if a.stage in LP1_LOOK_STAGES else "off"
    if a.filters == "lp1":
        lp1_look_apply_tune(a.stage, a.look_exposure, a.look_fog, json.loads(a.look_corr) if a.look_corr else None)
    midgray = a.midgray if a.midgray is not None else (0.45 if a.filters == "off" else 0.0)
    fix = EXPOSURE_FIX.get(a.stage, {}) if a.filters == "off" else {}
    if a.fix_lum is not None:
        fix = dict(fix, lum=a.fix_lum)
    if a.fix_midgray is not None:
        fix = dict(fix, midgray=a.fix_midgray)
    if fix.get("midgray") and a.midgray is None:
        midgray = fix["midgray"]
    data, log = patch_filter(ft.data, env, filters=a.filters, midgray=midgray, lum=fix.get("lum"),
                             lp1_fog=a.stage in LP1_FOG_STAGES if a.lp1_fog is None else a.lp1_fog,
                             flat_fog_color=a.stage in LP1_FOG_STAGES | FOG_FLAT_COLOR_STAGES)
    outs.append((ft.name, "lpc\\%s\\env\\Filter_%s" % (a.stage, a.area), data)); rep["log"] += log
    et = tpl("Effect", "Efc_360")
    data, log = patch_effect(et.data, drop_weather=not weather, effect_hemi=sl["effect_hemi"], drop_rt_demo=a.drop_rt_demo)
    outs.append((et.name, "lpc\\%s\\env\\Efc_%s" % (a.stage, a.area), data)); rep["log"] += log
    if weather:
        rep["log"].append("weather: LP2's emitters kept")
    rep["log"].append("LP1 weather: at the start %s, over %d%% of the walkable floor" % (wx[2], round(100 * wx[1])))
    # Horizon (2026-11-02): 1-08's falling snow (uPlanetEffectVFRWeather, from its script list's area0_snow2 entry) is
    # switched per LP1 zone by the DLL from this file (lp1_weather.cpp); the emitters above follow the start zone only
    nz = write_weather_zones(a.stage, os.path.join(a.out, a.stage, "env", "weather.txt"), bool(wx[2]))
    rep["files"].append("lpc\\%s\\env\\weather.txt" % a.stage)
    rep["log"].append("LP1 weather zones for the DLL: %d (lpc\\%s\\env\\weather.txt)" % (nz, a.stage))
    for lp2_name, rel, data in outs:
        stage_mod.Sdl(data)                     # parses back
        stage_mod.write(os.path.join(root, rel + ".sdl"), data)
        lines.append("rScheduler\t%s\t%s" % (lp2_name, rel))
        rep["files"].append(rel + ".sdl")
    stage_mod.write(os.path.join(a.out, "redirect_env%s.txt" % sfx), ("\r\n".join(lines) + "\r\n").encode())
    variants = [("redirect_env%s.txt" % sfx, lines)]
    if not has_lp1_sky:
        # no-sky variant: the Scr scheduler without LP2's sky domes (for LP1 stages without a sky model)
        scr = mtlib.Arc(os.path.join(SRC2, "nativePC", "arcLp2Xml", "autoArc", a.area + "_scr.arc"))
        st = next(e for e in scr.entries if e.name.lower() == ("tool\\scheduler\\scr\\%s_scr_windows" % a.area).lower())
        sdl, info = stage_mod.patch_scr(st.data, models[0], keep_names=("\0",))
        nosky = "lpc\\%s\\Scr_%s_windows_nosky" % (a.stage, a.area)
        stage_mod.write(os.path.join(root, nosky + ".sdl"), sdl)
        rep["files"].append(nosky + ".sdl")
        nl = lines + ["# no LP2 sky domes (LP1 %s has none): must win over redirect_visible's Scr line: list this table FIRST (the scoped DLL takes the first matching line)" % a.stage,
                      "rScheduler\t%s\t%s" % (st.name, nosky)]
        stage_mod.write(os.path.join(a.out, "redirect_env_nosky%s.txt" % sfx), ("\r\n".join(nl) + "\r\n").encode())
        variants.append(("redirect_env_nosky%s.txt" % sfx, nl))
    # visible + env without a walk table (fly in with F5; the player stands on 1-08's own ground)
    vis = os.path.join(a.out, "redirect_visible%s.txt" % sfx)
    if os.path.exists(vis):
        vl = open(vis, "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")
        head = "# = redirect_visible%s.txt + redirect_env%s.txt (no walk table: LP1 scenery + environment only)" % (sfx, sfx)
        stage_mod.write(os.path.join(a.out, "redirect_env_vis%s.txt" % sfx), ("\r\n".join([head] + vl + lines) + "\r\n").encode())
        rep["files"].append("lpc\\redirect_env_vis%s.txt" % sfx)
    # A/B variant (job 06): the scenery's cube with the borrowed area's faces (environment reflection back on)
    man_p = os.path.join(a.out, a.stage, "manifest_mod.json")
    cube = json.load(open(man_p)).get("cube") if os.path.exists(man_p) else None
    if cube and os.path.exists(os.path.join(os.path.dirname(a.out), cube + "_reflect.tex")):
        cl = lines + ["# A/B: scenery cube with the borrowed area's faces (environment reflection on, as before job 06's fix)",
                      "rTexture\t%s\t%s_reflect" % (cube, cube)]
        stage_mod.write(os.path.join(a.out, "redirect_env_cubereflect%s.txt" % sfx), ("\r\n".join(cl) + "\r\n").encode())
        variants.append(("redirect_env_cubereflect%s.txt" % sfx, cl))
    write_full(a, sfx, variants, rep)
    stage_mod.write(os.path.join(a.out, a.stage, "env", "env_report.json"), json.dumps(rep, indent=1).encode())
    print(json.dumps({k: v for k, v in env.items() if k != "tonemap"}))
    print("\n".join(rep["log"]))
    print("files", rep["files"])


def read_table(path):
    return open(path, "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")


def merge_only(a):
    """--merge-only (Drift, 2026-11-02): rebuild only redirect_env_full*<stage>.txt from the redirect_env*<stage>.txt
    tables already on disk, the current redirect_visible table and the current walk table. Nothing else is touched
    (the SDLs keep whatever options they were generated with). build_all_walk.py runs this after build_stage.py, so a
    stage rebuilt with new LP1 objects (objset_manifest.json) gets them in the table Warp loads (lpc\\stages.txt)."""
    sfx = "" if a.stage == "s112" else "_" + a.stage
    variants = []
    for v in ("redirect_env%s.txt", "redirect_env_nosky%s.txt", "redirect_env_cubereflect%s.txt"):
        p = os.path.join(a.out, v % sfx)
        if os.path.exists(p):
            variants.append((v % sfx, read_table(p)))
    if not variants:
        raise SystemExit("%s: no redirect_env%s.txt yet: run env_mod.py without --merge-only first" % (a.stage, sfx))
    rep = dict(files=[])
    write_full(a, sfx, variants, rep)
    print(a.stage, "merged:", rep["files"], "walk table", rep.get("walk_table"))


def write_full(a, sfx, variants, rep):
    import glob
    vis = os.path.join(a.out, "redirect_visible%s.txt" % sfx)
    # ready-made combined tables. The scene-scoping DLL (job 06) uses the FIRST line whose scope matches a key, so
    # every key is written once, highest priority first: our env lines (and the no-sky Scr line), then the current
    # redirect_visible_<stage>.txt, then the walk table (which embeds an older copy of redirect_visible).
    wt = a.walk_table
    if wt is None:
        if a.stage == "s112":
            wt = "redirect_walk_keep_notrig_hk_nav_visible.txt"
        else:
            # Permafrost's job-06 naming: redirect_<stage>_walk_keep_notrig_hk_nav_visible.txt (the s112 recipe)
            pref = "redirect_%s_walk_keep_notrig_hk_nav_visible.txt" % a.stage
            if os.path.exists(os.path.join(a.out, pref)):
                wt = pref
            else:
                cands = sorted(glob.glob(os.path.join(a.out, "redirect*%s*walk*visible*.txt" % a.stage)) +
                               glob.glob(os.path.join(a.out, "redirect_walk*%s*visible*.txt" % a.stage)), key=os.path.getmtime)
                wt = os.path.basename(cands[-1]) if cands else None
    rep["walk_table"] = wt
    if wt and os.path.exists(os.path.join(a.out, wt)):
        base = open(os.path.join(a.out, wt), "rb").read().decode("latin1").rstrip("\r\n").split("\r\n")
        cur_vis = open(vis, "rb").read().decode("latin1").rstrip("\r\n").split("\r\n") if os.path.exists(vis) else []
        for name, extra in variants:
            full = name.replace("redirect_env", "redirect_env_full")
            lines_out = merge_tables([("ours: %s" % name, extra), ("current redirect_visible%s.txt" % sfx, cur_vis),
                                      ("walk table %s" % wt, base)])
            stage_mod.write(os.path.join(a.out, full), ("\r\n".join(
                ["# = %s + redirect_visible%s.txt + %s, each key once, first wins (generated by env_mod.py; re-run it "
                 "after build_stage.py / stage_mod.py)" % (name, sfx, wt)] + lines_out) + "\r\n").encode())
            rep["files"].append("lpc\\" + full)


if __name__ == "__main__":
    main()
