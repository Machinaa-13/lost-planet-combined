r"""Sound 2026-11-24: every music / voice / radio click / SE / ambience cue of s223 in LP1's order and timing (tour of
lp1ref\views\s223.txt, baseline scenarios\baselines\audio_s223.json from real LP1; helper _cues.py). Long (a 3-4 min
tour): opt-in, `--tags audio` / `--only audio_cues_s223`."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _cues  # noqa: E402

NAME = "audio: s223 cue list matches LP1 (music, voices, pages, clicks, SE, ambience)"
NEEDS = None
TAGS = ("audio", "cues", "s223")
XFAIL = None
OPT_IN = True


def run(s):
    _cues.run_stage(s, "s223")
