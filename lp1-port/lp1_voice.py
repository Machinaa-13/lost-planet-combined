"""LP1 radio voices for our LP1 missions in LP2 (Chime, 2026-11-02). Python 3 stdlib only.

python lp1_voice.py [bank ...] [--force]        all 13 banks by default (RV_0000 ... RV_1001)

What LP1 does (LostPlanetDX10.exe, notes\\lp1-missions.md "Voices and audio cues (Chime)"):
  uIdMessage00 (the radio window, a uSprLayout) loads 13 SE banks soundN\\se\\RV\\RV_xxxx\\RV_xxxx (core_eng.arc, one
  per mission part: 0x0095BFF0) and, when a radio message opens, looks its number up in a per-mission table
  (0x0095C910; tables of {message, request, closeKind} at 0x00CBCC78 ...) and plays that request of the mission's bank
  (0x0068BEC0). When the voice ends it plays request 4 (a short click, 0x0095C310); when the window closes request 1
  (closeKind 0) or 3 (closeKind 1) (0x0095C4E0). Requests 0..4 = program 0 (radio clicks), 5.. = program 1 (lines).
  Voice requests carry pitch -1200 cents (+0x28): the waves are 24 kHz audio stored as "48 kHz" and played an octave
  down, so a line lasts samples / 24000 s. LP2 does exactly the same in its own RV banks (RV_aArea_*), so LP2's radio
  request is the template here. Lines LP1 never recorded point at a silent 0.16 s wave; they stay silent.

What it writes (new files only, under game\\LP2\\nativePC\\lpc\\voice\\, nothing Capcom overwritten):
  RV_xxxx.spc   LP2 rSoundPackage (SPAC v10): LP1's waves decoded (FWSE, MT IMA) and re-encoded as MS-ADPCM mono
                (LP2's SE format), same sample rate label and length; programs / splits as in LP1.
  RV_xxxx.srq   LP2 rSoundRequest (SREQ v18): every LP1 request, built on aArea_1_08's RV_aArea_1_08 requests
                (clicks: its request 0; lines: its request 0x14, i.e. LP2's own radio voice settings: 2D, one voice
                per match, -1200 cents). All line requests share one group, so a new line stops the old one.
                Its package path is lpc\\voice\\RV_xxxx (the DLL loads the package first, with flag 1).
  voice_table.txt  one row per (mission part, message) of LP1's tables: part, stages, message, bank, request,
                voice seconds, voiced (0 = LP1's silent placeholder), close request, page seconds (LP1's subtitle
                time for the message, from msg_eng_02 via lp1_mission.message).
  manifest_voice.json
Sources (read only): source-files\\LP1\\core_eng.arc (a copy of LP1's ZZPack2\\core_eng.arc), source-files\\LP1\\
LostPlanetDX10.exe (the tables), game\\LP2\\nativePC\\arcXmlTmpPC\\aArea_1_08.arc (templates, read at build time).
Resumable: a bank whose .srq is newer than this script and the archive is skipped (--force redoes it); stops between
banks when work\\STOP exists.
"""
import json, math, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib
import lp1_sound_fmt as F

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
CORE = os.path.join(SRC1, "core_eng.arc")
EXE = os.path.join(SRC1, "LostPlanetDX10.exe")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC", "aArea_1_08.arc")
OUT = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc", "voice")
STOP = os.path.join(mtlib.WORK, "STOP")
REL = "lpc\\voice\\"
LINE_GROUP = 20          # SREQ +0x10 (second group id) of every line request: one line at a time
BANKS = ["RV_0000", "RV_0100", "RV_0200", "RV_0300", "RV_0400", "RV_0500", "RV_0600", "RV_0700", "RV_0800",
         "RV_0801", "RV_0900", "RV_1000", "RV_1001"]
# LP1 0x0095C910: mission number (+0x2E of uIdMessage00) -> table address, bank slot, stages it applies to
# (missions 8 and 10 pick by stage; mission 11 has no table).
PARTS = [
    dict(part="m0", mission=0, table=0x00CBCC78, bank="RV_0000", stages="*"),
    dict(part="m1", mission=1, table=0x00CBCD08, bank="RV_0100", stages="*"),
    dict(part="m2", mission=2, table=0x00CBCE50, bank="RV_0200", stages="*"),
    dict(part="m3", mission=3, table=0x00CBCF80, bank="RV_0300", stages="*"),
    dict(part="m4", mission=4, table=0x00CBCFD8, bank="RV_0400", stages="*"),
    dict(part="m5", mission=5, table=0x00CBD068, bank="RV_0500", stages="*"),
    dict(part="m6", mission=6, table=0x00CBD0E0, bank="RV_0600", stages="*"),
    dict(part="m7", mission=7, table=0x00CBD180, bank="RV_0700", stages="*"),
    dict(part="m8a", mission=8, table=0x00CBD210, bank="RV_0800", stages="s401,s402"),
    dict(part="m8b", mission=8, table=0x00CBD270, bank="RV_0801", stages="s501,s502"),
    dict(part="m9", mission=9, table=0x00CBD2F8, bank="RV_0900", stages="*"),
    dict(part="m10a", mission=10, table=0x00CBD358, bank="RV_1000", stages="s601,s603"),
    dict(part="m10b", mission=10, table=0x00CBD3C8, bank="RV_1001", stages="s611,s612"),
]


# ------------------------------------------------------------------ LP1 exe tables
class PE:
    def __init__(self, path):
        d = self.d = open(path, "rb").read()
        e = struct.unpack_from("<I", d, 0x3C)[0]
        ns, so = struct.unpack_from("<H", d, e + 6)[0], struct.unpack_from("<H", d, e + 20)[0]
        self.base = struct.unpack_from("<I", d, e + 24 + 28)[0]
        self.secs = [struct.unpack_from("<4I", d, e + 24 + so + 40 * i + 8) for i in range(ns)]

    def i32(self, va):
        r = va - self.base
        for vs, v, rs, ra in self.secs:
            if v <= r < v + max(vs, rs):
                return struct.unpack_from("<i", self.d, ra + r - v)[0]
        raise KeyError(hex(va))


def voice_tables():
    pe = PE(EXE)
    out = []
    for p in PARTS:
        a, rows = p["table"], []
        while True:
            m = pe.i32(a)
            if m == -1 or len(rows) > 200:
                break
            rows.append((m, pe.i32(a + 4), pe.i32(a + 8)))
            a += 12
        out.append(dict(p, rows=rows))
    return out


# ------------------------------------------------------------------ LP1 banks
_core = None


def core():
    global _core
    if _core is None:
        if not os.path.exists(CORE):
            sys.exit("missing %s: copy LP1's nativePC\\ZZPack2\\core_eng.arc there (copy, never move)" % CORE)
        _core = mtlib.Arc(CORE)
    return _core


def lp1_bank(bank):
    spc = srq = None
    for e in core().entries:
        n = e.name.lower()
        if n.endswith(("\\%s\\%s" % (bank, bank)).lower()):
            if e.data[:4] == b"SPAC":
                spc = e.data
            elif e.data[:4] == b"SREQ":
                srq = e.data
    if spc is None or srq is None:
        raise KeyError(bank)
    m, ver, nw, npg, nsp, opg, osp, opool = struct.unpack_from("<4s7I", spc)
    o, pool, waves = 0x20, opool, []
    for i in range(nw):
        if struct.unpack_from("<i", spc, o)[0] == -1:
            waves.append(None)
            o += 4
            continue
        inf = F.fwse_info(spc[o:o + 0x28])
        n = inf["size"] - inf["header"]
        waves.append(dict(info=inf, data=spc[pool:pool + n]))
        pool += n
        o += inf["header"]
    progs = [struct.unpack_from("<5I", spc, opg + 0x14 * i) for i in range(npg)]
    splits = [struct.unpack_from("<II", spc, osp + 0x2C * i) + (struct.unpack_from("<I", spc, osp + 0x2C * i + 0x28)[0],)
              for i in range(nsp)]
    q = F.Sreq(srq)   # LP1 v14: 0x98-byte requests; +0 u16 number, +8 kind (1 / 0), +0x1E program, +0x20 split
    reqs = []
    for r in q.requests:
        no = struct.unpack_from("<H", r, 0)[0]
        pg, sp = struct.unpack_from("<HH", r, 0x1E)
        pitch = struct.unpack_from("<i", r, 0x28)[0]
        reqs.append(dict(no=no, kind=r[8], program=pg, split=sp, pitch=pitch))
    return waves, progs, splits, reqs


# ------------------------------------------------------------------ LP2 templates
_tpl = None


def templates():
    global _tpl
    if _tpl is None:
        spc = srq = None
        for e in mtlib.Arc(GAME2).entries:
            if e.name.lower().endswith("rv_aarea_1_08"):
                if e.data[:4] == b"SPAC":
                    spc = F.Spac(e.data)
                elif e.data[:4] == b"SREQ":
                    srq = F.Sreq(e.data)
        h = spc.waves[0][0]
        i = h.index(b"smpl")
        smpl = h[i + 8:i + 8 + struct.unpack_from("<I", h, i + 4)[0]]
        reqs = {struct.unpack_from("<H", r, 0)[0]: r for r in srq.requests}
        _tpl = dict(smpl=smpl, program=spc.programs[1], split=spc.splits[2], click=reqs[0], line=reqs[0x14],
                    sreq=srq)
    return _tpl


def wave_pcm(w):
    return F.fwse_decode(w["data"], w["info"]["samples"])


def db(v127):
    return 0.0 if v127 >= 127 or v127 <= 0 else round(20.0 * math.log10(v127 / 127.0), 2)


def build_bank(bank, man):
    t = templates()
    waves, progs, splits, reqs = lp1_bank(bank)
    spac = F.Spac()
    seconds, silent = [], []
    for i, w in enumerate(waves):
        if w is None:
            spac.waves.append([None, b""])
            seconds.append(0.0)
            silent.append(True)
            continue
        pcm = wave_pcm(w)
        n = (len(pcm) + 127) // 128 * 128
        pcm = list(pcm) + [0] * (n - len(pcm))
        data = F.msadpcm_encode(pcm)
        spac.waves.append([F.riff_header(F.msadpcm_fmt(w["info"]["rate"]), len(data), None, t["smpl"]), data])
        seconds.append(w["info"]["samples"] / float(w["info"]["rate"]))
        silent.append(max(abs(x) for x in pcm) < 16)
    for pid, nsp, vol, _z, _rt in progs:
        p = bytearray(t["program"])
        struct.pack_into("<IIf", p, 0, pid, nsp, db(vol))
        spac.programs.append(bytes(p))
    for pid, sno, wi in splits:
        s = bytearray(t["split"])
        struct.pack_into("<II", s, 0, pid, sno)
        struct.pack_into("<I", s, 0x28, wi)
        spac.splits.append(bytes(s))
    split_wave = {(p, s): w for p, s, w in splits}
    q = F.Sreq()
    q.version, q.h6 = 18, t["sreq"].h6
    q.packages = [REL + bank]
    rows = []
    for r in reqs:
        line = r["program"] != 0
        b = bytearray(t["line"] if line else t["click"])
        struct.pack_into("<H", b, 0, r["no"])
        struct.pack_into("<HH", b, 0x1E, r["program"], r["split"])
        struct.pack_into("<h", b, 0x10, LINE_GROUP if line else r["no"])
        struct.pack_into("<i", b, 0x28, r["pitch"])          # LP1's own pitch (-1200 on lines, 0 on clicks)
        struct.pack_into("<i", b, 0x90, 0)                   # package 0
        q.requests.append(bytes(b))
        wi = split_wave.get((r["program"], r["split"]))
        sec = seconds[wi] if wi is not None else 0.0
        if r["pitch"]:
            sec *= 2.0 ** (-r["pitch"] / 1200.0)
        rows.append(dict(no=r["no"], wave=wi, seconds=round(sec, 3), silent=wi is None or silent[wi], kind=r["kind"]))
    os.makedirs(OUT, exist_ok=True)
    for ext, data in ((".spc", spac.save()), (".srq", q.save())):
        tmp = os.path.join(OUT, bank + ext + ".tmp")
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, os.path.join(OUT, bank + ext))
    # check what we wrote reads back
    assert F.Spac(open(os.path.join(OUT, bank + ".spc"), "rb").read()).save() == spac.save()
    assert F.Sreq(open(os.path.join(OUT, bank + ".srq"), "rb").read()).save() == q.save()
    man["banks"][bank] = dict(waves=len(waves), programs=len(progs), splits=len(splits), requests=len(reqs),
                             spc_bytes=os.path.getsize(os.path.join(OUT, bank + ".spc")),
                             line_seconds=round(sum(x["seconds"] for x in rows if x["no"] >= 5 and not x["silent"]), 1),
                             requests_detail=rows)
    return rows


# ------------------------------------------------------------------ extra SE banks and the cue stream request
# LP1 SE banks the scripted audio needs (2D, so the radio click request is the template; pitch kept from LP1).
# (archive in source-files\LP1, LP1 path under soundN\se, our name)
SE_BANKS = [("s223", "EF\\EF_QUAKE\\EF_QUAKE", "EF_QUAKE")]   # real-time event op 0x1B "quake" (0x006A87E0)
SE_BANKS.append(("core", "WP_COMMON\\WP_COMMON_00\\WP_COMMON_00", "WP_COMMON_00"))   # Stage2 2026-11-07: event op 0x18 (opEffect 0x006A8F30)
# Props2 2026-11-08: the LP1 objects' own banks, for their break sounds (work\dll\src\lp1\lp1_break.cpp, lp1_doors.py BREAK)
SE_BANKS += [("m10_s100", "OM\\OM_8653\\OM_8653", "OM_8653"), ("m00_s220", "OM\\OM_8604\\OM_8604", "OM_8604"),
             ("m00_s220", "OM\\om_8637\\om_8637", "OM_8637"), ("m00_s220", "OM\\OM_863F\\OM_863F", "OM_863F")]


def build_se_bank(arc, path, name, man):
    t = templates()
    want = ("soundn\\se\\" + path).lower()
    spc = srq = None
    for e in mtlib.Arc(os.path.join(SRC1, arc + ".arc")).entries:
        if e.name.lower() == want:
            if e.data[:4] == b"SPAC":
                spc = e.data
            elif e.data[:4] == b"SREQ":
                srq = e.data
    if spc is None or srq is None:
        man.setdefault("missing", []).append(path)
        return
    global _core
    saved = _core
    try:   # reuse build_bank's code path on this archive's bank
        class One:
            entries = [type("E", (), dict(name="x\\%s\\%s" % (name, name), data=spc))(),
                       type("E", (), dict(name="x\\%s\\%s" % (name, name), data=srq))()]
        _core = One()
        rows = build_bank(name, man)
    finally:
        _core = saved
    man["banks"][name]["from"] = "%s.arc soundN\\se\\%s" % (arc, path)
    return rows


CUE_GROUP = 0x4C31            # 'L1', the group of every LP1 track (lp1_sound.GROUP)
CUE_TRACKS = [("core_eng", "BGM00036", 50)]   # LP1 results theme (FUN_006918A0 plays BGM 0x36 on the result screen)
# Flow 2026-11-24: request 11 = BGM00001, LP1's title theme, which its InterMission archive brings and plays under the
# InterMission screen between missions (src\lp1\lp1_flow.cpp cue "intermission")
CUE_TRACKS.append(("InterMission", "BGM00001", 50))
LP1REF_PACK = os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2")   # read only


def cue_entries(arc):
    r"""Flow 2026-11-24: a cue track's archive: core_eng (source-files), else source-files\LP1\<arc>.arc, else the
    player's LP1 install copy (game\LP1ref\nativePC\ZZPack2, read only)"""
    if arc == "core_eng":
        return core().entries
    for d in (SRC1, LP1REF_PACK):
        f = os.path.join(d, arc + ".arc")
        if os.path.exists(f):
            return mtlib.Arc(f).entries
    return []


def build_cues(man):
    """lpc\\voice\\cues.stq: request 1 = fade every LP1 track out over 2 s (command 6, mode 2 = from any stream
    request, group 'L1'), 3 = over 0.5 s, 2 = stop them now (command 2), 10 + i = play cue track i (group 'L1', so a
    stage's request 2 stops it). Built on Echo's sections (lp1_sound.templates)."""
    import lp1_sound as S
    from lp1_sound_strq import Strq
    play_t, stop_t = S.templates()
    s = Strq()
    s.version = 22
    secs = []
    for i, (arc, nm, k) in enumerate(CUE_TRACKS):
        q = me = None
        ents = cue_entries(arc)   # Flow 2026-11-24 (was: core_eng or source-files only)
        for e in ents:
            if e.name.lower() == ("soundn\\bgm\\" + nm).lower() and e.data[:4] == b"STRQ":
                q = Strq(e.data)
        if q is None:
            man.setdefault("missing", []).append(nm)
            continue
        sname, size, samples, ch, ls, le = q.streams[0]
        for e in ents:   # Flow 2026-11-24: the wave from the same archive (was: core_eng only)
            if e.name.lower() == sname.lower() and e.data[:4] == b"OggS":
                me = e
        if me is None:
            man.setdefault("missing", []).append(sname)
            continue
        with open(os.path.join(OUT, nm + ".sngw.tmp"), "wb") as f:
            f.write(me.data)
        os.replace(os.path.join(OUT, nm + ".sngw.tmp"), os.path.join(OUT, nm + ".sngw"))
        si = len(s.streams)
        s.streams.append([REL + nm, len(me.data), samples, ch, ls, le])
        secs.append(S.play_section(play_t, 10 + i, si, k, fade_ms=0))
        man.setdefault("cues", {})[nm] = dict(request=10 + i, seconds=round(samples / 48000.0, 1), loop=[ls, le])

    def fade_all(req, ms):
        w = list(play_t)
        w[0], w[1], w[2] = req, 1, 6          # command 6: fade out over +0x68 ms, then stop
        w[5] = 2 | (CUE_GROUP << 16)          # mode 2 (any stream request), group 'L1'
        w[6] = S.s16pair(-1, -1)              # any track
        w[9] = S.s16pair(-1, -1)
        w[26] = ms
        w[38] = 0xFFFFFFFF
        w[40] = w[41] = 0
        return Strq.sec_put(w)
    secs.insert(0, fade_all(1, 2000))
    secs.insert(1, S.stop_section(stop_t, 2, -1))
    secs.insert(2, fade_all(3, 500))
    s.sections = secs
    data = s.save()
    assert Strq(data).save() == data
    with open(os.path.join(OUT, "cues.stq.tmp"), "wb") as f:
        f.write(data)
    os.replace(os.path.join(OUT, "cues.stq.tmp"), os.path.join(OUT, "cues.stq"))
    man["cues_stq"] = dict(path=REL + "cues", requests={"1": "fade all LP1 music 2 s", "2": "stop all LP1 music",
                                                       "3": "fade all LP1 music 0.5 s",
                                                       "10": "play BGM00036 (results)",
                                                       "11": "play BGM00001 (InterMission screen; Flow 2026-11-24)"})


def save_text(path, text):
    """New file + rename (game copies hard-link generated files; a rename never changes what a copy has open)."""
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(path + ".tmp", path)


def page_seconds(no):
    try:
        import lp1_mission
        m = lp1_mission.message(2, no)
        return round(sum(p["seconds"] for p in m["pages"]), 2) if m else 0.0, (m["pages"][0]["text"] if m else "")
    except Exception as ex:  # noqa
        return 0.0, "(%s)" % ex


def main():
    global OUT
    argv = list(sys.argv[1:])
    if "--out" in argv:   # Flow 2026-11-24: write into a game copy (game\<copy>\nativePC\lpc\voice) instead of game\LP2
        i = argv.index("--out")
        OUT = os.path.join(mtlib.ROOT, "game", argv[i + 1], "nativePC", "lpc", "voice")
        del argv[i:i + 2]
        sys.argv[1:] = argv
        print("output:", OUT)
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    force = "--force" in sys.argv
    banks = [b for b in BANKS if not args or b in args]
    man_path = os.path.join(OUT, "manifest_voice.json")
    man = dict(banks={}, built=time.strftime("%Y-%m-%d %H:%M:%S"))
    if os.path.exists(man_path):
        try:
            man["banks"] = json.load(open(man_path, encoding="utf-8")).get("banks", {})
        except Exception:  # noqa
            pass
    newest = max(os.path.getmtime(__file__), os.path.getmtime(CORE), os.path.getmtime(os.path.join(HERE, "lp1_sound_fmt.py")))
    reqrows = {}
    for b in banks:
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", b)
            break
        srq = os.path.join(OUT, b + ".srq")
        if not force and os.path.exists(srq) and os.path.getmtime(srq) > newest and b in man["banks"]:
            print(b, "up to date")
            reqrows[b] = man["banks"][b]["requests_detail"]
            continue
        t0 = time.time()
        reqrows[b] = build_bank(b, man)
        print("%s: %d requests, %.1f s of lines, %.1f s to build" % (b, len(reqrows[b]), man["banks"][b]["line_seconds"], time.time() - t0))
        save_text(man_path, json.dumps(man, indent=1))
    if not args or "cues" in args:
        for arc, path, name in SE_BANKS:
            build_se_bank(arc, path, name, man)
            print("%s: from %s.arc" % (name, arc))
        build_cues(man)
        print("cues.stq:", man.get("cues"), "missing:", man.get("missing"))
    for b in BANKS:   # the table needs every bank's request info
        if b not in reqrows and b in man["banks"]:
            reqrows[b] = man["banks"][b]["requests_detail"]
    lines = ["# LP1 radio voices (lp1_voice.py, Chime): LP1 uIdMessage00 tables 0x00CBCC78.. -> lpc\\voice\\<bank>.srq",
             "# part\tmission\tstages\tmessage\tbank\trequest\tvoice_s\tvoiced\tclose_request\tpage_s\ttext"]
    longer = []
    for t in voice_tables():
        by_no = {r["no"]: r for r in reqrows.get(t["bank"], [])}
        for msg, req, close in t["rows"]:
            r = by_no.get(req)
            sec = r["seconds"] if r else 0.0
            voiced = 1 if r and not r["silent"] else 0
            ps, text = page_seconds(msg)
            if voiced and sec > ps:
                longer.append((t["part"], msg, sec, ps))
            lines.append("%s\t%d\t%s\t%d\t%s\t%d\t%.3f\t%d\t%d\t%.2f\t%s" % (
                t["part"], t["mission"], t["stages"], msg, t["bank"], req, sec, voiced, 3 if close else 1, ps,
                text.replace("\n", " ").replace("\t", " ")[:60]))
    os.makedirs(OUT, exist_ok=True)
    save_text(os.path.join(OUT, "voice_table.txt"), "\n".join(lines) + "\n")
    # every msg_eng_02 message's subtitle time (the DLL mirrors mission.cpp's subtitle queue with it, so a line that
    # waits behind another one starts with its own subtitle page)
    import lp1_mission
    secs = ["# message\tseconds (sum of LP1 page times, lp1_mission.message(2, n))"]
    for no in range(len(lp1_mission.msg_file(2))):
        m = lp1_mission.message(2, no)
        secs.append("%d\t%.2f" % (no, sum(p["seconds"] for p in m["pages"]) if m else 0.0))
    save_text(os.path.join(OUT, "page_seconds.txt"), "\n".join(secs) + "\n")
    # LP1 music per stage (Echo's lpc\<stage>\sound\manifest_sound.json): BGM number -> our STRQ start request
    mus = ["# stage\tbgm\tstart_request\ttrack_index (lpc\\<stage>\\sound\\bgm.stq, lp1_sound.py)"]
    lpc = os.path.dirname(OUT)
    for st in sorted(os.listdir(lpc)):
        mp = os.path.join(lpc, st, "sound", "manifest_sound.json")
        if not os.path.exists(mp):
            continue
        ms = json.load(open(mp, encoding="utf-8")).get("music") or {}
        for k, t in enumerate(ms.get("tracks", [])):
            mus.append("%s\t%d\t%d\t%d" % (st, int(t["file"][3:]), t["requests"][0], k))
    save_text(os.path.join(OUT, "stage_music.txt"), "\n".join(mus) + "\n")
    man["voice_longer_than_pages"] = longer
    save_text(man_path, json.dumps(man, indent=1))
    print("voice_table.txt: %d rows; lines longer than their subtitle pages: %d %s" % (len(lines) - 2, len(longer), longer[:6]))


if __name__ == "__main__":
    import safeargs
    safeargs.check(__doc__)
    main()
