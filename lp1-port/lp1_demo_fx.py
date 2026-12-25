"""LP1 cut-scene effect sets -> LP2 effect lists for the demo records (Cine2, 2026-11-08). Python 3 stdlib only.

    python lp1_demo_fx.py [--out LP2r] [d22x00 d11x00 ...]      (default: the six Mission 0/1 demos; no --out = game\\LP2)

Order (fresh): lp1_demo.py build (writes fx_sets.txt) -> lp1_demo_fx.py -> lp1_demo.py build (writes the effect records).

lp1_demo.py writes, per demo, lpc\\demo\\<demo>\\fx_sets.txt (the LP1 sets its uEffectEdit / uEffectGenerator records and
its actors' mEffectEmitter groups use: effect\\sl_DEMO\\sl_<demo>\\<set>, a few elsewhere). This converts each one with
Flake's / Flake4's lp1_effects.py machinery (Converter.element: LP1 sprite / trail elements -> LP2 elements, EFA -> EAN,
textures) into lpc\\fx\\demo\\<demo>\\<set>.efl, elements relative to the emitter (posMode 0 "follow the unit": the
demo records give the position, parent and joint), no blanket near-camera fade (close-ups), and writes
lpc\\fx\\demo\\<demo>\\fx.txt (`res <class> <path>` lines: lp1_demo.py puts them in the demo's preload, textures and
anims before the lists). Then `lp1_demo.py build <demo> --out <copy>` writes the effect records (they are only written
for sets whose .efl exists). Report: lpc\\fx\\demo\\<demo>\\fx_report.json (elements kept / skipped and why).
"""
import json, os, struct, sys
import mtlib
import lp1_demo as D
import lp1_effects as X
import lp2_efl as L
import lp1_ak10_fx as AK   # Cine11 2026-12-04: GreenEye2's strip placement (DEMO_STRIPS)

B = chr(92)
HOLD_TO_SET_END = os.environ.get("LP1FX_HOLD", "1") == "1"   # Cine2 2026-11-24 (0 = particles end with LP2's emitter)
# Cine4 2026-11-25 (see convert_demo): "1" all record sets, "0" none, else a comma list of sets. Default: the d22x00
# soldiers' helmet lamps (07_h / 41_h on joint 10): f1331 visor glow on the lenses as LP1. All sets on cost d22x00 f4843's
# muzzle flash, d22x02 f185's jet glows and d11x00 f1041's sparkles (work\scratch\cine4\ojoint_*.jpg)
OFFSET_JOINTS = os.environ.get("LP1FX_OFFSET_JOINTS", "d22x00_07_h,d22x00_41_h")
# Cine9 2026-11-29: steady lamps (see held_static); LP1FX_HOLD_STATIC=0 = the old blinking envelope
HOLD_STATIC = os.environ.get("LP1FX_HOLD_STATIC", "1") == "1"
# Cine14 2026-12-24 (d22x02: the VS's thruster jets burned on after LP1 had put them out, even through the title at f3138):
# an actor emitter ends its set by "finish" (LP2 0x005B3AB0; mEndType is still 0 when the set goes to none), which only stops
# the emission, and a particle held 0xFFFF ticks then lives 36 more minutes. Common +0x1E0 bit 0 = LP2's own "particles go
# to their fade-out when the emitter ends" (element +0x1DC bit 29 -> tickFadeTimed 0x005ED2C0). 0 = the old behaviour.
HOLD_ENDS = os.environ.get("LP1FX_HOLD_ENDS", "1") == "1"
# Doors1 2026-12-24: demos whose model effects (type 5: prints, craters, debris) get LP1's own light group (lp1_fxtypes.model_block);
# comma list, "" = off, "*" = all. Only d22x06 is checked (its Effect_Light, group 10, is made for them).
EFM_LIGHT = [x for x in os.environ.get("LP1FX_EFM_LIGHT", "d22x06").split(",") if x]
# Room1 2026-12-23: the same for LP1 quads whose motion block is all zeros (the cockpits' monitor text, d22x00_03_v and
# d22x02_vs00r2 / r3: it pulsed every 8 frames, LP1's is steady); 0 = only motion kind 0, as before
HOLD_STILL_QUADS = os.environ.get("LP1FX_HOLD_STILL_QUADS", "1") == "1"
# Room1 2026-12-24: not for LP1's point lights with the same envelope (d11x00_armlight00 7, d70000_02_w 4): they have a looping
# colour curve (alpha 255 / 50 / 255 at ticks 0 / 10 / 20) and do pulse in LP1 (read live: 1.06 .. 0.22, 20 frames).
# Lumen10 2026-12-02: glare halo for LP1 type-13 elements in the glare pass (see the element loop)
GLARE_HALO = os.environ.get("LP1FX_GLARE_HALO", "1") == "1"
GLARE_K = float(os.environ.get("LP1FX_GLARE_K", "0.04"))   # head width (cm) -> sprite size (m) x 4: f1331 checked
GLARE_ALPHA = float(os.environ.get("LP1FX_GLARE_ALPHA", "2.0"))
GLARE_SEQ = int(os.environ.get("LP1FX_GLARE_SEQ", "11"))
# End13 2026-12-22 (Eyes1: d22x00 NEVEC goggles with orange ribbons and ghost discs in the air, f4312 / f4374 / f4682):
# LP1 type-13 lens elements as LP2 trails keep a 20-point world history, so every head turn and camera cut drew a
# ribbon from where the lens was. Demo type-13 elements now give only their glare halo (above); LP1FX_DEMO_TYPE13_TRAILS=1
# = the trails too.
TYPE13_TRAILS = os.environ.get("LP1FX_DEMO_TYPE13_TRAILS", "0") == "1"
# Cine9 2026-11-29: d22x06's lightning (efc-kaminari records, 6 strikes in the city view f607-804) = big type-2 sky-flash
# quads living 4-6 ticks, glow sprites, a 605 m warm point light (LP1 f642: it lights the far mountains tan too) and in
# 50_s the bolt itself (a type-1 trail, build mode 2, head 100 m: not ported). lp1_effects drops the quads as
# "screen-filling strobes" (Flake2, gameplay sets near the camera); here they are hundreds of metres away, so these sets
# keep them (comma list of set names; "0" = none). The bolt stays missing until trail mode 2 (0x004E3920) is ported.
# Cine11 2026-12-04 (m01-CS14): the Green Eye's demo sets emit from LP1's skinned strip effect\em_AK\em_ak1000 like its
# gameplay sets (GreenEye2, lp1_ak10_fx.strip_place): d22x01_02_a / d22x02_031's sac halo elements on lines 34..42 sat
# at the record's joint (52, the head) instead of on the sacs. Same rule here: main joint of the line (+0x3C), the
# line's bind-pose centre, a box over its extent. The demo ak10 keeps LP1's joint IDs (lp1_demo.convert_model).
# LP1FX_DEMO_STRIPS=0 = the old placement.
DEMO_STRIPS = os.environ.get("LP1FX_DEMO_STRIPS", "1") == "1"
STRIP_OWNERS = {"effect" + B + "em_ak" + B + "em_ak1000"}
DEMO_BRIGHT = float(os.environ.get("LP1FX_DEMO_BRIGHT", "1.0"))   # Cine11 2026-12-04: test scale of demo sprite brightness
STROBE_SETS = os.environ.get("LP1FX_STROBE_SETS", "d22x06_50_s,d22x06_51_s,d22x06_52_s")
# End9 2026-12-10 (m01-CS06): the cockpit monitor sets have no joint (instance +0x0C = -1), so Cine2's hold-to-set-end
# rule (below) skipped them: d22x00_03_v's dark screen veil (element 72, blend alpha 150, one emit, envelope "hold while
# the emitter runs") lived 14 ticks after f5667 instead of to f6390, and our screens stayed bright where LP1's are
# dimmed. These sets get the rule too (comma list; "" = the old behaviour). Other jointless sets are not checked yet.
# End9 2026-12-10: the turn (degrees x, y, z) that stands LP1's plane-0 / plane-1 quads up (quad_lp2 stand)
QUAD_STAND = tuple(tuple(float(v) for v in p.split(",")) for p in
                   os.environ.get("LP1FX_QUAD_STAND", "90,90,0;90,0,0").split(";"))
# End9 2026-12-10 (m01-CS06): colour alpha scale per set, "set:k,set2:k". d22x00_03b_v = ~90 additive orange
# (255, 113, 12) sprites along the overhead lamp tubes; overlapping in LP2's HDR buffer and doubled by the demo exposure
# they summed to lime yellow (211, 211, 34) where LP1's 8-bit buffer gives orange (248, 194, 6); 0.15 gave
# (212, 155, 12), 0.3 (211, 194, 17). d22x02_vs00r4 is the same 89 sprites.
# Room1 2026-12-23: 0.18 was fitted under the old demo exposure and left the tubes orange (f5702 (245, 204, 4), LP1
# (243, 237, 6)). 0.5 = LP1's own: its sprite shader halves the colour (XfPrim x 0.5) before the exposure 1 / 0.45, ours has
# the same exposure (lum 2.222) without the half.
# End13 2026-12-23 (m01-CS04, d22x00 f899, under Room1's star filter): the same 0.5 on the troopers' lens sprites (d22x00_07_h)
# was measured and is NOT LP1's: lens mean colour (233, 139, 132) in LP1, (234, 133, 118) at 1.0, (159, 79, 77) at 0.5 (red
# area 1161 / 1733 / 497). These sprites stay at 1.0 (scenario end13_goggle_streak).
SET_BRIGHT = {k.lower(): float(v) for k, v in (e.split(":") for e in
              os.environ.get("LP1FX_SET_BRIGHT", "d22x00_03b_v:0.5,d22x02_vs00r4:0.5").split(",") if e)}
def _per_set(name, default):
    return {k.lower(): float(v) for k, v in (e.split(":") for e in os.environ.get(name, default).split(",") if e)}


# Cine9 2026-12-22 (m01-CS28, d22x01 f431-515): brightness factor per set, every sprite / quad / model element (DEMO_BRIGHT
# is camera-facing sprites only). LP1's sprite shader halves the colour and its tone map doubles it; ours leave the
# shader whole and get the scene's exposure (lum 2.59), so LP1's level is 2 / 2.59 = 0.77 of ours (Cine11's ratio).
# At 1.0 the Green Eye's breath, the ice wave and the freeze glow summed to one white picture. Only these sets are
# checked against LP1 (f484: wall 217, floor 213 / LP1 224, 214); the others keep 1.0. 11_h 0.5 is by eye. "" = off.
# Doors1 2026-12-24: d22x06's crater and foot dust x 1.3, the men's prints x 1.15. FITTED to LP1's pictures at f196 / f267 / f338, not LP1
# numbers: 1.0 leaves them darker than the snow, 1.5 burns the prints out, 2 everything. Prints, dark part / light edge over the snow:
# LP1 0.94 / 1.07, at 1.0 0.84 / 1.01, at 1.3 0.99 / 1.24. Our snow there is short of LP1 by about as much (m01-CS08).
SET_LUM = _per_set("LP1FX_SET_LUM", "d22x01_08b_a:0.77,d22x01_03_s:0.77,d22x01_11_h:0.5,d22x06_00_h:1.3,d22x06_02_h:1.3,d22x06_03_h:1.15,"
                   "d22x06_04_h:1.15,d22x06_05_h:1.15,d22x06_06_h:1.3,d22x06_11_v:1.3,d22x06_12_v:1.3")
# Depth offset (cm) per set instead of LP1's. LP2 pulls a sprite the whole offset toward the eye, LP1 only to first order
# (d k / (d + k), lp1_fx.cpp Flicker2; that rule skips cut-scene units): the breath's -150 / -200 covered the frozen
# soldier. LP1 has the haze just in front of him at f473 (pale body) and just behind at f484 (clear): -100 is the value
# that does both (0 / -80: he stays dark at f473; -120: covered at f484). "" = off.
SET_DEPTH = _per_set("LP1FX_SET_DEPTH", "d22x01_08b_a:-100")
# Room1 2026-12-23: + d22x02_vs00r2 / r3 / r4 (screen text + veil, tube sprites; one emit, every joint -1). They died after
# ~14 ticks: at f126 and f469 the tubes were dull and the monitor a flat bright green. vs00r3 also needs NO_FADE_SETS below.
HOLD_WORLD_SETS = [x for x in os.environ.get("LP1FX_HOLD_WORLD_SETS",
                   "d22x00_03_v,d22x02_011_v,d22x02_081_v,d22x02_181_v,d22x02_vs00r2,d22x02_vs00r3,d22x02_vs00r4").lower().split(",") if x]
# End10 2026-12-22 (m01-CS06, d22x02 f2277): sets on the cockpit model (omc017's mEffectEmitter, every instance joint
# -1) got the blanket near-camera fade of demo world sets (draw flags04 0x4: alpha 0 closer than 2.56 m); the camera
# sits < 1 m from the screen, so the screen text / veil (vs00r2) and the lamp sprites (vs00r4) never showed. LP1 fades
# them only by their own renderFlags 0x10 (none set). These sets keep that, like sets on a joint.
# End11 2026-12-22 (m01-CS06 point 1): + d22x02_182, the spark streaks flying past the camera inside the cockpit at f2277 (e01, groups 1-3: type-1 streaks, type-0 sparks, type-15 lights); LP1 sets no renderFlags 0x10 on them. Of the 21 other jointless demo sets only this one showed a hidden effect (A/B at the closest camera moment per set, work\scratch\end11\ab2_sheet_*.png); the breath sets (d11x00_06_h, d22x01_09_h) stay faded: LP1's close-ups show no breath (d11x00 f1042-1163) and ours would add a thick puff.
# Room1 2026-12-24: GPU sparks that are no weather: [Display] WeatherParticles / WeatherOpacity (Small: 0.75 x size, gone within 1.5 m, full
# from 4 m) leaves them alone; lp1_fx.cpp gives them LP1's screen size whatever the lens ("lp1" in gpu.txt). ik_hm0002 = the harmonizer's sparks, 1-3 m from the camera in d11x00.
NOT_WEATHER = tuple(x for x in os.environ.get("LP1FX_NOT_WEATHER", "ik_hm0002").lower().split(",") if x)
# Room1 2026-12-24: + ik_hm0002 (Wayne's harmonizer in d11x00 f530-785: sparks, light trails, blue-green glow): the camera is 1.5 m away, so
# nearly all of it was faded out. LP1 sets no renderFlags 0x10 on it.
NO_FADE_SETS = [x for x in os.environ.get("LP1FX_NO_FADE_SETS", "d22x02_vs00r2,d22x02_vs00r3,d22x02_vs00r4,d22x02_182,ik_hm0002").lower().split(",") if x]


# Cine9 2026-12-22 (m01-CS08): sets (name prefixes) whose LP1 quads keep LP1's own plane, angles and rotation order
# (lp1_effects.quad_exact). d22x06's sky: the cloud sheets, the 900 m sunrise glare and the lightning's sky flashes lie
# flat overhead in LP1; as camera-facing sprites they stood up as white and pink blobs. d22x01_03_s (m01-CS28): the ice
# wave's 450 white mist sheets, 3 m wide, lie on the road in LP1; standing they walled the frozen troopers in. "" = off.
# End13 2026-12-22 (m01-CS03): FLOOR_QUADS = EXACT_QUADS lying on the floor, without the soft-particle depth fade
# (draw +0x38; 1-2 cm above the floor it faded them to nothing, as quad_lp2 found). d22x00_28_a / 32_a / 40_a = the
# green Akrid blood pools (plane 2, 0.5-3.5 m, placed by the d22x00_efc sub-scheduler, lp1_demo SUB_SCHEDULERS) lie
# on the floor in LP1; as sprites they stood up as green spray. "" = off.
FLOOR_QUADS = [x for x in os.environ.get("LP1FX_FLOOR_QUADS", "d22x00_28_a,d22x00_32_a,d22x00_40_a").lower().split(",") if x]
# FLOOR_MODE "lp2" = SnowFeel2's quad_lp2 (orient 0x642, flat on the emitter's axes, no soft fade): f3029 floor green
# pixels LP1 22118, before 490, as sprites 48445 (standing spray), flat 9178. "exact" (quad_exact without the soft fade)
# drew nothing at all (not followed up).
FLOOR_MODE = os.environ.get("LP1FX_FLOOR_MODE", "lp2")
# End13 2026-12-22 (train 9: demo_visor_glow failed): d22x00_07_h at 0.3 left the troopers' line-up (f899) with ~10 red
# pixels (LP1 1161, before ~500, test limit 150), so the lens layers stay at 1.0. The white glow beside the lenses in
# close-ups (f4682) was the type-13 glare halo: NO_HALO_SETS leave it out for these sets (f899 red 209 with or without
# it; f4682 white halo gone). LP1FX_DEMO_NO_HALO="" = halo everywhere.
# End13 2026-12-23: with LP1's star filter in (Room1, threshold 0.55 for f761-1040) the f899 streak is LP1's; the lens layers
# stay at 1.0 (see SET_BRIGHT above). The halo adds nothing at f899 (573 / 627 red with / without, 0.5 lenses).
NO_HALO_SETS = [x for x in os.environ.get("LP1FX_DEMO_NO_HALO", "d22x00_07_h").lower().split(",") if x]
# Room1 2026-12-23 (m01-CS31, d22x00 f5702: keypad and dials dark): the cockpit's side panels (x +-40: keypad lights, dial
# glows, warning lamps) are LP1 quads of plane 1 (YZ, mirrored); QUAD_STAND's turn for plane 1 was never checked and showed them
# edge-on, as thin upright lines. LP1's own planes and angles (quad_exact) put them flat on the panel.
COCKPIT_QUADS = "d22x00_03_v,d22x02_011_v,d22x02_081_v,d22x02_181_v,d22x02_vs00r2,d22x02_vs00r3"
# Room1 2026-12-23 (d22x00 f899, the goggles' star twice LP1's): the NEVEC visor lamps are LP1 quads of plane 4 (facing out of the
# lens), 2.4 x 0.8 cm. Planes 4-6 took neither quad rule and became square sprites: a thick soft band over the lens.
VISOR_QUADS = "d22x00_07_h,d22x06_01_h,d22x01_00_h"
# Room1 2026-12-24: d11x00's window light: six quads 67 x 245 / 36 x 219 cm in the high windows and one by the table. As squares
# the glow under the windows was gone (distance to LP1 square -> exact: f350 13.4 -> 10.4, f1734 20.0 -> 16.3, f1806 15.2 -> 10.0).
WINDOW_QUADS = "d11x00_s700,d11x00_05_s"
EXACT_QUADS = [x for x in os.environ.get("LP1FX_EXACT_QUADS",
               "d22x06_3,d22x06_5,d22x01_03_s," + COCKPIT_QUADS + "," + VISOR_QUADS + "," + WINDOW_QUADS).lower().split(",") if x]


def still_quad(lel):
    """Room1 2026-12-23: LP1 quad (type 2 / 14) with a motion kind 1..4 that moves nothing: speeds, gravity and friction
    are all 0. LP1's fade (0x004EC690) holds it at full while the element runs (+0x18 bit 0x10, cleared by stopEmit
    0x004D6880 only), so an endless one is as steady as a particle without motion."""
    if not HOLD_STILL_QUADS or lel.type not in (2, 14) or lel.mk not in (1, 2, 3, 4) or lel.motion is None:
        return False
    mo = lel.motion
    return not any(struct.unpack_from("<3f", lel.b, mo)) and not any(struct.unpack_from("<8f", lel.b, mo + 0x10))


def hold_forever(el2):
    """the element's particles hold 0xFFFF ticks (bit 0 of the envelope flags off), and fade out once the set is ended"""
    env = bytearray(el2.blocks[2])
    L.setf(env, 0x004, "HH", 0xFFFF, 0)
    env[0xE] &= 0xFE
    el2.blocks[2] = bytes(env)
    if HOLD_ENDS:
        c = bytearray(el2.blocks[0])
        L.setf(c, 0x1E0, "I", struct.unpack_from("<I", c, 0x1E0)[0] | 1)
        el2.blocks[0] = bytes(c)


def held_static(el2, lel=None):
    """Cine9: element that emits every tick forever (LP2 cycles 0 / pause 0), whose particle stays on the emitter
    (motion kind 0) and holds 'while the emitter runs' (envelope flag bit 0): a lamp / glow in LP1."""
    c, env = el2.blocks[0], el2.blocks[2]
    if not c or not env or len(env) < 0x10 or el2.kinds[2] not in (1, 2) or \
            (el2.kinds[3] != 0 and not (lel is not None and still_quad(lel))):
        return False
    if not struct.unpack_from("<H", env, 0xE)[0] & 1:
        return False
    cyc, cycr = struct.unpack_from("<HH", c, 0xAC)
    pause, pauser = struct.unpack_from("<HH", c, 0xB4)
    return cyc == 0 and cycr == 0 and pause == 0 and pauser == 0


# Cine14 2026-12-24: LP1 header layer 1 = draw pass 10, after the screen filters of pass 9 (tone map, level correct): such sprites
# are not exposed nor graded. The DLL ([LP1Test] FxLatePass) takes draw block byte 1 = 4 as "after the grade" (LP2 pass 16). d22x01
# f712: the dark puffs (15_s) were 2x too bright in pass 11 (42,56,62), LP1 (21,26,26), now (26,30,30).
# LP1FX_LATE = d22 (default: the d22x0? scenes; d70000 / d11x00's breath sets were tuned without it) | all | 0
LATE = os.environ.get("LP1FX_LATE", "d22")


# LP1's picture keeps values above white after the exposure (a cloud over the breath, which is several times over white, stays
# white); ours is clamped before pass 16, the cloud greyed the core (d22x01 f305: 137, LP1 234, without the cloud 235). Such a
# cloud is drawn first instead (pass 11, behind the breath), its brightness divided by the scene's exposure: file -> factor
LATE_UNDER = {"d22x01_15_s_g3": 1 / 2.59}   # building_smk1, f175-365
# Cine14 2026-12-24 (demo_flat_quads f484, m01-CS28): sets that stay before the grade for the same reason. The frozen soldier's glow
# (11_h) lies over the white haze: after the clamp it greyed haze and glow (ice 129, floor 176; before the grade 177 / 211; LP1 185 / 214)
LATE_SKIP = tuple(x for x in os.environ.get("LP1FX_LATE_SKIP", "d22x01_11_h").lower().split(",") if x)
# ... and breath sets that keep motion kind 1: 08b_a (G_eye_breath3 / 4, f431-646) matched LP1's own particles within 3 cm with it
# (Cine9, effects.md); with kind 4 the haze on the back wall was thin (f484 173-183, LP1 224)
M7_PLAIN = tuple(x for x in os.environ.get("LP1FX_M7_PLAIN", "d22x01_08b_a").lower().split(",") if x)


def late_under(name, lst):
    k = LATE_UNDER.get(name[:-4].lower()) if LATE != "0" else None
    for el in lst if k else ():
        if getattr(el, "lp1_layer", None) == 1 and el.blocks[1]:
            b = bytearray(el.blocks[1])
            b[1] = 2   # pass 11 (the whole set's file, written before, marked the same element)
            struct.pack_into("<2f", b, 0x18, *(v * k for v in struct.unpack_from("<2f", b, 0x18)))
            el.blocks[1] = bytes(b)
            el.lp1_layer = 3   # LP1's first pass: X.draw_order's farthest band


def late_pass(demo, lst, name=""):
    if LATE == "0" or (LATE != "all" and not demo.startswith(LATE)) or name.lower().startswith(LATE_SKIP or ("?",)):
        return
    for el in lst:
        if getattr(el, "lp1_layer", None) == 1 and el.blocks[1] and len(el.blocks[1]) >= 0x18 and el.kinds[1] != 10:
            b = bytearray(el.blocks[1])
            b[1] = 4
            el.blocks[1] = bytes(b)


def convert_demo(demo, game, log=print, lpc_out=None):
    lpc = os.path.join(game, "lpc")
    lpc_in = lpc
    if lpc_out:   # Cine6 2026-11-26: the merge train's --out <copy>\nativePC\lpc-train-data (an empty folder in lpc layout)
        lpc_in, lpc = os.path.join(os.path.dirname(os.path.abspath(lpc_out)), "lpc"), lpc_out
    sets_txt = os.path.join(lpc_in, "demo", demo, "fx_sets.txt")
    if not os.path.exists(sets_txt):
        log("%s: no fx_sets.txt (run lp1_demo.py build first)" % demo)
        return None
    sets = [l.strip() for l in open(sets_txt, encoding="latin1") if l.strip()]
    cv = X.Converter("s223", lpc, log)
    cv.arcs = [mtlib.Arc(p) for p in D.demo_arcs(demo)]
    cv.light_group = D.lp2_light_group   # Puff 2026-11-24: LP1 type-15 lights light the demo's (shifted) groups
    cv.demo_sets = True                  # Cine6 2026-11-26: LP1 speed curves (lp1_effects SPEED_CURVE "demo")
    cv.efm_light_group = D.lp2_light_group if demo in EFM_LIGHT or "*" in EFM_LIGHT else None   # Doors1 2026-12-24 (EFM_LIGHT)
    # Cine10 2026-12-03: LP1 type 6 (a ribbon along a generated straight path: rays / streaks) as GreenEye2's stretched
    # type-1 sprites (lp1_effects type6_sprites) instead of skipped: d22x01_06_a's Green Eye burst (f300-340), d22x00 /
    # d22x02 Akrid sets (29 elements). Tried at d22x01 f305 / f334: adds thin streaks, not LP1's grainy spray; off by
    # default until judged (LP1FX_DEMO_TYPE6=1 = on)
    cv.type6_sprites = os.environ.get("LP1FX_DEMO_TYPE6", "0") == "1"
    # Puff 2026-11-24: per-element joints (ESL instance +0x0C -> element common +0x3C) only for the sets of actor
    # mEffectEmitter groups (lp1_demo.py fx_emitter_sets.txt: d22x02's VS thruster jets sat inside the body without them);
    # records (uEffectEdit) get Cine2's per-joint copies instead (+0x3C there lost d22x01's joint-50 breath).
    # LP1FX_ELEMENT_JOINTS=1 all sets, 0 none, emitters (default)
    ej_mode = os.environ.get("LP1FX_ELEMENT_JOINTS", "emitters")
    em_txt = os.path.join(lpc_in, "demo", demo, "fx_emitter_sets.txt")
    em_sets = {l.strip().lower() for l in open(em_txt, encoding="latin1") if l.strip()} if os.path.exists(em_txt) else set()
    core = os.path.join(X.SRC1, "core.arc")
    if os.path.exists(core):
        cv.arcs.append(mtlib.Arc(core))
    rep = dict(demo=demo, sets={}, missing=[])
    strips, strip_bind = {}, [None]   # Cine11 2026-12-04 (DEMO_STRIPS)
    gpu = []             # Cine4 2026-11-25: "<efl> i,j": elements converted from LP1 type-9 GPU flakes, per written file

    def put(name, lst):  # one demo .efl (+ its gpu line: lp1_fx sizes these flakes by [Display] WeatherParticles)
        late_under(name, lst)
        lst = X.draw_order(lst)
        late_pass(demo, lst, name)
        cv.write(X.PREFIX + "demo" + B + demo + B + name, L.build(lst))
        idx = [str(i) for i, e in enumerate(lst) if getattr(e, "lp1_gpu", False)]
        if idx:
            gpu.append("%s %s%s\n" % (name[:-4].lower(), ",".join(idx), " lp1" if name.lower().startswith(NOT_WEATHER) else ""))
    groups = {}
    gsets = {}           # Cine2 2026-11-24: set -> {instance group: its joints} (group_sets.json)
    for esl in sets:
        d = cv.find(X.T_ESL, esl)
        if d is None:
            rep["missing"].append(esl)
            continue
        s = X.Lp1Set(esl, d)
        # sets on a joint (instance +0x0C >= 0: lamps, arm lights, muzzle flashes) keep no near-camera fade (close-ups);
        # world sets (no joint: snow, fog, sky, dust) get LP1's near fade as on the stages, else the camera's own
        # snowflakes fill the screen as big blobs (d22x06)
        joints = [struct.unpack_from("<i", d, 0x20 + 0x40 * k + 0x0C)[0] for k in range(len(s.instances))]
        igroups = [inst["group"] for inst in s.instances]     # Cine2 2026-11-24: ESL instance +0x04
        kept = []                                             # (instance index, element) of the kept ones
        cv.unit_sets = any(j >= 0 for j in joints) or esl.split(B)[-1].lower() in NO_FADE_SETS   # End10 (NO_FADE_SETS)
        cv.element_joints = ej_mode == "1" or (ej_mode == "emitters" and esl.lower() in em_sets)   # Puff 2026-11-24
        cv.keep_strobes = esl.split(B)[-1].lower() in STROBE_SETS.lower().split(",")   # Cine9 (see STROBE_SETS)
        cv.near_fade_all = True   # Blizzard 2026-11-24: stage sets follow LP1's renderFlags 0x10 now; demo world sets keep the blanket fade
        els, why = [], {}
        by_joint = {}                    # Cine2 2026-11-24: kept elements per joint group (see groups.json below)
        set_ej = cv.element_joints
        oj_set = OFFSET_JOINTS == "1" or (OFFSET_JOINTS != "0" and esl.split(B)[-1].lower() in OFFSET_JOINTS.lower().split(","))
        drop_test = {int(x) for e in os.environ.get("LP1FX_DEMO_DROP", "").split(";") if e.split(":")[0].lower() == esl.split(B)[-1].lower()
                     for x in e.split(":")[1].split(",")}   # Cine11 2026-12-04: test switch "set:i,j;set2:k" (instances left out)
        for k_inst, inst in enumerate(s.instances):
            if k_inst in drop_test:
                continue
            # Cine4 2026-11-25: a record's per-joint copy only moves the unit to the joint; LP2 doesn't turn the
            # instance offset by the joint's rotation (d22x00_07_h's visor lamps at (+-4.2, 5.2, 14) on joint 10 sat
            # behind the head). LP1FX_OFFSET_JOINTS=1: instances on a joint WITH an offset get element +0x3C (the
            # joint's full matrix); zero-offset ones (d22x01's joint-50 breath, where +0x3C lost it) stay as before
            cv.element_joints = set_ej or (oj_set and joints[k_inst] >= 0
                                           and sum(c * c for c in inst["pos"]) > 1.0)
            cv.m7_plain = esl.split(B)[-1].lower() in M7_PLAIN
            try:
                el2, w = cv.element(inst, s.elements[inst["elem"]], world_pos=False)
            except Exception as ex:      # noqa: BLE001 - one odd element must not stop the set
                el2, w = None, "error: %s" % ex
            lq = s.elements[inst["elem"]]
            exact = bool(el2) and el2.kinds[1] == 0 and lq.type in (2, 14) and any(
                esl.split(B)[-1].lower().startswith(p) for p in EXACT_QUADS + FLOOR_QUADS)
            floor = exact and any(esl.split(B)[-1].lower().startswith(p) for p in FLOOR_QUADS)   # End13
            if floor and FLOOR_MODE == "lp2":
                el2, exact = X.quad_lp2(el2, lq), False
            if exact:   # Cine9 2026-12-22 (EXACT_QUADS)
                small = struct.unpack_from("<f", el2.blocks[1], 0x20)[0]
                el2 = X.quad_exact(el2, lq)
                # Room1 2026-12-23: quad_exact writes size 1.0, which draw_order takes for a big, far element. LP1 sorts by depth: the
                # monitor's dark veil (plane 0, 16.1 x 8.5 cm) lies 2 cm behind the text and bars, the black shading sheets of
                # d22x02 (listed last) over the keys. The veil stays in the far band, the rest keeps its sprite's size.
                veil = lq.b[lq.o + 0x14C] == 0 and lq.f(0x120, "f") <= X.QUAD_MAX_CM
                if el2.kinds[1] == 2 and not veil and any(esl.split(B)[-1].lower().startswith(p) for p in COCKPIT_QUADS.split(",")):
                    el2.sort_size = small
                if el2.kinds[1] == 2 and any(esl.split(B)[-1].lower().startswith(p) for p in FLOOR_QUADS):   # End13
                    db = bytearray(el2.blocks[1]); L.setf(db, 0x038, "I", 0); el2.blocks[1] = bytes(db)
            if (el2 and not exact and X.QUAD_ASPECT in ("demo", "all") and X.quad_ok(lq) and lq.b[lq.o + 0x14C] in (0, 1, 2, 3)
                    and el2.kinds[1] == 0):
                el2 = X.quad_lp2(el2, lq, stand=QUAD_STAND)   # End9 2026-12-10: LP1 quads lying flat stay flat (lp1_effects QUAD_ASPECT)
            ka = SET_BRIGHT.get(esl.split(B)[-1].lower(), 1.0)   # End9 2026-12-10 (SET_BRIGHT): colour alpha
            if el2 and ka != 1.0 and el2.blocks[1] and len(el2.blocks[1]) > 0x50:
                db = bytearray(el2.blocks[1])
                for oc in (0x4B, 0x4F):
                    db[oc] = max(0, min(255, int(round(db[oc] * ka))))
                el2.blocks[1] = bytes(db)
            name = esl.split(B)[-1].lower()   # Cine9 2026-12-22 (SET_LUM, SET_DEPTH)
            if el2 and el2.kinds[1] in (0, 1, 2, 5) and el2.blocks[1] and (name in SET_LUM or name in SET_DEPTH):
                db = bytearray(el2.blocks[1])
                if name in SET_LUM:
                    L.setf(db, 0x018, "ff", *[v * SET_LUM[name] for v in struct.unpack_from("<ff", db, 0x18)])
                if name in SET_DEPTH:
                    L.setf(db, 0x00C, "i", int(SET_DEPTH[name]))
                el2.blocks[1] = bytes(db)
            kb = DEMO_BRIGHT
            if el2 and kb != 1.0 and el2.kinds[1] == 0 and el2.blocks[1] and len(el2.blocks[1]) > 0x20:
                db = bytearray(el2.blocks[1])   # Cine11 2026-12-04 (see DEMO_BRIGHT)
                b0, b1 = struct.unpack_from("<ff", db, 0x18)
                L.setf(db, 0x018, "ff", b0 * kb, b1 * kb)
                el2.blocks[1] = bytes(db)
            if el2:
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF)
                if DEMO_STRIPS:   # Cine11 2026-12-04 (see DEMO_STRIPS)
                    lel = s.elements[inst["elem"]]
                    sp = lel.b[lel.o + 0x30:lel.o + 0x70].split(b"\0")[0].decode("latin1").lower()
                    if sp in STRIP_OWNERS and lel.b[lel.o + 0x72] & 0x40:
                        if sp not in strips:
                            strips[sp] = AK.strip_lines(cv, sp)
                        if strip_bind[0] is None:
                            strip_bind[0] = AK.bind_positions()
                        if AK.strip_place(blk, lel, strips, strip_bind[0]) is not None:
                            rep["strip_placed"] = rep.get("strip_placed", 0) + 1
                env = el2.blocks[2]
                hold_here = joints[k_inst] >= 0 or esl.split(B)[-1].lower() in HOLD_WORLD_SETS   # End9 (HOLD_WORLD_SETS)
                if (HOLD_TO_SET_END and hold_here and env and struct.unpack_from("<H", env, 0xE)[0] & 1
                        and struct.unpack_from("<H", blk, 0xAC)[0]):
                    # Cine2 2026-11-24 (the Green Eye's eye glow, d22x01_02_a, never showed): a particle that holds
                    # until its emitter ends (envelope flags bit 0) stays while the set runs in LP1, but LP2's emitter
                    # ends after its emit cycles (here 1), so the glow was gone ~16 frames after the set started.
                    # Such elements emit endlessly here (cycles 0, no pause; the full pool re-emits in place). Only
                    # for instances on a joint (now placed as LP1 places them); muzzle flashes don't hold (cycles 0).
                    L.setf(blk, 0xAC, "HH", 0, 0)
                    L.setf(blk, 0xB4, "HH", 0, 0)
                    rep["held"] = rep.get("held", 0) + 1
                el2.blocks[0] = bytes(blk)
                if HOLD_STATIC and held_static(el2, s.elements[inst["elem"]]):
                    # Cine9 2026-11-29 (Chris: the troopers' visor glow BLINKS in d22x00): an emitter that emits every tick
                    # forever (cycles 0, no pause) with LP1's fade 'hold while the element runs' and a particle locked to
                    # the emitter is a steady lamp in LP1. LP2's envelope hold flag doesn't hold it (GreenEye2: it holds
                    # only while the emitter emits): the one-slot pool's particle lived hold + fade-out ticks, faded, died
                    # and was re-emitted a tick later (07_h: dips every 4 ticks, the big glow sprite decayed over 14).
                    # As lp1_ak10_fx: envelope hold 0xFFFF ticks, flag off; the record's unit still ends it.
                    hold_forever(el2)
                    rep["held_static"] = rep.get("held_static", 0) + 1
                # Cine7 2026-11-26: LP1 key curve 1 (emitter shape over the emit ticks) -> slices (shape_slices)
                trail13 = s.elements[inst["elem"]].type == 13 and not TYPE13_TRAILS   # End13 (TYPE13_TRAILS)
                for e3 in ([] if trail13 else cv.shape_slices(inst, s.elements[inst["elem"]], el2)):
                    els.append(e3)
                    kept.append((k_inst, e3))
                    by_joint.setdefault(max(joints[k_inst], 0), []).append(e3)
                # Lumen10 2026-12-02 (visor glare): LP1 type 13 with its occlusion byte (+0x158) also goes into LP1's glare
                # pass (global +0x8A34), which spreads it into a soft halo before the tone map; LP2 has no such pass, so
                # the element gets a soft additive glow sprite at the same place (lp8100's round cell, GLARE_SEQ) of
                # 4 x its head width (GLARE_K: cm -> m) in the element's colour, alpha x GLARE_ALPHA (d22x00 f1331 visor lamps).
                lp1e = s.elements[inst["elem"]]
                # Lumen10 2026-12-02: a type-13 lamp trail that emits forever (cycles / pause 0) holds like Cine9's
                # held_static lamps (its LP1 fade 'hold 2 + out 2' blinked the 07_h visor halo, demo_visor_glow)
                if lp1e.type == 13 and el2.kinds[1] == 1 and el2.blocks[2] and len(el2.blocks[2]) >= 0x10 and \
                        struct.unpack_from("<H", el2.blocks[0], 0xAC)[0] == 0 and struct.unpack_from("<H", el2.blocks[0], 0xB4)[0] == 0:
                    hold_forever(el2)
                    rep["held_static"] = rep.get("held_static", 0) + 1
                if GLARE_HALO and lp1e.type == 13 and lp1e.b[lp1e.o + 0x158] and esl.split(B)[-1].lower() not in NO_HALO_SETS:
                    v = struct.unpack_from("<I", el2.blocks[1], 0x48)[0]
                    col = bytes(((v >> 16) & 255, (v >> 8) & 255, v & 255, min(255, int(((v >> 24) & 255) * GLARE_ALPHA))))
                    hw = lp1e.f(0x130, "f")
                    try:
                        e4, _ = cv.element(inst, lp1e, world_pos=False, force_sprite=dict(colour=col, seq=GLARE_SEQ, size=hw * GLARE_K))
                    except Exception as ex:   # noqa: BLE001
                        e4 = None; why["glare halo: %s" % ex] = why.get("glare halo: %s" % ex, 0) + 1
                    if e4:
                        blk4 = bytearray(e4.blocks[0]); L.setf(blk4, 0, "I", 0xFFFFFFFF); e4.blocks[0] = bytes(blk4)
                        hold_forever(e4)   # Cine14: the halo's envelope is 0xFFFF ticks too (lp1_effects force_sprite)
                        els.append(e4); kept.append((k_inst, e4))
                        by_joint.setdefault(max(joints[k_inst], 0), []).append(e4)
                        rep["glare_halos"] = rep.get("glare_halos", 0) + 1
            else:
                why[w] = why.get(w, 0) + 1
        base = esl.split(B)[-1]
        if els:
            put(base + ".efl", els)
        # Cine2 2026-11-24 (LP1 0x00509210): LP1 puts each ESL instance on its own joint (instance +0x0C; -1 = the
        # unit's joint = the record's mJntNo, default 0). An LP2 unit has one parent joint, so a set whose instances
        # name several joints is also written once per joint (<set>_j<joint>.efl); lp1_demo.py gives a record that
        # uses it one effect unit per joint (groups.json). d22x01_02_a: the eye glows on joint 52, the rest on 0.
        if len(by_joint) > 1:
            for jg, sub in sorted(by_joint.items()):
                put(base + "_j%d.efl" % jg, sub)
        groups[base] = sorted(by_joint)
        # Cine2 2026-11-24 (Puff: d22x01 f712's dark puffs): LP1 keeps only the instances whose group (ESL +0x04)
        # is -1 or the record's mGroupNo (LP1 0x004D7EB0); d22x01_15_s is used by G-eye_ashimoto (group 1) and
        # building_smk0 (group 2) with different instances. A set whose kept instances carry several groups is also
        # written once per group (<set>_g<group>.efl, the group's instances + the -1 ones), each split by joint
        # again when it has several (<set>_g<group>_j<joint>.efl); lp1_demo.py picks the record's group.
        # Cine3 2026-11-24: also for sets whose instances all share one group (a record of another group keeps none
        # of them in LP1), and "n" = the -1 instances alone (what a record whose group no instance has keeps:
        # d22x02_041 / 061 are group 1 + -1, used by records of group -1 and 0)
        gs = sorted({g for g in igroups if g >= 0})
        if gs:
            gsets[base] = {}
            sub = [(k, e) for k, e in kept if igroups[k] == -1]
            if sub:
                put(base + "_gn.efl", [e for _, e in sub])
                bj = {}
                for k, e in sub:
                    bj.setdefault(max(joints[k], 0), []).append(e)
                if len(bj) > 1:
                    for jg, sj in sorted(bj.items()):
                        put(base + "_gn_j%d.efl" % jg, sj)
                gsets[base]["n"] = sorted(bj)
            for g in gs:
                sub = [(k, e) for k, e in kept if igroups[k] in (-1, g)]
                if not sub:
                    continue
                put(base + "_g%d.efl" % g, [e for _, e in sub])
                bj = {}
                for k, e in sub:
                    bj.setdefault(max(joints[k], 0), []).append(e)
                if len(bj) > 1:
                    for jg, sj in sorted(bj.items()):
                        put(base + "_g%d_j%d.efl" % (g, jg), sj)
                gsets[base][str(g)] = sorted(bj)
        rep["sets"][base] = dict(instances=len(s.instances), kept=len(els), skipped=why, joints=sorted(by_joint))
    res = []
    for r in cv.resources:
        if r not in res:
            res.append(r)
    cv.write(X.PREFIX + "demo" + B + demo + B + "fx.txt", ("".join("res %s %s\n" % r for r in res)).encode("latin1"))
    # Cine4 2026-11-25: read by lp1_demo.cpp (DemoGpuUnits) -> lp1_fx.cpp Lp1FxDemoUnits (Flake's Small / LP1 flake size)
    cv.write(X.PREFIX + "demo" + B + demo + B + "gpu.txt", "".join(gpu).encode("latin1"))
    # Room1 2026-12-24: the timeline's wind (sPlanetEffect.mForceVec, cm per tick; LP1 puts it on every effect unit): "frame x y z"
    sdl = D.Sdl9(D.Source(demo).get("event" + B + demo + B + demo, b"SDL\0"))
    wind, own = "", ""
    for i in range(sdl.n):
        if sdl.ttype(i) in (2, 3):
            own = sdl.cls(i)
        elif own == "sPlanetEffect" and sdl.ttype(i) not in (1, 5) and sdl.name(i) == "mForceVec":
            wind = "".join("%d %g %g %g\n" % ((k & 0xFFFFFF,) + tuple(v[:3])) for k, v in zip(sdl.keys(i), sdl.values(i)))
    if wind:
        cv.write(X.PREFIX + "demo" + B + demo + B + "wind.txt", wind.encode("latin1"))
    cv.write(X.PREFIX + "demo" + B + demo + B + "groups.json", json.dumps(groups, indent=1).encode("utf-8"))
    cv.write(X.PREFIX + "demo" + B + demo + B + "group_sets.json", json.dumps(gsets, indent=1).encode("utf-8"))
    cv.write(X.PREFIX + "demo" + B + demo + B + "fx_report.json", json.dumps(rep, indent=1).encode("utf-8"))
    kept = sum(1 for v in rep["sets"].values() if v["kept"])
    log("%s: %d / %d sets with elements (%d elements kept, %d skipped), %d missing, %d textures / anims" % (
        demo, kept, len(sets), sum(v["kept"] for v in rep["sets"].values()),
        sum(sum(v["skipped"].values()) for v in rep["sets"].values()), len(rep["missing"]), len(res)))
    return rep


def main(argv):
    if argv and argv[0] in ("-h", "--help"):
        print(__doc__); return 0
    lpc_out = None
    if "--out" in argv:       # a test copy (game\LP2x); without --out: game\LP2 (the lead, Chris's game closed)
        k = argv.index("--out")
        copy = argv[k + 1]
        argv = argv[:k] + argv[k + 2:]
        if os.path.isabs(copy):
            # Cine6 2026-11-26: the merge train's data folder (<copy>\nativePC\lpc-train-data, lpc layout); the set
            # lists (lp1_demo.py build's fx_sets.txt) are read from that copy's own nativePC\lpc
            lpc_out = os.path.abspath(copy)
            chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
            assert not lpc_out.lower().startswith(chris.lower()), "--out never into game\\LP2"
            copy = "LP2"   # unused for writing (game below only names the copy for messages)
        else:
            assert copy != "LP2" and copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z)"
    else:
        copy = "LP2"
    game = os.path.join(mtlib.ROOT, "game", copy, "nativePC")
    demos = argv or ["d22x06", "d22x00", "d22x01", "d22x02", "d70000", "d11x00"]
    bad = 0
    for d in demos:
        if convert_demo(d, game, lpc_out=lpc_out) is None and lpc_out:
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
