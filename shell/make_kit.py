"""Builds the tester kit: share\\tester-kit\\ (+ share\\tester-kit.zip) from OUR files only (Kit, 2026-12-04).

    python work\\shell\\make_kit.py [--out <folder>] [--zip] [--dll <dinput8 build folder>] [--xlive <xlive build folder>]
                                    [--bundle-steamless] [--extra <work-relative path> ...]

What goes in (notes\\shell.md "Tester kit"):
  Setup.bat, README.md                       shell\\kit\\ (setup\\Setup.ps1, prepare_exe.ps1, kit.json)
  Setup.exe                                  shell\\kit\\installer\\ (the installer window, built here by its build.bat)
  game-files\\  dinput8.dll LPC.sym LPC.types xlive.dll LPC.ini LPCNet.ini   our DLL build (dev tools on), our xlive.dll
  launcher\\    LostPlanetCombined.exe + .ini (GameDir=game) + required.txt
  python\\      python.org's embeddable Python 3.12.10 (amd64, SHA-256 checked) + numpy, Pillow from this PC's Python 3.12
  lpc\\work\\... lpc\\tools\\xfs, osf            the converters, git-tracked files only (lpc\\ = the project-root layout
                                              mtlib.ROOT expects), plus tools\\xfs / tools\\osf (our code, not in git)
  dev\\door.py, docs\\ (door.md, warp.md, dev-keys.md), LICENSES\\
Never: a Capcom file or anything converted from one (checked: names / extensions / folders, see GUARD below), the
community xlive dummy, Steam's steam_api.dll, the unwrapped exe. Steamless only with --bundle-steamless (licence CC
BY-NC-ND 4.0 allows unmodified non-commercial sharing; default = setup downloads the official release after asking).
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))      # <work>\shell
WORK = os.path.dirname(HERE)
ROOT = os.path.dirname(WORK)
MAIN_ROOT = r"D:\Lost Planet Combined"                 # tools\, share\ live here even when run from a worktree
if not os.path.isdir(os.path.join(ROOT, "tools")):
    ROOT = MAIN_ROOT

PY_ZIP_SHA256 = "4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3"   # python.org sigstore digest
PY_ZIP_URL = "https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip"
STEAMLESS = {"version": "v3.1.0.5", "page": "https://github.com/atom0s/Steamless/releases",
             "url": "https://github.com/atom0s/Steamless/releases/download/v3.1.0.5/Steamless.v3.1.0.5.-.by.atom0s.zip",
             "size_kb": 597}
# work\ folders (git-tracked files) the LP1 build needs; BuildAll's build_all.py can list more in lp1-port\kit_files.txt
WORK_DIRS = ["lp1-port", "motion", "menu-music", "ui-assets", "structure", "xfs", "osf", "py", "door"]
TOOLS_FILES = ["xfs/xfs8.py", "xfs/xfs_convert.py", "osf/osf.py", "osf/osf_classes.csv"]
# GUARD: nothing that looks like game content may enter the kit
BAD_EXT = {".arc", ".tex", ".mod", ".lmt", ".sbc", ".xfs", ".osf", ".wmv", ".xwb", ".xsb", ".xgs", ".sngw", ".spac",
           ".gfx", ".gnd", ".efl", ".hkx", ".rtex", ".sdl", ".asl", ".lnv", ".exe.unpacked.exe", ".bik", ".ogg", ".wav",
           ".png", ".dds", ".jpg"}
BAD_NAMES = {"lp2dx11.exe", "lp2dx9.exe", "lostplanetdx10.exe", "lostplanetdx9.exe", "xlive_dummy.dll", "xlive.pdb",
             "steam_api.dll", "launcher.exe", "lp2dx11.original.exe"}
BAD_DIRS = {"nativepc", "scratch", "crumble_data", "__pycache__", "tests"}
OK_EXE = {"python.exe", "pythonw.exe", "lostplanetcombined.exe", "steamless.exe", "steamless.cli.exe", "setup.exe"}


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def copy(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)


def git_files(wt, sub):
    out = subprocess.run(["git", "-C", wt, "ls-files", "-z", "--", sub], capture_output=True, check=True).stdout
    return [f for f in out.decode().split("\0") if f]


def guard(out):
    bad = []
    for d, dirs, files in os.walk(out):
        rel = os.path.relpath(d, out)
        parts = [p.lower() for p in rel.split(os.sep)]
        inside_py = parts[0] == "python"
        for x in list(dirs):
            if x.lower() in BAD_DIRS and not (inside_py and x.lower() == "tests"):
                bad.append(os.path.join(rel, x) + "\\ (folder)")
        for f in files:
            n = f.lower()
            ext = os.path.splitext(n)[1]
            if n in BAD_NAMES or (ext in BAD_EXT and not inside_py) or n.endswith(".unpacked.exe"):
                bad.append(os.path.join(rel, f))
            elif ext == ".exe" and n not in OK_EXE:
                bad.append(os.path.join(rel, f) + " (unknown exe)")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=os.path.join(MAIN_ROOT, "share", "tester-kit"))
    ap.add_argument("--zip", action="store_true")
    ap.add_argument("--dll", default=os.path.join(WORK, "dll", "build"))
    ap.add_argument("--xlive", default=os.path.join(WORK, "xlive", "build"))
    ap.add_argument("--launcher", default=os.path.join(HERE, "LostPlanetCombined.exe"))
    ap.add_argument("--no-installer", action="store_true",
                    help="leave Setup.exe (the installer window) out; Setup.bat stays either way")
    ap.add_argument("--python-zip", default=os.path.join(MAIN_ROOT, "work", "scratch", "kit", "dl", "python",
                                                          "python-3.12.10-embed-amd64.zip"))
    ap.add_argument("--site", default=os.path.join(os.environ.get("APPDATA", ""), "Python", "Python312", "site-packages"))
    ap.add_argument("--steamless", default=os.path.join(ROOT, "tools", "Steamless"))
    ap.add_argument("--no-steamless", action="store_true",
                    help="leave Steamless out (setup then downloads it after asking). Default: bundled (Chris 2026-12-04)")
    ap.add_argument("--no-download", action="store_true", help="kit.json: setup never downloads Steamless (asks for it)")
    ap.add_argument("--build-script", default=r"work\lp1-port\build_all.py")
    ap.add_argument("--converters", default=WORK, help="the work tree whose git-tracked converters go in (default: this one)")
    ap.add_argument("--build-args", default='["--lp1", "{lp1}", "--lp2", "{lp2}", "--out", "{out}", "--resume"]',
                    help="JSON list; {lp1} {lp2} {out} {setup} are filled in by setup")
    ap.add_argument("--extra", nargs="*", default=[], help="more work-relative paths (git-tracked files)")
    a = ap.parse_args()

    out = os.path.abspath(a.out)
    low = out.lower()
    if "\\steamapps\\" in low or "\\game\\" in low or "source-files" in low:
        sys.exit("refusing to write the kit into %s" % out)
    if os.path.isdir(out):
        if os.listdir(out) and not os.path.exists(os.path.join(out, "KIT.txt")):
            sys.exit("%s exists and is not a kit folder (no KIT.txt): not deleting it" % out)
        # empty it but keep the folder itself (an Explorer window or a shell sitting in it would block removing it)
        for n in os.listdir(out):
            p = os.path.join(out, n)
            shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.remove(p)
    os.makedirs(out, exist_ok=True)
    kit = os.path.join(HERE, "kit")
    t0 = time.time()

    # scripts, docs
    copy(os.path.join(kit, "Setup.bat"), os.path.join(out, "Setup.bat"))
    if not a.no_installer:   # the installer window (shell\kit\installer, built with Windows' own csc.exe)
        inst = os.path.join(kit, "installer")
        r = subprocess.run(["cmd", "/c", os.path.join(inst, "build.bat")], capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(os.path.join(inst, "Setup.exe")):
            sys.exit("installer build failed: " + r.stdout + r.stderr)
        copy(os.path.join(inst, "Setup.exe"), os.path.join(out, "Setup.exe"))
    copy(os.path.join(kit, "README.md"), os.path.join(out, "README.md"))
    for f in ("Setup.ps1", "prepare_exe.ps1", "lp1_check.py"):
        copy(os.path.join(kit, f), os.path.join(out, "setup", f))
    copy(os.path.join(kit, "dev-keys.md"), os.path.join(out, "docs", "dev-keys.md"))
    for f in ("door.md", "warp.md"):
        copy(os.path.join(MAIN_ROOT, "notes", f), os.path.join(out, "docs", f))
    copy(os.path.join(WORK, "door", "door.py"), os.path.join(out, "dev", "door.py"))

    # game files
    gf = os.path.join(out, "game-files")
    for f in ("dinput8.dll", "LPC.sym", "LPC.types"):
        copy(os.path.join(a.dll, f), os.path.join(gf, f))
    copy(os.path.join(a.xlive, "xlive.dll"), os.path.join(gf, "xlive.dll"))
    for f in ("LPC.ini", "LPCNet.ini"):
        copy(os.path.join(kit, f), os.path.join(gf, f))
    if b"LPC xlive.dll" not in open(os.path.join(gf, "xlive.dll"), "rb").read():
        sys.exit("xlive.dll is not ours")
    if b"xlive_dummy.#" in open(os.path.join(gf, "xlive.dll"), "rb").read():
        sys.exit("xlive.dll still has loader forwarders to xlive_dummy.dll: build team/kit's xlive (thunks)")

    # launcher
    ld = os.path.join(out, "launcher")
    copy(a.launcher, os.path.join(ld, "LostPlanetCombined.exe"))
    copy(os.path.join(HERE, "required.txt"), os.path.join(ld, "required.txt"))
    with open(os.path.join(ld, "LostPlanetCombined.ini"), "w", newline="\r\n") as f:
        f.write("[Shell]\n; the game folder, relative to this exe\nGameDir=game\nLP1=1\nArgs=\n")

    # python
    if sha256(a.python_zip) != PY_ZIP_SHA256:
        sys.exit("%s: SHA-256 differs from python.org's %s" % (a.python_zip, PY_ZIP_SHA256))
    pd = os.path.join(out, "python")
    with zipfile.ZipFile(a.python_zip) as z:
        z.extractall(pd)
    with open(os.path.join(pd, "python312._pth"), "w", newline="\r\n") as f:
        f.write("python312.zip\n.\nLib\\site-packages\n..\\lpc\\work\\lp1-port\n")
    sp = os.path.join(pd, "Lib", "site-packages")
    for name in os.listdir(a.site):
        if re.match(r"^(numpy|numpy\.libs|PIL|pillow\.libs|numpy-.*\.dist-info|pillow-.*\.dist-info)$", name):
            src = os.path.join(a.site, name)
            shutil.copytree(src, os.path.join(sp, name),
                            ignore=shutil.ignore_patterns("__pycache__", "tests", "*.pyc", "*.pyi"))
    for need in ("numpy", "PIL"):
        if not os.path.isdir(os.path.join(sp, need)):
            sys.exit("%s not found in %s" % (need, a.site))

    # converters (git-tracked files of this worktree) + tools\xfs, tools\osf
    lpc = os.path.join(out, "lpc")
    n = 0
    cw = os.path.abspath(a.converters)
    listed = os.path.join(cw, "lp1-port", "kit_files.txt")
    extra = list(a.extra)
    if os.path.exists(listed):
        extra += [l.strip() for l in open(listed) if l.strip() and not l.startswith("#")]
    for sub in WORK_DIRS + extra:
        for f in git_files(cw, sub):
            copy(os.path.join(cw, f), os.path.join(lpc, "work", f))
            n += 1
    if not os.path.exists(os.path.join(lpc, "work", "xfs", "xfs8.py")):   # older trees: xfs / osf only in <root>	ools
        for f in TOOLS_FILES:
            copy(os.path.join(ROOT, "tools", f), os.path.join(lpc, "tools", f))
            n += 1

    # Steamless: hashes of the official release's files for setup's check; the files only with --bundle-steamless
    sh = {}
    for d, _, files in os.walk(a.steamless):
        for f in files:
            rel = os.path.relpath(os.path.join(d, f), a.steamless)
            if rel.lower() == "steamless.cli.exe" or (rel.lower().startswith("plugins") and f.lower().endswith(".dll")
                                                       and "example" not in f.lower()):
                sh[rel] = sha256(os.path.join(d, f)).upper()
    if not a.no_steamless:   # unmodified release files (CC BY-NC-ND 4.0) + its licence notice next to them
        shutil.copytree(a.steamless, os.path.join(out, "Steamless"))
        copy(os.path.join(kit, "steamless-LICENSE.txt"), os.path.join(out, "Steamless", "LICENSE.txt"))
    cfg = {"steamless": dict(STEAMLESS, download=not a.no_download, sha256=sh),
           "build": {"script": a.build_script, "args": json.loads(a.build_args)}}
    with open(os.path.join(out, "setup", "kit.json"), "w") as f:
        json.dump(cfg, f, indent=1)

    # licences of what we bundle
    lic = os.path.join(out, "LICENSES")
    os.makedirs(lic)
    copy(os.path.join(pd, "LICENSE.txt"), os.path.join(lic, "Python-LICENSE.txt"))
    for name in os.listdir(sp):
        if name.endswith(".dist-info"):
            for d, _, files in os.walk(os.path.join(sp, name)):
                for f in files:
                    if "licen" in d.lower() or f.upper().startswith(("LICENSE", "COPYING")):
                        copy(os.path.join(d, f), os.path.join(lic, name.split("-")[0] + "-" + f))
    if not a.no_steamless:
        copy(os.path.join(kit, "steamless-LICENSE.txt"), os.path.join(lic, "Steamless-LICENSE.txt"))
    # licence texts of code we ship compiled in or adapted (copies in shell\kit\licenses\, from work\dll\third_party
    # and tools\lp2-mapedit, tools\xlive-steamworks-lp2: the LICENSE files only, nothing else from those repos)
    for f in sorted(os.listdir(os.path.join(kit, "licenses"))):
        copy(os.path.join(kit, "licenses", f), os.path.join(lic, f))
    with open(os.path.join(lic, "THIRD-PARTY.txt"), "w", newline="\r\n") as f:
        f.write("Third-party software in this kit\n================================\n\n"
                "- Python 3.12.10 embeddable package, https://www.python.org (folder python\\).\n"
                "  PSF License Agreement: Python-LICENSE.txt\n"
                "- numpy 2.5.4, https://numpy.org (python\\Lib\\site-packages\\numpy). BSD-3-Clause; the libraries the\n"
                "  wheel bundles (OpenBLAS etc.) are listed in the numpy-*.txt files\n"
                "- Pillow 13.0.0, https://python-pillow.github.io (python\\Lib\\site-packages\\PIL). MIT-CMU: pillow-*.txt\n"
                + ("- Steamless v3.1.0.5 by atom0s, https://github.com/atom0s/Steamless (folder Steamless\\), included\n"
                   "  unmodified. Licence: Creative Commons Attribution-NonCommercial-NoDerivatives 4.0 International\n"
                   "  (http://creativecommons.org/licenses/by-nc-nd/4.0/), see Steamless-LICENSE.txt. Setup uses it to\n"
                   "  remove the SteamStub wrapper from YOUR OWN copy of LP2DX11.exe. Thanks to atom0s.\n"
                   if not a.no_steamless else
                   "- Steamless (atom0s, CC BY-NC-ND 4.0) is NOT included; setup downloads the official release from "
                   "https://github.com/atom0s/Steamless/releases after asking you.\n")
                + "- MinHook by Tsuda Kageyu (with HDE by Vyacheslav Patkov), https://github.com/TsudaKageyu/minhook.\n"
                  "  BSD 2-Clause: MinHook-LICENSE.txt (covers both).\n"
                  "  Compiled into game-files\\dinput8.dll (function hooks into the game).\n"
                  "- Dear ImGui 1.91.9 by Omar Cornut, https://github.com/ocornut/imgui. MIT: DearImGui-LICENSE.txt (its\n"
                  "  bundled stb_truetype / stb_rectpack / stb_textedit by Sean Barrett: public domain or MIT).\n"
                  "  Compiled into game-files\\dinput8.dll (our menus, HUD and the developer overlay).\n"
                  "- lp2-mapedit by FlawedOberron, https://github.com/FlawedOberron/lp2-mapedit. MIT: lp2-mapedit-LICENSE.txt.\n"
                  "  lpc\\work\\lp1-port\\lp1_mopp.py adapts its Havok packfile and MOPP code (tools/hkpack.py,\n"
                  "  tools/lp2mopp.py) to build the LP1 physics floors; our light bake follows its approach.\n"
                  "  Only code is adapted; no file of that repository is included.\n"
                  "- xlive-steamworks-lp2 by FlawedOberron, https://github.com/FlawedOberron/xlive-steamworks-lp2,\n"
                  "  built on xlive-steamworks by sokie\n"
                  "  (https://github.com/sokie/xlive-steamworks). MIT: xlive-steamworks-lp2-LICENSE.txt. Our network log\n"
                  "  (game-files\\dinput8.dll, dev\\netlog.cpp; game-files\\xlive.dll, LPCNet.ini GameNetLog) is adapted from\n"
                  "  its src/mods/gamelog.cpp; our crash / memory reporter takes ideas from its crashlog.cpp.\n"
                  "- game-files\\xlive.dll is built against Valve's Steamworks SDK headers (a Steam backend that this kit\n"
                  "  leaves off: LPCNet.ini Backend=Dummy). steam_api.dll is not included.\n"
                + "\nEverything else is Lost Planet Combined's own code. No Capcom file is in this kit: setup reads them "
                  "from your own Steam installs.\n")

    sha = subprocess.run(["git", "-C", WORK, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    csha = subprocess.run(["git", "-C", cw, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "-C", WORK, "status", "--porcelain", "--untracked-files=no"], capture_output=True,
                           text=True).stdout.strip()
    bad = guard(out)
    if bad:
        sys.exit("GUARD: game-like files in the kit, not packed:\n  " + "\n  ".join(bad[:40]))
    files = []
    for d, _, fs in os.walk(out):
        for f in fs:
            p = os.path.join(d, f)
            files.append((os.path.relpath(p, out), os.path.getsize(p)))
    total = sum(s for _, s in files)
    with open(os.path.join(out, "KIT.txt"), "w", newline="\r\n") as f:
        f.write("Lost Planet Combined tester kit\nbuilt %s from %s%s (work tree %s)\n%d files, %.1f MB\n"
                "converters from %s (%s)\ndinput8.dll sha256 %s\nxlive.dll sha256 %s\n" % (
                    time.strftime("%Y-%m-%d %H:%M"), sha, " +dirty" if dirty else "", WORK, len(files), total / 1e6,
                    csha, cw,
                    sha256(os.path.join(gf, "dinput8.dll")), sha256(os.path.join(gf, "xlive.dll"))))
    print("kit: %s  %d files, %.1f MB, %d converter files, %.0f s" % (out, len(files), total / 1e6, n, time.time() - t0))
    if a.zip:
        zp = out.rstrip("\\/") + ".zip"
        if os.path.exists(zp):
            os.remove(zp)
        with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for d, _, fs in os.walk(out):
                for f in fs:
                    p = os.path.join(d, f)
                    z.write(p, os.path.join(os.path.basename(out), os.path.relpath(p, out)))
        print("zip: %s  %.1f MB" % (zp, os.path.getsize(zp) / 1e6))


if __name__ == "__main__":
    main()
