#!/usr/bin/env python3
"""Dev door client: send one command to a running game copy and print the JSON answer.

    python work\\door\\door.py [--instance LP2c] [--agent NAME] [--unsafe] [--area A] <command> [args...]

Instance: --instance, else env LPC_DOOR_INSTANCE, else LP2. Agent: --agent, else env LPC_AGENT, else "anon".
Exit code 0 when the answer has ok=true, 1 otherwise, 2 when no game with that door is running.
"door.py list" shows the doors that are open. Commands: notes\\door.md (or "door.py help").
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
    try:
        r = call(rest[0], *rest[1:], instance=instance, agent=agent, **opts)
    except ConnectionError as e:
        print(json.dumps({"ok": False, "error": str(e), "open_doors": doors()}))
        return 2
    print(json.dumps(r, indent=1))
    return 0 if r.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
