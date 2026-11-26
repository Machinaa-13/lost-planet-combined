#!/usr/bin/env python3
r"""Visual review: LP1 vs our build at Chris's resolution, structural difference maps, a findings sheet to fill in
(Eye 2026-11-08). Guide: notes\visual-review.md "How to run it".

    python work\lp1ref\review.py <stage> [<stage> ...] [--side both|ours|lp1|analyze] [--views FILE]
                                 [--copy LP2k] [--lp1 LP1p] [--res 5120x1440] [--settle 4] [--fresh] [--agent eye]

Capture (--side both / ours / lp1): the views file of each stage (default work\lp1ref\views\<stage>.txt, the same files
compare.py uses: goto / wait / view / kill / zones; snap and walk are skipped) is run in
  - our build: a game copy started through start_copy.ps1, windowed at --res (5120x1440 = Chris's 32:9) and kept
    off-screen (smoke.py's OffScreen), [LP1Test] Demos=0, god + notarget, AI partners parked (party off), the Flash HUD
    hidden (shot.hideHud 1), the simulation paused for each shot (time pause);
  - real LP1: your LP1 copy through lp1safe (lp1door.start: refuses while Chris's game\LP2 runs), config.ini set to the
    same resolution (LP1 is Hor+ like ours: the 16:9 picture is the middle of the 32:9 one), window kept off-screen, god +
    notarget, time paused for each shot. LP1's HUD can't be switched off: it is masked out (per stage, from the pixels
    that stay the same over all LP1 views, inside the HUD corners / small marks such as the reticle).
  Both sides run at the same time (two threads) with --side both. The copies' LPC.ini / LP1 config.ini are put back.
  Shots: work\scratch\review\<stage>\<view>_lp1.jpg / _ours.jpg (full resolution; never in git: Capcom images).

Analyze (always after a capture, or alone with --side analyze): per view pair, at 640x180 (1 px = 8x8 screen px):
  - each picture's luma is histogram-equalised on its own, so brightness / colour grading / exposure differences drop out;
  - D = 0.55 * (1 - SSIM) + 0.45 * |equalised luma difference| (both blurred): high where shape or layout differs;
  - regions: D > 0.32, closed, >= 0.3 % of the frame, with box, size, mean D, a direction hint (which side has more
    edges there = "more structure in LP1" -> something missing in ours, or the reverse) and both sides' mean luma;
  - flat detector: large near-white (luma > 235, local std < 3) or near-black (luma < 10) patches in one picture that
    are not flat in the other (white-out snow, flat-white models, black holes);
  - FLIP (Rig 2026-11-24, NVIDIA's perceptual difference, work\tools\flipdiff.py): mean / p95 / % over 0.5 per view and
    <view>_flip.png; unlike D it counts grading, colour and blur too, so D low + FLIP high = a grading / look difference;
  - screen regions (Ear 2026-11-25): brightness / contrast / saturation / warmth / detail / D per band on the RAW
    pictures (sky = top third, floor = bottom 30 %, centre = middle quarter x 25-85 % height, effects = D > T_REGION):
    "region_scores" + a one-line "region_summary" per view ("sky +20 % brighter; floor matches; ..."), also in the
    findings template and index.html. --outroot DIR reads / writes <DIR>\<stage>\ instead of work\scratch\review;
  - outputs per view: <view>_sheet.png (LP1 / ours / heat map with numbered boxes / FLIP map), <view>_r<n>.png (close-ups of the top
    regions, LP1 left, ours right), and per stage metrics.json, index.html and findings_template.md (numbers filled in,
    judgement left to the reviewer: what / where / severity / owner).
The reviewing agent then reads the sheets (they are images) and writes the findings (notes\visual-review.md).
"""
import argparse
import html
import json
import math
import os
import re
import shutil
import sys
import threading
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUTROOT = os.path.join(ROOT, "work", "scratch", "review")
STOP = os.path.join(ROOT, "work", "STOP")
AGENT = os.environ.get("LPC_AGENT") or "eye"
os.environ["LPC_AGENT"] = AGENT
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "merge"))

AW, AH = 640, 180          # analysis grid (32:9)
SW, SH = 1280, 360         # sheet panels
T_REGION = 0.32            # D threshold for a region
MIN_REGION = 0.003         # of the frame
LOCK = threading.Lock()


def say(side, s):
    with LOCK:
        print("[%s %s] %s" % (time.strftime("%H:%M:%S"), side, s), flush=True)


def stop_requested():
    return os.path.exists(STOP)


# ================================================================ capture
def view_steps(stage, path):
    import compare as C
    steps = C.parse_views(path, stage)
    return [s for s in steps if s[0] in ("goto", "wait", "view", "kill")]


def save_jpg(src, dst, timeout=20.0):
    """the door answers before a 5120x1440 PNG is fully written: retry until it decodes"""
    from PIL import Image
    t0 = time.time()
    while True:
        try:
            im = Image.open(src)
            im.load()
            break
        except (OSError, SyntaxError, ValueError):
            if time.time() - t0 > timeout:
                raise
            time.sleep(0.5)
    im.convert("RGB").save(dst, quality=92)
    return im.size


class OursSide:
    name = "ours"

    def __init__(self, copy, res, settle):
        import compare as C
        import smoke
        C.AGENT = AGENT
        self.C, self.smoke, self.copy, self.res, self.settle = C, smoke, copy, res, settle
        self.ours = C.Ours(copy)
        self.sm = None

    def chris(self):
        import lp1door as L
        return L.chris_running()

    def start(self):
        if self.copy.upper() == "LP2" or not re.match(r"^LP2[b-z]$", self.copy):
            raise RuntimeError("refused: %s is not a test copy" % self.copy)
        if self.chris():
            raise RuntimeError("Chris's game\\LP2 runs: not starting")
        gdir = os.path.join(ROOT, "game", self.copy)
        self.ini = os.path.join(gdir, "LPC.ini")
        self.bak = self.ini + ".review-bak"
        shutil.copyfile(self.ini, self.bak)
        self.smoke.set_ini(self.ini, [("Display", "Mode", "Windowed"), ("Display", "Resolution", self.res),
                                      ("LP1Test", "Demos", "0")])

    def alive(self):
        return bool(self.sm and self.sm.pid and self.smoke.alive(self.sm.pid))

    def boot(self):
        self.down()
        self.sm = self.smoke.Smoke(self.copy, install=False)
        self.sm.say = lambda s: say("ours", s)
        why = self.sm.preflight()
        if why:
            raise RuntimeError(why)
        if not self.sm.start(warp=True, offscreen=True):
            raise RuntimeError("our copy did not reach gameplay")
        # a warp right after 1-8 comes up raced its area load once (Fatal error: Failed open file
        # tool\FSM\aArea_1_08\areafsm.arc, 2026-11-08 15:32): let the area settle first
        time.sleep(10)

    def down(self):
        if self.sm and self.sm.pid:
            if self.alive():
                say("ours", "quit: %s" % self.sm.quit())
            if getattr(self.sm, "mover", None):
                self.sm.mover.stop = True
            self.sm = None

    def finish(self):
        try:
            self.down()
        finally:
            if os.path.exists(getattr(self, "bak", "")):
                shutil.copyfile(self.bak, self.ini)
                os.remove(self.bak)

    def load(self, stage):
        # 5120x1440 copies sometimes stop at a load with "Fatal error. Failed open file ..." (a resource the area
        # normally has cached; 2 of 3 boots on 2026-11-08 15:32-15:36): start over, up to 3 times
        for attempt in range(3):
            try:
                if not self.alive():
                    self.boot()
                self.ours.load(stage)
                self.ours.c("write", "shot.hideHud", "1")
                return
            except Exception as e:  # noqa: BLE001
                say("ours", "%s: load attempt %d failed: %s%s" % (stage, attempt + 1, e, self.crash_note()))
                self.down()
        raise RuntimeError("ours: %s did not load in 3 attempts" % stage)

    def crash_note(self):
        d = os.path.join(ROOT, "game", self.copy, "crash")
        try:
            last = max((f for f in os.listdir(d) if f.endswith(".txt")), key=lambda f: os.path.getmtime(os.path.join(d, f)))
            if time.time() - os.path.getmtime(os.path.join(d, last)) < 120:
                txt = open(os.path.join(d, last), errors="replace").read().splitlines()
                return " (crash %s: %s)" % (last, " ".join(l for l in txt[1:3]))
        except (OSError, ValueError):
            pass
        return ""

    def goto(self, p):
        self.ours.goto(p)

    def kill(self, a):
        self.ours.kill(a)

    def view(self, name, pose, fov, outdir):
        c = self.ours.c
        c("freecam", "on")
        c("freecam", "pose", *pose, fov)
        time.sleep(1.5)
        c("time", "pause")
        time.sleep(0.3)
        try:
            a = c("shot")
        finally:
            c("time", "resume")
            c("freecam", "off")
        if not a.get("ok"):
            return None
        dst = os.path.join(outdir, "%s_ours.jpg" % name)
        save_jpg(a["file"], dst)
        try:
            os.remove(a["file"])   # the copy's own shots folder: no pile-up of 5120x1440 PNGs
        except OSError:
            pass
        return dst


class Lp1Side:
    name = "lp1"

    def __init__(self, inst, res, settle):
        import lp1door as L
        import smoke
        self.L, self.smoke, self.inst, self.res, self.settle = L, smoke, inst, res, settle
        L.set_instance(inst)
        self.mover = None
        self.cfg = None

    def chris(self):
        return self.L.chris_running()

    def alive(self):
        return self.L.door_open()

    def start(self):
        L = self.L
        L.seed_save()
        self.cfg = os.path.join(L.SAVE_DIR, "config.ini")
        self.cfg_old = open(self.cfg, encoding="latin-1").read()
        open(self.cfg, "w", encoding="latin-1").write(re.sub(r"(?m)^Resolution=.*$", "Resolution=" + self.res, self.cfg_old))

    def _up(self):
        L = self.L
        L.start(1750, agent=AGENT)
        pids = L.lp1_pids()
        if pids:
            self.mover = self.smoke.OffScreen(pids[0], lambda s: say("lp1", s))
            self.mover.start()

    def _down(self):
        if self.mover:
            self.mover.stop = True
            self.mover = None
        if self.L.door_open() or self.L.lp1_pids():
            self.L.stop()

    def finish(self):
        try:
            self._down()
        finally:
            if self.cfg:
                open(self.cfg, "w", encoding="latin-1").write(self.cfg_old)

    def load(self, stage):
        L = self.L
        self._down()   # one LP1 session per stage (lp1safe's limit is 30 min)
        self._up()
        L.newgame(stage=stage)
        time.sleep(2)
        L.call("god", "on")
        L.call("notarget", "on")

    def goto(self, p):
        self.L.guard()
        self.L.call("teleport", *p[:3], *(p[3:4]))
        time.sleep(self.settle)
        st = self.L.status()
        if self.L.in_gameplay(st):
            # LP1's tutorial hint screen (uIdExposition00) pauses sUnit lines until A: close it with Enter like a
            # player, else it sits on every later shot (Final's fix in compare.py, 2026-11-08)
            ln = [x for x in self.L.call("lines").get("lines", []) if x.get("line") == 3]
            if ln and ln[0].get("paused") and not (st.get("time") or {}).get("paused"):
                self.L.call("key", "0x1C")
                time.sleep(1.0)
        else:   # a zone started a demo / result: back to gameplay
            try:
                self.L.wait_gameplay(None, timeout=60, settle=1.0, keys=True)
                self.L.call("god", "on")
                self.L.call("notarget", "on")
            except TimeoutError as e:
                say("lp1", "not back in gameplay: %s" % e)
        return True

    def kill(self, a):
        self.L.call("kill", *a)

    def view(self, name, pose, fov, outdir):
        L = self.L
        L.call("freecam", "pose", *pose, fov)
        time.sleep(1.5)
        L.call("time", "pause")
        time.sleep(0.3)
        try:
            a = L.call("shot", "rv_%s" % name)
        finally:
            L.call("time", "resume")
            L.call("freecam", "off")
        if not a.get("ok"):
            return None
        dst = os.path.join(outdir, "%s_lp1.jpg" % name)
        save_jpg(a["path"], dst)
        try:
            os.remove(a["path"])
        except OSError:
            pass
        return dst


def run_side(side, stages, views_for, fresh, errors):
    try:
        side.start()
        for stage in stages:
            outdir = os.path.join(OUTROOT, stage)
            os.makedirs(outdir, exist_ok=True)
            done = os.path.join(outdir, "%s.json" % side.name)
            if os.path.exists(done) and not fresh:
                say(side.name, "%s: already captured (%s; --fresh to redo)" % (stage, done))
                continue
            if stop_requested():
                say(side.name, "work\\STOP: stopping before %s" % stage)
                return
            if side.chris():
                raise RuntimeError("Chris's game\\LP2 runs: stopping")
            steps = view_steps(stage, views_for(stage))
            for attempt in range(2):   # the game died during the stage: once more from the load
                t0 = time.time()
                say(side.name, "%s: loading (%d steps)" % (stage, len(steps)))
                side.load(stage)
                res = {"side": side.name, "stage": stage, "started": time.strftime("%Y-%m-%d %H:%M:%S"),
                       "res": side.res, "views": {}, "notes": []}
                for st in steps:
                    if stop_requested():
                        raise RuntimeError("work\\STOP")
                    k = st[0]
                    try:
                        if k == "goto":
                            side.goto(st[1])
                            if side.name == "ours":
                                time.sleep(side.settle)
                        elif k == "wait":
                            time.sleep(st[1])
                        elif k == "kill":
                            side.kill(st[1])
                            time.sleep(side.settle)
                        elif k == "view":
                            p = side.view(st[1], st[2], st[3], outdir)
                            res["views"][st[1]] = {"pose": st[2], "fov": st[3], "img": p}
                            say(side.name, "%s %s: %s" % (stage, st[1], "ok" if p else "NO SHOT"))
                    except Exception as e:  # noqa: BLE001 (one failed step must not lose the stage)
                        res["notes"].append("%s %s: %s" % (k, st[1], e))
                        say(side.name, "%s step %s %s failed: %s" % (stage, k, st[1], e))
                        if not side.alive():
                            break
                if side.alive():
                    break
                say(side.name, "%s: the game ended during the stage%s" % (
                    stage, side.crash_note() if hasattr(side, "crash_note") else ""))
                res["notes"].append("game ended during attempt %d" % (attempt + 1))
            res["seconds"] = round(time.time() - t0, 1)
            json.dump(res, open(done, "w"), indent=1)
            say(side.name, "%s: %d views in %.0f s" % (stage, len(res["views"]), res["seconds"]))
    except Exception as e:  # noqa: BLE001
        errors.append("%s: %s" % (side.name, e))
        say(side.name, "FAILED: %s\n%s" % (e, traceback.format_exc()))
    finally:
        try:
            side.finish()
        except Exception as e:  # noqa: BLE001
            say(side.name, "finish: %s" % e)


# ================================================================ analysis
def _np():
    import numpy as np
    return np


def load_img(path, size):
    from PIL import Image
    np = _np()
    im = Image.open(path).convert("RGB")
    w = im.size[1] * size[0] // size[1]
    if w > im.size[0]:   # a narrower shot (16:9 at Hor+ = the middle of the 32:9 picture): centre it, black sides
        canvas = Image.new("RGB", (w, im.size[1]))
        canvas.paste(im, ((w - im.size[0]) // 2, 0))
        im = canvas
    # BOX = area average: falling snow / sparks (a few screen px) average out instead of aliasing
    return np.asarray(im.resize(size, Image.BOX if size[0] < im.size[0] // 2 else Image.LANCZOS), dtype=np.float32)


def luma(a):
    return 0.2126 * a[..., 0] + 0.7152 * a[..., 1] + 0.0722 * a[..., 2]


# LP1's HUD at 32:9 (measured on 5120x1440 shots, u / v = fraction of width / height): life + T-ENG, compass, grenade,
# weapon. LP1 stretches its HUD to the corners at any aspect; these boxes are for 32:9 (--res 5120x1440 / 2560x720).
HUD_BOXES = [(0.030, 0.050, 0.240, 0.310), (0.780, 0.100, 0.955, 0.700), (0.030, 0.850, 0.240, 1.000),
             (0.765, 0.850, 0.960, 1.000)]


def hud_mask(lp1_paths):
    """True = LP1 HUD (masked out): the fixed HUD boxes, plus the reticle: small marks that stay put over the stage's
    LP1 views (>= 5 views; the reticle stays where the game camera aims, which only moves with a goto)."""
    np = _np()
    from scipy import ndimage as ndi
    m = np.zeros((AH, AW), bool)
    for x0, y0, x1, y1 in HUD_BOXES:
        m[int(y0 * AH):int(math.ceil(y1 * AH)), int(x0 * AW):int(math.ceil(x1 * AW))] = True
    how = "LP1 HUD boxes (%.1f %% of the frame)" % (100 * m.mean())
    if len(lp1_paths) >= 5:
        stack = np.stack([luma(load_img(p, (AW, AH))) for p in lp1_paths])
        # the reticle is white-ish line art: bright, and the same in most views
        bright = (stack > 170).mean(axis=0) >= 0.6
        same = np.abs(stack - np.median(stack, axis=0)).max(axis=0) < 40
        cand = bright & same & ~m
        lab, n = ndi.label(ndi.binary_dilation(cand, iterations=2))
        keep = np.zeros_like(m)
        for i, sl in enumerate(ndi.find_objects(lab)):
            r = lab[sl] == i + 1
            if r.sum() < 0.004 * AW * AH:
                keep[sl] |= r
        if keep.any():
            m |= ndi.binary_dilation(keep, iterations=2)
            how += " + reticle marks %.2f %%" % (100 * keep.mean())
    return m, how


def norm_luma(Y, valid):
    """per-picture robust normalisation: (Y - median) / spread, clipped to +-3 and mapped to 0..1. The spread has a
    floor (16 luma) so a flat foggy picture isn't stretched into noise; brightness, contrast and grading drop out."""
    np = _np()
    v = Y[valid]
    med = float(np.median(v))
    spread = float(np.percentile(v, 84) - np.percentile(v, 16)) / 2.0
    z = (Y - med) / max(spread, 16.0)
    return (np.clip(z, -3, 3) + 3) / 6.0


def place(x0, y0, x1, y1):
    cx, cy = (x0 + x1) / 2 / AW, (y0 + y1) / 2 / AH
    h = ["far left", "left", "centre", "right", "far right"][min(4, int(cx * 5))]
    v = ["top", "middle", "bottom"][min(2, int(cy * 3))]
    return "%s %s" % (v, h)


def analyze_pair(lp1_path, ours_path, mask):
    np = _np()
    from scipy import ndimage as ndi
    from skimage.metrics import structural_similarity
    A1, A2 = load_img(lp1_path, (AW, AH)), load_img(ours_path, (AW, AH))
    # falling snow / sparks / LP1's big near-camera flakes: small BRIGHT blobs -> grey opening (7x7 at 640x180 = flakes
    # up to ~50 screen px) removes them and keeps dark thin shapes (girders, doors, Akrid against snow); then median 3
    Y1 = ndi.gaussian_filter(ndi.median_filter(ndi.grey_opening(luma(A1), size=(7, 7)), 3), 0.8)
    Y2 = ndi.gaussian_filter(ndi.median_filter(ndi.grey_opening(luma(A2), size=(7, 7)), 3), 0.8)
    valid = ~mask
    N1, N2 = norm_luma(Y1, valid), norm_luma(Y2, valid)
    N1 = np.where(mask, N2, N1)   # LP1's HUD: take ours there, so no edge / layout difference leaks out of the mask
    # K2 0.15: textures weaker than ~0.6 of a picture's spread (fog swirls, snow haze) count as flat, not as structure
    _, S = structural_similarity(N1, N2, data_range=1.0, gaussian_weights=True, sigma=3.0, full=True, K1=0.03, K2=0.15)
    d_ssim = np.clip(1.0 - S, 0, 1)
    # edges: gradient magnitude of the normalised luma, each picture scaled by its own strong-edge level (a hazier
    # picture keeps its edges where they are), weak edges (below 35 % of that level: fog, noise) dropped; where one
    # side has an edge and the other none, something differs
    G1, G2 = ndi.gaussian_gradient_magnitude(N1, 1.2), ndi.gaussian_gradient_magnitude(N2, 1.2)
    g1, g2 = max(float(np.percentile(G1[valid], 95)), 0.01), max(float(np.percentile(G2[valid], 95)), 0.01)
    E1 = ndi.gaussian_filter(np.clip((G1 / g1 - 0.35) / 0.65, 0, 1.5), 2.5)
    E2 = ndi.gaussian_filter(np.clip((G2 / g2 - 0.35) / 0.65, 0, 1.5), 2.5)
    d_edge = np.clip(np.abs(E1 - E2) * 1.8, 0, 1)
    # layout: coarse brightness arrangement (a sky hole in a roof, a missing dark door, a white-out); small shifts of
    # the fog's brightness (< 0.12 = 0.7 of a spread) don't count
    d_int = np.clip((np.abs(ndi.gaussian_filter(N1, 5.0, mode="nearest") - ndi.gaussian_filter(N2, 5.0, mode="nearest"))
                     - 0.12) * 3.0, 0, 1)
    D = ndi.gaussian_filter(0.4 * ndi.gaussian_filter(d_ssim, 1.5) + 0.4 * d_edge + 0.2 * d_int, 1.0)
    D[ndi.binary_dilation(mask, iterations=4)] = 0   # the blurs spread the mask's border a few px
    haze = float(np.mean(G2[valid])) / max(float(np.mean(G1[valid])), 1e-4)   # < 1: ours has less detail than LP1
    regions = []
    b = ndi.binary_opening(ndi.binary_closing(D > T_REGION, iterations=3), iterations=1)
    lab, n = ndi.label(b)
    for i, sl in enumerate(ndi.find_objects(lab)):
        r = lab[sl] == i + 1
        area = r.sum() / float(AW * AH)
        if area < MIN_REGION:
            continue
        dm = float(D[sl][r].mean())
        e1, e2 = float(E1[sl][r].mean()), float(E2[sl][r].mean())
        y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
        hint = "more structure in LP1" if e1 > e2 * 1.35 else "more structure in ours" if e2 > e1 * 1.35 else \
            "brighter in ours" if (N2[sl][r].mean() - N1[sl][r].mean()) > 0.15 else \
            "brighter in LP1" if (N1[sl][r].mean() - N2[sl][r].mean()) > 0.15 else "different shapes"
        regions.append({"kind": "diff", "box": [x0, y0, x1, y1], "area_pct": round(100 * area, 2), "D": round(dm, 3),
                        "score": round(100 * area * dm, 2), "hint": hint, "where": place(x0, y0, x1, y1),
                        "luma_lp1": round(float(Y1[sl][r].mean())), "luma_ours": round(float(Y2[sl][r].mean()))})
    # flat near-white / near-black patches in one picture only (raw luma: these are the "white-out" class of bug)
    for side, Y, Yo in (("ours", Y2, Y1), ("lp1", Y1, Y2)):
        mu = ndi.uniform_filter(Y, 5)
        sd = np.sqrt(np.maximum(ndi.uniform_filter(Y * Y, 5) - mu * mu, 0))
        muo = ndi.uniform_filter(Yo, 5)
        sdo = np.sqrt(np.maximum(ndi.uniform_filter(Yo * Yo, 5) - muo * muo, 0))
        for what, f, fo in (("flat white", (Y > 235) & (sd < 3), (Yo > 235) & (sdo < 3)),
                            ("flat black", (Y < 10) & (sd < 2), (Yo < 10) & (sdo < 2))):
            f = ndi.binary_opening(f & valid, iterations=1)
            lab, n = ndi.label(f)
            for i, sl in enumerate(ndi.find_objects(lab)):
                r = lab[sl] == i + 1
                area = r.sum() / float(AW * AH)
                if area < 0.002:
                    continue
                other = float(fo[sl][r].mean())
                if other > 0.3:   # flat in both: the scene (fog bank, night sky), not a defect of one side
                    continue
                y0, y1, x0, x1 = sl[0].start, sl[0].stop, sl[1].start, sl[1].stop
                regions.append({"kind": "%s in %s only" % (what, side), "box": [x0, y0, x1, y1],
                                "area_pct": round(100 * area, 2), "D": round(float(D[sl][r].mean()), 3),
                                "score": round(100 * area * 0.5, 2), "hint": "other side flat on %.0f %%" % (100 * other),
                                "where": place(x0, y0, x1, y1), "luma_lp1": round(float(Y1[sl][r].mean())),
                                "luma_ours": round(float(Y2[sl][r].mean()))})
    regions.sort(key=lambda r: -r["score"])
    v = D[valid]
    m = {"mean_D": round(float(v.mean()), 3), "pct_over_T": round(100 * float((v > T_REGION).mean()), 1),
         "ssim_eq": round(float(S[valid].mean()), 3), "luma_lp1": round(float(Y1[valid].mean())),
         "luma_ours": round(float(Y2[valid].mean())), "detail_ratio": round(haze, 2), "regions": regions,
         "score": round(sum(r["score"] for r in regions[:6]), 1)}
    flags = []
    if any(r["kind"] == "diff" and r["area_pct"] >= 4 and r["D"] >= 0.42 for r in regions):
        flags.append("LARGE_DIFF")
    if any(r["kind"].endswith("in ours only") for r in regions):
        flags.append("FLAT_OURS")
    if any(r["kind"].endswith("in lp1 only") for r in regions):
        flags.append("FLAT_LP1")
    for side in ("lp1", "ours"):   # a white-out (s104 s12 snow slope) - or a menu / hint screen dimming the picture
        if sum(r["area_pct"] for r in regions if r["kind"].endswith("in %s only" % side)) > 25:
            flags.append("FLAT_OVER_25PCT_%s (white-out / black-out, or a hint / menu screen: look)" % side.upper())
    if m["pct_over_T"] > 35:
        flags.append("MOSTLY_DIFFERENT (pose / camera not matched?)")
    if haze < 0.6:
        flags.append("HAZIER_OURS x%.2f detail" % haze)
    elif haze > 1.7:
        flags.append("HAZIER_LP1 x%.2f detail" % haze)
    if abs(m["luma_lp1"] - m["luma_ours"]) > 40:
        flags.append("EXPOSURE %+d" % (m["luma_ours"] - m["luma_lp1"]))
    m["flags"] = flags
    m["region_scores"], m["region_summary"] = region_scores(A1, A2, D, valid)
    return m, D, A1, A2


# Ear 2026-11-25: per screen region scores on the RAW pictures (not equalised), so a finding can read "sky +20 %
# brighter, floor matches" without opening the sheet. Bands in fractions of the 32:9 frame (x0, y0, x1, y1).
SCREEN_REGIONS = [("sky", "sky / upper band", (0.0, 0.0, 1.0, 0.33)),
                  ("floor", "floor / lower band", (0.0, 0.70, 1.0, 1.0)),
                  ("centre", "centre / characters", (0.375, 0.25, 0.625, 0.85))]


def region_scores(A1, A2, D, valid):
    """brightness / contrast / saturation / warmth / detail / structure per band, plus an 'effects' mask (where the
    structural difference map D is over T_REGION: snow, fog particles, sparks, missing or extra objects). Positive % =
    ours has more than LP1. A band 'matches' when brightness is within 8 %, contrast within 15 %, saturation within 20 %,
    and its mean D stays under 0.6 x the region threshold."""
    np = _np()
    from scipy import ndimage as ndi
    Y1, Y2 = luma(A1), luma(A2)

    def sat(A):
        mx, mn = A.max(axis=2), A.min(axis=2)
        return (mx - mn) / np.maximum(mx, 1.0)

    S1, S2 = sat(A1), sat(A2)
    G1, G2 = ndi.gaussian_gradient_magnitude(Y1, 1.0), ndi.gaussian_gradient_magnitude(Y2, 1.0)
    masks = []
    for key, name, (x0, y0, x1, y1) in SCREEN_REGIONS:
        mk = np.zeros_like(valid)
        mk[int(y0 * AH):int(y1 * AH), int(x0 * AW):int(x1 * AW)] = True
        masks.append((key, name, mk & valid))
    fx = (D > T_REGION) & valid
    masks.append(("effects", "effects mask (difference map D > %.2f)" % T_REGION, fx))

    def pct(a, b):
        return round(100.0 * (b - a) / max(abs(a), 1.0), 1)

    out, words = {}, []
    for key, name, mk in masks:
        n = int(mk.sum())
        if n < 20:
            out[key] = {"name": name, "pct_of_frame": round(100.0 * n / (AW * AH), 2), "empty": True}
            continue
        l1, l2 = float(Y1[mk].mean()), float(Y2[mk].mean())
        c1, c2 = float(Y1[mk].std()), float(Y2[mk].std())
        s1, s2 = float(S1[mk].mean()), float(S2[mk].mean())
        w1 = float((A1[..., 0][mk] - A1[..., 2][mk]).mean())   # warmth: red minus blue, 0..255 units
        w2 = float((A2[..., 0][mk] - A2[..., 2][mk]).mean())
        g1, g2 = float(G1[mk].mean()), float(G2[mk].mean())
        r = {"name": name, "pct_of_frame": round(100.0 * n / (AW * AH), 1),
             "luma_lp1": round(l1, 1), "luma_ours": round(l2, 1), "brightness_pct": pct(l1, l2),
             "contrast_pct": pct(c1, c2), "saturation_pct": pct(s1 * 100, s2 * 100),
             "warmth_lp1": round(w1, 1), "warmth_ours": round(w2, 1), "detail_pct": pct(g1, g2),
             "mean_D": round(float(D[mk].mean()), 3)}
        bits = []
        if abs(r["brightness_pct"]) >= 8:
            bits.append("%+.0f %% %s" % (r["brightness_pct"], "brighter" if r["brightness_pct"] > 0 else "darker"))
        if abs(r["contrast_pct"]) >= 15:
            bits.append("contrast %+.0f %%" % r["contrast_pct"])
        if abs(r["saturation_pct"]) >= 20:
            bits.append("saturation %+.0f %%" % r["saturation_pct"])
        if abs(w2 - w1) >= 8:
            bits.append("warmer" if w2 > w1 else "cooler")
        if abs(r["detail_pct"]) >= 30:
            bits.append("detail %+.0f %%" % r["detail_pct"])
        if key != "effects" and r["mean_D"] >= 0.6 * T_REGION:
            bits.append("shapes differ (D %.2f)" % r["mean_D"])
        r["matches"] = not bits
        r["summary"] = ", ".join(bits) if bits else "matches"
        out[key] = r
        label = {"sky": "sky", "floor": "floor", "centre": "centre", "effects": "effects area"}[key]
        if key == "effects":
            words.append("%s %.1f %% of the frame%s" % (label, r["pct_of_frame"], (" (" + r["summary"] + ")") if bits else ""))
        else:
            words.append("%s %s" % (label, r["summary"]))
    return out, "; ".join(words)


def _font(size):
    from PIL import ImageFont
    for f in ("arialbd.ttf", "arial.ttf", "segoeui.ttf"):
        try:
            return ImageFont.truetype(f, size)
        except OSError:
            pass
    return ImageFont.load_default()


def write_sheet(stage, view, lp1_path, ours_path, m, D, outdir, mask):
    from PIL import Image, ImageDraw
    np = _np()
    fs, fb = _font(16), _font(20)
    sx, sy = SW / AW, SH / AH
    p1 = Image.open(lp1_path).convert("RGB").resize((SW, SH), Image.LANCZOS)
    p2 = Image.open(ours_path).convert("RGB").resize((SW, SH), Image.LANCZOS)
    # heat: ours, desaturated and darkened, with D in red / yellow; LP1 HUD mask hatched blue
    base = np.asarray(p2.convert("L").convert("RGB"), dtype=np.float32) * 0.45
    d = np.asarray(Image.fromarray((np.clip(D / 0.6, 0, 1) * 255).astype(np.uint8)).resize((SW, SH), Image.BILINEAR),
                   dtype=np.float32) / 255.0
    heat = np.stack([255 * np.clip(d * 1.6, 0, 1), 255 * np.clip(d * 1.6 - 0.8, 0, 1), np.zeros_like(d)], -1)
    out = base * (1 - d[..., None] * 0.8) + heat * (d[..., None] * 0.8 + 0.0)
    mk = np.asarray(Image.fromarray(mask.astype(np.uint8) * 255).resize((SW, SH)), dtype=np.uint8) > 0
    hatch = ((np.add.outer(np.arange(SH), np.arange(SW)) // 6) % 2 == 0)
    out[mk & hatch] = out[mk & hatch] * 0.5 + np.array([40, 60, 160]) * 0.5
    p3 = Image.fromarray(out.clip(0, 255).astype(np.uint8))
    dr3 = ImageDraw.Draw(p3)
    boxes = []
    for i, r in enumerate(m["regions"][:9]):
        x0, y0, x1, y1 = r["box"]
        b = (int(x0 * sx), int(y0 * sy), int(x1 * sx) - 1, int(y1 * sy) - 1)
        col = (255, 230, 0) if r["kind"] == "diff" else (0, 230, 255) if "white" in r["kind"] else (255, 0, 255)
        boxes.append((b, col, i + 1))
        dr3.rectangle(b, outline=col, width=2)
        dr3.text((b[0] + 4, b[1] + 2), str(i + 1), fill=col, font=fb)
    bar = 26
    panels = [(p1, "LP1  %s %s" % (stage, view)), (p2, "OURS  (HUD hidden; LP1's HUD masked)"),
              (p3, "difference (shape/layout, grading ignored)  score %s  %s" % (m["score"], " ".join(m["flags"]) or ""))]
    fl = m.get("flip")   # Rig 2026-11-24: NVIDIA FLIP map (looks different, grading included; LP1's HUD not masked)
    if fl and fl.get("map") and os.path.exists(fl["map"]):
        panels.append((Image.open(fl["map"]).convert("RGB").resize((SW, SH), Image.BILINEAR),
                       "FLIP (perceptual, grading included; HUD not masked)  mean %.3f  p95 %.3f  %.1f %% over 0.5" % (
                           fl["mean"], fl["p95"], fl["pct_over_05"])))
    sheet = Image.new("RGB", (SW, len(panels) * (SH + bar)), (18, 18, 18))
    dr = ImageDraw.Draw(sheet)
    for k, (p, label) in enumerate(panels):
        y = k * (SH + bar)
        dr.text((8, y + 3), label, fill=(230, 230, 230), font=fs)
        sheet.paste(p, (0, y + bar))
        if k < 2:   # the boxes on both pictures too (thin)
            dd = ImageDraw.Draw(sheet)
            for b, col, n in boxes:
                dd.rectangle((b[0], b[1] + y + bar, b[2], b[3] + y + bar), outline=col, width=1)
                dd.text((b[0] + 3, b[1] + y + bar + 1), str(n), fill=col, font=fs)
    sp = os.path.join(outdir, "%s_sheet.png" % view)
    sheet.save(sp)
    # close-ups of the top 3 regions, at full resolution (LP1 left, ours right)
    crops = []
    f1, f2 = Image.open(lp1_path).convert("RGB"), Image.open(ours_path).convert("RGB")
    fx, fy = f2.size[0] / AW, f2.size[1] / AH
    for i, r in enumerate(m["regions"][:3]):
        x0, y0, x1, y1 = r["box"]
        cx, cy = (x0 + x1) / 2 * fx, (y0 + y1) / 2 * fy
        w = max((x1 - x0) * fx * 1.3, 480)
        h = max((y1 - y0) * fy * 1.3, 270)
        if w / h > 16 / 9:
            h = w * 9 / 16
        else:
            w = h * 16 / 9
        w, h = min(w, f2.size[0]), min(h, f2.size[1])
        bx = (int(max(0, min(cx - w / 2, f2.size[0] - w))), int(max(0, min(cy - h / 2, f2.size[1] - h))))
        box = (bx[0], bx[1], int(bx[0] + w), int(bx[1] + h))
        c1 = f1.resize(f2.size).crop(box).resize((800, 450), Image.LANCZOS) if f1.size != f2.size else \
            f1.crop(box).resize((800, 450), Image.LANCZOS)
        c2 = f2.crop(box).resize((800, 450), Image.LANCZOS)
        cs = Image.new("RGB", (1608, 476), (18, 18, 18))
        ImageDraw.Draw(cs).text((8, 3), "%s %s region %d (%s, %s): LP1 left, ours right" % (
            stage, view, i + 1, r["kind"], r["where"]), fill=(230, 230, 230), font=fs)
        cs.paste(c1, (0, 26))
        cs.paste(c2, (808, 26))
        cp = os.path.join(outdir, "%s_r%d.png" % (view, i + 1))
        cs.save(cp)
        crops.append(cp)
    return sp, crops


def flip_batch(jobs):
    """Rig 2026-11-24: NVIDIA FLIP per pair (work\tools\flipdiff.py, runs in tools\venv-compare): perceptual difference
    INCLUDING grading / colour / blur, next to D (which ignores grading). jobs: [(lp1, ours, map_png)] -> {ours: result}"""
    import subprocess, tempfile
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "flipdiff.py")
    if not jobs or not os.path.exists(tool):
        return {}
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        json.dump([list(j) for j in jobs], f)
    try:
        r = subprocess.run([sys.executable, tool, "batch", f.name], capture_output=True, text=True, timeout=1800,
                           creationflags=0x08000000)
        return {x["ours"]: x for x in json.loads(r.stdout.strip().splitlines()[-1])}
    except Exception as e:
        print("FLIP skipped:", e)
        return {}
    finally:
        os.remove(f.name)


def analyze_stage(stage):
    outdir = os.path.join(OUTROOT, stage)
    lj, oj = os.path.join(outdir, "lp1.json"), os.path.join(outdir, "ours.json")
    l1 = json.load(open(lj)) if os.path.exists(lj) else {"views": {}}
    ou = json.load(open(oj)) if os.path.exists(oj) else {"views": {}}
    names = [v for v in ou["views"]] + [v for v in l1["views"] if v not in ou["views"]]
    lp1_imgs = [l1["views"][v]["img"] for v in l1["views"] if l1["views"][v].get("img")]
    mask, mask_how = hud_mask(lp1_imgs)
    res = {"stage": stage, "analyzed": time.strftime("%Y-%m-%d %H:%M"), "hud_mask": mask_how,
           "lp1_run": l1.get("started"), "ours_run": ou.get("started"), "views": {}}
    flips = flip_batch([(l1["views"][v]["img"], ou["views"][v]["img"], os.path.join(outdir, "%s_flip.png" % v))
                        for v in names if l1["views"].get(v, {}).get("img") and ou["views"].get(v, {}).get("img")
                        and os.path.exists(l1["views"][v]["img"]) and os.path.exists(ou["views"][v]["img"])])
    for v in names:
        a, b = l1["views"].get(v, {}).get("img"), ou["views"].get(v, {}).get("img")
        pose = (ou["views"].get(v) or l1["views"].get(v))["pose"]
        if not a or not b or not os.path.exists(a) or not os.path.exists(b):
            res["views"][v] = {"pose": pose, "flags": ["MISSING " + ("LP1" if not a else "OURS") + " SHOT"], "score": 0,
                               "regions": [], "lp1": a, "ours": b}
            continue
        m, D, _, _ = analyze_pair(a, b, mask)
        fl = flips.get(b)
        if fl and "mean" in fl:   # Rig 2026-11-24: FLIP mean / p95 / % of pixels over 0.5 and its map
            m["flip"] = {k: fl[k] for k in ("mean", "p95", "pct_over_05", "map") if k in fl}
        sp, crops = write_sheet(stage, v, a, b, m, D, outdir, mask)
        m.update(pose=pose, lp1=a, ours=b, sheet=sp, closeups=crops)
        res["views"][v] = m
        print("%s %-22s score %6.1f  mean D %.3f  FLIP %s  regions %d  %s" % (
            stage, v, m["score"], m["mean_D"], m.get("flip", {}).get("mean", "-"), len(m["regions"]), " ".join(m["flags"])))
        print("    %s" % m.get("region_summary", ""))
    json.dump(res, open(os.path.join(outdir, "metrics.json"), "w"), indent=1)
    write_template(stage, res, outdir)
    write_index(stage, res, outdir)
    return res


def write_template(stage, res, outdir):
    p = os.path.join(outdir, "findings_template.md")
    order = sorted(res["views"].items(), key=lambda kv: -kv[1].get("score", 0))
    md = ["# %s visual review: findings (template from review.py, %s)" % (stage, res["analyzed"]), "",
          "LP1 run %s, ours %s. LP1 HUD mask: %s." % (res["lp1_run"], res["ours_run"], res["hud_mask"]),
          "Read every `<view>_sheet.png` (top LP1, middle ours, bottom difference map with numbered boxes) and the "
          "`_r<n>.png` close-ups. Fill in the judgement lines; delete views with nothing to report. Severity: **high** "
          "= Chris notices within 5 s, **medium** = noticed when looking, **low** = side by side only. Owner: converter "
          "(models / objects / textures), effects (snow, fog particles, fx), look (grade, lights, sky, fog colour), "
          "scripting (spawns, doors, events), camera / UI.", "",
          "| view | score | flags | regions | sheet |", "|---|---|---|---|---|"]
    for v, m in order:
        md.append("| %s | %s | %s | %d | %s |" % (v, m.get("score", 0), " ".join(m.get("flags", [])) or "-",
                                                 len(m.get("regions", [])), os.path.basename(m.get("sheet", "") or "")))
    for v, m in order:
        md += ["", "## %s (score %s)" % (v, m.get("score", 0)), "",
               "- pose: `view %s %s %s`" % (v, " ".join("%g" % x for x in m["pose"]), 50),
               "- flags: %s" % (" ".join(m.get("flags", [])) or "none"),
               "- equalised SSIM %s, mean D %s, %s %% of the frame over the threshold, mean luma LP1 %s / ours %s" % (
                   m.get("ssim_eq"), m.get("mean_D"), m.get("pct_over_T"), m.get("luma_lp1"), m.get("luma_ours")),
               "- FLIP mean %s, p95 %s, %s %% of pixels over 0.5 (perceptual, grading included)" % (
                   m.get("flip", {}).get("mean", "-"), m.get("flip", {}).get("p95", "-"),
                   m.get("flip", {}).get("pct_over_05", "-"))]
        if m.get("region_summary"):   # Ear 2026-11-25
            md.append("- screen regions (ours vs LP1, raw pictures): %s" % m["region_summary"])
        for i, r in enumerate(m.get("regions", [])[:9]):
            md.append("  - region %d: %s, %s, %.1f %% of the frame, D %.2f, %s (luma LP1 %s / ours %s)" % (
                i + 1, r["kind"], r["where"], r["area_pct"], r["D"], r["hint"], r["luma_lp1"], r["luma_ours"]))
        md += ["- **What:** ", "- **Where:** ", "- **Severity:** ", "- **Likely owner:** ", "- **Known / in progress:** "]
    open(p, "w", encoding="utf-8").write("\n".join(md) + "\n")


def write_index(stage, res, outdir):
    order = sorted(res["views"].items(), key=lambda kv: -kv[1].get("score", 0))
    h = ["<!doctype html><meta charset=utf-8><title>%s review</title><style>body{font:14px system-ui;background:#111;"
         "color:#ddd;margin:16px}img{max-width:100%%}td,th{border:1px solid #444;padding:3px 6px;font-size:12px}"
         "table{border-collapse:collapse}h2{border-top:1px solid #444;padding-top:8px}</style>"
         "<h1>%s: LP1 vs ours at %s</h1><p>HUD mask: %s</p>" % (stage, stage, "5120x1440", html.escape(res["hud_mask"]))]
    for v, m in order:
        h.append("<h2>%s: score %s, FLIP %s %s</h2>" % (html.escape(v), m.get("score", 0), m.get("flip", {}).get("mean", "-"),
                                                     html.escape(" ".join(m.get("flags", [])))))
        if m.get("region_summary"):   # Ear 2026-11-25
            h.append("<p><b>Screen regions:</b> %s</p>" % html.escape(m["region_summary"]))
        if m.get("sheet"):
            h.append('<img src="%s">' % os.path.basename(m["sheet"]))
        h.append("<table><tr><th>#</th><th>kind</th><th>where</th><th>area %</th><th>D</th><th>hint</th></tr>")
        for i, r in enumerate(m.get("regions", [])[:9]):
            h.append("<tr><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
                i + 1, r["kind"], r["where"], r["area_pct"], r["D"], html.escape(r["hint"])))
        h.append("</table>")
        for c in m.get("closeups", []):
            h.append('<img src="%s" style="width:49%%">' % os.path.basename(c))
    open(os.path.join(outdir, "index.html"), "w", encoding="utf-8").write("\n".join(h))


# ================================================================ main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stages", nargs="+")
    ap.add_argument("--side", default="both", choices=["both", "ours", "lp1", "analyze"])
    ap.add_argument("--views", help="views file (one stage only); default work\\lp1ref\\views\\<stage>.txt")
    ap.add_argument("--copy", default="LP2k")
    ap.add_argument("--lp1", default=os.environ.get("LP1_INSTANCE", "LP1p"))
    ap.add_argument("--res", default="5120x1440")
    ap.add_argument("--ours-res", help="our copy's resolution if not --res: 2560x720 (same 32:9 framing) when 5120x1440 "
                                       "copies keep dying at loads (Failed open file ... .arc 3; 2026-11-08)")
    ap.add_argument("--settle", type=float, default=4.0)
    ap.add_argument("--fresh", action="store_true", help="capture again even when <side>.json exists")
    ap.add_argument("--outroot", help="folder holding <stage>\\ (default work\\scratch\\review): re-analyse a copy of "
                                      "someone's shots without overwriting their metrics (Ear 2026-11-25)")
    a = ap.parse_args()
    global OUTROOT
    if a.outroot:
        OUTROOT = os.path.abspath(a.outroot)
    import lp1door as L
    stages = [L.norm_stage(s) for s in a.stages]

    def views_for(stage):
        p = a.views or os.path.join(HERE, "views", "%s.txt" % stage)
        if not os.path.exists(p):
            raise FileNotFoundError("no views file %s (make_views.py %s)" % (p, stage))
        return p
    for s in stages:
        views_for(s)
    errors = []
    sides = []
    if a.side in ("both", "ours"):
        sides.append(OursSide(a.copy, a.ours_res or a.res, a.settle))
    if a.side in ("both", "lp1"):
        sides.append(Lp1Side(a.lp1, a.res, a.settle))
    threads = [threading.Thread(target=run_side, args=(s, stages, views_for, a.fresh, errors)) for s in sides]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    for s in stages:
        if os.path.exists(os.path.join(OUTROOT, s, "ours.json")) or os.path.exists(os.path.join(OUTROOT, s, "lp1.json")):
            analyze_stage(s)
            print("sheets + findings template:", os.path.join(OUTROOT, s, "findings_template.md"))
    if errors:
        print("ERRORS:", *errors, sep="\n  ")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
