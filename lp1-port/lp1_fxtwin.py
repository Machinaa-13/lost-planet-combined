"""LP1's own effect sets for LP2's unit / weapon / shell / pickup effect requests on LP1 stages (Fx3, 2026-12-02).

    python lp1-port/lp1_fxtwin.py --out <game copy>\\nativePC\\lpc        (the train / install add --out themselves)

Writes (new files only, generated, not in git):
  lpc\\fx\\twin\\<set>[_g<n>].efl  LP1's set with the instances LP1's buildInstances (0x004D7EB0) keeps for that moment:
                                 groupNo -1 or n, materialNo -1 (every creator below passes material -1)
  lpc\\fx\\twin\\twin_fx.txt        their textures / anims / models ("res" lines, loaded once by lp1_fx.cpp)
  lpc\\fx\\twin\\twin.txt           the rules for dll\\src\\lp1\\lp1_fxtwin.cpp:
                                 twin <LP2 effect list> <owner class|*> <mode> <LP1 file> [g=<n>] [g2=<n>]
lp1_fxtwin.cpp hooks LP2's one effect request FUN_00843c40 (all provider requests, shell hits ...) and, on LP1 stages,
makes the LP1 set of a rule instead of LP2's list (names compared by the list's last path part, lower case). The LP1
moments, groups and placements come from LP1's own creators (addresses = LP1, read with ask.py lp1):
  sPlanetEffect::create 0x0067B140 (res, pos, dir, parent, joint, ..., group, material, ...); per-kind creators
  0x0067DFB0 (kind 0), 0x0067BE40 (2), 0x0067EAA0 (3), 0x0067ECE0 (4), 0x0067C1C0 (5); id -> path FUN_00679640
  (tables 0x00C69820 + kind); each creator's switch on the id sets the group (+50 only online: cd3000+0xCC24 bit 1).
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_effects as X  # noqa: E402
import lp1_esl as E  # noqa: E402
import lp2_efl as L  # noqa: E402

B = chr(92)
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
ARCS = ["core.arc", "m00_s220.arc", "m10_s100.arc", "m10_s110.arc"]   # sl_WP / SH / OM / HM in core, sl_AK per mission

# (LP2 effect list, LP2 owner class, mode, LP1 set, LP1 groups to write, rule options, LP1 source)
# mode: muzzle = on the weapon at its muzzle joint (g = held by you, g2 = by anyone else); at = world effect at the
# request's position, +Z along its direction; on = on the request's parent / owner; drop = LP2's not made, nothing instead.
TWINS = [
    # --- machine gun (LP2 uWp30 = LP1's uWp01). Shot: uWp01::vfunc_348 0x0084D820 -> 0x0067BE40(0x200003E, 0, 0, weapon,
    # joint +0x1924, 0, holder +0xD86 != 1) -> wp0100 group 0 for you, group 50 (+0x32) for another holder
    ("sht_wp01_and_masgun", "*", "muzzle", "wp0100", [0, 50], "g=0 g2=50", "uWp01::vfunc_348 0x0084D820"),
    ("sht_wp01_and_masgun_pc", "*", "muzzle", "wp0100", [0, 50], "g=0 g2=50", "uWp01::vfunc_348 0x0084D820"),
    ("sht_wp01_and_machinegun_muzl", "*", "drop", "-", [], "", "LP1 makes one set per shot (wp0100)"),
    # bullet hits the scene: uShellEffect00::vfunc_42 0x00908880 -> 0x0067EAA0(0x3000019 / 0x300001A, hit, dir)
    # -> sh0001 group 0, material -1 (2 instances); water 0x3000044 / 45 (no water on M0 / M1)
    ("grn_sh0000_and_masgun", "*", "at", "sh0001", [0], "g=0 hit=unit", "uShellEffect00::vfunc_42 0x00908880 (unit hit)"),
    # Fx4: a hit on the SCENE (LP1 uShellEffect::vfunc_41 0x00905B50: hit record +0x3CD = stage ray hit and no unit ->
    # slot +0xAC = uShellEffect00::vfunc_43 0x00908D70, with the surface normal +0x390 and the triangle's material
    # +0x3AC) -> 0x0067ECE0(0x40000D0 (sh0003) / 0x40000CE (sh0002, attribute bit 0; same instances), material): switch
    # byte 0x1B = group 1, variant materialVariant(m, 0): spark streaks (type-1 trails) + puffs per surface. LP2 asks the
    # same list from uShell00::vfunc_94 0x00DEC8A0 (scene; lp1_fxtwin.cpp hooks it for the normal) and vfunc_93 (unit)
    ("grn_sh0000_and_masgun", "*", "at", "sh0003", [1], "g=1 mat=0 hit=scene", "uShellEffect00::vfunc_43 0x00908D70 (scene hit)"),
    # --- Akrid weak-point bursts: 0x007BB320 -> 0x0067E620(kind, ..., T-ENG amount + byte): ids 0x1E + 4 x kind + size
    # (size 0..3 by amount <= 100 / < 200 / < 300 / more); kind 2 = ak__0a / 0b / 0c / 0d (XS / S / M / L), at the hit
    # shape's joint, direction = -(shape normal); 0x007BB450 (uAk09 core: 0x27 ak__0b, 0x28 ak__0c with shape flag 0x70)
    ("dmg_ak0a_and_coreburstxs", "*", "at", "ak__0a", [], "", "0x0067E620 kind 2 size 0 (0x26)"),
    ("dmg_ak0b_and_corebursts", "*", "at", "ak__0b", [], "", "0x0067E620 kind 2 size 1 (0x27) / 0x007BB450"),
    ("dmg_ak0c_and_coreburstm", "*", "at", "ak__0c", [], "", "0x0067E620 kind 2 size 2 (0x28)"),
    ("dmg_ak0d_and_coreburstl", "*", "at", "ak__0d", [], "", "0x0067E620 kind 2 size 3 (0x29)"),
    # --- uAk01 (swarm): set-up uAk01::vfunc_52 0x00736C70 -> 0x0067C1C0(0x500000D, 0, 0, unit, 0, 2): ak0101 on the unit
    ("act_ak01_gak_taillight", "uAk01", "on", "ak0101", [], "", "uAk01::vfunc_52 0x00736C70"),
    # --- uAk09: hit reaction ak0900 (kind 0 0x73 / 0x74: group 1 / 0; group 0 adds the third instance); the roll's
    # ground dust uAk09::vfunc_458 0x007578D0 -> 0x0067ECE0(0x4000065, floor material) -> ak0902 variant (material, 0)
    # uAk09 part hit (slot 164 0x00756480): shape 0 -> core burst 0x007BB450 (ak__0b / 0c); shapes 1..0x14 (and
    # 0x15..0x18 unless +0x1148 & 0x20) -> 0x007016A0(0x73) = ak0900 group 1 (only its -1 instances) on the hit joint;
    # 0x15..0x18 with the flag -> 0x74 = group 0. LP2's damage request does not say the shape: group 1 (the common case)
    ("dmg_ak09_gak_damage", "uAk09", "at", "ak0900", [1], "g=1", "uAk09 slot 164 0x00756480 -> 0x007016A0(0x73)"),
    ("grn_ak09_gak_rollattack", "uAk09", "at", "ak0902", [], "mat=0", "uAk09::vfunc_458 0x007578D0"),
    # --- thermal energy pickups uOm7000: appear uOm7000::vfunc_53 0x00871D90 -> 0x0067C1C0(0x50000F6 + size) on the
    # pickup: om700005 group = size (amount +0x1824 < 0.18 / 0.36 / 0.5 / more); taken (cThinkOm7000::vfunc_07 ->
    # 0x00872ED0) 0x50000FA + size: om700006 group = size. LP2 asks index 0x10 + size (Ewaiting) / 0x14 + size (fusing).
    # Break5 2026-12-22 (m01-VI18): replace = one om700005 per pickup (its glow element is endless; stacked, the ~3
    # sets per pickup were a bigger, yellower glow than LP1's); the sets lose the pickup's mScale (NO_PARENT_SCALE)
    ("act_om7000_ikd_ewaiting", "uOm7000", "on", "om700005", [0, 1, 2, 3], "gi=0x10 replace", "uOm7000::vfunc_53 0x00871D90"),
    ("act_om7000_ikd_fusing", "uOm7000", "at", "om700006", [0, 1, 2, 3], "gi=0x14", "0x00872ED0 (cThinkOm7000::vfunc_07)"),
    # pickup gone (time out): uOm7000::vfunc_59 0x00875A60 -> 0x008755D0 -> 0x0067C1C0(0x5000090 / 91 / 92, at the
    # pickup) by amount +0xBA4 (< 51 / 51..100 / > 100): om700002 / 003 / 004 (group -1); LP2 asks Edeath 0xD / 0xE / 0xF
    ("act_om7000_ikd_edeath", "uOm7000", "at", "om700002", [], "idx=0xD", "0x008755D0 (uOm7000::vfunc_59), small"),
    ("act_om7000_ikd_edeath", "uOm7000", "at", "om700003", [], "idx=0xE", "0x008755D0 (uOm7000::vfunc_59), middle"),
    ("act_om7000_ikd_edeath", "uOm7000", "at", "om700004", [], "idx=0xF", "0x008755D0 (uOm7000::vfunc_59), large"),
    # --- humans: a hit (LP1 kind 0 0x1C, switch case 0) = hm__04 + its em__ companion (em__01; em__00 for 0x009ACC40 units)
    ("dmg_hm___ikd_chakudandmg", "*", "at", "hm__04", [], "", "0x0067DFB0(0x1C) case 0"),
    ("dmg_hm___ikd_chakudandmg", "*", "at", "em__01", [], "", "0x0067DFB0 case 0 companion"),
    # steps / landings: LP1's hm__00 / 50 / 01 / 02 / 05 / 03 already come from lp1_snowfeel.cpp (SnowFeel), per floor
    # variant (none on a variant without instances): LP2's own walk dust is not made on LP1 stages
    ("grn_hm00_and_walketc", "*", "drop", "-", [], "", "lp1_snowfeel.cpp makes LP1's hm__ sets"),
    # anchor (grapple) shot: uHuman::vfunc_464 0x00834800 -> 0x0067C1C0(0x5000003, 0, 0, human): hm__30 on the human;
    # anchor hits the ground: 0x0067ECE0(0x40000CC, material) -> wp0000 group 1 (only -1 instances), variant (m, 0)
    ("act_hm___ikd_anchorshot", "*", "on", "hm__30", [], "", "uHuman::vfunc_464 0x00834800"),
    ("grn_wp00_ikd_anchor_chikei", "*", "at", "wp0000", [], "mat=0 idx=2", "0x0067ECE0(0x40000CC) at the anchor"),
    # idx 0x40 (uWp00::playAnchorEffect 0x00C88890) is the grapple's ROPE, from the hand to the claw: a rule here dropped
    # it as "LP2's second copy" from 2026-12-02 on, so no rope was drawn on LP1 stages (Pirate2 2026-12-24)
    # --- VS feet: 0x0067ECE0(0x4000000, material): vs__00 group 0 (50 online), variant (m, 1)
    ("grn_vs___ikd_walk_and_ashi", "*", "at", "vs__00", [0], "g=0 mat=1", "0x0067ECE0(0x4000000) case 0"),
    ("grn_vs___ikd_walk_and_ashi_pc", "*", "at", "vs__00", [0], "g=0 mat=1", "0x0067ECE0(0x4000000) case 0"),
    # uAk09 ground impact: uAk09::vfunc_460 0x00757C30 (+ quake) -> 0x0067ECE0(0x4000066, its floor material +0xFFC)
    # -> ak0904 (case 0x1D: group 1, no group-1 instances), variant (m, 0); appearing from the snow: 0x007551D0 (from
    # uAk09::vfunc_464 / vfunc_59) -> ak0905 on the unit + 0x4000060 ak0909 at the point (both case 6: group -1)
    # LP2's "secchi" is its per-step ground contact (83 per s104 tour; LP1's ak0904 impact 4-5): LP1's steps = FEET
    ("grn_ak09_gak_secchi", "uAk09", "drop", "-", [], "", "LP1: uAk09's foot set ak0907 (FEET)"),
    ("grn_ak09_gak_rolllanding", "uAk09", "at", "ak0904", [], "mat=0", "uAk09::vfunc_460 0x00757C30"),
    ("grn_ak09_gak_rolllanding_pc", "uAk09", "at", "ak0904", [], "mat=0", "uAk09::vfunc_460 0x00757C30"),
    ("grn_ak09_gak_apear_dash", "uAk09", "at", "ak0909", [], "", "0x007551D0 (uAk09 appear)"),
    # Dead3 2026-12-10: LP2's uAk09 drools from its eye when it wakes (requestProviderEffect, s223 tutorial Dongo);
    # LP1's uAk09 makes no drool set (LP1u s223 fxtrace from the drop to the hold: ak0910, ak0902, ak0900, ak__0b).
    # ak0910 = uAk09::vfunc_52 0x00754930 (set-up) -> 0x0067CB40(0x600004F, 0, 0, unit, 0, 8, 0, 0x12): group -1 (no
    # case in the kind-6 switch), but all 6 of its instances (two eye glows, joint 21: sprites + type-12 flares) are
    # group 1, so buildInstances keeps none at that moment: not twinned (what turns them on is not traced)
    ("act_ak09_gak_eye_yodare", "uAk09", "drop", "-", [], "", "LP1: no uAk09 drool (s223 fxtrace, Dead2)"),
    # uAk0B (s104) coming out: uAk0B::vfunc_61 0x0076CDA0 -> 0x007681A0 -> 0x0067C1C0(0x5000058, unit pos, dir): ak0b11
    ("act_ak0b_gak_gene_appear", "uAk0B", "at", "ak0b11", [], "", "0x007681A0 (uAk0B::vfunc_61)"),
    # LP2's Akrid step dust: LP1's Akrid feet are the FEET lines below (classes with a FEET line only)
    ("grn_ak___ikd_stepbig", "uAk09", "drop", "-", [], "", "LP1: the class's foot set (FEET)"),
    ("grn_ak___ikd_stepbig", "uAk00", "drop", "-", [], "", "LP1: the class's foot set (FEET)"),
    ("grn_ak___gak_walk", "uAk09", "drop", "-", [], "", "LP1: the class's foot set (FEET)"),
    ("grn_ak___gak_walk", "uAk00", "drop", "-", [], "", "LP1: the class's foot set (FEET)"),
    ("grn_ak___gak_walk", "uAk0B", "drop", "-", [], "", "LP1: the class's foot set (FEET)"),
    # uAk00 bursting out of the snow: 0x00729F90 (from 0x0072A6E0 / A760 / A7E0) -> 0x0067ECE0(vfunc_456 = 0x4000044
    # ak0015, ground material) and 0x0067ECE0(vfunc_461 = 0x4000045 ak0016, material) (both case 6: group -1, (m, 0))
    ("grn_ak00_gak_dashingout", "uAk00", "at", "ak0015", [], "mat=0", "0x00729F90 (uAk00::vfunc_456)"),
    ("grn_ak00_gak_dashingout", "uAk00", "at", "ak0016", [], "mat=0", "0x00729F90 (uAk00::vfunc_461)"),
    ("grn_ak00_gak_dashingout_pc", "uAk00", "drop", "-", [], "", "LP1 makes the two sets once"),
    # drool strands (type-6 streak sets): uAk00::vfunc_52 0x00733D30 set-up -> 0x0067C1C0(vfunc_455 = 0x500000C, 0, 0,
    # unit, 0, 8): ak0020 (case: group 2, only -1 instances) on the unit; uAk0B: vfunc_456 = 0x5000119 ak0b13
    ("act_ak00_gak_yodare", "uAk00", "on", "ak0020", [], "", "uAk00::vfunc_52 0x00733D30 (vfunc_455)"),
    ("act_ak0b_gak_yodare", "uAk0B", "on", "ak0b13", [], "", "uAk0B::vfunc_456 0x00762C00"),
    # uAk01 death: 0x00735B80 -> core burst (ak__0a, rule above) + kind 0 0x38 ak0100 (case 0: + em__01); its fall
    # uAk01::vfunc_327 0x0073C720 -> 0x0067ECE0(0x400004C / 4D by +0xFF8 bit 0 (case 0x17: group = id - 0x400004C))
    ("dmg_ak0a_and_coreburstxs", "uAk01", "at", "ak0100", [], "", "0x00735B80 kind 0 0x38 (uAk01 death)"),
    ("dmg_ak0a_and_coreburstxs", "uAk01", "at", "em__01", [], "", "0x0067DFB0 case 0 companion"),
    # Fx4: LP1 picks 0x400004C (group 0) when mScrAdj.mHitFlag (LP1 +0xFF8, LP2 +0xEB8) bit 0 is set, else 0x400004D
    # (group 1, direction y = 0): gfloor = group g on the floor, g + 1 off it
    ("grn_ak01_gak_ice_death", "uAk01", "at", "ak01f1", [0, 1], "g=0 gfloor", "uAk01::vfunc_327 0x0073C720 (0x400004C / 4D by mHitFlag bit 0)"),
    ("grn_ak01_gak_ice_death_pc", "uAk01", "drop", "-", [], "", "LP1 makes one set"),
    # Break5 2026-12-22: the ice shatter. LP1 0x00703250 (hold end) -> slot 0x51C(0) = uAk0B::vfunc_327 0x00763D40 /
    # uAk09::vfunc_327 0x00757E00 / uAk00 0x00730D30 -> kind 8 0x0067D420(id, unit, 0, 0x12) (group = id - base; 0x00703760
    # passes a position, the next id = group 1, only for a shot carcass): ak0bf0 0x8000019 / ak09f0 0x8000013 group 0;
    # uAk00: vtable +0x760 0x8000000 ak00f0 g0 (body), +0x768 0x8000004 ak00f1 g0 / +0x77C 0x8000007 ak00f2 g1 while
    # the claw is on (0x00701E50(1) / (0)). LP2 asks ice_death (+ _PC) / b_ice_crush2 (+ _PC), r / l_ice_crush there;
    # its own sets were brown rock chunks. "free": a world set at the carcass (it is deleted 0.2-0.3 s later, a set
    # on it would end with it; LP1's pieces fly on ~5 s).
    # up=: that far above the carcass origin (body centre; uAk09's root joint is 1.3 m up); LP1's instances sit on body joints, at the
    # carcass origin the slow pieces (2-3 cm/tick) started in the snow and were never seen
    # Break6 2026-12-23: with "joints" the pieces start on the carcass's joints (LP1's way) and LP1's joint -1 instances
    # (dust, uAk09's / uAk00's big efm_2000_00 chunks) at its origin as in LP1 (kind 8 gets the unit: its position), so no up=
    ("act_ak0b_gak_ice_death", "uAk0B", "at", "ak0bf0", [0], "g=0 free rest joints", "uAk0B::vfunc_327 0x00763D40 (0x8000019)"),
    ("act_ak0b_gak_ice_death_pc", "uAk0B", "drop", "-", [], "", "LP1 makes one set"),
    ("act_ak09_gak_ice_death", "uAk09", "at", "ak09f0", [0], "g=0 free rest joints", "uAk09::vfunc_327 0x00757E00 (0x8000013)"),
    ("act_ak09_gak_ice_death_pc", "uAk09", "drop", "-", [], "", "LP1 makes one set"),
    ("act_ak00_gak_b_ice_crush2", "uAk00", "at", "ak00f0", [0], "g=0 free rest joints", "0x00730D30 (vtable +0x760 0x8000000)"),
    ("act_ak00_gak_b_ice_crush2_pc", "uAk00", "drop", "-", [], "", "LP1 makes one body set"),
    ("act_ak00_gak_r_ice_crush", "uAk00", "at", "ak00f1", [0], "g=0 free rest joints", "0x00730D30 (vtable +0x768 0x8000004)"),
    ("act_ak00_gak_l_ice_crush", "uAk00", "at", "ak00f2", [1], "g=1 free rest joints", "0x00730D30 (vtable +0x77C 0x8000007)"),
    # Break5 2026-12-22 (s223-OB16): data post lights. LP1 uOm7100::captureUpdate 0x00877DA0, on a change of the level
    # +0x5F4 (|level - 0x50| 0 = nobody, 0x50 = taken): kind 5 0x0067C1C0(id, 0, 0, post, 0, keep, 0, 0x12) on the post.
    # Nobody: 0x50000E9 om710001 + 0x50000EA om710002 group 1 (orange halo); taken offline by your side (+0x5FA 0):
    # 0x50000EB group 0 (halo, panel and cap lights) + 0x50000EC group 2 (no instances). LP2 asks its Dataposts list
    # index 0x18 (nobody, the blue lamp) / 0x19 (taken).
    # Break5 had them OFF: made (fxtwin status 1 ok each) but nothing at the post. Break6 2026-12-23: the cause is the
    # envelope. LP1's fade +0xC 'hold while the element runs' keeps these one-shot particles (loops 1, fade 0 / 5 / 30)
    # while the kept set lives; LP2's flag (env +0xE bit 0) holds only while the emitter emits, so ours died after 35
    # ticks (1.2 s). " hold": such elements (motion kind 0) get hold 0xFFFF ticks, bit 0 cleared (Cine9's held_static for
    # the demos); " replace" ends them (the DLL ends the other idx's sets of the same list on the post, so nobody <->
    # taken swaps them). Spawned in the open on LP2h (s104): drawn and kept 8 s (scratch break6 fxtest q12.jpg).
    # LP2 asks for the post's lamp while the stage loads: the first load before our stage start (LP2's white stars
    # stayed), a later load twinned but queued and dropped at the unload (nothing). The DLL keeps a hold rule's
    # requests and asks again 1 s into the stage (lp1_fxtwin.cpp KeptFrame; door fxtwin status kept_*).
    ("act_om7100_ikd_dataposts", "uOm7100", "on", "om710001", [], "idx=0x18 fixmat=0 replace hold joint keys lp2depth", "uOm7100::captureUpdate 0x00877DA0 (0x50000E9)"),
    ("act_om7100_ikd_dataposts", "uOm7100", "on", "om710002", [1], "g=1 idx=0x18 fixmat=0 replace hold joint lp2depth", "uOm7100::captureUpdate 0x00877DA0 (0x50000EA)"),
    ("act_om7100_ikd_dataposts", "uOm7100", "on", "om710002", [0], "g=0 idx=0x19 fixmat=0 replace hold joint quads lp2depth", "uOm7100::captureUpdate 0x00877DA0 (0x50000EB)"),
    # debris (uOm862e family): LP2's twin of the contact rule asks its provider index 7 for kind-0 pieces; LP1's dust
    # comes from lp1_fxtwin.cpp's contact callback (DUST below) for every kind
    ("*", "uOm862e", "drop", "-", [], "idx=7", "LP1: om__0030..32 / om863301 from the contact (DUST)"),
    # Parity6 2026-12-06: s111 egg burst. LP1 uOm860f::vfunc_63 0x008C3B20 -> 0x0067DFB0(0xC6 = om861001, 0, 0, egg)
    # (kind 0, on the unit) for LP2's dmg_om8611_and_eggburst (census: uOm860f index 0x41)
    ("dmg_om8611_and_eggburst", "uOm860f", "on", "om861001", [], "", "uOm860f::vfunc_63 0x008C3B20 (0x0067DFB0 0xC6)"),
    # Hive8 2026-12-22 (s111-VI04): the standing egg. LP2 hangs its own egg light on it: an orange halo plus a dark card that
    # always faces the camera (read as a black patch on every egg). LP1 uOm860f::vfunc_52 0x008C3A10 -> 0x0067C1C0(
    # 0x500010A, 0, 0, egg): kind-5 table 0x00C6A7B0 -> om861002, two group -1 instances
    ("act_om8612_and_egglight", "uOm860f", "on", "om861002", [], "idx=0x42", "uOm860f::vfunc_52 0x008C3A10 (0x0067C1C0 0x500010A)"),
]

# Fx4: sets converted with LP1's SRC_COLOR / ONE look (squared; see convert)
SPARK_SETS = {"sh0001", "sh0003"}

# Akrid foot plants (lp1_fxtwin.cpp chains LP2's foot contact, uCharacterBase::vfunc_332, per class): LP1 motion foot
# event -> 0x00715A80 -> id from the class's vfunc_225 -> 0x0067ECE0(id, floor material) -> variant (material, 0)
# (LP2 class, LP1 set, group, LP1 source)
FEET = [
    ("uAk00", "ak0001", None, "uAk00::vfunc_225 0x007262C0: 0x400003B / 3C (switch case 6: group -1)"),
    ("uAk09", "ak0907", 0, "uAk09::vfunc_225 0x00754840: 0x4000062 (switch case 0x1A: group 0)"),
    ("uAk40", "ak1507", None, "uAk15 (LP2 uAk40)::vfunc_225 0x0079C9F0: 0x4000096 on foot joints 7 / 0xB / 0xF / 0x13 / 0x19 / 0x1D (case 0x28: group 0, no group-0 instances)"),
    ("uAk0B", "ak__10", None, "uAkrid::vfunc_225 0x007BA8E0: 0x4000033 (+0x1310 == 0; case 6), no variants"),
]
# Fx5: how lp1_fxtwin.cpp (hk236 on LP2's twin of LP1's footContacts) judges a class's landings. settle = seconds a
# landing / lift must hold (LP2's down bit flickers every frame: mWaistAdjust swaps at ~70 fps); ray = lp1: LP1's own
# floor test from the foot (50 up, 15 + heel x 1.25 + 1 down) decides the plant, lp2: LP2's contact (50 / 150) does,
# main: no hk236 rule, LP2's own landing contacts make the plants (hkFoot, as before Fx5; no lift sets).
# Measured: the s104 mound uAk00 70 s beside you, real LP1 43 / 61 / 54 plants -> settle 0.1 + lp1 = 46..63
# (fx5_ak00_feet). uAk09 (LP1 vtable 0x00B74710, s104 live trace 2026-12-08): LP1 1289 plants -> 646 ak0907 in 35 s
# at 125 fps, but only 225 of them hold >= 0.1 s: the rest is LP1's own IK down bit flickering every frame (more at
# higher fps), half culled by LP1's effect budget 0x0067E760; ours (LP2's landings) 142..209 = LP1's held plants.
FOOT_RULE = {"uAk00": (0.1, "lp1")}
FOOT_RULE_DEFAULT = (0.0, "main")   # LP2's own landing contacts (as before Fx5): LP1's extra uAk09 plants are its IK bit flickering at frame rate

# Fx4: an Akrid's ground-contact dust (lp1_fxtwin.cpp hooks LP2's twin of the timer, which LP2 runs but does not make
# for uAk40: +0x13F0): LP1 uAk15::vfunc_458 0x0079DDB0 (LP2 uAk15::vfunc_470 0x00A6F7D0): every 5 ticks while
# mScrAdj.mHitFlag & 0xF, 0x0067ECE0(0x4000093, floor material by a ray +-800 cm at mScrAdj.mHitPos) on the unit
# (local 0, its facing): switch byte 0x1A = group 0, variant (m, 0) -> ak1502
# (LP2 class, LP1 set, group, LP1 source)
CONTACT = [
    ("uAk40", "ak1502", 0, "uAk15::vfunc_458 0x0079DDB0 (0x4000093, case 0x1A: group 0)"),
]
# Fx4: breath (LP1 uHuman::vfunc_548 0x0083D160: every 60 ticks, outside the warm stages (0x0069DBA0), alive (slot 176),
# +0xBEC bit 13 clear -> slot 547: uHm00::vfunc_547 0x00823090 = 0x0067C1C0(0x5000002, on Wayne): hm0000 group 0, one
# instance on LP1 joint 10 (LP2 id 11, lp1_char's n + 1). lp1_fxtwin.cpp runs the timer for your character.
# (LP1 set, group, LP2 joint id, ticks, LP1 source)
BREATH = [
    ("hm0000", 0, 11, 60, "uHuman::vfunc_548 0x0083D160 -> uHm00::vfunc_547 0x00823090 (0x5000002)"),
]

# debris contact dust (lp1_fxtwin.cpp DustNow, called from lp1_unitsfx's uOm862e::vfunc_35 hook): LP1 uOm862e::vfunc_29
# 0x008DD790 -> 0x0067ECE0(0x40000B7 / B8 / B9 by the piece's kind 0 / 1..4 / 5..8, material: case 6 = group -1,
# variant (m, 0)); 0x40000C2 om863301 when the user word has 0x4000000 (case 0x49: no material instances)
DUST = ["om__0030", "om__0031", "om__0032", "om863301",
        "om863300"]   # Parity6 2026-12-06: uOm862e set-up 0x008DE050, user word & 0x4000000 -> 0x0067C1C0(0x500010D) (Lp1FxTwinRockSetup)
# Break4 2026-12-10: sets spawned whole at a point by other DLL code (no LP2 request): ak0018 = the s104 roof uAk00's
# landing (LP1 uAk00::state10 0x00734C90 step 7: vfunc_467 = 0x4000042 at the unit with the ground material under it;
# every ak0018 instance is material / group -1), spawned by lp1_audit.cpp through Lp1FxTwinSpawnAt
WHOLE = [("sl_AK", "ak0018")]


def lp1_arcs():
    out = []
    for n in ARCS:
        p = os.path.join(X.SRC1, n)
        if os.path.exists(p):
            out.append(mtlib.Arc(p))
    return out


# Break5 2026-12-22 (m01-VI18): LP1 draws a set on a unit at the unit's size 1 whatever the unit's own scale (LP1's T-ENG glow
# is as wide as an unparented copy, its lump scaled as ours); LP2 multiplies a parented set by the unit's mScale. T-ENG
# pickups (uOm7000, mScale 0.03-0.07 by amount) made the om700005 glow 15-30x smaller, hidden inside the lump.
NO_PARENT_SCALE = {"uOm7000"}


def lp2_rest_motion():
    """Break5 2026-12-22: LP2's own landing-chunk motion block (0x100: kind 2 + the ground-collision sub-block at +0x50),
    read from the player's LP2 (uAk00.arc, act_ak00_gak_b_ice_crush2, the first 0x100 block). Our 0x50 blocks with the
    collision bit have no sub-block: LP2 reads past the block and the pieces were never seen (s104 shatter)."""
    for root in (os.path.join(mtlib.ROOT, "game", "LP2"), os.path.join(mtlib.ROOT, "source-files", "LP2")):
        path = os.path.join(root, "nativePC", "arcLp2Xml", "autoArc", "uAk00.arc")
        if not os.path.exists(path):
            continue
        for e in mtlib.Arc(path).entries:
            if e.name.lower().endswith("act_ak00_gak_b_ice_crush2"):
                for el in L.parse(e.data)[1]:
                    if len(el.blocks) > 3 and el.blocks[3] and len(el.blocks[3]) == 0x100:
                        return el.blocks[3]
    return None


REST_FADE = int(os.environ.get("LP1FXTWIN_REST_FADE", "6"))   # Break6: frames of fade-out kept on rest pieces (0 = LP1's as is)


def rest_on_ground(el, tpl):
    """Break5: an LP1 bouncing piece (collision bit, no acceleration) -> LP2 motion kind 2 with LP2's sub-block: it lands
    and lies on the ground until its fade (flags 0x11 and flags2 bits 20 / 22 as LP2's chunks; damping 1 = none)."""
    m = el.blocks[3]
    if not m or len(m) != 0x50 or not struct.unpack_from("<I", m, 0)[0] & 1 or struct.unpack_from("<2f", m, 0x40) != (0.0, 0.0):
        return False
    m = bytearray(m) + bytearray(tpl[0x50:])
    L.setf(m, 0x00, "I", 0x11)
    L.setf(m, 0x04, "I", (struct.unpack_from("<I", m, 4)[0] & 0xFF00FFFF) | (struct.unpack_from("<I", tpl, 4)[0] & 0x00FF0000))
    L.setf(m, 0x40, "ff", 1.0, 0.0)
    el.blocks[3] = bytes(m)
    el.kinds = [el.kinds[0], el.kinds[1], el.kinds[2], 2]
    # Break6 2026-12-23 (m01-VI19): LP1 draws these model pieces solid until their end (s104 uAk0B, LP1e timed from the
    # kind-8 create: solid at 4 s, gone at 5 s); LP2 fades a type-5 model's alpha over the envelope's fade-out (ours went
    # see-through from 2 s, gone by 3 s). Same life (hold + fade-out), only the last REST_FADE frames fade.
    if REST_FADE and el.blocks[2] and el.kinds[2] == 1 and len(el.blocks[2]) >= 12:
        v = bytearray(el.blocks[2])
        hold, hold_r, fade, fade_r = struct.unpack_from("<4H", v, 4)
        if fade > REST_FADE:
            struct.pack_into("<4H", v, 4, hold + fade - REST_FADE, hold_r, REST_FADE, min(fade_r, REST_FADE))
            el.blocks[2] = bytes(v)
    return True


def hold_while_kept(el, lp1el=None):
    """Break6 2026-12-23 (s223-OB16): LP1 fade +0xC 'hold while the element runs' on a particle that stays on its
    emitter (motion kind 0) in a kept set -> LP2 hold 0xFFFF ticks and envelope bit 0 cleared; the set's end (the
    DLL's replace) ends it. LP2's bit 0 holds only while the emitter emits: a one-shot particle died after hold + out.
    Break7b 2026-12-23: also a motion element whose LP1 speed, acceleration and gravity are all 0 (lp1el given): the
    taken post's big yellow glow (om710002 element 960, motion kind 1, 3 particles at 70..120 cm, scale 1.1) died
    after 26 ticks, so the open post's core stayed dark. LP1 emits count x emit ticks x loops particles: they come in
    one go here (LP2 ends the unit after its cycles)."""
    env = el.blocks[2]
    if not env or len(env) < 0x10 or el.kinds[2] not in (1, 2):
        return False
    if el.kinds[3] != 0 and not (lp1el is not None and still_lp1(lp1el)
                                 and os.environ.get("LP1FXTWIN_HOLD_STILL", "1") != "0"):
        return False
    if not struct.unpack_from("<H", env, 0xE)[0] & 1:
        return False
    v = bytearray(env)
    struct.pack_into("<HH", v, 4, 0xFFFF, 0)
    struct.pack_into("<H", v, 0xE, struct.unpack_from("<H", v, 0xE)[0] & ~1)
    el.blocks[2] = bytes(v)
    # LP2 ends an effect unit after its elements' emit cycles (a set on the post ended at once: fxtwin children 0,
    # nothing drawn; spawned in the open it stayed): emit once, then wait 0xFFFF ticks (lp1_ak10_fx's endless wait)
    c = el.blocks[0]
    if c and len(c) >= 0xB8:
        c = bytearray(c)
        if lp1el is not None and lp1el.f(0x84, "H") > 1:   # Break7b: all of LP1's cycles in the one emission
            n = lp1el.f(0x80, "H") * max(1, lp1el.f(0x88, "H")) * lp1el.f(0x84, "H")
            struct.pack_into("<HH", c, 0xA8, min(n, max(1, lp1el.f(0xE, "H"))), 0)
            struct.pack_into("<HH", c, 0xB0, 1, 0)
        struct.pack_into("<HH", c, 0xAC, 0, 0)
        struct.pack_into("<HH", c, 0xB4, 0xFFFF, 0)
        el.blocks[0] = bytes(c)
    return True


def still_lp1(el):
    """Break7b: an LP1 element with a motion block whose speed, acceleration and gravity (base and random) are all 0."""
    if not el.mk:
        return True
    q = E.TYPE_SIZE[el.type] + E.FADE_SIZE[el.fk]
    return not any(el.f(q + k, "2f") != (0.0, 0.0) for k in (0x10, 0x18, 0x20))


def convert(out, log=print):
    cv = X.Converter("s223", out, log)
    cv.arcs = lp1_arcs() + cv.arcs
    cv.unit_sets = True        # no blanket near fade for effects at units (as lp1_effects.convert_unit_sets)
    cv.type6_sprites = os.environ.get("LP1FXTWIN_TYPE6", "1") != "0"   # LP1 type-6 streaks (drool, sparks) as stretched sprites (GreenEye2's way)
    # Break4 2026-12-10: type-6 strands on lp2000's ribbon cells are left out (drawn as sprites they were purple discs:
    # ak0020's drool on s104's roof Akrid); LP1FXTWIN_RIBBON6=1 = drawn as before
    cv.type6_skip_ribbon_cells = os.environ.get("LP1FXTWIN_RIBBON6", "0") != "1"
    # Fx4: LP1 trail build mode 2 (Cine9's port) in every twin set: the bullet-hit sparks (sh0001 / sh0003), the Akrid
    # snow sprays (uAk09 roll ak0902, uAk00 burst ak0015, boss contact ak1502) are mostly such ribbons. lp1_effects
    # converts them for TRAIL2 == "all" (Lumen10 makes that its default); this converter asks for it either way
    if os.environ.get("LP1FXTWIN_TRAIL2", "1") != "0":
        X.TRAIL2 = "all"
    written, missing = set(), []
    keys0 = X.COLOUR_KEYS   # Break7: option "keys" switches LP1 colour keys on per set (below)
    rest_tpl = lp2_rest_motion() if os.environ.get("LP1FXTWIN_REST", "1") != "0" else None
    rules = ["# LP1 effect twins for LP2's effect requests on LP1 stages (lp1_fxtwin.py, Fx3). Generated; do not edit.",
             "# twin <LP2 effect list> <owner class|*> <mode> <LP1 file> [g=<n>] [g2=<n>]"]
    for lp2, cls, mode, lp1, groups, opts, src in TWINS:
        rule_at = len(rules)
        rules.append("twin %s %s %s %s %s  # %s" % (lp2, cls, mode, lp1, opts, src) if opts else
                     "twin %s %s %s %s  # %s" % (lp2, cls, mode, lp1, src))
        if mode == "drop":
            continue
        # Fx4: the bullet-hit sets keep LP1's SRC_COLOR / ONE with the square baked in (Cine9's texture_sq) instead of
        # LP2's pale index 2
        cv.srccolor_sq = lp1 in SPARK_SETS and os.environ.get("LP1FXTWIN_SQ", "1") != "0"
        # Break7 2026-12-23 (s223-OB16, the cyan rim): LP1 colours some elements through key curve 2 (colour over time)
        # instead of their base colour: om710001's ring of 32 sprites round the post's cap is cyan (2, 147, 184) by its
        # keys, orange (232, 170, 3) alpha 10 by its base colour. Option "keys" = the keys' time mean (as the demo sets)
        X.COLOUR_KEYS = "all" if " keys" in " " + opts and os.environ.get("LP1FXTWIN_KEYS", "1") != "0" else keys0
        esl = "effect" + B + "sl_" + lp1[:2].upper() + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            log("twin %-34s LP1 %s: NOT FOUND in %s" % (lp2, esl, ", ".join(ARCS)))
            continue
        s = X.Lp1Set(esl, d)
        variants = [None]
        if " mat=" in " " + opts:   # LP1 passes a material: one file per variant the set has (materialNo -1 or v)
            variants = sorted({i["material"] for i in s.instances if i["material"] >= 0})
        fixmat = None
        if " fixmat=" in " " + opts:   # Break5: LP1 always passes this material (uOm7100: 0x0067C1C0(id, 0, ...)): its
            fixmat = int(opts.split("fixmat=")[1].split()[0])   # instances, one file without a _v suffix
        # Break6 2026-12-23 (m01-VI19): " joints" = LP1's instances on a body joint go to <name>_j<LP1 joint id>.efl,
        # spawned by the DLL at that joint's world position (the carcass's joints stay posed while it lies frozen); the
        # joint -1 ones stay in <name>.efl at the carcass (+ up=). LP1 s104: uAk0B's pieces start on joints 2-12, the
        # Dongo's (ak09f0) on 0 / 1 / 2 / 21 / 24 / 28; ours all came from one point 90-110 cm up, a tight pile.
        split = " joints" in " " + opts
        jl = sorted({i["joint"] for i in s.instances if i["joint"] >= 0
                     and (not groups or i["group"] in [-1] + list(groups))}) if split else []
        if jl:
            rules[rule_at] = rules[rule_at].replace(" joints", " joints=" + ",".join(str(j) for j in jl), 1)
        for g in (groups or [None]):
          for v in variants:
           for jsel in ([None] + jl if split else [None]):
            name = (lp1 if g is None else "%s_g%d" % (lp1, g)) + ("" if v is None else "_v%d" % v)
            name += "" if jsel is None else "_j%d" % jsel
            if name in written:
                continue
            els = []
            for inst in s.instances:
                if inst["material"] != -1 and inst["material"] != (fixmat if fixmat is not None else v):
                    continue
                if g is not None and inst["group"] not in (-1, g):
                    continue
                if g is None and inst["group"] != -1:
                    continue
                if split and inst["joint"] != (-1 if jsel is None else jsel):
                    continue
                el2, why = cv.element(inst, s.elements[inst["elem"]])
                if el2:
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF)
                    if mode == "on" and cls in NO_PARENT_SCALE and os.environ.get("LP1FXTWIN_NOSCALE", "1") != "0":
                        # Break5 2026-12-22: attach scaleMode (bits 24-27) 2 = the parent's scale is taken out
                        # (LP2 0x005B62A0); 0 multiplied the pickup's mScale (0.065, 0.033, 0.065) into the glow
                        a = struct.unpack_from("<I", blk, 0x70)[0]
                        L.setf(blk, 0x70, "I", (a & ~0x0F000000) | 0x02000000)
                    el2.blocks[0] = bytes(blk)
                    if " quads" in " " + opts and os.environ.get("LP1FXTWIN_QUADS", "1") != "0":
                        # Break7 2026-12-23: LP1 type 2 quads as LP1 lays them (lp1_effects.quad_exact, Cine9's): the taken
                        # post's core light = two crossed 52 x 12 cm bands at 54 / 71 / 91 / 108 cm, wider than the core, so
                        # they shine out between the open fins; as camera-facing sprites they sat inside the core, unseen
                        el2 = X.quad_exact(el2, s.elements[inst["elem"]])
                    if " rest" in " " + opts and rest_tpl:
                        rest_on_ground(el2, rest_tpl)
                    if " hold" in " " + opts:
                        hold_while_kept(el2, s.elements[inst["elem"]])
                    if " joint" in " " + opts.replace(" joints", "") and mode == "on" and inst["joint"] >= 0:
                        # Break6: on the owner's joint as LP1 (common +0x3C; the post is LP1's model, same joint ids):
                        # the halo is 102 cm above joint 6 (45 cm) = at the cap; from the origin it was inside the post
                        blk = bytearray(el2.blocks[0]); L.setf(blk, 0x3C, "i", inst["joint"]); el2.blocks[0] = bytes(blk)
                    els.append(el2)
            written.add(name)
            if not els:
                log("twin %-14s %s group %s material %s: no elements (not written)" % (name, esl, g, v))
                continue
            cv.write(X.PREFIX + "twin" + B + name + ".efl", L.build(X.draw_order(els)))
            log("twin %-14s %s group %s material %s: %d elements" % (name, esl, g, v, len(els)))
    cv.srccolor_sq = False
    rules.append("# foot <LP2 class> <LP1 set> [g=<n>] mat=0: an Akrid's foot plant, variant by LP1's floor material")
    X.COLOUR_KEYS = keys0
    for cls, lp1, g, src in FEET:
        esl = "effect" + B + "sl_AK" + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            continue
        s = X.Lp1Set(esl, d)
        vs = sorted({i["material"] for i in s.instances if i["material"] >= 0})
        settle, ray = FOOT_RULE.get(cls, FOOT_RULE_DEFAULT)
        rules.append("foot %s %s%s mat=%d settle=%g ray=%s  # %s" % (cls, lp1, "" if g is None else " g=%d" % g,
                                                                      0 if vs else -1, settle, ray, src))
        for v in (vs or [-1]):
            name = (lp1 if g is None else "%s_g%d" % (lp1, g)) + ("_v%d" % v if v >= 0 else "")
            els = []
            for inst in s.instances:
                if inst["material"] not in (-1, v) or inst["group"] not in (-1,) + ((g,) if g is not None else ()):
                    continue
                el2, why = cv.element(inst, s.elements[inst["elem"]])
                if el2:
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                    els.append(el2)
            if els:
                cv.write(X.PREFIX + "twin" + B + name + ".efl", L.build(X.draw_order(els)))
                log("foot %-14s %s material %s: %d elements" % (name, esl, v, len(els)))
    rules.append("# contact <LP2 class> <LP1 set> g=<n> mat=0: an Akrid's ground-contact dust every 5 ticks (Fx4)")
    for cls, lp1, g, src in CONTACT:
        esl = "effect" + B + "sl_AK" + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            continue
        s = X.Lp1Set(esl, d)
        vs = sorted({i["material"] for i in s.instances if i["material"] >= 0})
        rules.append("contact %s %s g=%d mat=%d  # %s" % (cls, lp1, g, 0 if vs else -1, src))
        for v in (vs or [-1]):
            name = "%s_g%d" % (lp1, g) + ("_v%d" % v if v >= 0 else "")
            els = []
            for inst in s.instances:
                if inst["material"] not in (-1, v) or inst["group"] not in (-1, g):
                    continue
                el2, why = cv.element(inst, s.elements[inst["elem"]])
                if el2:
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                    els.append(el2)
            if els:
                cv.write(X.PREFIX + "twin" + B + name + ".efl", L.build(X.draw_order(els)))
                log("contact %-14s %s material %s: %d elements" % (name, esl, v, len(els)))
    rules.append("# breath <LP1 set> g=<n> joint=<LP2 joint id> every=<ticks>: your character's breath (Fx4)")
    for lp1, g, joint, ticks, src in BREATH:
        esl = "effect" + B + "sl_HM" + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            continue
        s = X.Lp1Set(esl, d)
        els = []
        for inst in s.instances:
            if inst["group"] not in (-1, g) or inst["material"] != -1:
                continue
            el2, why = cv.element(inst, s.elements[inst["elem"]])
            if el2:
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                els.append(el2)
        if els:
            name = "%s_g%d" % (lp1, g)
            cv.write(X.PREFIX + "twin" + B + name + ".efl", L.build(X.draw_order(els)))
            rules.append("breath %s g=%d joint=%d every=%d  # %s" % (lp1, g, joint, ticks, src))
            log("breath %-14s %s: %d elements" % (name, esl, len(els)))
    for lp1 in DUST:
        esl = "effect" + B + "sl_OM" + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            continue
        s = X.Lp1Set(esl, d)
        vs = sorted({i["material"] for i in s.instances if i["material"] >= 0})
        for v in (vs or [-1]):
            name = lp1 + ("_v%d" % v if v >= 0 else "")
            els = []
            for inst in s.instances:
                if inst["material"] not in (-1, v) or inst["group"] != -1:
                    continue
                el2, why = cv.element(inst, s.elements[inst["elem"]])
                if el2:
                    blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                    els.append(el2)
            if els:
                cv.write(X.PREFIX + "twin" + B + name + ".efl", L.build(X.draw_order(els)))
                log("dust %-14s %s material %s: %d elements" % (name, esl, v, len(els)))
    for folder, lp1 in WHOLE:   # Break4
        esl = "effect" + B + folder + B + lp1
        d = cv.find(X.T_ESL, esl)
        if not d:
            missing.append(esl)
            continue
        s = X.Lp1Set(esl, d)
        els = []
        for inst in s.instances:
            el2, why = cv.element(inst, s.elements[inst["elem"]])
            if el2:
                blk = bytearray(el2.blocks[0]); L.setf(blk, 0, "I", 0xFFFFFFFF); el2.blocks[0] = bytes(blk)
                els.append(el2)
        if els:
            cv.write(X.PREFIX + "twin" + B + lp1 + ".efl", L.build(X.draw_order(els)))
            log("whole %-13s %s: %d elements" % (lp1, esl, len(els)))
    cv.write(X.PREFIX + "twin" + B + "twin_fx.txt", (chr(10).join("res %s %s" % r for r in cv.resources) + chr(10)).encode())
    cv.write(X.PREFIX + "twin" + B + "twin.txt", (chr(10).join(rules) + chr(10)).encode())
    if missing:
        log("missing LP1 sets: %s" % ", ".join(missing))
    return written


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=GAME_LPC, help="lpc folder (default game\\LP2\\nativePC\\lpc)")
    a = ap.parse_args()
    convert(a.out)


if __name__ == "__main__":
    main()
