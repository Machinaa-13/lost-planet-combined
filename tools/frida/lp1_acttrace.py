"""Act request tracer for a running LP1 copy (Squad12, 2026-12-02). Frida, read-only: logs uCharacter::requestAction
0x00702340 / requestActionWait 0x00702380 calls that ask for one (mode, step) pair, with the unit's vtable, position,
the hit record at +0x10EC and a backtrace, so we can see WHO asks LP1's squad for an act (s223-SQ22: the group-100
troopers' (3, 0x0D) brace). No Capcom code here: LP1 addresses only. Never writes LP1 memory.

    tools\\venv-frida\\Scripts\\python.exe work-Squad12\\tools\\frida\\lp1_acttrace.py <LP1 copy, e.g. LP1x> <out.jsonl>
        [--mode 3] [--step 0x0D] [--seconds 900]

Start the copy through lp1door / lp1safe first (all LP1safe rules); attach to it, never spawn.
Stops at the copy's exit, after --seconds, or when work\\STOP or <out>.stop exists."""
import argparse, json, os, sys, time
import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const T0 = Date.now();
function t() { return (Date.now() - T0) / 1000; }
function f3(p) { try { return [p.readFloat(), p.add(4).readFloat(), p.add(8).readFloat()]; } catch (e) { return null; } }
const WANT_MODE = %MODE%, WANT_STEP = %STEP%;
function hook(addr, kind) {
  Interceptor.attach(ptr(addr), { onEnter(a) {
    const u = this.context.ecx;
    const mode = a[0].toInt32() & 0xFF, step = a[1].toInt32() & 0xFF;
    if (WANT_MODE >= 0 && mode !== WANT_MODE) return;
    if (WANT_STEP >= 0 && step !== WANT_STEP) return;
    let vt = null, ty = null, rec = null, recv = null;
    try { vt = u.readPointer().toString(); } catch (e) {}
    try { ty = '0x' + u.add(0x1C).readU32().toString(16); } catch (e) {}
    try { const r = u.add(0x10EC).readPointer(); rec = r.toString();
      if (!r.isNull()) recv = {v10: f3(r.add(0x10)), f44: '0x' + r.add(0x44).readU32().toString(16), b48: r.add(0x48).readU8(),
        w: [0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15].map(i => '0x' + r.add(4*i).readU32().toString(16))}; } catch (e) {}
    const bt = Thread.backtrace(this.context, Backtracer.ACCURATE).slice(0, 8).map(x => x.toString());
    send({k: kind, t: t(), unit: u.toString(), vt: vt, type: ty, mode: mode, step: step, pos: f3(u.add(0x30)),
          act: (function () { try { return [u.add(0x15).readU8(), u.add(0x16).readU8(), u.add(0x17).readU8()]; } catch (e) { return null; } })(),
          rec: rec, recv: recv, ret: this.returnAddress.toString(), bt: bt});
  } });
}
hook('0x00702340', 'req');
hook('0x00702380', 'reqw');
send({k: 'ready', t: t()});
"""


def pid_of(copy):
    import subprocess
    exe = os.path.join(ROOT, "game", copy, "LostPlanetDX10.exe").lower()
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                         capture_output=True, text=True).stdout
    for l in out.splitlines():
        p, _, path = l.partition("|")
        if path.strip() and os.path.normpath(path.strip()).lower() == os.path.normpath(exe):
            return int(p)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("copy")
    ap.add_argument("out")
    ap.add_argument("--mode", default="3")
    ap.add_argument("--step", default="0x0D")
    ap.add_argument("--seconds", type=float, default=900)
    a = ap.parse_args()
    if a.copy.lower() in ("lp1ref",):
        sys.exit("never LP1ref")
    pid = pid_of(a.copy)
    if not pid:
        sys.exit("no LostPlanetDX10.exe of game\\%s runs (start it through lp1door first)" % a.copy)
    js = JS.replace("%MODE%", str(int(a.mode, 0))).replace("%STEP%", str(int(a.step, 0)))
    sess = frida.attach(pid)
    sc = sess.create_script(js)
    f = open(a.out, "a", encoding="utf-8")

    def on(msg, data):
        if msg.get("type") == "send":
            f.write(json.dumps(msg["payload"]) + "\n")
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
        except Exception:  # noqa
            pass
        f.close()


if __name__ == "__main__":
    main()
