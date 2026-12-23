"""Green Eye (uAk10) tracer for a running LP1 copy (Hive4, 2026-12-02). Frida, read-only: logs what LP1's Green Eye does
so ours can be compared (parity s223-EN04..EN07). Never writes LP1 memory. No Capcom code here: LP1 addresses only.

    tools\\venv-frida\\Scripts\\python.exe work\\tools\\frida\\ak10_trace.py <LP1 copy, e.g. LP1h> <out.jsonl> [seconds]

Logs (one JSON object per line, t = seconds since attach):
  fx      effect by id (kind 4 0x0067ECE0: id, pos, dir, owner; kind 2 0x0067BE40: id, owner, joint) for the Green Eye ids
  beam    uShellEffectA0 created (0x00914AD0: owner, joint, offset, mode) and sampled every 50 ms (+0x40 origin, hit nodes of the list at +0x104 (+0x40 / +0x50 ends, +0x74 radius, +0x87 armed),
          +0x30 dir, +0x190 target, +0x1A0 / +0x1A1, alive)
  se      SE requests 0x0047D020 (2D) / 0x0047D070 (at a position) / 0x0047D0A0 (attached) of AK_1000 / AK_COMMON_00:
          bank, request, pos / unit + joint, caller
  turn    uAk10::actTurn 0x007824D0 at step 4: joint 0 world translation + unit yaw before / after the re-pose, angle
  foot    FootEffectControl::update 0x0077D2D0: each control's fields once (+0x20 ofs, +0x30 joint, +0x34 SE index, +0x3C move)
  ge      the Green Eye's state every 4th update (uAk10::vfunc_53 0x0077EB10): mode / act / step (+0x15..+0x17),
          motion (+0x324) frame (+0x338), pos, yaw, joint 0 world
Stops at the copy's exit, after [seconds], or when work\\STOP or <out>.stop exists."""
import json, os, sys, time
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
function path(res) { try { return res.add(4).readCString(64); } catch (e) { return '?'; } }
function yaw(u) { try { const q = [0,1,2,3].map(i => u.add(0x40 + 4*i).readFloat());
  return Math.atan2(2*(q[0]*q[2] + q[3]*q[1]), 1 - 2*(q[0]*q[0] + q[1]*q[1])) * 180 / Math.PI; } catch (e) { return null; } }
function jworld(u, id) { try { const remap = u.add(0x2D8).readPointer(), J = u.add(0x2D4).readPointer();
  const idx = remap.add(id).readU8(); if (idx === 0xFF) return null; return f3(J.add(idx * 0x90 + 0x80)); } catch (e) { return null; } }
function jlocal(u, id) { try { const remap = u.add(0x2D8).readPointer(), J = u.add(0x2D4).readPointer();
  const idx = remap.add(id).readU8(); if (idx === 0xFF) return null; const b = J.add(idx * 0x90);
  return {q: [0,1,2,3].map(i => b.add(0x20 + 4*i).readFloat()), t: f3(b.add(0x40))}; } catch (e) { return null; } }
const GE_FX = {0x4000069: 1, 0x400006a: 1, 0x4000103: 1, 0x200004a: 1};
const ge = {};      // unit -> count
const shells = {};  // shell ptr -> info
let feet = {};
// effects, kind 4 (cdecl: id, material, pos*, dir*, owner, ...)
Interceptor.attach(ptr('0x0067ECE0'), { onEnter(a) { const id = a[0].toUInt32();
  if (!GE_FX[id]) return; send({k: 'fx', t: t(), id: '0x' + id.toString(16), mat: a[1].toInt32(),
    pos: a[2].isNull() ? null : f3(a[2]), dir: a[3].isNull() ? null : f3(a[3]), owner: a[4].toString(), joint: a[5].toInt32()}); } });
Interceptor.attach(ptr('0x0067BE40'), { onEnter(a) { const id = a[0].toUInt32();
  if (!GE_FX[id]) return; send({k: 'fx', t: t(), id: '0x' + id.toString(16), owner: a[3].toString(), joint: a[4].toInt32(),
    p6: a[5].toInt32()}); } });
// the beam shell (thiscall: ECX mem; owner, joint, offset*, dir*, flag, mode)
Interceptor.attach(ptr('0x00914AD0'), { onEnter(a) { this.i = {owner: a[0].toString(), joint: a[1].toInt32(),
    ofs: f3(a[2]), dir: f3(a[3]), flag: a[4].toInt32(), mode: a[5].toInt32() & 0xFF}; },
  onLeave(r) { if (r.isNull()) return; const i = this.i; i.k = 'beam_new'; i.t = t(); i.shell = r.toString(); send(i);
    shells[r.toString()] = {n: 0, mode: i.mode}; } });
setInterval(function () { for (const s in shells) { const p = ptr(s); let fl = 0;
  try { fl = p.add(4).readU32(); } catch (e) { delete shells[s]; continue; }
  const alive = (fl & 7) === 1 || (fl & 7) === 2;
  let vt = null; try { vt = p.readPointer().toString(); } catch (e) {}
  send({k: 'beam', t: t(), shell: s, alive: alive, vt: vt, origin: f3(p.add(0x40)), dir: f3(p.add(0x30)), dir2: f3(p.add(0x50)),
    target: f3(p.add(0x190)), aimed: p.add(0x1A0).readU8(), hit: p.add(0x1A1).readU8(), gtimer: p.add(0x1A4).readFloat(),
    nodes: (function () { const out = []; try { const hl = p.add(0x104), arr = hl.add(4).readPointer(), n = hl.add(0x14).readU32();
      for (let i = 0; i < n && i < 32; i++) { const nd = arr.add(4 * i).readPointer(); if (nd.isNull()) continue;
        out.push([f3(nd.add(0x40)), f3(nd.add(0x50)), nd.add(0x74).readFloat(), nd.add(0x87).readU8()]); } } catch (e) {} return out; })()});
  if (!alive || vt !== '0xc0a608') delete shells[s]; } }, 50);
// SEs of the Green Eye's banks
// thiscall on sSound (ECX 0x00CD39B4's): (res, request, owner, ...): 'at' (pos, callback, unit), 'attached' (unit, joint, ...)
function seHook(addr, kind) { Interceptor.attach(ptr(addr), { onEnter(a) { const p = path(a[0]);
  if (p.toUpperCase().indexOf('AK_1000') < 0 && p.toUpperCase().indexOf('AK_COMMON') < 0) return;
  const o = {k: 'se', t: t(), via: kind, bank: p, req: a[1].toInt32(), owner: a[2].toString(), caller: this.returnAddress.toString()};
  if (kind === 'at') { o.pos = a[3].isNull() ? null : f3(a[3]); o.unit = a[5].toString(); }
  if (kind === 'attached') { o.unit = a[3].toString(); o.joint = a[4].toInt32(); }
  send(o); } }); }
seHook('0x0047D020', '2d'); seHook('0x0047D070', 'at'); seHook('0x0047D0A0', 'attached');
// turns (thiscall ECX unit; motion, angle)
Interceptor.attach(ptr('0x007824D0'), { onEnter(a) { const u = this.context.ecx; this.u = u; this.step = u.add(0x17).readU8();
    if (this.step === 0) send({k: 'turn0', t: t(), unit: u.toString(), motion: a[0].toInt32(), angle: a[1].toInt32() & 0xFFFF});
    if (this.step === 4) this.b = {j0: jworld(u, 0), j0l: jlocal(u, 0), yaw: yaw(u), angle: a[1].toInt32() & 0xFFFF, motion: a[0].toInt32()}; },
  onLeave() { if (this.step !== 4) return; const u = this.u;
    send({k: 'turn', t: t(), unit: u.toString(), before: this.b, after: {j0: jworld(u, 0), j0l: jlocal(u, 0), yaw: yaw(u),
      motion: u.add(0x324).readU16(), frame: u.add(0x338).readFloat()}}); } });
// foot controls
Interceptor.attach(ptr('0x0077D2D0'), { onEnter(a) { const c = this.context.ecx; const k = c.toString();
  if (feet[k]) return; feet[k] = 1;
  send({k: 'foot', t: t(), ctrl: k, unit: a[0].toString(), ofs: f3(c.add(0x20)), joint: c.add(0x30).readS32(), se: c.add(0x34).readS32(),
    move: c.add(0x3C).readU8(), ground: c.add(0x3D).readU8()}); } });
// the Green Eye's state
Interceptor.attach(ptr('0x0077EB10'), { onEnter() { const u = this.context.ecx; const k = u.toString();
  ge[k] = (ge[k] || 0) + 1;
  if (ge[k] % 8 === 0) { const fy = []; const base = u.add(0x2D60);   // the 20 foot points (joint matrix x mOfs), y only
    for (let i = 0; i < 20; i++) { const c = base.add(i * 0x50); try { const id = c.add(0x30).readS32(), o = f3(c.add(0x20));
      const remap = u.add(0x2D8).readPointer(), J = u.add(0x2D4).readPointer(), idx = remap.add(id).readU8(); const b = J.add(idx * 0x90 + 0x50);
      fy.push(Math.round(o[0] * b.add(4).readFloat() + o[1] * b.add(0x14).readFloat() + o[2] * b.add(0x24).readFloat() + b.add(0x34).readFloat()));
      } catch (e) { fy.push(null); } }
    send({k: 'feet', t: t(), unit: k, y: fy, g: [0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19].map(i => base.add(i * 0x50 + 0x3D).readU8())}); }
  if (ge[k] % 4) return;
  send({k: 'ge', t: t(), unit: k, m: u.add(0x15).readU8(), a: u.add(0x16).readU8(), s: u.add(0x17).readU8(),
    mot: u.add(0x324).readU16(), fr: u.add(0x338).readFloat(), pos: f3(u.add(0x30)), yaw: yaw(u), j0: jworld(u, 0)}); } });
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
