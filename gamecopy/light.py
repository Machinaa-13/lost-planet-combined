r"""Light mode for test copies that run non-visual scenarios (Turbo2, 2026-12-02).

    python work\gamecopy\light.py on LP2x [--res 640x360] [--fps 60]    before the copy starts
    python work\gamecopy\light.py off LP2x                              back to the copy's own values
    python work\gamecopy\light.py status LP2x

A copy that only runs scenarios tagged `novisual` (no screenshots, no image / colour / exposure checks) doesn't need
1600x900 at ~120 fps. Light mode changes, in the copy's own LPC.ini only (never game\LP2's):
  [Display] Resolution=640x360   the smallest the DLL accepts (config.cpp: >= 640x360); kept by ini_sync.py
  [Dev] LightFps=60              frame cap (DLL, Turbo2: same cap as the YieldFps one bgcopy.cpp applies while
                                 Chris plays; 0 = none). Game logic runs on delta time; the cap halves the frames.
The copy's previous values go to LPC.light.json; `off` (and every start that isn't light: smoke.py / run.py call
ensure(copy, False)) puts them back, so a crash in light mode never leaves a copy small for the next user.
Takes effect at the next start (the DLL reads LPC.ini at boot). Refuses game\LP2 and a hard-linked LPC.ini.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(ROOT, "game")
LIGHT = {("Display", "Resolution"): "640x360", ("Dev", "LightFps"): "60"}


def _ini(copy):
    return os.path.join(GAME, copy, "LPC.ini")


def _state(copy):
    return os.path.join(GAME, copy, "LPC.light.json")


def _check(copy):
    if copy.upper() == "LP2" or not re.match(r"^LP2[a-z]$", copy):
        raise RuntimeError("refused: %s is not a test copy" % copy)
    p = _ini(copy)
    if os.path.exists(p) and os.stat(p).st_nlink > 1:
        raise RuntimeError("refused: game\\%s\\LPC.ini is a hard link" % copy)


def get(text, sect, key):
    cur = None
    for l in text.splitlines():
        m = re.match(r"^\s*\[(.+?)\]\s*$", l)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r"^\s*([^;=\s][^=]*?)\s*=\s*(.*?)\s*$", l)
        if m and cur and cur.lower() == sect.lower() and m.group(1).lower() == key.lower():
            return m.group(2)
    return None


def put(text, sect, key, value):
    """text with [sect] key=value (None: key removed); keeps every other line, CRLF / LF as the file has it."""
    nl = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()
    cur, start, end, at = None, None, None, None
    for i, l in enumerate(lines):
        m = re.match(r"^\s*\[(.+?)\]\s*$", l)
        if m:
            if cur and cur.lower() == sect.lower() and end is None:
                end = i
            cur = m.group(1)
            if cur.lower() == sect.lower() and start is None:
                start = i
            continue
        m = re.match(r"^\s*([^;=\s][^=]*?)\s*=", l)
        if m and cur and cur.lower() == sect.lower() and m.group(1).lower() == key.lower():
            at = i
    if start is not None and end is None:
        end = len(lines)
    if at is not None:
        if value is None:
            del lines[at]
        else:
            lines[at] = "%s=%s" % (key, value)
    elif value is not None:
        if start is None:
            lines += ["[%s]" % sect, "%s=%s" % (key, value)]
        else:
            lines.insert(end, "%s=%s" % (key, value))
    return nl.join(lines) + nl


def _rw(copy, fn):
    p = _ini(copy)
    with open(p, "rb") as f:
        raw = f.read()
    text = raw.decode("utf-8", "replace")
    new = fn(text)
    if new != text:
        tmp = p + ".tmp-light"
        with open(tmp, "wb") as f:
            f.write(new.encode("utf-8"))
        os.replace(tmp, p)
    return text, new


def is_light(copy):
    return os.path.exists(_state(copy))


def on(copy, res=None, fps=None):
    _check(copy)
    want = dict(LIGHT)
    if res:
        want[("Display", "Resolution")] = res
    if fps is not None:
        want[("Dev", "LightFps")] = str(fps)
    with open(_ini(copy), encoding="utf-8", errors="replace") as f:
        text = f.read()
    if not is_light(copy):   # the copy's own values, once (a second `on` keeps the first record)
        old = {"%s.%s" % k: get(text, *k) for k in want}
        with open(_state(copy), "w", encoding="utf-8") as f:
            json.dump({"old": old}, f, indent=1)

    def apply(t):
        for (s, k), v in want.items():
            t = put(t, s, k, v)
        return t
    _rw(copy, apply)
    return want


def off(copy):
    _check(copy)
    if not is_light(copy):
        return False
    with open(_state(copy), encoding="utf-8") as f:
        old = json.load(f).get("old", {})

    def back(t):
        for sk, v in old.items():
            s, k = sk.split(".", 1)
            t = put(t, s, k, v)
        return t
    _rw(copy, back)
    os.remove(_state(copy))
    return True


def ensure(copy, light, log=None):
    """light True: on; False: off if it was on. Never raises (logs)."""
    try:
        if light:
            w = on(copy)
            if log:
                log("light mode: %s" % ", ".join("[%s] %s=%s" % (s, k, v) for (s, k), v in w.items()))
        elif off(copy):
            if log:
                log("light mode off: game\\%s's own Resolution / LightFps back" % copy)
    except Exception as e:  # noqa: BLE001
        if log:
            log("light mode %s FAILED: %s" % ("on" if light else "off", e))


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("on", "off", "status"):
        print(__doc__)
        return 2
    cmd, copy = sys.argv[1], sys.argv[2]
    if cmd == "on":
        res = sys.argv[sys.argv.index("--res") + 1] if "--res" in sys.argv else None
        fps = int(sys.argv[sys.argv.index("--fps") + 1]) if "--fps" in sys.argv else None
        print(on(copy, res, fps))
    elif cmd == "off":
        print("restored" if off(copy) else "was not in light mode")
    else:
        t = open(_ini(copy), encoding="utf-8", errors="replace").read()
        print("light" if is_light(copy) else "normal", {"%s.%s" % k: get(t, *k) for k in LIGHT})
    return 0


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main())
