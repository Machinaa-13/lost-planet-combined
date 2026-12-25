r"""Turbo3 2026-12-22: offline tests of the merge train's rules (python work\merge\test_train_rules.py [name ...] [-v]).

Each case is one made-up train through the real train.py in trainreplay.py's lab (made-up game, virtual clock, own temp
repo: no game, no real queue, no lock). What must hold: a flake never drops a branch, a real fault (scenario, level
stop, build, crash at exit) is still caught and blamed on the right branch, nothing is hidden, and the short lanes are
taken only when they are safe. Plus smoke.py's fps reading with a made-up door. ~1 min, all cases at once.
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import trainreplay as L  # noqa: E402

S = ["a.py", "b.py", "c.py", "d.py"]          # on main
TIMES = {"a.py": 40.0, "b.py": 30.0, "c.py": 20.0, "d.py": 10.0, "new.py": 60.0, "new2.py": 50.0}


def mem(name, *files, **k):
    return dict({"name": name, "files": list(files) or ["dll/src/%s.cpp" % name.lower()]}, **k)


def spec(members, rules=(), **k):
    return dict({"members": members, "rules": list(rules), "main_scenarios": S, "scenarios": S + ["new.py", "new2.py"],
                 "times": TIMES, "main_built": True}, **k)


THREE = lambda **k: [mem("Ann1"), mem("Bob1"), mem("Cid1", **k)]  # noqa: E731
NEW = "scenarios/suite/new.py"
CASES = {}


def case(fn):
    CASES[fn.__name__] = fn
    return fn


def units(r, unit, who=None):
    return [x for x in r["runs"] if x[1] == unit and (who is None or x[2] == who)]


def dropped(r):
    return sorted(k for k, v in r["members"].items() if v == "dropped")


# each case returns (spec, check); check(result) returns a list of what is wrong
@case
def stop_bad_reading():
    """Train 20261222-135010: one low reading of lp1 223 on the tip, fine on the retry: nothing dropped"""
    return spec(THREE(), [{"unit": "stop:lp1 223", "runs": ["FAIL"], "why": "render fps 2.9 (< 10)"}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        len(units(r, "stop:lp1 223")) != 2 and "lp1 223 ran %d times, not 2" % len(units(r, "stop:lp1 223")),
        units(r, "stop:lp1 223")[0][3] == units(r, "stop:lp1 223")[-1][3] and "retried on the same copy",
        "stop:lp1 223" not in r["flakes_json"] and "not in flakes.json", r["stop_notes"] and "a low fps isn't a crash"]


@case
def stop_real_fault():
    """The same train if Diff2's commit really breaks the level: caught, the right branch blamed"""
    return spec(THREE(), [{"unit": "stop:lp1 223", "needs": ["Cid1"], "why": "render fps 2.9 (< 10)"}]), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r), r["members"]["Ann1"] != "in" and "Ann1 not in"]


@case
def stop_real_fault_first():
    return spec(THREE(), [{"unit": "stop:lp1 104", "needs": ["Ann1"]}]), lambda r: [
        dropped(r) != ["Ann1"] and "dropped %s" % dropped(r)]


@case
def stop_real_fault_static():
    """The older path (--static-shards) has the same stop retry"""
    return spec(THREE(), [{"unit": "stop:lp1 223", "needs": ["Bob1"]}, {"unit": "stop:lp1 111", "runs": ["FAIL"]}],
                args=["--static-shards"]), lambda r: [dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def stop_crash_then_pass():
    """A crash on a stop whose retry passes: not blocking, but in the report, in merge.ps1 and in train.json"""
    return spec(THREE(), [{"unit": "stop:lp1 111", "runs": ["FAIL"], "crash": True}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), not any("CRASH / HANG" in w for w in r["warnings"]) and "no warning",
        len(r["stop_notes"]) < 1 and "no stop note", "CRASH / HANG" not in r["merge_ps1"] and "not in merge.ps1"]


@case
def stop_crash_real():
    return spec(THREE(), [{"unit": "stop:dev", "needs": ["Bob1"], "crash": True}]), lambda r: [
        dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def exit_crash():
    """Every stop passes and the game crashes at exit, always with Bob1: still blocks"""
    return spec(THREE(), [{"unit": "exit", "needs": ["Bob1"]}]), lambda r: [
        "Ann1" in dropped(r) and "Ann1 blamed", r["rc"] == 0 and not dropped(r) and "the crash was ignored"]


@case
def exit_crash_behind_flake():
    """A low reading (excused by its retry) must not hide a crash at exit in the same run"""
    return spec(THREE(), [{"unit": "exit", "needs": ["Bob1"]}, {"unit": "stop:lp1 223", "runs": ["FAIL"]}]), lambda r: [
        r["rc"] == 0 and not dropped(r) and "the crash was ignored"]


@case
def scen_flake():
    return spec(THREE(), [{"unit": "scen:b.py", "runs": ["FAIL"]}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), "b.py" not in r["flakes_json"] and "not in flakes.json"]


@case
def scen_new_by_first():
    """Train 20261210-152234: member 1 of 4 brings a scenario that fails: its own prefix is the first one tried"""
    return spec([mem("Squad1", NEW, "dll/src/s.cpp")] + THREE(), [{"unit": "scen:new.py", "needs": ["Squad1"]}]), lambda r: [
        dropped(r) != ["Squad1"] and "dropped %s" % dropped(r), len(units(r, "scen:new.py")) > 4 and
        "new.py ran %d times" % len(units(r, "scen:new.py")), "first there with this branch" not in r["reasons"].get(
            "Squad1", "") and "the reason doesn't say who brought it"]


@case
def scen_new_broken_by_later():
    """Ann1 brings new.py (good); Cid1, later, breaks it: Cid1 is blamed though Ann1 is tried first"""
    ms = [mem("Ann1", NEW), mem("Bob1"), mem("Cid1")]
    return spec(ms, [{"unit": "scen:new.py", "needs": ["Cid1"]}]), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r)]


@case
def scen_new_broken_by_earlier():
    """Cid1 brings new.py, which fails only next to Ann1: the first prefix that fails is Cid1's (as before Turbo3)"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1", NEW)]
    return spec(ms, [{"unit": "scen:new.py", "needs": ["Ann1", "Cid1"]}]), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r)]


@case
def scen_not_owner():
    """A scenario of main broken by a member whose files don't point at it"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1"), mem("Dan1")], [{"unit": "scen:c.py", "needs": ["Bob1"]}]), \
        lambda r: [dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def scen_wrong_suspect():
    """Cid1 edits c.py harmlessly, Ann1's code breaks it"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", "scenarios/suite/c.py")], [{"unit": "scen:c.py", "needs": [
        "Ann1"]}]), lambda r: [dropped(r) != ["Ann1"] and "dropped %s" % dropped(r)]


@case
def last_member_leftover():
    """Train 20261222-161257: fails twice on the tip because of something left on the copies, then never again: the bisect
    ends on the last branch (merge tools only): it must not be dropped, and the report must say so"""
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Cid1"], "runs": ["FAIL", "FAIL"]}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        "NOT blamed on" not in r["merge_ps1"] and "not in merge.ps1", "b.py" not in r["flakes_json"] and "not in flakes.json"]


@case
def last_member_real_but_flaky():
    """The last branch really breaks b.py, not every time: one more failure in the confirm keeps the drop"""
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Cid1"], "runs": ["FAIL", "FAIL", "PASS", "FAIL"]}]), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r)]


@case
def single_leftover_stop():
    return spec([mem("Ann1")], [{"unit": "stop:lp1 223", "needs": ["Ann1"], "runs": ["FAIL", "FAIL"]}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), "NOT blamed on" not in r["merge_ps1"] and "not in merge.ps1"]


@case
def scen_two_culprits():
    """Two members break two things: both found, the third stays"""
    return spec(THREE(), [{"unit": "scen:a.py", "needs": ["Ann1"]}, {"unit": "scen:d.py", "needs": ["Cid1"]}]), lambda r: [
        dropped(r) != ["Ann1", "Cid1"] and "dropped %s" % dropped(r)]


@case
def scen_two_culprits_one_test():
    """Both Ann1 and Cid1 break a.py, which only Ann1's tag picks: after Ann1 is dropped it must run again"""
    return spec(THREE(), [{"unit": "scen:a.py", "needs": ["Ann1"]}, {"unit": "scen:a.py", "needs": ["Cid1"]}],
                picked_by={"a.py": ["Ann1"]}), lambda r: [dropped(r) != ["Ann1", "Cid1"] and "dropped %s" % dropped(r)]


@case
def scen_fails_on_main():
    """Broken on main already: nobody is blamed"""
    return spec(THREE(), [{"unit": "scen:b.py"}]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), "scen:b.py" not in r["main_fails"] and "not reported as main's"]


@case
def scen_main_flake_doesnt_excuse():
    """Bob1 breaks b.py; on main it fails once in two runs: that one failure must not excuse it"""
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Bob1"]}, {"unit": "scen:b.py", "lacks": ["Ann1", "Bob1", "Cid1"],
                                                                 "runs": ["FAIL"]}]), lambda r: [
        dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def many_failures():
    """More failures than copies: the ordinary round, same answer"""
    return spec(THREE(), [{"unit": "scen:" + f, "needs": ["Bob1"]} for f in S]), lambda r: [
        dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def one_copy():
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Bob1"]}, {"unit": "stop:lp1 223", "runs": ["FAIL"]}],
                copies=["LP2p"]), lambda r: [dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def broken_copy():
    """One of the copies never starts: nobody is dropped for it"""
    return spec(THREE(), [{"unit": "stop:lp1 223", "runs": ["FAIL"]}], broken_copies=["LP2q"]), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"]]


@case
def retry_refused():
    """Train 20261224-145113: the retry's start was refused (its own last game wasn't gone yet): tried again, a flake"""
    return spec(THREE(), [{"unit": "scen:b.py", "runs": ["FAIL"]}], refused_starts=(2, 3)), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        "b.py" not in r["flakes_json"] and "not in flakes.json",
        not any("tried again" in x for x in r["log"]) and "nothing about the new try in the log"]


@case
def retry_refused_real_fault():
    """The same with a real fault: still caught, the right branch"""
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Bob1"]}], refused_starts=(2, 3)), lambda r: [
        dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def retry_never_starts():
    """No copy starts again after the first round: the one failure blames nobody, and the train doesn't go through"""
    return spec(THREE(), [{"unit": "scen:b.py", "runs": ["FAIL"]}], refused_starts=list(range(2, 99))), lambda r: [
        dropped(r) and "dropped %s" % dropped(r), not r["rc"] and "went through"]


@case
def switches_off():
    """--no-suspect-first --no-twins --no-fast-lane: the same answer the old way"""
    return spec(THREE(), [{"unit": "scen:b.py", "needs": ["Ann1"]}], args=[
        "--no-suspect-first", "--no-twins", "--no-fast-lane"]), lambda r: [
        dropped(r) != ["Ann1"] and "dropped %s" % dropped(r), r["lane"]["name"] != "full" and "lane %s" % r["lane"]]


@case
def build_break():
    return spec([mem("Ann1"), mem("Bob1", bad_build=True), mem("Cid1")]), lambda r: [
        dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


# what a later round keeps (train 20261224-145113: a branch with one scenario file left, and 54 results were made again)
BAD_NEW = {"unit": "scen:new.py", "needs": ["Cid1"]}


def runs_of(r, *names):
    return {n: len(units(r, "scen:" + n)) for n in names}


def again(r, twice, once=()):
    """twice: ran in both rounds; once: kept"""
    n = runs_of(r, *(tuple(twice) + tuple(once)))
    return [dropped(r) != ["Cid1"] and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"]] + [
        "%s ran %d times, not 2" % (x, n[x]) for x in twice if n[x] != 2] + [
        "%s ran %d times, not once" % (x, n[x]) for x in once if n[x] != 1]


@case
def keep_after_scenario_drop():
    """Cid1 brings only a scenario file that fails: after its drop no game runs again, and the report says so"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1", NEW)]
    return spec(ms, [BAD_NEW]), lambda r: again(r, (), S) + [
        len(units(r, "stop:lp1 223")) != 1 and "the level stops ran again", len(r["kept"]) != 1 and "kept %s" % r["kept"],
        "kept from" not in r["merge_ps1"] and "merge.ps1 doesn't say it"]


@case
def keep_off():
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1", NEW)]
    return spec(ms, [BAD_NEW], args=["--no-keep-passes"]), lambda r: again(r, S)


@case
def keep_not_with_dll():
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "dll/src/c.cpp")], [BAD_NEW]), lambda r: again(r, S)


@case
def keep_not_with_data():
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, data=["python lp1-port/x.py"])], [BAD_NEW]), lambda r: again(r, S)


@case
def keep_not_with_runner():
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "scenarios/lib.py")], [BAD_NEW]), lambda r: again(r, S)


@case
def keep_not_with_data_script():
    """Something a scenario may read (lp1-port): everything again"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "lp1-port/table.json")], [BAD_NEW]), lambda r: again(r, S)


@case
def keep_helper_changed():
    """Cid1 also changes a helper: a.py imports it, b.py imports a.py's part of it through another helper: both again"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "scenarios/suite/_help.py")], [BAD_NEW], main_files={
        "scenarios/suite/_help.py": "X = 1\n", "scenarios/suite/_more.py": "import _help\n"}, texts={
        "main:a.py": "from _help import X\n", "main:b.py": "import _more\n"}), lambda r: again(r, ("a.py", "b.py"), (
            "c.py", "d.py"))


@case
def keep_helper_in_runner():
    """The runner itself imports the changed helper: everything again"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "scenarios/suite/_help.py")], [BAD_NEW], main_files={
        "scenarios/suite/_help.py": "X = 1\n", "scenarios/lib.py": "import _help\n"}), lambda r: again(r, S)


@case
def keep_doc_read():
    """Cid1 also changes a note that a step reads by name: everything again"""
    return spec([mem("Ann1"), mem("Bob1"), mem("Cid1", NEW, "notes/table.csv")], [BAD_NEW], main_files={
        "lp1-port/step.py": "open('../notes/table.csv')\n"}), lambda r: again(r, S)


@case
def keep_not_after_crash():
    """The first round also ended in a crash at exit: it proves nothing, all of it runs again"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1", NEW)]
    return spec(ms, [{"unit": "exit", "needs": ["Cid1"]}]), lambda r: [
        r["rc"] == 0 and not dropped(r) and "the crash was ignored", r["kept"] and "kept %s" % r["kept"]]


@case
def keep_other_fault():
    """Behind the bad scenario file another member breaks b.py: still found and blamed"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1", NEW)]
    return spec(ms, [BAD_NEW, {"unit": "scen:b.py", "needs": ["Bob1"]}]), lambda r: [
        dropped(r) != ["Bob1", "Cid1"] and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"]]


@case
def main_fault_once():
    """c.py fails on main: after the pre-check found that, it isn't run or retried in the next round"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1")]
    return spec(ms, [{"unit": "scen:c.py"}, {"unit": "scen:d.py", "needs": ["Cid1"]}]), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        r["main_fails"] != ["scen:c.py"] and "main_fails %s" % r["main_fails"],
        len(units(r, "scen:c.py")) > 4 and "c.py ran %d times" % len(units(r, "scen:c.py")),
        not any("main main itself" in w or "itself fails c.py" in w for w in r["warnings"]) and "no warning"]


@case
def copy_back():
    """LP2q can't start once: out for that round, back for the next"""
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1")]
    return spec(ms, [{"unit": "scen:d.py", "needs": ["Cid1"]}], refused={"LP2q": [1]}), lambda r: [
        dropped(r) != ["Cid1"] and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        not any(x[3] == "LP2q" and x[2] == "Ann1+Bob1" for x in r["runs"]) and "LP2q never came back"]


@case
def copy_back_only_once():
    ms = [mem("Ann1"), mem("Bob1"), mem("Cid1"), mem("Dan1")]
    return spec(ms, [{"unit": "scen:d.py", "needs": ["Cid1"]}, {"unit": "scen:a.py", "needs": ["Dan1"]}],
                broken_copies=["LP2q"]), lambda r: [
        dropped(r) != ["Cid1", "Dan1"] and "dropped %s" % dropped(r), r["rc"] and "rc %s" % r["rc"],
        "\n".join(r["log"]).count("LP2q is back in") != 1 and "back in %d times" % "\n".join(r["log"]).count("LP2q is back in")]


# lanes
def lane(r, name, starts=None):
    return [(r["lane"] or {}).get("name") != name and "lane %s, not %s" % (r["lane"], name), r["rc"] and "rc %s" % r["rc"],
            starts is not None and r["starts"] != starts and "%d game starts, not %d" % (r["starts"], starts),
            "LANE " + name not in "\n".join(r["log"]) and "the lane isn't in the log"]


@case
def lane_docs():
    return spec([mem("Ann1", "notes/x.md", "ghidra-scripts/Foo.java", plain=True), mem("Bob1", "lp1-port/README.md",
                                                                                      plain=True)]), lambda r: lane(
        r, "no game", 0) + [r["stats"]["builds"] and "it built"]


@case
def lane_doc_read_by_code():
    """notes\\table.csv is named in a data step: full test"""
    return spec([mem("Ann1", "notes/table.csv", plain=True)], main_files={
        "lp1-port/step.py": "open('../notes/table.csv')\n"}), lambda r: lane(r, "build reused") + [
        r["starts"] < 1 and "no game ran"]


@case
def lane_unknown_path():
    return spec([mem("Ann1", "notes/x.md", plain=True), mem("Bob1", "somewhere/new.bin", plain=True)]), lambda r: lane(
        r, "build reused") + [r["starts"] < 1 and "no game ran", not units(r, "scen:a.py") and "a.py didn't run"]


@case
def lane_dll():
    return spec([mem("Ann1", "notes/x.md", plain=True), mem("Bob1")]), lambda r: lane(r, "full") + [
        r["starts"] < 1 and "no game ran", not r["stats"]["builds"] and "it didn't build"]


@case
def lane_no_dll_real_fault():
    """The build is reused, but the scenario still runs and still catches Bob1"""
    return spec([mem("Ann1", "lp1-port/a.py"), mem("Bob1", "lp1-port/b.py")], [{"unit": "scen:b.py", "needs": ["Bob1"]}]), \
        lambda r: [dropped(r) != ["Bob1"] and "dropped %s" % dropped(r), r["stats"]["builds"] and "it built %d times" % r[
            "stats"]["builds"]]


@case
def lane_asked_for_tests():
    """Docs only, but queued with scenario tags: the tests it asked for run"""
    return spec([mem("Ann1", "notes/x.md", plain=True, tags="lab")]), lambda r: [r["starts"] < 1 and "no game ran"]


@case
def lane_merge_tools():
    """A change to merge\\ alone: its own offline tests, no game"""
    return spec([mem("Ann1", "merge/test_x.py", plain=True, texts={"merge/test_x.py": "print('ok')\n"})]), lambda r: lane(
        r, "no game", 0) + ["test_x.py ok" not in "\n".join(r["log"]) and "its test didn't run"]


@case
def lane_merge_tools_broken():
    ms = [mem("Ann1", "merge/test_x.py", plain=True, texts={"merge/test_x.py": "print('ok')\n"}),
          mem("Bob1", "merge/test_y.py", plain=True, texts={"merge/test_y.py": "raise SystemExit('broken')\n"})]
    return spec(ms), lambda r: [dropped(r) != ["Bob1"] and "dropped %s" % dropped(r)]


@case
def lane_merge_imported():
    """A scenario helper imports merge\\: full test"""
    return spec([mem("Ann1", "merge/x.py", plain=True)], main_files={"door/h.py": "import mergelib as ml\n"}), lambda r: [
        r["starts"] < 1 and "no game ran"]


# who goes in (train 20261222-135010 took Diff2's work in progress instead of its queued commit)
@case
def named_takes_queued():
    return spec([mem("Ann1", wip="Wip"), mem("Bob1")], [{"unit": "scen:a.py", "needs": ["Wip"]}], args=[
        "--queue-only"]), lambda r: [not r["taken"].get("Ann1") and "it took the tip, not the queued commit",
                                     dropped(r) and "dropped %s" % dropped(r)]


@case
def named_at_tip():
    return spec([mem("Ann1", wip="Wip"), mem("Bob1")], names=["Ann1@tip", "Bob1"]), lambda r: [
        r["taken"].get("Ann1") and "Ann1@tip took the queued commit"]


@case
def named_unqueued():
    return spec([mem("Ann1", unqueued=True), mem("Bob1")], args=["--queue-only"]), lambda r: [
        "Ann1" in r["members"] and "Ann1 went in without a request", "Bob1" not in r["members"] and "Bob1 isn't in"]


def fps_cases():
    """smoke.steady_rate / warp_over with a made-up door"""
    import smoke
    bad = []
    real = smoke.time, smoke.alive, smoke.cpu_times

    class Clock:
        t = 0.0

        def time(self):
            return self.t

        def sleep(self, s):
            self.t += s

    def go(readings, dead_after=999, busy_until=0.0):
        c = Clock()
        st = {"idle": 0.0, "t": 0.0}

        def cpu():
            dt, st["t"] = c.t - st["t"], c.t
            st["idle"] += dt * (0.0 if c.t <= busy_until else 0.6)
            return st["idle"], c.t
        smoke.cpu_times = cpu
        smoke.time, smoke.alive = c, lambda pid: c.t < dead_after
        sm = smoke.Smoke.__new__(smoke.Smoke)
        sm.pid, it = 1, iter(readings)
        last = [readings[-1]]

        def call(*a):
            last[0] = next(it, last[0])
            return {"game_updates_per_s": last[0], "render_fps": last[0]}
        sm.call = call
        r = {"status": {}}
        return sm.steady_rate(r, 2.9, 2.9), r
    try:
        v, r = go([2.9, 117.0, 118.0, 117.5])
        if min(v) < 10 or "hitch" not in r or r["hitch"]["low"][0] != 2.9:
            bad.append("a single hitch: %s %s" % (v, r))
        v, r = go([3.0, 3.1, 2.8, 3.2, 3.0, 2.9, 3.1, 3.3, 3.0, 2.7, 3.1, 3.0, 2.9, 3.0, 3.2])
        if min(v) >= 10 or "low_rates" not in r:
            bad.append("a level that stays slow passed: %s" % (v,))
        v, r = go([60.0 + i if i % 3 else 4.0 + i / 100 for i in range(40)])
        if min(v) >= 10:
            bad.append("a level that keeps stalling passed: %s" % (v,))
        v, r = go([9.9, 9.8, 9.7, 9.9, 9.8, 9.9, 9.7, 9.8, 9.9, 9.8, 9.7, 9.6, 9.9, 9.8])
        if min(v) >= 10:
            bad.append("9.9 passed: the bar moved")
        v, r = go([50.0, 51.0, 52.0], dead_after=2.0)
        if min(v) >= 10:
            bad.append("a game that died while measured passed")
        starved = [3.0 + i / 10 for i in range(22)]
        v, r = go(starved + [90.0, 91.0, 92.0, 93.0], busy_until=25.0)
        if min(v) < 10 or "CPU was 100 % busy" not in r.get("hitch", {}).get("note", ""):
            bad.append("a starved PC that recovers: %s %s" % (v, r))
        v, r = go(starved + [90.0, 91.0, 92.0, 93.0])
        if min(v) >= 10:
            bad.append("the longer wait was given to an idle PC")
        v, r = go([3.0 + (i % 7) / 10 for i in range(200)], busy_until=500.0)
        if min(v) >= 10 or r["cpu_busy"] < 0.95:
            bad.append("a PC that stays starved: %s %s" % (v, r))
    finally:
        smoke.time, smoke.alive, smoke.cpu_times = real
    for w, want in (({"state": "done", "text": "queued: lp1 223"}, False), ({"state": "done", "text": "lp1 223 loaded"}, True),
                    ({"state": "failed", "text": "no such level"}, True), ({"state": "loading", "text": ""}, False),
                    ({"state": "done", "queued": 1}, False)):
        if bool(smoke.warp_over(w)) != want:
            bad.append("warp_over(%s) isn't %s" % (w, want))
    return bad


def watchdog_cases():
    """Turbo3 2026-12-24: run.py's watchdog asks a silent door again before it calls the copy hung"""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "scenarios"))
    import run as R
    bad, real = [], (R.door.call, R.time, R.pcload.snap, R.pcload.busy, R.pcload.text, R.say)

    class Clock:
        t = 0.0

        def time(self):
            return self.t

        def sleep(self, s):
            self.t += s

    def go(answers, load=0.3, busy_until=1e9, ends=None):
        """answers: per try True = the door answers, False = 5 s of silence (the last one repeats)"""
        c, n = Clock(), [0]
        wd = R.Watchdog("LP2p", "test", None, start=False)
        wd.cur = cur = ("x.py", None, 0.0)

        def call(*a, **k):
            ok = answers[min(n[0], len(answers) - 1)]
            n[0] += 1
            if ends and n[0] >= ends:
                wd.cur = None
            if ok:
                return {"last_safe_point_s": 0.1}
            c.t += 5
            raise ConnectionError("busy")
        R.door.call, R.time = call, c
        R.pcload.snap = lambda: c.t
        R.pcload.busy = lambda a, b: load if c.t <= busy_until else 0.2
        R.pcload.text = lambda a, b: "PC CPU (cl.exe x9)"
        st, why = wd.ask(cur, 0.0)
        return st, why, n[0], c.t, wd.notes
    R.say = lambda s: None
    try:
        st, why, n, _, notes = go([True])
        if not st or n != 1 or notes:
            bad.append("a door that answers: %s %s" % (why, notes))
        st, why, n, _, notes = go([False, True], load=1.0)
        if not st or why or n != 2 or "cl.exe" not in notes[0]:
            bad.append("one silent try: %s %s" % (why, notes))
        st, why, n, t, _ = go([False])
        if st or n != 2 or t > 20 or "cl.exe" not in why:
            bad.append("a dead door on a free PC: %d tries, %.0f s, %s" % (n, t, why))
        st, why, n, t, _ = go([False] * 4 + [True], load=1.0)
        if not st:
            bad.append("a PC at 100 %% for 35 s: %s" % why)
        st, why, n, t, _ = go([False], load=1.0)
        if st or not why or t > 80:
            bad.append("a dead door on a full PC: %s after %.0f s" % (why, t))
        st, why, n, t, _ = go([False], ends=1)
        if st or why:
            bad.append("the scenario ended meanwhile: %s" % why)
    finally:
        R.door.call, R.time, R.pcload.snap, R.pcload.busy, R.pcload.text, R.say = real
    a = R.pcload.snap()
    t0 = time.time()
    while time.time() - t0 < 0.5:
        pass
    b = R.pcload.snap()
    if not 0 <= R.pcload.busy(a, b) <= 1 or not any(n.lower().startswith("py") for _, n, _ in R.pcload.shares(a, b)):
        bad.append("pcload names this process: %s" % R.pcload.text(a, b))
    return bad


def gone_cases():
    """smoke.py after taskkill: waits until its own pid is out of the process list; another pid is refused at once"""
    import smoke
    bad, keep = [], (smoke.time, smoke.alive, smoke.copy_pids, dict(smoke.KILLED))

    class C:
        t = 0.0

        def time(self):
            return self.t

        def sleep(self, s):
            self.t += s

    def go(listed, gone_at, killed):
        c = C()
        smoke.time, smoke.alive = c, lambda pid: False
        smoke.copy_pids = lambda copy: [listed] if c.t < gone_at else []
        smoke.KILLED.clear()
        smoke.KILLED.update(killed)
        sm = smoke.Smoke.__new__(smoke.Smoke)
        sm.copy, sm.gdir, sm.warm, sm.said, sm.res = "LP2q", os.path.join(smoke.ml.GAME, "LP2q"), False, [], {}
        sm.say = sm.said.append
        return sm.preflight() or "", c.t

    try:
        if not os.path.exists(os.path.join(smoke.ml.GAME, "LP2q", "LP2DX11.exe")):
            return []
        why, t = go(37904, 6.0, {"LP2q": 37904})
        if "already runs" in why or not 5.5 <= t <= 7.0:
            bad.append("own game gone after 6 s: %r after %.1f s" % (why, t))
        why, t = go(37904, 999.0, {"LP2q": 37904})
        if "already runs" not in why or not 19.0 <= t <= 22.0:
            bad.append("own game that never goes: %r after %.1f s" % (why, t))
        why, t = go(555, 6.0, {"LP2q": 37904})
        if "already runs" not in why or t > 0.1:
            bad.append("someone else's game: %r after %.1f s" % (why, t))
    finally:
        smoke.time, smoke.alive, smoke.copy_pids = keep[:3]
        smoke.KILLED.clear()
        smoke.KILLED.update(keep[3])
    return bad


def main():
    args = [x for x in sys.argv[1:] if x != "-v"]
    t0 = time.time()
    names = [n for n in CASES if not args or n in args]
    built = [CASES[n]() for n in names]
    res = L.run_all([(s, None) for s, _ in built], width=max(4, min(24, (os.cpu_count() or 8) * 3 // 4)))
    # Turbo3 2026-12-24: a lab has 240 s of wall time. With the PC at 100 % (65 cl.exe of other builds) 11 and 18 of the cases
    # ran out of it and read as rule failures. Those, and only those, go once more, 4 at a time.
    late = [i for i, r in enumerate(res) if str(r.get("error", "")).startswith("timed out")]
    if late:
        print("%d case(s) ran out of time (a full PC?), once more: %s" % (len(late), ", ".join(names[i] for i in late)))
        for i, r in zip(late, L.run_all([(built[i][0], None) for i in late], width=4)):
            res[i] = r
    failed = 0
    for n, (_, check), r in zip(names, built, res):
        if "error" in r:
            bad = [r["error"][:40].split(":")[0] + ": " + r["error"][-1500:]]
        else:
            try:
                bad = [b for b in check(r) if b]
            except Exception as e:  # noqa: BLE001
                bad = ["%s: %s" % (type(e).__name__, e)]
        failed += bool(bad)
        print("%-6s %-32s %s" % ("FAIL" if bad else "ok", n, "; ".join(bad) if bad else "%d s, %d start(s), dropped %s" % (
            r["total_s"], r["starts"], ", ".join(dropped(r)) or "-")))
        if (bad or "-v" in sys.argv) and "log" in r:
            print("    " + "\n    ".join(x[:220] for x in r["log"][-45:]) + "\n    " + "\n    ".join(map(str, r["runs"][-40:])))
    if not args or "fps" in args:
        bad = fps_cases()
        failed += bool(bad)
        print("%-6s %-32s %s" % ("FAIL" if bad else "ok", "fps", "; ".join(bad) or "hitch passes with a note, slow / stalling "
                                 "/ dead fails, a stale warp isn't over"))
    if not args or "gone" in args:
        bad = gone_cases()
        failed += bool(bad)
        print("%-6s %-32s %s" % ("FAIL" if bad else "ok", "gone", "; ".join(bad) or "a start waits for our own ended game, "
                                 "never for anyone else's"))
    if not args or "watchdog" in args:
        bad = watchdog_cases()
        failed += bool(bad)
        print("%-6s %-32s %s" % ("FAIL" if bad else "ok", "watchdog", "; ".join(bad) or "a silent door is asked again, longer "
                                 "on a full PC, dead is dead"))
    print("%d case(s), %d failed, %.0f s" % (len(names) + 3, failed, time.time() - t0))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
