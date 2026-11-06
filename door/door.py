#!/usr/bin/env python3
"""Dev door client: send one command to a running game copy and print the JSON answer.

    python work\\door\\door.py [--instance LP2c] [--agent NAME] [--unsafe] [--area A] <command> [args...]

Instance: --instance, else env LPC_DOOR_INSTANCE, else LP2. Agent: --agent, else env LPC_AGENT, else "anon".
Exit code 0 when the answer has ok=true, 1 otherwise, 2 when no game with that door is running.
"door.py list" shows the doors that are open. "door.py wait ..." waits for a condition (door.py wait help). Commands: notes\\door.md (or "door.py help").
Use from Python: import door; door.call("read", "player", instance="LP2c", agent="keel").
"""
import json
import os
import sys
import time

PIPE_DIR = "\\\\.\\pipe\\"


def doors():
    try:
        return sorted(n[len("lpc-door-"):] for n in os.listdir(PIPE_DIR) if n.startswith("lpc-door-"))
    except OSError:
        return []


def call(cmd, *args, instance=None, agent=None, timeout=60.0, **opts):
    """Send one command; returns the answer as a dict (raises ConnectionError if the door isn't open)."""
    instance = instance or os.environ.get("LPC_DOOR_INSTANCE", "LP2")
    agent = agent or os.environ.get("LPC_AGENT", "anon")
    req = {"cmd": cmd, "args": [str(a) for a in args], "agent": agent}
    req.update(opts)
    path = PIPE_DIR + "lpc-door-" + instance
    deadline = time.time() + 5
    while True:
        try:
            f = open(path, "r+b", buffering=0)
            break
        except FileNotFoundError:
            raise ConnectionError(f"no door at {path} (game not running, or [Dev] Door=0)")
        except OSError:  # all pipe instances busy: the server makes a new one at once
            if time.time() > deadline:
                raise ConnectionError(f"door {path} busy")
            time.sleep(0.05)
    with f:
        f.write((json.dumps(req) + "\n").encode("utf-8"))
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = f.read(65536)
            if not chunk:
                break
            buf += chunk
    return json.loads(buf.decode("utf-8")) if buf else {"ok": False, "error": "no answer"}


# ---------------------------------------------------------------- wait (Clock 2026-11-06)
WAIT_HELP = """door.py wait <target> <op> <value> [--timeout s] [--every ms]
door.py wait load [--timeout s]        area loaded and your character live (after a warp)
door.py wait frames N [--timeout s]    N more rendered game frames (time.frames; counts while paused too)
door.py wait updates N [--timeout s]   N more game updates that ran (time.updates; not while paused)
target: a field (time.updates, player.pos, cfg.fov, @main+0x68:f32, ini:Camera.FOV), or a path into a composite read:
  <scene|player|camera|fps|party|status|time|warp>.<key>[.<key>|.<index>...]   e.g. time.paused, warp.state, player.pos.1
op: == != < > <= >= changed (changed: value differs from the first read; give any value, e.g. -)
Exit 0 when the condition is met, 1 on timeout (with the last value), 2 when no door is open.
Defaults: --timeout 30, --every 100 (ms)."""

COMPOSITES = ("scene", "player", "camera", "fps", "party", "status", "time", "warp")
OPS = ("==", "!=", "<", ">", "<=", ">=", "changed")


def _num(v):
    if isinstance(v, bool):
        return float(v)
    if isinstance(v, (int, float)):
        return float(v)
    if isinstance(v, str):
        try:
            return float(v)
        except ValueError:
            return None
    return None


def read_target(target, instance=None, agent=None):
    """(available, value, raw answer) for a field or composite path."""
    parts = target.split(".")
    if parts[0] in COMPOSITES and len(parts) > 1:
        if parts[0] == "warp":
            r = call("warp", "status", instance=instance, agent=agent)
        else:
            r = call("read", parts[0], instance=instance, agent=agent)
        v = r
        for k in parts[1:]:
            if isinstance(v, list):
                try:
                    v = v[int(k)]
                except (ValueError, IndexError):
                    return False, None, r
            elif isinstance(v, dict) and k in v:
                v = v[k]
            else:
                # not a composite key: try it as a named field (time.updates, player.pos, ...)
                f = call("read", target, instance=instance, agent=agent)
                return bool(f.get("ok")), f.get("value"), f
        return bool(r.get("ok", True)), v, r
    r = call("read", target, instance=instance, agent=agent)
    return bool(r.get("ok")), r.get("value"), r


def test(op, v, want, first):
    if op == "changed":
        return v != first
    a, b = _num(v), _num(want)
    if op in ("==", "!="):
        if a is not None and b is not None:
            eq = a == b
        elif isinstance(v, (list, dict)):
            try:
                eq = v == json.loads(want)
            except ValueError:
                eq = False
        else:
            eq = str(v).lower() == str(want).lower()
        return eq if op == "==" else not eq
    if a is None or b is None:
        return False
    return {"<": a < b, ">": a > b, "<=": a <= b, ">=": a >= b}[op]


def wait_for(target, op, want, timeout=30.0, every=0.1, instance=None, agent=None):
    """Poll until `target op want` holds. Returns a dict (ok, met, value, elapsed_s, polls)."""
    if op not in OPS:
        return {"ok": False, "error": f"op must be one of {' '.join(OPS)}"}
    t0 = time.time()
    polls = 0
    first = None
    have_first = False
    last = None
    avail = False
    while True:
        avail, v, raw = read_target(target, instance=instance, agent=agent)
        polls += 1
        if avail:
            last = v
            if not have_first:
                first, have_first = v, True
            if test(op, v, want, first):
                return {"ok": True, "met": True, "target": target, "op": op, "want": want, "value": v,
                        "elapsed_s": round(time.time() - t0, 3), "polls": polls}
        if time.time() - t0 >= timeout:
            r = {"ok": False, "met": False, "error": "timeout", "target": target, "op": op, "want": want,
                 "value": last, "available": avail, "elapsed_s": round(time.time() - t0, 3), "polls": polls}
            if not avail:
                r["last_answer"] = raw
            return r
        time.sleep(every)


def wait_load(timeout=60.0, every=0.1, instance=None, agent=None, settle=0.5):
    """After a warp: warp state done (or idle), not loading, and your character readable for `settle` seconds."""
    t0 = time.time()
    polls = 0
    good_since = None
    last = {}
    while True:
        w = call("warp", "status", instance=instance, agent=agent)
        polls += 1
        state = w.get("state")
        if state == "failed":
            return {"ok": False, "met": False, "error": "warp failed: " + str(w.get("text")), "warp": w,
                    "elapsed_s": round(time.time() - t0, 3)}
        good = False
        if state in ("done", "idle"):
            p = call("read", "player", instance=instance, agent=agent)
            last = {"warp": state, "scene": w.get("scene"), "player": p.get("available"), "pos": p.get("pos")}
            good = bool(p.get("available"))
        else:
            last = {"warp": state, "text": w.get("text"), "scene": w.get("scene")}
        now = time.time()
        if good:
            good_since = good_since or now
            if now - good_since >= settle:
                r = {"ok": True, "met": True, "elapsed_s": round(now - t0, 3), "polls": polls}
                r.update(last)
                return r
        else:
            good_since = None
        if now - t0 >= timeout:
            r = {"ok": False, "met": False, "error": "timeout", "elapsed_s": round(now - t0, 3), "polls": polls}
            r.update(last)
            return r
        time.sleep(every)


def wait_main(args, instance=None, agent=None):
    timeout, every = None, 0.1
    rest = []
    i = 0
    while i < len(args):
        if args[i] == "--timeout" and i + 1 < len(args):
            timeout = float(args[i + 1]); i += 2; continue
        if args[i] == "--every" and i + 1 < len(args):
            every = max(0.01, float(args[i + 1]) / 1000.0); i += 2; continue
        if args[i].startswith("--timeout="):
            timeout = float(args[i].split("=", 1)[1]); i += 1; continue
        if args[i].startswith("--every="):
            every = max(0.01, float(args[i].split("=", 1)[1]) / 1000.0); i += 1; continue
        rest.append(args[i]); i += 1
    if not rest or rest[0] in ("-h", "--help", "help"):
        return {"ok": False, "error": "usage", "usage": WAIT_HELP}
    if rest[0] == "load":
        return wait_load(timeout or 60.0, every, instance=instance, agent=agent)
    if rest[0] in ("frames", "updates") and len(rest) >= 2:
        n = float(rest[1])
        field = "time." + rest[0]
        ok, v, raw = read_target(field, instance=instance, agent=agent)
        if not ok:
            return {"ok": False, "error": f"can't read {field}", "answer": raw}
        r = wait_for(field, ">=", v + n, timeout or 30.0, every, instance=instance, agent=agent)
        r["start"] = v
        return r
    if len(rest) < 3:
        return {"ok": False, "error": "usage", "usage": WAIT_HELP}
    return wait_for(rest[0], rest[1], " ".join(rest[2:]), timeout or 30.0, every, instance=instance, agent=agent)


def main(argv):
    opts = {}
    instance = agent = None
    rest = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--instance", "-i") and i + 1 < len(argv):
            instance = argv[i + 1]; i += 2; continue
        if a in ("--agent", "-a") and i + 1 < len(argv):
            agent = argv[i + 1]; i += 2; continue
        if a == "--area" and i + 1 < len(argv):
            opts["area"] = argv[i + 1]; i += 2; continue
        if a in ("--unsafe", "--force", "--tests"):
            opts[a[2:]] = True; i += 1; continue
        if a.startswith("--") and "=" in a:
            k, v = a[2:].split("=", 1)
            opts[k] = v; i += 1; continue
        rest.append(a); i += 1
    if not rest or rest[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    if rest[0] == "list":
        print(json.dumps({"ok": True, "doors": doors()}))
        return 0
    if rest[0] == "wait":  # Clock 2026-11-06: client-side wait for a condition (no sleep loops in scripts)
        try:
            r = wait_main(rest[1:], instance=instance, agent=agent)
        except ConnectionError as e:
            print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
            return 2
        print(json.dumps(r, indent=1))
        return 0 if r.get("ok") else 1
    try:
        r = call(rest[0], *rest[1:], instance=instance, agent=agent, **opts)
    except ConnectionError as e:
        print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
        return 2
    print(json.dumps(r, indent=1))
    return 0 if r.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
