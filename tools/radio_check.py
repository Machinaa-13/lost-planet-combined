#!/usr/bin/env python3
r"""Radio / voice lines heard in a recording, checked against our voice + subtitle table: LP1 vs ours (Ear, 2026-11-25).

    python work\tools\radio_check.py transcribe <recording.wav> [--out DIR] [--from S] [--to S] [--no-band]
    python work\tools\radio_check.py check <lp1 transcript.json> <ours transcript.json> --stage s223 [--part m0]
                                     [--out DIR] [--offset S|auto] [--tol 1.0] [--table FILE]
    python work\tools\radio_check.py pair <lp1.wav> <ours.wav> --stage s223 [--out DIR] [--offset S|auto]
    python work\tools\radio_check.py one <transcript.json> --stage s223          (one side against the table only)

transcribe: whisper.cpp (tools\whisper\Release\whisper-cli.exe, model tools\whisper\models\ggml-small.en.bin, CPU)
  on the recording: mono, 16 kHz, band-passed 200-4500 Hz (radio voices; --no-band keeps it full range), with an
  initial prompt made of the proper nouns in the table (Wayne, Akrid, VS, ...). Word timestamps from the token times.
  Writes transcript.json (segments + words, seconds in the recording) and transcript.txt into --out
  (default work\scratch\radio\<recording name>\). Transcripts are game content: work\scratch\radio\ is gitignored,
  never commit them.
check: the table is lpc\voice\voice_table.txt (lp1_voice.py, Chime: one row per mission part and message with LP1's
  bank / request, voice seconds, voiced flag, page seconds and the subtitle text). The rows of the stage's mission part
  (--part, default: the part whose "stages" column names the stage, else m0 for s223) are the expected lines. Each
  voiced line is searched in each transcript's words (difflib similarity over a sliding word window; a hit = ratio
  >= 0.55, several hits per line allowed). Then per line:
    OK            heard on both sides, |dt - offset| <= --tol
    MISSING       heard in LP1, not in ours            EXTRA   heard in ours, not in LP1 (or more often)
    EARLY / LATE  ours more than --tol before / after LP1 (after the offset)
    WRONG         heard on both sides, but ours' words match the subtitle clearly worse than LP1's (other words /
                  another line spoken under this subtitle)
    NOT HEARD     voiced in the table, heard on neither side (the recording may not reach it)
  plus speech in either transcript that matches no table line (LP2 voices, player grunts, whisper noise on music).
  --offset auto = median dt of the lines heard once on both sides; give audio_compare's offset for short clips.
Writes radio_check.txt / .json.
"""
import difflib
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
VENV_PY = os.path.join(ROOT, "tools", "venv-compare", "Scripts", "python.exe")
WHISPER = os.path.join(ROOT, "tools", "whisper", "Release", "whisper-cli.exe")
MODEL = os.path.join(ROOT, "tools", "whisper", "models", "ggml-small.en.bin")
TABLE = os.path.join(ROOT, "game", "LP2", "nativePC", "lpc", "voice", "voice_table.txt")
SCRATCH = os.path.join(ROOT, "work", "scratch", "radio")
NO_WINDOW = 0x08000000
if os.path.normcase(sys.executable) != os.path.normcase(VENV_PY) and os.path.exists(VENV_PY):
    sys.exit(subprocess.run([VENV_PY, "-I", os.path.abspath(__file__)] + sys.argv[1:]).returncode)

import numpy as np          # noqa: E402

STAGE_PART = {"s223": "m0"}   # fallback when the table's stages column is "*"
HALLUCINATIONS = ("subscribe", "thank you for watching", "thanks for watching", "my channel", "♪",
                  "[music]", "(music)", "[blank_audio]")


# ------------------------------------------------------------------ table
def load_table(path=TABLE):
    rows = []
    for ln in open(path, encoding="utf-8"):
        if ln.startswith("#") or not ln.strip():
            continue
        f = ln.rstrip("\n").split("\t")
        if len(f) < 11:
            continue
        rows.append({"part": f[0], "mission": f[1], "stages": f[2], "message": int(f[3]), "bank": f[4],
                     "request": f[5], "voice_s": float(f[6]), "voiced": f[7] == "1", "close": f[8],
                     "page_s": float(f[9]), "text": "\t".join(f[10:])})
    return rows


def part_rows(rows, stage, part=None):
    if part is None:
        parts = sorted({r["part"] for r in rows if stage.lower() in r["stages"].lower().replace(",", " ").split()})
        part = parts[0] if len(parts) == 1 else STAGE_PART.get(stage.lower())
    if part is None:
        raise SystemExit("which mission part is %s? give --part (parts: %s)" % (
            stage, " ".join(sorted({r["part"] for r in rows}))))
    return part, [r for r in rows if r["part"] == part]


def words(s):
    return re.findall(r"[a-z0-9']+", s.lower().replace("-", " "))


def prompt_for(rows):
    nouns = []
    for r in rows:
        for w in re.findall(r"\b[A-Z][A-Za-z\-]+\b", r["text"]):
            if w.lower() not in ("i", "the", "we", "you", "it", "this", "that", "there", "let", "get", "what", "go",
                                 "follow", "close", "don't", "be", "all", "ok", "okay") and w not in nouns:
                nouns.append(w)
    return ", ".join(nouns[:40])


# ------------------------------------------------------------------ transcribe
def transcribe(rec, out_dir, t_from=0.0, t_to=None, band=True, prompt=None, threads=None):
    import soundfile as sf
    from scipy.signal import butter, sosfiltfilt, resample_poly
    from math import gcd
    os.makedirs(out_dir, exist_ok=True)
    x, sr = sf.read(rec, dtype="float32", always_2d=True)
    y = x.mean(axis=1)[int(t_from * sr):(int(t_to * sr) if t_to else None)]
    g = gcd(sr, 16000)
    y = resample_poly(y, 16000 // g, sr // g).astype(np.float32)
    if band:
        y = sosfiltfilt(butter(4, [200, 4500], btype="band", fs=16000, output="sos"), y).astype(np.float32)
    pk = float(np.abs(y).max()) or 1.0
    y = y * (0.7 / pk)
    wav = os.path.join(out_dir, "voice16k.wav")
    sf.write(wav, y, 16000, subtype="PCM_16")
    base = os.path.join(out_dir, "whisper")
    cmd = [WHISPER, "-m", MODEL, "-f", wav, "-ojf", "-of", base, "-np", "-sns",
           "-t", str(threads or max(2, (os.cpu_count() or 4) // 2))]
    if prompt:
        cmd += ["--prompt", prompt]
    r = subprocess.run(cmd, capture_output=True, text=True, creationflags=NO_WINDOW)
    if r.returncode != 0 or not os.path.exists(base + ".json"):
        raise RuntimeError("whisper-cli failed: %s %s" % (r.stdout[-2000:], r.stderr[-2000:]))
    wj = json.load(open(base + ".json", encoding="utf-8", errors="replace"))
    segs, wl = [], []
    for s in wj.get("transcription", []):
        t0 = s["offsets"]["from"] / 1000.0 + t_from
        t1 = s["offsets"]["to"] / 1000.0 + t_from
        text = s.get("text", "").strip()
        segs.append({"t0": round(t0, 2), "t1": round(t1, 2), "text": text})
        # words from tokens: a token starting with a space (or the first) starts a word
        cur = None
        for tk in s.get("tokens", []):
            tt = tk.get("text", "")
            if tt.startswith("[_") or tt.startswith("<|"):
                continue
            ts = tk.get("offsets", {}).get("from", s["offsets"]["from"]) / 1000.0 + t_from
            te = tk.get("offsets", {}).get("to", s["offsets"]["to"]) / 1000.0 + t_from
            if cur is None or tt.startswith(" "):
                if cur:
                    wl.append(cur)
                cur = {"w": tt.strip(), "t0": round(ts, 2), "t1": round(te, 2)}
            else:
                cur["w"] += tt
                cur["t1"] = round(te, 2)
        if cur:
            wl.append(cur)
    # whisper on game audio: music turns into stock phrases, and a line can be repeated at the start of the next
    # 30 s window. Drop both (the s223 tour 2026-11-25: "Finish it off." again at 30.00 s, cue log: spoken once).
    keep, drop = [], []
    for s in segs:
        low = s["text"].lower()
        rep = keep and words(s["text"]) == words(keep[-1]["text"]) and abs(((s["t0"] - t_from) % 30.0)) < 0.05
        if not words(s["text"]) or any(h in low for h in HALLUCINATIONS) or rep:
            drop.append(s)
        else:
            keep.append(s)
    segs = keep
    wl = [w for w in wl if words(w["w"]) and not any(d["t0"] <= w["t0"] < d["t1"] for d in drop)]
    res = {"recording": os.path.abspath(rec), "from_s": t_from, "to_s": t_to, "band": band, "prompt": prompt,
           "model": os.path.basename(MODEL), "segments": segs, "words": wl, "dropped": drop}
    json.dump(res, open(os.path.join(out_dir, "transcript.json"), "w", encoding="utf-8"), indent=1)
    open(os.path.join(out_dir, "transcript.txt"), "w", encoding="utf-8").write(
        "\n".join("%7.2f %7.2f  %s" % (s["t0"], s["t1"], s["text"]) for s in segs) + "\n")
    os.remove(wav)
    return res


# ------------------------------------------------------------------ align
def find_line(tw, line_words, thr=0.55):
    """occurrences of a line in the transcript's word list: [(ratio, i0, i1)] non-overlapping, best first"""
    n = len(line_words)
    if not n or not tw:
        return []
    flat = [w for w, _ in tw]
    cands = []
    for i in range(len(flat)):
        best = None
        for L in range(max(1, n - 3), n + 4):
            if i + L > len(flat):
                break
            r = difflib.SequenceMatcher(None, line_words, flat[i:i + L], autojunk=False).ratio()
            if best is None or r > best[0]:
                best = (r, i, i + L)
        if best and best[0] >= thr:
            cands.append(best)
    cands.sort(key=lambda c: -c[0])
    out, used = [], set()
    for r, a, b in cands:
        if any(k in used for k in range(a, b)):
            continue
        # the matched span starts at the first word that is actually in the line
        while a < b - 1 and flat[a] not in line_words:
            a += 1
        out.append((round(r, 3), a, b))
        used.update(range(a, b))
    return out


def flat_words(tr):
    out = []
    for w in tr["words"]:
        for p in words(w["w"]):
            out.append((p, w["t0"]))
    return out


def locate(tr, lines):
    tw = flat_words(tr)
    hits = {}
    for r in lines:
        lw = words(r["text"])
        for ratio, a, b in find_line(tw, lw, 0.55 if len(lw) > 2 else 0.8):
            hits.setdefault(r["message"], []).append({"t": tw[a][1], "ratio": ratio,
                                                      "heard": " ".join(w for w, _ in tw[a:b])})
    # a span claimed by two lines (short lines inside long ones): keep the better ratio
    for k in hits:
        hits[k].sort(key=lambda h: h["t"])
    return hits, tw


def unmatched(tr, hits, tw):
    claimed = []
    for hs in hits.values():
        for h in hs:
            claimed.append(h["t"])
    out = []
    for s in tr["segments"]:
        if not words(s["text"]):
            continue
        if any(s["t0"] - 0.5 <= t <= s["t1"] + 0.5 for t in claimed):
            continue
        out.append(s)
    return out


def check(lp1_tr, ours_tr, stage, part=None, out_dir=None, offset="auto", tol=1.0, table=TABLE):
    rows = load_table(table)
    part, lines = part_rows(rows, stage, part)
    voiced = [r for r in lines if r["voiced"] and words(r["text"])]
    A = json.load(open(lp1_tr, encoding="utf-8"))
    B = json.load(open(ours_tr, encoding="utf-8")) if ours_tr else None
    ha, twa = locate(A, voiced)
    hb, twb = locate(B, voiced) if B else ({}, [])
    if offset in (None, "auto"):
        d = [hb[k][0]["t"] - ha[k][0]["t"] for k in ha if k in hb and len(ha[k]) == 1 and len(hb[k]) == 1]
        dt = float(np.median(d)) if d else 0.0
        how = "median of %d lines heard once on both sides" % len(d)
    else:
        dt, how = float(offset), "given"
    res = {"stage": stage, "part": part, "lp1": lp1_tr, "ours": ours_tr, "offset_s": round(dt, 2), "offset_how": how,
           "tol_s": tol, "lines": []}
    counts = {}
    for r in voiced:
        a, b = ha.get(r["message"], []), hb.get(r["message"], [])
        row = {"message": r["message"], "text": r["text"], "voice_s": r["voice_s"], "page_s": r["page_s"],
               "lp1": a, "ours": b}
        if not B:
            row["status"] = "HEARD" if a else "NOT HEARD"
        elif not a and not b:
            row["status"] = "NOT HEARD"
        elif a and not b:
            row["status"] = "MISSING"
        elif b and not a:
            row["status"] = "EXTRA"
        else:
            st = []
            for i, h in enumerate(a):
                if i >= len(b):
                    st.append("MISSING x%d" % (len(a) - len(b)))
                    break
                e = b[i]["t"] - dt - h["t"]
                st.append("LATE %+.1f s" % e if e > tol else "EARLY %+.1f s" % e if e < -tol else "OK")
                if h["ratio"] - b[i]["ratio"] > 0.25:
                    st.append("WRONG (ours heard: %s)" % b[i]["heard"])
            if len(b) > len(a):
                st.append("EXTRA x%d" % (len(b) - len(a)))
            row["status"] = ", ".join(dict.fromkeys(st))
            row["dt"] = [round(b[i]["t"] - dt - a[i]["t"], 2) for i in range(min(len(a), len(b)))]
        counts[row["status"].split(" ")[0].rstrip(",")] = counts.get(row["status"].split(" ")[0].rstrip(","), 0) + 1
        res["lines"].append(row)
    res["counts"] = counts
    res["unmatched_lp1"] = unmatched(A, ha, twa)
    res["unmatched_ours"] = unmatched(B, hb, twb) if B else []
    out_dir = out_dir or os.path.dirname(os.path.abspath(ours_tr or lp1_tr))
    os.makedirs(out_dir, exist_ok=True)
    json.dump(res, open(os.path.join(out_dir, "radio_check.json"), "w", encoding="utf-8"), indent=1)
    L = ["radio_check %s (part %s, %d voiced lines in the table): LP1 %s%s" % (
        stage, part, len(voiced), lp1_tr, (" vs ours %s" % ours_tr) if B else ""),
        "offset ours = LP1 %+.2f s (%s), tolerance %.1f s" % (dt, how, tol),
        "counts: %s" % ", ".join("%s %d" % kv for kv in sorted(counts.items())), "",
        " msg  %-19s  %-19s  status / subtitle" % (("LP1 t (ratio)", "ours t (ratio)") if B else ("heard t (ratio)", ""))]
    for row in res["lines"]:
        fa = " ".join("%.1f(%.2f)" % (h["t"], h["ratio"]) for h in row["lp1"]) or "-"
        fb = " ".join("%.1f(%.2f)" % (h["t"], h["ratio"]) for h in row["ours"]) or "-"
        L.append("%4d  %-19s  %-19s  %s | %s" % (row["message"], fa[:19], fb[:19], row["status"], row["text"][:70]))
    for side, key in (("LP1", "unmatched_lp1"), ("ours", "unmatched_ours")):
        if res[key]:
            L += ["", "speech in %s matching no table line (LP2 voices / grunts / whisper noise on music):" % (
                side if B else "the recording")]
            L += ["  %7.2f %7.2f  %s" % (s["t0"], s["t1"], s["text"]) for s in res[key]]
    open(os.path.join(out_dir, "radio_check.txt"), "w", encoding="utf-8").write("\n".join(L) + "\n")
    print("\n".join(L))
    return res


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["transcribe", "check", "pair", "one"])
    ap.add_argument("files", nargs="+")
    ap.add_argument("--stage", default="s223")
    ap.add_argument("--part")
    ap.add_argument("--out")
    ap.add_argument("--from", dest="t_from", type=float, default=0.0)
    ap.add_argument("--to", dest="t_to", type=float)
    ap.add_argument("--no-band", action="store_true")
    ap.add_argument("--offset", default="auto")
    ap.add_argument("--tol", type=float, default=1.0)
    ap.add_argument("--table", default=TABLE)
    a = ap.parse_args(argv)
    off = a.offset if a.offset == "auto" else float(a.offset)
    rows = load_table(a.table)
    try:
        prompt = prompt_for(part_rows(rows, a.stage, a.part)[1])
    except SystemExit:
        prompt = None

    def tdir(f, sub=None):
        return a.out if (a.out and not sub) else os.path.join(a.out or os.path.join(
            SCRATCH, os.path.splitext(os.path.basename(f))[0]), sub or "")
    if a.cmd == "transcribe":
        res = transcribe(a.files[0], tdir(a.files[0]), a.t_from, a.t_to, not a.no_band, prompt)
        print("\n".join("%7.2f %7.2f  %s" % (s["t0"], s["t1"], s["text"]) for s in res["segments"]))
        return 0
    if a.cmd == "check":
        check(a.files[0], a.files[1], a.stage, a.part, a.out, off, a.tol, a.table)
        return 0
    if a.cmd == "one":
        check(a.files[0], None, a.stage, a.part, a.out, off, a.tol, a.table)
        return 0
    if a.cmd == "pair":
        out = a.out or os.path.join(SCRATCH, "pair_%s" % a.stage)
        transcribe(a.files[0], os.path.join(out, "lp1"), a.t_from, a.t_to, not a.no_band, prompt)
        transcribe(a.files[1], os.path.join(out, "ours"), a.t_from, a.t_to, not a.no_band, prompt)
        check(os.path.join(out, "lp1", "transcript.json"), os.path.join(out, "ours", "transcript.json"), a.stage,
              a.part, out, off, a.tol, a.table)
        return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
