"""Flake2 (2026-11-06): LP1 effects don't flicker in s223. Same method as flicker_s104.py (see _flicker.py): game camera,
HUD hidden, partners off; at each point 150 still frames + a 360 degree turn (330 frames); fx-off control turn at the
first point; the frame's temporary vertex buffer must never run full. Points: from work/scratch/flake2/survey_s223.csv."""
# Flake2 2026-11-06
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _flicker as F

NAME = "s223 effects: no one-frame flashes at survey points"
TAGS = ("fx", "render", "slow")
# start, then the busiest points of the 2026-11-06 survey (god, partners off; 74 of 100 points done: 0.09 whole-frame
# flashes per turn, effects on no worse than off at the control points): 60, 26, 19.
POINTS = [(16624, 72, -50928), (15020, 172, -50518), (2456, 102, -57464), (4516, 72, -60279)]


def run(s):
    F.run_points(s, 223, POINTS)
