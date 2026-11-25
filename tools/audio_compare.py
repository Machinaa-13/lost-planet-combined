#!/usr/bin/env python3
"""Record an LP1 copy and an LP2 copy by PID, align them, list cue onsets and timing differences (Rig, 2026-11-24).

    python work\\tools\\audio_compare.py record --pid N --seconds S --out x.wav [--level 0.0001] [--lp2 LP2x]
    python work\\tools\\audio_compare.py both --lp1 LP1x --lp2 LP2x --seconds S --out DIR [--level 0.0001]
                                             [--lp1-pid N] [--lp2-pid N]
    python work\\tools\\audio_compare.py compare <lp1.wav> <ours.wav> --out DIR [--tol 0.08] [--skip S]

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

    def __init__(self, pid, seconds, out, level=0.0001):
        self.out, self.level = out, level
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        self.p = subprocess.Popen([REC, str(pid), str(seconds), out, "--session-volume", str(level)],
                                  stdout=subprocess.PIPE, creationflags=NO_WINDOW)
        line = self.p.stdout.readline().decode().strip()
        self.first = json.loads(line) if line else {"ready": False}
        if not self.first.get("ready") or self.first.get("sessions", 0) < 1:
            self.p.kill()
            raise RuntimeError("recorder not ready (no audio session of pid %s turned down?): %s" % (pid, line))

    def finish(self):
        line = self.p.communicate(timeout=3700)[0].decode().strip().splitlines()[-1]
        res = json.loads(line)
        if self.level and self.level < 1:   # back to full scale
            import soundfile as sf
            x, sr = sf.read(self.out, dtype="float32")
            sf.write(self.out, x / self.level, sr, subtype="FLOAT")
            res["rescaled_by"] = round(1 / self.level, 3)
            res["peak_rescaled"] = round(res.get("peak", 0) / self.level, 5)
        return res


def record_lp2(instance, seconds, out, level):
    pid = lp2_pid(instance)
    mv = door(instance, "read", "ini:Audio.MasterVolume").get("value")
    rec = Recording(pid, seconds, out, level)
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
            try:
                res = rec.finish()
            finally:
                if raised:
                    door(opts["lp2"], "write", "ini:Audio.MasterVolume", "0")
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
            a, b = r1.finish(), r2.finish()
        finally:
            if raised:
                door(opts["lp2"], "write", "ini:Audio.MasterVolume", "0")
        res = compare(os.path.join(out, "lp1.wav"), os.path.join(out, "ours.wav"), out, float(opts.get("tol", 0.08)))
        res["recordings"] = [a, b]
        json.dump(res, open(os.path.join(out, "report.json"), "w"), indent=1)
        print(open(os.path.join(out, "report.txt")).read()[:3000]); return 0
    if cmd == "compare":
        res = compare(pos[0], pos[1], opts.get("out", os.path.splitext(pos[1])[0] + "_compare"),
                      float(opts.get("tol", 0.08)), float(opts.get("skip", 0)))
        print(open(os.path.join(res and opts.get("out", os.path.splitext(pos[1])[0] + "_compare"), "report.txt")).read()[:4000])
        return 0
    print(__doc__); return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
