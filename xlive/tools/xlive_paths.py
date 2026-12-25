"""Where build.bat, gen_def.py, verify_exports.py and merge\\xlive_step.py find what isn't in git (Turbo3, 2026-12-25).

    python xlive\\tools\\xlive_paths.py game|sdk     prints the folder (exit 0), or says where it looked (stderr, exit 1)

  game  game\\LP2 with the community dummy xlive.dll: LPC_GAME_DIR, else upwards from here: <folder>\\game\\LP2
  sdk   the Steamworks SDK (its "sdk" folder): LPC_STEAM_SDK, else upwards from here: <folder>\\third_party\\... and
        <folder>\\work\\third_party\\steamworks_sdk\\sdk (a worktree has none of its own: the main checkout's)
A variable that is set but names a wrong folder is an error; nothing else is tried then.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.join("third_party", "steamworks_sdk", "sdk")


def is_game(d):
    return any(os.path.isfile(os.path.join(d, f)) for f in ("xlive_dummy.dll", "xlive.dll"))


def is_sdk(d):
    return all(os.path.isfile(os.path.join(d, *f.split("/"))) for f in (
        "public/steam/steam_api_flat.h", "redistributable_bin/steam_api.lib", "redistributable_bin/steam_api.dll"))


KINDS = {"game": ("LPC_GAME_DIR", is_game, (os.path.join("game", "LP2"),), "game\\LP2 with xlive_dummy.dll or xlive.dll"),
         "sdk": ("LPC_STEAM_SDK", is_sdk, (SDK, os.path.join("work", SDK)), "third_party\\steamworks_sdk\\sdk")}


def find(kind, start=HERE):
    """(folder or None, why not)"""
    var, good, below, what = KINDS[kind]
    given = (os.environ.get(var) or "").strip().strip('"')
    if given:
        return (os.path.normpath(given), "") if good(given) else (None, "%s=%s is not %s" % (var, given, what))
    d = os.path.abspath(start)
    while True:
        for b in below:
            if good(os.path.join(d, b)):
                return os.path.join(d, b), ""
        if os.path.dirname(d) == d:
            return None, "no %s in any folder above %s (or set %s)" % (what, start, var)
        d = os.path.dirname(d)


def game():
    d, why = find("game")
    if not d:
        sys.exit("xlive: " + why)
    return d


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in KINDS:
        sys.exit(__doc__)
    found, reason = find(sys.argv[1])
    if not found:
        sys.exit("xlive: " + reason)
    print(found)
