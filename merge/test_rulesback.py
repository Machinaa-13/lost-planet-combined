"""rulesback.py without a game: python work\\merge\\test_rulesback.py
A scenario that changes nothing writes nothing; one that leaves rules changed gets them put back through the door; the game
gone = the note stays and the values go back in the file before the next start; a key that wasn't there goes out again."""
import argparse
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "scenarios"))
import rulesback as R  # noqa: E402

def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    T = tempfile.mkdtemp(prefix="rulesback_")
    R.ini_path = lambda copy: os.path.join(T, "LPC.ini")
    R.note_path = lambda copy: os.path.join(T, "notes", copy + ".json")
    R.time.sleep = lambda s: None
    BASE = "[Dev]\r\nDoor=1\r\n[Rules]\r\nSprint=On\r\nWeakSpots=Double\r\n[LP1Look]\r\nFilterGamma=1\r\n"
    said, wrote = [], []
    bad = 0

    def text():
        return open(R.ini_path("X"), "rb").read().decode("latin-1")

    def reset(t=BASE):
        said.clear(), wrote.clear()
        with open(R.ini_path("X"), "wb") as f:
            f.write(t.encode("latin-1"))

    def door(*a):   # as the door does it (a new build: "(none)" takes the key out)
        if a[0] == "write":
            wrote.append(a)
            ini = R.ini_sync.Ini(R.ini_path("X"))
            k = a[1].split(".", 1)[1]
            ini.delete("Rules", k) if a[2] == R.NONE else ini.set("Rules", k, a[2])
            ini.save()
        return {"ok": True}

    def old_door(*a):   # an older build writes the word
        wrote.append(a)
        ini = R.ini_sync.Ini(R.ini_path("X"))
        ini.set("Rules", a[1].split(".", 1)[1], a[2])
        ini.save()
        return {"ok": True}

    def gone(*a):
        raise ConnectionError("no door")

    def check(name, ok):
        nonlocal bad
        bad += not ok
        print("%-4s %s" % ("ok" if ok else "FAIL", name))

    LEFT = BASE.replace("Double", "Triple").replace("Sprint=On\r\n", "Sprint=On\r\nAmmo=Bottomless\r\n")
    reset()
    was = R.before("X", "a.py", door, said.append)
    stamp = os.stat(R.ini_path("X")).st_mtime_ns
    check("nothing changed: nothing written, nothing said, no note left", R.after("X", "a.py", was, door, said.append) == [] and
          not wrote and not said and os.stat(R.ini_path("X")).st_mtime_ns == stamp and not os.path.exists(R.note_path("X")))
    for name, d in (("the door", door), ("an older build's door", old_door)):
        reset()
        was = R.before("X", "a.py", d, said.append)
        with open(R.ini_path("X"), "wb") as f:
            f.write(LEFT.encode("latin-1"))
        left = R.after("X", "a.py", was, d, said.append)
        check("left changed, %s: only those two written, the file as before (Double, not a default)" % name,
              left == ["Ammo", "WeakSpots"] and len(wrote) == 2 and text() == BASE and "left behind by a.py" in said[0] and
              not os.path.exists(R.note_path("X")))
    reset()
    was = R.before("X", "b.py", door, said.append)
    with open(R.ini_path("X"), "wb") as f:
        f.write(LEFT.encode("latin-1"))
    R.after("X", "b.py", was, gone, said.append)
    check("the game is gone: the note stays", os.path.exists(R.note_path("X")) and text() == LEFT)
    R.in_file("X", said.append)
    check("before the next start: back in the file, named, note gone", text() == BASE and "left behind by b.py" in said[-1] and
          not os.path.exists(R.note_path("X")))
    R.before("X", "c.py", door, said.append)   # the runner itself is cut off here, the game goes on
    with open(R.ini_path("X"), "wb") as f:
        f.write(LEFT.encode("latin-1"))
    was = R.before("X", "d.py", door, said.append)
    check("runner cut off, game still up: put back before the next scenario reads its values", was == {"Sprint": "On", "WeakSpots": "Double"} and text() == BASE)
    R.forget("X")
    reset()
    check("no note: a start writes nothing", R.in_file("X", said.append) == [] and text() == BASE and not said)
    print("PASS" if not bad else "FAIL: %d" % bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
