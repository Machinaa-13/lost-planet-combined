r"""Lumen2 2026-11-03: drive the LP1 reference rig (lp1ref dinput8 proxy in game\LP1run).
python lp1ref.py "key 0x1C" "wait 60" "shot name"      -> sends the lines, waits for every shot, makes PNG previews
python lp1ref.py --log 20                                -> last log lines
Commands: key <dik> [frames] [delay], hold <dik> 0|1, cam px py pz tx ty tz [fov] | cam off, shot <name>, wait <frames>,
read, peek <addr>|[ptr]+off [n], poke <addr> <u32|f:x|b:x>. DIK: Enter 0x1C, Esc 0x01, Up 0xC8, Down 0xD0, Left 0xCB,
Right 0xCD, Space 0x39, W 0x11, A 0x1E, S 0x1F, D 0x20."""
import os, sys, time, subprocess
RUN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "game", "LP1run")
RUN = os.path.normpath(RUN)
LOG = os.path.join(RUN, "lp1ref.log")

def log_lines():
    try:
        return open(LOG, "r", errors="replace").read().splitlines()
    except OSError:
        return []

def send(lines, timeout=60, png=True):
    n0 = len(log_lines())
    p = os.path.join(RUN, "lp1ref.cmd")
    while os.path.exists(p):
        time.sleep(0.05)
    with open(p + ".tmp", "w") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(p + ".tmp", p)
    shots = [l.split()[1] for l in lines if l.startswith("shot ")]
    t0 = time.time()
    done = []
    while time.time() - t0 < timeout:
        new = log_lines()[n0:]
        done = [l for l in new if "shot:" in l]
        if len(done) >= len(shots) and not os.path.exists(p):
            break
        time.sleep(0.1)
    new = log_lines()[n0:]
    for l in new:
        print(l)
    if png:
        for s in shots:
            bmp = os.path.join(RUN, "shots", s + ".bmp")
            if os.path.exists(bmp):
                subprocess.run(["powershell", "-ExecutionPolicy", "Bypass", "-File",
                                os.path.join(os.path.dirname(os.path.abspath(__file__)), "topng.ps1"), "-In", bmp,
                                "-Out", bmp[:-4] + "_s.png", "-Scale", "0.5"], capture_output=True)
                print("preview", bmp[:-4] + "_s.png")
    return new

if __name__ == "__main__":
    if sys.argv[1:2] == ["--log"]:
        print("\n".join(log_lines()[-int(sys.argv[2]):]))
    else:
        send(sys.argv[1:])


NAV = ["key 0x1C", "wait 240", "key 0x1C", "wait 240", "key 0x1C", "wait 200", "key 0x1C", "wait 200", "key 0x1C", "wait 300",
       "key 0x1C", "wait 300",   # with a save present (no "saving" prompt) one more Enter reaches the Yes / No box
       "key 0xCB", "wait 30", "key 0x1C", "wait 700", "key 0x01", "wait 500", "key 0x01", "wait 900", "read"]


def to_mission1():
    """s223 gameplay -> Mission 1 (s104): set the Mission 0 clear bit (mission [7] 0x1), skip the ending, Intermission"""
    import re
    new = send(["peek [0x00D47AE4]+0x10430 1"], png=False)
    addr = next(re.search(r"peek ([0-9A-F]{8})", l).group(1) for l in new if "peek " in l)
    send(["poke 0x%s 1" % addr, "wait 600"] + ["key 0x01", "wait 400"] * 6 + ["key 0x1C", "wait 900", "read"], timeout=120, png=False)


def nav_s223():
    """title -> New Game -> Normal -> Yes -> skip the two openings -> s223 gameplay (fresh LP1 start, ~25 s)"""
    send(NAV, timeout=90, png=False)


def views(path, tag, fov=50, settle=40):
    """settle: frames to wait after each camera cut (LP1 adapts its exposure over ~seconds; 480 = 4 s at 120 fps)"""
    lines = []
    for l in open(path):
        p = l.split()
        if p:
            lines += ["cam %s %s" % (" ".join(p[1:7]), fov), "wait %d" % settle, "shot %s_%s" % (p[0], tag)]
    send(lines + ["cam off"], timeout=60 + len(lines) * settle / 100)
