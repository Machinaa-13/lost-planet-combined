r"""Guard1 2026-12-22: helper for the row-guard checks (rows of notes\lp1-m01-parity.md that matched LP1 on their fix branch
and had no test). Collects the door's sound / radio events as LP1's cue list does (lp1ref\cues.py), measures picture
regions in LP1's 1280x720 layout, and turns the full LP1 look on for a shot (the copy's own look comes back)."""
import math
import os
import sys
import time
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(WORK, "lp1ref"))


class Cues:
    """every event since the start, polled often (the door's ring is short on a busy stage), as cues.py's normalized list"""
    def __init__(self, s, stage):
        self.s, self.stage, self.seq, self.ev = s, stage, s.event_seq(), []

    def pull(self):
        for e in self.s.events(self.seq) or []:
            self.seq = max(self.seq, e.get("seq", 0) + 1)
            self.ev.append(e)

    def wait(self, seconds, every=0.3):
        t0 = time.time()
        while time.time() - t0 < seconds:
            self.s.sleep(every)
            self.pull()

    def list(self):
        import cues
        return [(t, "%s %s" % (k, n)) for t, k, n, _ in cues.norm_ours(self.ev, self.stage) if k not in ("tp", "load")]

    def times(self, key, after=-1e18):
        return [t for t, k in self.list() if k == key and t >= after]

    def first(self, key, after=-1e18):
        ts = self.times(key, after)
        return ts[0] if ts else None

    def log(self, text, after=-1e18):
        """times of the lp1_log lines that hold `text`"""
        return [e["t"] for e in self.ev if e.get("kind") == "lp1_log" and text in (e.get("text") or "") and e["t"] >= after]

    def banks(self):
        """(LP1 unit banks requested: Counter of (bank, request), LP2 player / squad / weapon banks heard)"""
        lp1, lp2 = Counter(), Counter()
        for e in self.ev:
            p = (e.get("path") or "").lower()
            if e.get("kind") == "cue_se" and "\\sound\\unit\\" in p:
                lp1[(p.split("\\")[-1].upper(), e.get("request"))] += 1
            if e.get("kind") == "cue_sev" and p.startswith(("sound\\se\\pl_voice\\", "sound\\se\\hm\\", "sound\\se\\hm_common\\",
                                                            "sound\\se\\wp\\wp_10")):
                lp2[p.split("\\")[-1].upper()] += 1
        return lp1, lp2


def bank_total(lp1, bank):
    return sum(n for (b, _), n in lp1.items() if b == bank)


def full_look(s):
    """LP1's whole look ([LP1Look] FilterGamma / FilterSaturation 1) for shots compared with real LP1; put back at the end"""
    st = s.ok("interior", "status")
    g, f = st.get("filter_gamma", 0.75), st.get("filter_saturation", 0.5)
    s.cleanups.append(lambda: s.call("interior", "reload"))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterSaturation", "%g" % f))
    s.cleanups.append(lambda: s.call("write", "ini:LP1Look.FilterGamma", "%g" % g))
    s.call("write", "ini:LP1Look.FilterGamma", "1")
    s.call("write", "ini:LP1Look.FilterSaturation", "1")
    s.ok("interior", "force", "off")
    s.ok("interior", "reload")
    for _ in range(30):   # the DLL reads these keys every 10 s
        s.sleep(0.5)
        st = s.ok("interior", "status")
        if st.get("filter_gamma") == 1 and st.get("filter_saturation") == 1:
            return True
    return False


def picture(path):
    """the shot's middle 16:9 at 1280x720 (LP1's layout)"""
    from PIL import Image
    im = None
    for k in range(60):
        try:
            im = Image.open(path).convert("RGB")
            break
        except Exception:
            if k == 59:
                raise
            time.sleep(0.1)
    w, h = im.size
    cw = min(w, int(round(h * 16 / 9.0)))
    return im.crop(((w - cw) // 2, 0, (w - cw) // 2 + cw, h)).resize((1280, 720))


def region(im, box):
    """mean RGB, mean luma and luma spread of a 1280x720 box"""
    px = list(im.crop(box).getdata())
    n = float(len(px))
    rgb = [sum(p[i] for p in px) / n for i in range(3)]
    ys = [0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2] for p in px]
    m = sum(ys) / n
    return [round(v, 1) for v in rgb], round(m, 1), round(math.sqrt(sum((y - m) ** 2 for y in ys) / n), 1)


def zones(s, points):
    """[(name, (x, y, z), LP1 colour hex, intensity, rate)] -> the ones `zonecolor at` answers differently"""
    bad = []
    for name, p, col, inten, rate in points:
        h = s.call("zonecolor", "at", *p).get("here") or {}
        if h.get("color") != col or abs(h.get("intensity", -9) - inten) > 0.01 or abs(h.get("rate", -9) - rate) > 0.01:
            bad.append((name, h.get("color"), h.get("intensity"), h.get("rate"), "LP1 %s x%.2f %.2f" % (col, inten, rate)))
    st = s.call("zonecolor")      # `at` answers from the table even with ZoneEffectColor=0: effects must really have got it
    if not st.get("active") or st.get("zoned", 0) < 1:
        bad.append(("no effect takes a zone colour", "active %s" % st.get("active"), "effects coloured %s" % st.get("zoned")))
    return bad
