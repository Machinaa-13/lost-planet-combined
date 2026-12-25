"""install.py's xlive step (XliveSetup, 2026-12-24): our xlive.dll into the target when xlive\\src changed.

merge\\install.py used to install only dinput8.dll, so game\\LP2 kept the 2026-10-31 xlive.dll (0.1.0) while main's
xlive changed (built-in offline layer, co-op sync, drop detection, save folder for copies, co-op status). This step:
  plan    changed = no xlive record in the target's install record, xlive\\src / build.bat differ since it, or the
          installed xlive.dll has no LPCNET_FEATURES tag (older than 0.2.0). Checks, also in the dry run:
            - xlive_dummy.dll is in the target and [Net] Dummy isn't 0: the dummy keeps answering the profile, so the
              save stays Documents\\CAPCOM\\LOST PLANET 2\\Player1 (without it our built-in layer would call the
              profile "LPC": another folder, the save would look lost)
            - game\\LP2: LPCNet.ini has no SaveRoot / ProfileName (those are for test copies); Backend is left as it is
            - the installed xlive.dll is ours ("LPC xlive.dll") and the save folder's files (name, size, time)
  build   <wt>\\xlive\\build.bat (the worktree install.py already checked out at main) -> <wt>\\xlive\\build\\xlive.dll
          with the LPCNET_FEATURES tag. The game folder and the Steamworks SDK are the main checkout's (found in the plan,
          handed over as LPC_GAME_DIR / LPC_STEAM_SDK), wherever the worktree lies. The log says "Steam backend: real"
          or STUB ONLY; a stub never replaces an xlive.dll with the real one (plan and install both refuse)
  install target not running; the save folder copied aside first (read only: work\\scratch\\install\\<id>\\save-before);
          the old xlive.dll renamed to xlive.dll.bak-<time>; the new one written as a new file; game\\lpc-xlive\\
          gets it too (saveguard.py: what the test copies use); afterwards the save folder must be byte-identical
          LPCNet.ini is not changed; a copy is kept as LPCNet.ini.bak-<same time>
  restore python work\\merge\\xlive_step.py restore [LP2]: the newest xlive.dll.bak-* (and its LPCNet.ini.bak-*)
          back in place; the newer xlive.dll stays as xlive.dll.rejected-<time>; the save folder checked again
Backend stays as it is. Backend=Steam is a separate step the lead asks Chris about (Steam shows "playing Spacewar").
"""
import datetime
import hashlib
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "xlive", "tools"))
import mergelib as ml  # noqa: E402
import saveguard  # noqa: E402
import xlive_paths  # noqa: E402

SRC_PATHS = ("xlive/src", "xlive/build.bat")


def save_dir(target):
    """The folder the target's game keeps its save + config.ini in (a test copy: its SaveRoot)."""
    g = os.path.join(ml.GAME, target)
    sr = saveguard.ini_get(os.path.join(g, "LPCNet.ini"), "Net", "SaveRoot")
    if sr:
        base = sr if len(sr) > 1 and sr[1] == ":" else os.path.join(g, sr)
        return os.path.join(base, "CAPCOM", "LOST PLANET 2")
    return saveguard.LP2_SAVES


def save_files(d):
    out = {}
    for dp, dns, fns in os.walk(d):
        if os.path.relpath(dp, d).count(os.sep) >= 1:
            dns[:] = []
        for f in fns:
            p = os.path.join(dp, f)
            try:
                b = open(p, "rb").read()
                out[os.path.relpath(p, d)] = (len(b), hashlib.sha1(b).hexdigest(), os.path.getmtime(p))
            except OSError:
                pass
    return out


def paths():
    """{"game": (folder, why not), "sdk": (folder, why not)} for the build, looked for from the main checkout"""
    return {k: xlive_paths.find(k, os.path.join(ml.WORK, "xlive")) for k in ("game", "sdk")}


def steam_losers(target, dll=None):
    """The files this step replaces that have the real Steam backend, when dll (None = a build without the SDK) hasn't."""
    files = [os.path.join(ml.GAME, target, "xlive.dll")] + ([saveguard.XLIVE_STORE] if target == "LP2" else [])
    return [os.path.relpath(f, ml.GAME) for f in files if saveguard.loses_steam(dll or "", f)]


def plan(target, main, rec, wt=None):
    """(changed, why, problems, lines). problems = reasons the install must not happen."""
    g = os.path.join(ml.GAME, target)
    xl = os.path.join(g, "xlive.dll")
    net = os.path.join(g, "LPCNet.ini")
    lines, problems = [], []
    feats = saveguard.xlive_features(xl)
    try:
        ours = b"LPC xlive.dll" in open(xl, "rb").read()
    except OSError:
        ours = False
    if not os.path.exists(xl):
        problems.append("game\\%s\\xlive.dll is missing" % target)
    elif not ours:
        problems.append("game\\%s\\xlive.dll is not ours (no 'LPC xlive.dll'): not replacing it" % target)
    lines.append("installed xlive.dll: %s" % (("version " + feats.split(";")[0] + ", " + feats) if feats
                                               else ("ours, older than 0.2.0 (no feature tag)" if ours else "not ours")))
    dummy = os.path.exists(os.path.join(g, "xlive_dummy.dll"))
    dummy_on = (saveguard.ini_get(net, "Net", "Dummy") or "1").strip() != "0"
    backend = saveguard.ini_get(net, "Net", "Backend") or "Dummy"
    sr = saveguard.ini_get(net, "Net", "SaveRoot")
    prof = saveguard.ini_get(net, "Net", "ProfileName")
    lines.append("LPCNet.ini: Backend=%s (left as it is), Dummy=%s, SaveRoot=%s, ProfileName=%s; xlive_dummy.dll %s" % (
        backend, "1" if dummy_on else "0", sr or "-", prof or "-", "present" if dummy else "MISSING"))
    if target == "LP2":
        if sr or prof:
            problems.append("game\\LP2's LPCNet.ini has SaveRoot/ProfileName (test-copy keys): Chris's save would move")
        if not (dummy and dummy_on):
            problems.append("xlive_dummy.dll missing or [Net] Dummy=0 in game\\LP2: the profile would be 'LPC', not "
                            "'Player1' (Chris's save folder)")
        else:
            lines.append("profile: xlive_dummy.dll answers it as before -> save stays in %s\\Player1" % saveguard.LP2_SAVES)
    where = paths()
    if where["game"][0]:
        lines.append("game folder for the build: %s" % where["game"][0])
    else:
        problems.append("the build doesn't find the game folder: %s" % where["game"][1])
    if where["sdk"][0]:
        lines.append("Steam backend: real (Steamworks SDK in %s)" % where["sdk"][0])
    else:
        lines.append("*** Steam backend: STUB ONLY: %s ***" % where["sdk"][1])
        lost = steam_losers(target)
        if lost:
            problems.append("the new xlive.dll would have no Steam backend (%s), the one in %s has the real one" % (
                where["sdk"][1], " and ".join("game\\" + f for f in lost)))
        elif backend.lower() == "steam":
            problems.append("LPCNet.ini says Backend=Steam, the new xlive.dll would have no Steam backend")
    d = save_dir(target)
    files = save_files(d)
    lines.append("save folder %s: %s" % (d, ", ".join("%s (%d B, %s)" % (k, v[0], datetime.datetime.fromtimestamp(
        v[2]).strftime("%m-%d %H:%M")) for k, v in sorted(files.items())) or "empty"))
    last = rec.get("xlive_main")
    if not feats:
        changed, why = True, "the installed xlive.dll is older than 0.2.0"
    elif not last:
        changed, why = True, "no xlive record yet"
    else:
        diff = ml.git(ml.WORK, "diff", "--name-only", last, main, "--", *SRC_PATHS).split()
        changed, why = bool(diff), ("%d file(s) changed since %s" % (len(diff), last[:7]) if diff
                                     else "unchanged since %s" % last[:7])
    return changed, why, problems, lines


def build(wt, log):
    env = dict(os.environ)
    for k, var in (("game", "LPC_GAME_DIR"), ("sdk", "LPC_STEAM_SDK")):
        d, why = paths()[k]
        if d:
            env[var] = d
        elif k == "game" or env.get(var):
            return None, "xlive not built: " + why
    r = subprocess.run(["cmd", "/c", os.path.join(wt, "xlive", "build.bat")], cwd=os.path.join(wt, "xlive"), env=env,
                       capture_output=True, text=True, errors="replace")
    with open(log, "w", encoding="utf-8") as f:
        f.write((r.stdout or "") + (r.stderr or ""))
    dll = os.path.join(wt, "xlive", "build", "xlive.dll")
    if r.returncode != 0 or not os.path.exists(dll):
        return None, "xlive build FAILED (exit %d, %s)" % (r.returncode, log)
    if not saveguard.has_saveroot(dll):
        return None, "built xlive.dll has no LPCNET_FEATURES tag (%s)" % dll
    return dll, "xlive build ok (%s)\n  %s" % (saveguard.xlive_features(dll), "Steam backend: real" if
                                              saveguard.steam_backend(dll) == "real" else
                                              "*** Steam backend: STUB ONLY: this xlive.dll can't do Backend=Steam ***")


def install(target, dll, out_dir, say):
    """True when installed and the save folder is unchanged. A DLL without the Steam backend never replaces one with it."""
    g = os.path.join(ml.GAME, target)
    lost = steam_losers(target, dll)
    if lost:
        say("  REFUSED: the new xlive.dll has only a stub of the Steam backend, %s has the real one: nothing replaced" %
            " and ".join("game\\" + f for f in lost))
        return False
    d = save_dir(target)
    before = save_files(d)
    aside = os.path.join(out_dir, "save-before")
    if os.path.isdir(d):
        shutil.copytree(d, aside)      # read only on the save
        say("  save folder copied aside: %s (%d file(s))" % (aside, len(before)))
    xl = os.path.join(g, "xlive.dll")
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    bak = xl + ".bak-" + stamp
    net = os.path.join(g, "LPCNet.ini")
    if os.path.exists(net):            # not changed by this step; kept beside it so restore can put both back
        shutil.copy2(net, net + ".bak-" + stamp)
        say("  LPCNet.ini copied to LPCNet.ini.bak-%s (unchanged)" % stamp)
    if os.path.exists(xl):
        os.replace(xl, bak)            # the old file keeps living under its new name
        say("  old xlive.dll kept as %s" % os.path.basename(bak))
    saveguard.put_copy(dll, xl)
    say("  xlive.dll %s installed into game\\%s" % (saveguard.xlive_features(xl).split(";")[0], target))
    if target == "LP2":
        saveguard.put_copy(dll, saveguard.XLIVE_STORE)
        say("  also %s (the test copies' xlive.dll)" % saveguard.XLIVE_STORE)
    after = save_files(d)
    same = {k: v[:2] for k, v in before.items()} == {k: v[:2] for k, v in after.items()}
    say("  save check: %s" % ("the save folder is byte-identical" if same else "THE SAVE FOLDER CHANGED during the install"))
    return same


def restore(target, say=print):
    """Back to the xlive.dll (and LPCNet.ini) the last --xlive install replaced: the current xlive.dll stays as
    xlive.dll.rejected-<time>, nothing is deleted. The game must not run."""
    g = os.path.join(ml.GAME, target)
    sys.path.insert(0, os.path.join(os.path.dirname(HERE), "gamecopy"))
    import pool
    if pool.running().get(target):
        say("restore: game\\%s is running: close it first" % target)
        return 1
    baks = sorted(f for f in os.listdir(g) if f.startswith("xlive.dll.bak-"))
    if not baks:
        say("restore: no xlive.dll.bak-* in game\\%s: nothing to bring back" % target)
        return 1
    stamp = baks[-1][len("xlive.dll.bak-"):]
    xl, net = os.path.join(g, "xlive.dll"), os.path.join(g, "LPCNet.ini")
    d = save_dir(target)
    before = save_files(d)
    now = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    if os.path.exists(xl):
        os.replace(xl, xl + ".rejected-" + now)
        say("restore: the newer xlive.dll kept as xlive.dll.rejected-%s" % now)
    saveguard.put_copy(os.path.join(g, baks[-1]), xl)
    say("restore: xlive.dll from %s (%s)" % (baks[-1], saveguard.xlive_features(xl).split(";")[0] or "0.1.0, no tag"))
    nb = net + ".bak-" + stamp
    if os.path.exists(nb) and (not os.path.exists(net) or open(nb, "rb").read() != open(net, "rb").read()):
        if os.path.exists(net):
            os.replace(net, net + ".rejected-" + now)
        saveguard.put_copy(nb, net)
        say("restore: LPCNet.ini from LPCNet.ini.bak-%s" % stamp)
    else:
        say("restore: LPCNet.ini is the same as before the install")
    same = {k: v[:2] for k, v in before.items()} == {k: v[:2] for k, v in save_files(d).items()}
    say("restore: save check: %s" % ("the save folder is byte-identical" if same else "THE SAVE FOLDER CHANGED"))
    return 0 if same else 2


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["restore"], help="restore: put back the xlive.dll + LPCNet.ini the last --xlive "
                    "install replaced")
    ap.add_argument("target", nargs="?", default="LP2", help="the game folder under game\\ (default LP2)")
    a = ap.parse_args()
    sys.exit(restore(a.target))
