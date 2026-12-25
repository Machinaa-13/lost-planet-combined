"""Guns 2026-12-24: a scenario may not leave [Rules] of LPC.ini changed for the next one on the same copy.

The undo at a scenario's end can come too late: the door remembers its last changes only (2000, then the oldest 500 go),
so after a long scenario (mods1_damage) the first ones answer "no longer remembered" and WeakSpots=Triple, Ammo=Bottomless,
LifeSteal=On stayed on: s104_grenade_count failed ("a throw takes nothing") and damage was three times too high.

run.py: before()  the values as they are in LPC.ini (never assumed defaults), noted in scratch\\scenarios\\rules\\<copy>.json
                  (a note of a cut-off run still there: its values go back first)
        after()   behind the clean-ups: what differs goes back through the door, is read again and logged as
                  "left behind by <scenario>: ..."; nothing different = nothing written
        in_file() before the copy starts again: the note is still there = the game or the runner was gone before after()
                  could do it: the values go back in the file"""
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
import ini_sync  # noqa: E402

SECTION = "Rules"
NONE = "(none)"   # the door's word for a key that isn't in the file; written = the key is taken out


def ini_path(copy):
    return os.path.join(ini_sync.GAME, copy, "LPC.ini")


def note_path(copy):
    return os.path.join(ini_sync.ROOT, "work", "scratch", "scenarios", "rules", copy + ".json")


def values(copy):
    """{key: value} of the file's [Rules]; None = the file can't be read"""
    if not os.path.isfile(ini_path(copy)):
        return None
    return dict(ini_sync.Ini(ini_path(copy)).items(SECTION))


def differences(was, now):
    """[(key, value before, value now)], None = not in the file; keys as Windows compares them (no upper / lower case)"""
    w, n = {k.lower(): (k, v) for k, v in was.items()}, {k.lower(): (k, v) for k, v in now.items()}
    return [((w.get(k) or n.get(k))[0], w[k][1] if k in w else None, n[k][1] if k in n else None)
            for k in sorted(set(w) | set(n)) if (w[k][1] if k in w else None) != (n[k][1] if k in n else None)]


def text(diff):
    return ", ".join("%s=%s (was %s)" % (k, NONE if now is None else now, NONE if was is None else was) for k, was, now in diff)


def forget(copy):
    try:
        os.remove(note_path(copy))
    except FileNotFoundError:
        pass


def note_of(copy):
    """what a cut-off scenario left (None: nothing; older than a day: nobody remembers, dropped)"""
    p = note_path(copy)
    try:
        if time.time() - os.path.getmtime(p) > 86400:
            forget(copy)
            return None
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def before(copy, scenario, call, say):
    note = note_of(copy)
    if note:   # the runner before this one was cut off and the game went on
        after(copy, note.get("scenario"), note["rules"], call, say)
    was = values(copy)
    if was is None:
        return None
    p = note_path(copy)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p + ".tmp", "w", encoding="utf-8") as f:
        json.dump({"scenario": scenario, "rules": was}, f, indent=1)
    os.replace(p + ".tmp", p)
    return was


def after(copy, scenario, was, call, say):
    """-> [the keys left behind] ([] = tidy). call(*door words) -> the door's answer, ConnectionError = the game is gone."""
    if was is None:
        return []
    left = differences(was, values(copy) or {})
    if left:
        say("    left behind by %s: %s" % (scenario, text(left)))
        try:
            for k, old, _ in left:
                r = call("write", "ini:%s.%s" % (SECTION, k), NONE if old is None else old)
                if not r.get("ok"):
                    say("    [Rules] %s: the door said %s" % (k, r.get("error")))
        except ConnectionError as e:
            say("    [Rules] not put back, the game doesn't answer (%s): in the file before its next start" % e)
            return [k for k, _, _ in left]
        still = differences(was, values(copy) or {})
        if still:   # an older build writes "(none)" as a value; or the door refused
            put_in_file(copy, still)
            still = differences(was, values(copy) or {})
        say("    [Rules] %s" % ("STILL different: " + text(still) if still else "put back and read again: as before the scenario"))
        if still:
            return [k for k, _, _ in left]   # the note stays: once more before the next start
        time.sleep(1.5)   # the DLL looks at the rules once a second
    forget(copy)
    return [k for k, _, _ in left]


def put_in_file(copy, diff):
    ini = ini_sync.Ini(ini_path(copy))
    for k, old, _ in diff:
        if old is None:
            ini.delete(SECTION, k)
        else:
            ini.set(SECTION, k, old)
    ini.save()


def in_file(copy, say):
    """before a start of the copy (it must not run)"""
    note = note_of(copy)
    if not note:
        return []
    left = differences(note["rules"], values(copy) or {})
    if left:
        say("  left behind by %s (cut off): %s: put back in LPC.ini" % (note.get("scenario"), text(left)))
        put_in_file(copy, left)
    forget(copy)
    return [k for k, _, _ in left]
