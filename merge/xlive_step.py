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
          with the LPCNET_FEATURES tag
  install target not running; the save folder copied aside first (read only: work\\scratch\\install\\<id>\\save-before);
          the old xlive.dll renamed to xlive.dll.bak-<time>; the new one written as a new file; game\\lpc-xlive\\
          gets it too (saveguard.py: what the test copies use); afterwards the save folder must be byte-identical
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
import mergelib as ml  # noqa: E402
import saveguard  # noqa: E402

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
    r = subprocess.run(["cmd", "/c", os.path.join(wt, "xlive", "build.bat")], cwd=os.path.join(wt, "xlive"),
                       capture_output=True, text=True, errors="replace")
    with open(log, "w", encoding="utf-8") as f:
        f.write((r.stdout or "") + (r.stderr or ""))
    dll = os.path.join(wt, "xlive", "build", "xlive.dll")
    if r.returncode != 0 or not os.path.exists(dll):
        return None, "xlive build FAILED (exit %d, %s)" % (r.returncode, log)
    if not saveguard.has_saveroot(dll):
        return None, "built xlive.dll has no LPCNET_FEATURES tag (%s)" % dll
    return dll, "xlive build ok (%s)" % saveguard.xlive_features(dll)


def install(target, dll, out_dir, say):
    """True when installed and the save folder is unchanged."""
    g = os.path.join(ml.GAME, target)
    d = save_dir(target)
    before = save_files(d)
    aside = os.path.join(out_dir, "save-before")
    if os.path.isdir(d):
        shutil.copytree(d, aside)      # read only on the save
        say("  save folder copied aside: %s (%d file(s))" % (aside, len(before)))
    xl = os.path.join(g, "xlive.dll")
    bak = xl + ".bak-" + datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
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
