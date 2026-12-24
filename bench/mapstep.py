"""MAP: one HTML page with every function of LP2 and LP1 as a map by system. Names, addresses and sizes only: no code.
Works offline (all data and script inside the file), on a phone too."""
import collections, datetime, glob, json, os, pathlib, re, shutil, subprocess, tempfile
import tables as T


def pack_game(game, title, ref):
    fs, lib = T.functions(game, ref)
    order = sorted(fs.values())
    systems = sorted({f.system for f in order})
    si = {s: i for i, s in enumerate(systems)}
    da, prev = [], 0
    for f in order:
        da.append(f.address - prev); prev = f.address
    return dict(title=title, systems=systems, lib=lib, da=da, size=[f.size for f in order],
                names="\n".join("" if f.name.startswith("FUN_") else f.name for f in order),
                state="".join(str(T.STATES.index(f.state)) for f in order), sys=[si[f.system] for f in order],
                twin=[f.twin or 0 for f in order]), order


def run(out, ref=None):
    data = {"made": "", "games": {}}
    for game, title in (("LP2", "Lost Planet 2"), ("LP1", "Lost Planet 1")):
        data["games"][game], order = pack_game(game, title, ref)
        c = collections.Counter(f.state for f in order); n = len(order)
        print(f"{game}: {n} functions: " + ", ".join(f"{s} {c[s]} ({100 * c[s] / n:.2f} %)" for s in T.STATES))
        print("  " + ", ".join(f"{k} {v} ({100 * v / n:.1f} %)" for k, v in T.parts(game, ref)))
    data["made"] = "Made %s. Names and numbers only, no game code." % datetime.datetime.now().strftime("%d %b %Y, %H:%M")
    with open(os.path.join(T.HERE, "map_template.html"), encoding="utf-8") as f:
        page = f.read()
    page = page.replace("/*DATA*/", json.dumps(data, separators=(",", ":"), ensure_ascii=False).replace("</", "<\\/"))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write(page)
    os.replace(out + ".tmp", out)
    print("%s  (%.1f MB)" % (out, os.path.getsize(out) / 1e6))
    return out


def pictures(page):
    """each game's overview as one tall picture, phone wide: some phones show an .html file as plain text"""
    exe = next((p for p in glob.glob(r"C:\Program Files*\Microsoft\Edge\Application\msedge.exe")), None)
    if not exe:
        raise SystemExit("Microsoft Edge not found: no pictures")
    prof, made = tempfile.mkdtemp(prefix="bench-edge-"), []
    try:
        for game in ("LP2", "LP1"):
            base = [exe, "--headless", "--disable-gpu", "--hide-scrollbars", "--no-first-run", "--disable-extensions", "--disable-sync",
                    "--force-device-scale-factor=2", "--user-data-dir=" + prof, "--virtual-time-budget=4000"]
            url = pathlib.Path(page).as_uri() + "#pic=" + game
            dom = subprocess.run(base + ["--window-size=430,900", "--dump-dom", url], capture_output=True, timeout=90).stdout.decode("utf-8", "replace")
            m = re.search(r'data-height="(\d+)"', dom)
            if not m:
                raise SystemExit("the page did not finish loading in Edge")
            png = os.path.splitext(page)[0] + "-" + game + ".png"
            subprocess.run(base + ["--window-size=430," + m.group(1), "--screenshot=" + png, url], capture_output=True, timeout=90)
            if not os.path.exists(png):
                raise SystemExit("Edge made no picture")
            made.append(png); print("%s  (%.1f MB)" % (png, os.path.getsize(png) / 1e6))
    finally:
        shutil.rmtree(prof, ignore_errors=True)
    return made
