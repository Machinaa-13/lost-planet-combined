#!/usr/bin/env python3
"""Dev door client: send one command to a running game copy and print the JSON answer.

    python work\\door\\door.py [--instance LP2c] [--agent NAME] [--unsafe] [--area A] <command> [args...]

Instance: --instance, else env LPC_DOOR_INSTANCE, else LP2. Agent: --agent, else env LPC_AGENT, else "anon".
Exit code 0 when the answer has ok=true, 1 otherwise, 2 when no game with that door is running.
"door.py list" shows the doors that are open. "door.py wait ..." waits for a condition (door.py wait help). Commands: notes\\door.md (or "door.py help").
Use from Python: import door; door.call("read", "player", instance="LP2c", agent="keel").
Probe 2026-11-06: "door.py snap <name> <target...>" / "door.py diff <name> [--tol x] [--update]" (only what changed),
"door.py wait event <kind> [--match k=v]", --compact (-c, or env LPC_DOOR_COMPACT=1) prints answers on one line.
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
            # Roll 2026-11-28: also the short gap while the server has no listening instance (fast polling clients
            # got "no door" from a running game: roll_feel_lp1 on LP2b, 20:44); give a real game 1 s to listen again
            if time.time() > deadline - 4:
                raise ConnectionError(f"no door at {path} (game not running, or [Dev] Door=0)")
            time.sleep(0.05)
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
    return decode_answer(buf) if buf else {"ok": False, "error": "no answer"}


def decode_answer(buf):
    """one answer line -> dict. Event text can carry bytes that are not UTF-8 (a game string read from memory: the
    tracer's effect names before MissionDiff 2026-12-02): such bytes become U+FFFD instead of failing the whole answer
    (a tour's event drain used to die on one bad byte)"""
    try:
        return json.loads(buf.decode("utf-8"))
    except UnicodeDecodeError:
        return json.loads(buf.decode("utf-8", "replace"))


# ---------------------------------------------------------------- wait (Clock 2026-11-06)
WAIT_HELP = """door.py wait <target> <op> <value> [--timeout s] [--every ms]
door.py wait load [--timeout s]        area loaded and your character live (after a warp)
door.py wait settled [--timeout s]     LP2 is not changing area (no switch pending, nothing still loading, no warp
                                       queued / held / loading) for 0.5 s (WarpSafe 2026-11-30)
door.py wait frames N [--timeout s]    N more rendered game frames (time.frames; counts while paused too)
door.py wait updates N [--timeout s]   N more game updates that ran (time.updates; not while paused)
door.py wait event <kind> [--match k=v]... [--since seq] [--timeout s]   an event in the door's ring (Probe 2026-11-06):
  kind is a pattern (unit_killed, lp1_*); --match compares an event field with a pattern (class=uAk*); without --since
  only events after the wait started count (pass the seq from `door.py events seq` taken before your action)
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
        if state in ("done", "idle") and not w.get("lp2busy"):   # WarpSafe: and LP2 itself isn't changing area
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


def wait_settled(timeout=90.0, every=0.1, instance=None, agent=None, settle=0.5):
    """WarpSafe 2026-11-30: LP2 has finished changing area: no scene switch pending, nothing on sPlanetArea's stack
    still loading (warp status lp2busy false) and no warp queued / held / loading, for `settle` seconds. A chapter end
    (NEXT LEVEL), a restart or a warp leaves the scene name on the new area while it still loads for 1-2 s; a warp sent
    then died on LP2's fatal (rader_map_6_01, EndFlow 2026-11-30). The DLL holds such a warp itself now; this lets a
    scenario leave the game settled. Builds without lp2busy: the warp state only."""
    t0 = time.time()
    polls = 0
    good_since = None
    last = {}
    while True:
        w = call("warp", "status", instance=instance, agent=agent)
        polls += 1
        state = w.get("state")
        if "lp2busy" in w:   # LP2's own scene stack (a warp's "loading" also covers an opening cutscene: not a change)
            busy = bool(w.get("lp2busy")) or bool(w.get("held")) or bool(w.get("queued"))
        else:                # an older build: the warp state only
            busy = state in ("loading", "menus")
        last = {"warp": state, "lp2busy": w.get("lp2busy"), "lp2": w.get("lp2"), "scene": w.get("scene"),
                "text": w.get("text")}
        now = time.time()
        if not busy:
            good_since = good_since or now
            if now - good_since >= settle:
                r = {"ok": True, "met": True, "elapsed_s": round(now - t0 - settle, 3), "polls": polls}
                r.update(last)
                return r
        else:
            good_since = None
        if now - t0 >= timeout:
            r = {"ok": False, "met": False, "error": "LP2 still changing area after %.0f s" % timeout,
                 "elapsed_s": round(now - t0, 3), "polls": polls}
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
    if rest[0] == "settled":
        return wait_settled(timeout or 90.0, every, instance=instance, agent=agent)
    if rest[0] == "event" and len(rest) >= 2:  # Probe 2026-11-06: wait event <kind> [--match k=v ...] [--since seq]
        kind, match, since, j = rest[1], {}, None, 2
        while j < len(rest):
            if rest[j] == "--match" and j + 1 < len(rest) and "=" in rest[j + 1]:
                k, v = rest[j + 1].split("=", 1); match[k] = v; j += 2; continue
            if rest[j].startswith("--match=") and "=" in rest[j][8:]:
                k, v = rest[j][8:].split("=", 1); match[k] = v; j += 1; continue
            if rest[j] == "--since" and j + 1 < len(rest):
                since = int(rest[j + 1]); j += 2; continue
            j += 1
        return wait_event(kind, match, since=since, timeout=timeout or 30.0, every=every, instance=instance, agent=agent)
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


# ---------------------------------------------------------------- events, snap / diff (Probe 2026-11-06)
import fnmatch  # noqa: E402


def event_seq(instance=None, agent=None):
    """The seq the next event will get: take it before an action, then wait_event(..., since=seq)."""
    return int(call("events", "seq", instance=instance, agent=agent).get("next", 0))


def events(since=None, kind=None, instance=None, agent=None, limit=None):
    """Events from the ring (oldest first). since=None: the last 20."""
    a = ["since", str(since)] if since is not None else []
    if kind:
        a += ["--kind", kind]
    if limit is not None:
        a += ["--limit", str(limit)]
    return call("events", *a, instance=instance, agent=agent)


def _ev_match(e, match):
    return all(fnmatch.fnmatchcase(str(e.get(k, "")).lower(), str(v).lower()) for k, v in (match or {}).items())


def wait_event(kind, match=None, since=None, timeout=30.0, every=0.1, instance=None, agent=None):
    """Wait for an event of `kind` (pattern) whose fields match `match` {field: pattern}. Returns ok, event."""
    t0 = time.time()
    if since is None:
        since = event_seq(instance, agent)
    seen = 0
    while True:
        r = call("events", "since", str(since), "--kind", kind, instance=instance, agent=agent)
        for e in r.get("events", []):
            seen += 1
            if _ev_match(e, match):
                return {"ok": True, "met": True, "event": e, "elapsed_s": round(time.time() - t0, 3)}
        since = int(r.get("next", since))
        if time.time() - t0 >= timeout:
            return {"ok": False, "met": False, "error": "timeout", "kind": kind, "match": match, "next": since,
                    "seen_of_kind": seen, "elapsed_s": round(time.time() - t0, 3)}
        time.sleep(every)


SNAP_ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "scratch")


def _snap_path(name, agent):
    d = os.path.join(SNAP_ROOT, agent or os.environ.get("LPC_AGENT", "anon"), "snaps")
    os.makedirs(d, exist_ok=True)
    return os.path.join(d, name + ".json")


def snap_read(targets, instance=None, agent=None):
    """{target: value}. A target is a field / path / composite path (as for wait), a composite (player, camera, time,
    party, scene, status, warp) or a units query "units --kind H --fields mLife" (kept by ref, so diff names who changed)."""
    out = {}
    nu = 0
    for t in targets:
        if t.split()[0] == "units":  # stored as "units" (then "units2" ...): short keys in the diff
            nu += 1
            key = "units" if nu == 1 else "units%d" % nu
            r = call("units", *(t.split()[1:] or ["list"]), instance=instance, agent=agent)
            if not r.get("ok"):
                out[key] = {"error": r.get("error")}
                continue
            out[key] = {u.pop("ref"): u for u in r.get("units", []) if isinstance(u, dict) and "ref" in u}
        elif t in COMPOSITES:
            r = call("warp", "status", instance=instance, agent=agent) if t == "warp" else \
                call("read", t, instance=instance, agent=agent)
            out[t] = {k: v for k, v in r.items() if k != "ok"}
        else:
            ok, v, raw = read_target(t, instance=instance, agent=agent)
            out[t] = v if ok else {"error": raw.get("error")}
    return out


def snap(name, targets, instance=None, agent=None):
    data = {"time": time.time(), "instance": instance, "targets": list(targets),
            "values": snap_read(targets, instance, agent)}
    with open(_snap_path(name, agent), "w", encoding="utf-8") as f:
        json.dump(data, f)
    return {"ok": True, "name": name, "targets": len(targets), "file": _snap_path(name, agent)}


def _diff(a, b, path, tol, out):
    if isinstance(a, dict) and isinstance(b, dict):
        for k in list(a.keys()) + [k for k in b.keys() if k not in a]:
            p = "%s.%s" % (path, k) if path else str(k)
            if k not in b:
                out["removed"][p] = a[k]
            elif k not in a:
                out["added"][p] = b[k]
            else:
                _diff(a[k], b[k], p, tol, out)
        return
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        if 1 < len(a) <= 4 and all(_num(x) is not None and not isinstance(x, (str, bool)) for x in a + b):
            # a vector (pos, quat ...): one entry, old and new whole
            if max(abs(_num(x) - _num(y)) for x, y in zip(a, b)) > tol:
                out["changed"][path] = [a, b]
            else:
                out["same"] += 1
            return
        for i, (x, y) in enumerate(zip(a, b)):
            _diff(x, y, "%s.%d" % (path, i), tol, out)
        return
    na, nb = _num(a), _num(b)
    if na is not None and nb is not None and not isinstance(a, str) and not isinstance(b, str):
        if abs(na - nb) > tol:
            out["changed"][path] = [a, b]
        else:
            out["same"] += 1
    elif a != b:
        out["changed"][path] = [a, b]
    else:
        out["same"] += 1


def diff(name, tol=0.05, update=False, instance=None, agent=None):
    """Re-read a snapshot's targets: only what changed (numbers beyond tol), what appeared, what went away."""
    p = _snap_path(name, agent)
    if not os.path.exists(p):
        return {"ok": False, "error": "no snapshot %s (%s)" % (name, p)}
    old = json.load(open(p, encoding="utf-8"))
    new = snap_read(old["targets"], instance or old.get("instance"), agent)
    out = {"changed": {}, "added": {}, "removed": {}, "same": 0}
    _diff(old["values"], new, "", tol, out)
    r = {"ok": True, "name": name, "age_s": round(time.time() - old["time"], 1), "tol": tol}
    for k in ("changed", "added", "removed"):
        if out[k]:
            r[k] = out[k]
    r["unchanged"] = out["same"]
    if update:
        old["values"], old["time"] = new, time.time()
        with open(p, "w", encoding="utf-8") as f:
            json.dump(old, f)
    return r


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
        if a in ("--compact", "-c"):  # Probe 2026-11-06: one-line answers
            opts["_compact"] = True; i += 1; continue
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
    compact = opts.pop("_compact", False) or os.environ.get("LPC_DOOR_COMPACT") == "1"  # Probe 2026-11-06
    dump = (lambda r: json.dumps(r, separators=(",", ":"))) if compact else (lambda r: json.dumps(r, indent=1))  # Probe
    if rest[0] in ("snap", "diff"):  # Probe 2026-11-06: client-side snapshots (work/scratch/<agent>/snaps)
        try:
            if rest[0] == "snap":
                if len(rest) < 3:
                    r = {"ok": False, "error": "snap <name> <target> [target...] (a target with spaces in quotes)"}
                else:
                    r = snap(rest[1], rest[2:], instance=instance, agent=agent)
            else:
                tol, upd, nm, j = 0.05, False, None, 1
                while j < len(rest):
                    if rest[j] == "--tol" and j + 1 < len(rest):
                        tol = float(rest[j + 1]); j += 2; continue
                    if rest[j] == "--update":
                        upd = True; j += 1; continue
                    nm = nm or rest[j]; j += 1
                r = diff(nm, tol, upd, instance=instance, agent=agent) if nm else \
                    {"ok": False, "error": "diff <name> [--tol x] [--update]"}
        except ConnectionError as e:
            print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
            return 2
        print(dump(r))
        return 0 if r.get("ok") else 1
    if rest[0] == "wait":  # Clock 2026-11-06: client-side wait for a condition (no sleep loops in scripts)
        try:
            r = wait_main(rest[1:], instance=instance, agent=agent)
        except ConnectionError as e:
            print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
            return 2
        print(dump(r))  # Probe 2026-11-06: --compact
        return 0 if r.get("ok") else 1
    try:
        r = call(rest[0], *rest[1:], instance=instance, agent=agent, **opts)
    except ConnectionError as e:
        print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
        return 2
    print(dump(r))  # Probe 2026-11-06: --compact
    return 0 if r.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
