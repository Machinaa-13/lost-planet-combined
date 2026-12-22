r"""Guard1 2026-12-22: every lpc\ texture a Mission 0 / 1 stage or cut-scene model uses is named by the stage's redirect table
(or the cut-scene's preload list), and every row has its file. A model asks for textures cache-only, so a file without a
row never loads: s223's reflection cube was fitted that way (s7 50 without the row, 64 with it). Reads the copy's files
(lp1-port\redirect_check.py --train, ~2 s); the game isn't used. s221 / s222 / s224 are known and only listed."""
import os
import subprocess
import sys

NAME = "redirect tables and files in step (s223, s104, s111, cut-scenes)"
TAGS = ("lp1", "s223", "s104", "s111", "look", "guard1")
XFAIL = None
WORK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def run(s):
    root = os.path.join(os.path.dirname(WORK), "game", s.copy, "nativePC")
    r = subprocess.run([sys.executable, os.path.join(WORK, "lp1-port", "redirect_check.py"), "--train", "--root", root],
                       capture_output=True, text=True, timeout=120)
    out = (r.stdout + r.stderr).splitlines()
    s.check("no missing file, no texture without a row", r.returncode == 0, result=out[-1:] if r.returncode == 0 else out[-40:])
