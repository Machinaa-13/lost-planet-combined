"""LP1 ambience and seg zones for our LP1 stages in LP2 (Echo; used by lp1_sound.py). Python 3 stdlib only.

Ambience: LP1 plays each stage's background loop (soundN\\SE\\EF\\SEQ_BGS_xxxx, a package of 2-4 non-looping mono
FWSE waves of 10-36 s) through a tiny sequence (soundN\\seq\\SEQ_BGS_xxxx: c1 00 c6 c2 then 'c5 n' waits, c7 cf =
start again) that restarts the package every sum(n)/30 s, overlapping each copy's fade-out with the next one's fade-in
by 0.7-2 s. That steady state is baked offline into one seamless mono loop per sequence:
  decode FWSE (MT Framework IMA) -> mix the package's waves -> overlap-add copies every P samples -> MS-ADPCM
  -> LP2 SPAC v10 (one program, one split, one wave looping 0..P-1) + one LP2 SREQ v18 request per sequence
  (built on aArea_1_01's BG ambience request 0, the same kind of looped 2D background request).
Zones: LP1's seg zones (rSoundSeg) and LP2's seg generators (rSoundSeGenerator) are the same design (shape, 4 corners,
height, CHECK, SUCCESS bits). Converted now:
  LP1 SUCCESS 4 (sequence)          -> LP2 SE seg zone, SUCCESS 1, SE request = that sequence's ambience request
  LP1 SUCCESS 2 (stream) request r  -> LP2 BGM seg zone, SUCCESS 2, stream request = our STRQ request (start or
                                       level change, same LP1 number)
Not yet: positional SEs (SUCCESS 1, global LP1 SE file numbers),
reverb (8), volume/reverb curves (0x80).
"""
import collections, os, struct
import mtlib
import lp1_sound_fmt as F
from lp1_sound import (AREA, FADE_BASE, find_lp1, lp1_arc, scr9, stages_all, lp1_seg, bgm_name, write)

LP1_SEQ = 0x48459606     # rSoundSeq
LP1_SPC = mtlib.lp1_type_id("rSoundPackage")
GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC")   # read only (templates)
TICKS = 30.0             # LP1 seq wait unit: 1/30 s (every BGS loop then overlaps its wave by 0.7-2 s)
_seq_table = None
_tpl = None


def lp2_res(area, typ, name):
    for e in mtlib.Arc(os.path.join(GAME2, area + ".arc")).entries:
        if e.type == mtlib.type_id(typ) and e.name.lower() == name.lower():
            return e.data
    raise KeyError(name)


def templates():
    """LP2 pieces our ambience is built from (read at build time, Capcom data stays out of git): aArea_1_01's BG
    ambience request 0, that package's split 0, program 0 and wave smpl chunk, its SE seg zone 0, and aArea_1_09's
    stream seg zone 6."""
    global _tpl
    if _tpl is None:
        q = F.Sreq(lp2_res("aArea_1_01", "rSoundRequest", "sound\\se\\BG\\BG_aArea_1_01\\BG_aArea_1_01"))
        p = F.Spac(lp2_res("aArea_1_01", "rSoundPackage", "sound\\se\\BG\\BG_aArea_1_01\\BG_aArea_1_01"))
        se = F.Seg(lp2_res("aArea_1_01", "rSoundSeGenerator", "Sound\\seg\\SE\\aArea_1_01_se"))
        st = F.Seg(lp2_res("aArea_1_09", "rSoundSeGenerator", "Sound\\seg\\SE\\aArea_1_09_se"))
        h = p.waves[0][0]
        i = h.index(b"smpl")
        smpl = h[i + 8:i + 8 + struct.unpack_from("<I", h, i + 4)[0]]
        _tpl = dict(req=q.requests[0], split=p.splits[0], program=p.programs[0], seg_se=se.records[0],
                    seg_stream=st.records[6], smpl=smpl)
    return _tpl


def seq_table():
    """LP1 seg 'SUCCESS SEQ REQUEST SEQ FILE NO' -> sequence name. The numbers are global (one table for the whole
    game); solved from the stages: a stage with one sequence names its number, the rest by elimination / order."""
    global _seq_table
    if _seq_table is None:
        known, multi = {}, []
        for st in stages_all():
            seqs = sorted(set(r[1] for r in scr9(lp1_arc(st)) if r[2] == 9))
            nos = sorted(set(z["SUCCESS SEQ REQUEST SEQ FILE NO"] for z in lp1_seg(st) if z["SUCCESS"] & 4))
            if len(seqs) == 1 and len(nos) == 1:
                known[nos[0]] = seqs[0]
            elif seqs and nos:
                multi.append((seqs, nos))
        for _ in range(4):
            for seqs, nos in multi:
                left = [s for s in seqs if s not in known.values()]
                free = [n for n in nos if n not in known]
                if len(left) == len(free) and left:
                    for n, sname in zip(sorted(free), sorted(left)):   # numbers follow the names' order
                        known[n] = sname
        _seq_table = known
    return _seq_table


def bgs_loop(stage, seqname, man):
    """(pcm, P, info): one mono loop for an LP1 BGS sequence, see the module note."""
    se, _ = find_lp1(LP1_SEQ, "SoundN\\seq\\" + seqname, stage)
    pe, _ = find_lp1(LP1_SPC, "soundN\\SE\\EF\\%s\\%s" % (seqname, seqname), stage)
    if se is None or pe is None:
        man["missing"].append(dict(what="ambience", name=seqname, seq=se is not None, package=pe is not None))
        return None
    code = se.data[16:]
    waits = [code[i + 1] for i in range(len(code) - 1) if code[i] == 0xC5]
    d = pe.data
    m, ver, nw, npg, nsp, opg, osp, opool = struct.unpack_from("<4s7I", d)
    o, pool, waves = 0x20, opool, []
    for i in range(nw):
        info = F.fwse_info(d[o:o + 0x28])
        if info["channels"] != 1:
            man["notes"].append("%s wave %d has %d channels" % (seqname, i, info["channels"]))
        n = info["size"] - info["header"]
        waves.append(F.fwse_decode(d[pool:pool + n], info["samples"]))
        pool += n
        o += info["header"]
    L = max(len(w) for w in waves)
    mix = [0.0] * L
    for w in waves:
        for i, v in enumerate(w):
            mix[i] += v
    g = 1.0 / max(1, len(waves)) ** 0.5   # power-preserving mix of decorrelated layers
    P = int(round(sum(waits) / TICKS * 48000 / 128.0)) * 128 if waits else (L // 128) * 128
    P = max(128, min(P, max(128, (L // 128) * 128)))
    loop = [0.0] * P
    for i, v in enumerate(mix):           # copies started every P samples, steady state
        loop[i % P] += v * g
    peak = max(1.0, max(abs(v) for v in loop))
    k = min(1.0, 32000.0 / peak)
    pcm = [int(round(v * k)) for v in loop]
    return pcm, P, dict(seq=seqname, waves=len(waves), wave_seconds=round(L / 48000.0, 2),
                        period_seconds=round(P / 48000.0, 2), waits=waits, gain=round(g * k, 3))


def seg_record(tpl, z, success, se=None, stream=None):
    """LP2 SEG record from an LP1 seg zone: same shape, corners, height, CHECK (LP2's own stream zones use LP1's CHECK
    values too, e.g. aArea_1_09 zone 6 c0000010), with our SE request or stream request."""
    r = bytearray(tpl)
    put = lambda i, v: struct.pack_into("<I", r, 4 * i, v & 0xFFFFFFFF)
    put(0, z["SHAPE"])
    put(1, 0)
    put(2, 0)
    put(3, 0)
    for k in range(4):
        x, y, zz, _ = z["p->mSetPos%d" % k]
        struct.pack_into("<4f", r, 4 * (4 + 4 * k), x, z["p->mPosY"], zz, 0.0)
    h = z["p->mHeight"]
    struct.pack_into("<4f", r, 4 * 0x14, h, h, h, h)
    struct.pack_into("<f", r, 4 * 0x18, z["p->mRadius"])
    put(0x19, z["CHECK"])
    struct.pack_into("<2f", r, 4 * 0x1A, z["CHECK TARGET ANGLE"], z["CHECK RANGE  ANGLE"])
    put(0x1C, z["CHECK CONDITIONAL NO"])
    put(0x1D, success)
    put(0x1E, se[1] if se else 0)
    F.seg_path(r, 0x7C, se[0] if se else None)
    put(0x2F, 0)
    F.seg_path(r, 0xC0, None)
    put(0x40, stream[1] if stream else 0)
    F.seg_path(r, 0x104, stream[0] if stream else None)
    put(0x51, 0)
    for off in (0x148, 0x188, 0x1C8, 0x20C, 0x24C):
        F.seg_path(r, off, None)
    struct.pack_into("<4B", r, 0x208, 0, 0, 0, 0)
    put(0xA3, 0)
    put(0xA4, -1)          # SET REVERB: none
    put(0xA5, -1)
    return bytes(r)


def build_ambience(stage, out, man, zones):
    t = templates()
    table = seq_table()
    used = []
    for z in zones:
        if z["SUCCESS"] & 4:
            nm = table.get(z["SUCCESS SEQ REQUEST SEQ FILE NO"])
            if nm is None:
                man["notes"].append("seq file %d unknown" % z["SUCCESS SEQ REQUEST SEQ FILE NO"])
            elif nm not in used:
                used.append(nm)
    if not used:
        return [], {}
    q = F.Sreq()
    q.version = 18
    reqno, amb = {}, []
    fmt = F.msadpcm_fmt()
    for nm in used:
        r = bgs_loop(stage, nm, man)
        if r is None:
            continue
        pcm, P, info = r
        data = F.msadpcm_encode(pcm)
        p = F.Spac()
        p.waves = [[F.riff_header(fmt, len(data), loop=(0, P - 1), smpl_tpl=t["smpl"]), data]]
        prog = bytearray(t["program"])
        struct.pack_into("<IIf", prog, 0, 0, 1, 0.0)      # program 0, one split, 0 dB
        struct.pack_into("<I", prog, 16, 0)               # runtime pointer
        sp = bytearray(t["split"])
        struct.pack_into("<IIf", sp, 0, 0, 0, 0.0)        # program 0, split 0, 0 dB
        struct.pack_into("<I", sp, 40, 0)                 # wave 0
        p.programs, p.splits = [bytes(prog)], [bytes(sp)]
        pd = p.save()
        assert F.Spac(pd).save() == pd
        path = "lpc\\%s\\sound\\%s" % (stage, nm)
        write(os.path.join(out, nm + ".spc"), pd)
        rq = bytearray(t["req"])
        n = len(q.requests)
        struct.pack_into("<H", rq, 0, n)                  # request number
        struct.pack_into("<H", rq, 0x24, 0)               # split 0
        struct.pack_into("<ii", rq, 0x90, len(q.packages), -1)
        struct.pack_into("<I", rq, 0x98, 0)               # runtime pointer
        q.requests.append(bytes(rq))
        q.packages.append(path)
        reqno[nm] = n
        info.update(package=path, request=n, bytes=len(pd))
        amb.append(info)
    if not amb:
        return [], {}
    qd = q.save()
    assert F.Sreq(qd).save() == qd
    write(os.path.join(out, "amb.srq"), qd)
    man["ambience"] = dict(request_file="lpc\\%s\\sound\\amb" % stage, loops=amb,
                           why="LP1 restarts each BGS package every N/30 s through a tiny sequence, overlapping its "
                               "fade-out; baked into one seamless MS-ADPCM loop per sequence (module note).")
    return ["rSoundRequest\tlpc\\%s\\sound\\amb\tlpc\\%s\\sound\\amb" % (stage, stage)] + \
           ["rSoundPackage\t%s\t%s" % (a["package"], a["package"]) for a in amb], reqno


def wall_seg(zones, tpl):
    """Sound13 2026-12-09: LP1's shut-out volume zones (CHECK bit 1, SUCCESS 0; s223's 6 at 45 / 45 / 45 / 50 / 30 / 30)
    -> LP2's WALL seg (Sound/seg/WALL/<area>_wall, sPlanet2Sound SegUnit Wall; 1-08's own is empty).
    LP1 (sSeGenerator set-up 0x00698490, factor 0x00697EC0, per voice 0x0068C7C0): the shut-out zones are paired in
    order (an odd last one alone) under one bounding box each; a sound whose line to the listener crosses a zone's box
    is played at volume x SHUTOUT VOLUME / 100, once per zone crossed. LP2 (0x00F506E0, from 0x0082D270 for every
    positional SE) is the same: big boxes (count, 2 zone numbers, AABB) over the zones, (100 - SHUTOUT VOLUME) % off
    once per SHUTOUT ID crossed. LP2's own walls soften the cut within 150 cm of a box edge (0x00F4E4D0) unless both
    SHUTOUT SIDE bits of the crossing are set: ours sets all four (0x0F = LP1's hard cut) and the side flag at +0x2A5 off
    (LP2's own walls: 1, a muffle pass LP1 doesn't have). Returns the SEG bytes or None."""
    wz = [z for z in zones if z["CHECK"] & 2]
    if not wz:
        return None
    recs, boxes = [], []
    for i, z in enumerate(wz):
        r = bytearray(seg_record(tpl, z, 0))
        struct.pack_into("<I", r, 4 * 1, i)                                   # SHUTOUT ID: one per zone
        struct.pack_into("<f", r, 0x2A0, float(z["SUCCESS SHUTOUT VOLUME"]))  # SUCCESS SHUTOUT VOLUME (LP1 u32 %)
        struct.pack_into("<BBxx", r, 0x2A4, 0x0F, 0)                          # SHUTOUT SIDE bits / side flag
        struct.pack_into("<f", r, 0x2A8, 0.0)
        struct.pack_into("<I", r, 0x2AC, i)                                   # UNIQUE ID
        recs.append(bytes(r))

    def bounds(z):
        xs = [z["p->mSetPos%d" % k][0] for k in range(4)]
        zs = [z["p->mSetPos%d" % k][2] for k in range(4)]
        y0 = z["p->mPosY"]
        return [min(xs), y0, min(zs)], [max(xs), y0 + z["p->mHeight"], max(zs)]
    for i in range(0, len(wz), 2):
        pair = [i] + ([i + 1] if i + 1 < len(wz) else [])
        lo, hi = [1e30] * 3, [-1e30] * 3
        for j in pair:
            a, c = bounds(wz[j])
            lo = [min(u, v) for u, v in zip(lo, a)]
            hi = [max(u, v) for u, v in zip(hi, c)]
        bx = bytearray(F.SEG_BOX)
        struct.pack_into("<Bxhh", bx, 0, len(pair), pair[0], pair[1] if len(pair) > 1 else -1)
        struct.pack_into("<3f", bx, 0x10, *lo)
        struct.pack_into("<3f", bx, 0x20, *hi)
        boxes.append(bytes(bx))
    g = F.Seg()
    g.records, g.boxes = recs, boxes
    d = g.save()
    assert F.Seg(d).save() == d
    return d


def build_segs(stage, out, man, zones, amb_req, music_req):
    t = templates()
    table = seq_table()
    se_recs, bgm_recs, skipped = [], [], collections.Counter()
    import lp1_hivesound as HS                    # Hive2 2026-11-24: LP1 SE zones (SUCCESS 1) and reverb zones (8)
    hs = HS.Stage(stage, out, man, lp1_arc(stage))
    amb_path = "lpc\\%s\\sound\\amb" % stage
    for z in zones:
        suc = z["SUCCESS"]
        if suc & 4:
            nm = table.get(z["SUCCESS SEQ REQUEST SEQ FILE NO"])
            if nm in amb_req:
                se_recs.append(seg_record(t["seg_se"], z, 1, se=(amb_path, amb_req[nm])))
        if suc & 2:
            nm = bgm_name(z["SUCCESS STREAM FILE NO"])
            kind, arg = z["SUCCESS TEMP2"], z["SUCCESS TEMP1"]
            if nm in music_req and kind in (0, 1, 2):
                # TEMP2 0 = start (TEMP1 fade-in frames), 1 = fade out + stop over TEMP1 frames, 2 = LP1 request TEMP1
                req = music_req[nm] + (0 if kind == 0 else (FADE_BASE + arg // 30 if kind == 1 else arg))
                bgm_recs.append(seg_record(t["seg_stream"], z, 2, stream=("lpc\\%s\\sound\\bgm" % stage, req)))
            else:
                skipped["stream zone for a missing track %s" % nm] += 1
        if suc & 1:
            rec = hs.se_record(seg_record, t["seg_se"], z)   # Hive2 2026-11-24
            if rec:
                se_recs.append(rec)
            else:
                skipped["SE (LP1 file %d)" % z["SUCCESS SE REQUEST SND FILE NO"]] += 1
        if suc & 0x80:
            skipped["volume/reverb curves"] += 1
    lines = hs.reverb(seg_record, zones, HS.lp1_reverb_presets(lp1_arc(stage)))   # Hive2 2026-11-24: rv.seg + reverb.rev
    if not lines:
        skipped["reverb"] += sum(1 for z in zones if z["SUCCESS"] & 8)
    lines += hs.lines                              # Hive2: the SE banks' identity lines (loaded with flag 1)
    for kind, recs, lp2 in (("se", se_recs, "Sound\\seg\\SE\\%s_se" % AREA),
                            ("bgm", bgm_recs, "Sound\\seg\\BGM\\%s_bgm" % AREA)):
        if not recs:
            continue
        g = F.Seg()
        g.records = recs
        gd = g.save()
        assert F.Seg(gd).save() == gd
        write(os.path.join(out, "%s.seg" % kind), gd)
        lines.append("rSoundSeGenerator\t%s\tlpc\\%s\\sound\\%s" % (lp2, stage, kind))
    wd = wall_seg(zones, t["seg_se"])              # Sound13 2026-12-09: LP1's shut-out volume zones
    if wd:
        write(os.path.join(out, "wall.seg"), wd)
        lines.append("rSoundSeGenerator\tSound\\seg\\WALL\\%s_wall\tlpc\\%s\\sound\\wall" % (AREA, stage))
    man["wall_zones"] = sum(1 for z in zones if z["CHECK"] & 2)
    man["zones"] = dict(lp1=len(zones), ambience=len(se_recs), music_start=len(bgm_recs),
                        not_converted=dict(skipped))
    return lines
