"""Squad shot tracer for a running LP1 copy (Foes3, 2026-12-04). Frida, read-only: logs every machine-gun round
(uWp01::vfunc_347 0x0084DB90, the shot itself: the gun's timer already let it through) with its owner, the owner's
mShootTargetPos (+0xD20, LP1 cmd 3: target root + n), the gun's mTargetPos (+0xC80, where the round is aimed), the owner's
mpTarget (+0xDAC) with its position, so we can count LP1's rounds per target class and their aim point against the
target (s223 Trilid kills, parity s223-EN16). Also logs cThinkNpc::eventCommand case 3 (the n). No Capcom code here: LP1
addresses only. Never writes LP1 memory.

    tools\\venv-frida\\Scripts\\python.exe work-Foes3\\tools\\frida\\lp1_shottrace.py <LP1 copy, e.g. LP1n> <out.jsonl>
        [--seconds 900]

Start the copy through lp1door / lp1safe first (all LP1safe rules); attach to it, never spawn.
Stops at the copy's exit, after --seconds, or when work\\STOP or <out>.stop exists.
Class names: work\\structure\\lp1\\dti_vtables.csv (vtable -> class), added on the Python side."""
import argparse
import csv
import json
import os
import sys
import time

import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
function vt(p) { try { return p.readPointer().toString(); } catch (e) { return null; } }
// uWp01::vfunc_347: the MG round (fastcall, ECX = the gun)
Interceptor.attach(ptr('0x0084DB90'), { onEnter() {
  const w = this.context.ecx;
  let o = null; try { o = w.add(0x19A4).readPointer(); } catch (e) {}
  if (o === null || o.isNull()) return;
  let tg = null; try { tg = o.add(0xDAC).readPointer(); } catch (e) {}
  const ev = {k: 'shot', t: t(), gun: w.toString(), owner: o.toString(), ovt: vt(o), opos: f3(o.add(0x30)),
              shoot: f3(o.add(0xD20)), aim: f3(w.add(0xC80)), gpos: f3(w.add(0x30))};
  if (tg !== null && !tg.isNull()) { ev.tgt = tg.toString(); ev.tvt = vt(tg); ev.tpos = f3(tg.add(0x30)); }
  send(ev);
} });
// cThinkNpc::eventCommand (thiscall, (unit, cmd, n), RET 0xC): case 3 = aim at the target + n
Interceptor.attach(ptr('0x006E0660'), { onEnter(a) {
  const cmd = a[1].toInt32();
  if (cmd !== 3) return;
  const u = a[0];
  let tg = null; try { tg = this.context.ecx.add(0x38).readPointer(); } catch (e) {}
  send({k: 'aim', t: t(), unit: u.toString(), n: a[2].toInt32(), tgt: tg ? tg.toString() : null,
        tvt: tg && !tg.isNull() ? vt(tg) : null});
} });
send({k: 'ready', t: t()});
"""


def pid_of(copy):
    import subprocess
    exe = os.path.join(ROOT, "game", copy, "LostPlanetDX10.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        p, _, path = line.partition("|")
        if path.strip() and os.path.normpath(path.strip()).lower() == os.path.normpath(exe):
            return int(p)
    return None


def vt_names():
    m = {}
    with open(os.path.join(ROOT, "work", "structure", "lp1", "dti_vtables.csv"), newline="") as f:
        for r in csv.DictReader(f):
            m.setdefault(int(r["vtable"], 16), r["class"])
    return m


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("copy")
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=900)
    a = ap.parse_args()
    if a.copy.lower() in ("lp1ref",):
        sys.exit("never LP1ref")
    pid = pid_of(a.copy)
    if not pid:
        sys.exit("no LostPlanetDX10.exe of game\\%s runs (start it through lp1door first)" % a.copy)
    names = vt_names()
    sess = frida.attach(pid)
    sc = sess.create_script(JS)
    f = open(a.out, "a", encoding="utf-8")

    def name(v):
        try:
            return names.get(int(v, 16), v)
        except (TypeError, ValueError):
            return v

    def on(msg, data):
        if msg.get("type") == "send":
            p = msg["payload"]
            for k in ("ovt", "tvt"):
                if p.get(k):
                    p[k] = name(p[k])
            f.write(json.dumps(p) + "\n")
            f.flush()
        else:
            f.write(json.dumps({"k": "error", "msg": str(msg)[:500]}) + "\n")
            f.flush()
    sc.on("message", on)
    sc.load()
    t0 = time.time()
    try:
        while time.time() - t0 < a.seconds:
            if os.path.exists(os.path.join(ROOT, "work", "STOP")) or os.path.exists(a.out + ".stop"):
                break
            if pid_of(a.copy) != pid:
                break
            time.sleep(1)
    finally:
        try:
            sess.detach()
        except Exception:  # noqa: BLE001
            pass
        f.close()


if __name__ == "__main__":
    main()
