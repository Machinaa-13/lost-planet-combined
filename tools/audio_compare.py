#!/usr/bin/env python3
"""Record an LP1 copy and an LP2 copy by PID, align them, list cue onsets and timing differences (Rig, 2026-11-24).

    python work\\tools\\audio_compare.py record --pid N --seconds S --out x.wav [--level 0.0001] [--lp2 LP2x]
    python work\\tools\\audio_compare.py both --lp1 LP1x --lp2 LP2x --seconds S --out DIR [--level 0.0001]
                                             [--lp1-pid N] [--lp2-pid N]
    python work\\tools\\audio_compare.py compare <lp1.wav> <ours.wav> --out DIR [--tol 0.08] [--skip S]
    python work\\tools\\audio_compare.py loudness <lp1.wav> [<ours.wav>] [--out DIR] [--offset S|auto] [--window 10]
                                                 [--skip S] [--len S]

record / both: tools\\audiorec\\bin\\audiorec.exe (Windows process loopback; GUI program, started hidden) records only
that process tree. Copies run in the background, so Chris must not hear them: the recorder turns the copy's own
mixer session down to --level (default 0.0001 = -80 dB) while it records and puts it back afterwards. Process loopback
records AFTER the mixer's per-app volume (measured: mute -> silence, 0.0001 -> the same audio 80 dB down, full 32-bit
float resolution), so the WAV is scaled back up by 1/level. An LP2 copy needs [Dev] AudioInBackground=1 (restart) to
make sound at all in the background; with --lp2 the script also raises [Audio] MasterVolume from 0 to 100 through the
door only AFTER the recorder says its session is turned down, and puts it back when done (keep copies at
MasterVolume=0 between recordings). An LP1 copy needs lp1door.start(audio=True) (guard: DirectSound global focus +
its own session at -80 dB from the first sound).

compare: mono mixdown, offset of ours against LP1 with BBC audio-offset-finder (MFCC cross-correlation; score > 10
reliable, < 5 check by hand), then librosa onsets on both, matched within --tol after the offset: report.txt /
report.json (offset, score, matched cues with dt, cues only in LP1 = missing in ours, cues only in ours = extra,
loudness per second) and envelope.png. Needs the venv: tools\\venv-compare\\Scripts\\python.exe (used automatically).

loudness (Ear 2026-11-25; compare and both add it too): EBU R128 / ITU-R BS.1770-4 with pyloudnorm (K-weighting, gated
integrated loudness in LUFS), short-term loudness (3 s window, every 1 s, ungated, LUFS), loudness range (LRA, 10th to
95th percentile of the gated short-term values), true peak (4x oversampled, dBTP) and sample peak (dBFS): for each whole
recording and per --window seconds (default 10), LP1 vs ours on LP1's time line. --offset auto (default with two files)
takes audio-offset-finder's offset (ours' events come that much later in its file); a number sets it by hand.
Writes loudness.json / loudness.txt into --out (default next to ours.wav). LUFS differences are mix differences:
for "how loud is THIS music track", fit the Ogg with audio_gain.py.
"""
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
REC = os.path.join(ROOT, "tools", "audiorec", "bin", "audiorec.exe")
VENV_PY = os.path.join(ROOT, "tools", "venv-compare", "Scripts", "python.exe")
DOOR = os.path.join(HERE, "..", "door", "door.py")
NO_WINDOW = 0x08000000


def _venv():
    """re-run under the compare venv (numpy / librosa / audio-offset-finder), isolated (-I)"""
    if os.path.normcase(sys.executable) != os.path.normcase(VENV_PY):
        r = subprocess.run([VENV_PY, "-I", os.path.abspath(__file__)] + sys.argv[1:])
        sys.exit(r.returncode)


def door(instance, *a):
    r = subprocess.run([sys.executable if os.path.exists(sys.executable) else "python", DOOR, "--instance", instance,
                        "--agent", os.environ.get("LPC_AGENT", "rig")] + list(a),
                       capture_output=True, text=True, creationflags=NO_WINDOW)
    try:
        return json.loads(r.stdout)
    except ValueError:
        return {"ok": False, "error": r.stdout + r.stderr}


def lp2_pid(instance):
    return int(door(instance, "status")["pid"])


def lp1_pid(instance):
    sys.path.insert(0, os.path.join(HERE, "..", "lp1ref"))
    import lp1door  # noqa
    lp1door.set_instance(instance)
    pids = lp1door.lp1_pids()
    if not pids:
        raise RuntimeError("LP1 %s is not running" % instance)
    return int(pids[0])


class Recording:
    """audiorec in the background; ready() once the copy's session is turned down"""

    def __init__(self, pid, seconds, out, level=0.0001, hold=0):
        """hold > 0 (Ear 2026-11-25): the recorder runs up to seconds + hold and ends on stop(), so the copy's
        session stays at -80 dB until the caller has put its MasterVolume back (see mute_then_stop)"""
        self.out, self.level, self.seconds = out, level, seconds
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        self.stopfile = os.path.abspath(out) + ".stop"
        if os.path.exists(self.stopfile):
            os.remove(self.stopfile)
        self.p = subprocess.Popen([REC, str(pid), str(seconds + hold), out, "--session-volume", str(level)] +
                                  (["--stop", self.stopfile] if hold else []),
                                  stdout=subprocess.PIPE, creationflags=NO_WINDOW)
        line = self.p.stdout.readline().decode().strip()
        self.first = json.loads(line) if line else {"ready": False}
        if not self.first.get("ready") or self.first.get("sessions", 0) < 1:
            self.p.kill()
            raise RuntimeError("recorder not ready (no audio session of pid %s turned down?): %s" % (pid, line))

    def stop(self):
        open(self.stopfile, "w").write("stop")

    def finish(self):
        line = self.p.communicate(timeout=3700)[0].decode().strip().splitlines()[-1]
        if os.path.exists(self.stopfile):
            os.remove(self.stopfile)
        res = json.loads(line)
        if self.level and self.level < 1:   # back to full scale
            import soundfile as sf
            x, sr = sf.read(self.out, dtype="float32")
            sf.write(self.out, x / self.level, sr, subtype="FLOAT")
            res["rescaled_by"] = round(1 / self.level, 3)
            res["peak_rescaled"] = round(res.get("peak", 0) / self.level, 5)
        return res


def mute_then_stop(instance, rec, tries=30):
    """Ear 2026-11-25: put the copy's MasterVolume back to 0 WHILE the recorder still holds its session at -80 dB,
    and only then stop the recorder. A hung game thread refuses door writes ("didn't reach the safe point"): retry
    for ~60 s; if it still isn't muted, keep the session held (the recorder runs on to its hold limit) and say so.
    (s223 tour 2026-11-25: the copy hung, the write failed, ~40 s of its looping audio came back after the stop.)"""
    for _ in range(tries):
        door(instance, "write", "ini:Audio.MasterVolume", "0")
        if str(door(instance, "read", "ini:Audio.MasterVolume").get("value")) in ("0", "0.0"):
            rec.stop()
            return True
        time.sleep(2)
    sys.stderr.write("WARNING: %s is NOT muted (door writes refused: hung?). The recorder keeps its session at -80 dB "
                     "until its hold time ends: stop the copy (your pid) before that." % instance + chr(10))
    return False


def record_lp2(instance, seconds, out, level):
    pid = lp2_pid(instance)
    mv = door(instance, "read", "ini:Audio.MasterVolume").get("value")
    rec = Recording(pid, seconds, out, level, hold=600)
    raised = False
    if str(mv) in ("0", "0.0"):
        door(instance, "write", "ini:Audio.MasterVolume", "100")
        raised = True
    try:
        return rec, raised
    except Exception:
        if raised:
            door(instance, "write", "ini:Audio.MasterVolume", "0")
        raise


def compare(a_path, b_path, out_dir, tol=0.08, skip=0.0):
    import numpy as np
    import soundfile as sf
    import librosa
    from audio_offset_finder.audio_offset_finder import find_offset_between_buffers
    os.makedirs(out_dir, exist_ok=True)
    sr = 22050

    def load(p):
        x, r = sf.read(p, dtype="float32", always_2d=True)
        y = x.mean(axis=1)
        if r != sr:
            y = librosa.resample(y, orig_sr=r, target_sr=sr)
        return y[int(skip * sr):]

    a, b = load(a_path), load(b_path)
    y8a, y8b = librosa.resample(a, orig_sr=sr, target_sr=8000), librosa.resample(b, orig_sr=sr, target_sr=8000)
    off = find_offset_between_buffers(y8a, y8b, 8000)
    dt = float(off["time_offset"])      # > 0: ours (b) starts after LP1 (a): b's events come dt earlier in its file
    score = float(off["standard_score"])

    def onsets(y):
        env = librosa.onset.onset_strength(y=y, sr=sr)
        t = librosa.onset.onset_detect(onset_envelope=env, sr=sr, units="time", backtrack=False)
        rms = librosa.feature.rms(y=y)[0]
        times = librosa.frames_to_time(np.arange(len(rms)), sr=sr)
        out = []
        for x in t:
            i = min(len(rms) - 1, int(np.searchsorted(times, x)))
            lv = float(20 * np.log10(max(rms[i:i + 8].max() if i < len(rms) else 1e-9, 1e-9)))
            out.append((float(x), lv))
        return out

    oa, ob = onsets(a), [(t + dt, lv) for t, lv in onsets(b)]   # ours moved onto LP1's time line
    used, matched, missing = set(), [], []
    for t, lv in oa:
        best = None
        for j, (u, lv2) in enumerate(ob):
            if j in used or abs(u - t) > tol:
                continue
            if best is None or abs(u - t) < abs(ob[best][0] - t):
                best = j
        if best is None:
            missing.append({"t": round(t, 3), "db": round(lv, 1)})
        else:
            used.add(best)
            matched.append({"t": round(t, 3), "dt_ms": round((ob[best][0] - t) * 1000, 1), "db_lp1": round(lv, 1),
                            "db_ours": round(ob[best][1], 1), "ddb": round(ob[best][1] - lv, 1)})
    extra = [{"t": round(u, 3), "db": round(lv, 1)} for j, (u, lv) in enumerate(ob) if j not in used]

    def per_second(y, shift=0.0):
        n = int(len(y) / sr)
        return [float(20 * np.log10(np.sqrt(np.mean(y[k * sr:(k + 1) * sr] ** 2)) + 1e-9)) for k in range(n)]

    la, lb = per_second(a), per_second(b)
    k0 = int(round(dt))
    loud = []
    for k in range(len(la)):
        kb = k - k0
        if 0 <= kb < len(lb):
            loud.append({"s": k, "lp1_db": round(la[k], 1), "ours_db": round(lb[kb], 1), "d": round(lb[kb] - la[k], 1)})
    res = {"lp1": os.path.abspath(a_path), "ours": os.path.abspath(b_path), "offset_s": round(dt, 3),
           "offset_score": round(score, 2), "offset_reliable": score > 10, "tolerance_s": tol, "skip_s": skip,
           "onsets_lp1": len(oa), "onsets_ours": len(ob), "matched": len(matched),
           "median_dt_ms": round(float(np.median([m["dt_ms"] for m in matched])), 1) if matched else None,
           "matched_cues": matched, "only_lp1": missing, "only_ours": extra, "loudness_per_s": loud,
           "length_s": [round(len(a) / sr, 2), round(len(b) / sr, 2)]}
    try:   # Ear 2026-11-25: EBU R128 loudness on the same offset (loudness.txt / .json next to report.txt)
        lr = loudness(a_path, b_path, out_dir, offset=dt, skip=skip)
        res["loudness"] = {k: lr.get(k) for k in ("offset_s", "common_s", "common", "windows")}
        for side in ("lp1", "ours"):
            res["loudness"]["common"][side].pop("short_term_lufs", None)
    except Exception as e:
        res["loudness_error"] = str(e)
    json.dump(res, open(os.path.join(out_dir, "report.json"), "w"), indent=1)
    lines = ["audio compare: LP1 %s vs ours %s" % (a_path, b_path),
             "offset: ours is %+.3f s against LP1 (score %.1f, %s)" % (dt, score, "reliable" if score > 10 else
                                                                      "CHECK BY HAND" if score < 5 else "fair"),
             "onsets: LP1 %d, ours %d, matched %d within %.0f ms, median dt %s ms" % (
                 len(oa), len(ob), len(matched), tol * 1000, res["median_dt_ms"]), "",
             "  t(LP1)   dt ms   LP1 dB  ours dB"]
    lines += ["%8.3f %7.1f %8.1f %8.1f" % (m["t"], m["dt_ms"], m["db_lp1"], m["db_ours"]) for m in matched]
    lines += ["", "only in LP1 (missing in ours):"] + ["%8.3f  %.1f dB" % (m["t"], m["db"]) for m in missing]
    lines += ["", "only in ours (extra):"] + ["%8.3f  %.1f dB" % (m["t"], m["db"]) for m in extra]
    if "loudness" in res:
        c = res["loudness"]["common"]
        lines += ["", "EBU R128 (windows in loudness.txt): integrated LP1 %s / ours %s LUFS, true peak LP1 %s / "
                  "ours %s dBTP" % (c["lp1"]["integrated_lufs"], c["ours"]["integrated_lufs"],
                                    c["lp1"]["true_peak_dbtp"], c["ours"]["true_peak_dbtp"])]
    lines += ["", "loudness per second (LP1 time line): s, LP1 dB, ours dB, diff"]
    lines += ["%4d %7.1f %7.1f %+6.1f" % (l["s"], l["lp1_db"], l["ours_db"], l["d"]) for l in loud]
    open(os.path.join(out_dir, "report.txt"), "w").write("\n".join(lines) + "\n")
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        fig, ax = plt.subplots(2, 1, figsize=(14, 6), sharex=True)
        for axi, (y, name, sh, ons) in zip(ax, ((a, "LP1", 0.0, oa), (b, "ours (shifted onto LP1)", dt, ob))):
            rms = librosa.feature.rms(y=y)[0]
            t = librosa.frames_to_time(np.arange(len(rms)), sr=sr) + sh
            axi.plot(t, 20 * np.log10(rms + 1e-9), lw=0.7)
            for o, _ in ons:
                axi.axvline(o, color="r", lw=0.4, alpha=0.6)
            axi.set_ylabel("dB"); axi.set_title(name, fontsize=9); axi.set_ylim(-90, 0)
        ax[1].set_xlabel("s (LP1 time)")
        fig.tight_layout(); fig.savefig(os.path.join(out_dir, "envelope.png"), dpi=90)
    except Exception as e:
        res["plot_error"] = str(e)
    return res


def _true_peak_db(x, sr):
    """ITU-R BS.1770-4 annex 2 true peak: 4x oversampling (polyphase FIR) when sr < 176.4 kHz, max |x| over channels"""
    import numpy as np
    from scipy.signal import resample_poly
    if x.size == 0:
        return None
    y = resample_poly(x, 4, 1, axis=0) if sr < 176400 else x
    pk = float(np.max(np.abs(y)))
    return round(20 * np.log10(pk), 2) if pk > 0 else None


def loudness_stats(x, sr):
    """x: (n, ch) float. Integrated LUFS (gated), short-term LUFS every 1 s (3 s window, ungated), LRA, true / sample
    peak. Silence or too short -> None values, never an exception."""
    import numpy as np
    import pyloudnorm as pyln
    out = {"seconds": round(len(x) / float(sr), 2)}
    try:
        v = float(pyln.Meter(sr).integrated_loudness(x)) if len(x) >= 0.4 * sr else None
    except Exception:
        v = None
    out["integrated_lufs"] = round(v, 2) if v is not None and np.isfinite(v) else None
    st, m3 = [], pyln.Meter(sr, block_size=3.0)
    for k in range(0, max(0, int(len(x) / sr) - 2)):
        try:   # one 3 s block: only the absolute gate applies, i.e. EBU short-term loudness
            v = float(m3.integrated_loudness(x[k * sr:(k + 3) * sr]))
        except Exception:
            v = float("-inf")
        st.append(round(v, 2) if np.isfinite(v) else None)
    out["short_term_lufs"] = st     # value k = window k .. k+3 s
    g = [v for v in st if v is not None and v > -70]
    if g and out["integrated_lufs"] is not None:
        g = [v for v in g if v > out["integrated_lufs"] - 20]   # EBU 3342 relative gate -20 LU
    out["lra_lu"] = round(float(np.percentile(g, 95) - np.percentile(g, 10)), 2) if len(g) >= 3 else None
    out["true_peak_dbtp"] = _true_peak_db(x, sr)
    sp = float(np.max(np.abs(x))) if x.size else 0.0
    out["sample_peak_dbfs"] = round(20 * np.log10(sp), 2) if sp > 0 else None
    return out


def loudness(a_path, b_path=None, out_dir=None, offset="auto", window=10.0, skip=0.0, length=None):
    """per recording and per window; with two files, LP1 (a) vs ours (b) on LP1's time line"""
    import numpy as np
    import soundfile as sf

    def load(p):
        x, r = sf.read(p, dtype="float32", always_2d=True)
        x = x[int(skip * r):]
        if length:
            x = x[:int(float(length) * r)]
        return x.astype(np.float64), r

    a, ra = load(a_path)
    res = {"lp1" if b_path else "file": os.path.abspath(a_path), "skip_s": skip, "window_s": window}
    if b_path:
        b, rb = load(b_path)
        res["ours"] = os.path.abspath(b_path)
        if offset in (None, "auto"):
            import librosa
            from audio_offset_finder.audio_offset_finder import find_offset_between_buffers

            def m8(x, r):
                return librosa.resample(x.mean(axis=1).astype(np.float32), orig_sr=r, target_sr=8000)
            o = find_offset_between_buffers(m8(a, ra), m8(b, rb), 8000)
            dt, res["offset_score"] = float(o["time_offset"]), round(float(o["standard_score"]), 2)
            res["offset_source"] = "audio-offset-finder (score > 10 reliable, < 5 check by hand)"
        else:
            dt, res["offset_source"] = float(offset), "given"
        res["offset_s"] = round(dt, 3)
        # compare()'s convention: ours' event at file time u is at LP1 time u + dt
        a0, b0 = max(0.0, dt), max(0.0, -dt)
        n = min(len(a) / float(ra) - a0, len(b) / float(rb) - b0)
        A, B = a[int(a0 * ra):int((a0 + n) * ra)], b[int(b0 * rb):int((b0 + n) * rb)]
        res["common_s"] = round(n, 2)
        res["common_start_lp1_s"] = round(a0, 2)
        res["common_start_ours_s"] = round(b0, 2)
        res["whole_file"] = {"lp1": loudness_stats(a, ra), "ours": loudness_stats(b, rb)}
        res["common"] = {"lp1": loudness_stats(A, ra), "ours": loudness_stats(B, rb)}
        wins, k = [], 0.0
        while k + window * 0.5 <= n:
            e = min(n, k + window)
            la = loudness_stats(A[int(k * ra):int(e * ra)], ra)
            lb = loudness_stats(B[int(k * rb):int(e * rb)], rb)
            d = (round(lb["integrated_lufs"] - la["integrated_lufs"], 2)
                 if la["integrated_lufs"] is not None and lb["integrated_lufs"] is not None else None)
            wins.append({"t_lp1": round(a0 + k, 1), "t_ours": round(b0 + k, 1), "len": round(e - k, 1),
                         "lp1_lufs": la["integrated_lufs"], "ours_lufs": lb["integrated_lufs"], "d_lu": d,
                         "lp1_tp": la["true_peak_dbtp"], "ours_tp": lb["true_peak_dbtp"]})
            k += window
        res["windows"] = wins
        ca, cb = res["common"]["lp1"], res["common"]["ours"]
        ia, ib = ca["integrated_lufs"], cb["integrated_lufs"]
        L = ["loudness (EBU R128, pyloudnorm): LP1 %s vs ours %s" % (a_path, b_path),
             "offset: ours %+.3f s against LP1 (%s%s); common stretch %.1f s from LP1 %.1f s / ours %.1f s" % (
                 dt, res["offset_source"], (", score %.1f" % res["offset_score"]) if "offset_score" in res else "",
                 n, a0, b0), "",
             "                     LP1        ours      diff",
             "integrated LUFS  %9s  %9s  %s" % (ia, ib, ("%+.2f LU" % (ib - ia)) if ia is not None and ib is not None
                                                else "-"),
             "LRA LU           %9s  %9s" % (ca["lra_lu"], cb["lra_lu"]),
             "true peak dBTP   %9s  %9s" % (ca["true_peak_dbtp"], cb["true_peak_dbtp"]),
             "sample peak dBFS %9s  %9s" % (ca["sample_peak_dbfs"], cb["sample_peak_dbfs"]), "",
             "per %g s window (LP1 time / ours time): LP1 LUFS, ours LUFS, diff LU, true peaks dBTP" % window]
        L += ["%7.1f %7.1f  %7s %7s  %6s   %6s %6s" % (w["t_lp1"], w["t_ours"], w["lp1_lufs"], w["ours_lufs"],
                                                      ("%+.2f" % w["d_lu"]) if w["d_lu"] is not None else "-",
                                                      w["lp1_tp"], w["ours_tp"]) for w in wins]
        sa, sb = ca["short_term_lufs"], cb["short_term_lufs"]
        L += ["", "short-term (3 s) LUFS every 1 s of the common stretch: s (LP1 time), LP1, ours, diff"]
        for k in range(min(len(sa), len(sb))):
            d = (sb[k] - sa[k]) if sa[k] is not None and sb[k] is not None else None
            L.append("%7.1f %7s %7s %7s" % (a0 + k, sa[k], sb[k], ("%+.1f" % d) if d is not None else "-"))
    else:
        res["stats"] = loudness_stats(a, ra)
        wins, k, n = [], 0.0, len(a) / float(ra)
        while k + window * 0.5 <= n:
            st = loudness_stats(a[int(k * ra):int(min(n, k + window) * ra)], ra)
            wins.append({"t": round(k, 1), "lufs": st["integrated_lufs"], "tp": st["true_peak_dbtp"]})
            k += window
        res["windows"] = wins
        s0 = res["stats"]
        L = ["loudness (EBU R128, pyloudnorm): %s" % a_path,
             "integrated %s LUFS, LRA %s LU, true peak %s dBTP, sample peak %s dBFS, %.1f s" % (
                 s0["integrated_lufs"], s0["lra_lu"], s0["true_peak_dbtp"], s0["sample_peak_dbfs"], s0["seconds"]), "",
             "per %g s window: t, LUFS, true peak dBTP" % window]
        L += ["%7.1f %7s %6s" % (w["t"], w["lufs"], w["tp"]) for w in wins]
    out_dir = out_dir or os.path.splitext(b_path or a_path)[0] + "_loudness"
    os.makedirs(out_dir, exist_ok=True)
    json.dump(res, open(os.path.join(out_dir, "loudness.json"), "w"), indent=1)
    open(os.path.join(out_dir, "loudness.txt"), "w").write("\n".join(L) + "\n")
    res["text"] = "\n".join(L)
    return res


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__); return 2
    _venv()
    cmd, opts, pos = argv[0], {}, []
    i = 1
    while i < len(argv):
        if argv[i].startswith("--"):
            opts[argv[i][2:]] = argv[i + 1] if i + 1 < len(argv) and not argv[i + 1].startswith("--") else "1"
            i += 2 if opts[argv[i][2:]] != "1" or (i + 1 < len(argv) and argv[i + 1] == "1") else 1
        else:
            pos.append(argv[i]); i += 1
    level = float(opts.get("level", 0.0001))
    if cmd == "record":
        secs = float(opts["seconds"])
        if "lp2" in opts:
            rec, raised = record_lp2(opts["lp2"], secs, opts["out"], level)
            t0 = time.time()
            try:
                time.sleep(max(0.0, secs - (time.time() - t0)))
            finally:
                if raised:
                    mute_then_stop(opts["lp2"], rec)
                else:
                    rec.stop()
            res = rec.finish()
        else:
            res = Recording(int(opts["pid"]), secs, opts["out"], level).finish()
        print(json.dumps(res, indent=1)); return 0 if res.get("ok") else 1
    if cmd == "both":
        secs, out = float(opts["seconds"]), opts["out"]
        os.makedirs(out, exist_ok=True)
        p1 = int(opts["lp1-pid"]) if "lp1-pid" in opts else lp1_pid(opts["lp1"])
        r1 = Recording(p1, secs, os.path.join(out, "lp1.wav"), level)
        r2, raised = record_lp2(opts["lp2"], secs, os.path.join(out, "ours.wav"), level)
        try:
            a = r1.finish()
        finally:
            if raised:
                mute_then_stop(opts["lp2"], r2)
            else:
                r2.stop()
        b = r2.finish()
        res = compare(os.path.join(out, "lp1.wav"), os.path.join(out, "ours.wav"), out, float(opts.get("tol", 0.08)))
        res["recordings"] = [a, b]
        json.dump(res, open(os.path.join(out, "report.json"), "w"), indent=1)
        print(open(os.path.join(out, "report.txt")).read()[:3000]); return 0
    if cmd == "compare":
        res = compare(pos[0], pos[1], opts.get("out", os.path.splitext(pos[1])[0] + "_compare"),
                      float(opts.get("tol", 0.08)), float(opts.get("skip", 0)))
        print(open(os.path.join(res and opts.get("out", os.path.splitext(pos[1])[0] + "_compare"), "report.txt")).read()[:4000])
        return 0
    if cmd == "loudness":
        off = opts.get("offset", "auto")
        res = loudness(pos[0], pos[1] if len(pos) > 1 else None, opts.get("out"),
                       offset=off if off == "auto" else float(off), window=float(opts.get("window", 10)),
                       skip=float(opts.get("skip", 0)), length=opts.get("len"))
        print(res["text"][:6000]); return 0
    print(__doc__); return 2


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__, options="--pid --seconds --out --level --lp1 --lp2 --lp1-pid --lp2-pid --tol --skip --offset "
                                    "--window --len")
    sys.exit(main(sys.argv[1:]))
