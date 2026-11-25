"""LP1's hint screens (uIdExposition00) for our UI (Hint, 2026-11-24). Stdlib only.

    python lp1_hints.py [--out <copy>\\nativePC\\lpc] [--copy LP2f] [--dry]

Reads the player's own LP1 files (game\\LP1ref or source-files\\LP1: LostPlanetDX10.exe, message\\mes_<lang>\\
msg_<lang>_02.msg, nativePC\\ZZPack2\\core.arc), read only, and writes generated files (never in git: LP1 text / art):
  lpc\\lp1_hints.json           the 9 hint pages in every language LP1 ships (title, lines with button glyphs,
                                controller callouts, which picture), LP1's timings and its bit -> page table
  lpc\\ui\\lp1hint\\pad.png        the controller picture of the VS pages      (from etc\\guide_bg\\guide_00_BM)
  lpc\\ui\\lp1hint\\post_off.png   data post, not yet activated (page 1, left)
  lpc\\ui\\lp1hint\\post_on.png    data post, activated with its guide light (page 1, right)
Read by src\\lp1\\lp1_hints.cpp (game side) and src\\ui\\ui_lp1hint.cpp (drawing).

What LP1 does (LostPlanetDX10.exe, notes\\engine\\lp1.md "Hint screens (Hint, 2026-11-24)"):
  - global[1] bit n = "hint wanted", global[2] bit n = "shown". cMissionBase::globalHints 0x009CDD80 turns the first
    wanted-not-shown n into shown and asks sPlanetMain::requestExposition 0x006687F0 for page BIT_PAGE[n].
  - uIdExposition00 (0x00958440; update 0x00959510 -> 0x009590D0; text 0x00958A00) draws the page: title = msg 02
    #0x3B6 + TITLE[page] (table 0x00C1AAFC), body = #0x3B6 + BODY[page] (0x00C1AB10), the callout labels of the VS
    pages (0x00CBCB70[page]: pairs bar sprite / message), "(Default Setting)" #0x3B6+0x28 on pages 3..9 and
    ":Back to Game" #0x3B6+0x25 (pages 7 / 8: ":Previous Page" / ":Next Page" #0x26 / #0x27).
  - Pictures: the sprite layout tool\\SprLayout\\guide00 over etc\\guide_bg\\guide_00_BM (page -> sprite set table
    0x00C1AAD4: page 1 the two data posts, pages 3..9 the controller with callout bars, page 2 none).
"""
import argparse, json, os, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_mission, lp1_objectives, lp1_texdec

MSG_BASE = 0x3B6
TITLE = 0x00C1AAFC          # s16[10] message per page (title)
BODY = 0x00C1AB10           # s16[10] (body)
PAGE_SET = 0x00C1AAD4       # s32[10] page -> sprite set (-1 none)
SET_COUNT = 0x00C1AB24      # s32[7] callouts per set
CALLOUTS = 0x00CBCB70       # ptr[10] -> {s32 bar, s16 msg, pad}
BIT_PAGE = [1, 2, 3, 4, 5, 6, 7, 9, 6]   # cMissionBase::globalHints / hintPair 0x009CDD20
DELAY_FRAMES = {2: 90, 9: 30}           # 0x009590D0 state 0 (30 fps units); measured page 2: 3.0 s in game\LP1g
PAGE_ART = {1: "post"}                  # sprite set 0 = the data posts; sets 1..6 = the controller
MSGS = {"back": 0x25, "prev": 0x26, "next": 0x27, "default": 0x28}
LANG_FOLDERS = lp1_objectives.LANGS     # code -> mes_<x> folder


def lines_of(cells):
    """MSG1 cells -> [{"t": text with <Gn> button glyphs, "i": leading spaces}] split at new lines (code 3)"""
    out, cur = [], ""
    for c in cells:
        if isinstance(c, str):
            cur += c
        elif c[0] == 3:
            out.append(cur)
            cur = ""
        elif c[0] == 282:
            cur += "<G%d>" % c[1]
    if cur:
        out.append(cur)
    res = []
    for ln in out:
        ind = len(ln) - len(ln.lstrip(" "))
        res.append(dict(t=" ".join(ln.split()), i=ind))
    while res and not res[-1]["t"]:
        res.pop()
    # LP1 draws every line alike; a paragraph's first line is its heading (the bold line in our card)
    para_start = True
    for r in res:
        if not r["t"]:
            para_start = True
            continue
        r["h"] = 1 if para_start or (r["t"].startswith("<G") and r["i"] == 0) else 0
        para_start = False
    return res


def page_tables(pe):
    def s16(a):
        return struct.unpack("<h", pe.raw(a, 2))[0]

    def s32(a):
        return struct.unpack("<i", pe.raw(a, 4))[0]

    def u32(a):
        return struct.unpack("<I", pe.raw(a, 4))[0]
    counts = [s32(SET_COUNT + 4 * i) for i in range(7)]
    pages = {}
    for p in range(1, 10):
        st = s32(PAGE_SET + 4 * p)
        lst = u32(CALLOUTS + 4 * p)
        calls = []
        if st >= 0 and lst:
            for k in range(counts[st]):
                calls.append(dict(bar=s32(lst + 8 * k), msg=s16(lst + 8 * k + 4)))
        pages[p] = dict(title=s16(TITLE + 2 * p), body=s16(BODY + 2 * p), set=st, callouts=calls)
    return pages


# ---------------------------------------------------------------- art
def png_bytes(w, h, rgba):
    raw = b"".join(b"\0" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def components(w, h, rgba, thr=8):
    """8-connected pieces of the atlas with alpha > thr: [(x0, y0, x1, y1, pixel list)]"""
    seen = bytearray(w * h)
    out = []
    for start in range(w * h):
        if seen[start] or rgba[start * 4 + 3] <= thr:
            continue
        stack, px = [start], []
        seen[start] = 1
        while stack:
            i = stack.pop()
            px.append(i)
            x, y = i % w, i // w
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < w and 0 <= ny < h:
                        j = ny * w + nx
                        if not seen[j] and rgba[j * 4 + 3] > thr:
                            seen[j] = 1
                            stack.append(j)
        xs = [i % w for i in px]
        ys = [i // w for i in px]
        out.append((min(xs), min(ys), max(xs) + 1, max(ys) + 1, px))
    return out


def crop(w, rgba, pieces, pad=2):
    x0 = min(p[0] for p in pieces) - pad
    y0 = min(p[1] for p in pieces) - pad
    x1 = max(p[2] for p in pieces) + pad
    y1 = max(p[3] for p in pieces) + pad
    cw, ch = x1 - x0, y1 - y0
    out = bytearray(cw * ch * 4)
    for p in pieces:
        for i in p[4]:
            x, y = i % w - x0, i // w - y0
            out[(y * cw + x) * 4:(y * cw + x) * 4 + 4] = rgba[i * 4:i * 4 + 4]
    return cw, ch, out, (x0, y0)


def art(core_arc):
    """the three pictures, cut out of guide_00_BM by their connected pieces (the layout's sprites)"""
    a = mtlib.Arc(core_arc)
    t = next(e.data for e in a.entries if e.name.lower() == "etc\\guide_bg\\guide_00_bm")
    w, h = struct.unpack_from("<HH", t, 0x0C)
    off = struct.unpack_from("<I", t, 0x28)[0]
    rgba = lp1_texdec.decode(t[0x14:0x18], w, h, t[off:])
    comps = [c for c in components(w, h, rgba) if (c[2] - c[0]) * (c[3] - c[1]) > 40]
    # atlas (480 x 632): the controller front (40 < y < 290, x > 140; above it a gradient strip), the activated post with its light (x < 352 or the
    # light above y 390), the plain post (x >= 352, y >= 390); the side views of the pad and the bars are not used
    pad = [c for c in comps if c[3] <= 290 and c[0] >= 140 and c[1] >= 40]
    post_on = [c for c in comps if c[1] >= 285 and c[3] <= 612 and c[0] >= 220 and ((c[0] + c[2]) / 2 < 352 or c[3] < 390)]
    post_off = [c for c in comps if c[1] >= 390 and c[3] <= 612 and (c[0] + c[2]) / 2 >= 352]
    out = {}
    for name, pieces in (("pad", pad), ("post_on", post_on), ("post_off", post_off)):
        if not pieces:
            raise SystemExit("guide_00_BM: no pieces for " + name)
        cw, ch, px, org = crop(w, rgba, pieces)
        out[name] = (cw, ch, px, org)
    return out


# the controller's buttons on pad.png (atlas pixel - crop origin), for the callout lines: glyph -> atlas point
PAD_POINTS = {0: (410, 141), 1: (434, 115), 2: (383, 115), 3: (408, 89), 4: (212, 108)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="lpc folder to write into (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--copy", default=None, help="game copy name, e.g. LP2f (writes game\\<copy>\\nativePC\\lpc)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lpc = a.out or os.path.join(mtlib.ROOT, "game", a.copy or "LP2", "nativePC", "lpc")
    pe = mtlib.PE(mtlib.LP1_EXE)
    tabs = page_tables(pe)
    languages = {}
    for code, folder in LANG_FOLDERS.items():
        path = next((os.path.join(r, folder, "msg_%s_02.msg" % code) for r in lp1_objectives.msg_dirs()
                     if os.path.exists(os.path.join(r, folder, "msg_%s_02.msg" % code))), None)
        if not path:
            continue
        m = lp1_objectives.read_msg(path)

        def cells(i, m=m):
            i += MSG_BASE
            return m[i] if 0 <= i < len(m) else []
        pages = {}
        for p, tb in tabs.items():
            body = lines_of(cells(tb["body"]))
            calls = []
            for c in tb["callouts"]:
                label = lp1_objectives.text_of(cells(c["msg"]))
                glyph = -1   # the button the callout points at: the body heading "<Gn> <label>"
                for ln in body:
                    if ln["t"].endswith(label) and ln["t"].startswith("<G"):
                        glyph = int(ln["t"][2:ln["t"].index(">")])
                        break
                calls.append(dict(label=label, bar=c["bar"], glyph=glyph))
            pages[str(p)] = dict(title=lp1_objectives.text_of(cells(tb["title"])), lines=body, callouts=calls,
                                 art=PAGE_ART.get(p, "pad" if tb["set"] >= 0 else ""),
                                 default_setting=p >= 3)
        extra = {k: " ".join(lines_of(cells(v))[0]["t"].split()) if lines_of(cells(v)) else "" for k, v in MSGS.items()}
        languages[code] = dict(pages=pages, source=os.path.relpath(path, mtlib.ROOT), **extra)
    if "eng" not in languages:
        sys.exit("no msg_eng_02.msg found (LP1 message files)")
    core = next((p for p in (os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2", "core.arc"),
                             os.path.join(lp1_mission.SRC1, "core.arc")) if os.path.exists(p)), None)
    pics = art(core) if core else {}
    points = {}
    if "pad" in pics:
        ox, oy = pics["pad"][3]
        cw, ch = pics["pad"][0], pics["pad"][1]
        points = {str(g): [round((x - ox) / cw, 4), round((y - oy) / ch, 4)] for g, (x, y) in PAD_POINTS.items()}
    out = dict(generated_by="work\\lp1-port\\lp1_hints.py",
               note="Generated from this PC's own LP1 files: never commit. Read by src\\lp1\\lp1_hints.cpp / "
                    "src\\ui\\ui_lp1hint.cpp.",
               bit_page=BIT_PAGE, delay_seconds={str(k): v / 30.0 for k, v in DELAY_FRAMES.items()},
               pictures={k: "lp1hint\\" + k for k in pics}, pad_points=points, languages=languages)
    for p, e in languages["eng"]["pages"].items():
        print("page %s %-44s %2d lines, callouts %s, art %s" % (p, e["title"], len(e["lines"]),
              [(c["label"], c["glyph"]) for c in e["callouts"]], e["art"] or "-"))
    print("languages:", ", ".join(languages), "| pictures:", ", ".join("%s %dx%d" % (k, v[0], v[1]) for k, v in pics.items()))
    if a.dry:
        return
    os.makedirs(os.path.join(lpc, "ui", "lp1hint"), exist_ok=True)
    for k, (cw, ch, px, _) in pics.items():
        # write beside, then replace: a game copy's lpc files can be hard links into game\LP2 (never write through one)
        dst = os.path.join(lpc, "ui", "lp1hint", k + ".png")
        with open(dst + ".new", "wb") as f:
            f.write(png_bytes(cw, ch, px))
        os.replace(dst + ".new", dst)
    dst = os.path.join(lpc, "lp1_hints.json")
    if os.path.exists(dst):
        os.replace(dst, dst + ".bak")
    with open(dst + ".new", "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    os.replace(dst + ".new", dst)
    print("wrote", dst, "and", len(pics), "pictures in", os.path.join(lpc, "ui", "lp1hint"))


if __name__ == "__main__":
    main()
