"""Menu music pool for our title menu (Chorus, 2026-11-02). Python 3 stdlib only.

python menu_music.py [--lp2 <LP2 folder>] [--lp1 <LP1 folder>] [--db -5] [--force]

Writes, under <LP2 folder>\\nativePC\\lpc\\menu\\music\\ (default game\\LP2; never touches a Capcom file):
  <key>.stq     one LP2 rSoundStreamRequest (STRQ v22) per track. Its one stream is the track's Ogg (.sngw): LP2's
                own loose wave under sound\\bgm\\... for LP2 tracks, or a copy next to the .stq for LP1 tracks
                (extracted unchanged from the player's own LP1 archives). Requests:
                  1 play with a 2.5 s fade-in (crossfade)      4 play with a 0.6 s fade-in (first track)
                  2 fade out over 2.5 s and stop (crossfade)   3 fade out over 1 s and stop (a level starts)
                Category 1 (BGM: follows the game's BGM volume), stream group 'MM' (0x4D4D), so LP2's own BGM stops
                (by group 1) leave ours alone. Level --db (default -5 dB = LP2's title screen level).
  <key>.sngw    LP1 tracks only
  tracks.txt    the list the DLL reads (ui\\ui_music.cpp): key, game, pool, play seconds, length, name
Sources:
  LP2: the 40 tracks of LP2's own Sound Menu (sound\\bgm\\SoundTrack\\NN_SoundTrack\\wave\\*.sngw) + the credits.
  LP1: cutscene music from source-files\\LP1 (stage/mission archives), and, with --lp1, any LP1 music in that folder
       (*.arc, recursively) that no stage uses: LP1's title / menu / results themes live in LP1's ZZPack2 / menu
       archives, which are not in source-files. Untested (no LP1 install readable here).
Resumable: a track whose .stq is newer than this script is skipped (--force redoes all); stops between tracks when
work\\STOP exists.
"""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "work", "lp1-port"))
sys.path.insert(0, HERE)
import mtlib
from lp1_sound_strq import Strq
import oggi

STOP = os.path.join(ROOT, "work", "STOP")
SRC1 = os.path.join(ROOT, "source-files", "LP1")
GROUP = 0x4D4D        # 'MM' stream group of every menu track (s16 at section +0x16)
LP1_MUSIC = 0x3821B94D  # LP1 rSoundSourceMusic (MT19937 id)
MIN_PLAY = 80.0       # loop short tracks until they have played at least this long
XFADE = 2.5

# LP2's Sound Menu, in its own order (names: LP2's English MsgMenu). pool: menu = in the default random pool,
# extra = only with MenuMusic=All or picked by name. game = whose music it is (38/39 are LP1 themes inside LP2).
LP2_TRACKS = [
    (1, "Title Screen", "menu"), (2, "Main Menu", "menu"), (3, "Main Theme -LOST PLANET 2-", "menu"),
    (4, "Sub Theme -LOST PLANET 2-", "menu"), (5, "Result", "menu"), (6, "Episode Result", "menu"),
    (7, "Result 2 YOU LOSE", "extra"), (8, "Amaruba Jungle 1", "extra"), (9, "Amaruba Jungle 2", "extra"),
    (10, "Central City 1", "extra"), (11, "Central City 2", "extra"), (12, "West Desert 1", "extra"),
    (13, "The Polar Sea 1", "extra"), (14, "The Polar Sea 2", "extra"), (15, "Sortie 1", "extra"),
    (16, "Sortie 2", "extra"), (17, "Vagabundo", "extra"), (18, "Queen", "extra"), (19, "Tencale", "extra"),
    (20, "Raibee", "extra"), (21, "Gordiant", "extra"), (22, "Akrid X", "extra"), (23, "Red Eye 1", "extra"),
    (24, "Red Eye 2", "extra"), (25, "VF", "extra"), (26, "The Overland Battleship", "extra"),
    (27, "The Over G Akrid 1", "extra"), (28, "The Over G Akrid 2", "extra"), (29, "Countdown", "extra"),
    (30, "Infiltration", "extra"), (31, "Team Battle", "extra"), (32, "The Akrid Appear", "extra"),
    (33, "Basic Training", "menu"), (34, "Advanced Training", "menu"), (35, "Online Countdown 1", "menu"),
    (36, "Online Countdown 2", "menu"), (37, "Online Countdown 3", "menu"), (38, "Online Countdown 4 (LP1)", "menu"),
    (39, "Online Countdown 5 (LP1)", "menu"), (40, "Online Stadium Countdown", "menu"),
]
LP1_IN_LP2 = {38, 39}
# LP1 cutscene music found in source-files (archive, resource name, shown name). Shorter ones (d12x00 14 s,
# d22x04 17 s) are left out.
LP1_CUTSCENE = [
    ("s131", "soundN\\bgm\\Waves\\d12x01", "LP1 cutscene d12x01"),
    ("d71003", "soundN\\bgm\\Waves\\d71003", "LP1 cutscene d71003 (before Mission 5)"),
    ("s223", "soundN\\bgm\\Waves\\d22x01", "LP1 cutscene d22x01"),
]
# LP1 BGM numbers no stage uses: most likely the title / menu / briefing / results / ending themes (with --lp1)
LP1_MENU_GUESS = {"BGM00001", "BGM00019", "BGM00021", "BGM00036", "BGM00038"}


def f32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def template(lp2):
    """LP2's own Sound Menu track 1 request 0 (play) and 2 (fade out), read from the player's copy at build time."""
    p = os.path.join(lp2, "nativePC", "arcLp2Xml", "ArcSoundTrack", "SoundTrack01.arc")
    for e in mtlib.Arc(p).entries:
        if e.data[:4] == b"STRQ":
            q = Strq(e.data)
            r = q.requests()
            return Strq.sec_get(q.sections[r[0]]), Strq.sec_get(q.sections[r[2]])
    raise SystemExit("no STRQ in " + p)


def section(tpl, req, cmd, fade_ms, db, stream):
    w = list(tpl)
    w[0] = req                         # +0x00 request number
    w[1] = 1                           # +0x04 category 1 = BGM (BGM volume)
    w[2] = cmd                         # +0x08 1 play, 5 play with fade-in, 6 fade out + stop
    w[5] = GROUP << 16                 # +0x14 mode 0 (this stream request only), +0x16 group 'MM'
    w[6] = 0x00010002                  # +0x18 2, +0x1A 1 (as LP2's Sound Menu)
    w[8] = 1                           # +0x20 at most one voice of this request set (as LP2's Sound Menu)
    w[9] = 0xFFFFFFFF                  # +0x24 no chained request
    w[10] = f32(db)                    # +0x28 level (dB)
    w[13] = f32(db)                    # +0x34 (the template has the same level here)
    w[26] = fade_ms                    # +0x68 fade time (ms)
    w[38] = stream                     # +0x98 stream index (-1 = none)
    w[39] = 0xFFFFFFFF
    w[40] = w[41] = 0                  # runtime pointers
    return Strq.sec_put(w)


def build_strq(tpl_play, tpl_fade, rel, data, db):
    i = oggi.info(data)
    s = Strq()
    s.version = 22
    s.streams = [[rel, len(data), i["samples"], i["channels"], i["loop_start"], i["loop_end"]]]
    s.sections = [
        section(tpl_play, 1, 5, int(XFADE * 1000), db, 0),
        section(tpl_fade, 2, 6, int(XFADE * 1000), db, -1),
        section(tpl_fade, 3, 6, 1000, db, -1),
        section(tpl_play, 4, 5, 600, db, 0),
    ]
    return s.save(), i


def play_seconds(i):
    """How long one 'play' of the track lasts: to the loop end, then more loops until MIN_PLAY; no loop = its length."""
    rate = i["rate"] or 48000
    ls, le = i["loop_start"], i["loop_end"]
    if ls < 0 or le <= ls:
        return i["samples"] / rate
    t = le / rate
    while t < MIN_PLAY:
        t += (le - ls) / rate
    return t


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def lp1_folder_tracks(folder, have):
    """LP1 music in a player's LP1 folder that no stage uses: [(key, name, data, pool)]. Untested."""
    out = []
    for dp, _, fs in os.walk(folder):
        for f in fs:
            p = os.path.join(dp, f)
            if f.lower().endswith(".arc"):
                try:
                    arc = mtlib.Arc(p)
                except Exception:
                    continue
                items = [(e.name, e.data) for e in arc.entries if e.type == LP1_MUSIC and e.data[:4] == b"OggS"]
            elif f.lower().endswith((".ogg", ".sngw")) and "bgm" in dp.lower():
                items = [(os.path.splitext(f)[0], open(p, "rb").read())]
            else:
                continue
            for name, data in items:
                base = name.replace("/", "\\").split("\\")[-1]
                key = "lp1_" + base.lower()
                if key in have or base.upper() in STAGE_BGM:
                    continue
                try:
                    if oggi.info(data)["seconds"] < 30:
                        continue
                except ValueError:
                    continue
                have.add(key)
                pool = "menu" if base.upper() in LP1_MENU_GUESS or "staff" in base.lower() else "extra"
                out.append((key, "LP1 " + base, data, pool))
    return out


STAGE_BGM = {"BGM%05d" % n for n in range(2, 62)} - LP1_MENU_GUESS


def main():
    args = sys.argv[1:]

    def opt(n, d=None):
        return args[args.index(n) + 1] if n in args else d
    lp2 = os.path.abspath(opt("--lp2", os.path.join(ROOT, "game", "LP2")))
    lp1 = opt("--lp1")
    db = float(opt("--db", "-5"))
    force = "--force" in args
    out = os.path.join(lp2, "nativePC", "lpc", "menu", "music")
    tp, tf = template(lp2)
    me = os.path.getmtime(os.path.abspath(__file__))
    rows = []

    def emit(key, game, pool, name, rel, data, copy):
        stq = os.path.join(out, key + ".stq")
        if copy:
            write(os.path.join(out, key + ".sngw"), data)
        blob, i = build_strq(tp, tf, rel, data, db)
        if force or not os.path.exists(stq) or os.path.getmtime(stq) < me or open(stq, "rb").read() != blob:
            write(stq, blob)
        rows.append("%s\t%d\t%s\t%.2f\t%.2f\t%s\t%s" % (key, game, pool, play_seconds(i), i["seconds"], name, rel))
        print("%-14s %d %-5s %6.1fs (plays %5.1fs) %dch  %s" % (key, game, pool, i["seconds"], play_seconds(i),
                                                                i["channels"], name))

    for n, name, pool in LP2_TRACKS:
        if os.path.exists(STOP):
            print("STOP"); return
        d = os.path.join(lp2, "nativePC", "sound", "bgm", "SoundTrack", "%02d_SoundTrack" % n, "wave")
        w = [f for f in os.listdir(d) if f.lower().endswith(".sngw")] if os.path.isdir(d) else []
        if len(w) != 1:
            print("missing LP2 track %02d (%s)" % (n, d)); continue
        rel = "sound\\bgm\\SoundTrack\\%02d_SoundTrack\\wave\\%s" % (n, w[0][:-5])
        data = open(os.path.join(d, w[0]), "rb").read()
        emit("lp2_%02d" % n, 1 if n in LP1_IN_LP2 else 2, pool, name, rel, data, False)
    ed = os.path.join(lp2, "nativePC", "sound", "bgm", "endroll", "wave", "LP2_Endroll.sngw")
    if os.path.exists(ed):
        emit("lp2_endroll", 2, "extra", "Ending Credits -LOST PLANET 2-", "sound\\bgm\\endroll\\wave\\LP2_Endroll",
             open(ed, "rb").read(), False)
    have = set()
    for arcname, res, name in LP1_CUTSCENE:
        if os.path.exists(STOP):
            print("STOP"); return
        p = os.path.join(SRC1, arcname + ".arc")
        if not os.path.exists(p):
            print("missing LP1 archive", p); continue
        e = next((e for e in mtlib.Arc(p).entries if e.name.lower() == res.lower() and e.data[:4] == b"OggS"), None)
        if e is None:
            print("missing", res, "in", p); continue
        key = "lp1_" + res.split("\\")[-1].lower()
        have.add(key)
        emit(key, 1, "extra", name, "lpc\\menu\\music\\" + key, e.data, True)
    if lp1:
        for key, name, data, pool in lp1_folder_tracks(lp1, have):
            emit(key, 1, pool, name, "lpc\\menu\\music\\" + key, data, True)
    else:
        print("LP1 title / menu themes: not in source-files; run with --lp1 <LP1 folder> to add them")
    hdr = ["# Menu music pool (work\\menu-music\\menu_music.py). Read by ui\\ui_music.cpp.",
           "# key\tgame (1 LP1, 2 LP2)\tpool (menu = default random pool, extra = All / by name)\tplay s\tlength s\tname"
           "\twave (nativePC-relative, no .sngw; the DLL checks it exists: LP2 makes a missing file a fatal error)"]
    write(os.path.join(out, "tracks.txt"), ("\n".join(hdr + rows) + "\n").encode("utf-8"))
    print("%d tracks -> %s" % (len(rows), out))


if __name__ == "__main__":
    main()
