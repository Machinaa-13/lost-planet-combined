r"""Loadout1 2026-12-08 (parity m01-PF15, Chris 12-08: "LP1 missions start with what LP1 gives"): your weapons and
rounds on LP1 stages follow LP1's player record (cPlayer::PlInfo), not LP2's carried loadout.
Real LP1 (game\LP1o, work\scratch\loadout1\lp1\m0.json / all_all.json; code: cMissionBase::start 0x009CF8F0 ->
PlInfo reset 0x009AC4B0, createStage 0x009ADAA0 -> stage changes 0x009AC740, stage end cStageBase::vfunc_07 -> store
0x009AC500):
  - mission start: MG (uWp01, 300 rounds = its parameter row's start count, magazine 50), hand grenades (uWp08
    variant 4, 10), anchor; Mission 0 (s223) has no grenades (0x009AC740 clears the slot);
  - MISSION FAILED > Retry: the same start set again, full counts (s223 at h31 after 200 / 77: 300; s104 211 / 6:
    300 / 10; s111 at h2 after 99 / 3 then 40 / 1: 300 / 10);
  - a stage change inside a mission keeps what you carry (s104 -> s111 with 155 / 4: 155 / 4).
Ours ([Rules] Loadout = Game, default; lp1\lp1_loadout.cpp): the same, with LP1's weapons as their LP2 twins (uWp30 MG,
uWp15 grenades, uWp00 anchor). Before (main 01a87ca, LP2r): LP2 carried the last life's weapons everywhere (s223 start
MG 350 + uWp15 325, Retry = the rounds at the death). [Rules] Loadout = Custom leaves LP2's spawn alone.
  1. fresh s223 (Mission 0): MG 300 in slot 0, no grenades, anchor in slot 6.
  2. s223: MG down to 200, checkpoint h31, down to 77, die, Retry: MG 300, no grenades.
  3. fresh s104 (Mission 1): MG 300, grenades 10, anchor.
  4. s104: 211 / 6, die, Retry: 300 / 10.
  5. s104 -> s111 with 155 / 4: still 155 / 4 at s111.
  6. s111: 99 / 3, checkpoint h2, 40 / 1, die, Retry: 300 / 10.
  7. [Rules] Loadout = Custom: MG at 123, a fresh s104 applies nothing (lp1.loadoutApplied 0, MG still 123)."""
NAME = "LP1 start loadout: MG 300 + 10 grenades (Mission 1), none in Mission 0; Retry = the start set; stages carry"
NEEDS = None
TAGS = ("lp1", "loadout", "continue")
XFAIL = None

MG, GREN, ANCHOR = 0x30, 0x15, 0x00


def slot_unit(s, slot):
    return s.read("@player+0x%X:u32" % (0x1688 + 4 * slot)) or 0


def loadout(s):
    """{slot: (model, magazine, carried)} of the weapons you hold"""
    out = {}
    for i in range(8):
        w = slot_unit(s, i)
        if not w:
            continue
        tid = s.call("read", "@0x%08X:u32" % (w + 0x1C), unsafe=True).get("value") or 0
        v = s.call("read", "@0x%08X:u32" % (w + 0x20FC), unsafe=True).get("value") or 0
        out[i] = ((tid >> 16) & 0xFF, v & 0xFFFF, (v >> 16) & 0xFFFF)
    return out


def find(lo, model):
    for slot, (m, mag, car) in lo.items():
        if m == model:
            return slot, mag, car
    return None


def set_rounds(s, model, carried):
    lo = loadout(s)
    f = find(lo, model)
    if not f:
        return False
    w = slot_unit(s, f[0])
    mag = min(f[1], carried)
    s.ok("write", "@0x%08X:u32" % (w + 0x20FC), mag | (carried << 16), unsafe=True)
    return True


def show(lo):
    return {k: "%02X %d/%d" % v for k, v in sorted(lo.items())}


def settle_loadout(s, seconds=6.0):
    """the loadout once it stops changing (ours applies LP1's set a few frames after the body stands)"""
    last, same = None, 0
    for _ in range(int(seconds / 0.5)):
        lo = loadout(s)
        same = same + 1 if lo == last else 0
        last = lo
        if same >= 3 and lo:
            break
        s.sleep(0.5)
    return last or {}


def die_and_pick(s, pick):
    s.call("cheat", "god", "off")
    s.ok("mission", "die")
    r = s.wait("ui.lp1continue", "==", 2, timeout=15)
    if not r.get("ok"):
        return False
    s.sleep(1.0)
    s.ok("write", "ui.lp1continue", pick)
    r = s.wait("ui.lp1continue", "==", 0, timeout=45)
    s.call("cheat", "god", "on")
    s.sleep(1.5)
    return bool(r.get("ok"))


def skip(s):
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)


def run(s):
    s.ini("LP1Test.Lp1Continue", 1)
    s.ini("Rules.BattleGauge", 0)
    s.ini("Rules.Loadout", "Game")
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))

    # 1. Mission 0 start
    s.warp("lp1 223", fresh=True)
    skip(s)
    lo = settle_loadout(s)
    s.check("1. s223 start: MG 300 in slot 0", find(lo, MG) and find(lo, MG)[0] == 0 and find(lo, MG)[2] == 300, loadout=show(lo))
    s.check("1. s223 start: no hand grenades (LP1 0x009AC740)", not find(lo, GREN) and not find(lo, 0x08), loadout=show(lo))
    s.check("1. s223 start: the anchor in slot 6", 6 in lo and lo[6][0] == ANCHOR, loadout=show(lo))

    # 2. Mission 0 checkpoint h31 + Retry
    set_rounds(s, MG, 200)
    s.ok("mission", "fire", "h31")
    s.sleep(1.0)
    s.check("2. checkpoint h31", s.ok("mission", "status")["checkpoint"].get("from") == "h31")
    set_rounds(s, MG, 77)
    s.check("2. died and Retried", die_and_pick(s, 1))
    lo = settle_loadout(s)
    f = find(lo, MG)
    s.check("2. s223 Retry at h31: MG 300 again (LP1 builds you new), no grenades", f and f[2] == 300 and not find(lo, GREN),
            loadout=show(lo))

    # 3. Mission 1 start
    s.warp("lp1 104", fresh=True)
    skip(s)
    lo = settle_loadout(s)
    f, g = find(lo, MG), find(lo, GREN)
    s.check("3. s104 start: MG 300 (slot 0)", f and f[0] == 0 and f[2] == 300, loadout=show(lo))
    s.check("3. s104 start: hand grenades 10", g and g[2] == 10, loadout=show(lo))
    s.check("3. s104 start: the anchor in slot 6", 6 in lo and lo[6][0] == ANCHOR, loadout=show(lo))

    # 4. Retry with the stage-start checkpoint h7
    set_rounds(s, MG, 211)
    set_rounds(s, GREN, 6)
    s.check("4. died and Retried", die_and_pick(s, 1))
    lo = settle_loadout(s)
    f, g = find(lo, MG), find(lo, GREN)
    s.check("4. s104 Retry: MG 300, grenades 10", f and g and f[2] == 300 and g[2] == 10, loadout=show(lo))

    # 5. stage change inside Mission 1
    set_rounds(s, MG, 155)
    set_rounds(s, GREN, 4)
    s.warp("lp1 111")
    lo = settle_loadout(s)
    f, g = find(lo, MG), find(lo, GREN)
    s.check("5. s104 -> s111 keeps what you carry: MG 155, grenades 4", f and g and f[2] == 155 and g[2] == 4, loadout=show(lo))

    # 6. a later checkpoint and Retry
    set_rounds(s, MG, 99)
    set_rounds(s, GREN, 3)
    s.ok("mission", "fire", "h2")
    s.sleep(1.0)
    s.check("6. checkpoint h2", s.ok("mission", "status")["checkpoint"].get("from") == "h2")
    set_rounds(s, MG, 40)
    set_rounds(s, GREN, 1)
    s.check("6. died and Retried", die_and_pick(s, 1))
    lo = settle_loadout(s)
    f, g = find(lo, MG), find(lo, GREN)
    s.check("6. s111 Retry at h2: MG 300, grenades 10 (not the checkpoint's 99 / 3)", f and g and f[2] == 300 and g[2] == 10,
            loadout=show(lo))

    # 7. the switch: Custom leaves LP2's spawn alone
    set_rounds(s, MG, 123)   # LP2 carries this into the next load when nothing applies LP1's set
    s.ini("Rules.Loadout", "Custom")
    s.warp("lp1 104", fresh=True)
    skip(s)
    lo = settle_loadout(s)
    f = find(lo, MG)
    s.number("custom_mg_rounds", f[2] if f else -1, "")
    s.check("7. Loadout=Custom: LP1's set not applied (LP2 carried MG 123)",
            s.read("lp1.loadoutApplied", -1) == 0 and f and f[2] == 123,
            applied=s.read("lp1.loadoutApplied", -1), loadout=show(lo))
