"""Squad3 2026-11-24: shared s223 tour for the squad scenarios (helper, not a scenario).
The same steps as the real-LP1 measurement (work\\scratch\\squad3\\lp1_akrid.py, real LP1 game\\LP1i): the zones in
walking order up to s1 (group 20 = the tutorial Akrid wakes, 13/16), then on to the split-up (h11, s2, h12, h15, h13)."""
import time

TO_S1 = [(19500, 30, -49350, 4), (19450, 30, -49205, 2), (18900, 30, -49000, 4), (17855, 40, -49192, 12),
         (17100, 100, -48950, 2), (17074, 100, -48754, 2), (17064, 1443, -50021, 18), (17590, 1518, -50455, 3),
         (17585, 1518, -50465, 1), (17475, 1518, -50850, 6), (17448, 1518, -52000, 4), (17448, 1518, -52500, 6),
         (17475, 1518, -52720, 3), (17465, 1250, -53735, 3), (17017, -37, -54000, 1), (16900, -14, -53500, 0)]
AFTER = [(16900, -14, -53500, 5), (16842, -27, -55753, 10), (16895, -2, -56125, 1), (16862, 7, -56208, 10),
         (15675, 101, -55700, 10), (13425, 86, -54925, 4), (13250, 86, -54802, 10)]


def start(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.party(False)
    s.cleanups.append(lambda: s.party(True))
    # Flow4 2026-11-26: a mission start, also when an earlier scenario left s223 at a later checkpoint: a plain
    # same-stage warp is a continue, and after h31 the squad (group 50) stays asleep (LP1: groups awake at the
    # checkpoint are not made again), so its members neither die nor drop (s223_squad_body_drops after s223_retry_h31_groups)
    s.warp("lp1 223", fresh=True)
    for _ in range(60):   # a fresh start plays LP1's opening cut-scenes: skip them as a player would
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)
    s.sleep(2.0)
    # Squad12 2026-12-02: LP1's fights are SOLO. Copies take Chris's [Rules] Lp1Partners=On (ini_sync), so the co-op life
    # factor counts 3 bots (x1.75: the tutorial Akrid died 19-21 s after its wake instead of LP1's 9.8-19.0) even with the
    # party off. Force the solo factor (as m01_hits_to_kill / s223_ak10_weakspot do); the copy's own rule comes back after.
    try:
        s.call("mission", "tough", "humans", "1", "bots", "0")
        s.cleanups.append(lambda: s.call("mission", "tough", "auto"))
    except Exception:  # noqa  (builds without the toughness module)
        pass


class Flags:
    """lp1_flag events with their time (s since the tour started)"""
    def __init__(self, s):
        self.s, self.seq, self.t0, self.seen = s, s.event_seq(), time.time(), []

    def pull(self):
        try:   # Hint.md: LP1's hint page (page 2 after the tutorial Akrid) holds the game until closed; LP1 run: Enter
            if self.s.read("lp1.hintState") == 2:
                self.s.call("write", "lp1.hintClose", "1")
        except Exception:  # noqa  (builds without hint screens)
            pass
        for e in self.s.events(self.seq, "lp1_flag,unit_killed"):
            self.seq = max(self.seq, e.get("seq", 0) + 1)
            e["tt"] = time.time() - self.t0
            self.seen.append(e)

    def when(self, kind, no, value=1):
        for e in self.seen:
            if e.get("kind") == "lp1_flag" and e.get("fkind") == kind and e.get("no") == no and e.get("value") == value:
                return e["tt"]
        return None

    def gwhen(self, kind, no, value=1):   # Squad7 2026-12-10: the event's game time (gt; s), None if unknown
        for e in self.seen:
            if e.get("kind") == "lp1_flag" and e.get("fkind") == kind and e.get("no") == no and e.get("value") == value:
                return e.get("gt")
        return None

    def killed(self, cls):
        for e in self.seen:
            if e.get("kind") == "unit_killed" and e.get("class") == cls:
                return e["tt"]
        return None

    def wait(self, kind, no, timeout=5.0, every=None):
        """Squad7 2026-12-24: the flag's time, pulling until it comes (None after `timeout` s). TO_S1 ends with a 0 s
        step: s1 fires in the next mission frame and the door's lp1_flag event follows, so one look right after the
        walk missed 13/16 in 1 of 5 runs (Pirate2, s223_akrid_squad_target) although the squad then killed the Akrid."""
        end = time.time() + timeout
        while True:
            self.pull()
            if every:
                every()
            t = self.when(kind, no)
            if t is not None or time.time() >= end:
                return t
            self.s.sleep(0.25)


def walk(s, steps, flags, every=None):
    for (x, y, z, wait) in steps:
        s.teleport(x, y + 30, z, settle=0)
        end = time.time() + wait
        while time.time() < end:
            flags.pull()
            if every:
                every()
            s.sleep(0.4)
    flags.pull()


def squad(s):
    return s.call("mission", "squad")
