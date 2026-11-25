"""Crumble 2026-11-24: helpers for the LP1 break sequence scenarios (crumble_*.py; src\\lp1\\lp1_crumble.cpp)."""
import time


def crumble(s):
    return s.ok("mission", "crumble")


def door(s, n):
    return next((x for x in s.ok("mission", "doors")["doors"] if x["n"] == n), {})


def objects(s):
    return s.ok("mission", "break").get("objects", [])


def watch(s, n, seconds, every=0.1):
    """[(t, frame or None, drawn, blocking)] while door n's sequence plays"""
    out = []
    start = time.time()
    while time.time() - start < seconds:
        c = crumble(s)
        p = next((x for x in c.get("playing", []) if x["n"] == n), None)
        d = door(s, n)
        out.append((round(time.time() - start, 2), p["frame"] if p else None, d.get("drawn"), d.get("blocking")))
        s.sleep(every)
    return out


def skip_demos(s):
    for _ in range(3):
        s.call("mission", "demo", "skip")
        s.sleep(1.0)


def live_ready(s, cls):
    """Crumble2: lp1_crumble_live has LP1's pieces for cls (model + link layouts loaded) and is on"""
    L = crumble(s).get("live") or {}
    return bool(L.get("on")) and any(d["cls"] == cls and d["loaded"] and d["layouts"] for d in L.get("defs", []))


def live_host(s, n, finished=False):
    """the newest live host of door n (finished ones too when finished=True)"""
    hs = [h for h in (crumble(s).get("live") or {}).get("hosts", []) if h["n"] == n and (finished or not h["finished"])]
    return hs[-1] if hs else None
