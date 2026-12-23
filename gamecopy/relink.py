"""Refresh a game copy's hard links under nativePC\\lpc after generators replaced files in game\\LP2 (os.replace gives a
file a new identity: the copy's old link keeps the old content, and make_game_copy.ps1 only links what's missing).

    python work\\gamecopy\\relink.py LP2i [--dry]

Only an existing copy (game\\LP2b..LP2z with its LP2DX11.exe) is accepted, so a typo or an option never becomes a new
folder. Drift's tool (2026-11-02, work\\scratch\\drift\\relink.py), in git since 2026-12-22. merge\\train.py has its own.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GAMES = os.path.join(os.path.dirname(os.path.dirname(HERE)), "game")


def relink(copy, dry=False, games=GAMES):
    """(stale links renewed, files that were missing)"""
    src = os.path.join(games, "LP2", "nativePC", "lpc")
    dst = os.path.join(games, copy, "nativePC", "lpc")
    n = new = 0
    for dp, _, fs in os.walk(src):
        for f in fs:
            a = os.path.join(dp, f)
            b = os.path.join(dst, os.path.relpath(a, src))
            if not os.path.exists(b):
                if not dry:
                    os.makedirs(os.path.dirname(b), exist_ok=True)
                    os.link(a, b)
                new += 1
            elif os.stat(a).st_ino != os.stat(b).st_ino:
                if not dry:
                    os.remove(b)
                    os.link(a, b)
                n += 1
    return n, new


def main(argv, games=GAMES):
    sys.path.append(os.path.join(HERE, "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__, options="--dry", argv=argv)
    names = [a for a in argv if a != "--dry"]
    if len(names) != 1:
        print(__doc__)
        return 2
    dry = "--dry" in argv
    n, new = relink(safeargs.copy_name(names[0], games), dry, games)
    print("relinked", n, "stale,", new, "new", "(dry)" if dry else "")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
