"""Report 2026-11-29: the one-key bug report (dll/src/dev/bugreport.cpp, ui/ui_bugnote.cpp; notes/how-to-report-a-bug.md).
Driven through the door only (`report key` = the F9 press through the same render-thread path, `report type / enter /
esc` = the note box; never real input):
- F9 + a typed note + Enter: a folder reports/<time>_s104 with shot_ui.png + shot_game.png (different pictures: the
  HUD is only in the first), report.txt (note, stage s104, position, camera, build sha), state.json, lpc_log.txt and
  events.jsonl (not empty), settings.ini, note.txt; "Report saved" corner notice; the render thread spent < 100 ms in
  total and in its worst frame;
- F9 + Esc: no note.txt, report.txt says Note (none), the box closes and the game gets its input back;
- `report now <note>`: no box, the note in report.txt;
- the key is rebindable on Settings > KEYBINDS (BUG REPORT row): rebind to F10 by the door's keys.* test input,
  `report status` and LPC.ini [Dev] ReportKey follow, then back to F9."""
import os
import time

NAME = "bug report key: screenshots with / without HUD, state, log, events, note box, rebind"
NEEDS = "lp1 104"
TAGS = ("report", "bugreport")  # "report" alone also picks the Action Report scenarios: "bugreport" = only this one


def wait_saved(s, count, timeout=20.0):
    t0 = time.time()
    st = {}
    while time.time() - t0 < timeout:
        st = s.call("report", "status")
        if st.get("count", 0) >= count and not st.get("busy"):
            return st
        time.sleep(0.2)
    return st


def fields(folder):
    out = {}
    try:
        for line in open(os.path.join(folder, "report.txt"), encoding="utf-8", errors="replace"):
            if ":" in line and not line.startswith(" "):
                k, v = line.split(":", 1)
                out.setdefault(k.strip(), v.strip())
    except OSError:
        pass
    return out


def size(folder, name):
    p = os.path.join(folder, name)
    return os.path.getsize(p) if os.path.exists(p) else -1


def run(s):
    st = s.ok("report", "status")
    s.check("report key on, default F9", st.get("on") and st.get("key") == 0x78, key=st.get("key"))
    n = st.get("count", 0)

    # 1. the key + a note
    s.ok("report", "key")
    t0 = time.time()
    while s.call("report", "status").get("box") != 1 and time.time() - t0 < 5:
        time.sleep(0.1)
    s.check("note box opens", s.call("report", "status").get("box") == 1)
    note = "audio loops here (scenario)"
    s.ok("report", "type", note)
    s.ok("report", "enter")
    st = wait_saved(s, n + 1)
    n += 1
    folder = st.get("last", "")
    s.check("report saved", st.get("result") == "saved" and os.path.isdir(folder), folder=folder, result=st.get("result"))
    f = fields(folder)
    s.check("note in report.txt and note.txt", f.get("Note") == note and size(folder, "note.txt") > 0, note=f.get("Note"))
    s.check("stage s104 named", "s104" in f.get("Where", "") and folder.endswith("_s104"), where=f.get("Where"))
    s.check("player position and camera", "cm" in f.get("Player", "") and "looking at" in f.get("Camera", ""),
            player=f.get("Player"), camera=f.get("Camera"))
    s.check("build line has the git sha", "git " in f.get("Build", "") and "git unknown" not in f.get("Build", ""), build=f.get("Build"))
    ui, game = size(folder, "shot_ui.png"), size(folder, "shot_game.png")
    same = ui > 0 and game > 0 and open(os.path.join(folder, "shot_ui.png"), "rb").read() == open(os.path.join(folder, "shot_game.png"), "rb").read()
    s.check("two screenshots, different (HUD only in shot_ui)", ui > 100000 and game > 100000 and not same, ui=ui, game=game)
    s.check("log tail, events, state, settings", size(folder, "lpc_log.txt") > 0 and size(folder, "events.jsonl") > 0
            and size(folder, "state.json") > 1000 and size(folder, "settings.ini") > 0,
            log=size(folder, "lpc_log.txt"), events=size(folder, "events.jsonl"), state=size(folder, "state.json"))
    s.number("render_ms", st.get("render_ms", -1), " ms")
    s.number("render_max_ms", st.get("render_max_ms", -1), " ms")
    s.number("readback_frames", st.get("readback_frames", -1))
    s.check("render thread < 100 ms (total and worst frame)", 0 <= st.get("render_ms", 999) < 100 and st.get("render_max_ms", 999) < 100,
            total=st.get("render_ms"), worst=st.get("render_max_ms"))
    s.check("box closed", st.get("box") == 0, box=st.get("box"))

    # 2. the key + Esc
    s.ok("report", "key")
    t0 = time.time()
    while s.call("report", "status").get("box") != 1 and time.time() - t0 < 5:
        time.sleep(0.1)
    s.ok("report", "type", "not kept")
    s.ok("report", "esc")
    st = wait_saved(s, n + 1)
    n += 1
    folder2 = st.get("last", "")
    f = fields(folder2)
    s.check("Esc: saved without a note", folder2 != folder and f.get("Note") == "(none)" and size(folder2, "note.txt") < 0,
            note=f.get("Note"))

    # 3. report now (no box)
    s.ok("report", "now", "door note")
    st = wait_saved(s, n + 1)
    n += 1
    f = fields(st.get("last", ""))
    s.check("report now: note, no box", f.get("Note") == "door note" and st.get("box") == 0, note=f.get("Note"))

    # 4. rebind on Settings > KEYBINDS (our pause menu's settings, the door's keys.* test input)
    s.write("ui.pause", 1, undo=False)
    s.cleanups.append(lambda: s.call("write", "ui.pause", "0"))
    s.sleep(1.0)
    s.ok("report", "now", "paused")
    st = wait_saved(s, n + 1)
    n += 1
    f = fields(st.get("last", ""))
    s.check("in the pause menu: menu named, your position still there", "pause menu" in f.get("Menus", "") and "(cm" in f.get("Player", ""),
            menus=f.get("Menus"), player=f.get("Player"))
    s.write("ui.tab", 6, undo=False)
    s.sleep(0.5)
    s.write("keys.page", 1, undo=False)
    s.sleep(0.5)
    s.write("keys.idx", 108, undo=False)
    r = s.call("write", "keys.row", "1")
    if r.get("ok"):
        s.call("write", "keys.next", str(0x79))  # F10
        s.sleep(0.5)
        k = s.call("report", "status").get("key")
        ini = s.read("ini:Dev.ReportKey", "?")
        s.check("rebind to F10: live and in LPC.ini", k == 0x79 and str(ini).strip() in ("121", "121.0"), key=k, ini=ini)
        s.call("write", "keys.row", "1")
        s.call("write", "keys.next", str(0x78))
        s.sleep(0.5)
        k = s.call("report", "status").get("key")
        s.check("back to F9", k == 0x78, key=k)
    else:
        s.check("KEYBINDS page took the rebind (keys.row)", False, error=r.get("error"))
    s.call("write", "ui.pause", "0")
