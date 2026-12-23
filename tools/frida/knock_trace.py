"""Knock-down tracer for a running LP1 copy (HudFeel, 2026-12-02; parity m01-PF12). Frida, read-only: logs every hit
gauge subtraction LP1 makes (the A / B gauge adders 0x0099E340 / 0x0099E360, thiscall on a unit's param block, one
short: the negative gauge value; returns false when the gauge emptied and was refilled) and every damageCore entry
0x00716950 (thiscall: victim; attacker / source, hit, ...): victim, source, the attack record (hit +0x90) and its gauge
words (+0x34 / +0x36). LP1 addresses only, no Capcom code. Never writes LP1 memory.

    tools\\venv-frida\\Scripts\\python.exe work\\tools\\frida\\knock_trace.py <LP1 copy, e.g. LP1h> <out.jsonl> [seconds]
Stops at the copy's exit, after [seconds], or when work\\STOP or <out>.stop exists."""
import json, os, sys, time, subprocess
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function cls(u) { try { const vt = u.readPointer(); return vt.toString(); } catch (e) { return null; } }
function gauges(blk) { try { return [blk.add(0xC).readS16(), blk.add(0xE).readS16(), blk.add(0x12).readS16(), blk.add(0x14).readS16()]; } catch (e) { return null; } }
['0x0099E340', '0x0099E360'].forEach(function (a, i) {
  Interceptor.attach(ptr(a), {
    onEnter(args) { this.blk = this.context.ecx; this.v = args[0].toInt32() << 16 >> 16; this.g0 = gauges(this.blk); },
    onLeave(r) { send({k: i ? 'B' : 'A', t: t(), blk: this.blk.toString(), v: this.v, ok: r.toInt32() & 0xFF,
      before: this.g0, after: gauges(this.blk)}); } });
});
Interceptor.attach(ptr('0x00716950'), { onEnter(args) {
  const victim = this.context.ecx, src = args[0], hit = args[1];
  let rec = null, ga = null, gb = null, dmg = null;
  try { rec = hit.add(0x90).readPointer(); ga = rec.add(0x34).readU16(); gb = rec.add(0x36).readU16(); } catch (e) {}
  let act = null; try { act = victim.add(0xB92).readU16(); } catch (e) {}
  send({k: 'dmg', t: t(), victim: victim.toString(), vvt: cls(victim), src: src.toString(), svt: src.isNull() ? null : cls(src),
    hit: hit.toString(), rec: rec ? rec.toString() : null, ga: ga, gb: gb, act: act, p3: args[2].toInt32(), p4: args[3].toInt32() & 0xFF}); } });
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
