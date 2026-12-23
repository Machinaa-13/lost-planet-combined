r"""Every effect LP1 creates, for missiondiff.py (MissionDiff, 2026-12-02). Frida, READ-ONLY: hooks LP1's one effect sink
and logs, never writes LP1 memory. No Capcom code here: LP1 addresses only.

    tools\venv-frida\Scripts\python.exe work\tools\frida\lp1_fxtrace.py <LP1 copy, e.g. LP1u> <out.jsonl> [seconds]

Hook: sPlanetEffect::create 0x0067B140 (thiscall ECX = sPlanetEffect; stack arg 0 = the effect resource, MT path at +4).
All 9 LP1 effect creators end there (createById kind 4 0x0067ECE0, kind 2 0x0067BE40, 0x0067CB40 x15, ...: ask.py lp1
callers 0x0067b140). Lines (one JSON object each):
  {"k": "fx", "w": <epoch s>, "path": "effect\\sl_SH\\sh0000", "caller": "0x0067f170", "pos": [x, y, z] | null}
  pos = the new effect's +0x30 read when create returns (null / zero when the creator places it later).
Also sPlanetEffect::createScrSet 0x00679A70 (the stage's scenery sets, s22300 ...: they don't go through create):
  {"k": "fx", ..., "scr": 1}.
Rules (team brief): attach only to an LP1 test copy started through lp1safe (lp1door.start); never to game\LP2 or any
LP2 copy. Stops at the copy's exit, after [seconds], or when work\STOP or <out>.stop exists.
"""
import json
import os
import subprocess
import sys
import time

import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
function path(res) {   // MT resource: path at +4, NUL-terminated (readCString(64) ran past the NUL: garbage)
  try { let s = ''; for (let i = 0; i < 64; i++) { const c = res.add(4 + i).readU8(); if (c === 0) break;
      if (c < 0x20 || c > 0x7e) return null; s += String.fromCharCode(c); } return s.length ? s : null; }
  catch (e) { return null; } }
const buf = [];
Interceptor.attach(ptr('0x0067B140'), {
  onEnter(a) { this.res = a[0]; this.caller = this.returnAddress.toString(); },
  onLeave(r) {
    if (r.isNull()) return;
    const p = path(this.res);
    buf.push({k: 'fx', w: Date.now() / 1000, path: p || ('res@' + this.res.toString()), caller: this.caller,
              pos: f3(r.add(0x30))});
    if (buf.length >= 64) send(buf.splice(0));
  } });
// scenery effect sets (stage ScrList: s22300 ... dust, lamp glows) don't go through create:
// sPlanetEffect::createScrSet 0x00679A70 (thiscall; arg 0 -> struct whose +0 is the set's path)
Interceptor.attach(ptr('0x00679A70'), {
  onEnter(a) { let p = null; try { p = path(a[0].readPointer().sub(4)); } catch (e) {}
    buf.push({k: 'fx', w: Date.now() / 1000, path: p || 'scr?', caller: this.returnAddress.toString(), pos: null, scr: 1}); } });
setInterval(function () { if (buf.length) send(buf.splice(0)); }, 250);
send([{k: 'ready', w: Date.now() / 1000}]);
"""


def lp1_pid(inst):
    exe = os.path.normpath(os.path.join(ROOT, "game", inst, "LostPlanetDX10.exe")).lower()
    r = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                       capture_output=True, text=True, creationflags=0x08000000)
    for line in r.stdout.splitlines():
        p, _, pth = line.partition("|")
        if pth.strip() and os.path.normpath(pth.strip()).lower() == exe:
            return int(p)
    return None


def main():
    inst, out = sys.argv[1], sys.argv[2]
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 3600
    if not inst.upper().startswith("LP1") or inst.lower() == "lp1ref":
        raise SystemExit("only an LP1 test copy (LP1b..LP1z / LP1run), never LP1ref or an LP2 game")
    pid = lp1_pid(inst)
    if not pid:
        raise SystemExit("LP1 %s not running" % inst)
    f = open(out, "a", buffering=1)
    sess = frida.attach(pid)
    sc = sess.create_script(JS)

    def on(msg, data):
        if msg.get("type") == "send":
            for x in msg["payload"]:
                f.write(json.dumps(x) + "\n")
        else:
            f.write(json.dumps({"k": "error", "msg": msg}) + "\n")
    sc.on("message", on)
    sc.load()
    t0 = time.time()
    try:
        while time.time() - t0 < secs:
            if os.path.exists(os.path.join(ROOT, "work", "STOP")) or os.path.exists(out + ".stop"):
                break
            time.sleep(0.25)
            if sess.is_detached:
                break
    finally:
        try:
            sc.unload()
            sess.detach()
        except Exception:
            pass
        f.close()


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
