"""install.py --staged: convert beside the game, then swap the finished files in (Turbo3, 2026-12-24).

Without it install.py runs every converter straight into game\\LP2, so Chris can't play for as long as they take (train 39's
49 steps: 19 min), and a run that breaks half-way leaves the game half-converted. Here:

 1. game\\LP2-install\\nativePC\\lpc becomes a clone of game\\LP2's (hard links; game\\LP2 itself is only read)
 2. every step runs into the clone the way the merge train runs it, all in stepbox.py's write sandbox, which gives a linked
    file its own copy before it is written and refuses writes anywhere else. Chris can play meanwhile
 3. compare: which files are new, changed or gone. Then the short part, only while the game is closed: those files go into
    game\\LP2 one rename each; the old ones are kept in scratch\\merge\\install\\<id>\\before. A failure half-way puts
    everything back; a run that was killed half-way is put back by the next install (journal.json)

Not possible = NotStaged, before game\\LP2 was touched; install.py then does it the old way: a step the sandbox can't run, or
one that looks at a game\\LP2 file an earlier step of this run has changed (it would see the old one).
"""
import filecmp
import json
import os
import shutil
import subprocess
import sys
import time

import mergelib as ml

STAGE = "LP2-install"          # the demo converters take a copy's name only when it starts with "LP2"
TEMP = (".train-tmp", ".stepbox-cow", ".install-tmp")


class NotStaged(Exception):
    pass


def lpc(copy):
    return os.path.join(ml.GAME, copy, "nativePC", "lpc")


def files(root):
    """{relative path: os.stat_result} of every file under root (os.stat, not the folder entry: that has no file number)"""
    out = {}
    for dp, _, fs in os.walk(root):
        for f in fs:
            p = os.path.join(dp, f)
            out[os.path.relpath(p, root)] = os.stat(p)
    return out


def ident(st):
    return (st.st_ino, st.st_size, st.st_mtime_ns)


def lower(d):
    return {k.lower(): k for k in d}


# ---------------------------------------------------------------- 1. the clone
def clone(src, dst, aside):
    """dst = src, file by file as hard links. Files only dst has are moved to aside (never deleted). Returns src's
    {rel: ident} at that moment."""
    a, b = files(src), files(dst) if os.path.isdir(dst) else {}
    la = lower(a)
    for rel, st in b.items():
        k = la.get(rel.lower())
        if k is None:
            t = os.path.join(aside, rel)
            os.makedirs(os.path.dirname(t), exist_ok=True)
            os.replace(os.path.join(dst, rel), t)
    lb = lower(b)
    for rel, st in a.items():
        k = lb.get(rel.lower())
        if k is not None and b[k].st_ino == st.st_ino:
            continue
        d = os.path.join(dst, rel)
        os.makedirs(os.path.dirname(d), exist_ok=True)
        tmp = d + ".install-tmp"
        if os.path.exists(tmp):
            os.remove(tmp)
        os.link(os.path.join(src, rel), tmp)
        os.replace(tmp, d)
    os.makedirs(dst, exist_ok=True)
    return {rel: ident(st) for rel, st in a.items()}


# ---------------------------------------------------------------- 2. the steps
def looked_at_changed(rep, target_lpc, changed):
    """The target's own files this step read, or looked for, that an earlier step has already made new in the clone"""
    root = os.path.normcase(target_lpc) + os.sep
    out = []
    for k in ("read", "missing", "probed"):
        for p in rep.get(k) or []:
            n = os.path.normcase(p)
            if n.startswith(root) and n[len(root):] in changed and n[len(root):] not in out:
                out.append(n[len(root):])
    for p in rep.get("listed") or []:          # a listing shows every file straight inside it
        n = os.path.normcase(p)
        if (n + os.sep).startswith(root):
            d = n[len(root):] if len(n) > len(root) else ""
            out += [c for c in changed if os.path.dirname(c) == d and c not in out]
    return out


def run_steps(I, steps, checkout, target, done_before, say, stop):
    """Runs the steps into the clone. Sets each step's rc / seconds / log. Raises NotStaged."""
    import steps as stp
    import train
    from install import base
    changed = set()          # lower-case rel paths written so far
    root = lpc(STAGE)
    for i, s in enumerate(steps):
        if s.key in done_before:
            say("  %2d. done before: %s" % (i + 1, s.key))
            continue
        stop("data step %d (%s)" % (i + 1, s.key))
        log = os.path.join(I.out, "step-%02d-%s.log" % (i + 1, base(s.script)))
        rep = os.path.join(I.out, "step-%02d.box.json" % (i + 1))
        os.makedirs(I.out, exist_ok=True)
        data_out = None
        if s.kind == "data":
            why = train.data_cmd_problem("python " + s.key)
            if why:
                raise NotStaged("step %d (%s): %s" % (i + 1, s.key, why))
            data_out = os.path.join(os.path.dirname(root), "lpc-train-data")     # the converters know this name
            if os.path.isdir(data_out):
                shutil.rmtree(data_out)
            os.makedirs(data_out)
        res = stp.run_boxed(checkout, s.script, s.args, STAGE, log, rep, data_out=data_out, protect=target, snapshot=False)
        if stp.sandbox_limited(res):
            why = [res["text"].strip()[:200]] if res["rc"] is None else stp.explain(res, checkout)
            raise NotStaged("step %d (%s) can't run in the sandbox: %s" % (i + 1, s.key, "; ".join(why)[:300]))
        old = looked_at_changed(res["rep"], lpc(target), changed)
        if old:
            raise NotStaged("step %d (%s) looks at game\\%s's own %s, which an earlier step of this install makes new" % (
                i + 1, s.key, target, ", ".join(old[:3])))
        if data_out:
            res["outputs"] = sorted(files(data_out))
            if res["rc"] == 0:
                for rel in res["outputs"]:
                    train.put_file(os.path.join(data_out, rel), os.path.join(root, rel))
            shutil.rmtree(data_out)
        s.rc, s.seconds, s.log = res["rc"], res["seconds"], log
        if res["rc"] == 0 or not data_out:
            changed.update(os.path.normcase(rel) for rel in res["outputs"])
        changed.update(os.path.normcase(os.path.relpath(p, root)) for p in res["rep"].get("removed") or []
                       if os.path.normcase(p).startswith(os.path.normcase(root) + os.sep))
        last = [l for l in res["text"].splitlines() if l.strip()][-2:]
        say("  %2d. [%s] %s (%.0f s), %d file(s)  %s" % (i + 1, s.rc, s.key, s.seconds, len(res["outputs"]),
                                                        " | ".join(last)[:160]))


# ---------------------------------------------------------------- 3. what changed, and the swap
def compare(target_lpc, stage_lpc, expect):
    """(new, changed, gone): what the steps did to the clone since it was made (expect = clone()'s result), by content. Not
    "how it differs from the game now": Chris may have played and saved a layout meanwhile, and that one is his."""
    b = files(stage_lpc)
    a = files(target_lpc)
    la, lb, le = lower(a), lower(b), lower(expect)
    new, changed = [], []
    for rel, st in sorted(b.items()):
        if rel.lower().endswith(TEMP):
            continue
        e, k = le.get(rel.lower()), la.get(rel.lower())
        if e is not None and expect[e][0] == st.st_ino:
            continue                                  # still the link the clone was made with
        if k is None:
            new.append(rel)
        elif not filecmp.cmp(os.path.join(target_lpc, k), os.path.join(stage_lpc, rel), False):
            changed.append(rel)
    return new, changed, sorted(rel for rel in expect if rel.lower() not in lb and rel.lower() in la)


def _write_json(p, obj):
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, p)


def _retry(fn, *a, tries=20):
    """another game copy may have the same linked file open for a moment"""
    for i in range(tries):
        try:
            return fn(*a)
        except PermissionError:
            if i == tries - 1:
                raise
            time.sleep(0.5)


def journal_path(target):
    return os.path.join(ml.GAME, target, "LPC.install_journal.json")


def moved(target, touched, expect, say):
    """Files of the target that somebody else changed since the clone was made ([] = none). The game's own ones
    (saveguard.LPC_SKIP: Construct's maps and saves) don't count, unless this install writes the same file."""
    import saveguard
    own = tuple(p[len("nativepc/lpc/"):].replace("/", os.sep) for p in saveguard.LPC_SKIP)
    now = {rel: ident(st) for rel, st in files(lpc(target)).items()}
    d = sorted(k for k in set(now) | set(expect) if now.get(k) != expect.get(k))
    ours = {rel.lower() for rel in touched}
    his = [k for k in d if k.lower().startswith(own) and k.lower() not in ours]
    if his:
        say("  %d file(s) the game itself wrote meanwhile stay as they are: %s" % (len(his), ", ".join(his[:4])))
    return [k for k in d if k not in his]


def swap(target, new, changed, gone, before, say, expect=None):
    """The files into game\\<target>\\nativePC\\lpc. Everything slow (copies, checks) first, then one rename per file. On any
    error the old state comes back and the error is raised. expect: clone()'s result, which the target must still
    be (moved)."""
    src, dst = lpc(STAGE), lpc(target)
    ready = os.path.join(os.path.dirname(dst), "lpc-install-ready")
    if os.path.isdir(ready):
        shutil.rmtree(ready)       # a killed run's prepared files: copies of its clone's, nothing else
    for rel in new + changed:
        t = os.path.join(ready, rel)
        os.makedirs(os.path.dirname(t), exist_ok=True)
        shutil.copy2(os.path.join(src, rel), t)
        if not filecmp.cmp(os.path.join(src, rel), t, False):
            raise OSError("%s: the prepared copy differs" % rel)
    if expect is not None:
        d = moved(target, new + changed + gone, expect, say)
        if d:
            shutil.rmtree(ready)
            raise OSError("game\\%s's lpc changed while the steps ran (%d file(s): %s)" % (target, len(d), ", ".join(d[:4])))
    os.makedirs(before, exist_ok=True)
    j = {"target": target, "before": before, "new": new, "changed": changed, "gone": gone}
    _write_json(journal_path(target), j)
    t0 = time.time()
    try:
        for rel in changed + gone:
            b = os.path.join(before, rel)
            os.makedirs(os.path.dirname(b), exist_ok=True)
            os.link(os.path.join(dst, rel), b)
        for rel in new + changed:
            d = os.path.join(dst, rel)
            os.makedirs(os.path.dirname(d), exist_ok=True)
            _retry(os.replace, os.path.join(ready, rel), d)
        for rel in gone:
            _retry(os.remove, os.path.join(dst, rel))       # its old version is in before\
    except BaseException:
        put_back(target, say)
        raise
    os.remove(journal_path(target))
    shutil.rmtree(ready, ignore_errors=True)
    return time.time() - t0


def put_back(target, say):
    """game\\<target> as it was before a swap that didn't finish (its journal). True when there was one."""
    try:
        with open(journal_path(target), encoding="utf-8") as f:
            j = json.load(f)
    except FileNotFoundError:
        return False
    dst, n = lpc(target), 0
    aside = os.path.join(os.path.dirname(j["before"]), "taken-back")
    for rel in j["changed"] + j["gone"]:
        b, d = os.path.join(j["before"], rel), os.path.join(dst, rel)
        if not os.path.exists(b):
            continue                   # not reached yet: the old file is still in place
        if os.path.exists(d) and os.path.samefile(b, d):
            continue
        tmp = d + ".install-tmp"
        if os.path.exists(tmp):
            os.remove(tmp)
        os.link(b, tmp)
        _retry(os.replace, tmp, d)
        n += 1
    for rel in j["new"]:
        d = os.path.join(dst, rel)
        if os.path.exists(d):
            t = os.path.join(aside, rel)
            os.makedirs(os.path.dirname(t), exist_ok=True)
            _retry(os.replace, d, t)
            n += 1
    os.remove(journal_path(target))
    say("  the swap didn't finish: %d file(s) of game\\%s put back as they were" % (n, target))
    return True


def wait_closed(target, running, say, stop, minutes, poll=5.0):
    """True once game\\<target> isn't running (at most minutes)"""
    t0, said = time.time(), False
    while running().get(target):
        if not said:
            say("  READY, but game\\%s runs%s: waiting for it to close (at most %d min; nothing in it has changed)" % (
                target, ": Chris is playing" if target == "LP2" else "", minutes))
            said = True
        if time.time() - t0 > minutes * 60:
            return False
        stop("the swap")
        time.sleep(poll)
    return True
