"""NEVEC kick tracer for a running LP1 copy (Break3, 2026-12-10; parity s223-WC04). Frida, read-only: logs the Havok
contacts LP1 reports to the s223 NEVEC structures (uOm8604::vfunc_29 0x008A42E0, thiscall (unit; contact), RET 4) so
we can see what hits the pieces when the Green Eye's stomp throws them ~2.7 s after the group-50 break. Never writes
LP1 memory. No Capcom code here: LP1 addresses only.

    tools\\venv-frida\\Scripts\\python.exe work\\tools\\frida\\lp1_kicktrace.py <LP1 copy, e.g. LP1o> <out.jsonl> [seconds]

Contact layout (LP1 sHavok buffer, same as LP2's, see dll\\src\\lp1\\lp1_unitsfx.cpp): +4 / +8 bodies A / B, +0x10 points,
+0x14 static side bits, +0x18 steps since the last contact, +0x1C / +0x20 materials, +0x24 / +0x28 masses,
+0x30 / +0x40 velocities (cm/s), +0x70 point.
Logs:
  c      a contact where the other side is not one of this structure's piece bodies (unit +0x17D8 table) or either
         side moves faster than 15 m/s: unit, A / B (+ their vtable, +0x0C, +0x10 dwords), masses, speeds, point
  se     AK_1000 / AK_COMMON_00 SE requests (time marks: the stomp's 154)
  n      per-second count of contacts per structure
Stops at the copy's exit, after [seconds], or when work\\STOP or <out>.stop exists."""
import json, os, sys, time
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
function len(v) { return v ? Math.sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]) : 0; }
function dw(p, o) { try { return '0x' + p.add(o).readU32().toString(16); } catch (e) { return null; } }
function path(res) { try { return res.add(4).readCString(64); } catch (e) { return '?'; } }
const own = {};   // unit -> {bodies: set, n}
function bodiesOf(u) {
  const k = u.toString(); let o = own[k];
  if (!o || t() - o.at > 0.5) {
    const s = {};
    try { for (let i = 0; i < 0x9D; i++) { const b = u.add(0x17D8 + 4 * i).readU32(); if (b) s[b] = 1; } } catch (e) {}
    o = own[k] = {b: s, at: t(), n: o ? o.n : 0, sent: o ? o.sent : 0};
  }
  return o;
}
Interceptor.attach(ptr('0x008A42E0'), { onEnter(a) {
  const u = this.context.ecx, c = a[0]; const o = bodiesOf(u); o.n++;
  let A, B; try { A = c.add(4).readU32(); B = c.add(8).readU32(); } catch (e) { return; }
  const vA = f3(c.add(0x30)), vB = f3(c.add(0x40)), sA = len(vA), sB = len(vB);
  const foreign = !(o.b[A] && o.b[B]);
  if (!(foreign || sA > 1500 || sB > 1500)) return;
  if (o.sent > 4000) return; o.sent++;
  const pA = ptr(A), pB = ptr(B);
  send({k: 'c', t: t(), unit: u.toString(), pos: f3(u.add(0x30)), A: '0x' + A.toString(16), B: '0x' + B.toString(16),
    ownA: !!o.b[A], ownB: !!o.b[B], vtA: dw(pA, 0), vtB: dw(pB, 0), udA: dw(pA, 0xC), udB: dw(pB, 0xC), xA: dw(pA, 0x10), xB: dw(pB, 0x10),
    pts: c.add(0x10).readU32(), fl: c.add(0x14).readU32(), steps: c.add(0x18).readU32(), mA: c.add(0x24).readFloat(), mB: c.add(0x28).readFloat(),
    matA: c.add(0x1C).readU32(), matB: c.add(0x20).readU32(), vA: vA, vB: vB, p: f3(c.add(0x70))});
} });
function seHook(addr) { Interceptor.attach(ptr(addr), { onEnter(a) { const p = path(a[0]);
  if (p.indexOf('AK_1000') < 0 && p.indexOf('AK_COMMON') < 0) return;
  send({k: 'se', t: t(), bank: p, req: a[1].toInt32()}); } }); }
seHook('0x0047D020'); seHook('0x0047D070'); seHook('0x0047D0A0');
setInterval(() => { for (const k in own) { if (own[k].n) send({k: 'n', t: t(), unit: k, n: own[k].n}); own[k].n = 0; } }, 1000);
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
