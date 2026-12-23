"""Hit-reaction tracer for a running LP1 copy (Hybrid1, 2026-12-08; parity m01-PF12). Frida, read-only: logs every
call of the player's hit-reaction choice cThinkPlHm::vfunc_14 0x006D8A00 (thiscall think; unit, hit record; RET 8,
returns the mode-3 step or -1) with its inputs (unit mUCharFlag0 +0xD90, record +0x20 / +0x24 attack flags, the act
the unit is in (+0x15 mode / +0x16 step), the param block's gauges A / B after the hit) and its answer, plus every
damageCore 0x00716950 entry on a unit run by that think (attack record gauge words +0x34 / +0x36, attacker vtable).
LP1 addresses only, no Capcom code. Never writes LP1 memory.

    tools\\venv-frida\\Scripts\\python.exe work\\tools\\frida\\lp1_knocktrace.py <LP1 copy, e.g. LP1h> <out.jsonl> [seconds]
Stops at the copy's exit, after [seconds], or when work\\STOP or <out>.stop exists."""
import json, os, sys, time, subprocess
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
const players = {};
function s16(p) { try { return p.readS16(); } catch (e) { return null; } }
function u32(p) { try { return p.readU32(); } catch (e) { return null; } }
function u8(p) { try { return p.readU8(); } catch (e) { return null; } }
Interceptor.attach(ptr('0x006D8A00'), {
  onEnter(args) {
    this.unit = args[0]; this.rec = args[1];
    players[this.unit.toString()] = 1;
    this.f0 = u32(this.unit.add(0xD90));
    this.fl = this.rec.isNull() ? null : u32(this.rec.add(0x20));
    this.fl2 = this.rec.isNull() ? null : u32(this.rec.add(0x24));
    this.valid = this.rec.isNull() ? null : u8(this.rec.add(0x48));
    this.mode = u8(this.unit.add(0x15)); this.step = u8(this.unit.add(0x16));
    this.state = u32(this.unit.add(0x1108)); this.down = null;
    try { this.down = this.unit.add(0xBF0).readFloat(); } catch (e) {}
    let blk = null; try { blk = this.unit.add(0x1124).readPointer(); } catch (e) {}
    this.ga = blk && !blk.isNull() ? s16(blk.add(0xC)) : null; this.gb = blk && !blk.isNull() ? s16(blk.add(0x12)) : null;
  },
  onLeave(r) {
    send({k: 'react', t: t(), unit: this.unit.toString(), vt: u32(this.unit), f0: this.f0, fl: this.fl, fl2: this.fl2,
      valid: this.valid, mode: this.mode, step: this.step, state: this.state, down: this.down, ga: this.ga, gb: this.gb,
      ret: (r.toInt32() << 16) >> 16});
  } });
Interceptor.attach(ptr('0x00716950'), { onEnter(args) {
  const victim = this.context.ecx;
  if (!players[victim.toString()]) return;
  const src = args[0], hit = args[1];
  let rec = null, ga = null, gb = null, dmg = null, fl = null, tgt = null;
  try { rec = hit.add(0x90).readPointer(); dmg = rec.add(0x30).readU32(); ga = rec.add(0x34).readU16(); gb = rec.add(0x36).readU16();
        fl = rec.add(0x48).readU32(); tgt = rec.add(0x50).readU32(); } catch (e) {}
  let owner = null; try { owner = src.isNull() ? null : u32(src.add(0x1C)); } catch (e) {}
  send({k: 'dmg', t: t(), victim: victim.toString(), svt: src.isNull() ? null : u32(src), stype: owner,
    dmg: dmg, ga: ga, gb: gb, flags: fl, target: tgt, test: args[3].toInt32() & 0xFF}); } });
send({k: 'ready', t: t()});
"""


def main():
    inst, out = sys.argv[1], sys.argv[2]
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 3600
    exe = os.path.join(ROOT, "game", inst, "LostPlanetDX10.exe").lower()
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
        f.write(json.dumps(msg["payload"] if msg.get("type") == "send" else {"k": "error", "msg": msg}) + "\n")
    sc.on("message", on)
    sc.load()
    t0 = time.time()
    try:
        while time.time() - t0 < secs:
            if os.path.exists(os.path.join(ROOT, "work", "STOP")) or os.path.exists(out + ".stop") or sess.is_detached:
                break
            time.sleep(0.5)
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
