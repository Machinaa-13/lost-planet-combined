#!/usr/bin/env python3
"""The guard of Chris's lpc data (Turbo3 2026-12-24): nobody writes game\\LP2\\nativePC\\lpc through a copy's hard link.

    python work\\merge\\test_lpcguard.py            everything below, in temp folders (no game, no real copy)
    python work\\merge\\test_lpcguard.py --list     every raw write left in the converters, with its place

 1. lp1-port\\lpcio.py: whatever way a file is written, its twin (the other copy's hard link) keeps the old content
 2. the converters: every write in the converter folders goes through lpcio. A new raw write is refused, also by
    gate.py --queue (problems_of_branch)
 3. gamecopy\\saveguard.py's lpc alarm: silent when only install.py wrote; names the file otherwise
 4. scenarios\\run.py, merge\\train.py, merge\\install.py stop on it
 5. the program files: the alarm covers them, gamecopy\\install_build.ps1 never writes through a link, pool.py claim warns
"""
import argparse
import ast
import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
CONVERTERS = ("lp1-port", "motion", "menu-music", "ui-assets", "osf", "xfs")
# raw writes that never reach a game folder: {file: (how many, where they go)}
RAW_OK = {
    "lp1-port/lpcio.py": (99, "the helper itself"),
    "lp1-port/lpc_sandbox.py": (99, "wraps the calls"),
    "lp1-port/build_all.py": (6, "logs, reports and inputs in its own work folder"),
    "lp1-port/build_all_walk.py": (2, "log and results in scratch"),
    "lp1-port/convert_all.py": (6, "reports and backups in scratch\\sweep"),
    "lp1-port/coverage_report.py": (3, "reports"),
    "lp1-port/coverage_tour.py": (4, "LPC.warp, shots and results in scratch"),
    "lp1-port/batch_mod.py": (1, "progress in scratch"),
    "lp1-port/lp1_ak10.py": (1, "backup in scratch"),
    "lp1-port/lp1_ak10_model.py": (1, "backup in scratch"),
    "lp1-port/lp1_akrid.py": (1, "backup in scratch"),
    "lp1-port/lp1_audit.py": (1, "report"),
    "lp1-port/lp1_char.py": (3, "backup and report in scratch; the .mod dump goes where the command says"),
    "lp1-port/lp1_crumble.py": (1, "crumble_data beside the script"),
    "lp1-port/lp1_demo.py": (1, "report in scratch"),
    "lp1-port/lp1_effects.py": (1, "backup in scratch"),
    "lp1-port/lp1_mod.py": (1, "OBJ dump where the command says"),
    "lp1-port/lp1_osf.py": (3, "caches in scratch"),
    "lp1-port/lp1_sound.py": (1, "progress in scratch"),
    "lp1-port/qa_inventory.py": (3, "report folder"),
    "lp1-port/redirect_check.py": (1, "report"),
    "lp1-port/survey_mod.py": (2, "report"),
    "lp1-port/lp1_geo.py": (2, "OBJ dumps where the command says"),
    "lp1-port/lp1_lookimg.py": (2, "cache and picture sheets in scratch"),
    "lp1-port/lp1_mission_survey.py": (1, "report"),
    "lp1-port/lp1_sound_inv.py": (1, "report in scratch"),
    "lp1-port/lp1_speakers.py": (1, "check pictures in scratch"),
    "lp1-port/lp1_type_ids.py": (1, "lp1_type_ids.csv beside the script"),
    "lp1-port/lp2_efl.py": (1, "text dump where the command says"),
    "lp1-port/objview.py": (1, "check picture"),
    "lp1-port/qa_render.py": (1, "check picture"),
    "lp1-port/survey.py": (1, "report"),
    "osf/make_class_table.py": (1, "its csv beside the script"),
    "osf/osf.py": (2, "a new .json / .rebuilt beside the given file"),
    "xfs/xfs_convert.py": (2, "a new .json / .rebuilt beside the given file"),
    "lp1-port/test_scenery_formats.py": (99, "a test in a temp folder"),
}


def raw_writes(src):
    """[(line, text)] of the calls that write a file in place: open(.., w / a / x / +), np.save*, shutil copies,
    write_bytes / write_text / tofile. A temp name (tmp, .new) in the path is not in place. Every function that
    writes for them (arc.save, write_png) is in the same folders and is checked there."""
    lines, out = src.split("\n"), []
    for n in ast.walk(ast.parse(src)):
        if not isinstance(n, ast.Call):
            continue
        fn, target = ast.unparse(n.func), None
        if fn in ("open", "io.open", "builtins.open"):
            m = n.args[1] if len(n.args) > 1 else next((k.value for k in n.keywords if k.arg == "mode"), None)
            if m is not None and (not isinstance(m, ast.Constant) or any(c in str(m.value) for c in "wax+")):
                target = n.args[0]
        elif fn in ("np.save", "np.savez", "np.savez_compressed", "numpy.save", "numpy.savez") and n.args:
            target = n.args[0]
            if isinstance(target, ast.Name) and target.id in ("f", "fh", "out"):
                continue        # into an open file
        elif fn in ("shutil.copyfile", "shutil.copy", "shutil.copy2", "shutil.move") and len(n.args) > 1:
            target = n.args[1]
        elif fn.endswith((".write_bytes", ".write_text", ".tofile")):
            target = n.func
        if target is None:
            continue
        t = ast.unparse(target).lower()
        if "tmp" in t or ".new" in t:
            continue
        out.append((n.lineno, lines[n.lineno - 1].strip()[:140]))
    return sorted(out)


def problems(files):
    """{file: why} for {file: text}"""
    out = {}
    for f, src in sorted(files.items()):
        try:
            w = raw_writes(src)
        except SyntaxError as e:
            out[f] = "does not parse: %s" % e
            continue
        if len(w) > RAW_OK.get(f, (0, ""))[0]:
            out[f] = "writes in place, line %s" % "; ".join("%d: %s" % x for x in w)
    return out


def is_converter(f):
    return f.endswith(".py") and f.split("/")[0] in CONVERTERS


def problems_of_branch(work, branch, main="main"):
    """problems() of the converters a branch adds or changes, as they are once merged (gate.py --queue asks)."""
    def git(*a):
        return subprocess.run(["git", "-C", work] + list(a), capture_output=True, text=True, encoding="utf-8",
                              errors="replace")
    m = git("merge-tree", "--write-tree", main, branch)
    if m.returncode:
        return {}
    tree = m.stdout.split()[0]
    names = git("diff", "--name-only", "--diff-filter=AMR", main, tree, "--", *CONVERTERS).stdout.splitlines()
    return problems({f: git("show", tree + ":" + f).stdout.lstrip("\ufeff") for f in names if is_converter(f)})


# ---------------------------------------------------------------- the tests
def rd(p):
    with open(p, "rb") as f:
        return f.read()


def put(p, b):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(b)


def twins(d, name, b=b"old content"):
    a, c = os.path.join(d, "LP2", name), os.path.join(d, "LP2x", name)
    put(a, b)
    os.makedirs(os.path.dirname(c), exist_ok=True)
    os.link(a, c)
    return a, c


def test_helper(d):
    import lpcio

    def w_with(p):
        with lpcio.open(p, "wb") as f:
            f.write(b"new")

    def w_append(p):
        with lpcio.open(p, "a") as f:
            f.write("+")

    def w_rplus(p):
        with lpcio.open(p, "r+b") as f:
            f.seek(4)
            f.write(b"CONTENT")
    src = os.path.join(d, "src.bin")
    put(src, b"copied")
    ways = {"with": (w_with, b"new"), "append": (w_append, b"old content+"), "r+": (w_rplus, b"old CONTENT"),
            "write bytes": (lambda p: lpcio.write(p, b"x"), b"x"),
            "write text": (lambda p: lpcio.write(p, "a\n", newline="\r\n"), b"a\r\n"),
            "dump": (lambda p: lpcio.dump({"a": 1}, p), b'{"a": 1}'),
            "copyfile": (lambda p: lpcio.copyfile(src, p), b"copied"),
            "copy2": (lambda p: lpcio.copy2(src, p), b"copied")}
    try:
        import numpy as np

        def w_np(p):
            with lpcio.open(p, "wb") as f:
                np.save(f, np.arange(3, dtype=np.uint8))
        ways["np.save"] = (w_np, None)
    except ImportError:
        pass
    try:
        from PIL import Image

        def w_pil(p):
            with lpcio.open(p, "wb") as f:
                Image.new("RGB", (4, 4)).save(f, "PNG")
        ways["PIL"] = (w_pil, None)
    except ImportError:
        pass
    for n, (fn, want) in ways.items():
        a, c = twins(d, "h/%s.bin" % n.replace("+", "p"))
        fn(c)
        assert rd(a) == b"old content", "%s wrote through the link" % n
        assert rd(c) == want if want is not None else len(rd(c)) > 20, (n, rd(c))
        assert os.stat(c).st_nlink == 1 and not os.path.exists(c + ".tmp"), n
    # the control: this is what the accident was
    a, c = twins(d, "h/control.bin")
    put(c, b"in place")
    assert rd(a) == b"in place"
    # a converter that fails half-way, an empty result, a forgotten close: the old file stays whole
    a, c = twins(d, "h/fail.bin")
    try:
        with lpcio.open(c, "wb") as f:
            f.write(b"half")
            raise KeyError("converter bug")
    except KeyError:
        pass
    assert rd(c) == b"old content" and not os.path.exists(c + ".tmp")
    try:
        lpcio.write(c, b"")
        raise AssertionError("an empty file replaced one with content")
    except ValueError:
        pass
    assert rd(c) == b"old content"
    lpcio.write(c, b"", allow_empty=True)
    assert rd(c) == b"" and rd(a) == b"old content"
    a, c = twins(d, "h/forgot.bin")
    err = io.StringIO()
    with contextlib.redirect_stderr(err):
        f = lpcio.open(c, "wb")
        f.write(b"never closed")
        del f
    assert rd(c) == b"old content" and "never closed" in err.getvalue()
    # a rest of a stopped run that is a hard link itself
    a, c = twins(d, "h/rest.bin.tmp")
    lpcio.write(c[:-4], b"new")
    assert rd(a) == b"old content" and rd(c[:-4]) == b"new"
    import mtlib
    a, c = twins(d, "h/x.arc")
    arc = mtlib.Arc.__new__(mtlib.Arc)
    arc.version, arc.entries = 8, []
    arc.save(c, version=8)
    assert rd(a) == b"old content" and rd(c)[:4] == b"ARC\0"


def tree_files():
    n = subprocess.run(["git", "-C", TOP, "ls-files", "--cached", "--others", "--exclude-standard", "--", *CONVERTERS],
                       capture_output=True, text=True).stdout.splitlines()
    out = {}
    for f in n:
        if is_converter(f) and os.path.exists(os.path.join(TOP, f)):
            with open(os.path.join(TOP, f), encoding="utf-8-sig", errors="replace") as fh:
                out[f] = fh.read()
    return out


def test_converters(d):
    bad = ["open(p, 'wb').write(b)", "with open(os.path.join(folder, st + '.png'), 'wb') as f:\n    f.write(b)",
           "open(p, mode='r+b')", "np.save(path, a)", "shutil.copyfile(a, os.path.join(lpc, n))", "Path(p).write_bytes(b)",
           "open(p, m)"]
    good = ["open(p, 'rb')", "open(p)", "with lpcio.open(p, 'wb') as f:\n    np.save(f, a)", "lpcio.copyfile(a, b)",
            "open(p + '.tmp', 'wb').write(b)\nos.replace(p + '.tmp', p)"]
    for s in bad:
        assert problems({"lp1-port/x.py": s}), "not seen: " + s
    for s in good:
        assert not problems({"lp1-port/x.py": s}), "wrongly refused: " + s
    files = tree_files()
    assert len(files) > 100, len(files)
    p = problems(files)
    assert not p, "raw writes (use lp1-port\\lpcio.py):\n  " + "\n  ".join("%s: %s" % x for x in p.items())


@contextlib.contextmanager
def made_up_game(d):
    """saveguard on a made-up game folder: LP2 with 60 files, LP2x with hard links to them"""
    import saveguard as sg
    keep = {k: getattr(sg, k) for k in ("GAME", "LPC_ROOT", "LPC_GUARD", "LPC_REF", "LPC_LOG", "INSTALL_LOCK", "LPC_SAMPLE")}
    root, copy = os.path.join(d, "LP2", "nativePC", "lpc"), os.path.join(d, "LP2x", "nativePC", "lpc")
    sg.GAME = d
    sg.LPC_ROOT, sg.LPC_GUARD = os.path.join(d, "LP2"), os.path.join(d, "lpc-guard")
    sg.LPC_REF, sg.LPC_LOG = os.path.join(sg.LPC_GUARD, "reference.json"), os.path.join(sg.LPC_GUARD, "alarm.log")
    sg.INSTALL_LOCK, sg.LPC_SAMPLE = os.path.join(d, "install.lock"), 1000
    for i in range(60):
        n = "s%03d/f%d.bin" % (100 + i % 5, i)
        put(os.path.join(root, n), b"%d" % i * 50)
        os.makedirs(os.path.dirname(os.path.join(copy, n)), exist_ok=True)
        os.link(os.path.join(root, n), os.path.join(copy, n))
    try:
        yield sg, root, copy
    finally:
        for k, v in keep.items():
            setattr(sg, k, v)


L = "nativePC/lpc/"


def quiet(fn, *a, **k):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        r = fn(*a, **k)
    return r, out.getvalue()


def test_alarm(d):
    with made_up_game(d) as (sg, root, copy):
        assert sg.lpc_check() == ([], sg.lpc_check()[1]) and "no reference" in sg.lpc_check()[1]
        assert sg.lpc_reference("test") == (60, 60) and sg.lpc_check() == ([], "")
        assert sg.lpc_reference("test") == (60, 0)          # nothing moved: nothing read
        # the accident: in place, through the copy's link
        v = os.path.join(copy, "s101", "f1.bin")
        put(v, b"hud")
        c, _ = sg.lpc_check()
        assert [x[0] for x in c] == [L + "s101/f1.bin"] and "other content (50 -> 3 bytes" in c[0][1], c
        r, said = quiet(sg.lpc_guard, "test")
        assert r and "LPC ALARM" in said and "s101/f1.bin" in said and "s101/f1.bin" in rd(sg.LPC_LOG).decode()
        # accepted by the lead
        quiet(sg.lpc_accept, ["nativePC\\lpc\\s101\\f1.bin"], "lead")
        assert sg.lpc_check() == ([], "")
        # the right way: the copy gets its own file, game\LP2 keeps its own
        import lpcio
        lpcio.write(os.path.join(copy, "s102", "f2.bin"), b"new")
        assert sg.lpc_check() == ([], "")
        # only the date moved: no alarm
        os.utime(os.path.join(copy, "s103", "f3.bin"))
        assert sg.lpc_check() == ([], "")
        # same size and date, other content: the sample finds it (here it covers every file)
        p = os.path.join(copy, "s104", "f4.bin")
        st = os.stat(p)
        put(p, b"5" * 50)
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
        assert [x[0] for x in sg.lpc_check()[0]] == [L + "s104/f4.bin"]
        quiet(sg.lpc_accept, ["all"], "lead")
        # new, gone; the game's own folder doesn't count
        put(os.path.join(root, "extra.txt"), b"x")
        os.remove(os.path.join(root, "s100", "f0.bin"))
        put(os.path.join(root, "construct", "map.json"), b"x")
        assert {x[0]: x[1].split()[1] for x in sg.lpc_check()[0]} == {L + "extra.txt": "new", L + "s100/f0.bin": "gone"}
        # an install is running: not compared; its lock left behind by a dead process: compared
        with open(sg.INSTALL_LOCK, "w") as f:
            f.write("%d x" % os.getpid())
        assert sg.lpc_check()[0] == [] and "install.py is running" in sg.lpc_check()[1]
        assert len(sg.lpc_check(own_install=True)[0]) == 2
        with open(sg.INSTALL_LOCK, "w") as f:
            f.write("999999 x")
        assert len(sg.lpc_check()[0]) == 2
        assert sg.lpc_reference("install")[0] == 60 and sg.lpc_check() == ([], "")


def test_stops(d):
    with made_up_game(d) as (sg, root, copy):
        sg.lpc_reference("test")
        # --- the scenario runner, with a made-up copy and scenario
        import run
        suite = os.path.join(d, "suite")
        put(os.path.join(suite, "one.py"), b"NAME = 'one'\nTAGS = ()\ndef run(s):\n    pass\n")
        out, ran = os.path.join(d, "r.json"), []
        keep = (run.door_up, run.run_one, run.hang_files, run.history_add, sys.argv, os.environ.pop("LPC_RUN_CONTEXT", None))
        act = {"do": lambda: None}

        def one(p, *a):
            ran.append(p)
            act["do"]()
            return {"scenario": "one.py", "name": "one", "verdict": "PASS", "seconds": 0, "checks": [], "numbers": {}}
        run.door_up, run.run_one, run.hang_files, run.history_add = lambda c: True, one, lambda c: [], lambda *a: None
        sys.argv = ["run.py", suite, "--copy", "LP2x", "--json", out]
        try:
            rc, said = quiet(run.main)
            assert rc == 0 and len(ran) == 1, (rc, said)
            act["do"] = lambda: put(os.path.join(copy, "s101", "f1.bin"), b"written by a scenario")
            rc, said = quiet(run.main)
            j = json.loads(rd(out))
            assert rc == 9 and j["lpc_alarm"] and j["verdict"] == "FAIL" and "s101/f1.bin" in said and "one.py" in said, (rc, said)
            rc, said = quiet(run.main)
            assert rc == 9 and len(ran) == 2 and "REFUSED" in said, (rc, said)     # nothing runs before the lead looked
            os.environ["LPC_RUN_CONTEXT"] = "train x"
            act["do"] = lambda: None
            assert quiet(run.main)[0] == 0          # inside a train the train looks, once
        finally:
            run.door_up, run.run_one, run.hang_files, run.history_add, sys.argv = keep[:5]
            os.environ.pop("LPC_RUN_CONTEXT", None)
            if keep[5]:
                os.environ["LPC_RUN_CONTEXT"] = keep[5]
        # --- the train
        import train
        keep, ran = (train.run_train, train._saveguard), []
        train._saveguard = lambda: sg
        train.run_train = lambda a: ran.append(1) or 0
        try:
            rc, said = quiet(train.run_train_guarded, None)
            assert rc == 9 and not ran and "no train starts" in said
            quiet(sg.lpc_accept, ["all"], "lead")
            assert quiet(train.run_train_guarded, None)[0] == 0 and ran
            train.run_train = lambda a: put(os.path.join(copy, "s102", "f7.bin"), b"y") or 0
            rc, said = quiet(train.run_train_guarded, None)
            assert rc == 9 and "s102/f7.bin" in said
        finally:
            train.run_train, train._saveguard = keep
        # --- the install: refuses to make the accident its reference; goes on after its own killed run

        import install

        class I:
            id, lines = "x", []
            def say(self, s):
                self.lines.append(s)
        i = I()
        assert quiet(install.lpc_changed, i, {})[0] is True and "REFUSED" in i.lines[-1]
        assert quiet(install.lpc_changed, i, {"in_progress": {"started": "2020-01-01T00:00:00"}})[0] is True
        assert quiet(install.lpc_changed, i, {"in_progress": {"started": "2099-01-01T00:00:00"}})[0] is False
        install.lpc_reference(i)
        assert "reference written (60 files" in i.lines[-1], i.lines[-1]
        assert quiet(install.lpc_changed, i, {})[0] is False


def test_program(d):
    with made_up_game(d) as (sg, root, copy):
        g, c = os.path.join(d, "LP2"), os.path.join(d, "LP2x")
        for f in ("dinput8.dll", "xlive.dll", "LPC.sym", "LPC.types", "LPC.ini", "LP2DX11.exe"):
            put(os.path.join(g, f), f.encode() * 9)
        for f in ("dinput8.dll", "LP2DX11.exe"):
            os.link(os.path.join(g, f), os.path.join(c, f))
        for f in ("LPC.sym", "LPC.ini"):
            put(os.path.join(c, f), b"own")
        # the copy's DLL is Chris's: said at the claim; the exe is shared on purpose
        said = []
        assert sg.shared_warning("LP2x", said.append) and len(said) == 1, said
        assert "LP2x\\dinput8.dll is the same file as game\\LP2\\dinput8.dll" in said[0] and "CHRIS" in said[0], said
        assert sg.shared_files("LP2x") == [("dinput8.dll", ["game\\LP2"])]
        sg.lpc_reference("test")
        assert sg.lpc_check() == ([], "")
        # Squad7's case: a test build written through the copy's DLL
        put(os.path.join(c, "dinput8.dll"), b"test build")
        assert [x[0] for x in sg.lpc_check()[0]] == ["dinput8.dll"]
        quiet(sg.lpc_accept, ["all"], "lead")
        # LPC.ini: somebody else's change alarms, Chris's own (the game ran since) doesn't; a DLL alarms either way
        put(os.path.join(g, "LPC.ini"), b"changed")
        assert [x[0] for x in sg.lpc_check()[0]] == ["LPC.ini"]
        put(os.path.join(g, "LPC.log"), b"started")
        t = time.time() + 60
        os.utime(os.path.join(g, "LPC.log"), (t, t))
        assert sg.lpc_check() == ([], "")
        put(os.path.join(g, "xlive.dll"), b"other")
        assert [x[0] for x in sg.lpc_check()[0]] == ["xlive.dll"]


def test_install_build(d):
    """The real script in a made-up tree: ...\\work\\gamecopy\\install_build.ps1, ...\\game\\LP2 and LP2x"""
    import ctypes
    import shutil
    ps = os.path.join(d, "work", "gamecopy", "install_build.ps1")
    os.makedirs(os.path.dirname(ps))
    shutil.copyfile(os.path.join(TOP, "gamecopy", "install_build.ps1"), ps)
    g, c, b = os.path.join(d, "game", "LP2"), os.path.join(d, "game", "LP2x"), os.path.join(d, "build")
    own = ("dinput8.dll", "LPC.sym", "LPC.types", "lpc_game.dll", "dinput8.pdb")
    for f in own + ("LP2DX11.exe",):
        put(os.path.join(g, f), b"chris " + f.encode())
        os.makedirs(c, exist_ok=True)
        os.link(os.path.join(g, f), os.path.join(c, f))
    for f in own:
        put(os.path.join(b, f), b"test build " + f.encode())
    put(os.path.join(b, "mod", "lpc_game_120000.pdb"), b"mod pdb")

    def inst(to="LP2x"):
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ps, "-Build", b, "-Copy", to],
                           capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr
    rc, said = inst()
    assert rc == 0, said
    for f in own:
        assert rd(os.path.join(g, f)) == b"chris " + f.encode(), "written through: " + f
        assert rd(os.path.join(c, f)) == b"test build " + f.encode(), f
        assert "LP2x\\%s was the same file as" % f in said, said
    assert said.count("CHRIS'S GAME") == len(own) and "(swapped in)" in said, said
    assert rd(os.path.join(c, "lpc_game_120000.pdb")) == b"mod pdb"
    rest = [f for f in os.listdir(c) if ".new" in f or ".swap" in f or ".old" in f]
    assert not rest, rest
    rc, said = inst()                       # again, nothing shared any more: nothing to say
    assert rc == 0 and "same file" not in said and "WARN" not in said, said
    # a loaded DLL can't be deleted: it moves aside, as before
    real = os.path.join(os.environ["SystemRoot"], "System32", "version.dll")
    p = os.path.join(c, "dinput8.dll")
    os.remove(p)
    shutil.copyfile(real, p)
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.LoadLibraryW.restype = ctypes.c_void_p
    k.FreeLibrary.argtypes = [ctypes.c_void_p]
    h = k.LoadLibraryW(p)
    assert h, ctypes.get_last_error()
    try:
        rc, said = inst()
        assert rc == 0 and "renamed to dinput8.dll.old1" in said, said
        assert rd(p) == b"test build dinput8.dll" and os.path.getsize(p + ".old1") == os.path.getsize(real)
        assert "dinput8.dll.old1" in rd(os.path.join(c, "LPC.installed")).decode()
    finally:
        k.FreeLibrary(h)
    rc, said = inst("LP2")                  # Chris's own install is a swap too
    assert rc == 0 and rd(os.path.join(g, "dinput8.dll")) == b"test build dinput8.dll", said


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.list:
        for f, src in sorted(tree_files().items()):
            for ln, t in raw_writes(src):
                print("%s:%d  [%s]  %s" % (f, ln, RAW_OK.get(f, (0, "NOT ALLOWED"))[1], t))
        return 0
    bad = 0
    for fn in (test_helper, test_converters, test_alarm, test_stops, test_program, test_install_build):
        t = time.time()
        with tempfile.TemporaryDirectory(prefix="lpcguard-") as d:
            try:
                fn(d)
                print("ok   %s (%.1f s)" % (fn.__name__[5:], time.time() - t))
            except Exception:  # noqa: BLE001
                import traceback
                traceback.print_exc()
                print("FAIL %s" % fn.__name__[5:])
                bad += 1
    print("lpc guard: %s" % ("FAILED" if bad else "all tests ok"))
    return 1 if bad else 0


for _p in ("lp1-port", "gamecopy", "scenarios", "merge"):
    sys.path.insert(0, os.path.join(TOP, _p))

if __name__ == "__main__":
    sys.exit(main())
