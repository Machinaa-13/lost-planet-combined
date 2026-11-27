"""Supplier 2026-11-26 (Chris: be able to remove LP2's T-ENG Supplier): the host rule [Rules] TEngSupplier = On | Off
(teng_supplier.cpp; notes\\engine\\weapons.md "Starting loadout and the T-ENG Supplier").
LP2 1-1 (jungle):
  - On at the level start: your supplier uWp0A in slot 5, the AI partners have theirs; rc.press 2 draws it (slot 1).
  - Off while it is in your hand: waits (pending); putting it away (rc.press 2) removes it; the equipment switch
    (rc.press 2) then does nothing; On gives it back at once (slot 5); Off takes it from slot 5 at once.
  - death + respawn (LP2's respawn, uCtrlPlayer::spawnBody keep 1): Off -> none; On set while dead -> a new one in
    slot 5 at the respawn; Off set while dead with one carried -> none (the carried unit removed).
  - AI partners keep theirs.
LP1 s223: Off at the stage load -> none (the record's slot blanked for the spawn); MISSION FAILED > Retry with Off ->
  none; On mid-game -> given; Retry with On -> LP2's own supplier at the spawn. The game is alive at the end."""
NAME = "T-ENG SUPPLIER rule: On / Off at spawn, mid-game, death + respawn (LP2 1-1, LP1 s223)"
NEEDS = None
TAGS = ("supplier",)
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _flow import skip_demos  # noqa: E402


def u32(s, target):
    v = s.read(target, 0)
    if isinstance(v, str):
        v = int(v.split()[0], 16) if v.startswith("0x") else 0
    return int(v or 0)


def my_slots(s):
    out = []
    for i in range(8):
        w = u32(s, "@player+0x%X:u32" % (0x1688 + 4 * i))
        out.append(u32(s, "@0x%08X:u32" % (w + 0x1C)) if w else 0)
    return out


def teng_slot(types):
    for i, t in enumerate(types):
        if (t >> 24) == 4 and ((t >> 16) & 0xFF) == 0x0A:
            return i
    return -1


def partner_tengs(s):
    """the AI partners' supplier slots (sNetRuleMediator member +0x3D = 1: LP2's AI partner)"""
    gm, nr = u32(s, "@0x018520C0:u32"), u32(s, "@0x01852850:u32")
    out = []
    for i in range(1, 4):
        rec = u32(s, "@0x%08X:u32" % (gm + 0x28 + 4 * i))
        if not rec or u32(s, "@0x%08X:u8" % (nr + 0x1B1 + i * 0x7C)) != 1:
            continue
        ctrl = u32(s, "@0x%08X:u32" % (rec + 0x480))
        body = u32(s, "@0x%08X:u32" % (ctrl + 0x40)) if ctrl else 0
        if not body:
            continue
        types = []
        for k in range(8):
            w = u32(s, "@0x%08X:u32" % (body + 0x1688 + 4 * k))
            types.append(u32(s, "@0x%08X:u32" % (w + 0x1C)) if w else 0)
        out.append(teng_slot(types))
    return out


def rule(s, value):
    s.ini("Rules.TEngSupplier", value)
    s.sleep(1.3)   # polled every 0.5 s, applied on the game thread
    s.check("teng.supplier reads %s" % value, s.read("teng.supplier", -1) == (1 if value == "On" else 0),
            got=s.read("teng.supplier", -1))


def slot_now(s):
    return s.read("teng.supplierSlot", -9)


def die_lp2(s, tag, while_dead=None):
    """mission die, then LP2's own respawn (its countdown); while_dead() runs once you are dead"""
    seq = s.event_seq()
    s.ok("mission", "die")
    d = s.wait_event("player_died", since=seq, timeout=10)
    s.check("%s: you died" % tag, d.get("met"))
    if while_dead:
        s.sleep(1.0)
        while_dead()
    r = s.wait_event("player_respawned", since=seq, timeout=90)
    s.check("%s: LP2 respawned you" % tag, r.get("met"))
    s.sleep(2.5)


def lp2_part(s):
    s.ini("Rules.TEngSupplier", "On")
    s.warp("lp2 1 1")
    s.wait("@player+0xB78:u8", "==", 0, timeout=20)   # standing (not in a cut-scene / the spawn drop)
    s.sleep(2.0)
    t = my_slots(s)
    s.check("LP2 On: your supplier in slot 5 at the level start", teng_slot(t) == 5, slots=["%08X" % x for x in t])
    p = partner_tengs(s)
    s.check("LP2 On: the AI partners carry theirs", p and all(x >= 0 for x in p), partners=p)

    s.ok("write", "rc.press", 2)   # draw it (LP2's T-ENG swap: slot 1 <-> 5)
    s.sleep(2.0)
    s.check("LP2 On: rc.press 2 draws it (slot 1)", slot_now(s) == 1, slot=slot_now(s))

    rule(s, "Off")
    s.check("LP2 Off in your hand: waits", slot_now(s) == 1 and s.read("teng.supplierPending", 0) == 1,
            slot=slot_now(s), pending=s.read("teng.supplierPending", 0))
    rem0 = s.read("teng.supplierRemoved", 0)
    s.ok("write", "rc.press", 2)   # put it away -> slot 5 -> taken
    s.sleep(2.5)
    t = my_slots(s)
    s.check("LP2 Off: put away, then taken (no supplier in any slot)", teng_slot(t) == -1, slots=["%08X" % x for x in t])
    s.check("LP2 Off: removed counter +1", s.read("teng.supplierRemoved", 0) == rem0 + 1)
    s.check("LP2 Off: your grenade is back in slot 1", (t[1] >> 24) == 4 and ((t[1] >> 16) & 0xFF) in range(0x15, 0x24),
            slot1="%08X" % t[1])
    s.ok("write", "rc.press", 2)   # the equipment switch has nothing to switch to
    s.sleep(1.0)
    t2 = my_slots(s)
    s.check("LP2 Off: the equipment switch skips it (slots unchanged, you are back in mode 0)",
            t2 == t and s.read("@player+0xB78:u8", -1) == 0, slots=["%08X" % x for x in t2])
    s.check("LP2 Off: the AI partners keep theirs", all(x >= 0 for x in partner_tengs(s)), partners=partner_tengs(s))

    giv0 = s.read("teng.supplierGiven", 0)
    rule(s, "On")
    s.check("LP2 On mid-game: given into slot 5 at once", slot_now(s) == 5 and s.read("teng.supplierGiven", 0) == giv0 + 1,
            slot=slot_now(s))
    rule(s, "Off")
    s.check("LP2 Off mid-game: taken from slot 5 at once", slot_now(s) == -1, slot=slot_now(s))

    # ---- death + LP2's respawn
    s.write("cheat.god", 0)
    die_lp2(s, "LP2 Off death")
    t = my_slots(s)
    s.check("LP2 Off: respawned without the supplier, with your gun", teng_slot(t) == -1 and t[0] != 0,
            slots=["%08X" % x for x in t])
    giv0 = s.read("teng.supplierGiven", 0)
    die_lp2(s, "LP2 death, On set while dead", while_dead=lambda: s.ini("Rules.TEngSupplier", "On"))
    s.check("LP2 On at the respawn: a new supplier in slot 5", slot_now(s) == 5, slot=slot_now(s),
            given=s.read("teng.supplierGiven", 0) - giv0)
    ret0 = s.read("teng.supplierRetired", 0)
    die_lp2(s, "LP2 death, Off set while dead", while_dead=lambda: s.ini("Rules.TEngSupplier", "Off"))
    t = my_slots(s)
    s.check("LP2 Off at the respawn: the carried supplier is gone", teng_slot(t) == -1 and t[0] != 0,
            slots=["%08X" % x for x in t])
    s.check("LP2 Off at the respawn: the carried one removed (retired +1)", s.read("teng.supplierRetired", 0) == ret0 + 1)


def lp1_retry(s, tag):
    s.write("cheat.god", 0)
    s.ok("mission", "die")
    r1 = s.wait("ui.lp1continue", "==", 2, timeout=20)
    s.check("%s: MISSION FAILED screen" % tag, r1.get("ok"))
    s.ok("write", "ui.lp1continue", 1)   # Retry
    r2 = s.wait("ui.lp1continue", "==", 0, timeout=60)
    s.check("%s: back in play" % tag, r2.get("ok"))
    s.sleep(3.0)


def lp1_part(s):
    s.ini("Rules.TEngSupplier", "Off")
    blk0 = s.read("teng.supplierBlocked", 0)
    s.warp("lp1 223")
    skip_demos(s, 10)   # LP1's opening cut-scenes
    s.sleep(1.5)
    t = my_slots(s)
    s.check("s223 Off: no supplier at the stage load", teng_slot(t) == -1 and t[0] != 0, slots=["%08X" % x for x in t])
    s.check("s223 Off: the spawn was made without it (blocked +1 or more)", s.read("teng.supplierBlocked", 0) > blk0)
    s.ok("write", "rc.press", 2)
    s.sleep(1.0)
    s.check("s223 Off: the equipment switch skips it", teng_slot(my_slots(s)) == -1 and s.read("@player+0xB78:u8", -1) == 0)
    lp1_retry(s, "s223 Off Retry")
    t = my_slots(s)
    s.check("s223 Off: Retry spawns you without it", teng_slot(t) == -1 and t[0] != 0, slots=["%08X" % x for x in t])
    rule(s, "On")
    s.check("s223 On mid-game: given into slot 5", slot_now(s) == 5, slot=slot_now(s))
    lp1_retry(s, "s223 On Retry")
    s.check("s223 On: Retry spawns you with LP2's own supplier (slot 5)", slot_now(s) == 5, slot=slot_now(s))


def run(s):
    s.write("cheat.god", 0)
    lp2_part(s)
    lp1_part(s)
    s.check("the game still answers at the end", s.call("read", "player").get("ok"))
