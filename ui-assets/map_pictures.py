"""Pictures for the maps that have none (Forge10, 2026-12-23; the lead: every map in Construct's map list, taken
automatically, "NO PICTURE YET" in the dev room).

  python map_pictures.py <copy> [key ...] [--force]

Keys: dev (the dev room), lp1_s411 (an LP1 stage), lp2_1_13 (an LP2 chapter). Without keys: the maps named on the
last "ui: construct maps without a picture:" line of game\\<copy>\\LPC.log (the menu writes it whenever Construct's
map screen builds its list). Per map: warp there (door), hide the HUD and the partners (shot.hideHud / hideParty),
free camera at your eye height 1.5 m in front of you looking the way the game camera looked, a door screenshot, then
the middle 16:9 cut, 640 x 360, written to game\\<copy>\\nativePC\\lpc\\ui\\chapters\\<key>.png (tmp + replace: the copies'
files are hard links) and a row in chapters.csv. The menu picks a new picture up the next time the list builds.

The pictures show the player's own game content: never commit them (game\\ is outside git). Pictures already there
are skipped unless --force; stops cleanly between maps when work\\STOP exists. Needs a copy in gameplay with the door on.
"""
import csv, os, re, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
sys.path.insert(0, os.path.join(ROOT, "work", "door"))
import door  # noqa: E402
sys.path.append(os.path.join(WORK, "lp1-port"))
import lpcio  # noqa: E402

AGENT = "map_pictures"


def call(copy, *a):
    return door.call(*[str(x) for x in a], instance=copy, agent=AGENT)


def missing_from_log(copy):
    log = os.path.join(ROOT, "game", copy, "LPC.log")
    last = None
    with open(log, encoding="utf-8", errors="replace") as f:
        for line in f:
            if "construct maps without a picture:" in line:
                last = line
    if not last:
        return None
    return last.split("without a picture:", 1)[1].split()[1:]


def warp_args(key):
    if key == "dev":
        return ["dev"]
    m = re.match(r"lp1_s(\d+)$", key)
    if m:
        return ["lp1", m.group(1)]
    m = re.match(r"lp2_(\d+)_(\d+)$", key)
    if m:
        return ["lp2", str(int(m.group(1))), str(int(m.group(2)))]
    raise ValueError("unknown map key: " + key)


def write_replace(path, data):
    with lpcio.open(path, "wb") as f:
        f.write(data)


def picture(copy, key, out_dir):
    from PIL import Image
    import io
    if key.startswith("lp1_"):
        call(copy, "mission", "demo", "nointro")
    r = call(copy, "warp", *warp_args(key))
    if not r.get("ok"):
        return "warp: %s" % r.get("error", r)
    w = door.wait_load(timeout=90, instance=copy, agent=AGENT)
    if not w.get("ok"):
        return "load: %s" % w.get("error")
    time.sleep(5.0)   # streaming, fades, weather
    call(copy, "write", "shot.hideHud", 1)
    call(copy, "write", "shot.hideParty", 1)
    try:
        p = call(copy, "read", "player")
        call(copy, "freecam", "on")
        time.sleep(0.5)
        c = call(copy, "freecam", "read")
        if not p.get("available") or "pos" not in c:
            return "no player / camera"
        fx, fz = c["target"][0] - c["pos"][0], c["target"][2] - c["pos"][2]
        n = (fx * fx + fz * fz) ** 0.5 or 1.0
        fx, fz = fx / n, fz / n
        px, py, pz = p["pos"]
        eye = (px + fx * 150.0, py + 170.0, pz + fz * 150.0)
        tgt = (eye[0] + fx * 1000.0, eye[1] - 60.0, eye[2] + fz * 1000.0)
        call(copy, "freecam", "pose", *["%.1f" % v for v in eye + tgt])
        time.sleep(2.0)
        s = call(copy, "shot")
        if not s.get("ok"):
            return "shot: %s" % s.get("error")
        f = s["file"]
        for _ in range(40):
            if os.path.exists(f) and os.path.getsize(f) > 0:
                break
            time.sleep(0.25)
        time.sleep(0.7)
        im = Image.open(f).convert("RGB")
        W, H = im.size
        cw = min(W, H * 16 // 9)
        ch = cw * 9 // 16
        x0, y0 = (W - cw) // 2, (H - ch) // 2
        im = im.crop((x0, y0, x0 + cw, y0 + ch)).resize((640, 360), Image.LANCZOS)
        from PIL import ImageStat
        spread = ImageStat.Stat(im.convert("L")).stddev[0]
        if spread < 14.0:   # one flat colour: the map drew no scenery here (s411 on 12-23: plain grey)
            return "the picture is nearly one flat colour (spread %.1f): no scenery drawn? not written" % spread
        b = io.BytesIO()
        im.save(b, "PNG")
        write_replace(os.path.join(out_dir, key + ".png"), b.getvalue())
        return ""
    finally:
        call(copy, "freecam", "off")
        call(copy, "write", "shot.hideHud", 0)
        call(copy, "write", "shot.hideParty", 0)


def add_csv_rows(out_dir, keys):
    path = os.path.join(out_dir, "chapters.csv")
    rows = []
    if os.path.exists(path):
        with open(path, newline="", encoding="utf-8") as f:
            rows = list(csv.reader(f))
    have = {r[0] for r in rows if r}
    for k in keys:
        if k not in have:
            rows.append([k, k, "map_pictures.py: in-game screenshot at the spawn", "640", "360", "screenshot"])
    import io
    b = io.StringIO()
    csv.writer(b, lineterminator="\n").writerows(rows)
    write_replace(path, b.getvalue().encode("utf-8"))


def main(argv):
    force = "--force" in argv
    args = [a for a in argv if not a.startswith("--")]
    if not args:
        print(__doc__)
        return 2
    copy, keys = args[0], args[1:]
    if not keys:
        keys = missing_from_log(copy)
        if keys is None:
            print("no 'construct maps without a picture' line in LPC.log yet: open Construct's map screen once, or name the keys")
            return 2
    out_dir = os.path.join(ROOT, "game", copy, "nativePC", "lpc", "ui", "chapters")
    os.makedirs(out_dir, exist_ok=True)
    done, failed = [], []
    for k in keys:
        if os.path.exists(os.path.join(ROOT, "work", "STOP")):
            print("STOP file: stopping before", k)
            break
        if not force and os.path.exists(os.path.join(out_dir, k + ".png")):
            print(k, "already there")
            continue
        t0 = time.time()
        why = picture(copy, k, out_dir)
        print(k, "ok" if not why else "FAILED: " + why, "(%.0f s)" % (time.time() - t0), flush=True)
        (failed if why else done).append(k)
    if done:
        add_csv_rows(out_dir, done)
    print("pictures written: %d, failed: %d %s" % (len(done), len(failed), " ".join(failed)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
