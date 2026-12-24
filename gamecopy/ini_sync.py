"""Test copies play with Chris's gameplay settings (Pipeline, 2026-11-29).

    python work\\gamecopy\\ini_sync.py LP2q [--dry]        (also called by smoke.py before every smoke / train shard)

Why: train 20261128-125115 dropped all 5 members because the smoke copy LP2p had [LP1Test] Effects=0 and an empty
RedirectScene, unlike Chris's game. A test copy must play the game the way Chris's copy does, and still be a test
copy (windowed, small, no focus, door on).

What it does: reads game\\LP2\\LPC.ini (read only, never written) and the copy's LPC.ini, and changes only the copy's:
  SYNCED sections (Chris's value for every key; a key the copy has and Chris's ini doesn't is removed, so the DLL's
  default applies as it does for Chris):
      [LP1Test] [Rules] [Feel] [UI] [Rebuild] [Redirect] [Coop] [Controls] [LP1Look] [Weather], and every section
      Chris's ini has that is not listed under KEPT (new feature sections are gameplay until said otherwise)
    except (the copy keeps its own):
      [LP1Test] Redirect          run state: the last warp's tables (start_copy -Warp clears it anyway)
      [UI] LastGame LastStage LastDifficulty      menu state
      [Controls] LastEmote, every *Key binding     state / key bindings (scenarios press keys through the door)
    forced for parity measurements (Chris's 0.4 / 0.1 are his taste, team-brief "Chris's look filter"):
      [LP1Look] FilterGamma=1  FilterSaturation=1
  KEPT sections (the copy's own: test keys), with a few gameplay keys taken from Chris's:
      [Dev]      everything kept; forced Enabled=1 Door=1 BackgroundInput=0 NoActivate=1
      [Display]  Mode Resolution ClipCursor kept (Mode forced to Windowed); Weather* Exposure* Brightness* Gamma synced
      [Camera]   FOV* kept (screen-size dependent); Lp1CameraStyle Gameplay synced
      [Audio]    volumes, MuteWhenUnfocused, MenuMusic* kept (test copies stay quiet); Lp1* gain keys synced
      [Mouse]    kept (scenarios turn through the door; sensitivity is per test)
      [General]  Language synced; SkipIntros SaveBackups kept
Writes only when something differs; the old file is kept as LPC.ini.bak-sync. Refuses game\\LP2 and a copy whose
LPC.ini is a hard link (it would write through into another copy).
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(ROOT, "game")

SYNC_SECTIONS = ("LP1Test", "Rules", "Feel", "UI", "Rebuild", "Redirect", "Coop", "Controls", "LP1Look", "Weather")
KEPT_SECTIONS = ("Dev", "Display", "Camera", "Audio", "Mouse", "General")
# (section, key regex): kept from the copy inside a synced section
KEEP_IN_SYNCED = [("LP1Test", r"Redirect"), ("UI", r"Last(Game|Stage|Difficulty)"), ("Controls", r"LastEmote"),
                  ("Controls", r".*Key")]
# (section, key regex): taken from Chris inside a kept section
SYNC_IN_KEPT = [("Display", r"Weather.*|Exposure.*|Brightness.*|Gamma"), ("Camera", r"Lp1CameraStyle|Gameplay"),
                ("Audio", r"Lp1.*"), ("General", r"Language")]
FORCED = [("LP1Look", "FilterGamma", "1"), ("LP1Look", "FilterSaturation", "1"),
          ("Dev", "Enabled", "1"), ("Dev", "Door", "1"), ("Dev", "BackgroundInput", "0"), ("Dev", "NoActivate", "1"),
          ("Display", "Mode", "Windowed")]


class Ini:
    """Line-preserving LPC.ini (latin-1 bytes, CRLF). Keys case-insensitive, first occurrence wins (as Windows)."""

    def __init__(self, path):
        self.path = path
        self.lines = open(path, "rb").read().decode("latin-1").splitlines() if os.path.exists(path) else []

    def sections(self):
        out = []
        for l in self.lines:
            m = re.match(r"^\s*\[(.+?)\]\s*$", l)
            if m and m.group(1).lower() not in [s.lower() for s in out]:
                out.append(m.group(1))
        return out

    def _span(self, sect):
        start = end = None
        for i, l in enumerate(self.lines):
            m = re.match(r"^\s*\[(.+?)\]\s*$", l)
            if m:
                if start is not None and end is None:
                    end = i
                if m.group(1).lower() == sect.lower() and start is None:
                    start = i
        if start is not None and end is None:
            end = len(self.lines)
        return start, end

    def items(self, sect):
        """[(key, value)] in file order (first occurrence of a key)."""
        s, e = self._span(sect)
        out, seen = [], set()
        if s is None:
            return out
        for l in self.lines[s + 1:e]:
            m = re.match(r"^\s*([^;#=\[][^=]*?)\s*=\s*(.*?)\s*$", l)
            if m and m.group(1).lower() not in seen:
                seen.add(m.group(1).lower())
                out.append((m.group(1), m.group(2)))
        return out

    def get(self, sect, key):
        for k, v in self.items(sect):
            if k.lower() == key.lower():
                return v
        return None

    def set(self, sect, key, val):
        s, e = self._span(sect)
        if s is None:
            if self.lines and self.lines[-1].strip():
                pass
            self.lines += ["[%s]" % sect, "%s=%s" % (key, val)]
            return
        for i in range(s + 1, e):
            if re.match(r"^\s*%s\s*=" % re.escape(key), self.lines[i], re.I):
                self.lines[i] = "%s=%s" % (key, val)
                return
        # after the section's last non-blank line
        j = e
        while j - 1 > s and not self.lines[j - 1].strip():
            j -= 1
        self.lines.insert(j, "%s=%s" % (key, val))

    def delete(self, sect, key):
        s, e = self._span(sect)
        if s is None:
            return
        self.lines = [l for i, l in enumerate(self.lines)
                      if not (s < i < e and re.match(r"^\s*%s\s*=" % re.escape(key), l, re.I))]

    def save(self, path=None):
        p = path or self.path
        with open(p + ".new", "wb") as f:      # a new file, swapped in: never through a hard link
            f.write(("\r\n".join(self.lines) + "\r\n").encode("latin-1"))
        os.replace(p + ".new", p)


def _match(rules, sect, key):
    return any(s.lower() == sect.lower() and re.fullmatch(rx, key, re.I) for s, rx in rules)


def plan(copy, chris_ini=None):
    """[(section, key, old, new)] the copy needs (new None = remove)."""
    chris = Ini(chris_ini or os.path.join(GAME, "LP2", "LPC.ini"))
    mine = Ini(os.path.join(GAME, copy, "LPC.ini"))
    changes = []
    kept_l = [s.lower() for s in KEPT_SECTIONS]
    sects = list(SYNC_SECTIONS) + [s for s in chris.sections() if s.lower() not in kept_l and
                                   s.lower() not in [x.lower() for x in SYNC_SECTIONS]]
    for sect in sects:
        want = {k.lower(): (k, v) for k, v in chris.items(sect) if not _match(KEEP_IN_SYNCED, sect, k)}
        have = {k.lower(): (k, v) for k, v in mine.items(sect) if not _match(KEEP_IN_SYNCED, sect, k)}
        for lk, (k, v) in want.items():
            if lk not in have or have[lk][1] != v:
                changes.append((sect, k, have.get(lk, (k, None))[1], v))
        for lk, (k, v) in have.items():
            if lk not in want:
                changes.append((sect, k, v, None))
    for sect in KEPT_SECTIONS:
        want = {k.lower(): (k, v) for k, v in chris.items(sect) if _match(SYNC_IN_KEPT, sect, k)}
        have = {k.lower(): (k, v) for k, v in mine.items(sect) if _match(SYNC_IN_KEPT, sect, k)}
        for lk, (k, v) in want.items():
            if lk not in have or have[lk][1] != v:
                changes.append((sect, k, have.get(lk, (k, None))[1], v))
        for lk, (k, v) in have.items():
            if lk not in want:
                changes.append((sect, k, v, None))
    # forced keys last (they win over a synced value)
    out = {(s.lower(), k.lower()): (s, k, o, n) for s, k, o, n in changes}
    for s, k, v in FORCED:
        cur = mine.get(s, k)
        if cur == v:
            out.pop((s.lower(), k.lower()), None)
        else:
            out[(s.lower(), k.lower())] = (s, k, cur, v)
    return list(out.values())


def sync(copy, dry=False, chris_ini=None, log=print):
    """Applies plan(copy). Returns the list of changes (also printed through log, one line each)."""
    if copy.upper() == "LP2" or not re.match(r"^LP2[b-z]$", copy):
        raise ValueError("ini_sync: %s is not a test copy (never Chris's game\\LP2)" % copy)
    path = os.path.join(GAME, copy, "LPC.ini")
    if not os.path.exists(path):
        raise FileNotFoundError(path)
    if os.stat(path).st_nlink > 1:
        raise RuntimeError("ini_sync: game\\%s\\LPC.ini has %d hard links: not writing through it" % (
            copy, os.stat(path).st_nlink))
    ch = plan(copy, chris_ini)
    if not ch:
        log("ini sync %s: already matches Chris's gameplay keys" % copy)
        return ch
    for s, k, o, n in ch:
        log("ini sync %s: [%s] %s: %s -> %s" % (copy, s, k, "(none)" if o is None else o, "(removed)" if n is None else n))
    if dry:
        return ch
    ini = Ini(path)
    open(path + ".bak-sync", "wb").write(open(path, "rb").read())
    for s, k, o, n in ch:
        if n is None:
            ini.delete(s, k)
        else:
            ini.set(s, k, n)
    ini.save()
    log("ini sync %s: %d key(s) changed (old file: LPC.ini.bak-sync)" % (copy, len(ch)))
    return ch


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    if len(args) != 1:
        print(__doc__)
        return 2
    try:
        sync(args[0], dry="--dry" in argv)
    except (ValueError, RuntimeError, FileNotFoundError) as e:
        print(e)
        return 1
    return 0


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
