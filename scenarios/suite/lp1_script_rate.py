"""Turbo3 2026-12-24: the pauses in the Akrids' and squad's think scripts (WAITF) and the boss counter last as long on LP1
stages at every frame rate as in LP1. LP1 holds itself at 120 fps and takes 1 off per frame; in real LP1 (LP1h) all scripts that
ran lost 119-120 per second (s111's boss, s223's squad) and the boss counter grew ~120 per second. [LP1Test] Lp1ScriptRate
(dll\\src\\fpssafe.cpp, lp1_akai.cpp's hook of the script runner 0x00936090). On an LP2 map nothing changes."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _fpssafe as F  # noqa: E402

NAME = "LP1 stages: scripted pauses and the boss counter run at LP1's 120 per second at 60, 120 and 240 fps"
TAGS = ("fpssafe", "lp1", "s111", "akrid", "boss", "script")
XFAIL = None

FPS = (60, 120, 240)
DT = {f: 29.97 / f for f in FPS}
LP1 = 120.0


def run(s):
    r = F.Raw(s)

    def step(fps, n):
        s.ok("time", "step", n, "%.6f" % DT[fps], timeout=60)

    s.warp("lp1 111", fresh=True)
    s.teleport(874, 1579, -32286, settle=1.0)
    s.wait("fps.bossThink", ">", 0, timeout=20)
    s.sleep(6)                                    # its entrance; then the fight mode 0x85 runs its script
    r.pause()
    s.cleanups.append(lambda: s.write("fps.lp1Scripts", 1, undo=False))
    t = int(s.read("fps.bossThink"))

    def ready():
        """in the fight mode with a script; -> the script's context"""
        for _ in range(80):
            k = r.rd(t + 0x1A0, "u32")
            if r.rd(t + 0x220, "u8") == 0x85 and k and r.rd(k + 8, "u32") == t:
                return int(k)
            step(60, 10)
        return 0

    s.check("the boss runs its fight script", ready() != 0, mode=r.rd(t + 0x220, "u8"))

    def pause_rate(fps):
        """how much of a WAITF goes per second, over 0.6 s of frames that called the script (a busy act holds it for a while:
        the runner clears the context's +0xF98 in every call, so a frame without a call is seen and left out)"""
        got = calls = idle = 0
        k = ready()
        while calls < fps * 0.6 and idle < 40 * fps // 60 * 20:
            r.wr(k + 0xDEC, 5000, "i32")
            r.wr(k + 0xF98, 1, "u8")
            step(fps, 1)
            left, called = r.rd(k + 0xDEC, "i32"), r.rd(k + 0xF98, "u8") == 0
            if called and r.rd(t + 0x1A0, "u32") == k and 4900 < left <= 5000:
                got, calls, idle = got + 5000 - left, calls + 1, 0
                continue
            r.wr(k + 0xDEC, 0, "i32")
            idle += 1
            if idle % 5 == 0:
                step(60, 6)                       # on to the next moment with a script
            k = ready()
        r.wr(k + 0xDEC, 0, "i32")
        s.check("%d fps: 0.6 s of script frames measured" % fps, calls >= fps * 0.6, frames=calls)
        return got / max(1, calls) * fps

    def counter_rate(fps):
        for _ in range(10):
            ready()
            r.wr(t + 0x2200, 100, "i32")          # far below the charge (900)
            step(fps, fps)
            n = r.rd(t + 0x2200, "i32") - 100
            if r.rd(t + 0x220, "u8") in (0x83, 0x85) and n > 0:
                return n
        return 0

    v = {}
    for on in (0, 1):
        s.write("fps.lp1Scripts", on, undo=False)
        for fps in FPS:
            v[on, fps] = pause_rate(fps)
            s.number("pause_%s_%d" % ("on" if on else "off", fps), round(v[on, fps], 1))
    for fps in FPS:
        s.check("%d fps: a pause runs at LP1's 120 per second" % fps, abs(v[1, fps] - LP1) <= 0.02 * LP1, got=v[1, fps])
        c = counter_rate(fps)
        s.number("counter_on_%d" % fps, c)
        s.check("%d fps: the boss counter runs at LP1's 120 per second" % fps, abs(c - LP1) <= 0.02 * LP1, got=c)
    s.check("without the fix it goes by the frame: 60 fps is half of LP1, 240 twice", abs(v[0, 60] - 60) <= 2 and abs(v[0, 240] - 240) <= 5,
            fps60=v[0, 60], fps240=v[0, 240])
