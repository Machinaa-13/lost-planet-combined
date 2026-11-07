"""Flake (2026-11-05) / Flake2 (2026-11-06): LP1 weather / effects don't flicker in s104. Game camera, HUD hidden,
partners off, at 4 survey points (work/scratch/flake2/survey.py): 150 still frames + a 360 degree turn (330 frames),
plus a fx-off control turn at the first point and the temporary vertex buffer check (see _flicker.py).
Points: 0 = near the start; 18, 30, 36 = the worst spots of the 2026-11-06 survey before the temp-VB fix
(36: 6-15 whole-frame / 152-240 region flashes per turn before, 0-1 / 5-8 after; fx off 0 / 0-7)."""
# Flake2 2026-11-06: rewritten on the shared helper _flicker.py (more points, fx-off control, temp vertex buffer check)
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _flicker as F

NAME = "s104 effects: no one-frame flashes at 4 survey points"
TAGS = ("fx", "render", "slow")
POINTS = [(1529, -17458, 6841), (-1384, -17187, 8629), (1527, -17541, 11169), (-8894, -17584, 9074)]


def run(s):
    F.run_points(s, 104, POINTS)
