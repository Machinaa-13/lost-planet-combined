"""LP1 material scan (Lumen20, 2026-12-08). Frida, read-only: lists every cMaterialStandard (vtable 0x00C5C310) in a
running LP1 copy with its file words 16..19 at +0x80 (fresnel factor, fresnel bias, specular power, env power) and the
base map rTexture (+0x1C) path when readable, as JSON lines. Used to find scenery materials to A/B with lp1door poke
(LP1 scenery env reflection, parity s223-VI15). No Capcom code here: LP1 addresses only. Never writes LP1 memory.

    tools\venv-frida\Scripts\python.exe work\tools\frida\lp1_matscan.py <LP1 copy, e.g. LP1t> <out.jsonl>

Start the copy through lp1door / lp1safe first (all LP1safe rules); attach to it, never spawn."""
import json
import os
import subprocess
import sys
import time

import frida

ROOT = r"D:\Lost Planet Combined"

JS = r"""
'use strict';
const VT = '10 c3 c5 00';
const out = [];
for (const r of Process.enumerateRanges({protection: 'rw-', coalesce: true})) {
  if (r.size > 0x20000000) continue;
  let hits;
  try { hits = Memory.scanSync(r.base, r.size, VT); } catch (e) { continue; }
  for (const h of hits) {
    const p = h.address;
    if (p.and(3).toInt32() !== 0) continue;
    try {
      const w = [p.add(0x80).readFloat(), p.add(0x84).readFloat(), p.add(0x88).readFloat(), p.add(0x8C).readFloat()];
      const ls = [p.add(0x60).readFloat(), p.add(0x64).readFloat(), p.add(0x68).readFloat()];
      let bm = null;
      try {
        const t = p.add(0x1C).readPointer();
        if (!t.isNull()) { const s = t.add(0x0C).readCString(); if (s && s.length < 120) bm = s; }
      } catch (e) {}
      out.push({a: p.toString(), w: w, ls: ls, bm: bm});
    } catch (e) {}
  }
}
send(out);
"""


def pid_of(copy):
    exe = os.path.join(ROOT, "game", copy, "LostPlanetDX10.exe").lower()
    o = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process LostPlanetDX10 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                       capture_output=True, text=True).stdout
    for line in o.splitlines():
        p, _, path = line.partition("|")
        if path.strip() and os.path.normpath(path.strip()).lower() == os.path.normpath(exe):
            return int(p)
    return None


def main():
    copy, outp = sys.argv[1], sys.argv[2]
    if copy.lower() == "lp1ref":
        sys.exit("never LP1ref")
    pid = pid_of(copy)
    if not pid:
        sys.exit("no LostPlanetDX10.exe of game\%s runs" % copy)
    sess = frida.attach(pid)
    res, done = [], []
    sc = sess.create_script(JS)

    def on(m, d):
        if m.get("type") == "send":
            res.extend(m["payload"])
        else:
            print(m)
        done.append(1)
    sc.on("message", on)
    sc.load()
    t0 = time.time()
    while not done and time.time() - t0 < 120:
        time.sleep(0.2)
    sess.detach()
    with open(outp, "w") as f:
        for r in res:
            f.write(json.dumps(r) + "\n")
    print(len(res), "materials")


if __name__ == "__main__":
    sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
    import safeargs
    safeargs.check(__doc__)
    main()
