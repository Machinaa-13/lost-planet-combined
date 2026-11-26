#!/usr/bin/env python3
r"""Which game sounds play, and when, in a recording: LP1 vs ours (Ear, 2026-11-25).

    python work\tools\sound_id.py refs  --set s223 [--lp1-arc core_eng --lp1-arc s223 ...] [--lp2-arc <path> ...]
                                         [--lp2-spc <file or folder> ...] [--force]
    python work\tools\sound_id.py scan  <recording.wav> --set s223 [--out DIR] [--thr 0.55] [--ber 0.36]
    python work\tools\sound_id.py diff  <lp1 timeline.json> <ours timeline.json> --out DIR [--offset S|auto] [--tol 2.5]
    python work\tools\sound_id.py pair  <lp1.wav> <ours.wav> --set s223 --out DIR    (scan both + diff)

Purpose: find sounds that are missing or extra in ours compared with LP1, even where no cue log caught them (LP2's own
unit sounds, sounds started by code we don't hook, ambience beds, music sections).

refs: decodes every wave of the chosen sound banks from the player's own game files into
work\scratch\sound_id\refs\<set>\ (game content: gitignored, never committed; rebuild any time with this command):
  - LP1 banks: SPAC v3 (FWSE, MT IMA ADPCM) in source-files\LP1\<arc>.arc; default for a stage set sNNN: core_eng +
    sNNN (RV_xxxx radio banks are played an octave down, -1200 cents, like the game does);
  - LP1 music: rSoundSourceMusic (Ogg) in the same archives;
  - LP2-format banks: SPAC v10 (MS-ADPCM) inside any LP2 .arc (--lp2-arc; default adds LP2's player voice
    arcLp2Xml\ArcPLVoice\EP1.arc, a likely "extra" in ours) or loose .spc files (--lp2-spc, e.g. our lpc\voice).
  A sound's id is "<bank>#<wave>" (LP1 and our converted copy of a bank share ids); music ids are the track name.
  Features: log-mel templates (11025 Hz, 48 bands, 23 ms hop; silence trimmed, first 4 s) for every wave, and
  Chromaprint raw fingerprints (tools\chromaprint\...\fpcalc.exe) for waves and tracks of 6 s or more.

scan: the recording's log-mel spectrogram and Chromaprint fingerprint, then sliding-window matching:
  - mel: masked normalised cross-correlation of each template against every position (FFT): only the template's
    active cells (within 30 dB of its loudest) count, since other sounds in the mix fill the rest;
    a hit = local maximum >= --thr (0.45; +0.15 for templates under 0.25 s) AND a robust z-score >= --z (4) against
    that template's own scores over the recording (drops templates that look like any onset); then one sound per
    onset (hits within 0.15 s of a clearly better one are dropped); identical waves in several banks are one ref
    with aliases; tracks with a fingerprint use Chromaprint only;
  - chromaprint: each 6 s chunk of a long sound (3 s hop) slid over the recording's fingerprint; a hit = bit error
    rate <= --ber (0.36; unrelated audio sits near 0.5). Gives which part of a music track plays when.
  Hits of one id closer than its length + 1 s are merged into one event (t, t_end, count, best score).
  Writes timeline.json and timeline.txt (one line per event, sorted by time).
diff: offset (auto = median time difference of ids heard exactly once on both sides), then per id: events matched
  within --tol s, missing in ours (LP1 only), extra in ours, and count differences; diff.txt / diff.json.
Accuracy (calibrated 2026-11-25 by injecting known waves into an s223 recording, work\scratch\ear\calib\):
  voice lines z 12-22 (always found, never confused); music by Chromaprint (BER 0.03-0.1 vs 0.5 unrelated); tonal or
  distinctive SE (UI, clicks, metal, servo) z 5-8, found; broadband noise SE (debris MT_CONC, footsteps, impacts) z < 3:
  they match each other and any noise burst, so they are mostly NOT reported (or reported as a sibling wave of the same
  family). Events carry "z": >= 8 sure, 4-8 likely. Treat a single SE "missing" as a lead to check, not a verdict.
Runs under tools\venv-compare (re-executes itself there with -I).
"""
import glob
import json
import os
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
VENV_PY = os.path.join(ROOT, "tools", "venv-compare", "Scripts", "python.exe")
FPCALC = os.path.join(ROOT, "tools", "chromaprint", "chromaprint-fpcalc-1.6.2-windows-x86_64", "fpcalc.exe")
SCRATCH = os.path.join(ROOT, "work", "scratch", "sound_id")
SRC1 = os.path.join(ROOT, "source-files", "LP1")
GAME2 = os.path.join(ROOT, "game", "LP2", "nativePC")
STOP = os.path.join(ROOT, "work", "STOP")
NO_WINDOW = 0x08000000
if os.path.normcase(sys.executable) != os.path.normcase(VENV_PY) and os.path.exists(VENV_PY):
    sys.exit(subprocess.run([VENV_PY, "-I", os.path.abspath(__file__)] + sys.argv[1:]).returncode)
sys.path.insert(0, os.path.join(HERE, "..", "lp1-port"))

import numpy as np          # noqa: E402
import soundfile as sf      # noqa: E402

SR = 11025                  # feature rate (= Chromaprint's)
N_FFT, HOP, N_MELS = 1024, 256, 48
FPS = SR / float(HOP)       # mel frames per second
CP_ITEM = 1365.0 / SR       # seconds per Chromaprint item (frame 4096, hop 4096/3)
TEMPLATE_S = 4.0
ACTIVE_DB = 30.0            # template cells within this of its loudest cell are matched; the rest is ignored
CHUNK_S, CHUNK_HOP_S = 6.0, 3.0
LP1_MUSIC = 0x3821B94D      # rSoundSourceMusic (LP1 MT19937 id; lp1_sound.py)


# ------------------------------------------------------------------ decoding
def _resample(y, sr):
    if sr == SR:
        return y.astype(np.float32)
    from scipy.signal import resample_poly
    from math import gcd
    g = gcd(int(sr), SR)
    return resample_poly(y, SR // g, int(sr) // g).astype(np.float32)


def lp1_spac_waves(d):
    """LP1 SPAC v3: [(index, pcm float32, rate)]"""
    import lp1_sound_fmt as F
    m, ver, nw, npg, nsp, opg, osp, opool = struct.unpack_from("<4s7I", d)
    o, pool, out = 0x20, opool, []
    for i in range(nw):
        if struct.unpack_from("<i", d, o)[0] == -1:
            o += 4
            continue
        inf = F.fwse_info(d[o:o + 0x28])
        n = inf["size"] - inf["header"]
        pcm = np.asarray(F.fwse_decode(d[pool:pool + n], inf["samples"]), np.float32) / 32768.0
        out.append((i, pcm, inf["rate"]))
        pool += n
        o += inf["header"]
    return out


def lp2_spac_waves(d):
    """LP2 SPAC v10 (MS-ADPCM mono): [(index, pcm, rate)]"""
    import lp1_sound_fmt as F
    sp, out = F.Spac(d), []
    for i, (h, data) in enumerate(sp.waves):
        if h is None or not data:
            continue
        j = h.index(b"fmt ")
        tag, ch, rate = struct.unpack_from("<HHI", h, j + 8)
        if tag != 2 or ch != 1:
            continue
        spb = struct.unpack_from("<H", h, j + 8 + 18)[0] if struct.unpack_from("<I", h, j + 4)[0] >= 20 else 128
        pcm = np.asarray(F.msadpcm_decode(data, spb), np.float32) / 32768.0
        out.append((i, pcm, rate))
    return out


def bank_name(path):
    return os.path.splitext(path.replace("/", "\\").split("\\")[-1])[0]


# ------------------------------------------------------------------ features
_melfb = None


def logmel(y):
    """(N_MELS, frames) log-mel in dB, floored 80 dB under the clip's own peak (and at -100 dB absolute)"""
    global _melfb
    import librosa
    if _melfb is None:
        _melfb = librosa.filters.mel(sr=SR, n_fft=N_FFT, n_mels=N_MELS, fmin=60, fmax=5000)
    if len(y) < N_FFT:
        y = np.pad(y, (0, N_FFT - len(y)))
    S = np.abs(librosa.stft(y, n_fft=N_FFT, hop_length=HOP, center=True)) ** 2
    M = 10 * np.log10(_melfb @ S + 1e-10)
    return np.maximum(M, max(M.max() - 80.0, -100.0)).astype(np.float32)


def trim_template(M):
    """active part: frames within 40 dB of the loudest frame, at most TEMPLATE_S"""
    e = M.max(axis=0)
    act = np.where(e > e.max() - 40.0)[0]
    if not len(act):
        return None
    a, b = act[0], act[-1] + 1
    b = min(b, a + int(TEMPLATE_S * FPS))
    return M[:, a:b], a / FPS


def fpcalc_raw(wav):
    r = subprocess.run([FPCALC, "-raw", "-json", "-length", "0", wav], capture_output=True, text=True,
                       creationflags=NO_WINDOW)
    try:
        return np.asarray(json.loads(r.stdout)["fingerprint"], dtype=np.uint32)
    except Exception:
        return np.zeros(0, np.uint32)


# ------------------------------------------------------------------ refs
def default_sources(name):
    lp1, lp2 = [], []
    if name.lower().startswith("s") and name[1:].isdigit():
        lp1 = ["core_eng", name.lower()]
        ep1 = os.path.join(GAME2, "arcLp2Xml", "ArcPLVoice", "EP1.arc")
        if os.path.exists(ep1):
            lp2 = [ep1]
    return lp1, lp2


def build_refs(name, lp1_arcs, lp2_arcs, lp2_spc, force=False):
    import mtlib
    out = os.path.join(SCRATCH, "refs", name)
    wavdir = os.path.join(out, "wav")
    os.makedirs(wavdir, exist_ok=True)
    idx_path = os.path.join(out, "refs.json")
    if os.path.exists(idx_path) and not force:
        print("refs exist: %s (--force rebuilds)" % idx_path)
        return idx_path
    items = []   # (id, kind, source, pcm@SR)

    def add(rid, kind, source, pcm, rate):
        y = _resample(pcm, rate)
        if len(y) < 0.05 * SR or float(np.abs(y).max()) < 1e-4:
            return
        items.append((rid, kind, source, y))

    for a in lp1_arcs:
        p = a if os.path.isabs(a) else os.path.join(SRC1, a + ".arc")
        arc = mtlib.Arc(p)
        for e in arc.entries:
            if e.data[:4] == b"SPAC":
                b = bank_name(e.name)
                rv = b.upper().startswith("RV_")
                for i, pcm, rate in lp1_spac_waves(e.data):
                    add("%s#%d" % (b, i), "voice" if rv else "se", "LP1 " + os.path.basename(p), pcm,
                        rate / 2.0 if rv else rate)   # radio: -1200 cents (lp1_voice.py)
            elif e.type == LP1_MUSIC and e.data[:4] == b"OggS":
                tmp = os.path.join(out, "_tmp.ogg")
                open(tmp, "wb").write(e.data)
                y, r = sf.read(tmp, dtype="float32", always_2d=True)
                add(bank_name(e.name), "music", "LP1 " + os.path.basename(p), y.mean(axis=1), r)
        print("LP1 %s: %d refs so far" % (os.path.basename(p), len(items)))
        if os.path.exists(STOP):
            sys.exit("work\\STOP")
    for p in lp2_arcs:
        for e in mtlib.Arc(p).entries:
            if e.data[:4] == b"SPAC":
                b = bank_name(e.name)
                for i, pcm, rate in lp2_spac_waves(e.data):
                    add("%s#%d" % (b, i), "se", "LP2 " + os.path.basename(p), pcm, rate)
        print("LP2 %s: %d refs so far" % (os.path.basename(p), len(items)))
    for p in lp2_spc:
        files = sorted(glob.glob(os.path.join(p, "**", "*.spc"), recursive=True)) if os.path.isdir(p) else [p]
        for f in files:
            d = open(f, "rb").read()
            if d[:4] != b"SPAC":
                continue
            b = bank_name(f)
            for i, pcm, rate in lp2_spac_waves(d):
                add("%s#%d" % (b, i), "voice" if b.upper().startswith("RV_") else "se", "spc " + f, pcm, rate)
    # features
    import hashlib
    seen, refs, mel, by_hash = set(), [], {}, {}
    for rid, kind, source, y in items:
        if rid in seen:      # first source wins (LP1 before LP2 copies of the same bank)
            continue
        seen.add(rid)
        hsh = hashlib.md5((y * 32767).astype(np.int16).tobytes()).hexdigest()
        if hsh in by_hash:   # the same wave in another bank (radio clicks in every RV bank, stereo halves): alias
            by_hash[hsh].setdefault("aliases", []).append(rid)
            continue
        M = logmel(y)
        t = trim_template(M)
        if t is None:
            continue
        T, t0 = t
        safe = rid.replace("#", "_").replace("\\", "_")
        wav = os.path.join(wavdir, safe + ".wav")
        sf.write(wav, y, SR, subtype="PCM_16")
        r = {"id": rid, "kind": kind, "source": source, "seconds": round(len(y) / SR, 3),
             "template_s": round(T.shape[1] / FPS, 3), "template_t0": round(t0, 3), "wav": os.path.relpath(wav, out)}
        if len(y) >= CHUNK_S * SR:
            fp = fpcalc_raw(wav)
            if len(fp):
                np.save(os.path.join(wavdir, safe + ".fp.npy"), fp)
                r["fp"] = os.path.relpath(os.path.join(wavdir, safe + ".fp.npy"), out)
        mel[safe] = T
        r["key"] = safe
        by_hash[hsh] = r
        refs.append(r)
    np.savez_compressed(os.path.join(out, "mel.npz"), **mel)
    json.dump({"set": name, "built": time.strftime("%Y-%m-%d %H:%M"), "lp1_arcs": lp1_arcs, "lp2_arcs": lp2_arcs,
               "lp2_spc": lp2_spc, "sr": SR, "hop": HOP, "n_mels": N_MELS, "refs": refs}, open(idx_path, "w"), indent=1)
    print("%d refs (%d with Chromaprint) -> %s" % (len(refs), sum(1 for r in refs if "fp" in r), idx_path))
    return idx_path


# ------------------------------------------------------------------ scan
def _peaks(x, thr, dist):
    from scipy.signal import find_peaks
    p, _ = find_peaks(x, height=thr, distance=max(1, int(dist)))
    return p


def scan(rec, name, out_dir, thr=0.45, ber_thr=0.36, zmin=4.0):
    refdir = os.path.join(SCRATCH, "refs", name)
    idx = json.load(open(os.path.join(refdir, "refs.json")))
    mel = np.load(os.path.join(refdir, "mel.npz"))
    os.makedirs(out_dir, exist_ok=True)
    x, r = sf.read(rec, dtype="float32", always_2d=True)
    y = _resample(x.mean(axis=1), r)
    R = logmel(y)                               # (B, N)
    B, N = R.shape
    L = 1
    while L < N + int(TEMPLATE_S * FPS) + 2:
        L *= 2
    FR = np.fft.rfft(R, n=L, axis=1)
    FR2 = np.fft.rfft(R.astype(np.float64) ** 2, n=L, axis=1)
    hits = []
    t0 = time.time()
    for k, ref in enumerate(idx["refs"]):
        if ref["kind"] == "music" and "fp" in ref:
            continue          # tracks: Chromaprint only (LP1's tracks share material; mel mixes them up)
        T = mel[ref["key"]]
        m = T.shape[1]
        if m < 3 or m >= N:
            continue
        # masked NCC: only the template's active cells (within ACTIVE_DB of its loudest cell) count, so music or
        # ambience filling the bands where the sound is silent doesn't hide it (a mix only ADDS energy)
        Mk = (T > T.max() - ACTIVE_DB).astype(np.float64)
        n = float(Mk.sum())
        if n < 8:
            continue
        Tz = (T - (T * Mk).sum() / n) * Mk
        nt = float(np.sqrt((Tz * Tz).sum()))
        if nt < 1e-3:
            continue
        Tz /= nt

        def corr(F, K):      # sum_b sum_j X[b, t+j] * K[b, j] for every t (X given by its FFT F)
            return np.fft.irfft((F * np.fft.rfft(K[:, ::-1], n=L, axis=1)).sum(axis=0), n=L)[m - 1:N]
        num = corr(FR, Tz)
        s1, s2 = corr(FR, Mk), corr(FR2, Mk)
        var = np.maximum(s2 - s1 * s1 / n, 1e-6)
        ncc = num / np.sqrt(var)
        th = thr if m / FPS >= 0.25 else max(thr, thr + 0.15)
        med = float(np.median(ncc))
        mad = float(np.median(np.abs(ncc - med))) * 1.4826 + 1e-6
        for p in _peaks(ncc, th, m * 0.5):
            z = (float(ncc[p]) - med) / mad
            if z < zmin:      # this template scores high everywhere (any onset looks like it): not specific
                continue
            hits.append({"id": ref["id"], "kind": ref["kind"], "t": round((p / FPS) - ref["template_t0"], 3),
                         "len": ref["seconds"], "score": round(float(ncc[p]), 3), "z": round(z, 1), "method": "mel",
                         "aliases": ref.get("aliases", [])})
        if k % 200 == 0 and os.path.exists(STOP):
            sys.exit("work\\STOP")
    t_mel = time.time() - t0
    # chromaprint
    tmpwav = os.path.join(out_dir, "_rec11k.wav")
    sf.write(tmpwav, y, SR, subtype="PCM_16")
    RF = fpcalc_raw(tmpwav)
    os.remove(tmpwav)
    pop = np.array([bin(i).count("1") for i in range(256)], np.uint8)

    def popcount(v):
        v = v.astype(np.uint32)
        return (pop[v & 255].astype(np.int32) + pop[(v >> 8) & 255] + pop[(v >> 16) & 255] + pop[v >> 24])

    nchunk = int(CHUNK_S / CP_ITEM)
    if len(RF) >= nchunk:
        RW = np.lib.stride_tricks.sliding_window_view(RF, nchunk)   # (offsets, nchunk)
    for ref in idx["refs"]:
        if "fp" not in ref or len(RF) < nchunk:
            continue
        F = np.load(os.path.join(refdir, ref["fp"]))
        for c0 in range(0, max(1, len(F) - nchunk + 1), int(CHUNK_HOP_S / CP_ITEM)):
            ch = F[c0:c0 + nchunk]
            if len(ch) < nchunk:
                break
            # bit error rate at every offset of the recording
            ber = popcount(RW ^ ch[None, :]).sum(axis=1) / (32.0 * nchunk)
            for p in _peaks(-ber, -ber_thr, nchunk):
                hits.append({"id": ref["id"], "kind": ref["kind"], "t": round(p * CP_ITEM - c0 * CP_ITEM, 3),
                             "at_ref_s": round(c0 * CP_ITEM, 1), "t_hit": round(p * CP_ITEM, 3),
                             "len": ref["seconds"], "score": round(1.0 - float(ber[p]), 3), "method": "chromaprint"})
    # one sound per onset: mel hits starting within 0.15 s of a better one are dropped unless within 0.03 of its score
    mh = sorted([h for h in hits if h["method"] == "mel"], key=lambda h: -h["score"])
    kept = []
    for h in mh:
        if any(abs(k["t"] - h["t"]) < 0.15 and k["score"] - h["score"] > 0.03 for k in kept):
            continue
        kept.append(h)
    hits = kept + [h for h in hits if h["method"] != "mel"]
    # merge hits into events: same id, hit times (t_hit or t) within len + 1 s
    hits.sort(key=lambda h: (h["id"], h.get("t_hit", h["t"])))
    events = []
    for h in hits:
        th = h.get("t_hit", h["t"])
        e = events[-1] if events and events[-1]["id"] == h["id"] else None
        span = min(h["len"], TEMPLATE_S if h["method"] == "mel" else CHUNK_S) + 1.0
        if e is not None and th - e["_last"] <= span:
            e["_last"] = th
            e["t_end"] = round(max(e["t_end"], th + span - 1.0), 3)
            e["count"] += 1
            e["score"] = max(e["score"], h["score"])
            if "z" in h:
                e["z"] = max(e.get("z", 0), h["z"])
            e["methods"] = sorted(set(e["methods"]) | {h["method"]})
            if "at_ref_s" in h:
                e.setdefault("ref_pos", []).append([h["t_hit"], h["at_ref_s"]])
            continue
        ev = {"id": h["id"], "kind": h["kind"], "t": round(max(0.0, h["t"] if h["method"] == "mel" else th), 3),
              "t_end": round(th + span - 1.0, 3), "count": 1, "score": h["score"], "methods": [h["method"]],
              "_last": th, "aliases": h.get("aliases", [])}
        if "z" in h:
            ev["z"] = h["z"]
        if "at_ref_s" in h:
            ev["ref_pos"] = [[h["t_hit"], h["at_ref_s"]]]
        events.append(ev)
    for e in events:
        e.pop("_last", None)
    events.sort(key=lambda e: e["t"])
    res = {"recording": os.path.abspath(rec), "set": name, "seconds": round(len(y) / SR, 2), "thr": thr,
           "ber": ber_thr, "refs": len(idx["refs"]), "hits": len(hits), "events": events,
           "mel_seconds": round(t_mel, 1)}
    json.dump(res, open(os.path.join(out_dir, "timeline.json"), "w"), indent=1)
    lines = ["sound_id timeline: %s (set %s, %d refs, %.1f s)" % (rec, name, len(idx["refs"]), res["seconds"]),
             "   t      t_end  kind   id                      count score  method  (music: recording s -> track s)"]
    for e in events:
        rp = ""
        if e.get("ref_pos"):
            rp = "  " + " ".join("%.0f->%.0f" % (a, b) for a, b in e["ref_pos"][:6])
        lines.append("%7.2f %7.2f  %-5s  %-24s %4d  %.2f  %s%s" % (e["t"], e["t_end"], e["kind"], e["id"], e["count"],
                                                                 e["score"], "+".join(e["methods"]), rp))
    open(os.path.join(out_dir, "timeline.txt"), "w").write("\n".join(lines) + "\n")
    print("\n".join(lines[:60]))
    print("... %d events -> %s" % (len(events), os.path.join(out_dir, "timeline.txt")))
    return res


# ------------------------------------------------------------------ diff
def diff(a_path, b_path, out_dir, offset="auto", tol=2.5):
    A, Bt = json.load(open(a_path)), json.load(open(b_path))
    ea, eb = A["events"], Bt["events"]
    ida, idb = {}, {}
    for e in ea:
        ida.setdefault(e["id"], []).append(e)
    for e in eb:
        idb.setdefault(e["id"], []).append(e)
    if offset in (None, "auto"):
        d = [idb[k][0]["t"] - ida[k][0]["t"] for k in ida if k in idb and len(ida[k]) == 1 and len(idb[k]) == 1]
        dt = float(np.median(d)) if d else 0.0
        how = "median of %d ids heard once on both sides" % len(d)
    else:
        dt, how = float(offset), "given"
    rows, missing, extra = [], [], []
    for k in sorted(set(ida) | set(idb)):
        la, lb = ida.get(k, []), [dict(e, t_lp1=round(e["t"] - dt, 3)) for e in idb.get(k, [])]
        used = set()
        for e in la:
            best = None
            for j, f in enumerate(lb):
                if j in used or abs(f["t_lp1"] - e["t"]) > tol:
                    continue
                if best is None or abs(f["t_lp1"] - e["t"]) < abs(lb[best]["t_lp1"] - e["t"]):
                    best = j
            if best is None:
                missing.append({"id": k, "kind": e["kind"], "t_lp1": e["t"], "score": e["score"], "count": e["count"]})
            else:
                used.add(best)
                rows.append({"id": k, "kind": e["kind"], "t_lp1": e["t"], "dt": round(lb[best]["t_lp1"] - e["t"], 2)})
        for j, f in enumerate(lb):
            if j not in used:
                extra.append({"id": k, "kind": f["kind"], "t_ours": f["t"], "t_lp1": f["t_lp1"], "score": f["score"],
                              "count": f["count"]})
    only_a = sorted(k for k in ida if k not in idb)
    only_b = sorted(k for k in idb if k not in ida)
    res = {"lp1": a_path, "ours": b_path, "offset_s": round(dt, 3), "offset_how": how, "tol_s": tol,
           "matched": rows, "missing_in_ours": missing, "extra_in_ours": extra,
           "ids_only_lp1": only_a, "ids_only_ours": only_b,
           "counts": {k: [len(ida.get(k, [])), len(idb.get(k, []))] for k in sorted(set(ida) | set(idb))}}
    os.makedirs(out_dir, exist_ok=True)
    json.dump(res, open(os.path.join(out_dir, "diff.json"), "w"), indent=1)
    L = ["sound_id diff: LP1 %s vs ours %s" % (a_path, b_path),
         "offset ours = LP1 %+.2f s (%s), tolerance %.1f s" % (dt, how, tol),
         "events: LP1 %d, ours %d, matched %d, missing in ours %d, extra in ours %d" % (
             len(ea), len(eb), len(rows), len(missing), len(extra)), "",
         "sounds heard only in LP1 (never in ours): %d" % len(only_a)]
    L += ["  %-24s %-5s x%d first at LP1 %.1f s (score %.2f)" % (k, ida[k][0]["kind"], len(ida[k]), ida[k][0]["t"],
                                                                ida[k][0]["score"]) for k in only_a]
    L += ["", "sounds heard only in ours (never in LP1): %d" % len(only_b)]
    L += ["  %-24s %-5s x%d first at ours %.1f s (score %.2f)" % (k, idb[k][0]["kind"], len(idb[k]), idb[k][0]["t"],
                                                                 idb[k][0]["score"]) for k in only_b]
    L += ["", "per event, LP1 time line: missing in ours (sound known on both sides, this occurrence not found)"]
    L += ["  %7.1f  %-24s %s" % (m["t_lp1"], m["id"], m["kind"]) for m in missing if m["id"] not in only_a]
    L += ["", "extra in ours (LP1 time line)"]
    L += ["  %7.1f  %-24s %s" % (m["t_lp1"], m["id"], m["kind"]) for m in extra if m["id"] not in only_b]
    L += ["", "matched (LP1 time, dt s)"]
    L += ["  %7.1f  %+5.2f  %-24s %s" % (m["t_lp1"], m["dt"], m["id"], m["kind"]) for m in sorted(rows, key=lambda r: r["t_lp1"])]
    open(os.path.join(out_dir, "diff.txt"), "w").write("\n".join(L) + "\n")
    print("\n".join(L[:80]))
    return res


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["refs", "scan", "diff", "pair"])
    ap.add_argument("files", nargs="*")
    ap.add_argument("--set", default="s223")
    ap.add_argument("--lp1-arc", action="append", default=None)
    ap.add_argument("--lp2-arc", action="append", default=None)
    ap.add_argument("--lp2-spc", action="append", default=[])
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--thr", type=float, default=0.45)
    ap.add_argument("--z", type=float, default=4.0, help="min robust z-score of a mel hit against the template's own "
                    "scores over the whole recording")
    ap.add_argument("--ber", type=float, default=0.36)
    ap.add_argument("--offset", default="auto")
    ap.add_argument("--tol", type=float, default=2.5)
    a = ap.parse_args(argv)
    if a.cmd == "refs":
        d1, d2 = default_sources(a.set)
        build_refs(a.set, a.lp1_arc if a.lp1_arc is not None else d1, a.lp2_arc if a.lp2_arc is not None else d2,
                   a.lp2_spc, a.force)
        return 0
    off = a.offset if a.offset == "auto" else float(a.offset)
    if a.cmd == "scan":
        scan(a.files[0], a.set, a.out or os.path.splitext(a.files[0])[0] + "_soundid", a.thr, a.ber, a.z)
        return 0
    if a.cmd == "diff":
        diff(a.files[0], a.files[1], a.out or os.path.dirname(os.path.abspath(a.files[1])), off, a.tol)
        return 0
    if a.cmd == "pair":
        out = a.out or os.path.join(SCRATCH, "pair")
        scan(a.files[0], a.set, os.path.join(out, "lp1"), a.thr, a.ber, a.z)
        scan(a.files[1], a.set, os.path.join(out, "ours"), a.thr, a.ber, a.z)
        diff(os.path.join(out, "lp1", "timeline.json"), os.path.join(out, "ours", "timeline.json"), out, off, a.tol)
        return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
