#!/usr/bin/env python3
"""Headless export of a RenderDoc capture (Rig, 2026-11-24): per-draw state, shaders, textures, constant buffers.

    python work\\tools\\rdoc_export.py <capture.rdc> [--out DIR] [--no-textures] [--no-targets] [--max-draws N]
                                       [--timeout S]

Default out: <capture>_export\\ next to the .rdc. What lands there: see rdoc_inner.py (draws.json, draws.txt,
shaders\\, cbuffers\\, textures\\, targets\\, summary.json, log.txt).

How it runs: RenderDoc's own Python module only exists inside qrenderdoc.exe (the release has no renderdoc.pyd), so
this starts `qrenderdoc.exe --python <job>.py` through hiddesk.py: on a private desktop nobody sees, in a one-process
job (no child processes, so no crash-handler console), killed on timeout. The job script ends with sys.exit, so
qrenderdoc never opens its UI. First use writes %APPDATA%\\qrenderdoc\\UI.config with analytics and update checks off
(otherwise its first-run analytics question would wait forever on the hidden desktop). Never touches a game process.
"""
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hiddesk  # noqa: E402

ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
QRD = os.path.join(ROOT, "tools", "renderdoc", "RenderDoc_1.47_64", "qrenderdoc.exe")


def seed_config():
    d = os.path.join(os.environ["APPDATA"], "qrenderdoc")
    p = os.path.join(d, "UI.config")
    if os.path.exists(p):
        cfg = json.load(open(p))
        if cfg.get("Analytics_TotalOptOut") and not cfg.get("CheckUpdate_AllowChecks", True):
            return p
    else:
        cfg = {"rdocConfigData": 1}
    cfg.update({"Analytics_TotalOptOut": True, "CheckUpdate_AllowChecks": False, "Tips_HasSeenFirst": True})
    os.makedirs(d, exist_ok=True)
    json.dump(cfg, open(p, "w"), indent=2)
    return p


def export(rdc, out=None, textures=True, targets=True, max_draws=0, timeout=900):
    rdc = os.path.abspath(rdc)
    out = os.path.abspath(out or os.path.splitext(rdc)[0] + "_export")
    os.makedirs(out, exist_ok=True)
    seed_config()
    args = {"rdc": rdc, "out": out, "textures": textures, "targets": targets, "max_draws": max_draws}
    job = os.path.join(out, "_job.py")
    with open(job, "w") as f:
        # one try around the whole job: any error still ends in sys.exit, so qrenderdoc never opens its UI
        inner = os.path.join(HERE, "rdoc_inner.py")
        f.write("import sys, json\n"
                "ARGS = json.loads(%r)\n"
                "try:\n"
                "    exec(compile(open(%r).read(), %r, 'exec'))\n"
                "except SystemExit:\n"
                "    raise\n"
                "except BaseException as _e:\n"
                "    open(%r, 'a').write('job: %%r\\n' %% (_e,))\n"
                "    sys.exit(9)\n" % (json.dumps(args), inner, inner, os.path.join(out, "log.txt")))
    for n in ("summary.json", "log.txt"):
        if os.path.exists(os.path.join(out, n)):
            os.remove(os.path.join(out, n))
    code, secs = hiddesk.run([QRD, "--python", job], timeout=timeout, cwd=out)
    log = open(os.path.join(out, "log.txt")).read() if os.path.exists(os.path.join(out, "log.txt")) else ""
    summ = os.path.join(out, "summary.json")
    res = {"ok": code == 0 and os.path.exists(summ), "exit": code, "seconds": round(secs, 1), "out": out}
    if os.path.exists(summ):
        s = json.load(open(summ))
        res.update({k: s[k] for k in ("actions", "draws_exported", "shaders", "cbuffers", "textures", "targets")})
    if not res["ok"]:
        res["log_tail"] = log[-1500:]
    return res


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__); return 2
    rdc, out, tex, tgt, mx, to = argv[0], None, True, True, 0, 900
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == "--out": out = argv[i + 1]; i += 2; continue
        if a == "--no-textures": tex = False
        elif a == "--no-targets": tgt = False
        elif a == "--max-draws": mx = int(argv[i + 1]); i += 1
        elif a == "--timeout": to = float(argv[i + 1]); i += 1
        i += 1
    r = export(rdc, out, tex, tgt, mx, to)
    print(json.dumps(r, indent=1))
    return 0 if r["ok"] else 1


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    sys.exit(main(sys.argv[1:]))
