"""Lumen2 2026-11-04: one safe LP1 run for settled reference shots of s223, s104, s111 (views + 360 pans).
Only through lp1safe.exe (started here). python run_m1.py [settle_frames]"""
import os, sys, time, subprocess, re
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lp1ref
S = r"D:\Lost Planet Combined\work\scratch\lumen2"
SETTLE = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 480


def wait_stage(code, timeout=120):
    t0 = time.time()
    while time.time() - t0 < timeout:
        new = lp1ref.send(["read"], png=False)
        time.sleep(1.0)
        for l in lp1ref.log_lines()[-6:]:
            m = re.search(r"read frame \d+ stage (\w+)", l)
            if m and m.group(1) == code and "cam 00000000" not in l:
                return True
        time.sleep(2)
    return False


def safe_alive():
    log = open(os.path.join(lp1ref.RUN, "lp1safe.log")).read().splitlines()
    tail = [l for l in log if " ms " not in l][-1]
    return "LP1 started" in tail or "note:" in tail


def main():
    stop = os.path.join(lp1ref.RUN, "STOP")
    if "--running" not in sys.argv:   # else: LP1 already runs under lp1safe and stands in s223
        if os.path.exists(stop):
            os.remove(stop)
        subprocess.Popen([os.path.join(HERE, "build", "lp1safe.exe"), "900"], cwd=lp1ref.RUN)
        time.sleep(14)
        lp1ref.nav_s223()
    if not wait_stage("223", 90):
        print("no s223"); open(stop, "w").close(); return
    time.sleep(3)
    lp1ref.views(os.path.join(S, "views.txt"), "lp1s", settle=SETTLE)
    lp1ref.to_mission1()
    if not wait_stage("104", 150):
        print("no s104"); open(stop, "w").close(); return
    time.sleep(3)
    lp1ref.views(os.path.join(S, "pan_s104.txt"), "lp1", settle=SETTLE)
    lp1ref.views(os.path.join(S, "views_s104.txt"), "lp1s", settle=SETTLE)
    lp1ref.send(["jump 111 590 -120 -13832 -150"], png=False)
    if not wait_stage("111", 90):
        print("no s111"); open(stop, "w").close(); return
    time.sleep(3)
    lp1ref.views(os.path.join(S, "pan_s111.txt"), "lp1", settle=SETTLE)
    lp1ref.views(os.path.join(S, "views_s111.txt"), "lp1s", settle=SETTLE)
    open(stop, "w").close()
    print("done")


main()
