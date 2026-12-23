"""The neutral picture settings of the test copies, and what a copy's LPC.ini has instead.

    python work\\gamecopy\\neutral.py [LP2r ...]                  the copies that differ (default: all); only reads
    python work\\gamecopy\\neutral.py --fix LP2r --name <You>     writes the neutral values into that copy's LPC.ini

--fix changes only the keys that differ (an extra switch is removed; a missing key is added only when the DLL's default
isn't the neutral value). The old file stays beside it as LPC.ini.bak-neutral. It refuses game\\LP2, a running copy, and a
copy whose CLAIM.txt doesn't name you (no claim at all is fine).

Why (2026-12-23): a day of pictures was measured on LP2r with BrightnessLP1=1.5 while every other copy and Chris's game
had 1. pool.py claim and release now print every difference as a warning; they never refuse and never change a copy.

To add a key, add a line to NEUTRAL below: that is the only place. In the WHOLE sections a key that isn't in the table
is a difference by itself (somebody's switch left behind); IGNORED holds the ones that don't touch the picture.
Chris's game\\LP2 has his own taste (FilterGamma 0.4, FilterSaturation 0.1, FOV, desktop size): never a model for these.
"""
import argparse
import os
import re
import sys

import ini_sync

GAME = ini_sync.GAME

# section, key, neutral value, what the DLL takes when the key is missing (left out: the neutral value)
NEUTRAL = [
    ("Display", "Resolution", "1600x900", "Desktop"),
    ("Display", "BrightnessLP1", "1"),
    ("Display", "BrightnessLP2", "1"),
    ("Display", "ExposureLP1", "0"),
    ("Display", "ExposureLP2", "0"),
    ("Display", "Gamma", "1"),
    ("Display", "BloomFollow", "0.5"),
    ("Display", "HdrFloat16", "1"),
    ("Display", "WeatherParticles", "Small"),
    ("Display", "WeatherOpacity", "100"),
    ("Camera", "FOV", "71", "0"),                 # the copies' value (notes\\engine\\effects.md); 0 = LP2's 45
    ("Camera", "FOVVitalSuit", "0"),              # 0 = LP2's VS view scaled like FOV; FOVVehicle is its old name
    ("Camera", "FOVVehicle", "0"),
    ("Camera", "FOVFirstPerson", "80", "0"),
    ("Camera", "Lp1CameraStyle", "0"),
    ("Feel", "FirstPerson", "0"),
    ("UI", "Theme", "LostPlanet", "Halo"),
    ("Dev", "LightFps", "0"),                     # light.py's 640x360 mode, normally off again after a run
    ("LP1Look", "Brightness", "1"),
    ("LP1Look", "LP1Filter", "1"),
    ("LP1Look", "FilterGamma", "1", "0.75"),      # LP1's own filter in full; Chris's 0.4 / 0.1 are his taste
    ("LP1Look", "FilterSaturation", "1", "0.5"),
    ("LP1Test", "Effects", "1"),
    ("LP1Test", "Mission", "1"),
    ("LP1Test", "AreaScript", "1"),
    ("LP1Test", "Lp1IceCore", "1"),
    ("LP1Test", "ExtraRedirect", "lpc\\redirect_lp1_objmasks.txt", ""),
    ("LP1Test", "RedirectScene", "aArea_1_08", ""),
]
WHOLE = ("LP1Look", "LP1Test")
IGNORED = [("LP1Test", r"Redirect"),              # the last warp's tables: run state, the next warp replaces it
           ("LP1Test", r"LogRequests|\w+Log")]


def same(a, b):
    try:
        return float(a) == float(b)
    except ValueError:
        return a.strip().lower() == b.strip().lower()


def differences(copy, game=None):
    """[(section, key, the copy's value or None = key missing, neutral or None = not in the table, DLL's default)]"""
    path = os.path.join(game or GAME, copy, "LPC.ini")
    if not os.path.isfile(path):
        raise FileNotFoundError(path)
    ini = ini_sync.Ini(path)
    out = []
    for sect, key, want, *default in NEUTRAL:
        have, default = ini.get(sect, key), default[0] if default else want
        if not same(default if have is None or have == "" else have, want):
            out.append((sect, key, have, want, default))
    known = {(n[0].lower(), n[1].lower()) for n in NEUTRAL}
    for sect in WHOLE:
        for key, have in ini.items(sect):
            if (sect.lower(), key.lower()) not in known and not any(
                    s == sect and re.fullmatch(rx, key, re.I) for s, rx in IGNORED):
                out.append((sect, key, have, None, None))
    return out


def lines(copy, game=None):
    """One line per difference."""
    out = []
    for sect, key, have, want, default in differences(copy, game):
        if want is None:
            out.append("[%s] %s=%s   (extra switch, the neutral copies don't have it)" % (sect, key, have))
        elif have is None:
            out.append("[%s] %s is missing, so the game takes %s   (neutral: %s)" % (sect, key, default or "none", want))
        else:
            out.append("[%s] %s=%s   (neutral: %s)" % (sect, key, have, want or "empty"))
    return out


def warning(copy, leaving=False, game=None):
    """The text pool.py prints, "" when the copy is neutral. Never raises: a claim must work without it."""
    try:
        ls = lines(copy, game)
    except Exception as e:  # noqa: BLE001
        return "WARNING: couldn't compare game\\%s\\LPC.ini with the neutral picture settings: %s" % (copy, e)
    if not ls:
        return ""
    return "\n".join(
        ["WARNING: game\\%s's picture differs from the neutral copies in %d setting%s:" % (
            copy, len(ls), "" if len(ls) == 1 else "s")] + ["    " + l for l in ls] +
        ["  You are leaving it like this for the next one: put back what you changed (LPC.ini, game closed)." if leaving else
         "  Pictures and numbers from it don't compare with other copies: set these back first, or say so in your notes."])


def fix(copy, name=None, game=None, running=None):
    """Writes the neutral values; returns the lines that were different. Raises ValueError when it may not."""
    import pool
    game = game or GAME
    if not re.fullmatch(r"LP2[b-z]", copy):
        raise ValueError("%s is not a test copy (LP2b..LP2z)" % copy)
    path = os.path.join(game, copy, "LPC.ini")
    if not os.path.isfile(path):
        raise ValueError("%s doesn't exist" % path)
    pids = (pool.running() if running is None else running).get(copy)
    if pids:
        raise ValueError("game\\%s runs (pid %s): close it first" % (copy, pids))
    try:
        with open(os.path.join(game, copy, "CLAIM.txt"), encoding="utf-8-sig", errors="replace") as f:
            claimed = f.read().strip() or "(empty CLAIM.txt)"
    except FileNotFoundError:
        claimed = None
    if claimed and (not name or claimed.split()[0].lower() != name.lower()):
        raise ValueError("game\\%s is claimed: %s" % (copy, claimed))
    was = lines(copy, game)
    if not was:
        return []
    with open(path, "rb") as f:
        old = f.read()
    ini = ini_sync.Ini(path)
    for sect, key, _, want, _ in differences(copy, game):
        if want is None:
            ini.delete(sect, key)
        else:
            ini.set(sect, key, want)
    with open(path + ".bak-neutral", "wb") as f:
        f.write(old)
    ini.save(path + ".new")
    os.replace(path + ".new", path)       # a new file: never through a hard link
    return was


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy", nargs="*", help="LP2b..LP2z (default: every copy)")
    ap.add_argument("--fix", metavar="LP2x", help="write the neutral values into this copy's LPC.ini")
    ap.add_argument("--name", help="--fix: your name, as in the copy's CLAIM.txt")
    a = ap.parse_args()
    if a.fix and a.copy:
        ap.error("--fix takes one copy")
    if a.fix:
        try:
            was = fix(a.fix, a.name)
        except (ValueError, OSError) as e:
            print("not changed: %s" % e, file=sys.stderr)
            return 1
        print("%s: %s" % (a.fix, "%d set to neutral (old file: LPC.ini.bak-neutral), before:" % len(was) if was else
                          "already neutral"))
        for l in was:
            print("    " + l)
        return 0
    names = a.copy or sorted(d for d in os.listdir(GAME) if re.fullmatch(r"LP2[b-z]", d))
    for c in names:
        ls = lines(c)
        print("%s: %s" % (c, "neutral" if not ls else "%d different" % len(ls)))
        for l in ls:
            print("    " + l)
    return 0


if __name__ == "__main__":
    sys.exit(main())
