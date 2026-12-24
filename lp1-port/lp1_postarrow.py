r"""LP1's HUD arrow to the next data post (PostArrow, 2026-12-23): data + picture for our HUD. Stdlib only.

    python lp1_postarrow.py [--out <copy>\nativePC\lpc] [--copy LP2f] [--dry]

Reads the player's own LP1 files (source-files\LP1 or game\LP1ref: the stage packs' rObjSet, ZZPack2\core.arc), read
only, and writes generated files (never in git: LP1 data / art):
  lpc\lp1_postarrow.json           per LP1 stage: its mission and every data post (uOm7100) of the stage's LP1 pack with
                                   LP1's own number (userData[1]) and position; LP1's rule constants
  lpc\ui\lp1\cockpit\post_arrow.png  LP1's arrow sprite (rSprAnm etc\cockpit\interf_01 sprite 103 over interf_01_BM:
                                   16 x 104, the double chevron at the top end, anchor = bottom centre)
Read by src\ui\ui_postarrow.cpp (rule) and src\ui\ui_hud.cpp (drawing, compass strip).

What LP1 does (LostPlanetDX10.exe; notes\lp1-rules\ui-hud.md "Arrow to the next data post"):
  uIdCockpit00 update 0x0094C860 -> 0x0094C740 on the post list [0x00CD2EF4] + 0x1F0 (16 slots at +0x28):
  getLastTakenPost 0x009A3FA0 = the highest userData[1] of the posts that are taken by the players (mExecFlag +0x17E0
  and mNowOccupiesPlayer +0x17E8 == 0) within 100 m (3D) of you; getDataPostPos 0x009A4090 = the post whose number is
  that + 1 (any distance, taken or not). Off in mission 0, in s401 / s402 and online ([0x00CD3000] + 0xCC24 bit 1).
  Layout tool\SprLayout\cockpit01 element 109_mokutekichi: sprite 103, colour bytes 30 DC E0 FF (B G R A: yellow
  224, 220, 48), placed at the radar centre (1112, 136) of 1280 x 720, angle +8 (0..0xFFF, counter-clockwise; up =
  the camera's forward), alpha +8 / -8 a frame (0x70F1) up to 0xE0. Our post numbers differ: lp1_osf.py renumbers the
  posts 0..n-1 per converted stage (LP2 indexes its respawn table with them), so LP1's numbers come from here.
"""
import argparse, hashlib, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_texdec, lp1_hints

SPRITE = 103                    # cockpit01 109_mokutekichi sprId
COLOR = (224, 220, 48)          # its colour (B G R A bytes 30 DC E0 FF)
ALPHA_MAX = 0xE0
STEP = 8                        # alpha a frame (LP1: per update; we fade by time at 60 frames a second)
RADIUS_M = 100.0                # getLastTakenPost: 1e8 cm^2
SKIP_STAGES = {"s401", "s402"}  # 0x0094C860: (stage word >> 8 & 0xFFF) - 0x401 < 2


def stage_rows():
    import qa_inventory
    return qa_inventory.stage_list()          # [(stage, "MissionNN")]


def stage_posts(stage):
    """LP1's data posts of the stage's packs (the boss packs repeat the area's ObjSet byte for byte)"""
    import qa_inventory, lp1_osf
    seen, out = set(), []
    for p in qa_inventory.pack_names(stage):
        path = os.path.join(lp1_osf.SRC1, p + ".arc")
        if not os.path.exists(path):
            continue
        for e in mtlib.Arc(path).entries:
            if e.type != mtlib.lp1_type_id("rObjSet"):
                continue
            h = hashlib.md5(e.data).hexdigest()
            if h in seen:
                continue
            seen.add(h)
            for r in lp1_osf.read_lp1_osf(e.data)["Om"]:
                if lp1_osf.name_of(r["cls"]) == "uOm7100":
                    out.append(dict(n=r["userData"][1], pos=[round(v, 1) for v in r["pos"]]))
    return out


def sprite_rect(core):
    """rSprAnm etc\\cockpit\\interf_01: u32 magic, u16 sprites, u16 16; 16 x 8 bytes; per sprite u32 frames +
    20-byte frames (+0 x, +1 y low bytes, +2 / +3 s8 anchor offset, +8 u16 w / h, +14 bits 0-1 x / 256, 2-3 y / 256)"""
    a = mtlib.Arc(core)
    d = {e.name.lower(): e.data for e in a.entries}
    P = d["etc\\cockpit\\interf_01"]
    n = struct.unpack_from("<H", P, 4)[0]
    o = 8 + 16 * 8
    for i in range(n):
        f = struct.unpack_from("<I", P, o)[0]
        o += 4
        fr = P[o:o + 20]
        o += 20 * f
        if i == SPRITE:
            hi = struct.unpack_from("<H", fr, 14)[0]
            w, h = struct.unpack_from("<HH", fr, 8)
            dx, dy = struct.unpack_from("<bb", fr, 2)
            return d, dict(x=fr[0] + (hi & 3) * 256, y=fr[1] + ((hi >> 2) & 3) * 256, w=w, h=h, dx=dx, dy=dy)
    raise SystemExit("interf_01: no sprite %d" % SPRITE)


def picture(core):
    d, r = sprite_rect(core)
    t = d["etc\\cockpit\\interf_01_bm"]
    w, h = struct.unpack_from("<HH", t, 0x0C)
    off = struct.unpack_from("<I", t, 0x28)[0]
    rgba = lp1_texdec.decode(t[0x14:0x18], w, h, t[off:])
    out = bytearray()
    for y in range(r["y"], r["y"] + r["h"]):
        out += rgba[(y * w + r["x"]) * 4:(y * w + r["x"] + r["w"]) * 4]
    return r, bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None, help="lpc folder to write into (default game\\LP2\\nativePC\\lpc)")
    ap.add_argument("--copy", default=None, help="game copy name, e.g. LP2f (writes game\\<copy>\\nativePC\\lpc)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    lpc = a.out or os.path.join(mtlib.ROOT, "game", a.copy or "LP2", "nativePC", "lpc")
    stages = {}
    for st, mis in stage_rows():
        m = int(mis[7:9]) if mis.startswith("Mission") else -1
        posts = stage_posts(st)
        nums = {p["n"] for p in posts}
        shows = m != 0 and st not in SKIP_STAGES and any(p["n"] + 1 in nums for p in posts)
        stages[st] = dict(mission=m, arrow=bool(m != 0 and st not in SKIP_STAGES), posts=posts)
        print("%-5s mission %2d  posts %-22s %s" % (st, m, sorted(nums),
              "arrow possible" if shows else ("off (rule)" if not stages[st]["arrow"] else "no next number")))
    core = next((p for p in (os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2", "core.arc"),
                             os.path.join(mtlib.ROOT, "source-files", "LP1", "core.arc")) if os.path.exists(p)), None)
    if not core:
        sys.exit("no LP1 core.arc")
    rect, px = picture(core)
    out = dict(generated_by="work\\lp1-port\\lp1_postarrow.py",
               note="Generated from this PC's own LP1 files: never commit. Read by src\\ui\\ui_postarrow.cpp.",
               radius_m=RADIUS_M, alpha_max=ALPHA_MAX / 255.0, fade_per_s=STEP * 60 / 255.0,
               color=list(COLOR), picture="lp1\\cockpit\\post_arrow.png",
               sprite=dict(w=rect["w"], h=rect["h"], anchor=[-rect["dx"], -rect["dy"]], radar=[1112, 136]),
               stages=stages)
    print("sprite %d: %s" % (SPRITE, rect))
    if a.dry:
        return
    os.makedirs(os.path.join(lpc, "ui", "lp1", "cockpit"), exist_ok=True)
    # write beside, then replace: a game copy's lpc files can be hard links into game\LP2 (never write through one)
    dst = os.path.join(lpc, "ui", "lp1", "cockpit", "post_arrow.png")
    with open(dst + ".new", "wb") as f:
        f.write(lp1_hints.png_bytes(rect["w"], rect["h"], px))
    if os.path.exists(dst):
        os.remove(dst)
    os.replace(dst + ".new", dst)
    dst = os.path.join(lpc, "lp1_postarrow.json")
    with open(dst + ".new", "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1)
    if os.path.exists(dst):
        os.remove(dst)
    os.replace(dst + ".new", dst)
    print("wrote", dst)


if __name__ == "__main__":
    main()
