r"""Lumen12 2026-12-02 (s111-VI23): our Akrid on LP1 stages lit like LP1's, not near-black silhouettes.
- lp1_akspec.py's table is loaded on the LP1 stage (LPC.log "extra table lpc\akrid\redirect_lp1_akspec.txt"), and with
  uAk01 spiders alive only aArea_1_08.arc's own copy of LP2's ak01 materials (fresnel -0.01 / bias 1.36 / power 50 /
  env 0.4: no specular, no reflection) is left in memory (2; 4 without the table; read-only scans of the copy's
  process) and LPC.log shows the units' ak01 redirected to lpc\akrid\spec\ak01. (LP1's neutral cube: a number only;
  LP2 doesn't bind it for these materials, Lumen18 2026-12-04.)
- env_mod's lights: LP1's s111 attr-8 sun as a per-pixel 0x2000 sun, mostly specular (uLight +0x24 bit 8, +0x2C about
  -0.9), in LP1's colour (by ratio: lp1_shadowlights dims it near the shadow lights); OBJ_Light soft only (+0x24 bit 2
  without bit 8, so no gloss); no light left in LP2's human rig group 0x12000. (Doors1 2026-12-22: LP1's own values;
  before, the same two lights were written as +0x2C = -1 with colour x 0.25 and +0x2C = 1.)
Data: lp1_akspec.py (train --data), env_mod.py --stage s111 --area aArea_1_08 (manual)."""
import ctypes
import ctypes.wintypes as W
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _akmask  # noqa: E402

NAME = "s111 Akrid with LP1's sheen (LP1 material words + specular sun)"
NEEDS = "lp1 111"
TAGS = ("lp1", "s111", "look", "akspec")
XFAIL = None

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def _scan(pid, pat):
    """addresses of `pat` in the process's committed readable memory (read only)"""
    k = ctypes.windll.kernel32
    h = k.OpenProcess(0x0410, False, pid)
    if not h:
        return None

    class MBI(ctypes.Structure):
        _fields_ = [("BaseAddress", ctypes.c_void_p), ("AllocationBase", ctypes.c_void_p), ("AllocationProtect", W.DWORD),
                    ("RegionSize", ctypes.c_size_t), ("State", W.DWORD), ("Protect", W.DWORD), ("Type", W.DWORD)]
    addr, hits, mbi = 0, [], MBI()
    try:
        while addr < 0xFFFF0000 and k.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            base, size = mbi.BaseAddress or 0, mbi.RegionSize
            if mbi.State == 0x1000 and mbi.Protect & 0xEE and not mbi.Protect & 0x100:
                # Lumen18: read in 1 MB pieces (overlapping by the pattern length): one big read of a live heap region
                # fails whole when any page of it changes state mid-read, and the region's hits were then missed
                step = 1 << 20
                for o in range(0, size, step):
                    want = min(step + len(pat) - 1, size - o)
                    buf = ctypes.create_string_buffer(want)
                    n = ctypes.c_size_t()
                    if not k.ReadProcessMemory(h, ctypes.c_void_p(base + o), buf, want, ctypes.byref(n)):
                        continue
                    d = buf.raw[:n.value]
                    i = d.find(pat)
                    while 0 <= i < step:
                        hits.append(base + o + i)
                        i = d.find(pat, i + 1)
            addr = base + size
    finally:
        k.CloseHandle(h)
    return hits


def _f(s, addr):
    v = s.read("@0x%08X:f32" % addr)
    return v if isinstance(v, (int, float)) else None


def run(s):
    bad, mean = _akmask.bad_masks(_akmask.lpc_of(s))     # Hive10 2026-12-23: the light checks below pass without the masks
    s.check("LP1's specular masks are on the %d Akrid models where LP2's are white" % len(_akmask.MASKED), not bad, bad=bad, mean=mean)
    s.call("cheat", "god", "on")
    s.call("cheat", "notarget", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("cheat", "notarget", "off"))
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), "rb").read().decode("latin1")
    s.check("lp1_akspec's table loaded on the LP1 stage", "redirect_lp1_akspec.txt" in log)
    # spiders: go where they are (r10's bridge), let them load
    s.teleport(-918, 1203, -26805, settle=3.0)
    st = s.call("units", "--class", "uAk01", "--limit", "5")
    n01 = len(st.get("units") or [])
    s.number("uAk01", n01)
    s.check("uAk01 spiders are alive", n01 > 0)
    pid = (s.call("status") or {}).get("pid")
    # LP2's ak01 has 2 materials with these words; aArea_1_08.arc carries its own copy of the model (loaded with the
    # area: 2 hits) and the units' copy came from uAk01.arc (2 more, measured 4 before lp1_akspec): with the table the
    # units draw lpc\akrid\spec\ak01 (LP1's words + the cube), so only the area archive's 2 are left
    # Lumen18: a scan of the live process is a snapshot: freed heap can still hold an old copy of the words for a
    # while, and a region can change mid-scan. Up to 4 scans 2 s apart; the fewest LP2 word hits count (a real
    # leftover LP2 material stays in every scan)
    hits = cube = None
    for attempt in range(4 if pid else 0):
        if attempt:
            s.sleep(2.0)
        h1 = _scan(int(pid), struct.pack("<4f", -0.01, 1.36, 50.0, 0.4))
        if h1 is not None and (hits is None or len(h1) < len(hits)):
            hits = h1
        if hits is not None and len(hits) <= 2:
            break
    s.number("lp2_ak01_materials", -1 if hits is None else len(hits))
    s.check("the spiders' ak01 is lp1_akspec's (only the area archive's own 2 LP2 ak01 materials left)",
            hits is not None and len(hits) <= 2, hits=hits and ["0x%08X" % a for a in hits[:6]])
    log = open(os.path.join(ROOT, "game", s.copy, "LPC.log"), "rb").read().decode("latin1")
    s.check("the units' ak01 is redirected to lpc\\akrid\\spec\\ak01 (LPC.log)",
            "-> lpc\\akrid\\spec\\ak01 ok" in log)
    # Lumen18 2026-12-04: the cube string count is a number only, not a check. Measured on LP2g: LP2 does NOT bind the
    # cube for the Akrid materials (in memory their word 9 (_CM) is 0 and no rTexture lpc\akrid\spec\lp1_env_CM
    # exists; the file's word 9 = the cube). The 0-3 strings the old check found were the file loader's path buffers
    # (passed or failed by chance: the train's 2nd failure). Open for the look owner (Lumen18.md): VS materials
    # (word 0 0x81000043) keep their cube, Akrid ones (0x8000C023 ...) don't.
    cube = _scan(int(pid), b"lpc\\akrid\\spec\\lp1_env_CM") if pid else None
    s.number("cube_strings", -1 if cube is None else len(cube))
    # the light half is env_mod's (a --manual install step): judged only once this copy's s111 env data has it
    rep = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "s111", "env", "env_report.json")
    try:
        env_new = "OBJ_LightSpec" in open(rep, "rb").read().decode("latin1")
    except OSError:
        env_new = False
    s.number("env_mod_spec_sun_data", int(env_new))
    if not env_new:
        return   # (env_mod.py --stage s111 --area aArea_1_08 not installed in this copy yet: light checks skipped)
    us = s.call("lights", "units", "uInfiniteLight").get("units") or []
    spec = diff = rig = 0
    for line in us:
        a = int(line.split()[0], 16)
        g = s.read("@0x%08X:u32" % (a + 0x28))
        b = _f(s, a + 0x2C)
        c = [_f(s, a + 0x40 + 4 * i) for i in range(3)]
        if g == 0x12000:
            rig += 1
        at = s.read("@0x%08X:u32" % (a + 0x24)) or 0
        # colour: LP1's (5.0, 3.96, 3.0), x lp1_shadowlights' dim at run time: by ratio
        if g == 0x2000 and at & 8 and b is not None and b < -0.85 and None not in c and c[2] > 0.05 and \
                c[0] > 0.3 and abs(c[0] / c[2] - 5.0 / 3.0) < 0.1:
            spec += 1
        if g == 0x2000 and at & 0xA == 2:
            diff += 1
    s.number("spec_suns", spec)
    s.check("a mostly specular 0x2000 sun with LP1's attr-8 colour (OBJ_LightSpec)", spec >= 1, lights=len(us))
    s.check("OBJ_Light is soft only (mAttr 2, no gloss)", diff >= 1)
    s.check("no light left in LP2's human rig group 0x12000 (moved to 0x10000)", rig == 0, rig=rig)
