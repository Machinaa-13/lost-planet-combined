"""LP1 stage sound for our LP1 stages in LP2 (Echo). Python 3 stdlib only.

python lp1_sound.py [stage ...] [--force]        all 37 stages by default

Per stage it writes, under game\\LP2\\nativePC\\lpc\\<stage>\\sound\\ (never touching a Capcom file):
  BGMxxxxx.sngw     LP1's music streams, copied as they are (plain Ogg Vorbis, 48 kHz, with LoopStart/LoopEnd
                    comments; LP2's rSoundSourceMusic reads the same thing)
  bgm.stq           an LP2 rSoundStreamRequest (STRQ v22) holding those streams. It replaces aArea_1_08's area stream
                    request (Sound\\bgm\\aArea_1_08\\aArea_1_08). LP2's area loader (0x0087E290) calls requests 0, 2
                    and 3 of the area stream request on every load of the area:
                      request 2 = stop any LP1 music still playing (group 'L1', from any stream request: a warp from
                                  another LP1 stage), then chain to the main track's start request;
                      request 1000*(k+1) = LP1 file k's own request 0 (the only 'play' request in LP1's files),
                                  so seg zones can start the other tracks later;
                    requests 0 and 3 are left out (no section = nothing happens). 1-08's own FSM "BGM Request"
                    numbers find no section either, so LP2's prologue music can't start in an LP1 stage.
and lpc\\redirect_sound_<stage>.txt: the redirect line(s), to be loaded after the stage's full table
(Redirect=lpc\\redirect_env_full_<stage>.txt;lpc\\redirect_sound_<stage>.txt).
lpc\\<stage>\\sound\\manifest_sound.json lists what was converted and what wasn't.

Resumable: a stage whose manifest is newer than this script and the LP1 archive is skipped (--force redoes it);
stops between stages when work\\STOP exists. Progress: work\\scratch\\echo\\sound_progress.json.
"""
import json, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_xfs
from lp1_sound_strq import Strq
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "xfs"))
import xfs8

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
SRC2 = os.path.join(mtlib.ROOT, "source-files", "LP2", "arcXmlTmpPC")
LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
PROGRESS = os.path.join(mtlib.WORK, "scratch", "echo", "sound_progress.json")
STOP = os.path.join(mtlib.WORK, "STOP")
AREA = "aArea_1_08"
AREA_STRQ = "Sound\\bgm\\%s\\%s" % (AREA, AREA)

LP1_STRQ = 0x07D5909F   # rSoundStreamRequest (LP1 MT19937 id)
LP1_MUSIC = 0x3821B94D  # rSoundSourceMusic
LP1_SCRLIST = mtlib.lp1_type_id("rScrList")
GROUP = 0x4C31          # 'L1': stream group id of every LP1 track (s16 at section +0x16), used by the stop request
BASE = 1000             # request number of LP1 file k's request r = BASE*(k+1) + r


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


_arcs = {}
_index = None


def lp1_arc(name):
    """Decompressed LP1 archive (only the current stage's is kept)."""
    if name not in _arcs:
        if len(_arcs) > 2:
            _arcs.clear()
        _arcs[name] = mtlib.Arc(os.path.join(SRC1, name + ".arc"))
    return _arcs[name]


def arc_index():
    """{(type, lower-case path): archive name} over every LP1 archive in source-files, from the headers only."""
    global _index
    if _index is None:
        _index = {}
        for f in sorted(os.listdir(SRC1)):
            if not f.endswith(".arc"):
                continue
            with open(os.path.join(SRC1, f), "rb") as fh:
                h = fh.read(8)
                n = struct.unpack_from("<H", h, 6)[0]
                t = fh.read(0x50 * n)
            for i in range(n):
                nm = t[0x50 * i:0x50 * i + 64].split(b"\0")[0].decode("latin1").lower()
                typ = struct.unpack_from("<I", t, 0x50 * i + 64)[0]
                _index.setdefault((typ, nm), f[:-4])
    return _index


def find_lp1(typ, path, stage=None):
    """An LP1 resource by type and path: the stage archive first, then whichever LP1 archive has it."""
    names = ([stage] if stage else []) + [arc_index().get((typ, path.lower()))]
    for a in names:
        if not a:
            continue
        for e in lp1_arc(a).entries:
            if e.type == typ and e.name.lower() == path.lower():
                return e, a
    return None, None


def scr9(arc):
    """LP1 rScrList sound rows (mType 9): [(row, name, mPara1..4)]. mPara1: 0 SE package, 2 surface bank (mPara2 =
    material), 8 reverb, 9 sequence, 10 music stream request."""
    for e in arc.entries:
        if e.type == LP1_SCRLIST:
            d, _ = lp1_xfs.convert(e.data)
            return [(i, r.get("mListName") or "", r.get("mPara1"), r.get("mPara2"), r.get("mPara3"), r.get("mPara4"))
                    for i, r in enumerate(xfs8.XFS(d).root["mpArray"]) if r and r.get("mType") == 9]
    return []


def templates():
    """Two LP2 sections to build ours from, read from the LP2 copies at build time (Capcom data stays out of git):
    aArea_1_01 request 102 (music bgm01, category 1) and aArea_1_08 request 2 (a stop request)."""
    def strq(area):
        for e in mtlib.Arc(os.path.join(SRC2, area + ".arc")).entries:
            if e.type == mtlib.type_id("rSoundStreamRequest") and e.name.lower() == ("sound\\bgm\\%s\\%s" % (area, area)).lower():
                return Strq(e.data)
    a, b = strq("aArea_1_01"), strq("aArea_1_08")
    return Strq.sec_get(a.sections[a.requests()[102]]), Strq.sec_get(b.sections[b.requests()[2]])


def f32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def s16pair(lo, hi):
    return (lo & 0xFFFF) | ((hi & 0xFFFF) << 16)


def play_section(tpl, req, stream, k, fade_ms=1500, vol_db=0.0):
    w = list(tpl)
    w[0] = req                        # +0x00 request number (u16), high half 0
    w[1] = 1                          # +0x04 category: 1 = BGM
    w[2] = 5 if fade_ms else 1        # +0x08 command: 5 = play with fade-in, 1 = play
    w[5] = GROUP << 16                # +0x14 mode 0, +0x16 group 'L1'
    w[6] = s16pair(k, 0)              # +0x18 track number, +0x1A 0
    w[9] = s16pair(-1, -1)            # +0x24 next request = none, +0x26 priority = default
    w[10] = f32(vol_db)               # +0x28 volume (dB)
    w[26] = fade_ms                   # +0x68 fade-in (ms), used by command 5
    w[38] = stream                    # +0x98 stream index
    w[39] = 0xFFFFFFFF
    w[40] = 0                         # +0xA0 runtime pointer (garbage in Capcom's files)
    w[41] = 0
    return Strq.sec_put(w)


def stop_section(tpl, req, nxt):
    w = list(tpl)
    w[0] = req
    w[1] = 1
    w[2] = 2                          # command 2 = stop matching stream voices (FUN_0057AD10)
    w[5] = 2 | (GROUP << 16)          # +0x14 mode 2 = from any stream request, +0x16 group 'L1'
    w[6] = s16pair(-1, -1)            # +0x18 / +0x1A any
    w[9] = s16pair(nxt, -1)           # +0x24 chain to the start request
    w[40] = w[41] = 0
    return Strq.sec_put(w)


def level_section(tpl, req, k, vol127, ms):
    """LP1 command 7 -> LP2 command 7: fade track k (group 'L1', this stream request) to vol127/127 over ms.
    LP1 v16 keeps the target level 0..127 at +0x26 and the time at +0x64; LP2 sets three levels (dB at +0x28 main,
    +0x30, +0x34) over +0x68 ms (FUN_0057B680)."""
    import math
    db = -96.0 if vol127 <= 0 else max(-96.0, 20 * math.log10(vol127 / 127.0))
    w = list(tpl)
    w[0] = req
    w[1] = 1
    w[2] = 7
    w[5] = GROUP << 16                # +0x14 mode 0 (same stream request), +0x16 group 'L1'
    w[6] = s16pair(k, 0)              # +0x18 track, +0x1A 0 (as in play_section)
    w[9] = s16pair(-1, -1)
    w[10] = f32(db)                   # +0x28 main level
    w[12] = f32(max(-96.0, db - 2.0)) # +0x30 the template's second level is 2 dB under the main one
    w[13] = f32(-96.0)                # +0x34
    w[26] = ms                        # +0x68 time
    w[38] = 0xFFFFFFFF                # no stream
    w[40] = w[41] = 0
    return Strq.sec_put(w)


FADE_BASE = 900     # request BASE*(k+1) + 900 + seconds = fade track k out over that many seconds and stop


def fade_section(tpl, req, k, ms):
    w = list(tpl)
    w[0] = req
    w[1] = 1
    w[2] = 6                          # command 6 = fade out over +0x68 ms, then stop (FUN_0057B680)
    w[5] = GROUP << 16
    w[6] = s16pair(k, 0)
    w[9] = s16pair(-1, -1)
    w[26] = ms
    w[38] = 0xFFFFFFFF
    w[40] = w[41] = 0
    return Strq.sec_put(w)


def lp1_seg(stage):
    """LP1 seg zones of the stage (rSoundSeg, XFS v4 -> v8): list of dicts with the LP1 field names."""
    for e in lp1_arc(stage).entries:
        if e.name.lower().startswith("soundn\\seg\\"):
            d, _ = lp1_xfs.convert(e.data)
            return [r for r in xfs8.XFS(d).root["mpLayoutInfoList"] if r]
    return []


def bgm_name(file_no):
    """LP1 seg 'SUCCESS STREAM FILE NO' -> music name: BGM number + 1 (checked on all 37 stages: BGM00002 = 3,
    BGM00005 = 6, BGM00052 = 53, BGM00053 = 54 ...)."""
    return "BGM%05d" % (file_no - 1)


def build_music(stage, out, man, zones):
    arc = lp1_arc(stage)
    rows = scr9(arc)
    own = [r[1] for r in rows if r[2] == 10]
    started = set()                       # tracks some zone starts with LP1 request 0
    fades = {}                            # track -> fade-out times (frames) zones ask for
    names = list(own)
    for z in zones:
        if z["SUCCESS"] & 2 and z["SUCCESS STREAM FILE NO"]:
            nm = bgm_name(z["SUCCESS STREAM FILE NO"])
            if nm not in names:
                names.append(nm)
            if z["SUCCESS TEMP2"] == 0:   # zone kind: 0 start (TEMP1 = fade-in frames), 1 fade out, 2 request TEMP1
                started.add(nm)
            if z["SUCCESS TEMP2"] == 1:
                fades.setdefault(nm, set()).add(z["SUCCESS TEMP1"])
    play_t, stop_t = templates()
    s = Strq()
    s.version = 22
    secs = []
    tracks = []
    for k, nm in enumerate(names):
        e, where = find_lp1(LP1_STRQ, "SoundN\\BGM\\" + nm, stage)
        if e is None:
            man["missing"].append(dict(what="music stream request", name=nm))
            continue
        q = Strq(e.data)
        if len(q.streams) != 1:
            man["notes"].append("%s has %d streams; only the first is used" % (nm, len(q.streams)))
        sname, size, samples, ch, ls, le = q.streams[0]
        me, mwhere = find_lp1(LP1_MUSIC, sname, stage)
        if me is None or me.data[:4] != b"OggS":
            man["missing"].append(dict(what="music file", name=sname))
            continue
        base = os.path.basename(sname)
        rel = "lpc\\%s\\sound\\%s" % (stage, base)
        write(os.path.join(out, base + ".sngw"), me.data)
        si = len(s.streams)
        s.streams.append([rel, len(me.data), samples, ch, ls, le])
        plays, levels = [], []
        for sec in q.sections:
            w = struct.unpack("<40I", sec)
            if w[2] == 1:                 # LP1 'play' request (the only kind besides 7)
                req = BASE * (k + 1) + (w[0] & 0xFFFF)
                secs.append(play_section(play_t, req, si, k))
                plays.append(req)
            elif w[2] == 7:               # LP1 level change
                req = BASE * (k + 1) + (w[0] & 0xFFFF)
                secs.append(level_section(play_t, req, k, (w[9] >> 16) & 0xFFFF, w[25]))
                levels.append(req)
        for fr in sorted(fades.get(nm, ())):  # zone 'fade out and stop over fr frames' -> LP2 command 6
            req = BASE * (k + 1) + FADE_BASE + fr // 30
            secs.append(fade_section(play_t, req, k, int(fr * 1000 / 30)))
            levels.append(req)
        if not plays:                     # every stream needs one section that names it (the loader assumes it)
            req = BASE * (k + 1)
            secs.append(play_section(play_t, req, si, k))
            plays.append(req)
        tracks.append(dict(file=nm, stream=rel, from_arc=where, seconds=round(samples / 48000.0, 1), channels=ch,
                           loop=[ls, le], requests=plays, own=nm in own, zone_start=nm in started,
                           levels=len(levels),
                           not_converted=sum(1 for sec in q.sections if struct.unpack_from("<I", sec, 8)[0] not in (1, 7))))
    if not tracks:
        return None, {}
    # autostart at spawn only where no seg zone starts music (s104, s102 ...): where zones start tracks, LP1 relies
    # on them, and starting another track at spawn as well would play two at once
    auto = None if started else next((t for t in tracks if t["own"]), None)
    secs.insert(0, stop_section(stop_t, 2, auto["requests"][0] if auto else -1))
    s.sections = secs
    data = s.save()
    assert Strq(data).save() == data
    write(os.path.join(out, "bgm.stq"), data)
    man["music"] = dict(strq="lpc\\%s\\sound\\bgm" % stage, replaces=AREA_STRQ, autostart=auto and auto["file"],
                        start_request=2, tracks=tracks,
                        why="LP2's area loader calls request 2 on every load of %s; it stops LP1 music left from a "
                            "warp and, in stages where no seg zone starts music, starts the stage's first LP1 track (LP1 request 0, "
                            "fade-in 1.5 s, LP1 loop points). Tracks a zone starts play when you enter that zone "
                            "(BGM seg). LP1's level-change requests (command 7) become LP2 command 7 requests at the "
                            "same numbers, used by the BGM seg zones." % AREA)
    reqs = {t["file"]: t["requests"][0] for t in tracks}   # start request; level requests = start + LP1 number
    return ["rSoundStreamRequest\t%s\tlpc\\%s\\sound\\bgm" % (AREA_STRQ, stage)], reqs


def stages_all():
    return sorted(f[:-4] for f in os.listdir(SRC1) if f.endswith(".arc") and len(f) == 8 and f[0] == "s")


def build(stage):
    out = os.path.join(LPC, stage, "sound")
    man = dict(stage=stage, built=time.strftime("%Y-%m-%d %H:%M:%S"), missing=[], notes=[])
    lines = ["# LP1 %s sound (lp1_sound.py, Echo). Load after the stage's table: "
             "Redirect=lpc\\redirect_env_full_%s.txt;lpc\\redirect_sound_%s.txt" % (stage, stage, stage)]
    import lp1_sound_amb as A
    zones = lp1_seg(stage)
    ml, music_req = build_music(stage, out, man, zones)
    if ml:
        lines += ["# music: LP1 streams in an LP2 stream request (request 2 at area load starts the main track)"] + ml
    al, amb_req = A.build_ambience(stage, out, man, zones)
    if al:
        lines += ["# ambience: LP1 BGS loops (SPAC/SREQ), started by the SE seg zones below"] + al
    sl = A.build_segs(stage, out, man, zones, amb_req, music_req or {})
    if sl:
        lines += ["# LP1 seg zones -> 1-08's SE / BGM seg generators"] + sl
    write(os.path.join(out, "manifest_sound.json"), json.dumps(man, indent=1).encode())
    write(os.path.join(LPC, "redirect_sound_%s.txt" % stage), ("\r\n".join(lines) + "\r\n").encode())
    return man


def main():
    global LPC
    argv = list(sys.argv[1:])
    if "--out" in argv:   # Hive2 2026-11-24: a game copy's nativePC\lpc (default game\LP2's)
        k = argv.index("--out")
        LPC = argv[k + 1]
        del argv[k:k + 2]
    args = [a for a in argv if not a.startswith("--")]
    force = "--force" in argv
    stages = args or stages_all()
    prog = {}
    if os.path.exists(PROGRESS):
        prog = json.load(open(PROGRESS))
    tools = max(os.path.getmtime(os.path.join(HERE, f)) for f in ("lp1_sound.py", "lp1_sound_strq.py", "lp1_sound_fmt.py", "lp1_sound_amb.py", "lp1_hivesound.py"))
    for st in stages:
        if os.path.exists(STOP):
            print("STOP file found, stopping before", st)
            break
        mf = os.path.join(LPC, st, "sound", "manifest_sound.json")
        if not force and os.path.exists(mf) and os.path.getmtime(mf) > max(tools, os.path.getmtime(os.path.join(SRC1, st + ".arc"))):
            continue
        t = time.time()
        man = build(st)
        prog[st] = dict(done=time.strftime("%H:%M:%S"), seconds=round(time.time() - t, 1),
                        music=(man.get("music") or {}).get("autostart"), amb=[a["seq"] for a in (man.get("ambience") or {}).get("loops", [])], zones=man.get("zones"), missing=len(man["missing"]))
        os.makedirs(os.path.dirname(PROGRESS), exist_ok=True)
        json.dump(prog, open(PROGRESS, "w"), indent=1)
        print(st, prog[st])


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
