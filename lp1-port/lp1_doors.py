"""LP1 doors (uOm83xx LP1-only classes) for our LP1 mission runtime (Hatch, 2026-11-02). Python 3 stdlib only.

python lp1_doors.py [stage ...] [--out <game>\\nativePC\\lpc] [--dry] [--lm-grey 0.55]

Default stages: s111 s223 (Missions 0 and 1). Per stage it writes (new files only, under game\\LP2\\nativePC\\lpc):
  lpc\\<stage>\\doors.txt                     the door table the DLL reads (work\\dll\\src\\lp1\\lp1_doors.cpp)
  lpc\\doors\\<model>\\<model>.mod            the LP1 door model as a static LP2 scenery model (MOD v0xC5, lightmap
                                             template, local space: the DLL places it with uCoord pos / angle)
  lpc\\doors\\<model>\\lpc_door_LM.tex        a flat grey lightmap (LP1 objects are lit, not lightmapped)
  lpc\\model\\om\\<model>\\*.tex              the model's own textures (lp1_tex.convert; lpc\\ + LP1 path, like the
                                             stage textures)
Nothing of Capcom's is touched; LP1 files are read from source-files\\LP1 (read only).

What the doors are in LP1 (LostPlanetDX10.exe; notes\\lp1-missions.md "LP1 doors (Hatch, 2026-11-02)"):
  uOm8300 (vtable 0x00BCF9E8): a 7.6 m x 9.5 m shutter (25-bone model + motion 0; OBJA box -380..380 x 0..950 x
    -30..30). userData[1] (vfunc +0x14C(1)) = 1 a working door, 2 broken (always open, sparks), 3 another variant.
    Update (slot 59 0x008839A0): s111 opens only when mission [5] 0x2000000 is set (uAk40's set-up at stage load, so
    it is open by the time you arrive: it is the hive's entrance) and never closes;
    other stages: opens when you are within 6 m in front, closes when you are behind it (s112/s113/s412).
    "Open" = motion 0 played back from its last frame (closed) to 0 + the push collision (+0xF40) and the hit
    collision (+0x10FC) switched off; closed = both on.
  uOm8318 (vtable 0x00BCC7E8): a 6.9 m x 5.5 m NEVEC gate (1 bone; slot 53 0x0087BAA0). userData[0] = mode:
    0 rises 5 m while mission [6] bit userData[1] is set, sinks when clear; 1 (s223): when the player's controlled
    unit is a VS (unit +0xB85 = category 2) -> flow advance (1, 1) at once (0x0065EB50: only a preload of the next
    flow row, d22x02; Mission 0 does NOT end here, End0 2026-11-08), 1.5 s later
    rises 5 m at 30 cm/frame, then sets mission [5] 0x800000; 2 sinks 10 m on the data-box flag userData[1].
We place the model as our own uScr (LP2 scenery unit) at the LP1 record's position/angle, and the DLL keeps you out
of the door's box while it is closed (own push-out; LP2's object collision isn't used).
"""
import argparse, collections, hashlib, json, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib, lp1_geo, lp1_mod, lp1_tex, lp1_osf, qa_inventory, lp1_shade

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
STOP = os.path.join(mtlib.WORK, "STOP")
B = chr(92)
DEFAULT_STAGES = ["s111", "s223"]
T_MODEL1, T_TEX1, T_OBA1 = 0x1041BD9E, 0x3CAD8076, 0x11C82587


# ------------------------------------------------------------------ which records become doors, and how
def door_rule(stage, cls, rec):
    """(kind, extra dict) for an LP1 door record, or (None, why) to leave it out."""
    ud = rec["userData"]
    if cls == "uOm8300":
        if ud[1] == 2:
            # Hive2 2026-11-24: LP1 init 0x00881170 puts userData[1] 2 at motion 0's frame 0 (the bind pose = the membrane
            # CLOSED over the hole), collision on, update off: a closed membrane that never moves (seen in game\LP1r:
            # s111 Om[0] high on the hall wall glows closed). Drawn as it is (bind pose), never opens.
            return "static", dict(what="closed_membrane")
        if ud[1] == 0:
            # Stage2 2026-11-07: s102's two shutters (userData 50, 0, 1). LP1 init 0x00881170 sets a pose and collision
            # only for userData[1] 1 / 2, and updateDoor 0x008839A0 does nothing unless it is 1 (3: FUN_00881B70).
            # Seen in LP1 (game\LP1e, free camera at (9413, -16467, 467)): the hole stands OPEN, only the frame parts
            # at its sides show (motion 0's first frame); our bind-pose bake shows the closed iris. Left out like the
            # broken ones. userData[2] 1 = brightness 1.3 (FUN_00702BE0).
            return None, "decor door (userData[1] 0): stands open in LP1 (seen in game), no motion -> not drawn"
        if stage == "s111":
            # LP1 0x008839A0: in s111 the door opens on mission [5] 0x2000000 (KIND 13 NO 6) and never closes again.
            # That bit is set by uAk40's SET-UP (slot 52, 0x0079E9D0: "if stage == 0x111: setMissionFlag(0x2000000, 5)"),
            # which runs when the stage's ObjSet units are created at load, not by its death (Hatch's first version and
            # the earlier notes had it as the death; Chris got stuck in front of the closed door, 2026-11-02). This
            # door is the hive's ENTRANCE: LP1's walk collision has no other way to the hive zones (h2, s0).
            # Final 2026-11-08: corrected in real LP1 (game\LP1j): LP1 creates a group's units when the group wakes, so the
            # set-up (and 13/6) comes with the boss group 6's wake (zone s0, inside the hive), and the closed iris does not
            # stop you: walking from (763, 1220, -30923) you pass it into the hall, h2 and s0 fire, then it opens. So: drawn
            # closed, walk-through (walk=1: no push-out), opens on 13/6; no setonload (lp1_final.cpp sets 13/6 at the wake).
            # Hive2 2026-11-24: and the other way round: frame 0 / the bind pose is the CLOSED membrane, motion 0's last
            # frame is OPEN (bones pulled to the rim). LP1's init holds userData[1] 1 at the last frame (open, collision
            # off), and 13/6 plays motion 0 backwards x2 (1.33 s): the iris CLOSES behind you at the boss wake and stays
            # shut in s111 (game\LP1r, work\scratch\hive2\lp1\iris_open_sheet.jpg). closeon=1: open until the flag,
            # then the closing flipbook (lp1_iris.py) and the push-out. The SE (OM_8300 request 12) plays at the trigger.
            return "flag", dict(flag="13:6", closeon=1, se="OM_8300:12")
        return "near", dict(range=600)   # proximity door (s112/s113/s412); runtime: opens in front within 6 m
    if cls == "uOm8318":
        if ud[0] == 1:
            # LP1 0x0087BAA0 mode 1: board a VS -> flow advance; +1.5 s rise 5 m at 30/frame; then mission [5] 0x800000
            # End0 2026-11-08: the "flow advance" 0x0065EB50 only preloads the next row (d22x02); it does not end Mission 0
            # (real LP1, game\LP1u: the mission goes on through the gate until Green Eye's cThinkEmAk10 cmd 0x10). clear=0;
            # the DLL ignores clear=1 unless [LP1Test] VsGateClear=1.
            return "vsgate", dict(rise=500, speed=900, delay=1.5, setflag="13:8", clear=0)
        if ud[0] == 0:
            return "lift", dict(flag="14:%d" % ud[1], rise=500, speed=600)
        if ud[0] == 2:
            return "sink", dict(flag="35:%d" % ud[1], rise=-1000, speed=150)
    if cls == "uOm8653":
        # Match 2026-11-07: s104's warehouse door (Mirror's compare: LP1's big green door, ours an open doorway to the
        # snowfield). LP1 uOm8653 (ctor 0x008E2730, a uOm86XX breakable): model / collision om8653, Havok link
        # collision, SE MT_HAVOK_HARD_METAL (0x008E27E0). It stands closed; only when its life runs out (die act ->
        # slot 63 0x008E2B20: effect 0x124, a Havok body, fades out over 200 frames, removed) is the doorway free.
        # Our stand-in: the closed panel with its box (kind static: never opens by itself; door 'mission door <n>
        # open' opens it). Breaking it by damage needs a damageable unit (not a scenery uScr): open item.
        return "static", dict(breakable=1)
    if cls == "uOm8207":   # Odds 2026-11-08: the windmill rotors turn: lp1_spin.py makes them (flipbook), not a door
        return None, "turning rotor: work\\lp1-port\\lp1_spin.py (lpc\\<stage>\\spin.txt)"
    if cls in PROPS:
        # Stage2 2026-11-07: LP1-only props (Mission 2). Drawn where LP1 places them, at LP1's angle; no push-out
        # (LP1's are small or Havok bodies; our box push only works for door-like panels). Never removed: breaking /
        # falling over is not ported (a scenery uScr takes no damage). PROPS says what each one is in LP1.
        return "prop", dict(what=PROPS[cls].split(":")[0].replace(" ", "_"))
    return None, "class/mode not handled"


# Stage2 2026-11-07: LP1-only objects of Mission 2 drawn as static props (kind 'prop'). What they are in LP1
# (LostPlanetDX10.exe; notes\lp1-missions.md "Mission 2 objects, radio, events (Stage2, 2026-11-07)"):
PROPS = {
    # uOm86xx family (base ctor 0x008D3390, getDTI 0x008D34A0): city debris with a life (+0x1214 / +0x1218); set-up
    # vfunc_52 0x008D34D0, hit reaction vfunc_62 0x008D3850 (below half life: effect 0x11D / 0x11F + SE OM_8635),
    # break / Havok part slot 63 0x008D5350. Model + rCollision + rObjAdj per class (model\om\<cls>\<cls>).
    "uOm861b": "panel: 3.5 m sheet-metal panel (uOm86xx debris)",
    "uOm861c": "panel: 2.5 m sheet-metal panel (uOm86xx debris)",
    "uOm861d": "panel: 3.3 m sheet-metal panel (uOm86xx debris)",
    "uOm861e": "panel: 4 m sheet-metal panel (uOm86xx debris)",
    "uOm8620": "pole: 11 m steel pole / beam lying or leaning (uOm86xx debris)",
    "uOm8621": "wall piece: 4 m concrete wall piece (uOm86xx debris)",
    "uOm8622": "wall piece: concrete wall piece (uOm86xx debris)",
    "uOm8623": "wall piece: 3.5 m wall piece (uOm86xx debris)",
    "uOm8624": "wall piece: 4.6 m wall piece (uOm86xx debris)",
    "uOm8625": "wall piece: 3.4 m wall piece (uOm86xx debris)",
    "uOm8626": "wall piece: 4.3 m wall piece (uOm86xx debris)",
    "uOm8627": "wall piece: 4 m wall piece (uOm86xx debris)",
    "uOm8628": "wall piece: 3.6 m wall piece (uOm86xx debris)",
    "uOm8629": "wall piece: 8.5 m tall wall piece (uOm86xx debris)",
    # Doors1 2026-12-23: uOm8200 is a dead soldier lying face down with two tanks on his back, not a gas canister (seen in
    # LP1, all five in s104). The name below stays: tests and tables use it.
    # uOm82XX: uOm8200 (ctor 0x00879B50, set-up uOm82XX::vfunc_52 0x00879C40): a 1.2 m canister lying on the ground;
    # it breaks into uOm8201 debris (LP1 has 161-197 uOm8201 after fights).
    "uOm8200": "canister: 1.2 m canister (uOm82XX, breaks into uOm8201 debris)",
    # uOm864a/b/c (uOm86XX; ctor 0x00893C70 / 0x00893F40): the glass windows of s124's brick building (seen in game:
    # without them its window frames are empty holes). LP1 breaks them: Havok link pieces om864a_01..04 /
    # om864b_01..09, SE OM_864A, shatter effect sl_OM om864a00.
    "uOm864a": "window: 1 x 1.5 m window pane, frame + glass (uOm86XX, shatters)",
    "uOm864b": "window: 2.7 x 1.9 m tall window (uOm86XX, shatters)",
    "uOm864c": "window: 1.5 x 0.6 m top window (uOm86XX)",
    # uOm8207 (s123, group 20): the two windmill rotors (11 m) on the towers above the arena (seen in game); LP1
    # vfunc_53 0x0087B460 turns each one by 0.2 deg per frame (6 deg/s) about its axle from a start angle of
    # userData[0] x 19 deg. Ours stand still (a scenery uScr can't turn: its model is baked into world space).
    "uOm8207": "windmill: 11 m windmill rotor turning 6 deg/s (still here)",
}
MODEL_DIR = {"uOm864b": "om864a", "uOm864c": "om864a"}   # models kept in another class's folder

# Props2 2026-11-08: the rest of Missions 0 / 1's LP1-only objects (audit #5) as props, and the "LP1 breakable":
# lines with breakable=1 are made damageable by work\dll\src\lp1\lp1_break.cpp (bullets / explosions / melee against
# the line's box; at life 0, or on its LP1 flag / zone, it breaks: SE + effect, then hidden like LP1's removal).
# What each one does in LP1 (LostPlanetDX10.exe; notes\lp1-missions.md "LP1 breakables (Props2, 2026-11-08)"):
PROPS.update({
    # uOm8604 (ctor 0x008A4030, uOm86XX): s223's 12 big NEVEC structures (12.6 x 22 x 17.6 m, 157 bones: Havok link
    # pieces), each with an invisible collision partner uOm8606 (spawned with it). LP1 life 100. Breaks (slot 63
    # 0x008A4530: effect 0xCA / 0xCB, SE OM_8604 request 12, quake, vibration) when its life runs out; userData[1] 19:
    # when you stand in x 11300..11600, z -60000..-59800 (checkBreak 0x008A4490); 0x1C / 0x1D: on LP1 word +0x103B0
    # bit 0x100 (vfunc_53 0x008A4420; no Mission 0 record uses them).
    "uOm8604": "structure: 22 m NEVEC structure (uOm86XX, breaks into Havok pieces)",
    # uOm8637 (ctor 0x008A4A60): s223's two 20 m bridge pieces (model scr\stage2\s223\om8637, 21 bones). LP1 life 1, a
    # hit only wobbles it (vfunc_62 0x008A4E00); it collapses (Havok) in Mission 0 when mission [5] 0x80 (13/24) is
    # set (checkCollapse 0x008A4DC0).
    "uOm8637": "bridge: 20 m bridge piece (collapses on mission [5] 0x80)",
    # uOm863f (ctor 0x0087CA30): s223 group 50's 1.6 m glass hatch; shatters into Havok pieces when mission [6]
    # 0x20000000 (14/2) is set (update 0x00880040). No life.
    "uOm863f": "hatch: 1.6 m glass hatch (shatters on mission [6] 0x20000000)",
})
MODEL_PATH = {"uOm8637": "scr\\stage2\\s223\\om8637"}   # Props2 2026-11-08: model not under model\om\<cls>

# Map111 2026-12-02 (parity s111-OB07): LP1 objects that LP1 LIGHTS (units under the stage's unit point lights, with
# specular masked by the _MM) but that we draw as flat-lightmapped scenery stand-ins. s111's iris uOm8300: in real LP1
# (LP1r, route tour 2026-12-02: work\scratch\map111\ab\w4.jpg, om8300_tex.jpg) the closed membrane glows near white
# where its _MM has the petals (the shutter blades) and warm orange between them; ours drew _BM x the 0.55 grey
# lightmap: a dull orange smudge. The look is baked into the model's _BM (rgb = BM x kd + MM x ks x tint, alpha kept
# for the alpha test) and the model's flat lightmap gets lm instead of --lm-grey. Fitted against LP1r's views
# w1 / w3 / w4 / r16 (A/B in LP2c, work\scratch\map111\ab\).
# Hive10 2026-12-22 (s111-OB01, "pale windows"): the bake stopped at 1.0, so the petals stayed grey-white and the spokes and
# the core dull; in LP1 the petals burn past white and the spokes / core come up orange-red (views w1..w4). Now the texture
# holds BM + MM x ks x tint and scale (the material's light scale, words 20..22) carries LP1's light level.
# gamma = contrast of the BM part (LP2's tone curve is
# softer than LP1's: without it the spokes came out cream). core = the hub, where LP1's
# blade tips turn away from the light and only the dark red BM is left: the MM part fades in between these two distances
# from the texture's middle (by eye from w1). LPC_IRIS="kd,ks,scale,gamma,core0,core1" for tests ("1.35,1.25,1,1,-2,-1" =
# before).
# Doors1 2026-12-23 (lead): back to the values of before; 0.5,1.0,2.2,1.4,0.07,0.13 burnt the petals white at 6.5 m
# (47 / 73 % of the middle against LP1's 0 / 9 %). Hive10 refits it with LP1's colour on team/hive11.
_IRIS = [float(x) for x in os.environ.get("LPC_IRIS", "1.35,1.25,1,1,-2,-1").split(",")]
GLOW_MODELS = {
    "om8300": dict(kd=_IRIS[0], ks=_IRIS[1], tint=(1.0, 0.93, 0.74), lm=1.0, scale=_IRIS[2], gamma=_IRIS[3], core=_IRIS[4:6]),
}


# Hive10 2026-12-23 (s111-OB01): the bake above can't be right from both sides. LP1 lights the membrane as an object, and its
# bright petals are the SHINE of s111's specular sun (attr 8, colour 5.0 / 3.96 / 3.0, power 16) under the _MM: seen from the hall
# they burn white, from the tunnel side (sun behind it) there is none and the veined orange _BM is left. So these models keep
# LP1's own _BM, take LP1's object light per vertex (as LIT_PROPS, x 0.5 = env_mod.LIGHT_SCALE) and reflect a cube that holds
# the sun's highlight: a texel in direction R is colour x ((1 + R.L) / 2) ^ (power / 2), which is pow(N.H, power) for N halfway.
# LPC_SUN_PROPS=0 = the bake of GLOW_MODELS.
SUN_PROPS = set(x for x in os.environ.get("LPC_SUN_PROPS", "uOm8300").split(",") if x and x != "0")
SUN_GROUP = 0x2002       # LP1's units and objects (Doors1 2026-12-22: every light whose group touches it)
SUN_GAIN = float(os.environ.get("LPC_SUN_GAIN", "1.0"))
SUN_K = 0.25             # cube texels are rgb / alpha: above this share of the peak the alpha carries the level (no banding)


def sun_cube_tex(cube, suns, power):
    """(LP2 cube like `cube` with the highlights of `suns` in its faces, their peak value). SH block as in `cube`."""
    import lp1_texdec
    h = lp1_tex.parse_lp2(cube)
    if h["format"] != 32 or h["mips"] != 1:
        raise ValueError("sun_cube_tex: a one-mip BC3 cube expected")
    first, n = struct.unpack_from("<I", cube, 0x14 + (0x6C if h["type"] == 6 else 0))[0], h["w"]
    peak = max(max(L["colour"][:3]) for L in suns)
    out = b""
    for face in range(6):
        px = []
        for j in range(n):
            for i in range(n):
                u, v = (2 * i + 1.0) / n - 1, (2 * j + 1.0) / n - 1
                d = _nrm(((1, -v, -u), (-1, -v, u), (u, 1, v), (u, -1, -v), (u, -v, 1), (-u, -v, -1))[face])   # D3D faces
                c = [0.0, 0.0, 0.0]
                for L in suns:
                    l = _nrm(L["dir"])
                    x = ((1 + sum(d[k] * l[k] for k in range(3))) / 2) ** (power / 2.0)
                    for k in range(3):
                        c[k] += L["colour"][k] / peak * x
                m = max(c)
                a = min(1.0, SUN_K / m) if m > 0 else 1.0
                px.extend(tuple(max(0, min(255, int(round(255 * y * a)))) for y in c) + (max(1, int(round(255 * a))),))
        out += bytes(lp1_texdec.encode_dxt5(n, n, bytes(px)))
    return cube[:first] + out + cube[first + len(out):], peak


def glow_bm(bm_tex, mm_tex, kd, ks, tint, gamma=1.0, core=None):
    """LP2 TEX v0x87 _BM (BC3) + its _MM (BC1) -> the same _BM with the LP1 lit look baked in (see GLOW_MODELS).
    All mips rebuilt from the new top level (2x2 averages, down to 32 px as LP2's chains)."""
    import lp1_texdec
    a, b, c, fmt = struct.unpack_from("<IIII", bm_tex, 4)
    w, h, nm = (b >> 17) & 0x1FFF, c & 0x1FFF, (b >> 4) & 31
    if fmt in (19, 25):
        raise ValueError("glow_bm: BC1 base maps not supported (om8300's is BC3)")
    bm = lp1_texdec.decode(23, w, h, bm_tex[struct.unpack_from("<I", bm_tex, 0x14)[0]:])
    a2, b2, c2, f2 = struct.unpack_from("<IIII", mm_tex, 4)
    mw, mh = (b2 >> 17) & 0x1FFF, c2 & 0x1FFF
    mm = lp1_texdec.decode(19 if f2 in (19, 25) else 23, mw, mh, mm_tex[struct.unpack_from("<I", mm_tex, 0x14)[0]:])
    px = bytearray(w * h * 4)
    bmv = [255.0 * (v / 255.0) ** gamma * kd for v in range(256)]
    for y in range(h):
        my = min(mh - 1, y * mh // h)
        for x in range(w):
            o, mo = (y * w + x) * 4, (my * mw + min(mw - 1, x * mw // w)) * 4
            m = (mm[mo] + mm[mo + 1] + mm[mo + 2]) / 765.0
            if core:
                f = (math.hypot(x / w - 0.5, y / h - 0.5) - core[0]) / (core[1] - core[0])
                f = max(0.0, min(1.0, f))
                m *= f * f * (3.0 - 2.0 * f)
            for k in range(3):
                px[o + k] = max(0, min(255, int(bmv[bm[o + k]] + 255.0 * m * ks * tint[k] + 0.5)))
            px[o + 3] = bm[o + 3]
    levels, lw, lh, cur = [], w, h, px
    while True:
        levels.append(lp1_texdec.encode_dxt5(lw, lh, bytes(cur)))
        if len(levels) >= nm or lw <= 32 or lh <= 32:
            break
        nw, nh = lw // 2, lh // 2
        nx = bytearray(nw * nh * 4)
        for y in range(nh):
            for x in range(nw):
                for k in range(4):
                    i0 = ((2 * y) * lw + 2 * x) * 4 + k
                    i1 = i0 + lw * 4
                    nx[(y * nw + x) * 4 + k] = (cur[i0] + cur[i0 + 4] + cur[i1] + cur[i1 + 4] + 2) // 4
        cur, lw, lh = nx, nw, nh
    n = len(levels)
    hdr = bm_tex[:8] + struct.pack("<I", (b & ~(31 << 4)) | (n << 4)) + bm_tex[12:20]
    start = len(hdr) + 4 * n
    table, body = bytearray(), bytearray()
    for lv in levels:
        table += struct.pack("<I", start + len(body))
        body += lv
    return hdr + bytes(table) + bytes(body)
# LP1 life (mLife read in LP1: s104 uOm8653 500, s223 uOm8604 100) and how each class breaks; se = LP1 SE bank of the
# object (work\lp1-port\lp1_voice.py SE_BANKS, Props2) and request; fx = an LP2 effect that is always resident
# (arcXmlTmpPC\aPowerOn): LP1's own break effects (0x124, 0xCA...) go through LP1's effect provider.
BREAK = {
    "uOm8653": dict(life=500, se="OM_8653:12", fx="effect\\efl_OM\\dmg_om___ikd_OMhanyouDMG_SL"),
    "uOm8604": dict(life=100, se="OM_8604:12", fx="effect\\efl_OM\\dmg_om___ikd_tank_koware"),
    "uOm8637": dict(life=0, se="OM_8637:12", fx="effect\\efl_OM\\dmg_om___ikd_OMhanyouDMG_SL", breakflag="13:24"),
    "uOm863f": dict(life=0, se="OM_863F:12", fx="effect\\efl_OM\\dmg_om___ikd_glassbreak", breakflag="14:2"),
    # Stage2's s124 windows: LP1 shatters them (Havok link pieces, SE OM_864A, effect sl_OM om864a00); one hit
    "uOm864a": dict(life=1, fx="effect\\efl_OM\\dmg_om___ikd_glassbreak"),
    "uOm864b": dict(life=1, fx="effect\\efl_OM\\dmg_om___ikd_glassbreak"),
    "uOm864c": dict(life=1, fx="effect\\efl_OM\\dmg_om___ikd_glassbreak"),
}


def props2_extra(stage, cls, rec, kind, extra):
    """Props2 2026-11-08: breakable keys (BREAK) + the LP1 group for a door line; extra is door_rule's dict."""
    if kind is None:
        return extra
    extra = dict(extra)
    extra["grp"] = rec["group"]
    b = BREAK.get(cls)
    if b:
        extra["breakable"] = 1
        extra.update(b)
        if cls == "uOm8604" and rec["userData"][1] == 19:
            extra["breakzone"] = "11300,11600,-60000,-59800"   # checkBreak 0x008A4490
        if cls == "uOm8604" and rec["group"] == 50:
            # seen in LP1 (Mirror's s223 run, game\LP1b): both group-50 structures (Om[11], Om[21]) collapse 0.1 s after
            # mission [5] bit 1 (13/1, the Green Eye's arrival quake). Which LP1 code does it is not found yet.
            extra["breakflag"] = "13:1"
    return extra


# Props2 2026-11-08 (Chris: "the bridge in s223 is already broken in our build"): LP1's s223 catwalk bridges uOm8637
# are walked on through their OBJA box (cObjAdj), not stage collision; LP2 has no such object here, so the box becomes
# its own walk collision (rCollision, ScrList mType 2 slot WALK_SLOT, walk) and the DLL switches that slot off when the
# bridge collapses (sCollision 0x004C0AB0, the id from g_sScrEditData +0x1CC0 + slot * 4: what aArea_5_04 does).
WALK_FROM_OBJA = {"uOm8637", "uOm8200"}
# Break2 2026-12-09 (parity s104-OB02): s104's five uOm8200 gas canisters (s102 has four) are no Havok props: LP1 only
# pushes you off their rObjAdj, ONE capsule (r 40, segment (0, 0, -80)..(0, 0, 60): a lying canister, flat in y). As a
# walk box that capsule would be 0 cm high, so it becomes a column +-WALK_OBJA_TOP (model y; door 7 lies upside down):
# LP1's push keeps you off the canister at any height (you never stand on one), a low box would let you step onto it.
WALK_OBJA_TOP = {"uOm8200": 250.0}
WALK_SLOT = 2
# Flicker2 2026-11-24 (WP-D, parity s223-CO02 / OB03): s223's 12 uOm8604 NEVEC structures stop you at their LP1
# push box (rObjAdj "OBJA", cObjAdj: box 1 = 13.7 x 20.7 x 18.7 m body, box 2 = the 7.3 x 1.8 x 11.4 m roof block; LP1
# stops you at (12538, 75, -53760) beside structure 9 = its box edge + your radius). Their invisible partner uOm8606
# only carries rHit shapes (6 deck slabs for bullets), no push box. Each structure breaks on its own, so each gets its
# own walk collision file and ScrList slot (WALK_SEP_FIRST..); lp1_break.cpp switches that slot off when it breaks
# (door line key walkslot=, as the catwalks).
# Ledge 2026-11-24: + s223's glass hatch uOm863f (door 2, over the h22 shaft): LP1 stands on it (y 1496, game\LP1h)
# until 14/2 shatters it (the leader works the lock), then you drop into the shaft and the ledge rappel catches you.
# Door 2 comes first, so it takes slot 3 and the 12 structures 4..15 (s223's ScrList has no slot 15 row).
WALK_SEPARATE = {"uOm8604", "uOm863f"}
# Squad5 2026-11-25: uOm863f's OBJA box 2 (9.7 x 4.5 x 8.6 m over the corridor north of the hatch, z -53602..-52742)
# is no push box in LP1: the squad's LP1 hatch points (17581 -53433, 17414 -53432, ...) and your way to the hatch lie
# inside it. As walk collision it stopped every member running south at z -52691 (fallback teleports). Box 1 only.
WALK_SEP_BOXES = {"uOm863f": (0,)}
WALK_SEP_FIRST = 3
WALK_SEP_LAST = 15


def oba_boxes(d):
    """Flicker2 2026-11-24: every box of an LP1 OBJA (v 0x20060531): u32 count at +8, 0x38-byte records from +0x10
    (+0x0C radius, +0x10 corner a, +0x1C corner b). Returns [(min, max)] in model space, inflated by r (not in y)."""
    if d[:4] != b"OBJA":
        return []
    n = struct.unpack_from("<I", d, 8)[0]
    out = []
    for i in range(n):
        o = 0x10 + 0x38 * i
        if o + 0x28 > len(d):
            break
        r = struct.unpack_from("<f", d, o + 0x0C)[0]
        a = struct.unpack_from("<3f", d, o + 0x10)
        b = struct.unpack_from("<3f", d, o + 0x1C)
        out.append(([min(a[k], b[k]) - (r if k != 1 else 0) for k in range(3)],
                    [max(a[k], b[k]) + (r if k != 1 else 0) for k in range(3)]))
    return out


def props2_walk(stage, nat, out_root, boxes, dry, name="walk_props", slot=None, redirect=None):
    """boxes: [(door n, OBJA (min, max) model space, 16-float matrix)] -> lpc\\<stage>\\doors\\walk_props.sbc (one part
    per box) and the stage's ScrList gets a walk row for it in slot WALK_SLOT (once). Returns (path, report).
    Flicker2 2026-11-24: name / slot for one file per structure; redirect = list collecting every file for the
    stage's redirect_doors.txt (the caller writes it), None = write it here with this file only (as before)."""
    if slot is None:
        slot = WALK_SLOT
    if not boxes:
        return None, None
    import lp1_sbc
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    s = lp1_sbc.Sbc()
    s.materials = [lp1_sbc.Material(*lp1_sbc.LP2_PLAIN["atari"])]
    quads = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)]   # outward faces
    for n, (mn, mx), m in boxes:
        corners = []
        for k in range(8):
            l = (mx[0] if k & 1 else mn[0], mx[1] if k & 2 else mn[1], mx[2] if k & 4 else mn[2])
            corners.append(tuple(lp1_sbc.f32(l[0] * m[c] + l[1] * m[4 + c] + l[2] * m[8 + c] + m[12 + c]) for c in range(3)))
        p = lp1_sbc.Part()
        p.ptr, p.first_poly, p.first_vert, p.part_id = 0, len(s.polys), len(s.verts), -1
        s.verts += corners
        for a, b, c, d in quads:
            for t in ((a, b, c), (a, c, d)):
                s.polys.append((lp1_sbc.normal(corners[t[0]], corners[t[1]], corners[t[2]]), t[0], t[1], t[2], 0))
        p.npoly, p.nvert = 12, 8
        s.parts.append(p)
    s.rebuild()
    rel = B.join(("lpc", stage, "doors", name))
    write(_lpc(out_root, rel + ".sbc"), s.write(), dry)
    rep = dict(file=rel + ".sbc", boxes=[n for n, _, _ in boxes], slot=slot)
    return rel, walk_row(stage, nat, out_root, rel, slot, rep, redirect, dry)


def walk_row(stage, nat, out_root, rel, slot, rep, redirect, dry, para3=0):
    """The stage's ScrList (the one its redirect table names): one walk row (mType 2, mPara2 1) for our collision file
    `rel` in `slot`, and `rel` in the stage's redirect_doors.txt. Returns rep (with "scrlist" / "redirect").
    (Roar2 2026-12-22: split out of props2_walk for the LP1 code-loaded collisions, code_cols.)
    para3 = the row's mPara3: != 0 = LP2 registers the collision switched off (Roar4: s111's dome hull, as LP1)."""
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
    import xfs8
    if redirect is not None:
        redirect.append(rel)
    tab = os.path.join(out_root, "redirect_env_full_%s.txt" % stage)
    if not os.path.exists(tab):   # Break2 2026-12-09: --out is an empty train dir: the copy's own table
        tab = os.path.join(nat, "lpc", "redirect_env_full_%s.txt" % stage)
    line =next((l for l in open(tab, encoding="latin1").read().splitlines() if l.startswith("rScrList\t")), None) if os.path.exists(tab) else None
    if not line:
        rep["scrlist"] = "no rScrList line in %s: not added" % tab
        return rep
    # the loader only finds loose lpc\ collision files a redirect table names (like the stage's own atari / tama).
    # Props2 2026-11-08 (evening): in our own table lpc\<stage>\doors\redirect_doors.txt, which the DLL puts in front of
    # the stage's tables (lp1_break.cpp Lp1BreakPrefix): env_mod.py rewrites redirect_env_full_<stage>.txt, and its
    # 18:46 rewrite had dropped the line (the catwalks weren't walkable in game\LP2 any more)
    dtab = os.path.join(out_root, stage, "doors", "redirect_doors.txt")
    if redirect is None:
        write_redirect(stage, out_root, [rel], dry)
    rep["redirect"] = dtab
    sl = _lpc(out_root, line.split("\t")[2] + ".rsl")   # Break2 2026-12-09: written under --out (the train's copies)
    src = sl if os.path.exists(sl) else os.path.join(nat, line.split("\t")[2] + ".rsl")
    j = xfs8.to_json(xfs8.XFS(open(src, "rb").read()))
    rows = j["root"]["mpArray"]
    mine = B.join(("lpc", stage, "doors", "walk_")).lower()   # Ledge 2026-11-24: rows of our own walk files
    ours = lambda r: (r.get("mListName") or "").lower().startswith(mine) or \
        (r.get("mListName") or "").lower() in CODE_COL_PATHS   # Roar2: the code-loaded LP1 collisions are ours too
    have = [r for r in rows if r and r.get("mType") == 2 and (r.get("mListName") or "").lower() == rel.lower()]
    if have and have[0].get("mPara1") == slot and (have[0].get("mPara3") or 0) == para3:
        rep["scrlist"] = "already has the row: " + sl
        return rep
    taken = [r for r in rows if r and r.get("mType") == 2 and r.get("mPara1") == slot and r not in have]
    if taken and not all(ours(r) for r in taken):
        rep["scrlist"] = "slot %d taken in %s: not added" % (slot, sl)
        return rep
    # Ledge 2026-11-24: an older run gave our walk files other slots (uOm863f joined WALK_SEPARATE and shifted the
    # structures by one): free the slot from our own older row, move our row to its slot
    for r in taken:
        r.update(mType=0, mListName="", mPara1=0, mPara2=0, mPara3=0, mPara4=0)
    if have:
        moved = have[0].get("mPara1") != slot
        have[0]["mPara1"] = slot
        have[0]["mPara3"] = para3   # Roar4: an older row of ours (mPara3 0) gets the new registration state
        k = rows.index(have[0])
        how = "row %d %s" % (k, ("moved to slot %d" % slot) if moved else ("mPara3 set to %d" % para3))
    else:
        k = next(i for i, r in enumerate(rows[:256]) if r and not r.get("mType"))
        rows[k].update(mType=2, mListName=rel, mPara1=slot, mPara2=1, mPara3=para3, mPara4=0)
        how = "row %d added" % k
    write(sl, xfs8.from_json(j), dry)
    rep["scrlist"] = "%s%s to %s" % (how, " (freed from %d older row(s))" % len(taken) if taken else "", sl)
    return rep



# Roar2 2026-12-22: walk collision LP1 loads from code, not from the stage's ScrList: cScrNNN::vfunc_05 calls
# FUN_009c9b90(slot, path, type) (type 1 walk, 2 bullet, 3 both). s111: cScr111::vfunc_05 (LP1 0x009C4E20) puts
# scr\stage1\s111\ataris111_e3 (in m10_s110.arc; 450 faces, 323 copies of ataris111's, the rest smooth the dome) in
# slot 5 as walk. The boss's ceiling crawl (uAk40, probe ray + walk adjust) climbs the dome on it; without it ours got
# stuck at (-950, 3540, -30960). (LP1 stage, LP1 path, arc that holds it, LP1 slot, kind 1 walk / 2 bullet, off)
# Roar4 2026-12-22: off = 1: registered switched OFF (ScrList mPara3 1), as LP1's cScr111::vfunc_05 leaves it (it
# switches slot 5 off right after the load); uOm8300::updateDoor 0x008839A0 switches it on with 13/6 at the boss wake
# (ours: lp1_final.cpp, slot 5 follows 13/6). Solid from the load, it closed the hive entrance (final_s111_iris).
CODE_COLS = {"s111": [("scr\\stage1\\s111\\ataris111_e3", "m10_s110", 5, 1, 1)]}
CODE_COL_PATHS = set(("lpc" + B + v_[0]).lower() for v in CODE_COLS.values() for v_ in v)


def code_cols(stage, nat, out_root, dry, redirect):
    """CODE_COLS of `stage`: LP1 collision -> lpc\\<LP1 path>.sbc (lp1_sbc, as build_stage.py converts the stage's own)
    + a ScrList row in LP1's slot + the path in redirect_doors.txt. Returns [rep]."""
    import lp1_sbc
    out = []
    for path, arc, slot, kind, off in CODE_COLS.get(stage, []):
        e = find_entry([arc], path, mtlib.lp1_type_id("rCollision"))
        if e is None:
            out.append(dict(file=path, scrlist="not found in %s.arc: not added" % arc))
            continue
        sb, info = lp1_sbc.from_lp1(e.data, "tama" if kind == 2 else "atari")
        data = sb.write(keep_garbage=False)
        probs = lp1_sbc.verify(lp1_sbc.Sbc.read(data))
        if probs:
            raise RuntimeError("%s: %s" % (path, probs[:3]))
        rel = "lpc" + B + path
        write(_lpc(out_root, rel + ".sbc"), data, dry)
        rep = dict(file=rel + ".sbc", slot=slot, faces=info.get("polys"), off=off, why="LP1 loads it from code (cScr vfunc_05)")
        if kind == 1:
            walk_row(stage, nat, out_root, rel, slot, rep, redirect, dry, para3=off)
        else:
            rep["scrlist"] = "bullet collision: no row written (walk rows only so far)"
        out.append(rep)
    return out

def write_redirect(stage, out_root, rels, dry):
    """Flicker2 2026-11-24: lpc\\<stage>\\doors\\redirect_doors.txt with every collision file of the stage's props
    (the DLL puts it in front of the stage's tables, lp1_break.cpp Lp1BreakPrefix)."""
    dtab = os.path.join(out_root, stage, "doors", "redirect_doors.txt")
    body = "# LP1 doors / props of %s (lp1_doors.py, Props2): their own collision files\r\n" % stage
    body += "".join("rCollision\t%s\t%s\r\n" % (r, r) for r in rels)
    write(dtab, body.encode("latin1"), dry)
    return dtab


def props2_texture_wanted(t, nat):
    """Props2 2026-11-08: a model texture outside lpc\\model\\ (om8637's are the stage's own) that the stage
    conversion didn't write: convert it here as well."""
    return t.startswith("lpc\\scr\\") and not os.path.exists(os.path.join(nat, t + ".tex"))


PORTED = ("uOm8300", "uOm8318", "uOm8653") + tuple(PROPS)   # Match 2026-11-07: + uOm8653; Stage2 2026-11-07: + PROPS


# ------------------------------------------------------------------ LP1 data
def lp1_records(stage):
    """LP1 ObjSet records placed in `stage` (the same assignment lp1_osf.py uses) of the door classes."""
    packs = qa_inventory.pack_names(stage)
    osfs, seen = [], set()
    for p in packs:
        for e in mtlib.Arc(os.path.join(SRC1, p + ".arc")).entries:
            if e.type == mtlib.lp1_type_id("rObjSet"):
                h = hashlib.md5(e.data).hexdigest()
                if h not in seen:
                    seen.add(h)
                    osfs.append((p, e.name, lp1_osf.read_lp1_osf(e.data)))
    pack, name, lp1 = osfs[0]
    fps = lp1_osf.footprints(lp1_osf.pack_stages(packs[0]))
    recs = [r for r in lp1["Om"] if not lp1_osf.is_template(r)]
    mine = lp1_osf.assign(stage, recs, lambda r: r["pos"], fps)
    out = []
    for r in mine:
        nm = lp1_osf.name_of(r["cls"])
        if nm in PORTED:
            out.append((nm, r))
    return packs, out


def find_entry(packs, name, typ):
    for p in packs + ["core"]:
        f = os.path.join(SRC1, p + ".arc")
        if not os.path.exists(f):
            continue
        for e in mtlib.Arc(f).entries:
            if e.name.lower() == name.lower() and e.type == typ:
                return e
    return None


def oba_box(d):
    """LP1 OBJA (rObjAdj, v 0x20060531): u32 count, u32 3, then per box 12 bytes 0, f32 r, f32[3] a, f32[3] b, -1,
    flags. Returns the first box as (min, max) in model space, inflated by r; None if it doesn't parse."""
    if d[:4] != b"OBJA":
        return None
    n = struct.unpack_from("<I", d, 8)[0]
    if n < 1:
        return None
    r = struct.unpack_from("<f", d, 0x1C)[0]
    a = struct.unpack_from("<3f", d, 0x20)
    b = struct.unpack_from("<3f", d, 0x2C)
    mn = [min(a[i], b[i]) - (r if i != 1 else 0) for i in range(3)]
    mx = [max(a[i], b[i]) + (r if i != 1 else 0) for i in range(3)]
    return mn, mx


# ------------------------------------------------------------------ model
class Lp1ObjSkin:
    """The parts of an LP1 skinned MOD v0x99 a static conversion needs (layout from lp1_char.py's Lp1Skin, Kin):
    vertex (stride 32) s16[3] position quantised over the header AABB (+0x60 min, +0x70 max), s16, u8[4] joints,
    u8[4] weights, u8[4] normal, u8[4] tangent, f16[2] uv; mesh +0x2D palette. Bones are not needed (bind pose)."""
    def __init__(self, d):
        self.d = d
        m = self.m = lp1_geo.Lp1Model(d)
        if not m.bones:
            raise ValueError("LP1 model has no bones (scenery: use lp1_mod.py)")
        self.bmin = struct.unpack_from("<3f", d, 0x60)
        self.bmax = struct.unpack_from("<3f", d, 0x70)
        o = m.o_tex + 64 * m.ntex
        self.mats = [list(struct.unpack_from("<40I", d, o + 0xA0 * i)) for i in range(m.nmat)]
        self.meshes = []
        for i, me in enumerate(m.meshes):
            me = dict(me)
            me["pal"] = d[m.o_mesh + 0x34 * i + 0x2D]
            self.meshes.append(me)

    def vertex(self, k, pal=0):
        d, o = self.d, self.m.o_vb + 32 * k
        q = struct.unpack_from("<3h", d, o)
        p = tuple(self.bmin[a] + q[a] / 32767.0 * (self.bmax[a] - self.bmin[a]) for a in range(3))
        u, v = struct.unpack_from("<ee", d, o + 24)
        return dict(p=p, n=d[o + 16:o + 20], t=d[o + 20:o + 24], uv=(u, v), shade=d[o + 23])

    def is_shadow(self, mi):
        f = self.mats[mi][0]
        return (f & 0xFF) == 0x07 and not any(self.mats[mi][6:15])


def grey_lm_tex(grey):
    c = max(0, min(31, round(grey * 31)))
    g6 = max(0, min(63, round(grey * 63)))
    col = (c << 11) | (g6 << 5) | c
    import stage_mod
    return stage_mod.tex_solid(19, 1, struct.pack("<HHI", col, col, 0))


# Lumen13 2026-12-02: LP1 objects are LIT units, not lightmapped (LP1 0x0044D590 per-object light set-up): the s223 NEVEC
# structures (uOm8604) are dark on the sides and white on the tops in real LP1 (the hangar spot light, 7-8.6 x, and the
# 0x2000 sun from above; there is no 0x2000 hemisphere in s223), while our flat 0.55 lightmap drew them as an evenly lit
# window block (v08 / v09 / v10). These classes get LP1's object lighting baked per vertex: each vertex's lightmap UV
# points into a 1-D brightness ramp (lpc_door_LMramp, BGRA so dark values keep their precision), so the GPU's linear
# filter interpolates the brightness across each triangle (Gouraud). Lights: the stage's LP1 light schedulers, every
# light whose mGroup has bit 0x2000 (the objects' group). mAttr bit 2 = into the object's SH at the object's centre (L2
# irradiance of a directional light: c (0.25 + 0.5 x + 0.3125 (3x^2 - 1) / 2), x = N.L; point lights attenuated at the
# centre: full inside mStart, 0 at mEnd); bit 8 = per-pixel (evaluated per vertex here): colour.rgb x colour.w (the
# diffuse factor) x N.L, spot cone full inside (cone - spread) / 2, 0 at cone / 2, distance linear mStart..mEnd.
# LPC_PROP_LIT = comma list of classes (default uOm8604; 0 = none = the flat grey lightmap as before),
# LPC_PROP_LIGHT_GAIN scales the result (calibrated against LP1 v08 / v09 / v10).
LIT_PROPS = set(x for x in os.environ.get("LPC_PROP_LIT", "uOm8604").split(",") if x and x != "0")
PROP_LIGHT_GAIN = float(os.environ.get("LPC_PROP_LIGHT_GAIN", "1.0"))
PROP_SH_L2 = os.environ.get("LPC_PROP_SH", "l1") == "l2"   # L1 (LP2's CBAmbient layout: one float4 per channel) fits LP1 v08
PROP_PIX_GAIN = float(os.environ.get("LPC_PROP_PIX_GAIN", "1.0"))   # per-pixel (attr 8) lights only (test knob)
PROP_LM_RANGE = 4.0          # ramp texel 255 = this brightness (material lightmap scale)
PROP_RAMP_W = 256
# LP1's units and objects take light groups 0x2000 (sun, point lights, the hangar spot) + 2 (the scenery hemisphere and the
# specular sun with its small diffuse part): mLightGroup 0x2002 on every LP1 VS and human (lp1-rules\vs.md); objects
# assumed the same (GUESS; it gives LP1's teal-grey sides in v08 / v09). LPC_PROP_GROUP overrides it.
LP1_OBJ_GROUP = int(os.environ.get("LPC_PROP_GROUP", "0x2000"), 0)
LP1_OBJ_HEMI_GROUP = int(os.environ.get("LPC_PROP_HEMI_GROUP", "0x2"), 0)   # hemispheres only from these bits
# Look9 2026-12-23: s104's warehouse door was lit by the flat grey (0.55, picked under the old exposure) and stood 1.3-1.6x
# too bright and without relief beside walls that match LP1. Here the whole of LP1's rule: also the lights of the mission
# archive (s<area>envobj, as env_mod.lp1_stage_lights), group 0x2002 (Doors1: every LP1 unit), and the shadow lights: each
# light x (1 - the strongest shadow light of its own group at the object's centre), as lp1_shadowlights.cpp.
LIT_STAGE = {"s104": {"uOm8653"}}
if os.environ.get("LPC_PROP_LIT") == "0":
    LIT_STAGE = {}
LP1_UNIT_GROUP = 0x2002
PROP_RAMP_H = 32


def is_lit(stage, cls):
    return cls in LIT_PROPS or cls in LIT_STAGE.get(stage, ())


def shadow_dim(shadows, g, p):
    """LP1's dimming at p of a light of group g: the strongest shadow light sharing a bit (Seg / Box / Shade of
    dll\\src\\lp1\\lp1_shadowlights.cpp; the rows are env_mod.shadow_lights_txt's)."""
    best = 0.0
    for w in shadows:
        v = [float(x) for x in w[3:]]
        k = float(w[2])
        if not int(w[1]) & g or k <= best:
            continue
        if w[0] == "cuboid":
            d = [p[i] - v[i] for i in range(3)]
            c, sn = math.cos(v[3]), math.sin(v[3])
            top, bottom, front, back, left, right = v[4:10]
            u = ((2 * (c * d[0] - sn * d[2]) - (right - left)) / (right + left), (2 * d[1] - (top - bottom)) / (top + bottom),
                 (2 * (sn * d[0] + c * d[2]) - (front - back)) / (front + back))
            for x, dec in zip(u, v[10:13]):
                k *= 0.0 if abs(x) >= 1 else 1.0 - max(0.0, abs(x) - dec) / (1.0 - dec)
        else:
            a, b, (start, end) = (v[:3], v[3:6], v[6:8]) if w[0] == "capsule" else (v[:3], v[:3], v[3:5])
            d, ab = [p[i] - a[i] for i in range(3)], [b[i] - a[i] for i in range(3)]
            ln = sum(x * x for x in ab)
            t = max(0.0, min(1.0, sum(x * y for x, y in zip(ab, d)) / ln)) if ln >= 0.001 else 0.0
            dist = math.sqrt(sum((d[i] - ab[i] * t) ** 2 for i in range(3)))
            k *= _dist_att(dist, start, end)
        best = max(best, k)
    return best


def dimmed(lights, shadows, centre):
    """The lights as LP1 gives them to an object centred at `centre` (LIT_STAGE)."""
    out = []
    for L in lights:
        k = 1.0 - shadow_dim(shadows, L["group"], centre)
        mul = lambda c: tuple(x * k for x in c[:3]) + tuple(c[3:])
        out.append(dict(L, colour=mul(L["colour"]), rev=mul(L["rev"])))
    return out


def lp1_obj_lights(stage, group=LP1_OBJ_GROUP, area=False):
    """LP1 lights of the stage's schedulers whose mGroup shares a bit with `group`: list of dicts (cls, attr, colour (4),
    diffuse, dir, pos, start, end, cone, spread, rev, name)."""
    import env_mod
    out = []
    entries = list(mtlib.Arc(os.path.join(SRC1, stage + ".arc")).entries)
    if area:   # Look9: the mission archive's area lights
        ar = int(stage[1:], 16) & 0xFF0
        entries += [e for e in mtlib.Arc(os.path.join(SRC1, "m%x0_s%03x.arc" % (env_mod.stage_mission(stage), ar))).entries
                    if e.name.lower().endswith("s%03xenvobj" % ar)]
    for e in entries:
        if e.type != mtlib.lp1_type_id("rScheduler"):
            continue
        try:
            s = env_mod.Sdl9(e.data)
        except ValueError:
            continue
        for k, f in s.objects().items():
            cls = k.split("#")[0]
            if cls not in ("InfiniteLight", "PointLight", "SpotLight", "HemiSphereLight"):
                continue
            v = {n: s.value(r, 0) for n, r in f.items()}
            g = (v.get("mGroup") or (0,))[0]
            if not (g & group or (cls == "HemiSphereLight" and g & LP1_OBJ_HEMI_GROUP)):
                continue
            col = v.get("mColor") or (0, 0, 0, 1)
            dfac = v["mDiffuseFactor"][0] if v.get("mDiffuseFactor") else (col[3] if len(col) > 3 else 1.0)
            out.append(dict(cls=cls, group=int(g), attr=(v.get("mAttr") or (2,))[0], colour=col, diffuse=dfac,
                            dir=(v.get("mDir") or (0, -1, 0))[:3], pos=(v.get("mPos") or (0, 0, 0))[:3],
                            start=(v.get("mStart") or (0.0,))[0], end=(v.get("mEnd") or (0.0,))[0],
                            cone=(v.get("mCone") or (0.0,))[0], spread=(v.get("mSpread") or (0.0,))[0],
                            rev=v.get("mRevColor") or (0, 0, 0, 0), name="%s %s" % (e.name.split(B)[-1], k)))
    return out


# Doors1 2026-12-23 (parity s223-OB02): LP1 lights these as units (uCharacter::vfunc_52 0x0070A620: group 0x2002), so its
# gate is dark and teal on one side and bright on the other, with highlights on the edges; our scenery stand-in is one flat
# grey. The door table names a second model for them, LP2's own lit one-joint object layout with LP1's shading words
# (lp1_casing.convert), which lp1_doors.cpp draws as a uPlanetModel: the stage's lights reach it, it casts a shadow, and
# the gate moves instead of playing a flipbook. joint= : LP1's light point, the model's joint (uOm8318: 342.6 to the side).
# The stand-in stays in the table for [LP1Test] DoorLit=0. Later stages: not looked at yet.
# class -> (LP1's mTransMode, read live in LP1d: 0x04 receives a shadow, 0x08 casts one; the mesh groups LP1 draws, None = all).
# Not uOm8653 (s104's panels): its baked light (team/look9) is nearer. LP1 22 / 32 / 24 / 38, baked 25 / 21 / 27 / 26, lit unit (0x2F, None)
# 42 / 44 / 42 / 50 (Look7 2026-12-24; doors 5 and 6, front / behind). Left: the backs 11..12 levels darker than LP1.
# Not yet: uOm8604 (0x2D, (0, 1)): its dark sides come right (3..7 levels off), but the 0x2000 per-pixel sun's highlight adds
# 41 levels to the +z faces, LP1 has next to none there (door 4 front 95 / LP1 51, door 5 behind 89 / 49; flat: 77 / 54).
# uOm8637: LP1's group is 0x8002, the DLL gives them all 0x2000. uOm8300 (s111): SUN_PROPS above.
# uOm863f: its constructor 0x0087CA30 leaves only group 0 on (the whole pane); 1..4 are the pieces of the break.
LIT_UNITS = {"uOm8318": (0x2B, None), "uOm8200": (0x27, None), "uOm863f": (0x27, (0,))}
# Mission 2, read live in LP1d 2026-12-23, all group 0x2002. s102 / s105: uOm861x shop signs, uOm862x street lamps and street
# signs (the PROPS texts below call them wall pieces and poles), all mesh groups on.
LIT_UNITS.update({"uOm861" + c: (0x27, None) for c in "bcde"})
LIT_UNITS.update({"uOm862" + c: (0x2F, None) for c in "0123456789"})
# s124's windows stay flat stand-ins for now: measured 2026-12-24 lit is further from LP1 (gap 92..120 levels) than flat
# (79..102), because all of s124 is far too bright in ours. LP1's values for later: uOm864a (0x27, (0, 5, 6, 7, 8)), uOm864b (0x27,
# (0, 10 .. 17)), uOm864c (0x27, None), light points right; LP1 hides the break pieces (uOm864a groups 1..4, uOm864b 1..9).
LIT_UNIT_STAGES = ("s223", "s104", "s111", "s102", "s105")
# Doors1 2026-12-24: units LP1 makes but never draws. When it sets a unit up it looks for ground from 2 m above the unit's
# position down to just under it (updateAreaStageNo 0x006FFDA0); none there -> area number +0xD8D 0xFF, not the stage's, and
# updateDrawRange 0x007144C0 leaves the unit undrawn for good. Read live in LP1d for every stand-in of s102, s105, s104, s111, s223,
# s123, s124: only these. Om record numbers: street lamps uOm8620, signs uOm8621 / 8625 / 8626.
LP1_NEVER_DRAWN = {"s102": (110, 111, 113, 116, 117, 118, 121, 122)}


def lit_model(lp1_data, groups=None):
    """(LP2 one-joint object MOD, report, [(place, radius)]: LP1's joint spheres in model space, for light_point)."""
    import lp1_casing
    data, rep, skin = lp1_casing.convert(lp1_data, "lpc" + B, lp1_words=True, groups=groups)
    return data, rep, [(skin.world[j], b[4]) for i, b in enumerate(skin.binfo) for j in (i, b[1]) if j != 255]


def light_point(spheres, mat):
    """Where LP1 lights a unit from (unit +0x2A0, uModel::updateBounds 0x005C5530), in model space: the middle of the box
    round its joints' spheres (every joint's place and its parent's, each +- the joint's own radius). The box runs along the
    WORLD's axes, so it depends on how the object lies (s102's leaning poles: up to 1 m). mat = lp1_matrix. Read live:
    uOm8318 342.6 to the side, uOm8653 (-98.3, 176.5, -9.7), uOm8604 (0, 134.7, 0), all 37 of s102 within 1 cm."""
    w = [([sum(p[i] * mat[4 * i + a] for i in range(3)) for a in range(3)], r) for p, r in spheres]
    c = [(min(p[a] - r for p, r in w) + max(p[a] + r for p, r in w)) / 2 for a in range(3)]
    return [sum(c[a] * mat[4 * i + a] for a in range(3)) for i in range(3)]


def _nrm(v):
    ln = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / ln for c in v)


def _dist_att(d, start, end):
    if end <= 0:
        return 1.0
    if start >= end:
        return 1.0 if d <= end else 0.0
    return 1.0 if d <= start else 0.0 if d >= end else (end - d) / (end - start)


def obj_light_fn(lights, centre):
    """f(world pos, world normal) -> (ambient rgb, direct rgb): LP1 diffuse light of an object whose box centre is
    `centre`. Ambient = the SH part (attr 2: suns, point lights at the centre, hemispheres), direct = the per-pixel
    lights (attr 8). Infinite lights: mDir toward the light (fitted: v08's lit tops); spot mDir lamp -> target."""
    sh, hemi = [], []
    for L in lights:
        c = L["colour"]
        if L["cls"] == "HemiSphereLight" and L["attr"] & 2:
            hemi.append((c, L["rev"], _nrm(L["dir"])))
        elif L["attr"] & 2 and L["cls"] == "InfiniteLight":
            sh.append((c[:3], _nrm(L["dir"])))   # suns: mDir points TOWARD the light (s223's 0x2000 sun y +0.97: tops lit, as LP1's v08)
        elif L["attr"] & 2 and L["cls"] in ("PointLight", "SpotLight"):
            d = [L["pos"][i] - centre[i] for i in range(3)]
            att = _dist_att(math.sqrt(sum(x * x for x in d)), L["start"], L["end"])
            if att > 0:
                sh.append((tuple(x * att for x in c[:3]), _nrm(d)))
    pix = [L for L in lights if L["attr"] & 8 and not L["attr"] & 2]

    def f(p, n):
        amb, dirc = [0.0, 0.0, 0.0], [0.0, 0.0, 0.0]
        for c, l in sh:
            x = sum(n[i] * l[i] for i in range(3))
            k = max(0.0, 0.25 + 0.5 * x + (0.3125 * (1.5 * x * x - 0.5) if PROP_SH_L2 else 0.0))
            for i in range(3):
                amb[i] += c[i] * k
        for c, rv, l in hemi:
            t = 0.5 + 0.5 * sum(n[i] * l[i] for i in range(3))
            for i in range(3):
                amb[i] += rv[i] + (c[i] - rv[i]) * t
        for L in pix:
            c = L["colour"]
            if L["cls"] == "InfiniteLight":
                l, att = _nrm(L["dir"]), 1.0   # as the SH suns (GUESS: no attr-8 0x2000 sun in s223)
            else:
                d = [L["pos"][i] - p[i] for i in range(3)]
                dist = math.sqrt(sum(x * x for x in d)) or 1.0
                l = tuple(x / dist for x in d)
                att = _dist_att(dist, L["start"], L["end"])
                if L["cls"] == "SpotLight" and L["cone"] > 0:
                    ang = math.degrees(math.acos(max(-1.0, min(1.0, -sum(l[i] * _nrm(L["dir"])[i] for i in range(3))))))
                    full, zero = (L["cone"] - L["spread"]) / 2.0, L["cone"] / 2.0
                    att *= 1.0 if ang <= full else 0.0 if ang >= zero else (zero - ang) / max(1e-6, zero - full)
            x = max(0.0, sum(n[i] * l[i] for i in range(3)))
            for i in range(3):
                dirc[i] += c[i] * L["diffuse"] * x * att * PROP_PIX_GAIN
        return tuple(a * PROP_LIGHT_GAIN for a in amb), tuple(a * PROP_LIGHT_GAIN for a in dirc)
    return f


def sun_light(lights):
    """bake()'s light for SUN_PROPS: LP1's object light x SUN_GAIN"""
    def at(centre):
        f = obj_light_fn(lights, centre)
        return lambda p, n: tuple(tuple(x * SUN_GAIN for x in part) for part in f(p, n))
    return at


def light_tints(lights):
    """(ambient hue, direct hue) of the class's lights, each normalised to a channel mean of 1 (the ramp's rows)."""
    def hue(ls, key):
        s = [0.0, 0.0, 0.0]
        for L in ls:
            for i in range(3):
                s[i] += key(L)[i]
        m = sum(s) / 3.0
        return tuple(x / m for x in s) if m > 0 else (1.0, 1.0, 1.0)
    amb = [L for L in lights if L["attr"] & 2]
    pix = [L for L in lights if L["attr"] & 8 and not L["attr"] & 2]
    return (hue(amb, lambda L: [L["colour"][i] + (L["rev"][i] if L["cls"] == "HemiSphereLight" else 0) for i in range(3)]),
            hue(pix, lambda L: [L["colour"][i] * L["diffuse"] for i in range(3)]))


def ramp_lm_tex(tints, rng=PROP_LM_RANGE, w=PROP_RAMP_W, h=PROP_RAMP_H):
    """W x H LP2 texture, format 39 (B8G8R8A8, one mip): texel (u, v) = brightness u / (W - 1) x rng in the hue
    lerp(ambient, direct, v / (H - 1)), stored / rng (the material's lightmap scale is rng)."""
    hdr = b"TEX\0" + struct.pack("<I", 0x87 | (1 << 24))
    hdr += struct.pack("<I", 2 | (1 << 4) | (1 << 9) | (w << 17)) + struct.pack("<I", h | (1 << 13))
    hdr += struct.pack("<I", lp1_tex.FMT_BGRA8) + struct.pack("<I", 0x18)
    body = bytearray()
    ta, td = tints
    for j in range(h):
        t = j / (h - 1.0)
        tint = [ta[i] + (td[i] - ta[i]) * t for i in range(3)]
        for i in range(w):
            v = i / (w - 1.0)
            r, g, b = (max(0, min(255, round(255 * v * c))) for c in tint)
            body += bytes((b, g, r, 255))
    return hdr + bytes(body)


def ramp_uv(amb, dirc, rng=PROP_LM_RANGE, w=PROP_RAMP_W, h=PROP_RAMP_H):
    """Lightmap (u, v) that reads amb + dirc from ramp_lm_tex (texel centres): u = mean brightness, v = direct share."""
    tot = (sum(amb) + sum(dirc)) / 3.0
    v = max(0.0, min(1.0, tot / rng))
    share = (sum(dirc) / 3.0) / tot if tot > 1e-6 else 0.0
    return (0.5 + v * (w - 1)) / w, (0.5 + share * (h - 1)) / h


def convert_model(lp1_data, tex_prefix, lm_path, cm_path, flat_nm, black_mm, pose=None, lm_scale=1.0):
    """LP1 object MOD (skinned v0x99, any bone count) -> LP2 static MOD v0xC5 in the bind pose (model space), one
    lightmap-template material per LP1 material (BM / NM / MM from LP1, LM = lm_path, CM = cm_path)."""
    skin = Lp1ObjSkin(lp1_data)
    m = skin.m
    flags, bits, vf, stride, tail = lp1_mod.TEMPLATES["lightmap"]
    if "lpc_sun_" in (cm_path or ""):   # SUN_PROPS: the ramp's range
        lm_scale = PROP_LM_RANGE
    else:
        lm_scale *= GLOW_MODELS.get(lm_path.split("\\")[-2], {}).get("scale", 1.0)   # Hive10 2026-12-22
    out = lp1_mod.Lp2Model()
    tex_index = {}

    def tex(p):
        if p not in tex_index:
            out.textures.append(p)
            tex_index[p] = len(out.textures)
        return tex_index[p]

    rep = dict(materials=[], meshes=[], textures=[])
    for i, w1 in enumerate(skin.mats):
        names = [m.textures[k - 1] if k else None for k in w1[6:15]]
        names = lp1_mod.fix_slots(names)
        w = [flags, bits, 0] + [0] * 9 + list(lp1_mod._TPL_TAIL)
        w[0] = (flags & ~lp1_mod.RENDER_STATE_BITS) | (w1[0] & lp1_mod.RENDER_STATE_BITS)
        if w1[0] & 0x100:            # LP1 alpha test (om8300's shutter, om8318's NEVEC decal): LP2's alpha-test template
            tf, tb, _, _, ttail = lp1_mod.TEMPLATES["lightmap_test"]
            w = [(tf & ~lp1_mod.RENDER_STATE_BITS) | (w1[0] & lp1_mod.RENDER_STATE_BITS), tb, 0] + [0] * 9 + list(ttail)
        for c in range(3):           # lightmap scale 1.0 (the template's 1.2 would brighten it); lit props: the ramp's range
            w[20 + c] = struct.unpack("<I", struct.pack("<f", lm_scale))[0]
        use = {lp1_mod.SLOT_BM: names[0], lp1_mod.SLOT_NM: names[1] or flat_nm, lp1_mod.SLOT_MM: names[2] or black_mm,
               lp1_mod.SLOT_LM: lm_path, lp1_mod.SLOT_CM: cm_path}
        for slot, p in use.items():
            if p:
                w[3 + slot] = tex(p if p in (lm_path, cm_path, flat_nm, black_mm) else tex_prefix + p)
        if "lpc_sun_" in (cm_path or ""):   # Hive10 2026-12-23 SUN_PROPS: LP1's own fresnel factor and bias
            w[16], w[17] = w1[16], w1[17]
        out.materials.append(w)
        rep["materials"].append(dict(lp1=i, lp1_flags="%08x/%08x" % (w1[0], w1[1]), textures=[n for n in names if n]))
    vb = bytearray()
    allp = []
    for mi, me in enumerate(skin.meshes):
        f = skin.mats[me["material"]][0]
        if skin.is_shadow(me["material"]):
            rep["meshes"].append(dict(lp1=mi, dropped="shadow mesh"))
            continue
        tris = m.triangles(me)
        if not tris:
            continue
        used = sorted({k for t in tris for k in t})
        first = len(allp)
        remap, P, N = {}, {}, {}
        for k in used:
            v = skin.vertex(k, me["pal"])
            if pose is not None:   # Hive2 2026-11-24: a posed (animated) frame, lp1_iris.py
                v["p"] = pose(k, me["pal"], v["p"])
            n = len(allp)
            remap[k] = n
            t = lp1_mod._fix_tangent(v["n"], v["t"])
            rec = struct.pack("<3f", *v["p"]) + bytes(v["n"][:3]) + b"\xff" + bytes(t[:3]) + bytes([lp1_shade.of(v, "prop")])
            rec += struct.pack("<ee", *v["uv"]) + struct.pack("<ee", 0.5, 0.5)
            vb += rec
            allp.append(v["p"])
            P[n] = v["p"]
            N[n] = [(b - 127) / 127 for b in v["n"][:3]]
        lt = [(remap[a], remap[b], remap[c]) for a, b, c in tris]
        score = lp1_mod.tri_winding_score(P, N, lt)
        if score < 0.5:
            lt = [(a, c, b) for a, b, c in lt]
        idx = [k for t in lt for k in t]
        cnt = len(used)
        out.meshes.append(dict(mask=0xFDF7, vcount=cnt, packed=0 | (me["material"] << 12) | (0xFF << 24), b8=1, order=0,
                               stride=stride, prim=3, vstart=first, voff=0, vfmt=vf, istart=len(out.indices),
                               icount=len(idx), ibase=0, nbox=1, batch=0, imin=first, imax=first + cnt - 1, ptr=0))
        out.indices += idx
        out.boxes.append(lp1_mod.bounds_record([P[k] for k in range(first, first + cnt)]))
        rep["meshes"].append(dict(lp1=mi, material=me["material"], vertices=cnt, triangles=len(lt),
                                  winding=round(score, 3), flipped=score < 0.5))
    if len(allp) > 0x10000:
        raise ValueError("door model has more than 65536 vertices")
    mn, mx, sph = lp1_mod.model_bounds(allp)
    out.groups = [struct.pack("<IIII4f", 0, 0, 0xCDCDCDCD, 0xCDCDCDCD, *sph)]
    out.vb = bytes(vb)
    out.bmin, out.bmax, out.sphere = mn + (0.0,), mx + (0.0,), sph
    out.lod = (1000, 3000, 0, 0)
    rep["textures"] = list(out.textures)
    rep["bounds"] = [[round(x, 1) for x in mn], [round(x, 1) for x in mx]]
    rep["bones_ignored"] = m.bones
    return out.encode(), rep


# ------------------------------------------------------------------ texture formats the scenery shader accepts
# Found in game (LP2x, 2026-11-02): a lightmap-template scenery model whose _NM is LP2 format 25 (BC1) or whose _MM is
# format 23 (BC3) is not drawn at all (swapping just that one texture into a working stage model makes it vanish).
# LP2's scenery wants _NM as format 31 (BC3: X in alpha, Y in green, R = B = 1) and _MM as format 25 (BC1). LP1's
# object textures (mission packs) come as DXT1 normal maps and DXT5 masks, so they are re-encoded here.
def _rgb565(c):
    return ((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31


def _bc1_to_bc3_normal(b):
    c0, c1, idx = struct.unpack("<HHI", b)
    r0, g0, _ = _rgb565(c0)
    r1, g1, _ = _rgb565(c1)
    if c0 > c1:
        reds = [r0, r1, (2 * r0 + r1) // 3, (r0 + 2 * r1) // 3]
    else:
        reds = [r0, r1, (r0 + r1) // 2, 128]
    xs = [reds[(idx >> (2 * k)) & 3] for k in range(16)]
    a0, a1 = max(xs), min(xs)
    if a0 == a1:
        a0 = min(255, a0 + 1) if a0 < 255 else a0
        a1 = a0 - 1
    levels = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
    code = 0
    for k, x in enumerate(xs):
        best = min(range(8), key=lambda i: abs(levels[i] - x))
        code |= best << (3 * k)
    alpha = bytes([a0, a1]) + code.to_bytes(6, "little")
    # colour: keep G (Y) and its indices, force R = B = 31; keep 4-colour order (c0 > c1)
    g6a, g6b = (c0 >> 5) & 63, (c1 >> 5) & 63
    n0, n1 = (31 << 11) | (g6a << 5) | 31, (31 << 11) | (g6b << 5) | 31
    if c0 <= c1:   # 3-colour block: map index 3 (black) to 2 (mid) for Y
        idx = sum((((idx >> (2 * k)) & 3) if ((idx >> (2 * k)) & 3) != 3 else 2) << (2 * k) for k in range(16))
    if n0 < n1:
        n0, n1 = n1, n0
        idx = sum(([1, 0, 3, 2][(idx >> (2 * k)) & 3]) << (2 * k) for k in range(16))
    elif n0 == n1:
        idx = 0
    return alpha + struct.pack("<HHI", n0, n1, idx)


def _bc3_to_bc1(b):
    c0, c1, idx = struct.unpack_from("<HHI", b, 8)
    if c0 < c1:
        c0, c1 = c1, c0
        idx = sum(([1, 0, 3, 2][(idx >> (2 * k)) & 3]) << (2 * k) for k in range(16))
    elif c0 == c1:
        idx = 0
    return struct.pack("<HHI", c0, c1, idx)


def fix_format(tdata, slot):
    """Re-encode a converted LP2 texture so the scenery shader takes it (see above). slot 'NM' or 'MM'."""
    h = lp1_tex.parse_lp2(tdata)
    fmt = h["format"]
    if slot == "MM" and fmt == 39:
        # Match 2026-11-08: a 1 x 1 BGRA8 map (LP1's om8653 / om8620 / om861b-1e ... MM: one grey texel) makes LP2's
        # scenery shader drop the whole model: s104's warehouse door was placed, "drawn", and invisible (Chris
        # 2026-11-08: "the warehouse doors are missing"). Same texel as a 32 x 32 BC1 (format 25), like fix_format's
        # other MM conversions.
        off = struct.unpack_from("<I", tdata, 0x14)[0]
        b, g, r = tdata[off], tdata[off + 1], tdata[off + 2]
        c = ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)
        import stage_mod
        group = struct.unpack_from("<I", tdata, 4)[0] >> 24
        return stage_mod.tex_solid(25, group, struct.pack("<HHI", c, c, 0)), "39 (1x1) -> 25"
    if slot == "NM" and fmt == 25:
        conv, inb, newfmt = _bc1_to_bc3_normal, 8, 31
    elif slot == "MM" and fmt in (23, 31):
        conv, inb, newfmt = _bc3_to_bc1, 16, 25
    else:
        return tdata, None
    n = h["mips"] * h["faces"]
    offs = list(struct.unpack_from("<%dI" % n, tdata, 0x14)) + [len(tdata)]
    hdr = bytearray(tdata[:0x14])
    struct.pack_into("<I", hdr, 0x10, newfmt)
    chunks = []
    for i in range(n):
        c = tdata[offs[i]:offs[i + 1]]
        chunks.append(b"".join(conv(c[k:k + inb]) for k in range(0, len(c) - inb + 1, inb)))
    start = len(hdr) + 4 * n
    table, body = bytearray(), bytearray()
    for c in chunks:
        table += struct.pack("<I", start + len(body))
        body += c
    return bytes(hdr + table + body), "%d -> %d" % (fmt, newfmt)


# ------------------------------------------------------------------ placement
def lp1_matrix(pos, ang):
    """World matrix (row-major, row vectors, translation in row 3) of an ObjSet record, as LP2's uCoord::setAngle
    0x00677B00 builds it for a unit with the default rotation order (4): v * Rx(ax) * Ry(ay), checked against the
    matrix the game computed for s111's door (35, 25, 0). Roll (az) goes first (Rz) by assumption: no door in
    Missions 0/1 has one."""
    ax, ay, az = [math.radians(a) for a in ang[:3]]
    sx, cx, sy, cy, sz, cz = math.sin(ax), math.cos(ax), math.sin(ay), math.cos(ay), math.sin(az), math.cos(az)
    rx = [[1, 0, 0], [0, cx, sx], [0, -sx, cx]]
    ry = [[cy, 0, -sy], [0, 1, 0], [sy, 0, cy]]
    rz = [[cz, sz, 0], [-sz, cz, 0], [0, 0, 1]]
    mul = lambda a, b: [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    r = mul(mul(rz, rx), ry)
    return [r[0][0], r[0][1], r[0][2], 0.0, r[1][0], r[1][1], r[1][2], 0.0, r[2][0], r[2][1], r[2][2], 0.0,
            float(pos[0]), float(pos[1]), float(pos[2]), 1.0]


def bake(model_data, m, light=None, sun=None):
    """The local-space LP2 door model moved into world space. Found in game: a scenery uScr with a non-identity
    transform draws nothing (LP2's lightmap scenery shader takes positions as world positions), so each door gets its
    own model at its LP1 place and our uScr stays at the origin.
    light (Lumen13): (centre -> f(pos, normal) -> rgb) for LIT_PROPS: each vertex's lightmap UV is set to its LP1 light
    on the ramp (ramp_u)."""
    mdl = lp1_mod.Lp2Model(model_data)
    vb = bytearray(mdl.vb)
    stride = 28
    allp, per = [], []
    for o in range(0, len(vb), stride):
        x, y, z = struct.unpack_from("<3f", vb, o)
        w = [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14]]
        struct.pack_into("<3f", vb, o, *w)
        allp.append(tuple(w))
        for off in (12, 16):   # normal, tangent (u8 biased)
            n = [(b - 127) / 127 for b in vb[o + off:o + off + 3]]
            r = [n[0] * m[c] + n[1] * m[4 + c] + n[2] * m[8 + c] for c in range(3)]
            vb[o + off:o + off + 3] = bytes(max(0, min(254, round(c * 127 + 127))) for c in r)
    if light is not None:
        mn, mx, _ = lp1_mod.model_bounds(allp)
        f = light(tuple((mn[i] + mx[i]) / 2.0 for i in range(3)))
        for k, o in enumerate(range(0, len(vb), stride)):
            n = _nrm([(b - 127) / 127 for b in vb[o + 12:o + 15]])
            struct.pack_into("<ee", vb, o + 24, *ramp_uv(*f(allp[k], n)))
    if sun is not None:
        # Hive10 2026-12-23 SUN_PROPS. LP2's scenery PS (73f2bde00811ac61): L = lightmap x scale; out = BM x L x w + cube x power x
        # L.g x w x mask x fresnel. LP1's highlight isn't lit by L, so power = its peak / the L.g of the side that gets it
        # (vertices that face the sun). w stays 255: it dims the BM too.
        (ta, td), peak, dirs = sun
        g = []
        for o in range(0, len(vb), stride):
            u, v = struct.unpack_from("<ee", vb, o + 24)
            u, v = (u * PROP_RAMP_W - 0.5) / (PROP_RAMP_W - 1), (v * PROP_RAMP_H - 0.5) / (PROP_RAMP_H - 1)
            n = _nrm([(b - 127) / 127 for b in vb[o + 12:o + 15]])
            if max(sum(n[i] * d[i] for i in range(3)) for d in dirs) > 0:
                g.append(PROP_LM_RANGE * u * (ta[1] + (td[1] - ta[1]) * v))
            vb[o + 19] = 255
        for mw in mdl.materials:
            mw[19] = struct.unpack("<I", struct.pack("<f", peak / max(0.05, sum(g) / len(g) if g else 1.0)))[0]
    mdl.vb = bytes(vb)
    mdl.boxes = []
    for me in mdl.meshes:
        mdl.boxes.append(lp1_mod.bounds_record([allp[k] for k in range(me["vstart"], me["vstart"] + me["vcount"])]))
    mn, mx, sph = lp1_mod.model_bounds(allp)
    mdl.bmin, mdl.bmax, mdl.sphere = mn + (0.0,), mx + (0.0,), sph
    mdl.groups = [struct.pack("<I", struct.unpack_from("<I", g)[0]) + g[4:16] + struct.pack("<4f", *sph) for g in mdl.groups]
    return mdl.encode()


def stage_scr_dir(stage):
    """lpc\\scr\\stageN\\<stage> (where stage_mod.py put the stage's neutral textures)."""
    for n in range(1, 7):
        d = os.path.join(GAME_LPC, "scr", "stage%d" % n, stage)
        if os.path.isdir(d):
            return "lpc\\scr\\stage%d\\%s" % (n, stage)
    return None


def _lpc(out_root, rel):
    r"""Break2 2026-12-09: where an in-game path lpc\<x> goes under --out (the output root IS lpc\). Was
    os.path.join(dirname(out_root), rel): with the merge train's --out <copy>\nativePC\lpc-train-data the models and
    walk files went into the copy's own nativePC\lpc and never reached the train's other copies (lp1_crumble.py had
    the same: Break1's panel FAILed on them). Reads of existing files (the stage's ScrList, shared textures) still look
    in nativePC."""
    parts = rel.split(B)
    if parts and parts[0].lower() == "lpc":
        parts = parts[1:]
    return os.path.join(out_root, *parts)


def write(path, data, dry):
    if dry:
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == data:
        return
    with lpcio.open(path, "wb") as f:
        f.write(data)


# ------------------------------------------------------------------ one stage
def convert_stage(stage, out_root, dry=False, lm_grey=0.55):
    nat = os.path.dirname(out_root)            # ...\nativePC
    packs, recs = lp1_records(stage)
    scr = stage_scr_dir(stage)
    rep = dict(stage=stage, packs=packs, doors=[], left_out=[], files=[])
    shadows = []
    if stage in LIT_STAGE:   # Look9 2026-12-23
        import env_mod
        obj_lights = lp1_obj_lights(stage, LP1_UNIT_GROUP, area=True)
        shadows = [w.split() for w in env_mod.shadow_lights_txt(env_mod.lp1_stage_lights(stage)["shadows"]).split("\n")
                   if w.split(" ")[0] in ("point", "capsule", "cuboid")]
    else:
        obj_lights = lp1_obj_lights(stage) if LIT_PROPS else []   # Lumen13 2026-12-02 (LIT_PROPS)
    lines = ["# LP1 doors of %s (work\\lp1-port\\lp1_doors.py, Hatch). Read by work\\dll\\src\\lp1\\lp1_doors.cpp." % stage,
             "# door <n> kind=<flag|near|vsgate|lift|sink> cls= rec=Om[i] model=<world-space model> pos=x,y,z ang=ax,ay,az (deg) box=min,max (model space) mat=<3x4 rotation rows, model -> world, without pos> ...",
             "# mirror <kind> <no>: an LP1 flag bit our runtime copies into LP2's own flag word (LP2-native uOm8317 doors)"]
    done_models = {}
    lit = {}          # Doors1 2026-12-23: class -> its keys in the door table (LIT_UNITS)
    suns = {}         # Hive10 2026-12-23: class -> its light and highlight cube (SUN_PROPS)
    walk_boxes = []   # Props2 2026-11-08
    sep_walk = []     # Flicker2 2026-11-24: (door n, [boxes], matrix, slot) per WALK_SEPARATE object
    n = 0
    for cls, r in recs:
        kind, extra = door_rule(stage, cls, r)
        extra = props2_extra(stage, cls, r, kind, extra)   # Props2 2026-11-08
        if r["index"] in LP1_NEVER_DRAWN.get(stage, ()):
            kind, extra = None, "LP1 never draws it (no ground under it, LP1_NEVER_DRAWN)"
        if kind is None:
            rep["left_out"].append(dict(cls=cls, rec="Om[%d]" % r["index"], pos=[round(x) for x in r["pos"]], why=extra))
            lines.append("# left out: %s Om[%d] at %s: %s" % (cls, r["index"], ",".join("%.0f" % x for x in r["pos"]), extra))
            continue
        mname = cls[1:].lower()                                  # om8300
        mpath = "lpc\\doors\\%s\\%s" % (mname, mname)
        if mname not in done_models:
            e = find_entry(packs, MODEL_PATH.get(cls) or "model\\om\\%s\\%s" % (MODEL_DIR.get(cls, mname), mname), T_MODEL1)   # Stage2 2026-11-07: MODEL_DIR; Props2 2026-11-08: MODEL_PATH
            if e is None:
                raise ValueError("%s: model of %s not found in %s" % (stage, cls, packs))
            lm = "lpc\\doors\\%s\\lpc_door_LM" % mname
            cm = (scr + "\\lpc_area_CM") if scr else None
            flat_nm = (scr + "\\lpc_flat_NM") if scr else None
            black_mm = (scr + "\\lpc_black_MM") if scr else None
            data, mrep = convert_model(e.data, "lpc\\", lm, cm, flat_nm, black_mm)
            write(_lpc(out_root, mpath + ".mod"), data, dry)
            write(_lpc(out_root, lm + ".tex"), grey_lm_tex(GLOW_MODELS.get(mname, {}).get("lm", lm_grey)), dry)   # Map111 2026-12-02
            if is_lit(stage, cls) and obj_lights:   # Lumen13 2026-12-02: LP1's object lighting baked per vertex (LIT_PROPS)
                lmr = "lpc\\doors\\%s\\lpc_door_LMramp_%s" % (mname, stage)
                data, _ = convert_model(e.data, "lpc\\", lmr, cm, flat_nm, black_mm, lm_scale=PROP_LM_RANGE)
                write(_lpc(out_root, lmr + ".tex"), ramp_lm_tex(light_tints(obj_lights)), dry)
                rep["files"].append(lmr + ".tex")
                mrep["lit"] = dict(ramp=lmr, lights=[L["name"] for L in obj_lights], gain=PROP_LIGHT_GAIN,
                                   range=PROP_LM_RANGE)
            if cls in SUN_PROPS and scr:   # Hive10 2026-12-23
                sl = lp1_obj_lights(stage, SUN_GROUP)
                spec = [L for L in sl if L["attr"] & 8 and L["cls"] == "InfiniteLight"]
                src = os.path.join(GAME_LPC, *(cm.split(B)[1:])) + ".tex"
                if spec and os.path.exists(src):
                    w1 = Lp1ObjSkin(e.data).mats[0]
                    fw = lambda i: struct.unpack("<f", struct.pack("<I", w1[i]))[0]
                    d = "lpc\\doors\\%s\\" % mname
                    su = dict(lights=sl, lm=d + "lpc_door_LMsun_" + stage, cm=d + "lpc_sun_%s_CM" % stage)
                    tex, peak = sun_cube_tex(open(src, "rb").read(), spec, fw(18))
                    tints = light_tints(sl)
                    su["bake"] = (tints, peak * fw(19) * SUN_GAIN, [_nrm(L["dir"]) for L in spec])
                    write(_lpc(out_root, su["cm"] + ".tex"), tex, dry)
                    write(_lpc(out_root, su["lm"] + ".tex"), ramp_lm_tex(tints), dry)
                    data, mrep = convert_model(e.data, "lpc\\", su["lm"], su["cm"], flat_nm, black_mm)
                    rep["files"] += [su["cm"] + ".tex", su["lm"] + ".tex"]
                    mrep["sun"] = dict(cube=su["cm"], ramp=su["lm"], lights=[L["name"] for L in sl], power=su["bake"][1])
                    suns[cls] = su
            rep["files"] += [mpath + ".mod", lm + ".tex"]
            if cls in LIT_UNITS and stage in LIT_UNIT_STAGES:
                trans, groups = LIT_UNITS[cls]
                ldata, lrep, spheres = lit_model(e.data, groups)
                write(_lpc(out_root, mpath + "_lit.mod"), ldata, dry)
                rep["files"].append(mpath + "_lit.mod")
                lit[cls] = (dict(lit=mpath + "_lit", trans="0x%02X" % trans), spheres)
                mrep["lit_unit"] = lrep
            conv = {}
            for t in mrep["textures"]:
                if not t.startswith("lpc\\model\\") and not props2_texture_wanted(t, nat):   # Props2 2026-11-08
                    continue
                lp1_name = t[4:]
                te = find_entry(packs, lp1_name, T_TEX1)
                if te is None:
                    mrep.setdefault("missing_textures", []).append(lp1_name)
                    continue
                tdata, info = lp1_tex.convert(te.data, te.name)
                tag = lp1_mod.slot_tag(t)
                if tag in (1, 2):
                    tdata, how = fix_format(tdata, "NM" if tag == 1 else "MM")
                    if how:
                        mrep.setdefault("texture_formats_fixed", []).append("%s %s" % (t.split(B)[-1], how))
                conv[tag] = (t, tdata)   # Map111 2026-12-02: GLOW_MODELS bake below
                write(_lpc(out_root, t + ".tex"), tdata, dry)
                rep["files"].append(t + ".tex")
            g = GLOW_MODELS.get(mname)
            if g and 0 in conv and 2 in conv and cls not in suns:   # Map111 2026-12-02: LP1's lit look baked into the _BM
                write(_lpc(out_root, conv[0][0] + ".tex"), glow_bm(conv[0][1], conv[2][1], g["kd"], g["ks"], g["tint"], g.get("gamma", 1.0), g.get("core")), dry)
                mrep["glow"] = dict(g, tint=list(g["tint"]))
            ob = find_entry(packs, "collision\\om\\%s\\%s" % (mname, mname), T_OBA1)
            box = oba_box(ob.data) if ob else None
            mb = mrep["bounds"]
            if box is None or any(box[0][i] > mb[0][i] + 50 or box[1][i] < mb[1][i] - 50 for i in range(3)):
                # the OBJA box doesn't cover the model (om8318's first box is offset): use the model's bounds
                mrep["box_from"] = "model bounds (OBJA %s)" % ("missing" if box is None else "box %s doesn't cover it" % (box,))
                box = (mb[0], mb[1])
            else:
                mrep["box_from"] = "OBJA"
            done_models[mname] = (mpath, box, mrep, data)
        mpath, box, mrep, local = done_models[mname]
        sun = suns.get(cls)   # Hive10 2026-12-23 (SUN_PROPS)
        n += 1
        mat = lp1_matrix(r["pos"], r["angle"])
        if cls in WALK_SEPARATE:    # Flicker2 2026-11-24: one walk collision file + slot per structure
            ob3 = find_entry(packs, "collision\\om\\%s\\%s" % (mname, mname), T_OBA1)
            bxs = oba_boxes(ob3.data) if ob3 else []
            bxs = [x for i, x in enumerate(bxs) if i in WALK_SEP_BOXES.get(cls, range(len(bxs)))]   # Squad5 2026-11-25
            slot = WALK_SEP_FIRST + len(sep_walk)
            if bxs and slot <= WALK_SEP_LAST:
                sep_walk.append((n, bxs, mat, slot))
                extra = dict(extra, walkslot=slot)
        if cls in WALK_FROM_OBJA:   # Props2 2026-11-08: LP1 walks on its OBJA box -> our walk collision slot
            ob2 = find_entry(packs, "collision\\om\\%s\\%s" % (mname, mname), T_OBA1)
            if ob2 and oba_box(ob2.data):
                wb = oba_box(ob2.data)
                if cls in WALK_OBJA_TOP:   # Break2 2026-12-09: a flat capsule -> a column (above)
                    top = WALK_OBJA_TOP[cls]   # both ways: s104's door 7 lies upside down (z 170 deg)
                    wb = ([wb[0][0], -top, wb[0][2]], [wb[1][0], top, wb[1][2]])
                walk_boxes.append((n, wb, mat))
                extra = dict(extra, walkslot=WALK_SLOT)
        wpath = B.join(("lpc", stage, "doors", "door%d_%s" % (n, mname)))       # this door's model, baked into world space
        lit_fn = (lambda c: obj_light_fn(dimmed(obj_lights, shadows, c), c)) if is_lit(stage, cls) and obj_lights else None   # Lumen13, Look9
        if sun:
            lit_fn = sun_light(sun["lights"])
        write(_lpc(out_root, wpath + ".mod"), bake(local, mat, lit_fn, sun and sun["bake"]), dry)
        rep["files"].append(wpath + ".mod")
        extra = hive2_anim(stage, packs, cls, kind, extra, n, mname, local, mat, nat, scr, rep, dry, out_root, suns)   # Hive2 2026-11-24
        f = lambda v: ",".join("%.1f" % x for x in v)
        if cls in lit:
            extra = dict(extra, **lit[cls][0], joint=f(light_point(lit[cls][1], mat)))
        ex = " ".join("%s=%s" % (k, v) for k, v in extra.items())
        lines.append("door %d kind=%s cls=%s rec=Om[%d] model=%s pos=%s ang=%s box=%s,%s mat=%s ud=%s %s" % (
            n, kind, cls, r["index"], wpath, f(r["pos"]), f(r["angle"]), f(box[0]), f(box[1]),
            ",".join("%.6f" % x for x in mat[:12]), ",".join(str(x) for x in r["userData"][:4]), ex))
        rep["doors"].append(dict(n=n, kind=kind, cls=cls, rec="Om[%d]" % r["index"], pos=[round(x, 1) for x in r["pos"]],
                                 angle=r["angle"], box=box, userData=r["userData"][:4], model=wpath, local_model=mpath, model_report=mrep, **extra))
    rels = []         # Flicker2 2026-11-24: every walk collision file of the stage -> redirect_doors.txt
    wrel, wrep = props2_walk(stage, nat, out_root, walk_boxes, dry, redirect=rels)   # Props2 2026-11-08
    for cr in code_cols(stage, nat, out_root, dry, rels):   # Roar2 2026-12-22: LP1's code-loaded collision
        lines.append("# LP1 code-loaded collision %s (ScrList slot %d): %s" % (cr["file"], cr.get("slot", -1), cr.get("scrlist")))
        rep.setdefault("code_cols", []).append(cr)
    if wrel:
        lines.append("# walk collision %s (ScrList slot %d): %s" % (wrel, WALK_SLOT, wrep.get("scrlist")))
        rep["walk"] = wrep
    for dn, bxs, mt, slot in sep_walk:   # Flicker2 2026-11-24
        r2, rp2 = props2_walk(stage, nat, out_root, [(dn, b, mt) for b in bxs], dry, name="walk_door%d" % dn, slot=slot, redirect=rels)
        if r2:
            lines.append("# walk collision %s (ScrList slot %d, door %d): %s" % (r2, slot, dn, rp2.get("scrlist")))
            rep.setdefault("walk_separate", []).append(rp2)
    if rels:
        write_redirect(stage, out_root, rels, dry)
    # LP2-native LP1 doors (uOm8317, kept by lp1_osf.py) read LP2's own mission words; the runtime mirrors the bits
    mir = mirror_bits(stage)
    for k, no, why in mir:
        lines.append("mirror %d %d  # %s" % (k, no, why))
    rep["mirror"] = [dict(kind=k, no=no, why=w) for k, no, w in mir]
    if n or mir or os.path.exists(os.path.join(out_root, stage, "doors.txt")):   # Odds 2026-11-08: also rewrite an old table that has no doors left (s123)
        write(os.path.join(out_root, stage, "doors.txt"), ("\r\n".join(lines) + "\r\n").encode(), dry)
        rep["files"].append("lpc\\%s\\doors.txt" % stage)
        write(os.path.join(out_root, stage, "doors_report.json"), json.dumps(rep, indent=1, default=str).encode(), dry)
    return rep


def hive2_anim(stage, packs, cls, kind, extra, n, mname, local, mat, nat, scr, rep, dry, out_root=None, sun=None):
    """Hive2 2026-11-24: moving doors as flipbooks (lp1_iris.py): the uOm8300 iris (LP1 motion 0, closed -> open
    frames) and the uOm8318 gate (rises 5 m at 30 cm per 1/30 s = 0.56 s). anim=<path with %03d> nanim=N
    animdur=<s for closed -> open>; frame 0 = closed, N-1 = open."""
    import lp1_iris
    prefix = B.join(("lpc", stage, "doors", "door%d_%s_a" % (n, mname)))
    sn = (sun or {}).get(cls)
    if cls == "uOm8300" and kind == "flag":
        md = find_entry(packs, B.join(("model", "om", mname, mname)), T_MODEL1)
        lm = find_entry(packs, B.join(("motion", "om", mname, mname)), lp1_iris.T_LMT1)
        if md is None or lm is None:
            return extra
        sub = lambda name: (scr + B + name) if scr else None
        args = ("lpc" + B, B.join(("lpc", "doors", mname, "lpc_door_LM")), sub("lpc_area_CM"), sub("lpc_flat_NM"),
                sub("lpc_black_MM"))
        if sn:
            args = ("lpc" + B, sn["lm"], sn["cm"]) + args[3:]
        frames = lp1_iris.iris_frames(sys.modules[__name__], md.data, lm.data, args, n=41)
        for k, (f, data) in enumerate(frames):
            write(_lpc(out_root, prefix + "%03d.mod" % k), bake(data, mat, sn and sun_light(sn["lights"]), sn and sn["bake"]), dry)
        rep["files"].append(prefix + "000..%03d.mod" % (len(frames) - 1))
        # LP1: 80 motion frames at speed 2 = 40 frames of 1/30 s
        return dict(extra, anim=prefix + "%03d", nanim=len(frames), animdur="%.3f" % ((frames[-1][0] + 1) / 2.0 / 30.0))
    if cls == "uOm8318" and kind in ("vsgate", "lift", "sink"):
        rise = float(extra.get("rise", 500))
        steps = max(2, int(round(abs(rise) / 30.0)) + 1)             # LP1 30 cm per frame
        for k in range(steps):
            write(_lpc(out_root, prefix + "%03d.mod" % k), bake(local, lp1_iris.rise_matrix(mat, rise * k / (steps - 1))), dry)
        rep["files"].append(prefix + "000..%03d.mod" % (steps - 1))
        return dict(extra, anim=prefix + "%03d", nanim=steps, animdur="%.3f" % ((steps - 1) / 30.0))
    return extra


def mirror_bits(stage):
    """LP2's uOm8317 (Capcom's LP2 copy of LP1's door, vfunc_53 0x00D0CE60) reads LP2's sPlanetMain mission words
    [5] (+0x1464C) / [6] (+0x14650) and mDataBoxFlag (+0x14750) by mode userData[0]: 0 [6] bit ud[1]; 1 [5] 0x100;
    4 [5] 0x200000, [6] bit ud[1], [6] 0x8000; 5 data box bit ud[1]. Our runtime keeps LP1's flags in its own bank,
    so it copies exactly these bits across (LPC.ini [LP1Test] DoorMirror)."""
    p = os.path.join(GAME_LPC, stage, "ObjSet_lp1.osf")
    if not os.path.exists(p):
        return []
    sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf"))
    import osf
    j = osf.to_json(open(p, "rb").read())
    out = []
    for r in j["sets"]["Om"]:
        c = str(r["unit"]["class"])
        if c == "uOm862e":
            # Props2 2026-11-08: LP2's uOm862e (vfunc_53 0x00D56230, LP1's 0x008DD3F0) breaks into uOm8634 pieces when
            # mission [4] (+0x14648; LP1 +0x10424 = KIND 12) has bit userData[1]: s104's 7 cliff rocks fall on 12/1.
            no = r["userData"][1] & 31
            if (12, no) not in [(a, b) for a, b, _ in out]:
                out.append((12, no, "uOm862e userData[1] %d at %s" % (r["userData"][1], ",".join("%.0f" % x for x in r["position"][:3]))))
            continue
        if c != "uOm8317":
            continue
        ud = r["userData"]
        pos = ",".join("%.0f" % x for x in r["position"][:3])
        want = []
        if ud[0] == 0:
            want = [(14, ud[1] & 31)]
        elif ud[0] == 1:
            want = [(13, 23)]
        elif ud[0] == 4:
            want = [(13, 10), (14, ud[1] & 31), (14, 16)]
        elif ud[0] == 5:
            want = [(35, ud[1] & 31)]
        for k, no in want:
            if (k, no) not in [(a, b) for a, b, _ in out]:
                out.append((k, no, "uOm8317 mode %d at %s" % (ud[0], pos)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--lm-grey", type=float, default=0.55, help="brightness of the doors' flat lightmap (0..1)")
    a = ap.parse_args()
    for s in a.stages or DEFAULT_STAGES:
        if os.path.exists(STOP):
            print("STOP file found; stopping before", s)
            break
        rep = convert_stage(s, a.out, a.dry, a.lm_grey)
        for d in rep["doors"]:
            mr = d["model_report"]
            print("%s door %d %s %s %s at %s ang %s box %s (%s) model %s: %d meshes, bounds %s" % (
                s, d["n"], d["kind"], d["cls"], d["rec"], d["pos"], d["angle"], d["box"], mr["box_from"], d["model"],
                len([x for x in mr["meshes"] if "vertices" in x]), mr["bounds"]))
        for d in rep["left_out"]:
            print("%s left out %s %s at %s: %s" % (s, d["cls"], d["rec"], d["pos"], d["why"]))
        for m in rep["mirror"]:
            print("%s mirror flag %d/%d (%s)" % (s, m["kind"], m["no"], m["why"]))


if __name__ == "__main__":
    main()
