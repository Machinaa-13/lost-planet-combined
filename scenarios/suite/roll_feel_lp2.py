"""Roll 2026-11-28 (Chris, playing: a swap during a roll contorts the body; crouched, W + C right away rolls at once).
LP2 1-1, from the level start along the camera: a gun swap and a T-ENG (equipment) swap pressed during a roll start
right after it on the upper body (no swap motion over the roll, feel.swapRollFrames 0), a roll during a fresh swap
starts the swap over after it, the old path ([Feel] SwapAfterRoll=0) shows the contortion; crouch key: crouched +
W and C at once stands up, moving 0.4 s first rolls, standing + running rolls at once, CrouchRollDelay=0 = old.
Helpers: _roll.py."""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _roll as R  # noqa: E402

NAME = "roll: swap held until the roll ends, crouch key from crouch (LP2 1-1)"
NEEDS = "lp2 1 1"
TAGS = ("roll", "feel")
XFAIL = None
HOME = (862.6, -5349.9, 35894.3)  # LP2 1-1 default spawn


def run(s):
    R.setup(s)
    # not the spawn: Chris-like copies spawn at x -237 in front of a 0.8 m step (train 20261128-151222); this spot
    # (the default spawn) has ~11 m of gentle slope along the start camera
    home = HOME
    R.find_line(s, home)
    R.leg_roll_swap(s, home, R.GUN, tag="gun: ")
    R.leg_roll_swap(s, home, R.TENG, tag="T-ENG: ")
    R.leg_roll_swap(s, home, R.TENG, tag="T-ENG back: ")
    R.leg_roll_during_swap(s, home, tag="reverse: ")
    R.leg_old_path(s, home, tag="old: ")
    R.leg_crouch(s, home, tag="crouch: ")
