r"""LP1 unit sounds for our LP1 stages (Sound5, 2026-11-26; parity m01-AU07 / AU09, s223-AU10): footsteps, the
class banks a unit's motions ask for, LP1's floor materials. Python 3 stdlib only.

    python work\lp1-port\lp1_unitsfx.py [--out <game copy>\nativePC\lpc] [stage ...]   (default s223 s104 s111)
    python work\lp1-port\lp1_unitsfx.py --info s223                                   (what LP1 has, no files)

What LP1 does (LostPlanetDX10.exe; names in work\function-map\lp1_names.csv):
  * Footsteps. uCharacter's foot check 0x00715A80 (per foot joint, LP2's twin uHuman::vfunc_236 0x00C76760) finds the
    foot on the ground (0x0070FB00: 50 cm up / 15 cm down from the foot) and the floor MATERIAL with a Havok ray from
    10 cm above to 100 cm below the contact (0x00661930 / 0x00661760). The stage's Havok mesh (havokdata\havNNN) has
    no materials; they sit in a second resource of the same name, havokdata\havsNNN (type 0x5435D27B): one u32 per
    mesh triangle, low byte = material number. Then 0x00690CF0(unit, joint, material) plays two SEs at the foot
    (type 1 sub 2 = attached to the joint), each at volume 0.8:
      - the unit kind's FOOT bank (MT_FOOT_*): request (local player ? 2 : 0) | (joint id 3 ? 1 : 0), local player
        = uFighter::vfunc_382 0x00718BA0 (unit +0x14 / +0x15 / +0x16 = 1 / 0 / 2; LP2 +0x18..+0x1A);
      - the stage's MATERIAL bank for that number (ScrList mType 9 rows with para 2, para2 = material number:
        s223 3 MT_METAL, 0 MT_SNOW, 2 MT_CONC, 6 MT_GLASS): request 0x10 + the same 0..3.
    Those requests are random sets (request kind 4 -> DNRS set): MT_FOOT_HM41 0 = 23 / 24 (50 / 50), ...
  * Motion SEs. uCharacter::vfunc_44 0x006FFFF0 -> 0x0068DDF0: each event bit 16..31 that turns on in the motion's
    event group 1 (LMT motion +0x78: 32 u16 ids + runs) looks up the exe's table 0x00C6B8C8 (3 bytes per id: SE slot
    | volume index << 4, request, joint | 0x80 = at the joint's position, else attached) and plays the class's SE
    slot (unit +0xB80 -> +4 -> +0x64[slot]: uHm41 slot 0 HM_4100, 3 HM_COMMON_00; Wayne 0 HM_0000, 3 HM_COMMON_00).
    hm00_motion's walk / run cycles (4..6, 8..10) ask for slot 0 request 128 within one frame of each foot-down
    (group 1 bits 0 / 1). HM_4100 has no request 128 and HM_0000's 128 is kind 0: in LP1 that request is SILENT
    (the cue log still lists it: 218 x HM_4100 128 on a s223 tour). We ask for it the same way (same cue rows, same
    silence).
  * DNRS (rSoundRandom) is the same format in both games (v2, 140-byte sets: -1, index, 16 x (request, weight %)).
    LP2 picks a set through an SREQ request of kind 4 (+0x34 = set index; 0x005789B0 / 0x0057D5A0) and needs the
    .srd in the cache first (the SREQ loader asks with flag 0x80): the DLL loads .spc, .srd, then .srq.

Writes (new files only) under <out>\<stage>\sound\:
  unit\<BANK>.spc / .srd / .srq   LP1 banks as 3D LP2 banks (lp1_hivesound.py's template; kind-4 requests kept)
  floormat.bin                    LP1 Havok mesh triangles + material byte on a 4 m grid (format below)
  unitsfx.txt                     banks, classes, materials, step request (read by src\lp1\lp1_unitsfx.cpp)
floormat.bin: 'LPFM', u32 1, u32 nvert, u32 ntri, f32 x0, f32 z0, f32 cell, u32 nx, u32 nz, then f32 xyz[nvert] (cm),
  u32 a, b, c, material [ntri], u32 cellStart[nx * nz + 1], u32 tri[...] (triangles overlapping each cell).
"""
import argparse, collections, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_sound_fmt as F  # noqa: E402
import lp1_hivesound as HS  # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
EXE = os.path.join(SRC1, "LostPlanetDX10.exe")
STOP = os.path.join(mtlib.WORK, "STOP")
B = chr(92)
T_HAVS = 0x5435D27B          # LP1 havokdata\havsNNN (per-triangle material words)
CELL = 400.0                 # floormat grid cell, cm
VOICE_LIMIT = 4              # request +0x18: voices of one request at once (the template's 1 cuts a squad's steps)

# stage -> archives to search (stage first, then its mission archive, then core_eng), the classes LP1 places there
STAGES = {"s223": dict(arcs=("s223", "m00_s220"), classes=("player", "uHm41")),
          "s104": dict(arcs=("s104", "m10_s100"), classes=("player",)),
          "s111": dict(arcs=("s111", "m10_s110"), classes=("player",))}
CORE = "core_eng"
# LP1 class -> SE slot 0 bank, slot 3 bank, foot bank (class loaders 0x008230B0 Wayne, 0x0082A390 uHm41)
CLASSES = {"player": dict(se0="HM" + B + "HM_0000" + B + "HM_0000", se3="HM_COMMON" + B + "HM_COMMON_00" + B + "HM_COMMON_00",
                          foot="MT_FOOT" + B + "MT_FOOT_BOOTS" + B + "MT_FOOT_BOOTS"),
           "uHm41": dict(se0="HM" + B + "HM_4100" + B + "HM_4100", se3="HM_COMMON" + B + "HM_COMMON_00" + B + "HM_COMMON_00",
                         foot="MT_FOOT" + B + "MT_FOOT_HM41" + B + "MT_FOOT_HM41")}
MOTION = "motion" + B + "hm" + B + "hm00" + B + "hm00_motion"   # both classes' motion slot 0
# Sound6 2026-11-26: Akrid classes whose motion SEs ours plays from LP1's own tables (playMotionSe 0x0068DDF0): LP1
# class -> (unit type word >> 16 in ours, motion list, SE slot 0 bank; slot 3 is AK_COMMON_00 for all of them: class
# loaders 0x00728C10 uAk00, 0x00735750 uAk01, 0x00757EB0 uAk09, 0x00763DF0 uAk0B, 0x0076D1C0 uAk0D, 0x0076E150 uAk0E,
# 0x00773910 uAk10, 0x0079F610 uAk15). Ours plays LP1's motion numbers on these bodies: LP2's own uAk00 / uAk01 / uAk09
# / uAk15 lists are LP1's (same frame counts at the same index: 74 / 76, 20 / 20, 68 / 70, 76 / 78), uAk0B / uAk10 run
# LP1's converted lists (lpckridk0b, lpck10k10), uAk0D / uAk0E LP1's ak0d through lp1_akrid.AK0D_SLOTS.
AK_COMMON = "AK_COMMON" + B + "AK_COMMON_00" + B + "AK_COMMON_00"
AKRID = {"uAk00": (0x0300, "ak00" + B + "ak00_mot", "AK" + B + "AK_0000" + B + "AK_0000"),
         "uAk01": (0x0301, "ak01" + B + "ak01", "AK" + B + "AK_0100" + B + "AK_0100"),
         "uAk09": (0x0309, "ak09" + B + "ak09", "AK" + B + "AK_0900" + B + "AK_0900"),
         "uAk0B": (0x030B, "ak0B" + B + "ak0B", "AK" + B + "AK_0B00" + B + "AK_0B00"),
         "uAk0D": (0x030D, "ak0d" + B + "ak0d", "AK" + B + "AK_0D00" + B + "AK_0D00"),
         "uAk0E": (0x030E, "ak0d" + B + "ak0d", "AK" + B + "AK_0E00" + B + "AK_0E00"),
         "uAk10": (0x0320, "ak10" + B + "ak10", "AK" + B + "AK_1000" + B + "AK_1000"),   # ours: an LP2 uAk20 body
         "uAk15": (0x0315, "ak15" + B + "ak15", "AK" + B + "AK_1500" + B + "AK_1500"),
         # the s111 boss: ours is LP2's uAk40 (type 0x0340, derived from uAk15, LP2's arc runs motionkk15k15);
         # LP1 plays AK_1500 for it (tour: 77 rows)
         "uAk40": (0x0340, "ak15" + B + "ak15", "AK" + B + "AK_1500" + B + "AK_1500")}
STAGE_AKRID = {"s223": ("uAk01", "uAk09", "uAk0D", "uAk0E", "uAk10"),
               "s104": ("uAk00", "uAk01", "uAk09", "uAk0B", "uAk0D", "uAk0E"),
               "s111": ("uAk01", "uAk0B", "uAk0D", "uAk0E", "uAk15", "uAk40")}
DEATHS = {"uAk01": (3, 0x16, 0x17), "uAk09": (3, 0x1A, 0x1B), "uAk10": (0, 0x36, 0x37)}
WEAPON_STAGES = ("s223", "s104", "s111")
MISSION_ARCS = ("m00_s220", "m10_s100", "m10_s110", "core_eng", "core")
LOCO = (4, 5, 6, 8, 9, 10)   # hm00 walk / run cycles
# Sound8 2026-11-28: human action sounds. LP1 humans play motions from these banks (uHm41 / uHm04 class loaders
# 0x0082A390 / 0x008240D0 + 0x0082EE70: 0 hm00_motion, 1 hm00_01, 2 hm00_02, 3 hm04 (squad only), 8 hmE0); motion
# number = bank << 8 | index. Each motion's SE events (group 1 bits 16..31 -> exe table 0x00C6B8C8) as "hmse" rows.
HUMAN_BANKS = ((0, "motion" + B + "hm" + B + "hm00" + B + "hm00_motion"), (1, "motion" + B + "hm" + B + "hm00" + B + "hm00_01"),
               (3, "motion" + B + "hm" + B + "hm04" + B + "hm04"), (8, "motion" + B + "hm" + B + "hmE0" + B + "hmE0"))
# Which LP1 motion an action plays, from LP1's act code, matched to LP2's port of the same act (LP2 kept LP1's act
# numbers and their branches; its motions have other numbers, so a rule keys on LP2's motion where LP1 branches):
#   amot <who> <mode> <step> <sub> <LP2 layer-0 motion> <LP1 motion> <LP1 start frame>
#   who: H = any human we sound (you + squad), P = you, S = squad (uHm41 / uHm04); sub -1 = any;
#   motion -1 = when the act starts (LP2's set-up step 0 becomes 1 in the same update, so "sub 0" is never seen)
# - jump (0, 4): LP1 0x00830430: crouch 0x10 from frame 6, air 0x17, landing 0x15 when the fall speed <= -40 else 0x18.
#   LP2 0x00C432D0 (uHuman::vfunc_338): crouch 4, air 5 / 0x8C, landing 9 (<= -40) / 0xC: LP2's landing motion says
#   which LP1 landing it is.
# - fall (0, 0xA): LP1 0x008308D0: 0x13 (0xE4 with a weapon flag) from frame 20, landing 0x15 (<= -40) / 0x14 (0xE5);
#   LP2 0x00C71980: 7 / 0x204 from 20, 0x8C, landing 9 / 0xC / 0x205.
# - turn (0, 0x11): LP1 uHuman::vfunc_345 0x00830F20: 0xC / 0xD (<= 0x500 of 0x10000), 0xE / 0xF (more);
#   LP2 0x00C44740: 0 / 1, 2 / 3. The squad's script turns (ACT 0x1100) are played from lp1_events.cpp.
# - climb over a rim (0, 0x28): LP1 0x00832BF0: 0x17 (0xE4), landing 0xA8 (<= -40) / 0x18; LP2 uHuman::vfunc_454
#   0x00C722A0: 5, 0x8C, landing 9 / 0xC. Hang at the rim (0, 0x26): LP1 uHuman::vfunc_450 0x008325F0 0xA6.
# - ledge hang + drop (0, 0x45): LP1 uHuman 0x00834770 plays 0xA9, uHm (uHm41 / uHm04) uHm::actWireHang 0x00824330
#   0x318 (both then fall (0, 0xA)). The squad's script ACT 0x4500 is played from lp1_events.cpp (ours walks off).
# - squad act mode 2 (uHm41::vfunc_94 LP1 0x0082AC30 / LP2 0x00C37BA0, uHm04 LP1 0x00824950 / LP2 0x00C21610): LP2's
#   port plays the same bank-3 numbers (0x310..0x31C): the DLL plays LP1 hm04 0x3NN for an LP2 0x3NN on a squad body.
# Sound9 2026-11-29: debris contacts. LP1 uOm862e::vfunc_29 0x008DD790 (a Havok contact of the rock family uOm862e /
# uOm8633 / uOm8634, every stage but 0x111) -> 0x006906D0(contact, the unit's material +0xB70, 1.0): request = kind * 3
# + mass class from the stage material bank of the contact's side (MT_HAVOK_ROCK = material 0xF, registered by the
# family's loader 0x008DD040: SE slot 7 -> 0x009AE8F0(7, unit, 0xF)); the static side (MOPP) plays its own material's
# request 0. The DLL (lp1_unitsfx.cpp HavokContact) hooks LP2's twin uOm862e::vfunc_35 0x00D57650.
HAVOK_STAGES = {"s104": "MT" + B + "MT_HAVOK_ROCK" + B + "MT_HAVOK_ROCK"}
# Sound9 2026-11-29: the generic Akrid part hit. LP1 uAk09 slot 164 0x00756480 (hit data +0x94 == 1): shape 0 ->
# AK_COMMON_00 0, shapes 1..0x14 -> 13, 0x15..0x18 -> 14 when unit +0x1148 & 0x20 (LP2 +0x1138) else 13, at the hit;
# LP2's twin uAk09::vfunc_178 0x00A2A8B0 (hit +0x184 == 1, cHitList::shapeIndex 0x00F99140).
AK_HITS = {"uAk09": (3, 0, 13, 14)}
# Sound9 2026-11-29: VS motion SEs (LP1 playMotionSe, as Akrid / humans): LP1 class -> (our type word >> 16, LP1 motion
# list, LP2 list of the LP2 class our body is (arcLp2Xml\autoArc\<arc>, entry), LP1 slot-0 bank (class loaders: uVs00
# 0x007CDFF0 / uVs08 0x00801210 VS_0000, uVs04 0x007E8600 and uVs05 0x007EC7D0 VS_0400), LP2's own class bank (dropped
# for VS motion SEs on LP1 stages). LP1's uVs08 is our uVs00 (lp1_squad.py / lp1_vs08.py): same list, same bank.
VS_CLASSES = {
    "uVs00": (0x0200, "motion" + B + "vs" + B + "vs00" + B + "vs00_mot", ("uVs00.arc", "motion" + B + "vs" + B + "vs00" + B + "vs00_00"),
              "VS" + B + "VS00" + B + "VS_0000", "sound" + B + "se" + B + "vs" + B + "vs_0000" + B + "vs_0000"),
    "uVs04": (0x0204, "motion" + B + "vs" + B + "vs04" + B + "vs04_mot", ("uVs04.arc", "motion" + B + "vs" + B + "vs04" + B + "vs04_mot"),
              "VS" + B + "VS04" + B + "VS_0400", "sound" + B + "se" + B + "vs" + B + "vs_0400" + B + "vs_0400"),
    "uVs05": (0x0205, "motion" + B + "vs" + B + "vs05" + B + "vs05_mot", ("uVs05.arc", "motion" + B + "vs" + B + "vs05" + B + "vs05_mot"),
              "VS" + B + "VS04" + B + "VS_0400", "sound" + B + "se" + B + "vs" + B + "vs_0500" + B + "vs_0500"),
}
STAGE_VS = {"s223": ("uVs00", "uVs04"), "s104": ("uVs05", "uVs04"), "s111": ("uVs04",)}
HUMAN_RULES = (
    ("H", 0, 4, -1, 4, 0x10, 6), ("H", 0, 4, -1, 9, 0x15, 0), ("H", 0, 4, -1, 0xC, 0x18, 0),
    ("H", 0, 0xA, -1, 7, 0x13, 20), ("H", 0, 0xA, -1, 0x204, 0xE4, 20),
    ("H", 0, 0xA, -1, 9, 0x15, 0), ("H", 0, 0xA, -1, 0xC, 0x14, 0), ("H", 0, 0xA, -1, 0x205, 0xE5, 0),
    ("H", 0, 0x11, -1, 0, 0xC, 0), ("H", 0, 0x11, -1, 1, 0xD, 0), ("H", 0, 0x11, -1, 2, 0xE, 0), ("H", 0, 0x11, -1, 3, 0xF, 0),
    ("H", 0, 0x28, -1, 9, 0xA8, 0), ("H", 0, 0x28, -1, 0xC, 0x18, 0), ("H", 0, 0x26, -1, -1, 0xA6, 0),
    ("P", 0, 0x45, -1, -1, 0xA9, 0), ("S", 0, 0x45, -1, -1, 0x318, 0),
) + (
    # Sound11 2026-11-30: Wayne's damage, knock-down, death, get-up and other voiced acts (HM_0000's grunts 32 / 35 / 27 /
    # 36 / 28 / 29 / 4 / 5 / 6 ..., body falls 156..159). LP1's act functions (uHm00 vtable 0x00BA1360) <-> their LP2
    # twins (twin.py; LP2's player uHm22 0x014E2B38), motion by motion in branch order (direction >= 90 deg, crouched,
    # knock-down side +0xD87 / LP2 mDownDir). LP2 renumbered the damage / death steps (its mode-3 case 5 runs LP1's step
    # 4, ...), so these rules key on LP2's motion in any step of the mode (step -1); LP2's 0x3NN reaction motions belong
    # to one reaction each. You and the squad ("H": uHm41 / uHm04 run the same LP2 damage / death functions, uHm22's slots
    # 611..664 but uHm41's 660; LP1's uHm41 the same as uHuman but its death steps 0xE / 0x10); the squad's bank-3 hand
    # signals are act mode 2 (uHm41::vfunc_94), which the DLL keeps apart.
    # mode 3 (damage; LP1 dispatcher 0x00839D10, LP2 uHuman::vfunc_95 0x00C685E0)
    ("H", 3, -1, -1, 0x304, 0x68, 0), ("H", 3, -1, -1, 0x305, 0x69, 0), ("H", 3, -1, -1, 0x356, 0x168, 0),   # flinch: LP1
    ("H", 3, -1, -1, 0x306, 0x6B, 0), ("H", 3, -1, -1, 0x307, 0x6A, 0),   # step 1 0x00839E70 / 6 0x0083A9B0 <-> 0x00C50400 / 0x00C50EA0
    ("H", 3, -1, -1, 0x35F, 0x68, 0),                                      # step 0xE 0x0083B240 <-> 0x00C517C0 (one motion in LP2)
    ("H", 3, -1, -1, 0x300, 0x64, 0), ("H", 3, -1, -1, 0x301, 0x65, 0), ("H", 3, -1, -1, 0x328, 0x164, 0),   # step 2 / 7
    ("H", 3, -1, -1, 0x30A, 0x70, 0), ("H", 3, -1, -1, 0x30B, 0x71, 0),   # knock-down 0x0083A370 <-> 0x00C68900: blown back
    ("H", 3, -1, -1, 0x30C, 0x72, 0), ("H", 3, -1, -1, 0x30D, 0x73, 0),   # ... and down (side 0 / 1), also step 5 / 0xC
    ("H", 3, -1, -1, 0x35E, 0x72, 0), ("H", 3, -1, -1, 0x35D, 0x73, 0),   # LP2-only knock-down 0x00C691E0 (GUESS: LP1's down)
    ("H", 3, -1, -1, 0x322, 0x172, 0),                                     # step 4 0x0083A6B0 <-> 0x00C50B40
    ("H", 3, -1, -1, 0x315, 0x79, 0), ("H", 3, -1, -1, 0x317, 0x7C, 0),   # step 0xB 0x0083AE10 <-> 0x00C513B0 (by direction)
    ("H", 3, -1, -1, 0x319, 0x7E, 0), ("H", 3, -1, -1, 0x318, 0x7D, 0),
    ("H", 3, -1, -1, 0x31B, 0x20, 0), ("H", 3, -1, -1, 0x31C, 0x81, 0),   # step 0xD 0x0083B0E0 <-> 0x00C515A0
    ("H", 3, -1, -1, 0x309, 0x86, 0),                                      # step 8 0x0083B3F0 <-> 0x00C51CB0 (0x327 = 0x186: no SE)
    # mode 4 (death; LP1 0x0083BD10, LP2 uHuman::vfunc_96 0x00C75E80): default 0x0083C0A0 0x76 / crouched 0x176 <->
    # 0x00C53B90 0x312 / 0x326; step 5 / 0xA (0x0083C160 / 0x0083C310 <-> 0x00C53C90 / 0x00C53E70) = the knock-down's
    ("H", 4, -1, -1, 0x312, 0x76, 0), ("H", 4, -1, -1, 0x326, 0x176, 0),
    ("H", 4, -1, -1, 0x30A, 0x70, 0), ("H", 4, -1, -1, 0x30B, 0x71, 0), ("H", 4, -1, -1, 0x30C, 0x72, 0), ("H", 4, -1, -1, 0x30D, 0x73, 0),
    # mode 0: get up 0x00830E60 (0x75, 0x74 after a side-1 knock-down) <-> 0x00C44660 (0x311 / 0x310 by mDownDir)
    ("H", 0, -1, -1, 0x311, 0x75, 0), ("H", 0, -1, -1, 0x310, 0x74, 0),
    # roll (0, 0xD) 0x00830D20: 0x2A (5 / 148 at 1, 6 at 10, 149 at 16) <-> LP2's roll, motion 0xD (census; twin.py's
    # 0x00C5C010 / 0xA9 is another act). Death by mission die = (4, 0x19) LP2 0x00C763D0 <-> LP1 (4, 0x11) 0x008424B0:
    # a ragdoll, no motion, no SE in either game.
    ("H", 0, 0xD, -1, -1, 0x2A, 0),
    # jump from standing (0, 3) 0x00830110: 0x12 from frame 6, air 0x13, landing 0xA8 (<= -40) / 0x14 <-> 0x00C42EF0:
    # take-off 6 (0xB in another branch), air 7 / 0x8C, landing 0x53 (<= -40) / 0xC (census, LP2t s104: 6, 7, 0x8C, 0xC)
    ("H", 0, 3, -1, -1, 0x12, 6), ("H", 0, 3, -1, 0x53, 0xA8, 0), ("H", 0, 3, -1, 0xC, 0x14, 0),
    # melee, mode 1 steps 0x10..0x13 (LP2 kept the numbers; census: rc.press 3 = (1, 0x10) -> (1, 0x11), LP2 motion 0x143):
    # LP1 0x008364B0 / 0x00836610 0x88 (0x188 crouched: no SE), the second from frame 1 (a running 0x88 goes on);
    # 0x008366C0 / 0x00836830 0x7B (0x17B)
    ("P", 1, 0x10, -1, -1, 0x88, 0), ("P", 1, 0x11, -1, -1, 0x88, 1), ("P", 1, 0x12, -1, -1, 0x7B, 0), ("P", 1, 0x13, -1, -1, 0x7B, 1),
) + (
    # Sound12 2026-12-02: the grenade throw. LP1 mode 1 step 1 0x00836130 (the grenade uWp08 in the hand: +0xDB4 class
    # 8) plays 0x40 (0x140 crouched; kind 7: 0x5B / 0x15B) from frame 0, step 2 0x008362A0 (the release: uWp08 slot 351
    # sets the throw, grenade count -1) only restarts it from frame 10 when it isn't running any more. LP2 kept the act
    # numbers: census LP2o (door dev.fire 2): (1, 1) and (1, 2) with motion 0x14B, crouched 0x1DC. The hand clicks 39 / 38
    # at frames 2 / 7 (joint 13), 151 at 11, voice 67 / 44 at 26 / 29: that is the throw, not a reload (disproved).
    ("H", 1, 1, -1, 0x14B, 0x40, 0), ("H", 1, 1, -1, 0x1DC, 0x140, 0),
    # The wire (census LP2o, s223): the pull (0, 0x25) LP1 0x0083EEF0 0x9B (hand 40 at 1, voice 0 at 11) <-> LP2
    # 0x00C5C4C0 motion 0x4A (then 0x4B / 0x4C = LP1 0x9C / 0x9D: no events); the climb over the rim after it (0, 0x28)
    # lands with LP2's 0x53 = LP1's hard landing 0xA8 (as in (0, 3)).
    ("H", 0, 0x25, -1, 0x4A, 0x9B, 0), ("H", 0, 0x28, -1, 0x53, 0xA8, 0),
    # The other wire acts, by their high-band twins (twins.csv; one motion each side), not seen in a census yet: slot 360
    # 0x00832540 0x90 <-> 0x00C71F00 0x90; 455 0x00833D30 0xA1 <-> 0x00C46130 0x8B; 366 0x00834630 0xA4 <-> 0x00C73710
    # 0x51. Mode 0 only. Left out (low / medium band twins): 362 0xA1 <-> 0xA1, 359 0xA5 <-> 0xA5, 459..461 0x9E <-> 0x4D.
    ("H", 0, -1, -1, 0x90, 0x90, 0), ("H", 0, -1, -1, 0x8B, 0xA1, 0), ("H", 0, -1, -1, 0x51, 0xA4, 0),
    # Pick-ups and hand-item acts, mode 2 (LP1 dispatcher uHuman::vfunc_61 0x00837D30: step 0 0x00837F00 0xD0, 3
    # vfunc_492 0x47, 4 0x008382C0 0x5A, 5 / 6 0xCE, 7 / 9 0xC4, 0xC vfunc_501 0x5C) <-> their twins 0x00C4C760 0x149,
    # 0x00C4CA10 0x147, 0x00C4CB00 0x148, 0x00C4CC20 / 0x00C4CD30 0x230, 0x00C4CE00 / 0x00C4D000 0x22F, 0x00C622E0 0x22B.
    # You only (the squad's mode 2 = its hand signals, bank 3).
    ("P", 2, -1, -1, 0x149, 0xD0, 0), ("P", 2, -1, -1, 0x147, 0x47, 0), ("P", 2, -1, -1, 0x148, 0x5A, 0),
    ("P", 2, -1, -1, 0x230, 0xCE, 0), ("P", 2, -1, -1, 0x22F, 0xC4, 0), ("P", 2, -1, -1, 0x22B, 0x5C, 0),
    # Sound12 round 2: LP1's mode-0 dispatcher 0x0083E560 (jump table 0x0083EB68 / 0x0083EAB4): step 0x50 = slot 440
    # 0x00830BD0 motion 0x7F (move type 3), 0x51 = slot 441 0x00830C70 motion 0x80 (move type 0xC); the player's think
    # 0x006D7410 asks (0, 0x50) when the stick is pushed with status +0xBEC bit 15. LP2's twins 0x00C43820 / 0x00C438F0
    # play one motion, 0x35F, for both (LP2's mode-3 flinch uses 0x35F too: those rules need mode 3): keyed on the act.
    ("H", 0, 0x50, -1, 0x35F, 0x7F, 0), ("H", 0, 0x51, -1, 0x35F, 0x80, 0),
)


# Sound12 round 3: (LP1 motion, frame, foot n) planted feet LP1 plays as steps (see "hfoot" below)
# (LP1's landings also plant both feet, 1 and 0: LP2's own foot contacts give those already: LP2j who, a jump.)
FOOT_PLANTS = ((0xB0, 10, 0), (0xB1, 4, 0))
# LP1's run (act (0, 2)) vs walk (0, 1): the think 0x006D7410 runs at a stick >= 22000 of 32767; LP1's tours at W walk
# 2.6..3.9 m/s with run steps (MT_FOOT_BOOTS 2 / 3). Ours (LP2 moves inside act (0, 0)): your speed >= 2.5 m/s.
RUN_SPEED = 250


def bank_name(path):
    return path.split(B)[-1].upper()


class Sources:
    def __init__(self, stage):
        self.names = list(STAGES[stage]["arcs"]) + [CORE]
        self.arcs = {}

    def arc(self, n):
        if n not in self.arcs:
            self.arcs[n] = mtlib.Arc(os.path.join(SRC1, n + ".arc"))
        return self.arcs[n]

    def find(self, rel, magic):
        """first archive (stage, mission, core) with soundn\\se\\<rel> of that magic -> (bytes, arc name)"""
        want = ("soundn" + B + "se" + B + rel).lower()
        for n in self.names:
            for e in self.arc(n).entries:
                if e.name.lower() == want and e.data[:4] == magic:
                    return e.data, n
        return None, None

    def entry(self, name, typ=None, magic=None):
        for n in self.names:
            for e in self.arc(n).entries:
                if e.name.lower() == name.lower() and (typ is None or e.type == typ) and (magic is None or e.data[:4] == magic):
                    return e.data, n
        return None, None


# ------------------------------------------------------------------ banks
_rnd_tpl = None


def random_template():
    """an LP2 kind-4 (random) request: LP2's uHm40 EM_CarpetBagger_A bank (read only)"""
    global _rnd_tpl
    if _rnd_tpl is None:
        p = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcLp2Xml", "autoArc", "uHm40.arc")
        for e in mtlib.Arc(p).entries:
            if e.data[:4] == b"SREQ":
                for r in F.Sreq(e.data).requests:
                    if struct.unpack_from("<I", r, 8)[0] == 4:
                        _rnd_tpl = bytes(r)
                        break
            if _rnd_tpl:
                break
    if not _rnd_tpl:
        raise SystemExit("no LP2 random request template")
    return _rnd_tpl


def build_bank(stage, rel, src, outdir, man):
    """LP1 bank soundn\\se\\<rel> -> <outdir>\\<NAME>.spc / .srd / .srq (3D). Returns the LP2 package path or None."""
    name = bank_name(rel)
    spc, a1 = src.find(rel, b"SPAC")
    if spc is None and rel.lower().startswith("mt" + B + "mt_havok_hard_metal"):
        spc, a1 = src.find("MT" + B + "MT_HAVOK_HARD_METAL" + B + "MT_HAVOK_HARD_MATAL", b"SPAC")   # LP1's own spelling
    srq, a2 = src.find(rel, b"SREQ")
    dnrs, a3 = src.find(rel, b"DNRS")
    if spc is None or srq is None:
        man["missing"].append(rel)
        print("  %s: %s missing (SPAC %s, SREQ %s)" % (stage, rel, a1, a2))
        return None
    t = HS.templates()
    rt = random_template()
    m, ver, nw, npg, nsp, opg, osp, opool = struct.unpack_from("<4s7I", spc)
    o, pool, waves = 0x20, opool, []
    for i in range(nw):
        if struct.unpack_from("<i", spc, o)[0] == -1:
            waves.append(None)
            o += 4
            continue
        inf = F.fwse_info(spc[o:o + 0x28])
        n = inf["size"] - inf["header"]
        waves.append(dict(info=inf, data=spc[pool:pool + n]))
        pool += n
        o += inf["header"]
    progs = [struct.unpack_from("<5I", spc, opg + 0x14 * i) for i in range(npg)]
    splits = [struct.unpack_from("<II", spc, osp + 0x2C * i) + (struct.unpack_from("<I", spc, osp + 0x2C * i + 0x28)[0],)
              for i in range(nsp)]
    p2 = F.Spac()
    for w in waves:
        if w is None:
            p2.waves.append([None, b""])
            continue
        pcm = F.fwse_decode(w["data"], w["info"]["samples"])
        n = (len(pcm) + 127) // 128 * 128
        pcm = list(pcm) + [0] * (n - len(pcm))
        data = F.msadpcm_encode(pcm)
        ls, le = w["info"]["loop"]
        loop = (ls, le) if 0 <= ls < le <= len(pcm) else None
        p2.waves.append([F.riff_header(F.msadpcm_fmt(w["info"]["rate"]), len(data), loop, t["smpl"]), data])
    for pid, nsplit, vol, _z, _rt in progs:
        p = bytearray(t["program"])
        struct.pack_into("<IIf", p, 0, pid, nsplit, HS._db(vol))
        struct.pack_into("<I", p, 16, 0)
        p2.programs.append(bytes(p))
    for pid, sno, wi in splits:
        s = bytearray(t["split"])
        struct.pack_into("<IIf", s, 0, pid, sno, 0.0)
        struct.pack_into("<I", s, 0x28, wi)
        p2.splits.append(bytes(s))
    path = B.join(("lpc", stage, "sound", "unit", name))
    q1 = F.Sreq(srq)
    q2 = F.Sreq()
    q2.version, q2.h6 = 18, t["h6"]
    q2.packages = [path]
    q2.random = path if dnrs is not None else None
    rows = collections.Counter()
    nsets = struct.unpack_from("<I", dnrs, 8)[0] if dnrs is not None else 0
    for r in q1.requests:
        no = struct.unpack_from("<H", r, 0)[0]
        kind = r[8]
        if kind == 1:
            pg, sp = struct.unpack_from("<HH", r, 0x1E)
            b = bytearray(t["req"])
            struct.pack_into("<H", b, 0, no)
            struct.pack_into("<h", b, 0x12, 0x100 + no)       # own group per request (the template's way)
            struct.pack_into("<I", b, 0x18, VOICE_LIMIT)
            struct.pack_into("<HH", b, 0x1E, pg, sp)
            struct.pack_into("<i", b, 0x28, struct.unpack_from("<i", r, 0x28)[0])   # pitch (cents)
            struct.pack_into("<ii", b, 0x90, 0, -1)
            struct.pack_into("<I", b, 0x98, 0)
            q2.requests.append(bytes(b))
            rows["play"] += 1
        elif kind == 4 and r[0x34] < nsets:
            b = bytearray(rt)
            struct.pack_into("<H", b, 0, no)
            b[0x34] = r[0x34]
            q2.requests.append(bytes(b))
            rows["random"] += 1
        else:
            rows["kind%d dropped" % kind] += 1     # kind 0 = nothing (LP2's dispatcher ignores it as well)
    pd, qd = p2.save(), q2.save()
    assert F.Spac(pd).save() == pd and F.Sreq(qd).save() == qd
    if dnrs is not None and struct.unpack_from("<I", dnrs, 4)[0] != 2:
        raise SystemExit("%s: DNRS version %d (expected 2)" % (rel, struct.unpack_from("<I", dnrs, 4)[0]))
    HS._write(os.path.join(outdir, name + ".spc"), pd)
    if dnrs is not None:
        HS._write(os.path.join(outdir, name + ".srd"), bytes(dnrs))
    HS._write(os.path.join(outdir, name + ".srq"), qd)
    man["banks"][name] = dict(lp1=rel, arcs=[a1, a2, a3], package=path, waves=len(waves), sets=nsets, requests=dict(rows))
    print("  %s: %-14s %3d waves, %s, %d random sets (%s)" % (stage, name, len(waves), dict(rows), nsets, a2))
    return path


# ------------------------------------------------------------------ data from LP1's code / motions
class PE:
    def __init__(self, p):
        self.d = open(p, "rb").read()
        pe = struct.unpack_from("<I", self.d, 0x3C)[0]
        n, opt = struct.unpack_from("<H", self.d, pe + 6)[0], struct.unpack_from("<H", self.d, pe + 20)[0]
        self.base = struct.unpack_from("<I", self.d, pe + 24 + 28)[0]
        self.secs = []
        o = pe + 24 + opt
        for _ in range(n):
            vs, va, rs, raw = struct.unpack_from("<IIII", self.d, o + 8)
            self.secs.append((va, vs, raw, rs))
            o += 40

    def read(self, addr, n):
        rva = addr - self.base
        for va, vs, raw, rs in self.secs:
            if va <= rva < va + max(vs, rs) and rva - va + n <= rs:
                return self.d[raw + rva - va:raw + rva - va + n]
        raise KeyError(hex(addr))


def step_requests(src):
    """hm00_motion's walk / run: slot-0 requests whose event bit turns on within 1 frame of a foot-down -> Counter"""
    import lp1_lmt
    d, _ = src.entry(MOTION, magic=b"LMT\0")
    if d is None:
        for n in ("m00_s220", "core_eng", "core"):
            for e in mtlib.Arc(os.path.join(SRC1, n + ".arc")).entries:
                if e.name.lower() == MOTION.lower() and e.data[:4] == b"LMT\0":
                    d = e.data
                    break
            if d:
                break
    pe = PE(EXE)
    raw = pe.read(0x00C6B8C8, 0x1838 * 3)
    ms = lp1_lmt.load(d)
    c = collections.Counter()
    for mi in LOCO:
        ids, runs = ms[mi].events[1]
        u = struct.unpack("<32H", ids)
        f, prev, on = 0, 0, collections.defaultdict(list)
        for bits, n in (runs or []):
            for b in range(32):
                if bits & (1 << b) and not prev & (1 << b):
                    on[b].append(f)
            prev, f = bits, f + n
        downs = on[0] + on[1]
        for b in range(16, 32):
            if not u[b] or u[b] >= 0x1838:
                continue
            slot, req, joint = raw[3 * u[b]] & 15, raw[3 * u[b] + 1], raw[3 * u[b] + 2]
            for fr in on[b]:
                if slot == 0 and any(abs(fr - x) <= 1 for x in downs):
                    c[(req, joint & 0x3F)] += 1
    return c


def find_lmt(src, rel):
    d, _ = src.entry(rel, magic=b"LMT\0")
    if d is None:
        for n in MISSION_ARCS:
            for e in mtlib.Arc(os.path.join(SRC1, n + ".arc")).entries:
                if e.name.lower() == rel.lower() and e.data[:4] == b"LMT\0":
                    return e.data
    return d


def motion_events(d, raw):
    """LP1 LMT v0x28 -> {motion: [(frame, slot, request, joint, at_pos)]}: event group 1 bits 16..31 turning on"""
    import lp1_lmt
    out = {}
    for mi, m in enumerate(lp1_lmt.load(d)):
        if m is None:
            continue
        ids, runs = m.events[1]
        u = struct.unpack("<32H", ids)
        f, prev, ev = 0, 0, []
        for bits, n in (runs or []):
            for b in range(16, 32):
                if bits & (1 << b) and not prev & (1 << b) and u[b] and u[b] < 0x1838:
                    e = raw[3 * u[b]:3 * u[b] + 3]
                    ev.append((f, e[0] & 15, e[1], e[2] & 0x3F, 1 if e[2] & 0x80 else 0))
            prev, f = bits, f + n
        if ev:
            out[mi] = (m.frames, ev)
    return out


def scr_materials(src, stage):
    import lp1_sound_inv as I
    rows = I.scrlist_rows(src.arc(STAGES[stage]["arcs"][0]))
    mats, feet = {}, {}
    for r in rows:
        if r["mType"] == 9 and r["p"][0] == 2:
            mats[int(r["p"][1])] = r["name"]
        if r["mType"] == 9 and r["p"][0] == 1:
            feet[int(r["p"][1])] = r["name"]
    return mats, feet


def floormat(src, stage, path):
    import lp1_mopp as M
    hav = M.lp1_hav(stage)
    verts, tris, _info, _code = M.hav_read(hav)
    words, _ = src.entry(B.join(("havokdata", "havs" + stage[1:])), typ=T_HAVS)
    if words is None:
        raise SystemExit("%s: no havokdata\\havs%s" % (stage, stage[1:]))
    nw = len(words) // 4
    if nw != len(tris):
        raise SystemExit("%s: %d material words for %d triangles" % (stage, nw, len(tris)))
    mat = [w & 0xFF for w in struct.unpack("<%dI" % nw, words)]
    vc = [(x * 100.0, y * 100.0, z * 100.0) for x, y, z in verts]
    xs = [v[0] for v in vc]
    zs = [v[2] for v in vc]
    x0, z0 = min(xs) - 1, min(zs) - 1
    nx, nz = int((max(xs) - x0) // CELL) + 1, int((max(zs) - z0) // CELL) + 1
    cells = collections.defaultdict(list)
    for i, (a, b, c) in enumerate(tris):
        tx = (vc[a][0], vc[b][0], vc[c][0])
        tz = (vc[a][2], vc[b][2], vc[c][2])
        for gx in range(int((min(tx) - x0) // CELL), int((max(tx) - x0) // CELL) + 1):
            for gz in range(int((min(tz) - z0) // CELL), int((max(tz) - z0) // CELL) + 1):
                cells[gz * nx + gx].append(i)
    out = bytearray(struct.pack("<4sIIIfffII", b"LPFM", 1, len(vc), len(tris), x0, z0, CELL, nx, nz))
    for v in vc:
        out += struct.pack("<3f", *v)
    for (a, b, c), m in zip(tris, mat):
        out += struct.pack("<4I", a, b, c, m)
    start, flat = [], []
    for k in range(nx * nz):
        start.append(len(flat))
        flat.extend(cells.get(k, ()))
    start.append(len(flat))
    out += struct.pack("<%dI" % len(start), *start)
    out += struct.pack("<%dI" % len(flat), *flat)
    HS._write(path, bytes(out))
    return dict(triangles=len(tris), grid=[nx, nz], refs=len(flat), materials=dict(collections.Counter(mat)), bytes=len(out))


# ------------------------------------------------------------------ main
def build_stage(stage, out, man):
    src = Sources(stage)
    sdir = os.path.join(out, stage, "sound")
    udir = os.path.join(sdir, "unit")
    sm = man["stages"][stage] = dict(banks=[], classes={}, materials={})
    mats, feet = scr_materials(src, stage)
    lines = ["# generated by work\\lp1-port\\lp1_unitsfx.py (Sound5): LP1 unit sounds of " + stage,
             "# bank <NAME> <package> | class <who> se0 <NAME> se3 <NAME> foot <NAME> | material <no> <NAME> |"
             " step <request> <LP1 joint> (slot 0 at each foot-down: hm00 walk / run)"]
    built = {}

    def bank(rel):
        nm = bank_name(rel)
        if nm not in built:
            built[nm] = build_bank(stage, rel, src, udir, man)
            if built[nm]:
                lines.append("bank %s %s" % (nm, built[nm]))
                sm["banks"].append(nm)
        return nm if built[nm] else "-"

    for who in STAGES[stage]["classes"]:
        c = CLASSES[who]
        sm["classes"][who] = dict(se0=bank(c["se0"]), se3=bank(c["se3"]), foot=bank(c["foot"]))
        lines.append("class %s se0 %s se3 %s foot %s" % (who, sm["classes"][who]["se0"], sm["classes"][who]["se3"],
                                                        sm["classes"][who]["foot"]))
    for no in sorted(mats):
        nm = bank(mats[no])
        sm["materials"][no] = nm
        lines.append("material %d %s" % (no, nm))
    if feet:
        sm["foot_rows"] = feet     # ScrList foot banks (para 1): none in M0 / M1
    st = step_requests(src)
    sm["step"] = {"%d@%d" % k: v for k, v in st.items()}
    if st:
        (req, joint), _n = st.most_common(1)[0]
        lines.append("step %d %d" % (req, joint))
    # Sound6 2026-11-26: Akrid motion SEs
    raw = PE(EXE).read(0x00C6B8C8, 0x1838 * 3)
    sm["akrid"] = {}
    for cls in STAGE_AKRID.get(stage, ()):
        tw, mot, se0 = AKRID[cls]
        d = find_lmt(src, B.join(("motion", "ak", mot)))
        if d is None:
            print("  %s: %s motion list %s missing" % (stage, cls, mot))
            continue
        ev = motion_events(d, raw)
        b0, b3 = bank(se0), bank(AK_COMMON)
        remap = ""
        if cls in ("uAk0D", "uAk0E"):
            import lp1_akrid
            remap = " remap " + ",".join("%d:%d:%d" % (k, v[0], v[1] or 0) for k, v in sorted(lp1_akrid.AK0D_SLOTS.items()))
        lines.append("akrid %s type %04X se0 %s se3 %s%s" % (cls, tw, b0, b3, remap))
        n = 0
        for mi in sorted(ev):
            frames, evs = ev[mi]
            for fr, slot, req, joint, atpos in evs:
                lines.append("mse %s %d %d %d %d %d %d" % (cls, mi, fr, slot, req, joint, atpos))
                n += 1
        sm["akrid"][cls] = dict(motions=len(ev), events=n, se0=b0)
    # Sound7 2026-11-26: Akrid deaths (LP1 uAkrid vfunc_326 = dying, vfunc_327 = dead: uAk01 0x00736640 / 0x0073C720
    # slot 3 request 0x16 / 0x17 (0x1F / 0x20 in the air), uAk09 0x00757D60 / 0x00757E00 slot 3 0x1A (variants 16..18:
    # none) / 0x1B (0x21 / 0x22 in the air), uAk10 0x00773EF0 / 0x00781B20 slot 0 0x36 / 0x37). Ours: the ground ones.
    for cls, (slot, a, b) in DEATHS.items():
        if cls in sm["akrid"]:
            lines.append("death %s %d %d %d" % (cls, slot, a, b))
    # Sound8 2026-11-28: LP1 uAk01's part break (slot 164 0x00735B80, hit data +0x94 == 1: the shot broke the part the
    # hit shape belongs to) plays AK_COMMON_00 0 + 7 and its own AK_0100 0x46 + 0x47 at the part; in LP1 every uAk01
    # goes down by it (s223 tour: 15 breaks, 15 deaths), so ours plays them with the going-down request.
    if "uAk01" in sm["akrid"]:
        lines.append("dsfx uAk01 3 0 3 7 0 70 0 71")
    # LP2's own Akrid common bank (its deaths / hits; LP1's AK_COMMON_00 rows replace it on LP1 stages)
    if sm["akrid"]:
        lines.append("drop sound" + B + "se" + B + "AK_COMMON" + B + "AK_COMMON")
    # Sound7 2026-11-26: the machine gun. LP1 uWp01::vfunc_347 0x0084DB90 (a shot) plays its slot 0 (WP_0100) request 1
    # at the muzzle, and its bullet class (uShellModel12, the WP_COMMON_00 slot of the gun's loader 0x0084D5D0 ->
    # 0x00933DF0) WP_COMMON_00 request 0 at the gun (LP1 tour: 29 / 29 per shot). LP2's gun (bank WP_10) asks for
    # requests 24 + 29 + 34 together per shot: on LP1 stages 24 becomes LP1's two, 29 / 34 go.
    if stage in WEAPON_STAGES:
        g0, g3 = bank(B.join(("WP", "WP_0100", "WP_0100"))), bank(B.join(("WP_COMMON", "WP_COMMON_00", "WP_COMMON_00")))
        lp2 = B.join(("sound", "se", "wp", "wp_10", "wp_10"))
        # Sound8 2026-11-28: WP_COMMON_00 0 is LP1's bullet hit (uShellEffect00::vfunc_42 / 43 at the hit point,
        # with the material's request 6): the DLL plays it at each hit ("impact"), not with the shot
        lines.append("subst %s 24 %s 1 - -1" % (lp2, g0))
        lines.append("impact %s" % g3)
        lines.append("subst %s 29 - -1 - -1" % lp2)
        lines.append("subst %s 34 - -1 - -1" % lp2)
        # Sound10 2026-11-29: LP2's shot helper 0x00CD1F00 asks for 41 + 46 + 51 instead of 24 + 29 + 34 when the
        # owner's +0xCD0 == 3 and +0xCE2 != 1 (the same shot, another set): the same LP1 shot, the other two go
        lines.append("subst %s 41 %s 1 - -1" % (lp2, g0))
        lines.append("subst %s 46 - -1 - -1" % lp2)
        lines.append("subst %s 51 - -1 - -1" % lp2)
        # ... and its continuous-fire loops, attached to the shooter (uWp30::vfunc_450 0x00CCFD60 -> 0x00CCB6D0: three
        # layers per fire mode, cases 0..2 = 21 / 26 / 31 .. 23 / 28 / 33, cases 3..5 (the squad's) = 38 / 43 / 48 ..
        # 40 / 45 / 50; request 1 in its other branch, 0x00CCA710(1)). LP1's uWp01 has no fire loop (each shot is its
        # WP_0100 1, above): on LP1 stages they go (the DLL applies "subst" rows to attached requests too)
        for r in (1, 21, 22, 23, 26, 27, 28, 31, 32, 33, 38, 39, 40, 43, 44, 45, 48, 49, 50):
            lines.append("subst %s %d - -1 - -1" % (lp2, r))
        # Sound12 2026-12-02 (round 2): LP1's hand grenade (uWp08 kind 0 -> uShellModel01H, model sh14; class loader
        # 0x0091DB50: WP_0814 slot 0, WP_COMMON_00 slot 3, material 0x1C = MT_HAVOK_WP_0814). Its Havok contact
        # (uShellModel01::vfunc_29 0x0091D360): the first one MT_HAVOK_WP_0814 15 at the point (volume x 1 - (mA + mB + 1) /
        # (|vB| mB + |vA| mA + 1)), every later one (contact steps 0 or >= 6; 0x00690AF0) its own material bank request
        # 0 / 1 / 2 by speed (< 1000, >= 1000, >= 1500 with 2+ points) and the other side's stage material bank the
        # same request (MT_SNOW 0 in LP1's grenade test, play\run1); the explosion (vfunc_340 0x009227B0) WP_COMMON_00
        # 10 attached (11 for its param 1). Ours: LP2's grenade shell uShell01H (vtable 0x01613E78): contact uShell01::
        # vfunc_35 0x00DF52C0, explosion vfunc_111 0x00DFABD0 (param 0 from the timer path vfunc_109, 1 from vfunc_110);
        # its own SH_COMMON sounds (launch-and-blast 50 / 55, tail 65, bounces 300..305) go with the SH_COMMON drop below.
        hv = bank(B.join(("MT", "MT_HAVOK_WP_0814", "MT_HAVOK_WP_0814")))
        if hv != "-":
            lines.append("grenade 01613E78 %s 15 %s 10 11" % (hv, g3))
        # Sound12 2026-12-02: the reload. LP1 uWeapon::vfunc_341 0x008430A0 (reload start) -> vfunc_352 0x00850390: the
        # gun's slot-0 bank (WP_0100) request 5 at the gun, 6 while the owner hangs on the wire (+0xD90 bit 29; the
        # DLL's reload hook makes the 5 a 6). LP2's reload start uWeapon::vfunc_344 0x00C77C10 asks its MG's own
        # uWp30::vfunc_468 0x00CD0D80 for WP_10 11 at the gun (door who, LP2o): LP1's request instead.
        lines.append("subst %s 11 %s 5 - -1" % (lp2, g0))
        # Sound12 round 2: a weapon going into the hand (LP1 0x00716790 -> the weapon's slot 354 0x00858C80 = slot-0
        # request 8; the grenade uWp08::vfunc_354 0x00851290 = WP_0801 5 for kind 0) at a pick-up or a swap. LP2's: the
        # MG's draw WP_10 12 (uWp30::vfunc_489) and pick-up WP_10 13 (uWp30::vfunc_475), the grenade's pick-up WP_15 1
        # (uWp08::vfunc_362) (door who, LP2o).
        lines.append("subst %s 12 %s 8 - -1" % (lp2, g0))
        lines.append("subst %s 13 %s 8 - -1" % (lp2, g0))
        gp = bank(B.join(("WP", "WP_0801", "WP_0801")))
        lines.append("subst %s 1 %s 5 - -1" % (B.join(("sound", "se", "wp", "wp_15", "wp_15")), gp if gp != "-" else "-"))
    # Sound10 2026-11-29: LP2's own player / human banks (parity m01-AU09: LP1 none): the player voice
    # (sound\se\PL_VOICE\EPn\..., every LP2 character's), the costume foley (sound\se\HM\HM_2600\BODY_A / LEG_A, ...)
    # and LP2's human common bank (sound\se\HM_COMMON). LP1's Wayne / squad / leader play only their LP1 banks
    # (HM_0000 / HM_4100, HM_COMMON_00, MT_FOOT_*: rows above), so on LP1 stages LP2's are dropped (the DLL matches the
    # request's path prefix: plain, positional and attached requests).
    # Sound12 2026-12-02: + LP2's shell common bank (sound\se\SH_COMMON: grenade launch / blast / bounce, ...): LP1's
    # shells play their own banks (WP_COMMON_00, MT_HAVOK_WP_08xx, the stage materials)
    for pre in (("sound", "se", "pl_voice", ""), ("sound", "se", "hm", ""), ("sound", "se", "hm_common", ""),
                ("sound", "se", "sh_common", "")):
        lines.append("dropprefix " + B.join(pre))
    # Sound8 2026-11-28: the grapple wire (every human's anchor uWp00: slot 0 WP_0000, loader 0x00848B40)
    lines.append("anchor %s" % bank(B.join(("WP", "WP_0000", "WP_0000"))))
    # Sound8 2026-11-28: human action sounds (squad / Wayne): LP1's motion SE tables of the human banks + the rules
    # that say which LP1 motion an action plays (decoded from LP1's act code, see HUMAN_RULES)
    n = 0
    for bno, rel in HUMAN_BANKS:
        d = find_lmt(src, rel)
        if d is None:
            print("  %s: human motion bank %d (%s) missing" % (stage, bno, rel))
            continue
        for mi, (frames, evs) in sorted(motion_events(d, raw).items()):
            for fr, slot, req, joint, atpos in evs:
                if slot in (0, 3):
                    lines.append("hmse %d %d %d %d %d %d %d %d" % (bno, mi, frames, fr, slot, req, joint, atpos))
                    n += 1
    for r in HUMAN_RULES:
        lines.append("amot " + " ".join(str(x) for x in r))
    # Sound12 round 3: LP1's foot plants that come with these motions (uCharacter::footContacts 0x00715A80 plays a step
    # when a foot joint's planted flag turns on, from the motion's foot data, not from event bits): the step after a
    # turn-in-place stop (LP2's turn in place plants no foot). Measured in LP1 references (work\scratch\missiondiff\lp1ref\s104,
    # parity\run4_*): 0xB0 HM_0000 86/85 at frame 6 -> MT_FOOT_BOOTS 0 0.14 s later (frame ~10); 0xB1 86 at 1 -> 0 at
    # ~4; landing 0x18 / 0xE5 HM_0000 1 + 143 at frame 1 -> MT_FOOT_BOOTS 1 and 0 at once. A foot request n plays with the
    # floor material's 0x10 + n, as a footstep.
    for mot, frame, n in FOOT_PLANTS:
        lines.append("hfoot %d %d %d" % (mot, frame, n))
    # LP1's +2 run variant (FUN_00690CF0 with the unit's act (0, 2)): your character at this speed or more (cm/s)
    lines.append("runspeed %d" % RUN_SPEED)
    sm["human"] = dict(events=n, rules=len(HUMAN_RULES))
    # Sound9 2026-11-29: debris contacts (uOm862e family), Akrid part hits, VS motion SEs (see HAVOK_STAGES / AK_HITS /
    # VS_CLASSES above)
    if stage in HAVOK_STAGES:
        hb = bank(HAVOK_STAGES[stage])
        if hb != "-":
            lines.append("havok %s" % hb)
    for cls, (slot, r0, rp, rf) in AK_HITS.items():
        if cls in sm["akrid"]:
            lines.append("akhit %s %d %d %d %d" % (cls, slot, r0, rp, rf))
    sm["vs"] = {}
    if STAGE_VS.get(stage):
        # LP2's VS computer voice (VS_VO_MALE_A01 / VS_VO_FEMALE_A01 at boarding / get-off): LP1 has no VS voice bank
        lines.append("vsvoice sound" + B + "se" + B + "vs_voice" + B)
        # Sound11 2026-11-30: a VS hit. LP1 uVitalSuit::vfunc_164 0x007CB0E0 (the hit reaction) plays slot 3 VS_COMMON
        # 0x4B when the hit doesn't get through (the class's slot 196 test fails; not for the +0xBEC bit-30 / node 0x2000
        # case, nor with +0xD90 bit 4 / 5 or slot 205), or 0x19 (+ VS\VS07\VS_0700 0x71: no such bank in M0 / M1) when
        # slot 310 says 1 (a part breaks); else nothing. LP2's twin uVitalSuit::vfunc_178 0x00B1EC00 keeps the same
        # branches (its hit effect kinds 0xF / 0x11 / 0x13 / 0x2A) and plays nothing; LP2's own VS hit sounds come from
        # slot 184 (uVitalSuit::vfunc_184: VS_COMMON 150 / 153 / 155 ..., door who) with LP2's numbering. On LP1 stages
        # LP2's VS_COMMON goes (LP1 has none of those: the 450 / 453 at boarding, the knocked-down human's 164 ...) and
        # the DLL plays LP1's by the effect kind LP2's reaction chose.
        vc = bank(B.join(("VS_COMMON", "VS_COMMON")))
        if vc != "-":
            # Sound12 2026-12-02: the disassembly of 0x007CB0E0 / 0x007CB320 (Ghidra's decompile drops three stack
            # flags as "unreachable"): +0xD90 bit 4 -> 0x1A, bit 5 -> 0x1B, a hit that gets through -> 0x19, slot 205
            # -> 0x55 instead (columns 4..7: through, bit 4, bit 5, slot 205)
            lines.append("vshit %s %d %d %d %d %d %d" % (vc, 0x4B, 0x19, 0x19, 0x1A, 0x1B, 0x55))
            # the death acts (mode 4; LP1 vfunc_494 / 495: 0x54 at the start, vfunc_498: 0x53 for 150 frames) and a hit
            # on an attribute-0x2000 node (uVitalSuit::vfunc_177 0x007CCF10 -> slot 585 0x007C41F0: 0x59). The other
            # VS_COMMON code requests: 0x18 = the zoom toggle in a VS (0x006C2220 -> slot 252; no LP2 twin), 0x2D / 0x2F =
            # a part blown off (uVs04::vfunc_151 0x007EB5B0 and kin; no LP2 twin); 0x80..0x82 are motions, not SEs.
            lines.append("vsdie %s %d %d" % (vc, 0x54, 0x53))
            lines.append("vsarmor %s %d" % (vc, 0x59))
        lines.append("dropprefix " + B.join(("sound", "se", "vs_common", "")))
    for cls in STAGE_VS.get(stage, ()):
        tw, rel, (arc2, rel2), se0, lp2bank = VS_CLASSES[cls]
        d = find_lmt(src, rel)
        if d is None:
            print("  %s: %s motion list %s missing" % (stage, cls, rel))
            continue
        b0 = bank(se0)
        if b0 == "-":
            continue
        import lp1_lmt
        import lp1_char as K
        f1 = [m.frames if m else 0 for m in lp1_lmt.load(d)]
        f2 = []
        try:
            sys.path.insert(0, os.path.join(os.path.dirname(HERE), "motion"))
            import lmt as lmt2
            a2 = mtlib.Arc(K._lp2_file("arcLp2Xml", "autoArc", arc2))
            for e in a2.entries:
                if e.name.lower() == rel2.lower() and e.data[:4] == b"LMT\0":
                    f2 = [m.frames if m else 0 for m in lmt2.LMT(e.data).motions]
                    break
        except (OSError, KeyError, ValueError) as x:
            print("  %s: %s LP2 list %s unreadable (%s): LP1 frames used as they are" % (stage, cls, rel2, x))
        lines.append("vsclass %04X %s %s" % (tw, b0, lp2bank))
        ev = motion_events(d, raw)
        n = 0
        for mi in sorted(ev):
            frames, evs = ev[mi]
            lines.append("vmot %04X %d %d %d" % (tw, mi, frames, f2[mi] if mi < len(f2) else 0))
            for fr, slot, req, joint, atpos in evs:
                if slot == 0:
                    lines.append("vmse %04X %d %d %d %d %d" % (tw, mi, fr, req, joint, atpos))
                    n += 1
        same = sum(1 for i in ev if i < len(f2) and f2[i] == f1[i])
        sm["vs"][cls] = dict(se0=b0, motions=len(ev), events=n, lp2_same_frames=same, lp2_list=bool(f2))
    sm["floor"] = floormat(src, stage, os.path.join(sdir, "floormat.bin"))
    txt = ("\r\n".join(lines) + "\r\n").encode("latin1")
    HS._write(os.path.join(sdir, "unitsfx.txt"), txt)
    print("  %s: floormat %s, materials %s, step %s, akrid %s" % (stage, sm["floor"]["grid"], sm["materials"], dict(st),
          {k: v["events"] for k, v in sm["akrid"].items()}))


def info(stage):
    src = Sources(stage)
    mats, feet = scr_materials(src, stage)
    print(stage, "materials", mats, "foot rows", feet)
    print("step requests (hm00 walk / run, slot 0 at foot-downs):", dict(step_requests(src)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stages", nargs="*")
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--info", action="store_true")
    a = ap.parse_args()
    stages = a.stages or list(STAGES)
    for s in stages:
        if s not in STAGES:
            raise SystemExit("unknown stage %s (have %s)" % (s, ", ".join(STAGES)))
    if a.info:
        for s in stages:
            info(s)
        return
    man = {"generated_by": "work\\lp1-port\\lp1_unitsfx.py (Sound5)", "banks": {}, "missing": [], "stages": {}}
    for s in stages:
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", s)
            break
        print(s)
        build_stage(s, a.out, man)
    os.makedirs(a.out, exist_ok=True)
    mp = os.path.join(a.out, "voice", "manifest_unitsfx.json")
    os.makedirs(os.path.dirname(mp), exist_ok=True)
    with open(mp + ".tmp", "w") as f:
        json.dump(man, f, indent=1)
    os.replace(mp + ".tmp", mp)


if __name__ == "__main__":
    main()
