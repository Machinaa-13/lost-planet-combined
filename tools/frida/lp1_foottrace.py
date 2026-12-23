r"""LP1 foot plants per unit / joint / act, for the fxtwin foot rule (Fx5, 2026-12-06). Frida, READ-ONLY: hooks LP1's
foot-contact code and logs, never writes LP1 memory. No Capcom code here: LP1 addresses only.

    tools\venv-frida\Scripts\python.exe work\tools\frida\lp1_foottrace.py <LP1 copy, e.g. LP1x> <out.jsonl> [seconds]

Hooks (LP1 names in work\function-map\lp1_names.csv):
  uCharacter::footContacts 0x00715A80 (fastcall ECX = unit): the frame's foot events (+0x1318 count, joints +0x131C,
      the joint flags stored at the IK callback +0x1334). Logged only for events whose stored "down" bit (2) differs from
      the joint's current one (joint table: index bytes +0x2D8, joints +0x2D4, 0x90 each, flags +4): a landing (0 -> 2)
      or a lift (2 -> 0), before the camera-range / ray tests.
      {"k": "ev", "w", "u", "vt", "j", "st", "now", "act": [+0x14..+0x17], "pos": unit +0x30,
       "foot": the joint's world translation (joint +0x80), "toe": the joint linked by byte +5 (the foot ray's start),
       "wa": mWaistAdjust +0x2F8}
  uCharacter::footPlant 0x007025B0 (thiscall ECX = unit; joint, pos, normal, group): the plant effect.
      {"k": "plant", "w", "u", "vt", "j", "act", "pos": the foot}
  uCharacter::footEventSnow 0x00702660 (same args): the extra puff on raw material 0.
      {"k": "snow", ...}
Rules (team brief): attach only to an LP1 test copy started through lp1safe (lp1door.start); never to game\LP2 or any
LP2 copy. Stops at the copy's exit, after [seconds], or when work\STOP or <out>.stop exists.
"""
import json
import os
import sys
import time

import frida

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lp1_fxtrace import ROOT, lp1_pid  # noqa: E402

JS = r"""
'use strict';
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
function act(u) { try { return [u.add(0x14).readU8(), u.add(0x15).readU8(), u.add(0x16).readU8(), u.add(0x17).readU8()]; } catch (e) { return null; } }
function vt(u) { try { return u.readPointer().toString(); } catch (e) { return null; } }
const buf = [];
Interceptor.attach(ptr('0x00715A80'), {
  onEnter(a) {
    const u = this.context.ecx;
    try {
      const n = u.add(0x1318).readU32();
      if (n === 0 || n > 6) return;
      const idx = u.add(0x2D8).readPointer(), jts = u.add(0x2D4).readPointer();
      for (let i = 0; i < n; i++) {
        const j = u.add(0x131C + 4 * i).readU32() & 0xFF, st = u.add(0x1334 + 4 * i).readU32() & 2;
        const k = idx.add(j).readU8();
        if (k === 0xFF) continue;
        const now = jts.add(k * 0x90 + 4).readU8() & 2;
        if (now !== st) buf.push({k: 'ev', w: Date.now() / 1000, u: u.toString(), vt: vt(u), j: j, st: st, now: now,
                                  act: act(u), pos: f3(u.add(0x30)), foot: f3(jts.add(k * 0x90 + 0x80)),
                                  toe: f3(jts.add(jts.add(k * 0x90 + 5).readU8() * 0x90 + 0x80)),
                                  wa: u.add(0x2F8).readFloat()});
      }
    } catch (e) {}
  } });
function plant(kind) {
  return { onEnter(a) { const u = this.context.ecx;
    buf.push({k: kind, w: Date.now() / 1000, u: u.toString(), vt: vt(u), j: a[0].toInt32() & 0xFF, act: act(u),
              pos: f3(a[1])}); } };
}
Interceptor.attach(ptr('0x007025B0'), plant('plant'));
Interceptor.attach(ptr('0x00702660'), plant('snow'));
setInterval(function () { if (buf.length) send(buf.splice(0)); }, 250);
send([{k: 'ready', w: Date.now() / 1000}]);
"""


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
