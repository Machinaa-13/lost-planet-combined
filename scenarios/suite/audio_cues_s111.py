r"""Sound 2026-11-24: every music / voice / radio click / SE / ambience cue of s111 in LP1's order and timing (tour of
lp1ref\views\s111.txt, baseline scenarios\baselines\audio_s111.json from real LP1; helper _cues.py). Long (a 2-3 min
tour): opt-in, `--tags audio` / `--only audio_cues_s111`."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _cues  # noqa: E402

NAME = "audio: s111 cue list matches LP1 (music, voices, pages, clicks, SE, ambience)"
NEEDS = None
TAGS = ("audio", "cues", "s111")
XFAIL = None
OPT_IN = True


def run(s):
    _cues.run_stage(s, "s111")
