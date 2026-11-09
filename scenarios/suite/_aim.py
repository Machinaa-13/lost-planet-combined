"""Results 2026-11-08: aim your character's camera at a world point with the door's fake mouse (dev.turn / dev.turnY)
and shoot it (dev.fire). Helper for scenarios (files starting with _ are not scenarios)."""
import math
import time


def _cam(s, wait=5.0):
    t0 = time.time()
    while True:   # the camera can be unreadable for a moment (respawn, a load)
        try:
            return s.read("camera.pos"), s.read("camera.target")
        except Exception:  # noqa: BLE001
            if time.time() - t0 > wait:
                raise
            time.sleep(0.25)


def angles(p, t, q):
    """yaw / pitch error (deg) between the camera's view (p -> t) and the direction p -> q"""
    def yp(a, b):
        dx, dy, dz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
        return math.degrees(math.atan2(dx, dz)), math.degrees(math.atan2(dy, math.hypot(dx, dz)))
    y0, p0 = yp(p, t)
    y1, p1 = yp(p, q)
    dy = (y1 - y0 + 540) % 360 - 180
    return dy, p1 - p0


def aim(s, q, tol=0.8, timeout=8.0):
    """turn until the camera looks at q (cm); returns the last (yaw, pitch) error"""
    t0 = time.time()
    err = (999, 999)
    try:
        while time.time() - t0 < timeout:
            p, t = _cam(s)
            ey, ep = angles(p, t, q)
            err = (ey, ep)
            if abs(ey) < tol and abs(ep) < tol:
                break
            # degrees per second, signs: + turn = right (yaw up in atan2(dx, dz) terms is checked live), + turnY = down
            s.ok("write", "dev.turn", max(-300, min(300, -ey * 4)))
            s.ok("write", "dev.turnY", max(-300, min(300, -ep * 6)))
            time.sleep(0.05)
    finally:
        s.call("write", "dev.turn", 0)
        s.call("write", "dev.turnY", 0)
    return err


def shoot(s, seconds=1.0):
    s.ok("write", "dev.fire", 1)
    time.sleep(seconds)
    s.call("write", "dev.fire", 0)
