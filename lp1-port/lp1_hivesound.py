r"""LP1 positional SE zones and reverb zones for our LP1 stages (Hive2, 2026-11-24; parity WP-I: s111-AU03, s104-AU04,
s223-AU08). Used by lp1_sound_amb.build_segs (Echo's stage sound build); Python 3 stdlib only.

    python lp1_sound.py s111 s104 s223 --force --out <game copy>\nativePC\lpc          (rebuilds the stage sound)

What LP1 does (rSoundSeg zones, LP1 seg SUCCESS bits; LP2's rSoundSeGenerator is the same design, uSoundSeGenerator
0x00F51050 / 0x00F50410):
  * SUCCESS 1 (SE): while you are inside a box zone, its SE request plays (LP2: shape 1 zones count per GENERATOR NO
    (+0x32C): the first zone of a generator entered starts the request, the last one left stops it, 0x00F50520; the
    voice is a 3D request played at the generator, vtable +0x64 with the generator's position). s111: 9 zones of
    SE file 2 (EF_TAKI, waterfalls: requests 0..10, the start's tunnels) and 1 of file 83 (EF_HAMUSHI1, flying insects,
    the hive hall); s104: file 84 (EF_HAMUSHI2) and 85 (EF_NADARE, avalanche rumble by the cliff rocks).
    The SE file numbers are LP1-global (the FILE ID's low half is a name hash we don't have): solved per stage from the
    stage's ScrList SE packages (type 9 rows, para 0) and the request numbers the zones use (file 2 asks for request
    10: only EF_TAKI has 11 requests; 83 / 84 / 85 follow the names' order HAMUSHI1 < HAMUSHI2 < NADARE, and zone 85
    sits by s104's falling cliff rocks).
  * SUCCESS 8 (reverb): REVERB INDEX NO picks one of LP1's 13 reverb presets (soundN\rev\REVS_0000: mountains,
    underwater, hallway, smallroom, cave, ...). LP2: a reverb seg (Sound\seg\reverb\aArea_1_08_rv, empty in 1-08)
    whose zones SET REVERB n = environment n of the area's rPlanetReverb (Sound\reverb\aArea_1_08: environments of
    four I3DL2 parameter sets, EffectNo 0 in use; REVERBOUT 0 when you leave). Ours: environment 0 = no reverb (LP1
    outside a reverb zone), environment k + 1 = LP1 preset k (MT's own reverb model mapped onto I3DL2, approximate:
    decay = mReverbTime, reflections delay = mInitialDelayTime, reverb delay = mReverbDelayTime, level from
    mOutputLevel, early / late from mERFRBalance, HF from mHighDamp, diffusion / density scaled to %).
Writes (new files only, under the stage's lpc\<stage>\sound\): EF_<name>.spc / .srq (LP1 waves re-encoded MS-ADPCM
mono, LP1 loop points kept), se.seg records (added by lp1_sound_amb), rv.seg, reverb.lprev, and redirect lines.
"""
import math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "xfs"))
import mtlib  # noqa: E402
import lp1_sound_fmt as F  # noqa: E402

B = chr(92)
T = chr(9)
# LP1 global SE file number -> SE package name, per stage (see the module note)
SE_FILES = {"s111": {2: "EF_TAKI", 83: "EF_HAMUSHI1"}, "s104": {84: "EF_HAMUSHI2", 85: "EF_NADARE"}}
REVERB_ENV0 = "no reverb (LP1 outside its reverb zones)"
_tpl = None


def _lp2_res(area, typ, name):
    G = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "arcXmlTmpPC")   # read only (templates)
    for e in mtlib.Arc(os.path.join(G, area + ".arc")).entries:
        if e.type == mtlib.type_id(typ) and e.name.lower() == name.lower():
            return e.data
    raise KeyError(name)


def templates():
    """LP2 pieces: aArea_1_02's positional BG request 4 (3D, +0x15 = 1, own group), a program / split, the smpl chunk;
    aArea_4_01's reverb zone 0 and its rPlanetReverb (environment layout)."""
    global _tpl
    if _tpl is None:
        q = F.Sreq(_lp2_res("aArea_1_02", "rSoundRequest", B.join(("sound", "se", "BG", "BG_aArea_1_02", "BG_aArea_1_02"))))
        p = F.Spac(_lp2_res("aArea_1_02", "rSoundPackage", B.join(("sound", "se", "BG", "BG_aArea_1_02", "BG_aArea_1_02"))))
        rv = F.Seg(_lp2_res("aArea_4_01", "rSoundSeGenerator", B.join(("Sound", "seg", "reverb", "aArea_4_01_rv"))))
        rev = _lp2_res("aArea_1_08", "rPlanetReverb", B.join(("Sound", "reverb", "aArea_1_08")))
        reqs = {struct.unpack_from("<H", r, 0)[0]: r for r in q.requests}
        h = p.waves[0][0]
        i = h.index(b"smpl")
        _tpl = dict(req=reqs[4], h6=q.h6, program=p.programs[0], split=p.splits[0],
                    smpl=h[i + 8:i + 8 + struct.unpack_from("<I", h, i + 4)[0]], rv=rv.records[0], rev=rev)
    return _tpl


def _db(v127):
    return 0.0 if v127 >= 127 or v127 <= 0 else round(20.0 * math.log10(v127 / 127.0), 2)


# ------------------------------------------------------------------ SE banks
def lp1_bank(arc, name):
    want = B.join(("soundn", "se", "ef", name, name)).lower()
    spc = srq = None
    for e in arc.entries:
        if e.name.lower() == want:
            if e.data[:4] == b"SPAC":
                spc = e.data
            elif e.data[:4] == b"SREQ":
                srq = e.data
    return spc, srq


def build_bank(stage, arc, name, out, man, zone_loops=False):
    """LP1 SE package + request list -> lpc\\<stage>\\sound\\<name>.spc / .srq. Returns the LP2 path or None."""
    spc, srq = lp1_bank(arc, name)
    if spc is None or srq is None:
        man.setdefault("missing", []).append("SE bank " + name)
        return None
    t = templates()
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
    p2 = F.Spac()
    loops = 0
    # LP1 request kind 1 = a looping request: a wave without its own loop points loops whole (EF_HAMUSHI1 / 2)
    # Loop 2026-11-29: kind 1 is LP1's ordinary "play" (every one-shot has it: footsteps, OM_860E 12, WP_0000 0 ...);
    # LP1 loops a wave only by its own FWSE loop points. The whole-wave loop is kept for this file's own zone banks
    # (zone_loops=True, Hive2's hive / s104 ambience zones); lp1_se3d.py's one-shot banks pass zone_loops=False.
    # Sound10 2026-11-29: the zone banks too (default False now). LP1's seg zone SE action (sSeGenerator::vfunc_06
    # 0x006994E0 -> 0x00698F00 -> 0x00697520) plays its request ONCE at the player (+50 cm) when the zone is entered
    # (it sets CHECK 0x10, which disarms the zone until you leave it), and nothing stops it on the way out; the waves of
    # EF_HAMUSHI1 / 2 and EF_NADARE have no FWSE loop points (-1, -1): they are one-shots in LP1. LP2's generator plays
    # the request on entry the same way and on leaving only its "out" SE (0x00F50520: none in our records), so with the
    # whole-wave loop ours kept one going for ever. EF_TAKI (s111 waterfalls) keeps LP1's own loop points.
    q1 = F.Sreq(srq)
    split_wave = {(pid, sno): wi for pid, sno, wi in splits}
    loop_waves = set()
    for r in q1.requests:
        if zone_loops and r[8] == 1:
            wi = split_wave.get(struct.unpack_from("<HH", r, 0x1E))
            if wi is not None:
                loop_waves.add(wi)
    for wi, w in enumerate(waves):
        if w is None:
            p2.waves.append([None, b""])
            continue
        pcm = F.fwse_decode(w["data"], w["info"]["samples"])
        n = (len(pcm) + 127) // 128 * 128
        pcm = list(pcm) + [0] * (n - len(pcm))
        data = F.msadpcm_encode(pcm)
        ls, le = w["info"]["loop"]
        loop = (ls, le) if 0 <= ls < le <= len(pcm) else None
        if loop is None and wi in loop_waves:
            loop = (0, len(pcm) - 1)
        loops += loop is not None
        p2.waves.append([F.riff_header(F.msadpcm_fmt(w["info"]["rate"]), len(data), loop, t["smpl"]), data])
    for pid, nsplit, vol, _z, _rt in progs:
        p = bytearray(t["program"])
        struct.pack_into("<IIf", p, 0, pid, nsplit, _db(vol))
        struct.pack_into("<I", p, 16, 0)
        p2.programs.append(bytes(p))
    for pid, sno, wi in splits:
        s = bytearray(t["split"])
        struct.pack_into("<IIf", s, 0, pid, sno, 0.0)
        struct.pack_into("<I", s, 0x28, wi)
        p2.splits.append(bytes(s))
    path = B.join(("lpc", stage, "sound", name))
    q2 = F.Sreq()
    q2.version, q2.h6 = 18, t["h6"]
    q2.packages = [path]
    rows = []
    for r in q1.requests:
        no = struct.unpack_from("<H", r, 0)[0]
        pg, sp = struct.unpack_from("<HH", r, 0x1E)
        pitch = struct.unpack_from("<i", r, 0x28)[0]
        b = bytearray(t["req"])
        struct.pack_into("<H", b, 0, no)
        struct.pack_into("<h", b, 0x12, 0x100 + no)           # own group per request (as the template: one voice each)
        struct.pack_into("<HH", b, 0x1E, pg, sp)
        struct.pack_into("<i", b, 0x28, pitch)
        struct.pack_into("<ii", b, 0x90, 0, -1)
        struct.pack_into("<I", b, 0x98, 0)
        q2.requests.append(bytes(b))
        rows.append(dict(no=no, program=pg, split=sp, pitch=pitch, lp1_kind=r[8], lp1_3d=r[0x15]))
    pd, qd = p2.save(), q2.save()
    assert F.Spac(pd).save() == pd and F.Sreq(qd).save() == qd
    _write(os.path.join(out, name + ".spc"), pd)
    _write(os.path.join(out, name + ".srq"), qd)
    man.setdefault("se_banks", {})[name] = dict(waves=len(waves), looped=loops, requests=rows, package=path)
    return path


def _write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == data:
        return
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)


class Stage:
    """per stage build state, made by lp1_sound_amb.build_segs"""
    def __init__(self, stage, out, man, arc):
        self.stage, self.out, self.man, self.arc = stage, out, man, arc
        self.banks = {}
        self.lines = []

    def se_record(self, seg_record, tpl, z):
        """an LP2 SE zone record for an LP1 SUCCESS 1 zone, or None (bank unknown)"""
        no = z["SUCCESS SE REQUEST SND FILE NO"]
        name = SE_FILES.get(self.stage, {}).get(no)
        if not name:
            return None
        if name not in self.banks:
            self.banks[name] = build_bank(self.stage, self.arc, name, self.out, self.man)
            if self.banks[name]:
                p = self.banks[name]
                self.lines += [T.join(("rSoundPackage", p, p)), T.join(("rSoundRequest", p, p))]
        path = self.banks[name]
        if not path:
            return None
        r = bytearray(seg_record(tpl, z, 1, se=(path, z["SUCCESS SE REQUEST NO"])))
        # zones of one generator count as one (LP2 0x00F51050: the first one entered starts, the last one left stops).
        # LP1's generator 0 = "none"; in LP2 every record has one, and Echo's ambience zones use 0 too, so an LP1
        # generator-0 SE zone shared the ambience's counter and never started (s111's hall EF_HAMUSHI1, LP2m 17:45);
        # generator-0 SE zones get their own number: the next unused one above the stage's own (the generator's counter
        # array is per generator number; small numbers keep it small).
        gen = z.get("SUCCESS GENERATOR NO", 0) or 0
        if not gen:
            if not hasattr(self, "next_gen"):
                from lp1_sound import lp1_seg
                self.next_gen = 1 + max([zz.get("SUCCESS GENERATOR NO", 0) or 0 for zz in lp1_seg(self.stage)] + [0])
            gen = self.next_gen
            self.next_gen += 1
        struct.pack_into("<i", r, 4 * 0xA7, gen)
        self.man.setdefault("se_zones", []).append(dict(bank=name, request=z["SUCCESS SE REQUEST NO"], generator=gen,
                                                        check="%08x" % z["CHECK"]))
        return bytes(r)

    def reverb(self, seg_record, zones, lp1_rev):
        """rv.seg + reverb.rev from the LP1 SUCCESS 8 zones and LP1's REVS file; returns redirect lines"""
        rz = [z for z in zones if z["SUCCESS"] & 8]
        if not rz or lp1_rev is None:
            return []
        import xfs8
        t = templates()
        recs = []
        for z in rz:
            r = bytearray(seg_record(t["rv"], z, 8))
            struct.pack_into("<i", r, 4 * 0xA4, (z.get("SUCCESS REVERB INDEX NO", 0) or 0) + 1)   # SET REVERB
            struct.pack_into("<i", r, 4 * 0xA5, 0)                                                 # REVERBOUT
            recs.append(bytes(r))
        g = F.Seg()
        g.records = recs
        gd = g.save()
        assert F.Seg(gd).save() == gd
        _write(os.path.join(self.out, "rv.seg"), gd)
        j = xfs8.to_json(xfs8.XFS(t["rev"]))
        env = j["root"]["mReverb"]["mpArray"][0]
        params = env["mReverbParam"]
        off = dict(params[1])                         # 1-08's disabled set (Room -10000, output 0)
        arr = []
        e0 = dict(env, Comment="LP1 " + REVERB_ENV0, mUniqueID=0,
                  mReverbParam=[dict(off, EffectNo=k, _inst=0) for k in range(len(params))])
        arr.append(e0)
        for i, p in enumerate(lp1_rev):
            e = dict(env, Comment="LP1 %d %s" % (i, p.get("mComment", "")), mUniqueID=i + 1)
            ps = [dict(off, EffectNo=k) for k in range(len(params))]
            ps[0] = dict(params[0], **i3dl2(p))
            e["mReverbParam"] = ps
            arr.append(e)
        # unique _inst numbers (the writer keeps them as given; the reader numbers objects in order)
        n = [1]

        def renum(o):
            if isinstance(o, dict):
                if "_inst" in o:
                    o["_inst"] = n[0]
                    n[0] += 1
                for v in o.values():
                    renum(v)
            elif isinstance(o, list):
                for v in o:
                    renum(v)
        j["root"]["mReverb"]["mpArray"] = arr
        j["root"]["_inst"] = 0
        n[0] = 1
        renum(j["root"]["mReverb"])
        data = xfs8.from_json(j)
        xfs8.XFS(data)   # reads back
        _write(os.path.join(self.out, "reverb.lprev"), data)   # rPlanetReverb file extension (LP2 asked for .lprev)
        self.man["reverb"] = dict(zones=[dict(index=z.get("SUCCESS REVERB INDEX NO", 0) or 0) for z in rz],
                                  environments=[e["Comment"] for e in arr])
        st = self.stage
        return [T.join(("rSoundSeGenerator", B.join(("Sound", "seg", "reverb", "aArea_1_08_rv")), B.join(("lpc", st, "sound", "rv")))),
                T.join(("rPlanetReverb", B.join(("Sound", "reverb", "aArea_1_08")), B.join(("lpc", st, "sound", "reverb"))))]


def i3dl2(p):
    """LP1 MT reverb preset -> XAudio2 I3DL2 fields (approximation; module note)"""
    g = lambda k, d=0.0: float(p.get("mReverbData." + k, d))
    mb = lambda x: int(max(-10000, min(0, round(2000.0 * math.log10(max(1e-5, x))))))
    out_lv = g("mOutputLevel", 0.3)
    bal = min(0.99, max(0.01, g("mERFRBalance", 0.4)))
    damp = min(0.95, max(0.0, g("mHighDamp", 0.5)))
    room = mb(out_lv)
    return dict(Use=True, OutputLevel=1.0, WetDryMix=100.0, Room=room, RoomHF=mb(1.0 - damp),
                DecayTime=min(20.0, max(0.1, g("mReverbTime", 1.0))), DecayHFRatio=min(2.0, max(0.1, 1.0 - damp)),
                Reflections=int(max(-10000, min(1000, room + mb(bal) - mb(0.5)))),
                ReflectionsDelay=min(0.3, max(0.0, g("mInitialDelayTime", 0.005))),
                Reverb=int(max(-10000, min(2000, room + mb(1.0 - bal) - mb(0.5)))),
                ReverbDelay=min(0.1, max(0.0, g("mReverbDelayTime", 0.0))),
                Diffusion=min(100.0, max(0.0, g("mDiffusion", 8) * 10.0)), Density=min(100.0, max(0.0, g("mDensity", 0.5) * 100.0)))


def lp1_reverb_presets(arc):
    """LP1 soundN\\rev\\REVS_0000 presets (list of dicts) or None"""
    import lp1_xfs, xfs8
    for e in arc.entries:
        if e.type == 0x7A038F4C:     # LP1 rReverb
            d, _ = lp1_xfs.convert(e.data)
            return xfs8.XFS(d).root.get("mpReverbData")
    return None
