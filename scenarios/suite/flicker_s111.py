"""Flake2 (2026-11-06): LP1 effects don't flicker in s111. Same method as flicker_s104.py (see _flicker.py): game camera,
HUD hidden, partners off; at each point 150 still frames + a 360 degree turn (330 frames); fx-off control turn at the
first point; the frame's temporary vertex buffer must never run full. Points: from work/scratch/flake2/survey_s111.csv."""
# Flake2 2026-11-06
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _flicker as F

NAME = "s111 effects: no one-frame flashes at survey points"
TAGS = ("fx", "render", "slow")
# start; hive lower floors 37, 33, 49 (the busiest survey points); the uAk40 arena (101, 100). Survey 2026-11-06 (god,
# partners off, 103 points incl. the hive floors): 0.06 whole-frame flashes per turn, effects off at the control points
# no lower. Note: the arena was checked without the boss fight running.
POINTS = [(883, -163, -13438), (-4732, -1652, -31017), (-2499, -1754, -31267), (1811, -1745, -32939),
          (-1438, 1573, -34612), (166, 1563, -35439)]


def run(s):
    F.run_points(s, 111, POINTS)
