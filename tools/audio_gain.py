#!/usr/bin/env python3
r"""How loud a known source plays in a recording (Sound, 2026-11-24).

    python work\tools\audio_gain.py <recording.wav> <source> [--skip S] [--len S] [--label x]

<source> = an Ogg / WAV file the game plays unchanged (LP1 music: lpc\<stage>\sound\BGM000nn.sngw is LP1's own Ogg),
or "none" (only the overall level). The source is located in the recording by FFT cross-correlation (mono, 8 kHz
envelope-free waveform), then fitted per channel by least squares: gain = <rec, src> / <src, src>. Prints the
recording's overall RMS (dBFS), the source's fitted gain in dB (0 dB = played at the file's own level), the share of the
recording it explains, and the residual level (everything else: ambience, SE, voices). Both games play the same files,
so LP1's gain vs ours is the music level difference, independent of what else plays. Runs under tools\venv-compare.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
VENV_PY = os.path.join(ROOT, "tools", "venv-compare", "Scripts", "python.exe")
if os.path.normcase(sys.executable) != os.path.normcase(VENV_PY) and os.path.exists(VENV_PY):
    sys.exit(subprocess.run([VENV_PY, "-I", os.path.abspath(__file__)] + sys.argv[1:]).returncode)

import numpy as np          # noqa: E402
import soundfile as sf      # noqa: E402
from scipy import signal    # noqa: E402


def db(x):
    return 20.0 * np.log10(max(float(x), 1e-12))


def rms(x):
    return float(np.sqrt(np.mean(np.square(x)))) if x.size else 0.0


def load(path):
    if path.lower().endswith(".sngw"):
        tmp = os.path.join(tempfile.mkdtemp(prefix="gain_"), "src.ogg")
        shutil.copyfile(path, tmp)
        path = tmp
    y, sr = sf.read(path, always_2d=True, dtype="float32")
    return y, sr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rec")
    ap.add_argument("source")
    ap.add_argument("--skip", type=float, default=0.0, help="seconds of the recording to skip")
    ap.add_argument("--len", type=float, default=0.0, help="seconds to use (0 = the rest)")
    ap.add_argument("--label", default="")
    a = ap.parse_args()
    rec, sr = load(a.rec)
    s0 = int(a.skip * sr)
    rec = rec[s0:s0 + int(a.len * sr)] if a.len else rec[s0:]
    out = {"label": a.label, "rec": a.rec, "seconds": round(len(rec) / sr, 2), "rms_dbfs": round(db(rms(rec)), 2)}
    if a.source != "none":
        src, ssr = load(a.source)
        if ssr != sr:
            src = signal.resample_poly(src, sr, ssr, axis=0).astype("float32")
        if src.shape[1] < rec.shape[1]:
            src = np.repeat(src, rec.shape[1], axis=1)
        src = src[:, :rec.shape[1]]
        if rec.shape[1] < src.shape[1]:
            src = src[:, :rec.shape[1]]
        # the game loops the track at its own loop points, so fit short windows, each placed in the source by FFT
        # cross-correlation (mono, 8 kHz), and keep the median gain of the windows the source explains best
        k = max(1, sr // 8000)
        sm = src.mean(axis=1)[::k]
        win, hop = int(4 * sr), int(1 * sr)
        rows = []
        for w0 in range(0, max(1, len(rec) - win + 1), hop):
            seg = rec[w0:w0 + win]
            rm = seg.mean(axis=1)[::k]
            c = signal.fftconvolve(sm, rm[::-1], mode="valid")
            if not len(c):
                continue
            lag = int(np.argmax(np.abs(c))) * k
            ref = src[lag:lag + len(seg)]
            if len(ref) < len(seg):
                continue
            gs, ex = [], []
            for ch in range(seg.shape[1]):
                r, q = seg[:, ch], ref[:, ch]
                g = float(np.dot(r, q) / max(np.dot(q, q), 1e-12))
                res = r - g * q
                gs.append(g)
                ex.append(1.0 - float(np.dot(res, res)) / max(float(np.dot(r, r)), 1e-12))
            rows.append((float(np.mean(ex)), float(np.mean(gs)), lag / sr, w0 / sr, rms(seg - np.mean(gs) * ref)))
        rows.sort(reverse=True)
        best = rows[: max(1, len(rows) // 2)]
        g = float(np.median([r[1] for r in best]))
        out.update({"source": a.source, "windows": len(rows), "gain_db": round(db(abs(g)), 2),
                    "gain_db_windows": [round(db(abs(r[1])), 1) for r in best], "explained_best": round(best[0][0], 3),
                    "explained_median": round(float(np.median([r[0] for r in best])), 3),
                    "residual_rms_dbfs": round(db(float(np.median([r[4] for r in best]))), 2)})
    print(json.dumps(out))


if __name__ == "__main__":
    main()
