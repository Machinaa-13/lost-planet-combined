r"""Kept for queued install steps (Foes, 2026-12-02): LP1's Sepia AI script is now one of the classes in
lp1_akrid_ai.py (Foes2, 2026-12-03), which writes lpc\akrid\akrid_think.bin for every ported Akrid class (the old
lpc\akrid\ak0b_think.bin is no longer read). Same arguments:

    python lp1_ak0b_ai.py [--out <game>\nativePC\lpc] [--dry]
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lp1_akrid_ai  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description="LP1 Akrid AI scripts (all ported classes) -> lpc\\akrid\\akrid_think.bin")
    ap.add_argument("--out", default=lp1_akrid_ai.GAME2)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lp1_akrid_ai.write(a.out, a.dry)


if __name__ == "__main__":
    main()
