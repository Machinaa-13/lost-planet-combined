r"""QA (Thermal, job 07 follow-up 6): LP1's real object mask textures (_MM) for shared unit classes where LP2 ships a
flat-white 8x8 placeholder. Read-only on LP1/LP2 data; writes new files only.

python qa_objmask.py [--out <game>\nativePC\lpc] [--dry]

For every unit class our LP1 ObjSets place (units and held weapons, all 37 stages):
  LP2 textures = the class's autoArc archive (or aPowerOn for the always-resident classes) entries named *_MM*
  placeholder  = an LP2 _MM texture of <= 64 bytes whose only block is white (LP2 does this for 610 of 833 object masks)
  LP1 original = the same texture name in LP1's mission packs (m*.arc), > 64 bytes
Each pair -> lpc\objmask\<LP2 path>.tex (lp1_tex.convert) and a line in lpc\redirect_lp1_objmasks.txt:
  rTexture <TAB> <LP2 path> <TAB> lpc\objmask\<LP2 path>
The model asks for its textures cache-only (0x80); the DLL turns redirected requests into file loads.
"""
import argparse, collections, glob, json, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import mtlib, lp1_tex
sys.path.insert(0, os.path.join(mtlib.ROOT, "tools", "osf")); import osf
B = chr(92)
SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
STEAM2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")   # BuildAll 2026-12-04: was hard-coded D:\...; lead 2026-11-04: never read D:\Steam (house rule); the test install has the same files
GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")


def placed_classes(lpc):
    out = collections.Counter()
    for f in glob.glob(os.path.join(lpc, "s*", "ObjSet_lp1.osf")):
        j = osf.to_json(open(f, "rb").read())
        for k in osf.KINDS:
            for r in j["sets"][k]:
                out[str(r["unit"]["class"])] += 1
                for a in ("rightArm", "leftArm", "rightShoulder", "leftShoulder"):
                    if isinstance(r.get(a), dict) and r[a].get("enable"):
                        out[str(r[a]["class"])] += 1
    return out


def is_placeholder(d):
    if len(d) > 64 or d[:4] != b"TEX\0":
        return False
    off = struct.unpack_from("<I", d, 0x14)[0]
    blk = d[off:off + 8]
    return len(blk) == 8 and blk[:4] == b"\xff\xff\xff\xff"


MIN_LP1 = 512          # LP1 masks of a few blocks (112-244 bytes) are placeholders too


def lp1_flat(d):
    """LP1 TEX whose first mip is one repeated DXT1 block (a flat mask)."""
    off = struct.unpack_from("<I", d, 0x28)[0]
    w, h = struct.unpack_from("<HH", d, 0x0C)
    n = max(1, w // 4) * max(1, h // 4)
    bs = 8 if d[0x14:0x18] == b"DXT1" else 16
    first = d[off:off + bs]
    return all(d[off + i * bs:off + (i + 1) * bs] == first for i in range(min(n, 256)))


def lp2_size(d):
    a, b = struct.unpack_from("<II", d, 8)
    return ((a >> 17) & 0x1FFF, b & 0x1FFF)


def ents_bm(src, c, pw_tex):
    """LP2 colour textures (_BM) of the class: name -> (w, h)."""
    out = {}
    if os.path.exists(src) and os.path.getsize(src) > 8:
        for e in mtlib.Arc(src).entries:
            if e.type == mtlib.type_id("rTexture") and "_bm" in e.name.lower():
                out[e.name.lower()] = lp2_size(e.data)
    else:
        stem = c[1:].lower()
        for n, e in pw_tex.items():
            if "_bm" in n and (B + stem + B) in n:
                out[n] = lp2_size(e.data)
    return out


def same_model(mm_name, lp2_bm, lp1_bm):
    """The LP2 texture set is LP1's (so LP1's mask fits the UVs): every LP2 _BM in the mask's folder exists in LP1
    under the same name with the same size, and there is at least one."""
    folder = mm_name.lower().rsplit(B, 1)[0] + B
    bms = {n: wh for n, wh in lp2_bm.items() if n.startswith(folder)}
    if not bms:
        return False
    return all(lp1_bm.get(n) == wh for n, wh in bms.items())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    classes = placed_classes(a.out)
    # LP1 textures by name (first copy wins)
    lp1 = {}
    for f in sorted(glob.glob(os.path.join(SRC1, "m*.arc"))) + sorted(glob.glob(os.path.join(SRC1, "s*.arc"))):
        for e in mtlib.Arc(f).entries:
            if e.type == mtlib.lp1_type_id("rTexture") and "_mm" in e.name.lower() and e.name.lower().startswith("model" + B):
                lp1.setdefault(e.name.lower(), (e.name, e.data))
    lp1_bm = {}
    for f in sorted(glob.glob(os.path.join(SRC1, "m*.arc"))):
        for e in mtlib.Arc(f).entries:
            if e.type == mtlib.lp1_type_id("rTexture") and "_bm" in e.name.lower() and e.name.lower().startswith("model" + B):
                lp1_bm.setdefault(e.name.lower(), struct.unpack_from("<HH", e.data, 0x0C))
    pw = mtlib.Arc(os.path.join(STEAM2, "arcXmlTmpPC", "aPowerOn.arc"))
    pw_tex = {e.name.lower(): e for e in pw.entries if e.type == mtlib.type_id("rTexture")}
    report, lines, files = [], [], []
    for c in sorted(classes, key=str.lower):
        src = os.path.join(STEAM2, "arcLp2Xml", "autoArc", c + ".arc")
        ents = []
        if os.path.exists(src) and os.path.getsize(src) > 8:
            ents = [e for e in mtlib.Arc(src).entries if e.type == mtlib.type_id("rTexture") and "_mm" in e.name.lower()]
        else:   # always-resident class: its textures live in aPowerOn under model\<cat>\<name>\
            stem = c[1:].lower()
            ents = [e for n, e in pw_tex.items() if "_mm" in n and (B + stem + B) in n]
        ents_all = ents_bm(src, c, pw_tex)
        for e in ents:
            ph = is_placeholder(e.data)
            l1 = lp1.get(e.name.lower())
            row = dict(cls=c, placements=classes[c], lp2=e.name, lp2_bytes=len(e.data), placeholder=ph,
                       lp1_bytes=len(l1[1]) if l1 else None)
            same = same_model(e.name, ents_all, lp1_bm) if ph and l1 else None
            row["same_model"] = same
            if ph and l1 and len(l1[1]) > MIN_LP1 and not lp1_flat(l1[1]) and same:
                data, info = lp1_tex.convert(l1[1], l1[0])
                rel = "lpc" + B + "objmask" + B + e.name
                if not a.dry:
                    p = os.path.join(a.out, "objmask", e.name + ".tex")      # (was ROOT\game\LP2: ignored --out)
                    os.makedirs(os.path.dirname(p), exist_ok=True)
                    with open(p + ".tmp", "wb") as fh:
                        fh.write(data)
                    os.replace(p + ".tmp", p)
                line = "rTexture\t%s\t%s" % (e.name, rel)
                if not (os.path.exists(src) and os.path.getsize(src) > 8):
                    # always-resident class (global list, aPowerOn): its model loads at boot (scene aLogo), outside
                    # RedirectScene, so the line gets the every-scene column '*' (LPC.log 2026-11-01: wp43 x3,
                    # wp44, om8639 'not redirected (scene alogo out of scope)'). This also reaches LP2's own maps.
                    line += "\t*"
                if line not in lines:      # several classes can share one mask (uAk09 / uAk89)
                    lines.append(line)
                files.append(rel)
                row["converted"] = dict(rel=rel, w=info.get("w"), h=info.get("h"), lp2_format=info.get("lp2_format"))
            report.append(row)
    head = [r"# LP1 object masks (_MM) for shared unit classes where LP2 ships a flat-white 8x8 placeholder (Thermal,",
            "# work" + B + "lp1-port" + B + "qa_objmask.py). Same for every LP1 stage; scope = RedirectScene (aArea_1_08) like the other tables.",
            "# Add to LPC.ini [LP1Test] Redirect=...;lpc" + B + "redirect_lp1_objmasks.txt"]
    if not a.dry:
        with open(os.path.join(a.out, "redirect_lp1_objmasks.txt"), "wb") as fh:
            fh.write(("\r\n".join(head + lines) + "\r\n").encode())
        import qa_objfmt                                    # Shell 2026-11-04: keep qa_objfmt.py's block (car textures)
        qa_objfmt.append_block(a.out, qa_objfmt.objfmt_lines(a.out))
        json.dump(report, open(os.path.join(a.out, "objmask", "objmask_report.json"), "w"), indent=1)
    conv = [r for r in report if r.get("converted")]
    ph = [r for r in report if r["placeholder"]]
    print("classes placed:", len(classes), "| LP2 mask textures checked:", len(report), "| placeholders:", len(ph),
          "| with a real LP1 mask -> converted:", len(conv), "classes:", len({r["cls"] for r in conv}))
    for r in conv:
        print("  %-9s %4d placements  %s  LP1 %d bytes -> %s" % (r["cls"], r["placements"], r["lp2"], r["lp1_bytes"], r["converted"]["rel"]))
    print("placeholders without an LP1 mask:", sorted({r["cls"] for r in ph if not r.get("converted")}))


if __name__ == "__main__":
    main()
