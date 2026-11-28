"""Squad6 2026-11-26 (parity s223-SQ14): the squad's brains are paused under LP1's T-ENG hint page, as LP1's are.
LP1: the leader's script (0x00C71BA0) waits for 13/15 (the tutorial Akrid's death), then WAITT 0x78 = 4.0 s of GAME
time, then sets 14/1 (0x00C71C14); the hint page (global 1/1 -> page 2, 3.0 s after the death) pauses sUnit lines
0..24 (the squad's thinks too) until A / Enter. Real LP1 (Retour run3 b-d, page up 3.6-3.9 s): 13/15 -> 14/1 8.0-8.3 s
= 4.0 s + the page + LP1's 0.4 s unpause. Ours before: wall-time waits, 14/1 fired at the close (13/15 -> 14/1 6.8 s
with a 3.3 s page, run b). The members' split-up script (0x00C73080) starts at the death too and waits for 14/1 at
hm41_move[0x3C] before its run through the mode-4 door, so their flags shift with the page as well.
Here the page is held 6 s before it is closed (a player reading it)."""
NAME = "s223 squad: brains paused under the T-ENG hint page (13/15 -> 14/1 = 4 s of game time + the page)"
NEEDS = None
TAGS = ("lp1", "s223", "squad6", "squadclock")
XFAIL = None

import os
import sys
import time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402

HOLD = 6.0


class HeldFlags(Q.Flags):
    """Q.Flags, but the hint page stays up HOLD s before it is closed; open / close times kept"""
    def __init__(self, s):
        super().__init__(s)
        self.page_up = self.page_closed = None

    def pull(self):
        try:
            st = self.s.read("lp1.hintState")
        except Exception:  # noqa
            st = None
        now = time.time() - self.t0
        if st == 2 and self.page_up is None:
            self.page_up = now
        if st == 2 and self.page_closed is None:   # hold it here (teleports are refused while it is up)
            time.sleep(max(0.0, HOLD - (now - self.page_up)))
            self.s.call("write", "lp1.hintClose", "1")
            self.page_closed = time.time() - self.t0
            for _ in range(20):   # the game goes on ~0.33 s after the close
                time.sleep(0.25)
                try:
                    if self.s.read("lp1.hintState") != 2:
                        break
                except Exception:  # noqa
                    break
        for e in self.s.events(self.seq, "lp1_flag,unit_killed"):
            self.seq = max(self.seq, e.get("seq", 0) + 1)
            e["tt"] = time.time() - self.t0
            self.seen.append(e)


def run(s):
    Q.start(s)
    # page 2 shows once per session (global 2/1 = seen): clear it so the page comes up again. Runner 2026-11-28: 1/1
    # (wanted) first, then 2/1: clearing 2/1 first left 1/1 set and unseen for a frame, so globalHints showed page 2
    # at once (3.2 s into the tour, held 6 s: "game -2.0 s" in train 20261128-104248). 1/1 + 2/1 are set at the start
    # whenever an earlier scenario saw page 2 (a mission start keeps seen hints; a checkpoint Retry used to roll back).
    for kind in (1, 2):
        s.call("mission", "flag", str(kind), "1", "0")
    fl = HeldFlags(s)
    Q.walk(s, Q.TO_S1 + Q.AFTER, fl)
    for _ in range(50):
        fl.pull()
        if all(fl.when(14, n) is not None for n in range(10, 17)):
            break
        s.sleep(0.5)
    t135, t141 = fl.when(13, 15), fl.when(14, 1)
    s.check("the tutorial Akrid died (13/15)", t135 is not None)
    s.check("the hint page came up and was held", fl.page_up is not None and fl.page_closed is not None,
            up=fl.page_up, closed=fl.page_closed)
    s.check("14/1 came", t141 is not None)
    if None in (t135, t141, fl.page_up, fl.page_closed):
        return
    held = fl.page_closed - fl.page_up
    game = (t141 - t135) - held
    s.number("akrid_death_to_14_1", round(t141 - t135, 2), " s")
    s.number("page_held", round(held, 2), " s")
    s.number("death_to_14_1_game_time", round(game, 2), " s")
    s.check("14/1 after the page closed (LP1: the leader's wait is paused)", t141 > fl.page_closed, t141=t141,
            closed=fl.page_closed)
    s.check("13/15 -> 14/1 = 4.0 s of game time (LP1 4.0 + 0.4 unpause; before: 14/1 at the close)",
            3.4 <= game <= 5.0, game=round(game, 2), want="3.4..5.0")
    sq = Q.squad(s)
    late = {n: (round(fl.when(14, n) - t141, 1) if fl.when(14, n) is not None else None) for n in range(10, 17)}
    s.number("split_up_last_after_14_1", max([v for v in late.values() if v is not None] or [999]), " s")
    s.check("all split-up flags 14/10..16", all(v is not None for v in late.values()), flags=late)
    s.check("no fallback teleports after the held page (stuck timers paused too)", sq.get("fallbacks", 1) == 0,
            fallbacks=sq.get("fallbacks"))
