"""Who sets the velocity of the s223 NEVEC pieces in LP1 (Break3, 2026-12-10; parity s223-WC04). Frida, read-only.

    tools\\venv-frida\\Scripts\\python.exe work\\tools\\frida\\lp1_kickbody.py <LP1 copy> <out.jsonl> [seconds]

uOm8604's variant-4 update FUN_008A7B90 (thiscall, unit in ECX) tells us the structure and its piece bodies (unit +0x17D8,
0x9D slots: LP1's wrapper; +0x50 = the Havok rigid body). On the first live body we read the rigid body's vtable and
attach to its slots 10..40 (the entity / rigid-body API: impulses, velocities, activate ...). A call on one of the
pieces' rigid bodies is logged with the slot, the caller (return address) and the first 3 stack words, rate-limited
per (slot, caller). No call in the kick window = the kick is a contact (solver), not an API call.
Result (LP1o kick13): only Havok's own solver calls (0x00A3xxxx) on the pieces; the kick is a contact with the
Green Eye's keyframed body spheres (notes\\engine\\physics-havok.md "Found (Break3").
Logs: {k: 'unit'}, {k: 'vt', slots}, {k: 'call', t, slot, fn, ret, body, a0..a2, v (3 floats at a0 when readable)},
{k: 'n', ...} per-second counts per slot."""
import json, os, sys, time
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
const pieces = {};      // rigid body -> unit
const units = {};
let hooked = false;
const counts = {}, sent = {};
function scan(u) {
  let n = 0;
  for (let i = 0; i < 0x9D; i++) {
    try { const w = u.add(0x17D8 + 4 * i).readPointer(); if (w.isNull()) continue;
      const rb = w.add(0x50).readPointer(); if (!rb.isNull()) { pieces[rb.toString()] = u.toString(); n++; } } catch (e) {}
  }
  return n;
}
function hookVt(rb) {
  const vt = rb.readPointer(); const slots = [];
  for (let s = 2; s < 48; s++) {
    let fn; try { fn = vt.add(4 * s).readPointer(); } catch (e) { break; }
    slots.push(fn.toString());
    if (fn.compare(ptr('0x00401000')) < 0 || fn.compare(ptr('0x00C00000')) > 0) continue;
    const slot = s;
    try { Interceptor.attach(fn, { onEnter(a) {
      const self = this.context.ecx.toString(); if (!pieces[self]) return;
      const ret = this.returnAddress.toString(); const key = slot + ':' + ret;
      counts[key] = (counts[key] || 0) + 1;
      if ((sent[key] || 0) > 40) return; sent[key] = (sent[key] || 0) + 1;
      let a0 = null, a1 = null, a2 = null; try { a0 = a[0]; a1 = a[1]; a2 = a[2]; } catch (e) {}
      send({k: 'call', t: t(), slot: slot, fn: fn.toString(), ret: ret, body: self, unit: pieces[self],
        a0: a0 ? a0.toString() : null, a1: a1 ? a1.toString() : null, a2: a2 ? a2.toString() : null,
        v0: a0 ? f3(a0) : null, v1: a1 ? f3(a1) : null});
    } }); } catch (e) { send({k: 'hookerr', slot: s, fn: fn.toString(), e: '' + e}); }
  }
  send({k: 'vt', t: t(), vt: vt.toString(), slots: slots});
}
Interceptor.attach(ptr('0x008A7B90'), { onEnter() {
  const u = this.context.ecx; const k = u.toString();
  if (!units[k] || t() - units[k] > 0.25) {
    units[k] = t(); const n = scan(u);
    if (n && !hooked) { hooked = true; const first = Object.keys(pieces)[0]; send({k: 'unit', t: t(), unit: k, n: n, first: first,
      pos: f3(u.add(0x30))}); hookVt(ptr(first)); }
  }
} });
setInterval(() => { const o = {}; let any = false; for (const k in counts) { o[k] = counts[k]; any = true; counts[k] = 0; }
  if (any) send({k: 'n', t: t(), c: o}); }, 250);
send({k: 'ready', t: t()});
"""


def main():
    inst, out = sys.argv[1], sys.argv[2]
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 3600
    exe = os.path.join(ROOT, "game", inst, "LostPlanetDX10.exe").lower()
    import subprocess
    pid = None
    r = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                       capture_output=True, text=True, creationflags=0x08000000)
    for line in r.stdout.splitlines():
        p, _, path = line.partition("|")
        if os.path.normpath(path.strip()).lower() == os.path.normpath(exe).lower():
            pid = int(p)
    if not pid:
        raise SystemExit("LP1 %s not running" % inst)
    f = open(out, "a", buffering=1)
    sess = frida.attach(pid)
    sc = sess.create_script(JS)

    def on(msg, data):
        if msg.get("type") == "send":
            f.write(json.dumps(msg["payload"]) + "\n")
        else:
            f.write(json.dumps({"k": "error", "msg": msg}) + "\n")
    sc.on("message", on)
    sc.load()
    t0 = time.time()
    try:
        while time.time() - t0 < secs:
            if os.path.exists(os.path.join(ROOT, "work", "STOP")) or os.path.exists(out + ".stop"):
                break
            time.sleep(0.5)
            if sess.is_detached:
                break
    finally:
        try:
            sc.unload(); sess.detach()
        except Exception:
            pass
        f.close()


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
