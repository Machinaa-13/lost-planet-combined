"""LP1 real-time cut-scenes (puppet demos, event\\dXXxXX) -> LP2 event schedulers played by LP2's own scheduler
(Cine, 2026-11-03). Python 3 stdlib only.

  python lp1_demo.py build [d22x01 ...]        convert (default: Mission 0's demos that exist), write lpc\\demo\\...
  python lp1_demo.py dump <name>               the LP1 timeline: objects, fields, keys
  python lp1_demo.py list                      LP1 demo archives found (game\\LP1ref, source-files\\LP1)

Why this route (notes\\lp1-missions.md "LP1 cut-scenes (Cine)"): an LP1 demo is an rScheduler timeline (SDL v9) and
LP2's real-time events are the same thing one version on (SDL v20, event_lp2\\...): sCamera viewport -> camera unit,
uMotionCamera (LP2: uEventMotionCamera) with an rCameraList (LCM v1, byte-identical layout in both games: copied as
is) and cut / frame tracks, uActorModel / uPlanetActorModel with mpModel / mpMotionList / mMotion.mMotionNo / mFrame
(motion root tracks carry WORLD positions), Trans (= LP2 "Draw", LP2's cUnit keeps LP1's names as aliases: Trans,
mTransMode, mTransView), PartsDisp[group], mpParent / mParentNo / mConstraint for attachments, uImagePlaneFilter for
the fades. So we convert the timeline offline and LP2's scheduler unit plays it (0x007E4D30, the call LP2's FSM
"Scheduler Set" makes); the DLL (src\\lp1\\lp1_demo.cpp) starts it, hands the camera over and back, shows the
subtitles and plays the soundtrack.

Inputs (read only): game\\LP1ref\\nativePC\\ZZPack2\\<name>.arc (Chris's LP1 copy), else source-files\\LP1\\*.arc
holding event\\<name>\\<name> (s223.arc has d22x01). LP2 template values: game\\LP2\\nativePC (scheduler hash).
Output (new files only): game\\LP2\\nativePC\\lpc\\demo\\<name>\\
  <name>.sdl          LP2 SDL v20 timeline          <name>.lcm   LP1 camera list (as is)
  <name>_<actor>.lmt  LP2 LMT v0x38 (lp1_lmt.py)    <name>.stq + <name>.sngw   soundtrack (LP1 Ogg, unchanged)
  demo.json           for the DLL: frames, preload list, subtitles (LP1 msg_eng_01), audio requests, cuts
and lpc\\demo\\model\\<model>.mod + lpc\\demo\\model\\<model>\\*.tex: LP1 models on their OWN LP1 skeleton (LP1 bone
ids and order kept, so LP1's motions and joint numbers (mParentNo, mConstraint) apply unchanged; Kin's mesh writer).

LP1 SDL v9: 'SDL\\0' u16 9, u16 records, u32 frames, u32 9, u32 string offset, records 0x18 from 0x14.
LP2 SDL v20: 'SDL\\0' u16 0x14, u16 records, u32 0xE51C20F4 (checked by the loader 0x00556BF0 against a value the
game holds), u32 frames, u32 0, u32 string offset, records from 0x18. Record: u32 kind (count << 16 | property type
<< 8 | track type), u32 owner (objects: move line; fields: object / group record), u32 name, u32 class id (fields:
array index), u32 key offset, u32 value offset. Track types: 1 root, 2 unit, 3 system, 5 group, 6 s32, 7 vec4,
8 f32, 9 bool, 0xA record index, 0xB resource (value = string offset of u32 class id + path; 0 = none). Keys:
u32 frame | interpolation << 24. The only change between versions in the records we keep: resource properties are
type 0x39 in LP1 and 0x80 in LP2; class ids are LP1 (MT19937) vs LP2 (CRC32) hashes of the same names.
"""
import collections, hashlib, json, math, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio
import mtlib, lp1_lmt, lp1_shade

B = "\\"
LP1REF = os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC")
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
GAME = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
OUT = os.path.join(GAME, "lpc", "demo")
REL = "lpc" + B + "demo" + B
STOP = os.path.join(mtlib.WORK, "STOP")
SDL_HASH = 0xE51C20F4
# Mission 0 in LP1's campaign flow (work\structure\lp1\mission_tables.csv): d22x06 -> d22x00 -> Mission00 (s223,
# puppet demo 9 = d22x01) -> d22x02 -> d70000 -> InterMission01 -> Mission01
# Mission 1 (Cine 2026-11-03): Mission01 -> d11x00 -> InterMission02 (no demo at its start but InterMission01)
MISSION0 = ["d22x06", "d22x00", "d22x01", "d22x02", "d70000", "d11x00"]
FPS = 30.0
# Cine9 2026-11-29 (Chris at 32:9, d22x06: "some artifacting in the back of the scene"): cuts whose LP1 set shows its
# edges beyond 16:9 (d22x06 cut 1: the snowfield ends in a flat box on the right; cut 3, the city view: a blank snow
# plane on the left, s221_B's coarse stretched mountain backs on the right; cut 4 is fine). demo.json "narrow_cuts":
# lp1_demo.cpp draws them 16:9 with black side bars on wider screens ([LP1Test] DemoAspect=1 = every cut). LP1 is 16:9.
NARROW_CUTS = {"d22x06": [1, 3]}
# Cine9 2026-12-02 (m01-CS07, d22x00's archive footage sepia / teal instead of LP1's grey): LP1 draws a picture plane
# (priority 10) AFTER its level correct (5) and before the colour-space / TV / HSV filters (32 / 40 / 50); LP2's
# filters keep the order they were created in by mPriority, and our LP1 grade is the area's uPlanetColorCorrectFilter
# (26000): at 10 the photos went through d22x00's red-crushing grade first and LP1's colour-space turn then made them
# teal. 26001 = right after our grade (lp1_demopost.cpp draws the colour-space / TV / HSV passes at Present, after
# everything). None = LP1's 10 (the old files). Changing a live unit's mPriority does not re-sort it.
PICTURE_PRIORITY = None if os.environ.get("LP1DEMO_PICTURE_PRIO", "26001") == "lp1" else int(os.environ.get("LP1DEMO_PICTURE_PRIO", "26001"))

# LP1 classes we keep and what LP2 calls them (fields keep their names: LP2's cUnit has LP1's as aliases)
CLASS_MAP = {"sCamera": "sCamera", "uMotionCamera": "uEventMotionCamera", "uActorModel": "uActorModel",
             "uPlanetActorModel": "uPlanetActorModel",
             "uModel": "uModel",     # Cine2 2026-11-07 (was uActorModel): LP2's uActorModel rewrites mPos / mQuat from its
                                     # motion every frame (0 without one), so the troopers' rifles lost their hand offset
                                     # (-11, -3, 9) / angle and props their placement; LP2 uModel keeps the timeline's
             "uImagePlaneFilter": "uImagePlaneFilter", "uInfiniteLight": "uInfiniteLight",
             "uHemiSphereLight": "uHemiSphereLight",
             "uFacial": "uFacial",
             "uScr": "uModel",       # (d11x00's s111_s needs its mPos offset too)
             "uTVNoiseFilter": "uTVNoiseFilter"}   # Cine2 2026-11-07: d22x00's archive footage noise (LP2: same fields)
# Cine2 2026-11-06: uFacial = faces / lip sync (LP2 has the class + FCA v2 / FCP v1 loaders); uScr = stage scenery a
# demo places itself (d11x00: s111_s behind Wayne)
# LP1 light groups (actor mLightGroup / light mGroup bits: 2 scenery, 4 squad, 8 Akrid, 16 humans, 64 eyes) move up
# 16 bits so the demo's lights light the demo's actors only (LP2's own groups below 0x10000 stay the stage's)
LIGHT_SHIFT = 20


def lp2_light_group(v):
    """Cine2 2026-11-07 (d70000: every body bright green): LP1 group 128 (the specular-only sp_Light, mAttr 8) shifted
    to bit 27 lit LP2 bodies a flat bright green even with every demo light removed: bit 27 of an LP2 model's light
    group isn't a plain group bit. LP1 bit 7 goes to bit 19 instead; bits 0..6 stay at 20..26."""
    v &= 0xFFFFFFFF
    return ((v & 0x7F) << LIGHT_SHIFT) | (((v >> 7) & 1) << (LIGHT_SHIFT - 1)) | (((v >> 8) << (LIGHT_SHIFT + 8)) & 0x7FFFFFFF)
# Cine9 2026-12-22 (m01-CS08, d22x06's white and pink sky): LP1 group 1 becomes bit 20, which s223's own red hemisphere light
# (1.1, 0.46, 0.24) uses, and LP2 adds a model's lights to the unlit sky dome: red-white over LP1's dark clouds. A sky dome a
# demo places (scr\...\*sky: d22x06, d22x02) gets no light group. LP1DEMO_SKY_UNLIT=0 = off.
SKY_UNLIT = os.environ.get("LP1DEMO_SKY_UNLIT", "1") == "1"
LIGHT_SCALE = 1.0                      # LP1 light colour -> LP2 (tuned in game, see notes)
LIGHT_ALPHA = 0.0                      # LP2 lights keep w = 0 (d000); LP1 has 1
# fields dropped per LP1 class (LP2 lacks them or they point at resources we don't convert yet)
DROP_FIELDS = {"sCamera": {"mMode", "mAttr", "mFogColor"},
               "uImagePlaneFilter": {"mPriority"},
               "uFacial": {"mpLipStream"},          # Cine2 2026-11-06: LP2's uFacial has no lip stream (LP1's are all None)
               "*": {"mpSetDataList", "mEffectEmitter", "mFreezeSet",
                     "mTransView"}}   # Cine2 2026-11-06: LP1's view mask (1 / 15) isn't LP2's mDrawView (256 = view 0): d11x00's s700 never drew
# fields LP2 needs that LP1 doesn't have: (name, kind, value) at frame 0 (LP2 d000's fade: view 256, blend 1, priority
# 30000 = drawn over everything)
EXTRA_FIELDS = {"uImagePlaneFilter": [("mDrawView", 0x00010606, struct.pack("<i", 256)),
                                      ("mPriority", 0x00010606, struct.pack("<i", 30000)),
                                      ("mBlendType", 0x00010A06, struct.pack("<i", 1))]}
DROP_GROUPS = {"mEffectEmitter"}
# Cine2 2026-11-06: scenery sets a demo places (scr\... models as actor models, on LP2 line 9 like d22x06's s221) keep
# only these fields; LP1's others (Move, Fix, mOrder, PartsDisp, mRenderMode, mLightMapScale, mZPrepassDist, ...) have
# no LP2 meaning and mTransMode (s700: 125 = 0x7D) is left at LP2's default. (s700's real blocker was its neutral
# cube map: one with a zero SH block draws nothing; lp1_demo_scenery.py uses the area's, as stage_mod does.) Tested in
# this form: d11x00 (s700), d22x01 (s223-00..02), d22x06 (s221 / s222, uModel path).
SCENERY_FIELDS = {"mpModel", "Trans", "mLightGroup", "mPos", "mAngle"}
KEEP_IK = True                   # Cine2 2026-11-07: LP1 IK goal tracks (VS legs) kept; False = the old motions
KEEP_ZERO_MOTION_SPEED = False   # Cine2 2026-11-07: True = the old behaviour (VS motions frozen), for before/after tests
# Room1 2026-12-22 (d70000's lantern lit nothing; Chris: "the other cutscene has no glow"): LP1's uPointLight -> LP2's (same
# field names; mStart = full light inside, mEnd = reach, cm). Only d70000 has any. LP1DEMO_POINT_LIGHT=0 = left out as before.
POINT_LIGHT = os.environ.get("LP1DEMO_POINT_LIGHT", "1") == "1"
if POINT_LIGHT:
    CLASS_MAP["uPointLight"] = "uPointLight"
POINT_LIGHT_K = float(os.environ.get("LP1DEMO_POINT_K", "1.0"))   # x the colour
# LP1 move lines -> LP2 (LP2's events: camera, actors, filters on 8; attached models on 9 so parents update first)
LINE_MAP = {9: 8, 15: 8, 16: 9, 17: 9, 18: 9, 29: 8, 30: 8, 31: 8}

# Cine2 2026-11-08: LP1's demo post filters and effects as LP2's own demo classes (LP2's event_lp2\dNNN timelines use
# the same ones: uDOFFilter / uBloomFilter keyed per cut, uPlanetEffectVFR with a keyed mpEffectList, uPlanetEffectEmitter
# with keyed mEmitFlag). LP1 keeps its bloom in uToneMapFilter (EnableBloom, BloomScale, mBloomThreshold / Offset / Color).
CLASS_MAP.update({"uDOFFilter": "uDOFFilter", "uToneMapFilter": "uBloomFilter",
                  "uEffectEdit": "uPlanetEffectVFR", "uEffectGenerator": "uPlanetEffectVFR"})
DROP_FIELDS.update({"uDOFFilter": {"mPass", "mPriority", "mTransMode"},
                    "uEffectEdit": {"mGroupNo", "mDirectionVec", "mDirectionFlag", "Sleep"},
                    "uEffectGenerator": {"mGroupNo", "mDirectionVec", "mDirectionFlag", "Sleep"}})
# Room1 2026-12-22 (Chris: "the other cutscene has no glow"; LP1's soft lamps and screens in Gale's cockpit, d11x00 f218's
# door): LP1 runs its depth-of-field blur mBlurCount times (1..5, keyed per cut); LP2's uDOFFilter blurs once whatever the
# count (door, d22x00 f5851: count 2 / 4 = no change). So mBlurSize = LP1's size x count, keyed as the count. Sharpness of
# the panel / face, LP1 39 / 10: ours 43 / 22 at size 0.4, 36 / 11 at 0.8..1.2, 34 / 8 at 2 (count 3); f6383 (count 2) LP1
# 4.7 / 3.6: ours 6.5 / 4.8 at 0.8, 5.3 / 4.1 at 1.6; d11x00 f218 (count 3) LP1 1.02: ours 2.4 at 0.4, 1.07 at 1.6. Hence x 2
# (LP1 720 lines, ours 900: checked at 900 only). LP1DEMO_DOF_COUNT=<factor>, 0 = LP1's size alone.
DOF_COUNT = float(os.environ.get("LP1DEMO_DOF_COUNT", "2"))
if DOF_COUNT:
    DROP_FIELDS["uDOFFilter"].add("mBlurCount")
# Cine2 2026-11-24 (audit #8): LP1's radial blur (d70000's wake-up, d22x00's charge, d22x01's Green Eye) as LP2's own
# uRadialBlurFilter (same field names). Not converted: LP1's uMotionBlurFilter (Chris has motion blur off by default,
# cut-scenes included: feel\blur.cpp) and uFeedbackBlurFilter (d22x01: mapped to LP2's class with LP2's view /
# pass / priority it drew nothing in the shots; left out until it can be checked).
CLASS_MAP.update({"uRadialBlurFilter": "uRadialBlurFilter"})
DROP_FIELDS.update({"uRadialBlurFilter": {"mPass", "mPriority", "mTransMode", "mDeltaTime", "mMode"}})
# LP2's own radial blurs (event_lp2 rt_a901, e310) all set mMode 3 and mColor (1, 1, 1, 1); LP1's records have
# neither and drew nothing in LP2 (mColor 0)
EXTRA_FIELDS["uRadialBlurFilter"] = [("mMode", 0x00010606, struct.pack("<i", 3)),
                                     ("mColor", 0x00011507, struct.pack("<4f", 1.0, 1.0, 1.0, 1.0))]
# Cine9 2026-12-02 (Chris: "Yes, like LP1": cut-scenes get LP1's demo motion blur, [Feel] MotionBlur=0 stays for
# gameplay): LP1's uMotionBlurFilter -> LP2's uEventMotionBlurFilter (LP2 events' own class; same camera / stretch blur
# fields: LP1 mSBLimit = LP2 mOBLimit, mSamplingLevel = mSampleLevel; LP1 mDisableCamera 0 in every M0/M1 demo =
# mCameraBlur 1). feel\blur.cpp lets it draw while an LP1 demo plays (lp1_demopost.cpp Lp1DemoBlurAllowed).
# LP1DEMO_MOTIONBLUR=0 = not converted (the old files).
if os.environ.get("LP1DEMO_MOTIONBLUR", "1") == "1":
    CLASS_MAP["uMotionBlurFilter"] = "uEventMotionBlurFilter"
    DROP_FIELDS["uMotionBlurFilter"] = {"mPass", "mPriority", "mTransMode", "mDisableCamera"}
    EXTRA_FIELDS["uMotionBlurFilter"] = [("mCameraBlur", 0x00010309, struct.pack("<B", 1))]
# Cine9 2026-12-02 (lead: port d22x01's volume-noise filter): LP1's uVolumeNoiseFilter (d22x01: green noise haze,
# mColor (0.24, 0.34, 0.30, 0.5 / 0.7), mTexScale 0.4, depth centre 0.5) -> LP2's own uVolumeNoiseFilter (same fields,
# it draws: 0x0046B650). LP1 draws it at priority 9, after its level correct (5): ours after our grade (the area's
# colour correct, 26000) and the picture planes (26001). mEaseCurve is a vec4 in LP1, an easecurve in LP2: left at
# LP2's default; LP1's stencil fields have no LP2 match. LP1DEMO_VOLNOISE=1 = converted.
# Tested 2026-12-02 (LP2r, d22x01 f560 paused, hideclass on / off): LP2's unit gets the texture and mColor but its
# draw changes no pixel (not traced; 0x0046B650 returns early when draw context +0x178 is null): off by default.
# Cine10 2026-12-03: drawn by our Present pass instead (lp1_demo_post.py vn lines, lp1_demopost.cpp): keep this off.
if os.environ.get("LP1DEMO_VOLNOISE", "0") == "1":
    CLASS_MAP["uVolumeNoiseFilter"] = "uVolumeNoiseFilter"
    DROP_FIELDS["uVolumeNoiseFilter"] = {"mPass", "mPriority", "mTransMode", "mStencilFunc", "mStencilRef", "mEaseCurve",
                                         "mDeltaTime"}
    EXTRA_FIELDS["uVolumeNoiseFilter"] = [("mPriority", 0x00010606, struct.pack("<i", 26002))]
# Cine9 2026-12-23 (m01-CS20; first try Room1 2026-12-22): LP1's cast shadow (uShadow, keyed per cut) -> LP2 events' own
# uEventLightSpaceShadow (d100's record: three copies, LODType 1 / 2 / 4 = the quality setting's). LP2's mLightDir points at the
# light, LP1's away from it. The file's mShadowType is not the unit's: the setter 0x0062AA30 turns 0 into cascade (0), 1 uniform (2),
# 2 and 3 spot (3), 4 ONE MAP (1). So 4 is not "off"; only Trans turns a shadow off. How dark: see shadow_ambient_fields.
# LP1DEMO_SHADOW="" = none.
SHADOW_DEMOS = {x for x in os.environ.get("LP1DEMO_SHADOW", "d11x00,d22x00,d22x01,d22x02,d22x06,d70000").split(",") if x}
SHADOW_LODS = (1, 2, 4)
SHADOW_BACK = 4000.0             # mBackforwardViewDistance (cm, casters this far toward the light): LP1's own default (0x0061DAD0)
# A set that casts (LP1: only d11x00's room, in three cuts) gets one more copy that only casts (caster_set). The cast bit on the
# visible set is no use: LP2 has no caster shader for it, and it stops taking shadows (people behind the table show through:
# Room1's first try). Both games' shadow passes leave out faces the light sees from behind, so the ceiling lets the light in and only
# beams and pipes cast.
SHADOW_CASTER = os.environ.get("LP1DEMO_SHADOW_CASTER", "1") == "1"
CASTER_MODE = int(os.environ.get("LP1DEMO_CASTER_MODE", "0x08"), 0)
SHADOW_LIGHTS = ("uInfiniteLight", "uPointLight", "uSpotLight")
# LP2 has no receive shader for a jointless model whose world matrix is not exactly identity (uBaseModel::vfunc_18 0x0053EB70 picks
# another vertex function, the look-up 0x00670A40 returns 0, the draw is dropped): the set takes no shadow, and what a claw or a
# foot hides below the floor shows through it as a dark patch. LP1 moves sets by a few cm in some cuts (d22x00's s222 0 / -4 / -10 ...):
# those get a copy of the set with the pose in its vertices. LP1DEMO_BAKE_POSE=0 = before.
BAKE_POSE = os.environ.get("LP1DEMO_BAKE_POSE", "1") == "1"
# Where LP1's shadow reaches on a set: (1) not on faces turned from the light (receiver: discard at dot(N, -mInfiniteLightDir) < 0);
# (2) with file mShadowType 1 (the unit's 2, uniform, 0x00622520) only inside a box across the light, mShadowViewSize to each side of
# the CAMERA'S TARGET. LP2's shadow has neither: d11x00 f913's walls got sharp slanted bars LP1 has none of (box 1.45 x 4 m around the
# table). So in a cut with a shadow a set is two copies: the triangles the shadow reaches, which receive, and the others, which don't. People keep LP2's own rule (their lights
# are too strong on dark sides: LP1's rule was further off on 10 of 10 frames). LP1DEMO_SHADOW_FACES=0 = one copy, all receive.
SHADOW_FACES = os.environ.get("LP1DEMO_SHADOW_FACES", "1") == "1"
if SHADOW_DEMOS:
    CLASS_MAP["uShadow"] = "uEventLightSpaceShadow"


def shadow_keys(s, i, src, default):
    """a uShadow field as (frames, values); the default when LP1 doesn't key it"""
    v, k = s.field(i, src)
    return ([f for f in k if f < s.frames], [x for x, f in zip(v, k) if f < s.frames]) if v else ([0], [default])


def shadow_field(s, i, src, default):
    """a uShadow field with LP1's in-between flags on its keys"""""
    k, v = shadow_keys(s, i, src, default)
    j = next((x for x in s.children(i) if s.name(x) == src), None)
    fl = {x & 0xFFFFFF: x & 0xFF000000 for x in s.keys(j)} if j is not None else {}
    return [f | fl.get(f, 0) for f in k], v


def shadow_on(s, i):
    """(frames, 0 / 1): LP1 draws this shadow (Trans; every mShadowType draws)"""
    k, v = shadow_keys(s, i, "Trans", 1)
    return k, [int(bool(x)) for x in v]


def shadow_fields(s, i):
    """uEventLightSpaceShadow's fields from LP1's uShadow record i, as (name, kind, values[, keys]) tuples."""
    def put(dst, typ, fmt, k, v, f=lambda v: (v,)):
        return (dst, (len(k) << 16) | typ, b"".join(struct.pack(fmt, *f(x)) for x in v), struct.pack("<%dI" % len(k), *k))
    keyed = lambda src, dst, typ, fmt, default, f=lambda v: (v,): put(dst, typ, fmt, *shadow_field(s, i, src, default), f)
    one = lambda n, typ, fmt, *v: (n, 0x10000 | typ, struct.pack(fmt, *v))
    return [one("Move", 0x309, "<B", 1), put("Trans", 0x309, "<B", *shadow_on(s, i)), one("mDrawView", 0x606, "<i", 15),
            one("mShadowGroup", 0x606, "<i", 0), one("mShadowMapType", 0x606, "<i", 0), one("mMapSize", 0x606, "<i", 2048),
            keyed("mShadowViewDistance", "mShadowViewDistance", 0xC08, "<f", 8192.0),
            keyed("mShadowDepthBias", "mShadowDepthBias", 0xC08, "<f", 10.0),
            # LP1 keys 12 in d70000, but only its random-filter receivers read it (64 of 256; mPCF is 0 / 1 in all six scenes).
            # LP2 always does: the laptop's shadow (f4545) came loose from the laptop
            one("mShadowSlopeDepthBias", 0xC08, "<f", 0.0),
            keyed("mAlphaThreshold", "mAlphaThreshold", 0xC08, "<f", 0.125),
            keyed("mBackforwardViewDistance", "mBackforwardViewDistance", 0xC08, "<f", SHADOW_BACK),
            one("mForceHiZ", 0x309, "<B", 1), one("mVSMBlurType", 0x606, "<i", 0), one("mDispersion", 0xC08, "<f", 1.0),
            one("mVarianceEpsilon", 0xC08, "<f", 0.0001), one("mPmaxPower", 0xC08, "<f", 4.0),
            one("mPCFType", 0x606, "<i", 1), keyed("mBorderGradation", "mBorderGradation", 0xC08, "<f", 0.5),
            keyed("mInfiniteLightDir", "mLightDir", 0x1407, "<4f", (0.0, -1.0, 0.0, 0.0), lambda v: (-v[0], -v[1], -v[2], 0.0)),
            one("mTargetLightEnable", 0x309, "<B", 0), one("mCascadeEnable", 0x309, "<B", 1),
            one("mSmoothCascade", 0x309, "<B", 0), one("mAdjustNearPlane", 0x309, "<B", 0),
            one("mNearPlaneDistance", 0xC08, "<f", 16.0), one("mLSMMaxReduction", 0xC08, "<f", 0.0),
            ("LODType", 0x10606, [struct.pack("<i", x) for x in SHADOW_LODS])]


def shadow_light_mask(s, i):
    """uLight mLightMask (float2, (1, 0) when absent) of the demo's lights: the share of a light LP2 takes away in cast shadow = LP1's alpha."""
    k, v = shadow_field(s, i, "mShadowColor", (0.0, 0.0, 0.0, 0.5))
    return ("mLightMask", (len(k) << 16) | 0x2207, b"".join(struct.pack("<4f", x[3], 0, 0, 0) for x in v), struct.pack("<%dI" % len(k), *k))


def shadow_ambient_fields(s, i):
    """The demo's uAmbientLight. LP1 draws its receivers a second time and blends mShadowColor over the finished picture by its
    alpha (shader10 XfMaterialShadowReceiver), so everything on the surface keeps 1 - alpha. LP2 takes the shadow light by light:
    light map / vertex light = lerp(l, min(l, mColor), shadow x mLightMapAtten), cube x (1 - shadow x mEnvMapAtten), a light
    x (1 - shadow x its mLightMask): alpha in all three. Not shaded in LP2: the hemisphere light (SH)."""
    k, v = shadow_field(s, i, "mShadowColor", (0.0, 0.0, 0.0, 0.5))
    kb, n = struct.pack("<%dI" % len(k), *k), len(k) << 16
    one = lambda nm, typ, fmt, *x: (nm, 0x10000 | typ, struct.pack(fmt, *x), struct.pack("<I", 0))
    return [one("Move", 0x309, "<B", 1), one("Trans", 0x309, "<B", 1), one("mDrawView", 0x606, "<i", 15),
            one("mGroup", 0x606, "<i", -1), one("mPriority", 0x606, "<i", 1),   # 1: above the stage's own unit
            one("mBalance", 0xC08, "<f", 0.0),
            ("mColor", n | 0x1407, b"".join(struct.pack("<4f", *x[:3], 0.0) for x in v), kb),
            ("mLightMapAtten", n | 0xC08, b"".join(struct.pack("<f", x[3]) for x in v), kb),
            ("mEnvMapAtten", n | 0xC08, b"".join(struct.pack("<f", x[3]) for x in v), kb)]


SPLIT_FX_JOINTS = os.environ.get("LP1FX_SPLIT_JOINTS", "1") == "1"   # Cine2 2026-11-24 (0 = the 11-24 majority joint)
# Cine3 2026-11-24: the instance group per set key (records) and per group key (actor emitters); 0 = Cine2's one group
# per record (its last mGroupNo), emitters all instances
KEY_GROUPS = os.environ.get("LP1FX_KEY_GROUPS", "1") == "1"
SPLIT_JNT_RECORDS = os.environ.get("LP1FX_SPLIT_JNT_RECORDS", "1") == "1"   # Cine3 2026-11-24: records with mJntNo too
# End10 2026-12-22 (m01-CS06, d22x02 f2277): the cockpit's mEffectEmitters (no mJointNo) sit on joint 0 of omc017 as
# d22x00's uEffectEdit records on that model do (instance joint -1 -> the record's joint, default 0, LP1 0x00509210);
# ours wrote no mParentNo (-1 = the unit's own origin), and the screen text / veil (d22x02_vs00r2) landed off the screen.
# Actors listed here get mParentNo 0 on their jointless emitters. Only the cockpit so far: other jointless emitters
# (humans, VSs: joint 0 = the hips, not the feet) are not checked against LP1. "" = the old behaviour.
EMITTER_JOINT0 = [x for x in os.environ.get("LP1DEMO_EMITTER_JOINT0", "omc017_cockpit").lower().split(",") if x]
TRANS_SETS = os.environ.get("LP1FX_TRANS_SETS", "0") == "1"   # Cine3 2026-11-24: 1 = an effect record's set is off while its Trans is 0 (test: LP2 already hides a Trans-0 effect unit, d22x01 f843 eye glow; it keeps simulating it)
KEEP_FIELDS = {"uEffectEdit": {"mpSetDataList"}, "uEffectGenerator": {"mpSetDataList"}}   # despite DROP_FIELDS["*"]
KEEP_ONLY = {"uToneMapFilter": {"Move", "Trans", "Fix", "mBloomThreshold", "mBloomOffset", "mBloomColor"}}
RENAME = {("uMotionBlurFilter", "mSBLimit"): "mOBLimit", ("uMotionBlurFilter", "mSamplingLevel"): "mSampleLevel",   # Cine9 2026-12-02
          ("uToneMapFilter", "mBloomThreshold"): "mBloomThrethold", ("uToneMapFilter", "mBloomOffset"): "mBloomDispersion",
          ("uEffectEdit", "mpSetDataList"): "mpEffectList", ("uEffectEdit", "mpModel"): "mpParent",
          ("uEffectEdit", "mJntNo"): "mParentNo", ("uEffectEdit", "mOffsetVec"): "mOfs",
          ("uEffectGenerator", "mpSetDataList"): "mpEffectList", ("uEffectGenerator", "mpModel"): "mpParent",
          ("uEffectGenerator", "mJntNo"): "mParentNo", ("uEffectGenerator", "mOffsetVec"): "mOfs",
          ("emitter", "mpSetDataList"): "mpEffectList", ("emitter", "mJointNo"): "mParentNo", ("emitter", "mJointOfs"): "mOfs"}
EFFECT_CLASSES = {"uEffectEdit", "uEffectGenerator"}
# an actor's mEffectEmitter group -> its own uPlanetEffectEmitter record (parent = the actor): these fields
EMITTER_FIELDS = {"mEmitFlag", "mpSetDataList", "mControlFlag", "mJointNo", "mJointOfs", "mDir", "mLoopFrame", "mEndType"}
# Doors1 2026-12-24 (d22x06: the crater under the VS walked off with its foot): an actor emitter's mPosType 0 (LP1's default) starts
# its effect once at the joint's place in the WORLD (0x00612230: no parent), 1 = on the joint. LP2's emitter has the same choice as
# mParentConstType (0x00724740): 0 = on the parent (its default: all of ours), 2 = startEffect at the world place. LP2 adds mOfs
# twice there (calcParentMatrix 0x007261B0 and again after it), so it is halved. Comma list of demos, "" = off, "*" = all; only
# d22x06 is checked (d22x01_09_h and d11x00_06_h, two breaths, were tuned on their joints).
EMIT_WORLD = [x for x in os.environ.get("LP1DEMO_EMIT_WORLD", "d22x06").split(",") if x]
# LP1 bloom -> LP2: colour = LP1 colour x BloomScale (EnableBloom 0: none); LP1's threshold is on the tone-mapped
# picture, LP2's on the exposed HDR one: threshold = LP1 x BLOOM_T_SCALE + BLOOM_T_ADD (tuned on d11x00 against LP1)
BLOOM_T_SCALE, BLOOM_T_ADD, BLOOM_GAIN = 1.0, 0.5, 1.0 / 3   # door tests: d11x00 f1633 (colour 1.8 -> 0.6), d70000 f3164 (+0.2 blew Wayne out white; +0.5 = LP1)
# Fog 2026-11-24 (glows too faint, faces must not wash out): LP1's bright pass is soft, b = h / (h + mBloomOffset) per
# channel (XfFilter ps 0x488c8; offset 8..25 per demo, threshold 0), x mBloomColor x BloomScale: about h x colour x
# scale / offset for everything below the offset. LP2's (Lp2Shader PS_BloomExtraction) is a hard knee: c x (max - thr)
# / max. BLOOM_OFFSET_GAIN > 0: LP2 colour = LP1 colour x scale x BLOOM_OFFSET_GAIN / offset and threshold = LP1 x
# BLOOM_T_SCALE + BLOOM_OFFSET_T (a linear response like LP1's low end); 0 = Cine2's 11-08 rule above.
# Cine9 2026-12-22: every cut-scene motion has loop frame 0, but LP1's timeline sets the motion frame and stops at the
# end: read live at d22x01 f468, ak10 49 / 50, hm04 145 / 146, hmc0 329 / 330. LP2 plays loop 0 as a loop: our actors
# jumped back to frame 0 of an ended motion (ak10 stood 15 m off, its breath cloud with it). -1 = hold.
# Checked in d22x01 only, so only there (the other five have loop frame 0 everywhere too); comma list, "" = off, "*" = all.
HOLD_END = [x for x in os.environ.get("LP1DEMO_HOLD_END", "d22x01").split(",") if x]
# Cine9 2026-12-22 (m01-CS28): records whose effect flies along the OWNER JOINT's +Z, not along mDir. The Green Eye's breath
# (motion kind 7, path header +0x5C axis 4, +0x5F "use the owner's matrix" 1, instance joint 50): LP1's live particles at
# d22x01 f468 fly along (-0.053, 0.079, 0.994) = joint 50's Z axis; with mDir our unit turned to (0.19, -0.06, 0.98) and the
# cloud sank through the road, so LP1's white haze was missing. No mDir = our unit keeps the joint's axes. "" = off.
# breath4 (group 2, same path flags, joint 0): with mDir its haze blew over the road at f562, where LP1's road is clear.
# Room1 2026-12-23: d22x02 e03 / e04 = the cockpit's lamps, keys and dials (d22x02_181_v) at f2232-2488. LP1 0x00509210: a unit
# with a model gives its instances the JOINT's matrix, mDir only counts without a model; ours turned the whole set off the panel.
JOINT_DIR_RECORDS = set(filter(None, os.environ.get("LP1DEMO_JOINT_DIR", "d22x01:G_eye_breath2,d22x01:G_eye_breath3,"
                                                    "d22x01:G_eye_breath4,d22x02:e03,d22x02:e04").split(",")))
# Cine9 2026-12-22 (m01-CS28, d22x01 white road at f363 / f560): BLOOM_GAIN 1/3 was tuned on d11x00. LP1's bright pass here is
# b = h / (h + 20) x 2 x 1.2: 0.114 at h = 1, 0.22 at h = 2; ours, (h - 0.5) x 0.8, adds 0.4 and 1.2. 0.08 (colour 0.19)
# gives 0.10 / 0.29. Per demo, checked on d22x01 and d22x06 (f265 snow 222 -> 176, LP1 171). LP1DEMO_BLOOM_GAIN="" = 1/3 everywhere.
BLOOM_GAIN_DEMO = {k: float(v) for k, v in (e.split(":") for e in
                   os.environ.get("LP1DEMO_BLOOM_GAIN", "d22x01:0.08").split(",") if e)}
# Cine9 2026-12-22 (later): d22x06 is on Room1's rule below too, with LP1's plain exposure (lp1_demo_grade EXPOSURE_LP1).
# Its HOT_BLOOM 0.9/1.0 is Room1's value for d70000's lantern, FITTED by eye, not an LP1 number (sky f656 / f786 closer to LP1, f128 / f526 a bit further).
BLOOM_ENABLE_KEYS = os.environ.get("LP1DEMO_BLOOM_KEYS", "1") == "1"   # Cine9 2026-12-22: "0" = EnableBloom only at the colour's own keys
BLOOM_OFFSET_GAIN, BLOOM_OFFSET_T = [float(x) for x in os.environ.get("LP1DEMO_BLOOM", "0.85,0").split(",")]
# Room1 2026-12-22: this is the rule now ("0,0.5" = the old one), with LP1's own threshold, colour, scale and offset per key.
# Swept live on LP2's filter (door, paused): d11x00 f1736 / f1221 match LP1 at colour 0.20 = 0.85 x 1.5 x 1.2 / 8 (wall 80 / 84,
# coat 66 / 68, Luka 137 / 140), the cave f1040 at 0.10-0.13. Demos in BLOOM_GAIN_DEMO keep their own gain and threshold.
# Room1 2026-12-22 (d70000's lantern: LP1 has an orange-red halo and orange glass): LP2's bloom source is clipped at white, LP1's
# lamps carry their real over-bright values into the bloom. So these demos get a second uBloomFilter that takes only what is
# (nearly) clipped: demo: (threshold, gain). Off while LP1 keys a threshold of its own (d70000's snow). LP1DEMO_HOT_BLOOM="" = none.
# Room1 2026-12-23: d22x00 is out. It stood in for the cockpit tubes' missing light; with LP1's own tube brightness (lp1_demo_fx
# SET_BRIGHT 0.5) it made them a third too wide. f5851 tube LP1 (150, 137, 7), with it (194, 170, 13), without (154, 143, 9).
# Room1 2026-12-24: off in d70000 where LP1's own star and bloom run (lp1_demo_post BLOOM_SPANS): on top of them it burnt the lantern out
# (f1000 glass (255, 254, 227), LP1 (247, 237, 138), without (255, 252, 165)). Still on after f2033, where ours has no LP1 bloom: without it the
# glass is pale yellow (f2308 (149, 152, 124)), LP1's orange (185, 150, 100), with it (212, 181, 140).
HOT_BLOOM_OFF = {"d70000": ((0, 2033), (5056, 5116))}
HOT_BLOOM = {k: tuple(float(x) for x in v.split("/")) for k, v in
             (e.split(":") for e in os.environ.get("LP1DEMO_HOT_BLOOM", "d70000:0.9/1.0,d11x00:0.9/1.0,d22x06:0.9/1.0").split(",") if e)}
DEMO_FX = True                   # False = no effect records (the old behaviour)
DEMO_LIGHT_DIR_SIGN = 1          # Cine2 2026-11-08: LP1 uInfiniteLight mDir as is (-1 = the old negation)
# Cine11 2026-12-04 (Green Eye glossy silver in d22x01 / d22x02, LP1 matte olive): LP1 lights by mAttr (Lumen12, LP1
# 0x0044D590): bit 2 = projected into the object's SH at full colour, DIFFUSE ONLY; bit 8 = per-pixel, diffuse x
# mDiffuseFactor, SPECULAR the full colour. LP2's light: diffuse = colour x b, specular = colour x (2 - b), b = mBalance
# + 1 (mDiffuseFactor setter stores v - 1). Copied as is, every attr-2 demo light (all of them but sp_Light /
# eye_sp_Light) gave the full colour as specular too: d22x01's ak_front_Light (1.4, 1.6, 2.0) put a blue-white sheen
# on the Green Eye that LP1 has none of (its group 8 has no attr-8 light), and sp_Light's specular came out x (2 - d).
# Now: attr 8 -> colour x (1 + d) / 2, mDiffuseFactor 2d / (1 + d); attr 2 only -> colour / 2, mDiffuseFactor 2
# (diffuse unchanged in both, specular as LP1). LP1DEMO_LIGHT_ATTR=0 = copied as is (the old files).
LIGHT_ATTR = os.environ.get("LP1DEMO_LIGHT_ATTR", "1") == "1"
# End11 2026-12-22 (d22x00 f6451: the Akrid and Wayne at about half LP1's brightness since 12-04): in LP2's cut-scenes
# mBalance does nothing (door, paused d22x00 f6451 and d22x01 f712: every line-8 uInfiniteLight's +0x2C set to -1 and to
# 1, picture unchanged to the pixel; the colour alone lights them). So the attr-2 'colour / 2 + mDiffuseFactor 2' above
# only halved the diffuse. Attr 2 now keeps LP1's full colour (= LP1's SH diffuse); mDiffuseFactor 2 stays (no specular
# if a balance-aware path ever draws them). The Green Eye's matte look is AK_CUBE's (f712: 59.6 -> 62.2 mean).
# LP1DEMO_ATTR2_K=0.5 = Cine11's halving.
ATTR2_K = float(os.environ.get("LP1DEMO_ATTR2_K", "1.0"))
# (Room1's fitted halves of the people's lights by cut, 2026-12-22 .. 12-23, are gone: the cause was LP2's shadow leaving out the
# soft light, now the DLL's [LP1Test] DemoShadowSoft; rendering.md "LP1's cast shadows in the cut-scenes".)
# End12 2026-12-22 (d22x06 f421, the opening: ours near black where LP1 shows the VS squad half faded in): LP1 blends its
# black image-plane fades on the displayed picture, LP2 draws the plane into the scene before the tone curve, so a
# fade at alpha a leaves (1 - a)^2.2 of the picture instead of 1 - a (measured d22x06 410-445: ours / full = 0.04, 0.21,
# 0.45, 0.82 at LP1 visibility 0.31, 0.51, 0.71, 0.91; 0.51^2.2 = 0.23). Black planes (colour 0) get alpha
# 1 - (1 - a)^(1 / FADE_GAMMA), their interpolated stretches resampled every FADE_STEP frames so the ramp keeps LP1's
# shape. LP1DEMO_FADE_GAMMA=0 = LP1's alpha as is.
FADE_GAMMA = float(os.environ.get("LP1DEMO_FADE_GAMMA", "2.2"))
FADE_STEP = 3
# End13 2026-12-22 (Eyes1, m01-CS03: d22x00's green Akrid blood pools, wall bullet marks, debris and haze missing): they
# are uEffectEdit records in a sub-scheduler, event\d22x00\d22x00_efc (uSchedulerEdit effect_sdl, same 8199 frames,
# Frame 0 = runs with the demo), which was dropped. Its records are merged into the demo's own (Sdl9.merge); the
# only one in Missions 0 / 1. LP1DEMO_SUB_SCHED=0 = dropped as before.
SUB_SCHEDULERS = os.environ.get("LP1DEMO_SUB_SCHED", "1") == "1"
# Cine11 2026-12-04: LP1's Akrid materials reflect sShader's XfEnvCube (d22x01 / d22x02 uEnvMap: the scene, re-rendered
# at every cut around the camera target): a dull fog-grey sheen. Without a _CM slot LP2 bound its area cube and the
# demo Green Eye came out chrome (sharp bright reflections; with the sheen words zeroed it is a matte dark brown). Demo
# Akrid models (model\ak\...) get one uniform cube (lp1_vs08.env_cube_tex) in the scene's grey: r,g,b 0..255, scale.
# 144,148,152 = about twice our raw d22x01 background (70, 73, 75 at f712): GE regions vs LP1 d22x01 f712 head
# (35, 40, 42) / (44, 51, 49), f843 (39, 51, 48) / (43, 53, 45), d22x02 f341 (17, 26, 31) / (21, 32, 34); the scene
# cube changes per cut in LP1, one colour can't follow it. LP1DEMO_AK_CUBE=0 = none (LP2's area cube).
_akc = os.environ.get("LP1DEMO_AK_CUBE", "144,148,152,1.0")
AK_CUBE = tuple(int(v) for v in _akc.split(",")[:3]) + (float(_akc.split(",")[3]),) if _akc != "0" else None
# Doors1 2026-12-24 (d22x00 199-202 s, d22x06 17 s: the VS armour shone like wet foil, LP1's is matt): the same for the VS bodies
# and arms (model\vs\..., model\wp\wp4x). It was LP2's area cube, a bright room with hard edges, crumpled by the normal map, not
# the lights: with the reflection off the foil is gone and the plates are far darker than LP1's. {demo: r,g,b,scale}, fitted on
# LP1's pictures: d22x00 has no uEnvMap, LP1 reflects a bright neutral cube (7 plates of f5960 / f6045: 0.4 .. 1.9 white, middle
# 1.2, as in play: lp1_vs08.py); d22x06 re-renders its dusk (about 0.05). These demos draw their own copies of the
# models (<model>_<demo>.mod, the textures shared). d22x02 is close to LP1 as it is: not listed, its files stay. LP1DEMO_VS_CUBE= = off.
VS_CUBE = {e.split(":")[0]: tuple(int(v) for v in e.split(":")[1].split(",")[:3]) + (float(e.split(":")[1].split(",")[3]),)
           for e in os.environ.get("LP1DEMO_VS_CUBE", "d22x00:255,255,255,1.0;d22x06:16,16,16,1.0").split(";") if e}


def model_key(demo, path):
    """The name of a demo model's file: the model's own, or <model>_<demo> for a VS with this demo's cube (VS_CUBE)."""
    n = path.split(B)[-1]
    return n + "_" + demo if demo in VS_CUBE and path.lower().startswith(("model\\vs\\", "model\\wp\\wp4")) else n

# Room1 2026-12-22 (Chris, d11x00: "a little too blue"; m01-CS11 / CS27): LP1 keys a set's mLightMapScale (gXfLightMapScale
# of the whole model: x the material's own) per cut: d11x00's cave s111_s (0.56, 0.46, 0.31) and (0.68, 0.58, 0.44), the
# briefing room s700 0.70..1.2. LP2's uModel has no such field, so ours drew the cave about twice too bright and too red
# (which a fitted blue grade then covered). One copy of the set
# per scale now (<set>_lm<n>.mod in the demo's folder: the same model with its materials' fLightMapScale, words 20..22,
# multiplied), each shown in the cuts of its scale. Scales within LM_SCALE_TOL are one copy. LP1DEMO_LM_SCALE=0 = before.
LM_SCALE = os.environ.get("LP1DEMO_LM_SCALE", "1") == "1"
LM_SCALE_TOL = 0.03
# Cine9 2026-12-22 (m01-CS08, d22x06's town flat and grey): the stage converter bakes s221 / s222 without LP1's occlusion maps
# (_OM: x0.5 on the town's walls, x1 on the roofs) and at a601's x1.2 instead of LP1's scale (1.0; the gate 1.5). These
# demos get their own copies of the sets, baked by LP1's formula (demo_lightmaps); the stages keep theirs.
# LP1DEMO_SCENERY_LM= (empty) = off.
# "demo:set" = only that scenery (Cine14 2026-12-24, m01-CS09: d22x02's snow outside was too white under LP1's bloom; inside no visible change).
SCENERY_LM = set(filter(None, os.environ.get("LP1DEMO_SCENERY_LM", "d22x06,d22x02:s221").split(",")))
SCENERY_LM_UNIT = float(os.environ.get("LP1DEMO_SCENERY_LM_UNIT", "1.0"))
# Room1 2026-12-23 (d22x00 f3119, the hall's ceiling lamps without LP1's star glows): the stage bake is 8-bit and clips LP1's
# light at 1 (x 1.2). s222's lamp material 64 (Light222) has gXfLightMapScale 10: its light peaks at 13.1, all others of the
# hall at 1.8. LP1's star filter takes what is above the demo's mStarThreshold (4.0), so these demos keep LP1's own light for
# materials that peak above it. {demo: peak}; LP1DEMO_HOT_LM= (empty) = off.
HOT_LM = {x.split("=")[0]: float(x.split("=")[1]) for x in os.environ.get("LP1DEMO_HOT_LM", "d22x00=4.0").split(",") if x}
# d70000's sky dome (0.84 / 0.37 / 0.41): LP1's bloom lifts it back to a bright blue; ours has no such bloom yet, so scaled
# it was dark grey (f3394, f3578). Left at 1 until the bloom is LP1's.
LM_SCALE_SKIP = set(filter(None, os.environ.get("LP1DEMO_LM_SCALE_SKIP", "s131_8").split(",")))

_ids1 = None
_core = None


def lp1_names():
    global _ids1
    if _ids1 is None:
        import csv
        _ids1 = {}
        for r in csv.DictReader(open(os.path.join(HERE, "lp1_type_ids.csv"), encoding="utf-8")):
            _ids1[int(r["lp1_id"], 16)] = r["cls"]
    return _ids1


# ------------------------------------------------------------------ inputs
def demo_arcs(name):
    """Archives that hold event\\<name>\\<name>, best first."""
    out = []
    for sub in ("ZZPack2", "ZZPack1"):
        p = os.path.join(LP1REF, sub, name + ".arc")
        if os.path.exists(p):
            out.append(p)
    if os.path.isdir(SRC1):
        for f in sorted(os.listdir(SRC1)):
            if f.endswith(".arc") and f[:-4] in (name, "s223") and os.path.join(SRC1, f) not in out:
                out.append(os.path.join(SRC1, f))
    return out


class Source:
    """The LP1 archive a demo lives in (all its resources by name)."""
    def __init__(self, name):
        self.name, self.arc, self.path = name, None, None
        key = ("event" + B + name + B + name).lower()
        for p in demo_arcs(name):
            a = mtlib.Arc(p)
            if any(e.name.lower() == key for e in a.entries):
                self.arc, self.path = a, p
                break
        if self.arc is None:
            raise FileNotFoundError("no LP1 archive with event\\%s\\%s (looked in game\\LP1ref\\nativePC\\ZZPack1/2 and "
                                    "source-files\\LP1)" % (name, name))
        self.by = {}
        for e in self.arc.entries:
            self.by.setdefault(e.name.lower(), []).append(e)

    def find_texture(self, base, full=None):
        """A texture by its full LP1 name in LP1's core archives (weapons keep theirs in core), else by file name anywhere
        in this archive or core. Room1 2026-12-23: full first. By file name alone the gun wp01 got wp41's lamp
        (model\\wp\\wp41\\wplight_*) in d22x00 / d22x06, whose archive holds wp41, and its own from core in the others:
        two versions of one shared output, the last build won."""
        global _core
        t = mtlib.lp1_type_id("rTexture")
        if full:
            self.find_texture("")   # loads _core
            for a in _core:
                for e in a.entries:
                    if e.type == t and e.name.lower() == full.lower():
                        return e.data
        for e in self.arc.entries:
            if e.type == t and e.name.split(B)[-1].lower() == base.lower():
                return e.data
        if _core is None:
            _core = []
            for p in (os.path.join(SRC1, "core.arc"), os.path.join(LP1REF, "ZZPack2", "core.arc")):
                if os.path.exists(p):
                    _core.append(mtlib.Arc(p))
                    break
        for a in _core:
            for e in a.entries:
                if e.type == t and e.name.split(B)[-1].lower() == base.lower():
                    return e.data
        return None

    def get(self, path, magic=None, typ=None):
        for e in self.by.get(path.lower(), []):
            if (magic is None or e.data[:len(magic)] == magic) and (typ is None or e.type == typ):
                return e.data
        return None


# ------------------------------------------------------------------ SDL v9 reader
class Sdl9:
    def __init__(self, d):
        if d[:4] != b"SDL\0" or struct.unpack_from("<H", d, 4)[0] != 9:
            raise ValueError("not an LP1 SDL v9")
        self.d = d
        self.n = struct.unpack_from("<H", d, 6)[0]
        self.frames, self.r10, self.o_str = struct.unpack_from("<III", d, 8)
        self.frame_flags = self.frames >> 24          # d22x02: 0x01000EC1 = 3777 frames + a flag byte
        self.frames &= 0xFFFFFF
        self.recs = [list(struct.unpack_from("<6I", d, 0x14 + 0x18 * i)) for i in range(self.n)]
        self.strs = d[self.o_str:]
        self.names1 = lp1_names()

    def s(self, off):
        return self.strs[off:self.strs.index(b"\0", off)].decode("latin1")

    def name(self, i):
        return self.s(self.recs[i][2])

    def cls(self, i):
        return self.names1.get(self.recs[i][3], "%08X" % self.recs[i][3])

    def ttype(self, i):
        return self.recs[i][0] & 0xFF

    def count(self, i):
        return self.recs[i][0] >> 16

    def keys(self, i):
        r = self.recs[i]
        return [struct.unpack_from("<I", self.d, r[4] + 4 * k)[0] for k in range(self.count(i))] if r[4] else []

    VSIZE = {6: 4, 7: 16, 8: 4, 9: 1, 0xA: 4, 0xB: 4}

    def values_raw(self, i):
        r = self.recs[i]
        return self.d[r[5]:r[5] + self.VSIZE.get(self.ttype(i), 4) * self.count(i)] if r[5] else b""

    def values(self, i):
        t, n, raw = self.ttype(i), self.count(i), self.values_raw(i)
        if t == 7:
            return [struct.unpack_from("<4f", raw, 16 * k) for k in range(n)]
        if t == 8:
            return [struct.unpack_from("<f", raw, 4 * k)[0] for k in range(n)]
        if t == 9:
            return list(raw[:n])
        if t == 0xB:
            out = []
            for k in range(n):
                o = struct.unpack_from("<I", raw, 4 * k)[0]
                out.append(None if o == 0 else (self.names1.get(struct.unpack_from("<I", self.strs, o)[0], "?"),
                                                self.s(o + 4)))
            return out
        return [struct.unpack_from("<i", raw, 4 * k)[0] for k in range(n)]

    def children(self, i):
        return [j for j in range(self.n) if self.recs[j][1] == i and self.ttype(j) not in (1, 2, 3) and j != i]

    def objects(self):
        return [i for i in range(self.n) if self.ttype(i) in (2, 3)]

    def merge(self, sub):
        """End13 2026-12-22: append a sub-scheduler's records (uSchedulerEdit mpScheduler, same frame count) as if they
        were this SDL's: data and strings appended, field owners / record indices renumbered, resource string offsets
        moved, its root left out. Returns the number of records added."""
        base, n0 = len(self.d), self.n
        ds = base - self.o_str + sub.o_str              # sub string offset -> offset in self.strs
        keep = [k for k in range(sub.n) if sub.ttype(k) != 1]
        idx = {k: n0 + m for m, k in enumerate(keep)}
        extra = bytearray()
        recs = []
        for k in keep:
            r = list(sub.recs[k])
            t = sub.ttype(k)
            if t not in (2, 3):
                r[1] = idx.get(r[1], 0)
            r[2] += ds
            if r[4]:
                r[4] += base
            if r[5]:
                if t in (0xA, 0xB):
                    vv = list(struct.unpack_from("<%dI" % sub.count(k), sub.d, r[5]))
                    vv = [(v + ds if v else 0) if t == 0xB else idx.get(v, 0) for v in vv]
                    r[5] = base + len(sub.d) + len(extra)
                    extra += struct.pack("<%dI" % len(vv), *vv)
                else:
                    r[5] += base
            recs.append(r)
        self.d = self.d + sub.d + bytes(extra)
        self.strs = self.d[self.o_str:]
        self.recs += recs
        self.n = len(self.recs)
        return len(recs)

    def field(self, obj, name, idx=None):
        """(values, frames) of a field (searched one group level deep)."""
        for j in self.children(obj):
            if self.ttype(j) == 5:
                for k in self.children(j):
                    if self.name(k) == name and (idx is None or self.recs[k][3] == idx):
                        return self.values(k), [x & 0xFFFFFF for x in self.keys(k)]
            elif self.name(j) == name and (idx is None or self.recs[j][3] == idx):
                return self.values(j), [x & 0xFFFFFF for x in self.keys(j)]
        return None, None


def dump(name):
    src = Source(name)
    s = Sdl9(src.get("event" + B + name + B + name, b"SDL\0"))
    print("%s (%s): %d records, %d frames" % (name, os.path.basename(src.path), s.n, s.frames))
    for i in range(s.n):
        t = s.ttype(i)
        if t in (2, 3):
            print("%4d [%s] %s : %s (line %d)" % (i, "obj" if t == 2 else "sys", s.name(i), s.cls(i), s.recs[i][1]))
        elif t == 5:
            print("%4d   group %s" % (i, s.name(i)))
        elif t != 1:
            ks = s.keys(i)
            vs = s.values(i)
            kv = " ".join("%d%s=%s" % (k & 0xFFFFFF, "~" if k >> 24 else "", v) for k, v in zip(ks, vs))
            print("%4d     .%s%s %s" % (i, s.name(i), "[%d]" % s.recs[i][3] if s.recs[i][3] else "", kv[:200]))


# ------------------------------------------------------------------ SDL v20 writer
class Sdl20Writer:
    def __init__(self, frames):
        self.frames = frames
        self.recs = []          # [kind, owner, nameOff, cls, keys(bytes), vals(bytes)]
        self.pool = bytearray()
        self.strs = {}
        self.res_refs = {}      # string offset -> (cls, path) for the preload list

    def string(self, b):
        if b not in self.strs:
            self.strs[b] = len(self.pool)
            self.pool += b + b"\0"
        return self.strs[b]

    def add(self, kind, owner, name, cls=0, keys=b"", vals=b""):
        self.recs.append([kind, owner, self.string(name.encode("latin1")), cls, keys, vals])
        return len(self.recs) - 1

    def res(self, cls_name, path):
        o = self.string(struct.pack("<I", mtlib.type_id(cls_name)) + path.encode("latin1"))
        return o

    def save(self):
        # the "Root" string must not sit at offset 0 of a resource (0 = no resource): names first, Root first
        n = len(self.recs)
        start = 0x18 + 0x18 * n
        data = bytearray()
        out_recs = []
        for kind, owner, nm, cls, keys, vals in self.recs:
            ko = vo = 0
            if keys or vals:
                ko = start + len(data)
                data += keys
                data += b"\0" * (-(start + len(data)) % 16)
                vo = start + len(data)
                data += vals
            out_recs.append(struct.pack("<6I", kind, owner, nm, cls, ko, vo))
        o_str = start + len(data)
        hdr = b"SDL\0" + struct.pack("<HHIIII", 0x14, n, SDL_HASH, self.frames, 0, o_str)
        return hdr + b"".join(out_recs) + bytes(data) + bytes(self.pool)


# ------------------------------------------------------------------ models on LP1's own skeleton
LOD_NEAR, LOD_FAR = 200000, 400000   # MOD +0x70 / +0x74 (cm)
VERTEX_LIMIT = 60000      # LP2 MOD indices are u16 (lp1_char.build_model asserts 0xFFFF per vertex run)


DROP_FAR_LOD = True      # GreenEye 2026-11-24: False = the old behaviour (LP1's near and far LOD sets both drawn)


def far_lod_meshes(d, skin):
    """GreenEye 2026-11-24: LP1 mesh +5 = LOD mask (0x01 near, 0xFE far, 0xFF both; notes\\engine\\rendering.md).
    LP1 draws one set by distance; LP2 can't switch, so both sets were drawn on top of each other (ak10, ak09, vs04,
    vs46: coarse far surfaces poking through the near ones). The far meshes of a mesh group that has a near mesh
    are dropped; a group drawn only in the far set keeps it."""
    if not DROP_FAR_LOD:
        return set()
    o_mesh = skin.m.o_mesh
    mask = [d[o_mesh + 0x34 * mi + 5] for mi in range(len(skin.meshes))]
    near = {me["group"] for mi, me in enumerate(skin.meshes) if mask[mi] & 1}
    return {mi for mi, me in enumerate(skin.meshes) if not mask[mi] & 1 and me["group"] in near}


FLAT_NM_FILL, FLAT_NM = True, "lpc_flat_NM"   # Fog 2026-11-24: see convert_model
FLAT_MM_FILL = os.environ.get("LP1DEMO_FLAT_MM", "1") == "1"   # Room1 2026-12-22: see convert_model


# End9 2026-12-10 (m01-CS06): LP1 draws "glow id" materials (word 0 bit 0x4000: omc017's cockpit screens, materials 4 /
# 5) self-lit; LP2 lit them with the scene (SH ambient ~1.3 in d22x00) and our post (exposure x2, a flat white bloom,
# colour correction) turned the green screen pale cyan. LP2's own self-lit route is the _TM glow (word 1 bit 0x40 +
# a _TM in word 8: diffuse += TM.g x words 20..22, times the base map): these materials get a white _TM, a black _MM (no
# env reflection), the base map darkened (a "_GL" copy x GLOW_BM) and glow colour GLOW_RGB, so the glow carries the
# colour whatever the cut's lighting. Fit at d22x00 f6382 against LP1 (screen (75, 241, 175) effects off). The glow
# needs the env term kept (word 19): LP2 has no shader for glow + env 0 and skips the draw. LP1DEMO_GLOW_ID=0 = before.
GLOW_ID = os.environ.get("LP1DEMO_GLOW_ID", "1") == "1"
GLOW_BM = float(os.environ.get("LP1DEMO_GLOW_BM", "0.15"))
GLOW_RGB = tuple(float(x) for x in os.environ.get("LP1DEMO_GLOW_RGB", "6.3,8.0,4.4").split(","))
GLOW_TM, GLOW_MM = "lpc_white_TM", "lpc_black_MM"
# GLOW_RGB is a fit for omc017's green, so the rule is per model (comma list). hm04 (hm04-02_BM) has a material of the
# same kind (no normal map, word 0 0x4000): not checked, not on by default.
GLOW_MODELS = [x for x in os.environ.get("LP1DEMO_GLOW_MODELS", "omc017").lower().split(",") if x]


# Room1 2026-12-22 (d70000's lantern: LP1's glass is white-hot with a red halo): LP1 keys an actor's mLightMapScale too, a
# factor on its materials' glow (_TM, word 1 bit 0x40; words 20..22). omc006: 1.6 to f2262, 1.2 to f2702, 2.2 after; one
# value here (LP2 has no such field on an actor). LP1DEMO_PROP_GLOW="" = 1.
PROP_GLOW = {k: float(v) for k, v in (e.split(":") for e in os.environ.get("LP1DEMO_PROP_GLOW", "omc006:1.4").split(",") if e)}


def scaled_glow(mod, k):
    """A converted model with its _TM glow colours x k (see PROP_GLOW)"""
    mod = bytearray(mod)
    hdr = struct.unpack_from("<HHHHIIIIIIIIIIIII", mod, 4)
    for m in range(hdr[2]):
        o = hdr[12] + 64 * hdr[8] + 0xA0 * m
        if struct.unpack_from("<I", mod, o + 4)[0] & 0x40:
            struct.pack_into("<3f", mod, o + 80, *[c * k for c in struct.unpack_from("<3f", mod, o + 80)])
    return bytes(mod)


def glow_id_materials(mod, rel_dir, out_dir, files):
    """Give a converted model's glow-id materials (LP2 word 0 bit 0x4000, opaque 0x43) LP2's _TM glow (see GLOW_ID).
    Appends the new texture names to the model, writes the textures into files."""
    import lp1_char, stage_mod
    mod = bytearray(mod)
    hdr = list(struct.unpack_from("<HHHHIIIIIIIIIIIII", mod, 4))
    nmat, ntex, o_tex = hdr[2], hdr[8], hdr[12]
    names = [mod[o_tex + 64 * i:o_tex + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(ntex)]
    o_mat = o_tex + 64 * ntex
    glow = [k for k in range(nmat) if struct.unpack_from("<I", mod, o_mat + 0xA0 * k)[0] & 0x40FF == 0x4043]
    if not glow:
        return bytes(mod)
    new = []

    def index(name):
        full = rel_dir + B + name
        if full in names:
            return names.index(full) + 1
        if full not in new:
            new.append(full)
        return ntex + new.index(full) + 1
    white = stage_mod.tex_solid(25, 1, struct.pack("<HHI", 0xFFFF, 0xFFFF, 0))
    words = {}
    for k in glow:
        w = list(struct.unpack_from("<40I", mod, o_mat + 0xA0 * k))
        if not w[3] or w[3] > ntex or not w[4] or w[4] > ntex or names[w[4] - 1].split(B)[-1] != FLAT_NM:
            continue   # only LP1 materials without a normal map (FLAT_NM_FILL): ak10 / VS bodies share the 0x4000 bits
        bm = names[w[3] - 1].split(B)[-1]
        src = files.get(os.path.join(out_dir, bm + ".tex"))
        if src is None:
            continue
        files[os.path.join(out_dir, bm + "_GL.tex")] = lp1_char.bake_colour_scale(src, (GLOW_BM,) * 3)
        files[os.path.join(out_dir, GLOW_TM + ".tex")] = white
        files[os.path.join(out_dir, GLOW_MM + ".tex")] = stage_mod.black_mask_tex()
        w[3], w[5], w[8] = index(bm + "_GL"), index(GLOW_MM), index(GLOW_TM)
        w[1] |= 0x40
        words[k] = w
    if not words:
        return bytes(mod)
    ins = o_tex + 64 * ntex
    mod[ins:ins] = b"".join(n.encode("latin1") + b"\0" * (64 - len(n)) for n in new)
    hdr[8] = ntex + len(new)
    for i in (13, 14, 15):        # o_mesh, o_vb, o_ib move with the inserted names
        hdr[i] += 64 * len(new)
    struct.pack_into("<HHHHIIIIIIIIIIIII", mod, 4, *hdr)
    o_mat += 64 * len(new)
    for k, w in words.items():
        struct.pack_into("<40I", mod, o_mat + 0xA0 * k, *w)
        struct.pack_into("<3f", mod, o_mat + 0xA0 * k + 80, *GLOW_RGB)
    return bytes(mod)


# Hair1 2026-12-22 (Gale without hair in d22x00 / d22x01 / d22x02): LP2 draws nothing for a see-through material
# whose mask map is DXT5 (format 23), whatever its alpha; opaque ones draw. hm84 (his fringe) is the one cut-scene model
# with that pair. Such masks become BC1 like every other mask (lp1_tex.mask_to_bc1; colours unchanged).
# LP1DEMO_CLEAR_MASK_BC1=0 = before.
CLEAR_MASK_BC1 = os.environ.get("LP1DEMO_CLEAR_MASK_BC1", "1") == "1"


def convert_model(src, path, out_dir, rel_dir):
    """LP1 skinned MOD -> LP2 MOD(s) on the model's own LP1 skeleton + its textures.
    Returns ([model bytes, ...] (more than one when LP1's model has more vertices than one LP2 model can index:
    ak10), {texture file: bytes}, report)."""
    import lp1_char, lp1_tex, stage_mod
    d = src.get(path, b"MOD\0")
    if d is None:
        raise KeyError("model %s not in %s" % (path, os.path.basename(src.path)))
    skin = lp1_char.Lp1Skin(d)
    # palettes: LP1 keeps 32 slots per palette and some vertices use slots past the count with tiny weights (hm90
    # mesh 23: slot 28 of 25, weight 2/255): the unused slots are 0 = the root
    skin.pals = [list(pl) + [0] * (32 - len(pl)) for pl in skin.pals]
    # Fog 2026-11-24 (d22x00 / d22x02 cockpit monitors dark): opaque LP1 materials without a normal map get LP2's
    # normal-map bit (0x4000, below) but nothing in slot 1, so LP2 lit them black: omc017's green screens (materials 4 /
    # 5, omc017_BM-02 / -03). They get a flat normal map (LP1 lights them with the vertex normals). FLAT_NM_FILL = False
    # = the old behaviour.
    if FLAT_NM_FILL:
        need = [i for i, w in enumerate(skin.mats) if (w[0] & 0xFF) == 0x43 and w[6] and not w[7]]
        if need:
            skin.m.textures = list(skin.m.textures) + [path.rsplit(B, 1)[0] + B + FLAT_NM]
            for i in need:
                skin.mats[i][7] = len(skin.m.textures)
    # Room1 2026-12-22 (d11x00: the briefing room's stools omc700 white-cyan): an opaque LP1 material with neither normal /
    # mask feature (bits 0x81: no 0x4000, no 0x400) has no reflection in LP1; LP2 binds a white mask to the empty slot and
    # mirrors the area's cube at full strength. A black mask = LP1's. LP1DEMO_FLAT_MM=0 = before.
    if FLAT_MM_FILL:
        need = [w for w in skin.mats if (w[0] & 0xFF) == 0x43 and w[6] and not w[8] and not w[1] & 0x4400]
        if need:
            skin.m.textures = list(skin.m.textures) + [path.rsplit(B, 1)[0] + B + GLOW_MM]
            for w in need:
                w[8] = len(skin.m.textures)
    # vertex buffer segments: mesh +0x14 = byte offset of the mesh's vertices in the vertex buffer (the face rigs
    # hm90 / hm94 split theirs; bodies have 0 everywhere); indices and vertexStart count from there. lp1_geo /
    # lp1_char read every mesh from the buffer start (fine for the bodies they convert).
    geo = skin.m
    for mi, me in enumerate(skin.meshes):
        off = struct.unpack_from("<I", d, geo.o_mesh + 0x34 * mi + 0x14)[0] // 32
        # GreenEye 2026-11-24: + mesh +0x24 = the vertex base of models over 65,536 vertices (ak10: 65458 from mesh
        # 58 on, as lp1_ak10_model.py); without it those meshes took other meshes' vertices (shards over the Green Eye)
        off += struct.unpack_from("<I", d, geo.o_mesh + 0x34 * mi + 0x24)[0]
        me["seg"] = off
        me["vstart"] += off
    plain_tris = geo.triangles

    def triangles(me):
        return [tuple(k + me.get("seg", 0) for k in t) for t in plain_tris(me)]
    geo.triangles = triangles
    # 8-weight vertices (joints +8..+15, weights +16..+23) sit in meshes of either layout in the cut-scene face rigs
    # (hm90); per vertex: the 4-weight sum isn't 255 but the 8-weight one is
    vb = skin.m.o_vb
    for me in skin.meshes:
        for k in range(me["vstart"], me["vstart"] + me["vcount"]):
            o = vb + 32 * k
            if sum(d[o + 12:o + 16]) != 255 and sum(d[o + 16:o + 24]) == 255:
                skin.w8[k] = True
            elif k in skin.w8 and sum(d[o + 12:o + 16]) == 255:
                del skin.w8[k]
    # bones in ID order with the gaps filled (identity bones under the root), so a joint's index is its ID: LP1's
    # timelines name joints by number (mParentNo, mConstraint.mParentJntNo / mJntNo, effect mJointNo) and whether LP2
    # reads those as IDs or indices, both then agree. (LP1 lists bones in its own order: hmc0's ID 10, the head, is
    # index 46.) Parents still come first (checked on every Mission 0 demo model).
    byid = {bid: i for i, bid in enumerate(skin.ids)}
    ident = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    root = skin.ids[0]
    top = max(skin.ids)
    order = list(range(top + 1)) if top < 128 else sorted(skin.ids)
    if any(skin.par[byid[b]] != 255 and skin.ids[skin.par[byid[b]]] > b for b in skin.ids):
        order = list(skin.ids)               # an ID order that would put a child first: keep LP1's
    # LP1 material words +4 low byte = skinning (0x83 = 4 weights, 0x84 = 8, 0x81 / 0x82 = 1 / 2: ak10); we write
    # 4-weight vertices for all (Kin's lp2_material maps 0x84 only), so every skinned material says 4
    for m in skin.mats:
        if (m[1] & 0x3F) in (0x01, 0x02) and (m[1] & 0x80):
            m[1] = (m[1] & ~0x3F) | 0x03
    ref = collections.OrderedDict()
    for bid in order:
        if bid not in byid:
            ref[bid] = dict(parent=root, local=list(ident), mirror=None, world=list(skin.wmat[0]))
            continue
        i = byid[bid]
        par = skin.par[i]
        mir = skin.binfo[i][2]
        ref[bid] = dict(parent=None if par == 255 else skin.ids[par], local=skin.loc[i],
                        mirror=None if mir == 255 else skin.ids[mir], world=skin.wmat[i])
    vcache = {}
    # Cine2 2026-11-08 (faces dark in every cut-scene): most face-rig vertices (hm90: 2553 of 3822, hm91: 1953 of
    # 2524) carry no tangent in LP1 (ff ff ff); build_model then wrote one fixed direction (c8 c8 c8) for them, and
    # LP2's normal-mapped skin shading with that broken tangent frame left the faces dark. Tangents from the
    # triangles' UVs instead (bodies keep LP1's own).
    tan_acc = collections.defaultdict(lambda: [0.0, 0.0, 0.0])
    for mi, me in enumerate(skin.meshes):
        for tri in skin.m.triangles(me):
            va, vb, vc = (skin.vertex(x, me["pal"]) for x in tri)
            if all(v["t"][:3] != b"\xff\xff\xff" for v in (va, vb, vc)):
                continue
            e1 = [vb["p"][i] - va["p"][i] for i in range(3)]
            e2 = [vc["p"][i] - va["p"][i] for i in range(3)]
            du1, dv1 = vb["uv"][0] - va["uv"][0], vb["uv"][1] - va["uv"][1]
            du2, dv2 = vc["uv"][0] - va["uv"][0], vc["uv"][1] - va["uv"][1]
            r = du1 * dv2 - du2 * dv1
            if abs(r) < 1e-12:
                continue
            t = [(e1[i] * dv2 - e2[i] * dv1) / r for i in range(3)]
            for x in tri:
                acc = tan_acc[x]
                for i in range(3):
                    acc[i] += t[i]

    def own_tangent(v, k):
        t = tan_acc.get(k)
        if not t:
            return
        n = [(b - 127) / 127.0 for b in v["n"][:3]]
        d = sum(a * b for a, b in zip(t, n))
        t = [t[i] - n[i] * d for i in range(3)]          # Gram-Schmidt: perpendicular to the normal
        ln = math.sqrt(sum(a * a for a in t))
        if ln < 1e-9:
            return
        v["t"] = bytes(max(0, min(254, int(round(a / ln * 127 + 127)))) for a in t) + b"\xff"

    def vert(mi, k):
        if (mi, k) not in vcache:
            v = skin.vertex(k, skin.meshes[mi]["pal"])
            if v["t"][:3] == b"\xff\xff\xff":
                own_tangent(v, k)   # Cine2 2026-11-08
            acc = collections.defaultdict(float)
            for b, w in v["bones"]:
                acc[skin.ids[b]] += w / 255.0
            tot = sum(acc.values()) or 1.0
            v["w"] = sorted(((bid, w / tot) for bid, w in acc.items()), key=lambda x: -x[1])[:4]
            vcache[(mi, k)] = v
        return vcache[(mi, k)]
    drop = lp1_char.overlay_meshes(skin) | far_lod_meshes(d, skin)
    chunks, cur, cnt = [], [], 0
    for mi, me in enumerate(skin.meshes):
        if mi in drop:
            continue
        tr = [(mi, t) for t in skin.m.triangles(me)]
        nv = len({k for _, t in tr for k in t})
        if cur and cnt + nv > VERTEX_LIMIT:
            chunks.append(cur)
            cur, cnt = [], 0
        cur += tr
        cnt += nv
    if cur:
        chunks.append(cur)
    mods, texs_used, verts = [], set(), 0
    for tris in chunks:
        mod, rep = lp1_char.build_model(skin, ref, tris, vert, rel_dir + B, tangents=True, all_bones=True,
                                         shade="cutscene")
        mod = bytearray(mod)
        struct.pack_into("<II", mod, 0x70, LOD_NEAR, LOD_FAR)   # cut-scene shots are wide: ak10 at 40-60 m vanished
        # Cine2 2026-11-07 (the troopers' wp01 rifles were invisible, only their shadows showed): every vertex here
        # carries tangents (build_model tangents=True), but an opaque material whose LP1 original had no normal map
        # got feature bits without 0x4000 (normal map) / 0x400 (spec mask); LP2 then draws it in the shadow pass only.
        # Opaque materials get both bits, as the converted VS arms (wp41) already had and draw fine.
        ntex, otex = struct.unpack_from("<II", mod, 0x1C)[0], struct.unpack_from("<I", mod, 0x2C)[0]
        omat = otex + 64 * ntex
        for k in range(struct.unpack_from("<H", mod, 0x0A)[0]):
            fl, bits = struct.unpack_from("<II", mod, omat + 0xA0 * k)
            if fl & 0xFF == 0x43:
                struct.pack_into("<I", mod, omat + 0xA0 * k + 4, bits | 0x4400)
        # Cine11 2026-12-04: test switch LP1DEMO_MATPATCH="ak10:17=1.0,19=0;hm00:..." (material float words per model)
        for ent in filter(None, os.environ.get("LP1DEMO_MATPATCH", "").split(";")):
            mn, ops = ent.split(":", 1)
            if path.split(B)[-1].lower() == mn.lower():
                for k in range(struct.unpack_from("<H", mod, 0x0A)[0]):
                    for op in ops.split(","):
                        wk, wv = op.split("=")
                        struct.pack_into("<f", mod, omat + 0xA0 * k + 4 * int(wk), float(wv))
        mod = bytes(mod)
        probs = lp1_char.check(mod)
        if probs:
            print("    CHECK", path, probs[:3])
        mods.append(mod)
        texs_used |= set(rep["textures"])
        verts += rep["vertices"]
    files = {}
    model_dir = path.rsplit(B, 1)[0]
    t_tex1 = mtlib.lp1_type_id("rTexture")
    # Hair1 2026-12-22: the textures of see-through materials (word 0 low byte 0x03 / 0x83), see CLEAR_MASK_BC1
    clear_masks = {skin.m.textures[t - 1].split(B)[-1].lower() for w in skin.mats if (w[0] & 0xFF) in (0x03, 0x83)
                   for t in w[6:15] if t}
    for t in sorted(texs_used):
        base = t.split(B)[-1]
        if base == FLAT_NM:   # Fog 2026-11-24: ours, see FLAT_NM_FILL
            files[os.path.join(out_dir, base + ".tex")] = stage_mod.flat_normal_tex()
            continue
        if base == GLOW_MM:   # Room1 2026-12-22: ours, see FLAT_MM_FILL
            files[os.path.join(out_dir, base + ".tex")] = stage_mod.black_mask_tex()
            continue
        tsrc = src.get(model_dir + B + base, typ=t_tex1) or src.find_texture(base, model_dir + B + base)
        if tsrc is None:
            print("    texture %s missing (not in %s)" % (base, os.path.basename(src.path)))
            continue
        tex, tinfo = lp1_tex.convert(tsrc, base)
        if "_NM" in base.upper() and (tsrc[0x14:0x18] != b"DXT5" or (tsrc[6] >> 4) != 3):
            tex = stage_mod.flat_normal_tex()          # Kin: LP1 DXT1 "normal maps" are placeholders
        elif "_BM" in base.upper() and tinfo.get("lp2_format") == lp1_tex.FMT_DXT1_LINEAR:
            t2 = bytearray(tex)
            struct.pack_into("<I", t2, 0x10, lp1_tex.FMT_DXT1_COLOUR)
            tex = bytes(t2)
        elif tinfo.get("scale_lost"):
            tex = lp1_char.bake_colour_scale(tex, tinfo["scale"][:3])
        if CLEAR_MASK_BC1 and "_MM" in base.upper() and base.lower() in clear_masks:   # Hair1 2026-12-22
            tex = lp1_tex.mask_to_bc1(tex)
        files[os.path.join(out_dir, base + ".tex")] = tex
    if path.split(B)[-1].lower() in PROP_GLOW:   # Room1 2026-12-22
        mods = [scaled_glow(m, PROP_GLOW[path.split(B)[-1].lower()]) for m in mods]
    if GLOW_ID and path.split(B)[-1].lower() in GLOW_MODELS:   # End9 2026-12-10 (see GLOW_ID)
        mods = [glow_id_materials(m, rel_dir, out_dir, files) for m in mods]
    if AK_CUBE and path.lower().startswith("model" + B + "ak"):   # Cine11 2026-12-04 (see AK_CUBE)
        import lp1_vs08
        cube_rel = rel_dir + B + "ak_env_CM"
        mods = [lp1_vs08.add_env_cube(m, cube_rel) for m in mods]
        files[os.path.join(out_dir, "ak_env_CM.tex")] = lp1_vs08.env_cube_tex(*AK_CUBE)
    if model_key(src.name, path) != path.split(B)[-1]:   # Doors1 2026-12-24 (see VS_CUBE)
        import lp1_vs08
        cube = "env_%s_CM" % src.name
        mods = [lp1_vs08.add_env_cube(m, rel_dir + B + cube) for m in mods]
        files[os.path.join(out_dir, cube + ".tex")] = lp1_vs08.env_cube_tex(*VS_CUBE[src.name])
    return mods, files, dict(bone_ids=list(ref), vertices=verts, parts=len(mods))


# ------------------------------------------------------------------ messages (LP1 msg_eng_01 = cut-scene lines)
def cutscene_line(no):
    import lp1_mission
    lst = lp1_mission.msg_file(1)
    if not 0 <= no < len(lst):
        return None
    text = ""
    for c in lst[no]:
        if isinstance(c, str):
            text += c
        elif c[0] in (3, 5):
            text += "\n"
    return text.strip()


# ------------------------------------------------------------------ the demo
def lp2_mod_textures(d):
    """Texture paths of an LP2 MOD v0xC5 (count +0x1C, table +0x2C, char[64] each)."""
    if d[:4] != b"MOD\0":
        return []
    n, o = struct.unpack_from("<I", d, 0x1C)[0], struct.unpack_from("<I", d, 0x2C)[0]
    return [d[o + 64 * i:o + 64 * i + 64].split(b"\0")[0].decode("latin1") for i in range(n)]


# Room1 2026-12-23 (m01-CS33, d22x00 f1386: the NEVEC door's white "36" and yellow labels solid black): LP1 blends a material
# with render flag 0x100 (its XfMaterialStandard has no discard). The stage converter turns it into LP2's alpha test (0x103):
# right on the stage's own scenery, but as a demo's uModel LP2 draws it black. A demo gets its own copy of such a set with
# LP2's blend flag (0x83, LP1's other low bits kept). LP1DEMO_BLEND_MARKS=0 = before.
BLEND_MARKS = os.environ.get("LP1DEMO_BLEND_MARKS", "1") == "1"


def blended_marks(moddata):
    """an LP2 scenery MOD with its alpha-test materials (word 0 bit 0x100) blended instead; None = it has none"""
    import lp1_mod
    m = lp1_mod.Lp2Model(moddata)
    hit = [w for w in m.materials if w[0] & 0x100]
    for w in hit:
        w[0] = (w[0] & ~0x1C0) | 0x80
    return m.encode() if hit else None


def caster_set(mod):
    """Cine9 2026-12-23 (SHADOW_CASTER): an LP2 scenery MOD as a model that only casts: one joint, one opaque mesh without
    textures, as our demo props (layout 0x14D40019, material 0x80000043). Two things that look right don't cast in an LP2 event:
    a jointless uModel (no caster shader: 0x00670A40 returns 0 and 0x0048BFD0 drops the draw without a word) and LP2's shadow-mesh
    material 0x80000007 (cMaterial::vfunc_06 0x00542A30 refuses run-time flags 0x14 in the caster pass)."""
    import lp1_char, lp1_mod
    m = lp1_mod.Lp2Model(mod)
    pts, nrm, idx = [], [], []
    for me in m.meshes:
        if me["order"]:                                    # sky / blended surfaces
            continue
        o, base = me["voff"] + me["vstart"] * me["stride"], len(pts)
        for k in range(me["vcount"]):
            pts.append(struct.unpack_from("<3f", m.vb, o + k * me["stride"]))
            nrm.append(m.vb[o + k * me["stride"] + 12:o + k * me["stride"] + 15])
        idx += [x - me["vstart"] + base for x in m.indices[me["istart"]:me["istart"] + me["icount"]]]
    assert 0 < len(pts) <= 0xFFFF
    mn, mx = ([f(p[a] for p in pts) for a in range(3)] for f in (min, max))
    size = max(b - a for a, b in zip(mn, mx))
    vb = b"".join(struct.pack("<3hh", *(int(round((p[a] - mn[a]) / size * 32767)) for a in range(3)), 32767)
                  + n + b"\x7f\xfe\x7f\x7f\xff" + bytes(12) for p, n in zip(pts, nrm))
    ident = [1.0 if i % 5 == 0 else 0.0 for i in range(16)]
    deq = [size, 0, 0, 0, 0, size, 0, 0, 0, 0, size, 0, *mn, 1]
    far = max(math.dist(p, (0, 0, 0)) for p in pts)
    bones = struct.pack("<BBBBff3f", 0, 255, 0, 0, far, 0.0, 0.0, 0.0, 0.0) + struct.pack("<16f", *ident) \
        + struct.pack("<16f", *deq) + b"\0" + b"\xff" * 255
    mesh = dict(mask=0xFFFF, vcount=len(pts), packed=0xFF << 24, b8=0x21, order=0, stride=28, prim=3, vstart=0, voff=0,
                vfmt=lp1_char.VF_SKIN4, istart=0, icount=len(idx), ibase=0, nbox=1, batch=0, imin=0, imax=len(pts) - 1, ptr=0)
    o_group = 0x80 + len(bones)
    o_mesh = o_group + 32 + 0xA0
    o_vb = o_mesh + 0x30 + 4 + 0x90
    c = [(a + b) / 2 for a, b in zip(mn, mx)]
    ball = struct.pack("<4f", *c, max(math.dist(p, c) for p in pts))
    out = b"MOD\0" + struct.pack("<HHHHIIIIIIIIIIIII", 0xC5, 1, 1, 1, len(pts), len(idx), len(idx) // 3, len(vb), 0, 1, 0x80, o_group,
                                 o_group + 32, o_mesh, o_vb, o_vb + len(vb), 0)
    out += ball + struct.pack("<8f", *mn, 0.0, *mx, 0.0) + struct.pack("<4I", 200000, 400000, 0, 0) + bones
    out += struct.pack("<4I", 0, 0, 0, 0) + ball
    mat = lp1_char.lp2_material([0x80000007, 0x83] + [0] * 38, {})
    mat[0] = 0x80000043                                    # opaque, as our demo props
    out += struct.pack("<40I", *mat)
    out += lp1_char._MESH.pack(*[mesh[k] for k in lp1_char.MESH_FIELDS]) + struct.pack("<I", 1) + lp1_char.bounds_box(pts, 0)
    assert len(out) == o_vb
    return out + vb + struct.pack("<%dH" % len(idx), *idx)


def posed_set(mod, pose):
    """Cine9 2026-12-23 (BAKE_POSE): an LP2 scenery MOD with a pose (x, y, z, turn about y) in its vertices"""
    import lp1_char, lp1_mod
    m = lp1_mod.Lp2Model(mod)
    c, sn = math.cos(pose[3]), math.sin(pose[3])
    mv = lambda p: (p[0] * c + p[2] * sn + pose[0], p[1] + pose[1], p[2] * c - p[0] * sn + pose[2])
    vb, done = bytearray(m.vb), set()
    for me in m.meshes:
        for k in range(me["vcount"]):
            o = me["voff"] + (me["vstart"] + k) * me["stride"]
            if o not in done:
                done.add(o)
                struct.pack_into("<3f", vb, o, *mv(struct.unpack_from("<3f", vb, o)))
    m.vb, box, n = bytes(vb), [], 0
    for me in m.meshes:                                # each mesh's boxes follow each other
        pts = m.mesh_positions(me)[1]
        for b in m.boxes[n:n + me["nbox"]]:
            box.append(lp1_char.bounds_box(pts, struct.unpack_from("<I", b)[0]))
        n += me["nbox"]
    assert n == len(m.boxes)
    m.boxes = box
    m.sphere = mv(m.sphere[:3]) + (m.sphere[3],)
    cs = [mv((x, y, z)) for x in (m.bmin[0], m.bmax[0]) for y in (m.bmin[1], m.bmax[1]) for z in (m.bmin[2], m.bmax[2])]
    m.bmin, m.bmax = (tuple(f(p[a] for p in cs) for a in range(3)) + (w,) for f, w in ((min, m.bmin[3]), (max, m.bmax[3])))
    return m.encode()


def scaled_lightmaps(mod, scale):
    """Room1 2026-12-22 (LM_SCALE): an LP2 scenery MOD with every lit material's fLightMapScale (words 20..22) x scale"""
    import lp1_mod
    m = lp1_mod.Lp2Model(mod)
    for w in m.materials:
        if w[3 + lp1_mod.SLOT_LM]:
            for c in range(3):
                v = struct.unpack("<f", struct.pack("<I", w[20 + c]))[0]
                w[20 + c] = struct.unpack("<I", struct.pack("<f", v * scale[c]))[0]
    return m.encode()


_hot_done = {}   # HOT_LM: (out folder, set) -> the set's model or None


def demo_lightmaps(src, path, mod, rel, out_dir, files, hot=None):
    """Cine9 2026-12-22 (SCENERY_LM): the LP2 scenery MOD with a lightmap per material baked by LP1's own formula,
    LM.rgb * LM.a * range * gXfLightMapScale (+0x50) * lerp(1, _OM, +0x6C), as files of this demo. Highlights above 1 go
    into the material's scale (headroom). hot (HOT_LM): only the materials whose light peaks above it, with all of their
    peak as headroom; None is returned when the set has none."""
    import lp1_mod, lp1_tex, stage_mod
    ttex, tmod = mtlib.lp1_type_id("rTexture"), mtlib.lp1_type_id("rModel")
    ents = src.arc.entries
    e = next((x for x in ents if x.type == tmod and x.name.lower() == path.lower()), None)
    m = lp1_mod.Lp2Model(mod)
    if e is None:
        return mod
    m1 = lp1_mod.lp1_geo.Lp1Model(e.data)
    mats1 = lp1_mod.lp1_materials(m1)
    if len(mats1) != len(m.materials):
        raise ValueError("%s: %d LP1 materials, %d of ours" % (path, len(mats1), len(m.materials)))
    tex1 = {x.name.lower(): x.data for x in ents if x.type == ttex}
    f32 = lambda u: struct.unpack("<f", struct.pack("<I", u))[0]
    done, n = {}, 0
    for w, mt in zip(m.materials, mats1):
        if not w[3 + lp1_mod.SLOT_LM]:
            continue
        names = lp1_mod.fix_slots([m1.textures[k - 1] if k else None for k in mt["slots"]])
        lm = names[lp1_mod.SLOT_LM]
        if not lm or lm.lower() not in tex1:
            continue
        om = names[8] if len(names) > 8 and names[8] and names[8].lower() in tex1 else None
        sc = [f32(mt["raw"][20 + c]) for c in range(3)]
        bl = f32(mt["raw"][0x6C // 4]) if om else 0.0
        key = (lm, om, round(sc[0], 3), round(bl, 3))
        if key not in done:
            conv = lambda t: lp1_tex.convert(tex1[t.lower()], t)[0]
            occ = stage_mod.decode_grey(conv(om)) if om else None
            raw, k = conv(lm), stage_mod.lp1_tex_scale(tex1[lm.lower()]) * sc[0]
            hr = max(1.0, stage_mod._lm_peak(raw, k, occ, bl))
            if hot is not None and hr <= hot:
                done[key] = None
                continue
            hr = hr if hot is not None else min(4.0, hr)
            t = "%sscr\\%s_%s" % (rel, lm.split("\\")[-1][:24], hashlib.md5(repr(key).encode()).hexdigest()[:4])
            files[os.path.join(out_dir, "scr", t.split("\\")[-1] + ".tex")] = stage_mod.bake_lightmap(raw, k / hr, occ, bl)
            done[key] = (t, hr)
        if done[key] is None:
            continue
        t, hr = done[key]
        if t not in m.textures:
            m.textures.append(t)
        w[3 + lp1_mod.SLOT_LM] = m.textures.index(t) + 1
        for c in range(3):
            w[20 + c] = struct.unpack("<I", struct.pack("<f", hr * SCENERY_LM_UNIT * sc[c] / (sc[0] or 1.0)))[0]
        n += 1
    if hot is not None:
        if not n:
            return None
        print("    %s: %d material(s) with LP1's light above %.1f, peak %.1f" % (path.split("\\")[-1], n, hot, max(v[1] for v in done.values() if v)))
        m.tex_raw = None
        return m.encode()
    m.tex_raw = None
    print("    %s: %d materials, %d lightmaps by LP1's formula (occlusion, own scale)" % (path.split("\\")[-1], n, len(done)))
    return m.encode()


def step_at(vals, frames, f, default):
    """a keyed value at frame f (step)"""
    v = default
    for x, k in zip(vals or [], frames or []):
        if k <= f:
            v = x
    return v


SHADOW_BOX_SPARE = 20.0          # cm: the camera's small own offsets (mTrackTarget / mTrackPos / mOffsetPos) are not in the camera list


def shadow_boxes(src, s, i):
    """{first frame of a span: (X, Y, x0, x1, y0, y1)} or None there: LP1's uniform shadow box (see SHADOW_FACES), every span between keys
    of the cut, the type, the size or the direction; X / Y = the box's axes, the range covers the camera target of every frame"""
    cam = next((x for x in s.objects() if s.cls(x) == "uMotionCamera"), None)
    lv, _ = s.field(cam, "mpCameraList") if cam is not None else (None, None)
    lcm = src.get(lv[0][1], b"LCM\0") if lv and isinstance(lv[0], tuple) else None
    (tk, tv), (zk, zv) = shadow_keys(s, i, "mShadowType", 1), shadow_keys(s, i, "mShadowViewSize", None)
    if not lcm or zv[0] is None:
        return {0: None}
    dk, dv = shadow_keys(s, i, "mInfiniteLightDir", (0.0, -1.0, 0.0, 0.0))
    cv, ck = s.field(cam, "mCut")
    fs = sorted(f for f in set(tk) | set(zk) | set(dk) | set(ck) | {0} if f < s.frames)
    unit = lambda v: tuple(x / math.sqrt(sum(y * y for y in v)) for x in v)
    cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    out = {}
    for f, end in zip(fs, fs[1:] + [s.frames]):
        if step_at(tv, tk, f, 1) != 1:
            out[f] = None
            continue
        way = unit(step_at(dv, dk, f, None)[:3])
        ax = unit(cross((0.0, 0.0, 1.0) if abs(way[1]) > 0.9999 else (0.0, 1.0, 0.0), way))
        ay = cross(way, ax)
        o = struct.unpack_from("<I", lcm, 8 + 4 * step_at(cv, ck, f, 0))[0]
        n, at, st = struct.unpack_from("<I", lcm, o)[0], struct.unpack_from("<I", lcm, o + 16)[0], max(k for k in ck if k <= f)
        ts = [struct.unpack_from("<3f", lcm, at + 12 * min(max(q - st, 0), n - 1)) for q in range(f, end)]
        w = [x + SHADOW_BOX_SPARE for x in step_at(zv, zk, f, None)[:2]]
        r = [[sum(a * b for a, b in zip(t, x)) for t in ts] for x in (ax, ay)]
        out[f] = (ax, ay, min(r[0]) - w[0], max(r[0]) + w[0], min(r[1]) - w[1], max(r[1]) + w[1])
    return out


def face_split(mod, light, turn=0.0, box=None):
    """per mesh of an LP2 scenery MOD (its pose in the vertices): which triangles LP1's shadow reaches: toward the light by the vertex
    normals (light = the way it goes, turn = the set's own turn about y) and touching the box of shadow_boxes"""
    import lp1_mod
    m, c, sn = lp1_mod.Lp2Model(mod), math.cos(turn), math.sin(turn)
    lx, ly, lz = light[0] * c - light[2] * sn, light[1], light[2] * c + light[0] * sn
    out = []
    for me in m.meshes:
        idx = m.indices[me["istart"]:me["istart"] + me["icount"]]
        d, q = {}, {}
        for k in set(idx):
            o = me["voff"] + k * me["stride"] + 12
            d[k] = (m.vb[o] - 127) * lx + (m.vb[o + 1] - 127) * ly + (m.vb[o + 2] - 127) * lz
            if box:
                x, y, z = struct.unpack_from("<3f", m.vb, o - 12)
                q[k] = [x * a[0] + y * a[1] + z * a[2] for a in box[:2]]
        near = lambda t: all(min(q[x][a] for x in t) <= box[3 + 2 * a] and max(q[x][a] for x in t) >= box[2 + 2 * a] for a in (0, 1))
        tris = [idx[k:k + 3] for k in range(0, len(idx) - 2, 3)]
        out.append([sum(d[x] for x in t) <= 0 and (not box or near(t)) for t in tris])
    return out


def face_set(mod, split, side):
    """the triangles of a scenery MOD with split == side as their own model (their vertices only, the vertex runs as before)"""
    import lp1_mod, lp1_char
    m = lp1_mod.Lp2Model(mod)
    meshes, boxes, idx, runs, nb = [], [], [], {}, 0
    for me, sp in zip(m.meshes, split):
        ids, nb = [struct.unpack_from("<I", b)[0] for b in m.boxes[nb:nb + me["nbox"]]], nb + me["nbox"]
        tri = m.indices[me["istart"]:me["istart"] + me["icount"]]
        tri = [x for k, t in enumerate(sp) if t == side for x in tri[3 * k:3 * k + 3]]
        if not tri:
            continue
        used, run = sorted(set(tri)), runs.setdefault(me["voff"], bytearray())
        st = me["stride"]
        assert len(run) % st == 0, "one stride per vertex run"
        first = len(run) // st
        new = {x: first + n for n, x in enumerate(used)}
        for x in used:
            run += m.vb[me["voff"] + x * st:me["voff"] + (x + 1) * st]
        pts = [struct.unpack_from("<3f", m.vb, me["voff"] + x * st) for x in used]
        me = dict(me, istart=len(idx), icount=len(tri), vstart=first, vcount=len(used), imin=first, imax=first + len(used) - 1)
        idx += [new[x] for x in tri]
        boxes += [lp1_char.bounds_box(pts, b) for b in ids]
        meshes.append(me)
    vb, off = bytearray(), {}
    for o in sorted(runs):
        off[o] = len(vb)
        vb += runs[o]
    for me in meshes:
        me["voff"] = off[me["voff"]]
    assert max(idx) <= 0xFFFF
    m.meshes, m.boxes, m.indices, m.vb = meshes, boxes, idx, bytes(vb)
    return m.encode()


def scenery_poses(s, i):
    """(frames, (x, y, z, turn about y)) of a set LP1 moves or turns; None = always at zero, scaled, tilted or moving between keys"""
    fs, at = {0}, {}
    for nm in ("mPos", "mAngle", "mScale", "mQuat"):
        v, k = s.field(i, nm)
        j = next((x for x in s.children(i) if s.name(x) == nm), None)
        raw = [x >> 24 for x in s.keys(j)] if j is not None and s.keys(j) else [0] * len(k or [])
        zero = (1.0, 1.0, 1.0) if nm == "mScale" else (0.0, 0.0, 0.0)
        v = [tuple(x[:3]) for x in v or [zero]]
        if any(a and b != c for a, b, c in zip(raw, v, v[1:])) or nm in ("mScale", "mQuat") and any(x != zero for x in v):
            return None
        at[nm] = (v, k or [0])
        fs |= set(k or [0])
    fs = sorted(f for f in fs if f < s.frames)
    out = [step_at(*at["mPos"], f, (0.0,) * 3) + (step_at(*at["mAngle"], f, (0.0,) * 3),) for f in fs]
    if any(abs(a[3][0]) + abs(a[3][2]) > 1e-6 for a in out):
        return None
    out = [a[:3] + (a[3][1],) for a in out]
    return (fs, out) if any(any(a) for a in out) else None


def set_moves(s, i):
    """Room1 2026-12-23: a set LP1 moves or turns between keys (d22x00's big door, d70000's sky dome s131_8): off the origin with no pose to bake"""
    return scenery_poses(s, i) is None and any(any(abs(a) > 1e-3 for a in x[:3]) for nm in ("mPos", "mAngle") for x in s.field(i, nm)[0] or [])


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with lpcio.open(path, "wb") as f:
        f.write(data)


def build(name, models_done):
    t0 = time.time()
    src = Source(name)
    sdl_path = "event" + B + name + B + name
    s = Sdl9(src.get(sdl_path, b"SDL\0"))
    sub_added = []
    if SUB_SCHEDULERS:   # End13 2026-12-22 (see SUB_SCHEDULERS)
        for i in s.objects():
            if s.cls(i) != "uSchedulerEdit":
                continue
            sv, _ = s.field(i, "mpScheduler")
            p = next((v[1] for v in (sv or []) if isinstance(v, tuple)), None)
            d = src.get(p, b"SDL\0") if p else None
            if d:
                sub = Sdl9(d)
                if sub.frames == s.frames:
                    sub_added.append((p, s.merge(sub)))
    # Cine9 2026-12-02: LP1's colour-space filter itself runs at Present now (lp1_demopost.cpp): the stills stay in
    # LP1's sepia (graying them here too turned them cyan under the colour-space turn). LP1DEMO_GREY_STILLS=1 = old.
    colour_space = (os.environ.get("LP1DEMO_GREY_STILLS", "0") == "1"
                    and any(s.cls(i) == "uColorSpaceFilter" for i in s.objects()))   # Cine2 2026-11-24 (see map_res)
    out_dir = os.path.join(OUT, name)
    rel = REL + name + B
    files, report = {}, dict(name=name, source=os.path.basename(src.path), frames=s.frames, objects=[], dropped=[],
                             models={}, motions={}, scenery=[])
    report["sub_schedulers"] = sub_added   # End13
    w = Sdl20Writer(s.frames)
    w.add(1, 0, "Root")
    newidx = {}
    preload_tex, preload = [], []
    fx_sets = set()                                    # Cine2 2026-11-08: LP1 effect sets this demo uses
    fx_rel = "lpc" + B + "fx" + B + "demo" + B + name + B
    fx_txt = os.path.join(GAME, "lpc", "fx", "demo", name, "fx.txt")
    if DEMO_FX and os.path.exists(fx_txt):             # their textures / anims first (asked for cache-only)
        for ln in open(fx_txt, encoding="latin1").read().splitlines():
            ps = ln.split()
            if len(ps) == 3 and ps[0] == "res":
                preload_tex.append((ps[1], ps[2]))
    # Cine2 2026-11-24: per set, the joints its ESL instances sit on (lp1_demo_fx.py groups.json; -1 counted as 0, the
    # record's default mJntNo); a set with several has one <set>_j<joint>.efl per joint
    fx_groups_p = os.path.join(GAME, "lpc", "fx", "demo", name, "groups.json")
    fx_groups = json.load(open(fx_groups_p)) if DEMO_FX and os.path.exists(fx_groups_p) else {}
    fx_group = [None]                                  # the joint group of the effect-unit copy being written
    # Cine2 2026-11-24: per set, its instance groups (ESL +0x04) and their joints (lp1_demo_fx.py group_sets.json);
    # a record with mGroupNo g >= 0 uses <set>_g<g> (LP1 0x004D7EB0 keeps the instances of group g and -1)
    fx_gsets_p = os.path.join(GAME, "lpc", "fx", "demo", name, "group_sets.json")
    fx_gsets = json.load(open(fx_gsets_p)) if DEMO_FX and os.path.exists(fx_gsets_p) else {}
    fx_recgroup = [None]                               # the mGroupNo of the effect record being written

    def set_group(base, g):
        """Cine3 2026-11-24: the group_sets.json key of set <base> for a record of group g: None = all instances
        (g None / -1, or a set without groups), "<g>", "n" (only the set's -1 instances: no instance has group g),
        or False (LP1 keeps no instance)"""
        if g is None or g < 0 or base not in fx_gsets:
            return None
        if str(g) in fx_gsets[base]:
            return str(g)
        return "n" if "n" in fx_gsets[base] else False

    def set_joints(base, g):
        """the joints of set <base> as record group g sees it (None / -1 = all instances)"""
        k = set_group(base, g)
        if k is False:
            return []
        if k is not None:
            return fx_gsets[base].get(k, [])
        return fx_groups.get(base, [0])

    def map_res(cls, path, obj_cls):
        """LP1 resource -> (LP2 class, our path) or None (not converted)."""
        if cls == "rEffectSetDataList":   # Cine2 2026-11-08: Flake4's conversion of the set (lpc\fx\demo\<demo>\<set>.efl)
            fx_sets.add(path)
            p = fx_rel + path.split(B)[-1]
            if not DEMO_FX or not os.path.exists(os.path.join(GAME, p + ".efl")):
                return None
            base = path.split(B)[-1]
            rg = fx_recgroup[0]
            gk = set_group(base, rg)                   # Cine3 2026-11-24: "n" = the set's -1 instances alone
            if gk is False:
                return None                            # no instance of the record's group
            if gk is not None:
                p += "_g" + gk
            g = fx_group[0]
            if g is not None:
                gl = set_joints(base, rg)
                if g not in gl:
                    return None                        # this set has nothing on the copy's joint
                if len(gl) > 1:
                    p += "_j%d" % g
            if ("rEffectList", p) not in preload:
                preload.append(("rEffectList", p))
            return "rEffectList", p
        if cls == "rCameraList":
            data = src.get(path, b"LCM\0")
            if data is None:
                return None
            p = rel + path.split(B)[-1]
            files[os.path.join(out_dir, path.split(B)[-1] + ".lcm")] = data
            preload.append(("rCameraList", p))
            return cls, p
        if cls == "rMotionList":
            data = src.get(path, b"LMT\0")
            if data is None:
                return None
            p = rel + path.split(B)[-1]
            files[os.path.join(out_dir, path.split(B)[-1] + ".lmt")] = lp1_lmt.to_lp2(data, keep_ik=KEEP_IK, hold_end=name in HOLD_END or "*" in HOLD_END)   # Cine2 2026-11-07
            report["motions"][path] = p
            preload.append(("rMotionList", p))
            return cls, p
        if cls == "rModel" and path.lower().startswith("scr" + B):
            # LP1 scenery a demo shows itself (d22x06: s221 / s222, d70000: s131 / s700): the stage converter's LP2
            # models (lpc\scr\...), when that stage has been converted; their textures are loose files the model
            # asks for cache-only, so they go in the preload list too
            mrel = "lpc" + B + path
            mp = os.path.join(GAME, mrel + ".mod")
            if not os.path.exists(mp):
                return None
            moddata = open(mp, "rb").read()
            if (name in SCENERY_LM or name + ":" + path.lower().split("\\")[-1][:4] in SCENERY_LM) and "sky" not in path.lower():   # Cine9 2026-12-22
                mrel = rel + "scr" + B + path.split(B)[-1]
                vp = os.path.join(out_dir, "scr", path.split(B)[-1] + ".mod")
                if vp not in files:
                    files[vp] = demo_lightmaps(src, path, moddata, rel, out_dir, files)
                moddata = files[vp]
            elif name in HOT_LM and "sky" not in path.lower():   # Room1 2026-12-23
                if (out_dir, path) not in _hot_done:
                    _hot_done[out_dir, path] = demo_lightmaps(src, path, moddata, rel, out_dir, files, HOT_LM[name])
                hm = _hot_done[out_dir, path]
                if hm:
                    mrel = rel + "scr" + B + path.split(B)[-1]
                    files[os.path.join(out_dir, "scr", path.split(B)[-1] + ".mod")] = moddata = hm
            if BLEND_MARKS:                            # Room1 2026-12-23
                bm = blended_marks(moddata)
                if bm:
                    mrel = rel + "scr" + B + path.split(B)[-1]
                    files[os.path.join(out_dir, "scr", path.split(B)[-1] + ".mod")] = moddata = bm
            own = {os.path.basename(f)[:-4] for f in files if f.endswith(".tex")}
            for t in lp2_mod_textures(moddata):
                if (os.path.exists(os.path.join(GAME, t + ".tex")) or t.split(B)[-1] in own) and ("rTexture", t) not in preload_tex:
                    preload_tex.append(("rTexture", t))
            preload.append(("rModel", mrel))
            report["scenery"].append(mrel)
            sc = lm_scales[0]
            if sc:                                     # Room1 2026-12-22 (LM_SCALE): this copy's lightmap scale
                sc = sc[min(cur_part[0], len(sc) - 1)]
                if sc == "cast":                       # Cine9 2026-12-23 (SHADOW_CASTER)
                    vn = path.split(B)[-1] + "_cast"
                    files.setdefault(os.path.join(out_dir, vn + ".mod"), caster_set(moddata))
                    preload.append(("rModel", rel + vn))
                    return cls, rel + vn
                sc, pose, face = sc[:3], sc[3:7], sc[7:]   # Cine9 2026-12-23 (BAKE_POSE, SHADOW_FACES)
                if any(abs(c - 1.0) > 1e-3 for c in sc) or any(pose) or face:
                    vn = "%s_lm%02X%02X%02X" % ((path.split(B)[-1],) + tuple(min(255, int(round(c * 100))) for c in sc))
                    if any(pose):
                        vn += "_" + hashlib.md5(repr([round(x, 4) for x in pose]).encode()).hexdigest()[:4]
                    if face:                           # (True = the faces that receive, the split)
                        vn += "_%s%s" % ("t" if face[0] else "a", hashlib.md5(repr(face[1]).encode()).hexdigest()[:6])
                    vp = os.path.join(out_dir, vn + ".mod")
                    if vp not in files:
                        md = posed_set(moddata, pose) if any(pose) else moddata
                        files[vp] = scaled_lightmaps(face_set(md, face[1], face[0]) if face else md, sc)
                    preload.append(("rModel", rel + vn))
                    return cls, rel + vn
            return cls, mrel
        if cls == "rModel" and path.lower().startswith("model" + B):
            tname, mname = path.split(B)[-1], model_key(name, path)
            trel, mrel = REL + "model" + B + tname, REL + "model" + B + mname
            if mname not in models_done:
                try:
                    mods, texs, mrep = convert_model(src, path, os.path.join(OUT, "model", tname), trel)
                except Exception as ex:          # noqa: BLE001 - report and drop the actor
                    print("    model %s not converted: %r" % (path, ex))
                    models_done[mname] = None
                    return None
                parts = []
                for k, mod in enumerate(mods):
                    pp = mrel if k == 0 else "%s_p%d" % (mrel, k + 1)
                    files[os.path.join(OUT, "model", pp.split(B)[-1] + ".mod")] = mod
                    parts.append(pp)
                files.update(texs)
                models_done[mname] = dict(textures=[trel + B + os.path.basename(f)[:-4] for f in texs], parts=parts,
                                          bones=len(mrep["bone_ids"]), vertices=mrep["vertices"])
            if models_done[mname] is None:
                return None
            report["models"][path] = mrel
            for t in models_done[mname]["textures"]:
                if ("rTexture", t) not in preload_tex:
                    preload_tex.append(("rTexture", t))
            parts = models_done[mname]["parts"]
            for pp in parts:
                preload.append(("rModel", pp))
            if freeze_part[0] is not None and cur_part[0] == freeze_part[0]:   # Cine8 2026-11-26: LP1's freeze look
                ip = ice_path(mname, parts[0])
                if ip:
                    return cls, ip
            return cls, parts[min(cur_part[0], len(parts) - 1)]
        if cls in ("rFacialAnimation", "rFacialPattern"):
            # Cine2 2026-11-06: LP1's face animation (per-frame pattern weights, the lip sync baked in) and the face
            # rig's pattern set: LP2 loads the same FCA v2 / FCP v1 (rFacialAnimation::vfunc_09 0x006989C0 = LP1's
            # 0x0049D420; rFacialPattern 0x00698450 = 0x0049DC30), copied unchanged. Joint numbers stay valid: the face
            # rigs keep LP1's bone IDs as indices (convert_model).
            fca = cls == "rFacialAnimation"
            data = src.get(path, b"FCA\0" if fca else b"FCP\0")
            if data is None:
                return None
            base = path.split(B)[-1]
            p = (rel + base) if fca else (REL + "facial" + B + base)
            files[os.path.join(out_dir, base + ".fca") if fca else os.path.join(OUT, "facial", base + ".fcp")] = data
            preload.append((cls, p))
            return cls, p
        if cls == "rTexture" and obj_cls == "uImagePlaneFilter":
            # Cine2 2026-11-07: d22x00's opening shows LP1's archive stills (event\d22x00\E1010_0n_BM_NOMIP) on the
            # image plane, under TV noise; they were all white16x16 (a white screen for the first ~30 s). A texture
            # the demo's archive has is converted; fades (no texture of their own) keep LP2's white.
            data = src.get(path, b"TEX\0")
            if data is not None:
                import lp1_tex
                base = path.split(B)[-1]
                p = rel + base
                tex = lp1_tex.convert(data, base)[0]
                if colour_space and lp1_tex.parse_lp2(tex)["format"] == 19:
                    # Cine2 2026-11-24 (audit: d22x00's archive footage in colour): LP1 turns its archive stills grey
                    # with a uColorSpaceFilter (on exactly while they show); LP2 has no such filter, so the stills
                    # are converted grey with LP1's slight cool tint (measured on the LP1 frames: ~0.95 : 1 : 1.03)
                    import lp1_texdec
                    o = struct.unpack_from("<I", tex, 0x14)[0]
                    tex = tex[:o] + lp1_texdec.desaturate_dxt1(tex[o:])
                files[os.path.join(out_dir, base + ".tex")] = tex
                preload_tex.append(("rTexture", p))
                return cls, p
            return cls, "white16x16_OM"            # LP2's own white texture (its fades use it)
        if cls == "rTexture" and obj_cls == "uTVNoiseFilter":
            return cls, path                        # Cine2 2026-11-07: LP2 ships the same system\filter\TVNoise
        if cls == "rTexture" and obj_cls == "uVolumeNoiseFilter":
            return cls, path                        # Cine9 2026-12-02: LP2 ships system\FILTER\VolumeNoise too
        return None

    lm_scales = [None]   # Room1 2026-12-22: the lightmap scales of the scenery record being written, one per copy
    cur_part = [0]       # which part of a split model the object record being written gets
    freeze_part = [None]   # Cine8 2026-11-26: the copy of a freezing actor that draws its frozen look

    def ice_path(mname, part):
        """Cine8 2026-11-26: the frozen copy of a converted model (lp1_demo_freeze.py): <model>_ice.mod + its base
        maps with LP1's ice blended in; None = can't (the model's files aren't there)."""
        import lp1_demo_freeze as Z
        key = mname + Z.SUFFIX
        if key not in models_done:
            models_done[key] = None
            mp = os.path.join(OUT, "model", part.split(B)[-1] + ".mod")
            mod = files.get(mp) or (open(mp, "rb").read() if os.path.exists(mp) else None)
            ice = src.find_texture(Z.ICE_MAP)
            if mod is None or ice is None:
                print("    %s: no frozen copy (model or LP1's %s missing)" % (mname, Z.ICE_MAP))
                return None
            grid = Z.ice_grid(ice)
            rename, texs = {}, []
            for t in Z.base_maps(mod):
                base = t.split(B)[-1]
                tp = os.path.join(OUT, "model", mname, base + ".tex")
                tex = files.get(tp) or (open(tp, "rb").read() if os.path.exists(tp) else None)
                fz = Z.frozen_texture(tex, grid) if tex else None
                if fz is None:
                    continue
                files[os.path.join(OUT, "model", mname, base + Z.SUFFIX + ".tex")] = fz
                rename[t] = t + Z.SUFFIX
                texs.append(t + Z.SUFFIX)
            ip = REL + "model" + B + key
            files[os.path.join(OUT, "model", key + ".mod")] = Z.ice_model(mod, rename)
            models_done[key] = dict(path=ip, textures=texs)
            print("    %s: frozen copy %s (%d base maps with LP1's ice)" % (mname, ip, len(texs)))
        md = models_done[key]
        if md is None:
            return None
        for t in md["textures"]:
            if ("rTexture", t) not in preload_tex:
                preload_tex.append(("rTexture", t))
        preload.append(("rModel", md["path"]))
        return md["path"]

    def parts_of(i):
        vals, _ = s.field(i, "mpModel")
        if vals and isinstance(vals[0], tuple) and vals[0][0] == "rModel":   # Cine2 2026-11-06: uFacial's mpModel is a record
            md = models_done.get(model_key(name, vals[0][1]))
            if md:
                return len(md["parts"])
        return 1

    fx_copies = {}       # Cine2 2026-11-24: effect record -> the joints of its per-joint copies
    lm_copies = {}       # Room1 2026-12-22: scenery record -> its distinct lightmap scales, one copy each
    freeze_copy = {}     # Cine8 2026-11-26: actor record -> the copy index of its frozen look

    def rec_group(i):
        """Cine2 2026-11-24: an effect record's mGroupNo (its last value >= 0; None = all instances).
        Cine3 2026-11-24: only used when LP1FX_KEY_GROUPS=0; mGroupNo is keyed (d22x02 e02: set 173 at 2071 with
        group 0, again at 2220 with group 1), so the group now goes per set key (fx_keygroups / group_at)"""
        if s.cls(i) not in EFFECT_CLASSES:
            return None
        gv, _ = s.field(i, "mGroupNo")
        gv = [v for v in (gv or []) if isinstance(v, int) and v >= 0]
        return gv[-1] if gv else None

    fx_keygroups = [None]   # Cine3 2026-11-24: (values, frames) of the mGroupNo of the record / emitter being written

    def group_at(gf, f):
        """Cine3 2026-11-24: mGroupNo at frame f (step; LP1 builds a set's instances with the group of its start)"""
        if not gf or not gf[0]:
            return None
        g = -1
        for x, k in zip(gf[0], gf[1] or []):
            if k <= f:
                g = x
        return g if isinstance(g, int) and g >= 0 else None

    def set_keys(i):
        """Cine3 2026-11-24: [(set base, group)] of an effect record's mpSetDataList keys"""
        sv, sf = s.field(i, "mpSetDataList")
        gf = s.field(i, "mGroupNo") if KEY_GROUPS else None
        out = []
        for v, f in zip(sv or [], sf or []):
            if isinstance(v, tuple):
                out.append((v[1].split(B)[-1], group_at(gf, f) if KEY_GROUPS else rec_group(i)))
        return out
    # pass 1: which objects we keep (and their new indices are assigned in order as we write)
    keep = []
    for i in s.objects():
        c = s.cls(i)
        if c in EFFECT_CLASSES:                        # Cine2 2026-11-08
            sv, _ = s.field(i, "mpSetDataList")
            have = [v for v in (sv or []) if isinstance(v, tuple) and map_res(v[0], v[1], c)]
            if not have:
                report["dropped"].append("%s (%s: effect sets not converted yet)" % (s.name(i), c))
                continue
        if c in CLASS_MAP and (c != "uShadow" or (name in SHADOW_DEMOS and any(shadow_on(s, i)[1]))):   # Cine9 2026-12-23
            keep.append(i)
        else:
            report["dropped"].append("%s (%s)" % (s.name(i), c))
    shadow_rec = next((i for i in keep if s.cls(i) == "uShadow"), None)   # Cine9 2026-12-23
    boxes = None
    # an attached model whose parent we drop is dropped too
    changed = True
    while changed:
        changed = False
        for i in list(keep):
            vals, _ = s.field(i, "mpParent")
            if s.cls(i) == "uFacial":                     # Cine2 2026-11-06: a face animation needs its face rig
                vals, _ = s.field(i, "mpModel")
            if vals and vals[0] and vals[0] not in keep:
                keep.remove(i)
                report["dropped"].append("%s (parent dropped)" % s.name(i))
                changed = True
    # actors whose model can't be converted are dropped before writing (pointers must stay valid)
    for i in list(keep):
        vals, _ = s.field(i, "mpModel")
        if vals and isinstance(vals[0], tuple) and vals[0][0] == "rModel" and map_res(*vals[0], s.cls(i)) is None:
            keep.remove(i)
            report["dropped"].append("%s (model %s not converted)" % (s.name(i), vals[0][1]))
    # children of dropped parents again
    changed = True
    while changed:
        changed = False
        for i in list(keep):
            vals, _ = s.field(i, "mpParent")
            if s.cls(i) == "uFacial":                     # Cine2 2026-11-06: a face animation needs its face rig
                vals, _ = s.field(i, "mpModel")
            if vals and vals[0] and vals[0] not in keep:
                keep.remove(i)
                report["dropped"].append("%s (parent dropped)" % s.name(i))
                changed = True
    # predicted record indices: object record + its kept field / group records, in order
    pos = 1
    plan = []
    for i in keep:
        c = s.cls(i)
        drops = (DROP_FIELDS.get(c, set()) | DROP_FIELDS["*"]) - KEEP_FIELDS.get(c, set())   # Cine2 2026-11-08
        if "%s:%s" % (name, s.name(i)) in JOINT_DIR_RECORDS:   # Cine9 2026-12-22
            drops = drops | {"mDir"}
        mv, _ = s.field(i, "mpModel")
        scenery = bool(mv and isinstance(mv[0], tuple) and mv[0][1].lower().startswith("scr" + B))
        # Cine2 2026-11-07: an image plane that shows a picture of the demo's own (d22x00's archive footage) keeps
        # LP1's draw priority (10: under the TV noise 40 / colour filters), only fades go on top of everything (30000)
        tv, _ = s.field(i, "mpTexture") if c == "uImagePlaneFilter" else (None, None)
        picture = bool(tv and any(isinstance(v, tuple) and src.get(v[1], b"TEX\0") is not None for v in tv))
        if picture and PICTURE_PRIORITY is None:
            drops = drops - {"mPriority"}
        recs = []
        for j in s.children(i):
            nm = s.name(j)
            if scenery and nm not in SCENERY_FIELDS:   # Cine2 2026-11-06
                continue
            if s.ttype(j) == 5:
                if nm in DROP_GROUPS:
                    continue
                kids = [k for k in s.children(j) if s.name(k) not in drops]
                if nm == "mMotion" and not KEEP_ZERO_MOTION_SPEED:
                    # Cine2 2026-11-07 (Chris: "the VSs aren't walking in cutscenes"): LP1's VS records (vs04 / vs45 /
                    # vs46 and their wp41 arms) carry mMotion.mSpeed 0; LP1 runs the motion from the timeline's mFrame
                    # track, LP2 by the motion's own speed (the human records have no mSpeed: speed 1, they animate),
                    # so every VS held its first pose and slid along its root track. Speed 0 is left out.
                    kids = [k for k in kids if not (s.name(k) == "mSpeed" and not any(s.values(k)))]
                if kids:
                    recs.append((j, kids))
            elif c in KEEP_ONLY and nm not in KEEP_ONLY[c]:   # Cine2 2026-11-08
                continue
            elif nm not in drops:
                recs.append((j, None))
        for ex in EXTRA_FIELDS.get(c, []):
            if picture and ex[0] == "mPriority":
                if PICTURE_PRIORITY is not None:   # Cine9 2026-12-02
                    recs.append((("mPriority", 0x00010606, struct.pack("<i", PICTURE_PRIORITY)), None))
                continue
            recs.append((ex, None))
        if CLASS_MAP.get(c) in SHADOW_LIGHTS and shadow_rec is not None:
            recs.append((shadow_light_mask(s, shadow_rec), None))
        if c == "uInfiniteLight" and LIGHT_ATTR:   # Cine11 2026-12-04 (see LIGHT_ATTR)
            av, _ = s.field(i, "mAttr")
            dv, _ = s.field(i, "mDiffuseFactor")
            cv0, _ = s.field(i, "mColor")
            a0 = av[0] if av else 0
            if not dv and a0 & 8 and cv0:          # LP1's factor = the colour's w when no key sets it
                d0 = cv0[0][3]
                recs.append((("mDiffuseFactor", 0x00010C08, struct.pack("<f", 2.0 * d0 / (1.0 + d0))), None))
            elif not a0 & 8 and a0 & 2:            # SH only: diffuse, no specular
                recs = [(j, k) for j, k in recs if isinstance(j, tuple) or s.name(j) != "mDiffuseFactor"]
                recs.append((("mDiffuseFactor", 0x00010C08, struct.pack("<f", 2.0)), None))
        if c in EFFECT_CLASSES and DEMO_FX:
            # An LP1 effect record attached to a model (mpModel) without mJntNo puts each set on the joint its ESL
            # instances name (instance +0x0C; -1 = none): Wayne's arm light (d11x00_armlight00) on joint 13, the
            # forearm device. Without it LP2 placed the set at the model's origin, metres from the device. mParentNo
            # is keyed with the set: per key, the joint most of the set's instances use.
            mv, _ = s.field(i, "mpModel")
            jv, _ = s.field(i, "mJntNo")
            sv, sf = s.field(i, "mpSetDataList")
            if mv and any(mv) and not jv and sv:
                js = []
                for v in sv:
                    jn = -1
                    d = src.get(v[1], b"ESL\0") if isinstance(v, tuple) else None
                    if d:
                        cnt = struct.unpack_from("<I", d, 8)[0]
                        got = {}
                        for k in range(cnt):
                            jj = struct.unpack_from("<i", d, 0x20 + 0x40 * k + 0x0C)[0]
                            if jj >= 0:
                                got[jj] = got.get(jj, 0) + 1
                        if got:
                            jn = max(got, key=got.get)
                    js.append(jn)
                if SPLIT_FX_JOINTS:
                    # Cine2 2026-11-24 (LP1 0x00509210: every ESL instance on its own joint, -1 = the record's
                    # mJntNo, default 0): one effect unit per joint the record's sets use, each on that joint
                    # (mParentNo) with the set's elements for it (map_res picks <set>_j<joint>; a set without
                    # instances there is None for that copy). Replaces the per-key majority joint below.
                    gs = sorted({g for b, rg in set_keys(i) for g in set_joints(b, rg)})   # Cine3: per set key
                    fx_copies[i] = gs or [0]
                    recs.append((("mParentNo", 0x00010606, [struct.pack("<i", g) for g in fx_copies[i]]), None))
                elif any(x >= 0 for x in js):
                    kj = next(j for j in s.children(i) if s.name(j) == "mpSetDataList")
                    keys = s.d[s.recs[kj][4]:s.recs[kj][4] + 4 * s.count(kj)]
                    recs.append((("mParentNo", (len(js) << 16) | 0x0606, struct.pack("<%di" % len(js), *js), keys), None))
            elif mv and any(mv) and jv and sv and SPLIT_FX_JOINTS and SPLIT_JNT_RECORDS:
                # Cine3 2026-11-24: a record WITH mJntNo whose sets have instances on their own joints (LP1 0x00509210
                # puts an instance with joint >= 0 on that joint, only the -1 ones on the record's mJntNo): d22x01
                # G_eye_ashi (mJntNo 51, set 14_a on the leg joints 43 / 45 / 47 / 49: the dark smoke at the Green
                # Eye's feet, f712), d22x00 AK_yodare1 / 1b (30_a: one instance on 47). We drew the whole set on
                # mJntNo. One copy per joint as above; the joint-0 copy (lp1_demo_fx counts -1 as 0) keeps the
                # record's own keyed mJntNo (none of these sets has real joint-0 instances).
                gs = sorted({g for b, rg in set_keys(i) for g in set_joints(b, rg)})
                if gs and gs != [0]:
                    kj = next(j for j in s.children(i) if s.name(j) == "mJntNo")
                    recs = [(j, k) for j, k in recs if j != kj]
                    kk = s.d[s.recs[kj][4]:s.recs[kj][4] + 4 * s.count(kj)] if s.recs[kj][4] else struct.pack("<I", 0)
                    fx_copies[i] = gs
                    recs.append((("mParentNo",
                                  [s.recs[kj][0] if g == 0 else 0x00010606 for g in gs],
                                  [s.values_raw(kj) if g == 0 else struct.pack("<i", g) for g in gs],
                                  [kk if g == 0 else struct.pack("<I", 0) for g in gs]), None))
        if c == "uPlanetActorModel" and parts_of(i) == 1:
            # Cine8 2026-11-26: LP1's freeze (mFreezeSet, d22x01's troopers): a second copy of the actor with the frozen
            # model (ice_path), drawn while mFreezeSet is on; the plain copy is hidden meanwhile. Trans of both =
            # LP1's Trans and / and-not mFreezeSet, keyed at the union of both tracks' keys.
            import lp1_demo_freeze as Z
            fv, ff = s.field(i, "mFreezeSet")
            tj = next((j for j, k in recs if not isinstance(j, tuple) and k is None and s.name(j) == "Trans"), None)
            if Z.ENABLED and fv and any(fv) and tj is not None:
                tv, tf = s.field(i, "Trans")

                def step(vals, frames, f, d):
                    v = d
                    for x, k in zip(vals or [], frames or []):
                        if k <= f:
                            v = x
                    return v
                fs = sorted(set(tf or [0]) | set(ff) | {0})
                fs = [f for f in fs if f < s.frames]
                on = [step(tv, tf, f, 1) for f in fs]
                frz = [step(fv, ff, f, 0) for f in fs]
                kw = (len(fs) << 16) | (s.recs[tj][0] & 0xFFFF)
                keys = struct.pack("<%dI" % len(fs), *fs)
                recs = [(j, k) for j, k in recs if j != tj]
                recs.append((("Trans", [kw, kw], [bytes(1 if a and not z else 0 for a, z in zip(on, frz)),
                                                  bytes(1 if a and z else 0 for a, z in zip(on, frz))], [keys, keys]), None))
                freeze_copy[i] = 1
                report["objects"].append("%s frozen copy (mFreezeSet %s)" % (s.name(i), list(zip(ff, fv))))
        poses = scenery_poses(s, i) if scenery and BAKE_POSE and shadow_rec is not None else None   # Cine9 2026-12-23
        faces = None                                   # Cine9 2026-12-23 (SHADOW_FACES): (frames, the shadow light's way or None)
        if scenery and SHADOW_FACES and shadow_rec is not None and "sky" not in mv[0][1].lower() \
                and any(x & 4 for x in shadow_keys(s, i, "mTransMode", 0x35)[1]):
            (ok, ov), (dk, dv) = shadow_on(s, shadow_rec), shadow_keys(s, shadow_rec, "mInfiniteLightDir", (0.0, -1.0, 0.0, 0.0))
            if boxes is None:
                boxes = shadow_boxes(src, s, shadow_rec)
            ff = sorted(set(ok) | set(dk) | set(boxes) | {0})
            faces = ff, [(tuple(step_at(dv, dk, f, None)[:3]), boxes[max(k for k in boxes if k <= f)]) if step_at(ov, ok, f, 0) else None for f in ff]
            gm = os.path.join(GAME, "lpc", *mv[0][1].split(B)) + ".mod"
            geo = open(gm, "rb").read() if os.path.exists(gm) else None
            faces, splits = faces if geo and any(faces[1]) else None, {}
        if scenery and (LM_SCALE and s.name(i) not in LM_SCALE_SKIP or poses or faces):   # Room1 2026-12-22 (see LM_SCALE)
            lv, lf = s.field(i, "mLightMapScale")
            if s.name(i) in LM_SCALE_SKIP:
                lv, lf = None, None
            tv, tf = s.field(i, "Trans")
            fs = [f for f in sorted(set(lf or [0]) | set(tf or [0]) | set(poses[0] if poses else ()) | set(faces[0] if faces else ()) | {0}) if f < s.frames]
            scs, use = [], []                          # distinct scales; per frame key the copy to show (-1 = hidden)
            for f in fs:
                v = None
                for x, k in zip(lv or [], lf or []):
                    if k <= f or v is None:
                        v = x[:3]
                if (v is None and not poses and not faces) or not step_at(tv, tf, f, 1):
                    use.append(())
                    continue
                v = v or (1.0, 1.0, 1.0)
                if poses:
                    v = tuple(v) + step_at(poses[1], poses[0], f, (0.0,) * 4)
                way, parts = step_at(faces[1], faces[0], f, None) if faces else None, [()]
                if way:                                # two copies: receives / turned from the light (one when it is all one side)
                    pose = tuple(v[3:7]) if poses else ()
                    if (way, pose) not in splits:
                        splits[way, pose] = face_split(posed_set(geo, pose) if any(pose) else geo, way[0], pose[3] if pose else 0.0, way[1])
                    sp = splits[way, pose]
                    parts = [(side, sp) for side in (True, False) if any(side in x for x in sp)]
                    v = tuple(v) + (() if poses else (0.0,) * 4)
                    parts = [()] if len(parts) == 1 and parts[0][0] else parts
                now = []
                for part in parts:
                    x = tuple(v) + part
                    n = next((n for n, y in enumerate(scs) if all(abs(a - b) <= LM_SCALE_TOL for a, b in zip(y, x[:3])) and y[3:] == x[3:]), None)
                    if n is None:
                        scs.append(x)
                        n = len(scs) - 1
                    now.append(n)
                use.append(tuple(now))
            if scs and poses:                          # the pose is in the copies: the record itself stays at zero
                recs = [(j, k) for j, k in recs if isinstance(j, tuple) or s.name(j) not in ("mPos", "mAngle")]
                print("    %s: poses in its vertices %s" % (s.name(i), " ".join("%d:%s" % (f, "/".join("%g" % round(x, 3) for x in p)) for f, p in zip(*poses))))
            if scs and (len(scs) > 1 or any(abs(c - 1.0) > LM_SCALE_TOL for c in scs[0][:3]) or poses):
                keys = struct.pack("<%dI" % len(fs), *fs)
                kw = (len(fs) << 16) | 0x0309
                recs = [(j, k) for j, k in recs if isinstance(j, tuple) or s.name(j) != "Trans"]
                recs.append((("Trans", [kw] * len(scs), [bytes(1 if n in u else 0 for u in use) for n in range(len(scs))],
                              [keys] * len(scs)), None))
                lm_copies[i] = scs
                print("    %s: lightmap scales %s" % (s.name(i), " ".join("%.2f/%.2f/%.2f" % tuple(x[:3]) for x in scs)))
        # Room1 2026-12-23: not a moving set: LP2 drops a jointless model off the origin once it has LP1's draw mode (see BAKE_POSE),
        # and d22x00's door (f0-1593) and d70000's sky were missing. It keeps LP2's default mode; LP1's door (mode 0x23) takes no shadow anyway.
        if scenery and name in SHADOW_DEMOS and not set_moves(s, i):   # Cine9 2026-12-23 (see SHADOW_CASTER)
            k, v = shadow_keys(s, i, "mTransMode", 0x35)
            n = len(lm_copies.get(i, [0]))
            cv = [CASTER_MODE] if any(x & 8 for x in v) and SHADOW_CASTER else []
            mvals = [x & ~8 for x in v] if SHADOW_CASTER else v
            pk = lambda q: struct.pack("<%dI" % len(q), *q)
            away = [len(x) > 7 and not x[7] for x in lm_copies.get(i, [()])]   # SHADOW_FACES: these don't receive
            recs.append((("mTransMode", [(len(k) << 16) | 0x606] * n + [0x10606] * len(cv), [pk([x & ~4 for x in mvals] if a else mvals) for a in away] + [pk(cv)] * len(cv),
                          [pk(k)] * n + [pk([0])] * len(cv)), None))
            if cv:                                     # one more copy of the set: it only casts, in the cuts where LP1's does
                shd = next(x for x in s.objects() if s.cls(x) == "uShadow")
                (ok, ov), (tk, tv) = shadow_on(s, shd), shadow_keys(s, i, "Trans", 1)
                fs = sorted(set(k) | set(ok) | set(tk) | {0})
                on = bytes(1 if step_at(v, k, f, 0) & 8 and step_at(ov, ok, f, 0) and step_at(tv, tk, f, 1) else 0 for f in fs)
                old = next((j for j, _ in recs if isinstance(j, tuple) and j[0] == "Trans"), None)
                recs = [(j, q) for j, q in recs if (j[0] if isinstance(j, tuple) else s.name(j)) != "Trans"]
                a = old[1:] if old else ([(len(tk) << 16) | 0x309], [bytes(1 if x else 0 for x in tv)], [pk(tk)])
                recs.append((("Trans", a[0] + [(len(fs) << 16) | 0x309], a[1] + [on], a[2] + [pk(fs)]), None))
                lm_copies[i] = lm_copies.get(i, [(1.0, 1.0, 1.0)]) + ["cast"]
                print("    %s: casts a shadow, keys %s" % (s.name(i), " ".join("%d:%d" % x for x in zip(fs, on))))
        if c == "uShadow":                             # Cine9 2026-12-23 (see SHADOW_DEMOS)
            recs = [(x, None) for x in shadow_fields(s, i)]
        newidx[i] = pos
        copies = len(SHADOW_LODS) if c == "uShadow" else len(fx_copies[i]) if i in fx_copies else len(lm_copies[i]) if i in lm_copies else \
            parts_of(i) + (1 if i in freeze_copy else 0)
        if s.cls(i) == "uToneMapFilter" and name in HOT_BLOOM:   # Room1 2026-12-22
            copies = 2
        pos += copies * (1 + sum(1 + (len(k) if k else 0) for _, k in recs))
        plan.append((i, recs, copies))

    def at(vals, frames, f, default):   # Cine2 2026-11-08: a keyed value at frame f (step)
        v = default
        for x, k in zip(vals or [], frames or []):
            if k <= f:
                v = x
        return v

    def emit_field(j, owner, ctx=None):
        t = s.ttype(j)
        kind = s.recs[j][0]
        keys = s.d[s.recs[j][4]:s.recs[j][4] + 4 * s.count(j)] if s.recs[j][4] else b""
        vals = s.values_raw(j)
        if t == 0xA:                                   # record index
            vv = []
            for k in range(s.count(j)):
                v = struct.unpack_from("<i", vals, 4 * k)[0]
                vv.append(newidx.get(v, 0) if v else 0)
            vals = struct.pack("<%di" % len(vv), *vv)
        elif t == 0xB:                                 # resource
            kind = (kind & 0xFFFF00FF) | 0x8000
            vv = []
            kf = [x & 0xFFFFFF for x in s.keys(j)] or [0]
            for kk, v in enumerate(s.values(j)):
                if v is None:
                    vv.append(0)
                    continue
                if fx_keygroups[0] is not None and s.name(j) == "mpSetDataList":
                    fx_recgroup[0] = group_at(fx_keygroups[0], kf[min(kk, len(kf) - 1)])   # Cine3 2026-11-24
                m = map_res(v[0], v[1], s.cls(s.recs[j][1]) if s.ttype(s.recs[j][1]) in (2, 3) else "")
                vv.append(w.res(*m) if m else 0)
            vals = struct.pack("<%dI" % len(vv), *vv)
        nm, oc = s.name(j), s.cls(s.recs[j][1]) if s.ttype(s.recs[j][1]) in (2, 3) else s.cls(s.recs[s.recs[j][1]][1])
        if t == 6 and nm in ("mLightGroup", "mGroup"):
            vv = [lp2_light_group(v) for v in s.values(j)]   # Cine2 2026-11-07
            if SKY_UNLIT and nm == "mLightGroup" and s.ttype(s.recs[j][1]) in (2, 3):   # Cine9 2026-12-22 (SKY_UNLIT)
                sm, _ = s.field(s.recs[j][1], "mpModel")
                if any(isinstance(v, tuple) and v[1].lower().endswith("sky") for v in sm or []):
                    vv = [0] * len(vv)
            vals = struct.pack("<%di" % len(vv), *vv)
        elif t == 7 and oc == "uInfiniteLight" and nm == "mDir" and DEMO_LIGHT_DIR_SIGN != 1:
            # Cine2 2026-11-08: LP1's demo light directions already point toward the light, as LP2's (and as env_mod
            # found for LP1's sun). Negating them swapped front and back lights: d11x00 f1633 Luka lit from behind
            # (hm_bakc_Light as the key, half the face black) instead of from the front as in LP1.
            vals = b"".join(struct.pack("<4f", -a, -b, -c, d) for a, b, c, d in s.values(j))
        elif t == 7 and oc == "uPointLight" and nm == "mColor":   # Room1 2026-12-22 (POINT_LIGHT)
            vals = b"".join(struct.pack("<4f", *([c * POINT_LIGHT_K for c in v[:3]] + [LIGHT_ALPHA])) for v in s.values(j))
        elif t == 7 and oc in ("uInfiniteLight", "uHemiSphereLight") and nm in ("mColor", "mRevColor"):
            vals = b"".join(struct.pack("<4f", a * LIGHT_SCALE, b * LIGHT_SCALE, c * LIGHT_SCALE, LIGHT_ALPHA)
                            for a, b, c, d in s.values(j))
            if oc == "uInfiniteLight" and nm == "mColor" and LIGHT_ATTR:   # Cine11 2026-12-04 (see LIGHT_ATTR)
                obj = s.recs[j][1]
                av, af = s.field(obj, "mAttr")
                dv, df = s.field(obj, "mDiffuseFactor")
                fr = [x & 0xFFFFFF for x in s.keys(j)] or [0]
                out = []
                for (a, b, c, d), f in zip(s.values(j), fr):
                    at_ = at(av, af, f, 0)
                    k = 1.0
                    if at_ & 8:
                        dd = at(dv, df, f, d) if dv else d
                        k = (1.0 + dd) / 2.0
                    elif at_ & 2:
                        k = ATTR2_K   # End11 2026-12-22 (was 0.5, see ATTR2_K)
                    out.append(struct.pack("<4f", a * LIGHT_SCALE * k, b * LIGHT_SCALE * k, c * LIGHT_SCALE * k, LIGHT_ALPHA))
                vals = b"".join(out)
        elif t == 8 and oc == "uInfiniteLight" and nm == "mDiffuseFactor" and LIGHT_ATTR:   # Cine11 2026-12-04
            av, af = s.field(s.recs[j][1], "mAttr")
            fr = [x & 0xFFFFFF for x in s.keys(j)] or [0]
            vals = struct.pack("<%df" % len(fr), *[(2.0 * v / (1.0 + v)) if at(av, af, f, 0) & 8 else v
                                                   for v, f in zip(s.values(j), fr)])
        if oc == "uToneMapFilter" and nm in ("mBloomColor", "mBloomThreshold"):   # Cine2 2026-11-08
            obj = s.recs[j][1]
            fr = [x & 0xFFFFFF for x in s.keys(j)] or [0]
            bloom_rule = BLOOM_OFFSET_GAIN > 0 and name not in BLOOM_GAIN_DEMO   # Room1 2026-12-22
            if nm == "mBloomColor":
                sc, scf = s.field(obj, "BloomScale")
                en, enf = s.field(obj, "EnableBloom")
                of, off = s.field(obj, "mBloomOffset")   # Fog 2026-11-24
                def gain(f):
                    return BLOOM_OFFSET_GAIN / max(1.0, at(of, off, f, 20.0)) if bloom_rule else BLOOM_GAIN_DEMO.get(name, BLOOM_GAIN)
                cv = list(s.values(j))
                hot = HOT_BLOOM[name] if cur_part[0] == 1 and name in HOT_BLOOM else None   # Room1 2026-12-22: the second filter
                th, thf = s.field(obj, "mBloomThreshold")
                extra = sorted({f for t_, f_ in ((en, enf), (sc, scf)) + (((of, off),) if bloom_rule else ()) + (((th, thf),) if hot else ()) if t_ for f in f_} |
                               ({f for ab in HOT_BLOOM_OFF.get(name, ()) for f in ab} if hot else set()) - set(fr)) if BLOOM_ENABLE_KEYS and keys else []
                if extra:   # Cine9 2026-12-22 (m01-CS28): d22x01 keys the colour once (f0) and EnableBloom 1 / 0 / 1 at
                    # f0 / 397 / 515: without keys of its own our bloom stayed on and turned the ice spikes and the
                    # floor into one white block. Step keys at every EnableBloom / BloomScale change
                    kr = dict(zip(fr, struct.unpack("<%dI" % len(fr), keys)))
                    cv = [at(cv, fr, f, cv[0]) for f in sorted(fr + extra)]
                    fr = sorted(fr + extra)
                    keys = struct.pack("<%dI" % len(fr), *[kr.get(f, f) for f in fr])
                    kind = (kind & 0xFFFF) | len(fr) << 16   # the record's key count
                vals = b"".join(struct.pack("<4f", *([c * at(sc, scf, f, 1.0) * gain(f) * (1 if at(en, enf, f, 1) else 0)
                                                      for c in v[:3]] + [0.0])) for v, f in zip(cv, fr))
                if hot:
                    vals = b"".join(struct.pack("<4f", *([hot[1] if at(en, enf, f, 1) and not at(th, thf, f, 0.0)
                                                              and not any(a <= f < b for a, b in HOT_BLOOM_OFF.get(name, ())) else 0.0] * 3 + [0.0])) for f in fr)
            elif cur_part[0] == 1 and name in HOT_BLOOM:
                vals = struct.pack("<%df" % len(fr), *[HOT_BLOOM[name][0]] * len(fr))
            else:
                vals = struct.pack("<%df" % len(fr), *[v * BLOOM_T_SCALE + (BLOOM_OFFSET_T if bloom_rule else BLOOM_T_ADD)
                                                       for v in s.values(j)])
        if oc == "uImagePlaneFilter" and nm in ("mpTexture", "mPos", "mScale") and placed:   # Cine2 2026-11-08
            obj = s.recs[j][1]
            fr = [x & 0xFFFFFF for x in s.keys(j)] or [0]
            if any((obj, f) in placed for f in fr):
                if nm == "mpTexture":
                    vv = list(struct.unpack("<%dI" % len(fr), vals))
                    for k, f in enumerate(fr):
                        if (obj, f) in placed:
                            vv[k] = w.res("rTexture", placed[(obj, f)])
                    vals = struct.pack("<%dI" % len(vv), *vv)
                else:
                    full = (0.0, 0.0, 1.0, 1.0) if nm == "mPos" else (1.0, 1.0, 0.0, 0.0)
                    vals = b"".join(struct.pack("<4f", *(full if (obj, f) in placed else v)) for v, f in zip(s.values(j), fr))
        if oc == "uImagePlaneFilter" and nm == "mColor" and t == 7 and FADE_GAMMA > 0 and keys:   # End12 (FADE_GAMMA)
            sk, sv = list(s.keys(j)), list(s.values(j))
            if sv and all(abs(c) < 1e-6 for v in sv for c in v[:3]):
                g = 1.0 / FADE_GAMMA
                fa = lambda a: 1.0 - max(0.0, 1.0 - a) ** g
                pk, pv = [], []
                for n, (k, v) in enumerate(zip(sk, sv)):
                    if n and k >> 24 and abs(v[3] - sv[n - 1][3]) > 1e-6:   # interpolated stretch: LP1 linear in alpha
                        f0, f1 = sk[n - 1] & 0xFFFFFF, k & 0xFFFFFF
                        for f in range(f0 + FADE_STEP, f1, FADE_STEP):
                            a = sv[n - 1][3] + (v[3] - sv[n - 1][3]) * (f - f0) / float(f1 - f0)
                            pk.append(f | (k & 0xFF000000)); pv.append((0.0, 0.0, 0.0, fa(a)))
                    pk.append(k); pv.append((v[0], v[1], v[2], fa(v[3])))
                kind = (kind & 0xFFFF) | (len(pk) << 16)
                keys = struct.pack("<%dI" % len(pk), *pk)
                vals = b"".join(struct.pack("<4f", *v) for v in pv)
        if oc == "uDOFFilter" and DOF_COUNT and nm == "mBlurSize":   # Room1 2026-12-22 (see DOF_COUNT): the count's keys
            cj = next((q for q in s.children(s.recs[j][1]) if s.name(q) == "mBlurCount"), None)
            if cj is not None and s.keys(cj):
                size, fr = s.values(j)[0] * DOF_COUNT, list(s.keys(cj))
                kind = (kind & 0xFFFF) | len(fr) << 16
                keys = struct.pack("<%dI" % len(fr), *[x & 0xFFFFFF for x in fr])
                vals = struct.pack("<%df" % len(fr), *[size * max(1, v) for v in s.values(cj)])
        nm = RENAME.get((ctx or oc, nm), nm)   # Cine2 2026-11-08
        return w.add(kind, owner, nm, s.recs[j][3], keys, vals)

    def emit_emitter_sets(j, owner, gf, tf=None, ctx="emitter", group_keys=True):
        """Cine3 2026-11-24: an actor mEffectEmitter's mpSetDataList with the instance group of each moment. LP1's
        emitter group keys its mGroupNo apart from its set (d22x02 ae04: set 055 from 216, groups 1 / 2 / 4 at 216 /
        219 / 245; ae01: set 182 from 2274, groups 2 / 1 / 2): each emission keeps the instances of the group it is
        made with (LP1 0x004D7EB0). The list gets a key at every group change while a set is on, naming the set's
        file for that group (<set>_g<g>, _gn, or none); keys that would repeat the list before them are left out.
        Also used for effect records (ctx = their class, group_keys False: the group of each set key) with tf = their
        Trans track (LP1FX_TRANS_SETS): while Trans is 0 the list is none (LP2 kept emitting a set LP1 has switched
        off, d22x06 efc-kaminari02: set 52_s from 0 under Trans 0 until 804)."""
        sk = s.keys(j)
        sv = s.values(j)
        sframes = {x & 0xFFFFFF for x in sk}
        extra = set(gf[1] or []) if gf and group_keys else set()
        if tf and tf[0]:
            extra |= set(tf[1] or [])
        pts = []
        rg0 = fx_recgroup[0]
        for f in sorted(sframes | extra):
            v, flag = None, 0
            for x, kk in zip(sv, sk):
                if (kk & 0xFFFFFF) <= f:
                    v, flag = x, kk & 0xFF000000
            if f not in sframes and not isinstance(v, tuple):
                continue
            on = True
            if tf and tf[0]:
                tv = 1
                for x, kk in zip(tf[0], tf[1]):
                    if kk <= f:
                        tv = x
                on = bool(tv)
            if gf:
                fkey = f
                if not group_keys:      # records: the group of the set key at or before f
                    fkey = max([k for k in sframes if k <= f] or [f])
                fx_recgroup[0] = group_at(gf, fkey)
            m = map_res(v[0], v[1], "") if isinstance(v, tuple) and on else None
            fx_recgroup[0] = rg0
            ref = w.res(*m) if m else 0
            if pts and f not in sframes and pts[-1][1] == ref:
                continue
            if pts and pts[-1][0] & 0xFFFFFF == f:
                pts[-1] = (f | flag, ref)
                continue
            pts.append((f | flag, ref))
        kind = (s.recs[j][0] & 0xFFFF00FF & 0xFFFF) | 0x8000 | (len(pts) << 16)
        return w.add(kind, owner, RENAME.get((ctx, s.name(j)), s.name(j)), s.recs[j][3],
                     struct.pack("<%dI" % len(pts), *[p[0] for p in pts]),
                     struct.pack("<%dI" % len(pts), *[p[1] for p in pts]))

    # Cine2 2026-11-08 (audit: d70000's "Two weeks later...." tiled over the whole screen): LP2's image plane draws a
    # full-screen quad and maps the picture with its UVs scaled by 1 / mScale (wrapping), so a picture LP1 placed small
    # (mScale < 1) repeats. LP1 shows one copy, exactly where one of LP2's copies lands: centre (0.5 + mPos.x,
    # 0.5 + mPos.y / mScale.y), size mScale (measured on d70000 f3281, the only such key in Missions 0/1). The picture
    # is baked into a full-screen texture at that place and the key gets mPos (0, 0) / mScale (1, 1).
    placed = {}
    for i in keep:
        if s.cls(i) != "uImagePlaneFilter":
            continue
        tv, tf = s.field(i, "mpTexture")
        pv, pf = s.field(i, "mPos")
        sv, sf = s.field(i, "mScale")
        for v, f in zip(tv or [], tf or []):
            if not isinstance(v, tuple):
                continue
            sc = at(sv, sf, f, (1.0, 1.0, 0.0, 0.0))
            ps = at(pv, pf, f, (0.0, 0.0, 1.0, 1.0))
            if sc[0] >= 0.999 and sc[1] >= 0.999 or sc[0] <= 0 or sc[1] <= 0:
                continue
            data = src.get(v[1], b"TEX\0")
            if data is None:
                continue
            import lp1_tex
            base = v[1].split(B)[-1]
            tex = lp1_tex.convert(data, base)[0]
            hd = lp1_tex.parse_lp2(tex)
            if hd["format"] != 39 or hd["mips"] != 1:
                print("    image plane %s: %s is placed small but not plain 32-bit: left tiled" % (s.name(i), base))
                continue
            sw, sh = hd["w"], hd["h"]
            pix = tex[struct.unpack_from("<I", tex, 0x14)[0]:]
            W, H = 1024, 512
            canvas = bytearray(b"\0\0\0\xff" * (W * H))
            x0 = 0.5 + ps[0] - sc[0] / 2
            y0 = 0.5 + ps[1] / sc[1] - sc[1] / 2
            for y in range(H):
                v0 = ((y + 0.5) / H - y0) / sc[1]
                if not 0.0 <= v0 < 1.0:
                    continue
                sy = int(v0 * sh)
                for x in range(W):
                    u0 = ((x + 0.5) / W - x0) / sc[0]
                    if 0.0 <= u0 < 1.0:
                        o = (sy * sw + int(u0 * sw)) * 4
                        canvas[(y * W + x) * 4:(y * W + x) * 4 + 4] = pix[o:o + 4]
            hdr = bytearray(tex[:0x18])
            b2, c2 = struct.unpack_from("<II", hdr, 8)
            struct.pack_into("<II", hdr, 8, (b2 & 0x1FFFF) | (W << 17), (c2 & ~0x1FFF) | H)
            struct.pack_into("<I", hdr, 0x14, 0x18)
            pname = base + "_placed"
            files[os.path.join(out_dir, pname + ".tex")] = bytes(hdr) + bytes(canvas)
            placed[(i, f)] = rel + pname
            if ("rTexture", rel + pname) not in preload_tex:
                preload_tex.append(("rTexture", rel + pname))
            print("    image plane %s frame %d: %s placed at %.3f,%.3f size %.3f x %.3f (baked full screen)" % (
                s.name(i), f, base, x0, y0, sc[0], sc[1]))

    for i, recs, copies in plan:
        for cp in range(copies):
            cur_part[0] = cp
            freeze_part[0] = freeze_copy.get(i)   # Cine8 2026-11-26
            lm_scales[0] = lm_copies.get(i)       # Room1 2026-12-22
            fx_group[0] = fx_copies[i][cp] if i in fx_copies else None
            fx_recgroup[0] = None if KEY_GROUPS else rec_group(i)
            fx_keygroups[0] = s.field(i, "mGroupNo") if KEY_GROUPS and s.cls(i) in EFFECT_CLASSES else None
            c = s.cls(i)
            lp2c = CLASS_MAP[c]
            line = s.recs[i][1]
            kind = s.recs[i][0]
            mv, _ = s.field(i, "mpModel")
            if mv and isinstance(mv[0], tuple) and mv[0][1].lower().startswith("scr" + B):
                line = 16    # Cine2 2026-11-06: scenery sets on LP2 line 9 (d22x06's s221 draws there; on 8 s700 never did)
            idx = w.add(kind, 0 if s.ttype(i) == 3 else LINE_MAP.get(line, 8),
                        s.name(i) + ("_p%d" % (cp + 1) if cp else ""), mtlib.type_id(lp2c))
            assert cp or idx == newidx[i], (s.name(i), idx, newidx[i])
            report["objects"].append("%s (%s -> %s)" % (s.name(i), c, lp2c) + (" part %d" % (cp + 1) if cp else ""))
            for j, kids in recs:
                if isinstance(j, tuple):
                    w.add(j[1][cp] if isinstance(j[1], list) else j[1], idx, j[0], 0,
                          (j[3][cp] if isinstance(j[3], list) else j[3]) if len(j) > 3 else struct.pack("<I", 0),
                          j[2][cp] if isinstance(j[2], list) else j[2])
                elif kids is None and c in EFFECT_CLASSES and s.name(j) == "mpSetDataList" and (KEY_GROUPS or TRANS_SETS):
                    # Cine3 2026-11-24: per-key groups + Trans as the set list (emit_emitter_sets)
                    emit_emitter_sets(j, idx, s.field(i, "mGroupNo") if KEY_GROUPS else None,
                                      s.field(i, "Trans") if TRANS_SETS else None, c, False)
                elif kids is None:
                    emit_field(j, idx)
                else:
                    g = w.add(s.recs[j][0], idx, s.name(j), s.recs[j][3])
                    for k in kids:
                        emit_field(k, g)
        cur_part[0] = 0
        lm_scales[0] = None
        freeze_part[0] = None
        fx_group[0] = None
        fx_recgroup[0] = None
        fx_keygroups[0] = None
    for i in keep:                                     # Cine9 2026-12-23: how dark the shadow is, per cut
        if s.cls(i) == "uShadow":
            e = w.add(s.recs[i][0], 8, "ShadowAmbient", mtlib.type_id("uAmbientLight"))
            for f in shadow_ambient_fields(s, i):
                w.add(f[1], e, f[0], 0, f[3], f[2])
    if DEMO_FX:   # Cine2 2026-11-08: an actor's mEffectEmitter groups as uPlanetEffectEmitter records parented to it
        rkind = next((s.recs[j][0] & 0xFFFF for j in range(s.n) if s.ttype(j) == 0xA), 0x0A) | 0x10000
        n_em = 0
        em_sets = set()   # Puff 2026-11-24: sets on actor emitters (lp1_demo_fx gives their elements their own joints)
        for i in keep:
            for g in s.children(i):
                if s.ttype(g) != 5 or s.name(g) != "mEffectEmitter":
                    continue
                kids = [k for k in s.children(g) if s.name(k) in EMITTER_FIELDS]
                sv = [v for k in kids if s.name(k) == "mpSetDataList" for v in s.values(k)]
                em_sets.update(v[1] for v in sv if isinstance(v, tuple))   # Puff 2026-11-24
                if not any(isinstance(v, tuple) and map_res(v[0], v[1], "") for v in sv):
                    report["dropped"].append("%s emitter %d (effect sets not converted yet)" % (s.name(i), s.recs[g][3]))
                    continue
                e = w.add(s.recs[i][0], 9, "%s_fx%d" % (s.name(i), s.recs[g][3]), mtlib.type_id("uPlanetEffectEmitter"))
                w.add(rkind, e, "mpParent", 0, struct.pack("<I", 0), struct.pack("<i", newidx[i]))
                gk = next((k for k in s.children(g) if s.name(k) == "mGroupNo"), None)
                gf = (s.values(gk), [x & 0xFFFFFF for x in s.keys(gk)]) if KEY_GROUPS and gk is not None else None
                pk = next((k for k in s.children(g) if s.name(k) == "mPosType"), None)   # Doors1 2026-12-24 (EMIT_WORLD)
                pv, pf = (list(s.values(pk)), [x & 0xFFFFFF for x in s.keys(pk)] or [0]) if pk is not None else ([0], [0])
                world = (name in EMIT_WORLD or "*" in EMIT_WORLD) and not all(pv)
                if world:
                    w.add(0x00010606 if pk is None else s.recs[pk][0], e, "mParentConstType", 0,
                          struct.pack("<%dI" % len(pf), *pf), struct.pack("<%di" % len(pv), *[0 if v else 2 for v in pv]))
                    report["world_emitters"] = report.get("world_emitters", 0) + 1
                for k in kids:
                    if gf and s.name(k) == "mpSetDataList":
                        emit_emitter_sets(k, e, gf)
                    elif world and s.name(k) == "mJointOfs":   # halved where LP2 adds it twice
                        kf = [x & 0xFFFFFF for x in s.keys(k)] or [0]
                        w.add(s.recs[k][0], e, "mOfs", s.recs[k][3], s.d[s.recs[k][4]:s.recs[k][4] + 4 * s.count(k)] if s.recs[k][4] else b"",
                              b"".join(struct.pack("<4f", *([c * (1.0 if at(pv, pf, f, 0) else 0.5) for c in v[:3]] + [v[3]]))
                                       for v, f in zip(s.values(k), kf)))
                    else:
                        emit_field(k, e, "emitter")
                if s.name(i).lower() in EMITTER_JOINT0 and not any(s.name(k) == "mJointNo" for k in kids):
                    w.add(0x00010606, e, "mParentNo", 0, struct.pack("<I", 0), struct.pack("<i", 0))   # End10
                n_em += 1
                report["objects"].append("%s emitter %d (mEffectEmitter -> uPlanetEffectEmitter)" % (s.name(i), s.recs[g][3]))
        if n_em:
            print("    %d effect emitters" % n_em)
        files[os.path.join(out_dir, "fx_emitter_sets.txt")] = ("".join(x + "\n" for x in sorted(em_sets))).encode("latin1")   # Puff 2026-11-24
    sdl = w.save()
    files[os.path.join(out_dir, name + ".sdl")] = sdl
    # ---- subtitles: uPublicReq with mReqId 0 (LP1 message request: mParam[0] = msg_eng_01 number, shown while mIsSet)
    subs = []
    for i in s.objects():
        if s.cls(i) != "uPublicReq":
            continue
        req, _ = s.field(i, "mReqId")
        if not req or req[0] != 0:
            continue
        isset, fr = s.field(i, "mIsSet")
        msg, mfr = s.field(i, "mParam[0]")
        if not isset:
            continue
        for k, (v, f) in enumerate(zip(isset, fr)):
            if not v:
                continue
            end = fr[k + 1] if k + 1 < len(fr) else s.frames
            no = msg[0]
            for mv, mf in zip(msg or [], mfr or []):
                if mf <= f:
                    no = mv
            subs.append(dict(on=f, off=end, msg=no, text=cutscene_line(no) or ""))
    subs.sort(key=lambda x: x["on"])
    # ---- soundtrack: uBgmCtrl's stream request soundN\bgm\<name> -> lpc\demo\<name>\<name>.stq (request 10 = play,
    # 2 = stop), Ogg copied unchanged (lp1_voice.py does the same for LP1's results theme)
    audio = None
    try:
        audio = build_audio(src, name, out_dir, rel, files)
    except Exception as ex:                            # noqa: BLE001
        print("    soundtrack not converted:", ex)
    # ---- camera cuts (for the 16:9 fallback list and the door)
    cuts, cfr = None, None
    for i in s.objects():
        if s.cls(i) == "uMotionCamera":
            cuts, cfr = s.field(i, "mCut")
    seen, plist = set(), []
    for x in preload_tex + preload:
        if x not in seen:
            seen.add(x)
            plist.append(list(x))
    js = dict(name=name, frames=s.frames, seconds=round(s.frames / FPS, 2), sdl=rel + name, preload=plist, subtitles=subs, audio=audio,
              cuts=[dict(frame=f, cut=c) for c, f in zip(cuts or [], cfr or [])], line=8,
              objects=report["objects"], dropped=report["dropped"], source=report["source"],
              hide_scenery=bool(report["scenery"]) or any("model scr" in x for x in report["dropped"]),
              scenery=report["scenery"],
              own_filters=sorted({CLASS_MAP[s.cls(i)] for i in keep} & {"uDOFFilter", "uBloomFilter"}),   # Cine2 2026-11-08
              narrow_cuts=NARROW_CUTS.get(name, []),   # Cine9 2026-11-29 (see NARROW_CUTS)
              fx_sets=sorted(fx_sets),   # own scenery, converted or not (d11x00 / d70000: s700): the stage's goes
              sub_schedulers=[dict(sdl=p, records=n) for p, n in report.get("sub_schedulers", [])])   # End13 (SUB_SCHEDULERS)
    files[os.path.join(out_dir, "demo.json")] = json.dumps(js, indent=1).encode("utf-8")
    # Cine2 2026-11-08: for Flake4's effects converter: one LP1 set path per line -> lpc\fx\demo\<demo>\<set>.efl
    files[os.path.join(out_dir, "fx_sets.txt")] = ("".join(x + "\n" for x in sorted(fx_sets))).encode("latin1")
    # Cine2 2026-11-07: LP1's grade of this cut-scene (lp1_demo_look.json: tone curves fitted on matched LP1 / ours
    # frames, work\scratch\cine2\fit_demo_look.py) as lp1_look.txt (lp1_look.py's format); lp1_interior.cpp uses it
    # instead of the stage's look while the demo plays (LP1's cut-scenes are much bluer and brighter than ours)
    # Cine8 2026-11-26: + LP1's own level correct per frame (lp1_demo_grade.py; the fitted curves stay as a fallback)
    import lp1_demo_grade
    look = lp1_demo_grade.look_text(name)
    if look:
        files[os.path.join(out_dir, "lp1_look.txt")] = look.encode("ascii")
    for p, d in files.items():
        write(p, d)
    report["files"] = len(files)
    report["seconds"] = round(time.time() - t0, 1)
    print("%s: %d frames (%.1f s), %d objects kept, %d dropped, %d subtitles, audio %s, %d files, %.1f s" % (
        name, s.frames, s.frames / FPS, len(report["objects"]), len(report["dropped"]), len(subs),
        "yes" if audio else "no", len(files), time.time() - t0))
    return report


def build_audio(src, name, out_dir, rel, files):
    import lp1_sound as S
    from lp1_sound_strq import Strq
    q = None
    d = src.get("soundN" + B + "bgm" + B + name, b"STRQ")
    if d is None:
        return None
    q = Strq(d)
    sname, size, samples, ch, ls, le = q.streams[0]
    ogg = src.get(sname, b"OggS")
    if ogg is None:
        return None
    play_t, stop_t = S.templates()
    s = Strq()
    s.version = 22
    s.streams.append([rel + name, len(ogg), samples, ch, -1, -1])   # no loop: a cut-scene plays once
    s.sections = [S.stop_section(stop_t, 2, -1), S.play_section(play_t, 10, 0, 50, fade_ms=0)]
    data = s.save()
    files[os.path.join(out_dir, name + ".stq")] = data
    files[os.path.join(out_dir, name + ".sngw")] = ogg
    return dict(stq=rel + name, play=10, stop=2, seconds=round(samples / 48000.0, 2), lp1_loop=[ls, le],
                lp1_stream=sname)


def missing_sources(game, names):
    """Room1 2026-12-23: what a build reads beside its output and doesn't find (a build without it drops the scenery and
    effect objects with exit 0: d22x06 kept 32 objects instead of 81). [] = complete."""
    bad = [] if os.path.isdir(os.path.join(game, "lpc", "scr")) else [os.path.join(game, "lpc", "scr")]
    if DEMO_FX:
        bad += [p for p in (os.path.join(game, "lpc", "fx", "demo", n, "fx.txt") for n in names) if not os.path.exists(p)]
    return bad


def main(argv):
    if not argv or argv[0] == "list":
        for n in MISSION0:
            print(n, demo_arcs(n))
        return 0
    if argv[0] == "dump":
        dump(argv[1])
        return 0
    if argv[0] == "build":
        global GAME, OUT
        names = argv[1:]
        if "--out" in names:   # Cine2 2026-11-06: build into a game copy's nativePC (game\<copy>; new files replace links)
            k = names.index("--out")
            copy = names[k + 1]
            if os.path.isabs(copy):
                # Cine8 2026-11-26: the merge train's data folder (<copy>\nativePC\lpc-train-data, lpc layout): the
                # demo's files go there, the copy's own nativePC is read (effect lists, scenery)
                chris = os.path.join(mtlib.ROOT, "game", "LP2") + os.sep
                assert not os.path.abspath(copy).lower().startswith(chris.lower()), "--out never into game\\LP2"
                GAME = os.path.dirname(os.path.abspath(copy))
                OUT = os.path.join(os.path.abspath(copy), "demo")
            else:
                assert copy != "LP2" and copy.startswith("LP2"), "--out takes a test copy (LP2b..LP2z) or a folder"
                GAME = os.path.join(mtlib.ROOT, "game", copy, "nativePC")
                OUT = os.path.join(GAME, "lpc", "demo")
            names = names[:k] + names[k + 2:]
        names = names or [n for n in MISSION0 if demo_arcs(n)]
        if "--out" in argv:
            bad = missing_sources(GAME, names)
            if bad and os.environ.get("LP1DEMO_BARE") != "1":
                print("lp1_demo: nothing built: the converted scenery / effects this build reads are not beside the output:")
                for b in bad:
                    print("   missing", b)
                print("--out takes a test copy (LP2o) or a folder inside a copy's nativePC (game\\LP2o\\nativePC\\lpc-train-data);"
                      " LP1DEMO_BARE=1 builds without them (a first build, before lp1_demo_fx.py).")
                return 2
        models = {}
        reps = {}
        for n in names:
            if os.path.exists(STOP):
                print("STOP file: stopping before", n)
                break
            reps[n] = build(n, models)
        rp = os.path.join(mtlib.WORK, "scratch", "cine", "build_report.json")
        os.makedirs(os.path.dirname(rp), exist_ok=True)
        with open(rp, "w") as f:
            json.dump(dict(demos=reps, models=models), f, indent=1)
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
