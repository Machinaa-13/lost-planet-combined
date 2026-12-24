# Scenarios: scripted game tests through the dev door (Probe, 2026-11-06)

```
python work\scenarios\run.py work\scenarios\suite --copy LP2y                 the whole suite (~2 min)
python work\scenarios\run.py work\scenarios\suite --copy LP2y --tags quick    door_probe, move_run, post_tap, s111_chain (~40 s)
python work\scenarios\run.py work\scenarios\suite\post_tap.py --copy LP2y     one scenario
   [--only post_tap,move_run] [--keep] [--json out.json] [--agent name]
```

- **The copy.** If its door is open, the runner uses the running game and leaves it running. Otherwise it starts it with
  `work\gamecopy\start_copy.ps1 -Copy <copy> -Warp "direct 1 8" -Guard` (Gate: no focus, background input off), waits
  for gameplay in aArea_1_08, and quits it at the end (pid checked; LP2 ignores WM_CLOSE from outside, so it ends with
  taskkill) unless `--keep`. Refuses `LP2` (Chris's copy) and a copy that runs without a door. Never takes focus.
- **Output.** Per scenario its checks (`ok` / `FAIL` + numbers) and a verdict: PASS, FAIL, XFAIL (a known failure, see
  `XFAIL`), XPASS (a known failure that now passes: drop the XFAIL), ERROR (exception, door error, no checks). One JSON
  file (default `work\scratch\scenarios\run-<copy>-<time>.json`). **Exit code 0** when nothing FAILed / ERRORed,
  1 otherwise, 2 when the copy couldn't start. Stops between scenarios when `work\STOP` exists.
- **Cleanup.** Every `s.write(...)` (and `s.ini(...)`) is undone at the end of its scenario; `s.cleanups` run first
  (party back on, keys released ...).
- **Clean start** (Safety 2026-11-26). Before every scenario the runner resets `cheat god off`, `cheat notarget off`,
  `party on` (only what differs is written) and logs one line, `reset: clean (...)` or `reset: set god off, party on`
  (JSON: `"reset"`). A scenario that needs god / notarget / party off still turns them on itself; it can no longer leak
  them into the next scenario (train 2026-11-26: god left on made lp1_partners_rule.py's `mission die` fail). Still add
  your own cleanups: a single-scenario run, or the last one of a run, isn't followed by a reset. Since 2026-12-23 it also
  resets infinite T-ENG and the clock (paused, `time scale`, `time speed`).
- **Game time** (Turbo3 2026-12-23): `GAME_CLOCK = True` in a scenario = normal speed in exact 60 fps steps (`time speed 1
  step 0.5`); `s.sleep`, `s.sample`, `s.gnow` and the events' `t` then count game time. A busy PC makes it take longer,
  it can't change what it measures. Use it when you check a time, a speed or a distance.

**What made scenarios fail once and pass on the retry** (Turbo3 2026-12-23; the retry is a fresh copy):
- *The copy's history.* LP1's hint pages show once per session (`mission flag 1 <n> 0` + `flag 2 <n> 0` forgets one);
  door counters (`zone_kills`, `cases_made`, `shots` ...) run on: compare with the value at your start; freed heap keeps
  the last stage's data: read the live unit, don't scan the process.
- *Wall time.* Not `time.time()` for something that happens in the game: `s.gnow()`, `s.sleep`, or wait for the event.
- *Reading while the game runs.* The door reads in the middle of a frame: positions of many pieces can be half updated.
  `s.time("pause")`, then `s.step(n)` and read. Two values that belong together: read the one that changes last first.
- *`unit_spawned` / `unit_removed` miss units* that get the address of one freed since the last scan (9 of 100 cases).
  For exact counts take a counter of our DLL.
- *A stalled PC.* What waits N seconds of game time (hint pages: 3.0 s, dt capped at 0.1 s) takes longer in real time:
  `s.wait(target, op, value, timeout=20)` for it, never a sleep a little over N. A page that is held back says why in
  LPC.log (`hints: LP1 hint page 2 waits: <reason>`, after 2 s).

**Opt-in scenarios** (Walker 2026-11-08): a scenario with `OPT_IN = True` (the long walking tests) runs only when
`--tags` or `--only` picks it (`--tags walk`; the merge gate: `gate.py <Name> --scenarios walk`), never in a plain
whole-suite run.

## Writing one

A `.py` file in `suite\` (files starting with `_` are helpers, not scenarios):

```python
NAME = "data post: 10 Hz taps capture"
NEEDS = "dev"            # the runner warps there first: "dev" (dev room), "lp1 104", "lp2 1 1"; None = anywhere
TAGS = ("post", "quick") # --tags picks by these
XFAIL = None             # or "why it fails today": FAIL then counts as XFAIL (exit 0)

def run(s):
    s.party(False); s.cleanups.append(lambda: s.party(True))
    p = s.read("@gm+0x52A0:u32")
    took = ...
    s.number("capture_s", took, " s")
    s.check("in time", took < 9.5, took=took, want="< 9.5 s")
```

Helpers on `s` (`lib.py`): `call` / `ok` (raises on an error answer), `read(target)` (fields, struct paths
`player.mLife`, `unit:u17.mPos`, `@g_sCamera.mPause`, raw `@addr:type`), `write(target, value, unsafe=)`, `ini(key, v)`,
`pos()`, `teleport(x, y, z, settle=)`, `units(*args)`, `warp(where, fresh=None, demos=False)` (waits for the load; for
LP1 stages also for the mission's checkpoint teleport + 2 s, else your teleport is undone; see "LP1 warps" below), `party(on)`, `pause()` / `resume()` / `step(n)` /
`time(...)`, `shot()`, `wait(target, op, value)`, `wait_frames(n)`, `event_seq()`, `wait_event(kind, since=, **match)`,
`events(since)`, `snap(name, *targets)` / `diff(name, tol)`, `sample(fn, seconds)`, `number(name, v, unit)`,
`check(name, cond, **details)`. Door features they use: `notes\door.md` ("Reads by field name ...", "Time control",
"wait").
`events(since, kind)` returns every matching event since `since` (Squad13 2026-12-03: it reads all of the door's
200-event pages; before, only the first 200 came back, and a scenario reading late log lines after a busy stretch lost
them: s223_ge_moves' Green Eye turn lines once the squad logged more, train 20261203-123409).

## LP1 warps: a mission start, never an inherited checkpoint (Runner, 2026-11-28)

A plain warp to the LP1 stage you are on is LP1's checkpoint Retry (flags from the checkpoint, groups awake at it not made
again). That made s223 scenarios fail by order (after one that left s223 at h31 / zone s5). Now `s.warp("lp1 <n>")`:
- `fresh=None` (default): a mission start (`mission fresh`) whenever it would otherwise be that Retry (you are on the stage
  and its checkpoint is there; checked again after the load). Warps to another stage are as before (another mission =
  a start; a stage of the same mission carries its flags).
- `fresh=False`: keep LP1's Retry, for scenarios that test it (s223_doors_start steps 3 and 5). `fresh=True`: always fresh.
- `demos=False` (default): the load plays no opening cut-scenes (`mission demo nointro`, one shot), first after a copy
  start or not. `demos=True` lets s223's d22x06 / d22x00 play. Skip loops in older scenarios stay harmless.
- Each LP1 warp logs `warp lp1 223: on s223 at checkpoint h31 -> mission start` and is kept in `s.warps`. The runner logs
  each scenario's start (`start: s223, mission 0, checkpoint h31, 13 = 0x...`) and puts "start" and "warps" in the JSON.
- `run.py --only a,b,c` runs in the order given (to replay an order that failed).

## Solo enemy life by default (MissionDiff, 2026-12-02)

Test copies take Chris's `[Rules] Lp1Partners=On` (gamecopy\ini_sync.py), so Akfix's co-op factor gave LP1-stage
enemies x1.75 life (1 + 0.5 x 0.5 x 3 bots) even with the partners parked: s223_akrid_entrance, m01_hits_to_kill and
squad timings failed or drifted. run.py now forces the solo factor (`mission tough humans 1 bots 0`, `lib.S.solo_factor`)
before every scenario and sends `mission tough auto` as its last cleanup. A scenario that needs the copy's partner
factor says `PARTNERS = True`. Scenarios that force their own factor (tough_coop_lp1_only, s223_ak10_weakspot, ...)
keep doing so. compare.py / missiondiff.py tours do the same (`--partners` keeps the copy's factor).

## The suite (ported from teammates' scripts)

| Scenario | From | Checks | Last result (LP2y) |
|---|---|---|---|
| `door_probe.py` | Probe | LPC.types loaded, mLife / mPos / pointer path reads, spawn -> `unit_spawned`, life 0 -> `unit_killed`, `dev clear` -> `unit_removed`, stale ref = error | PASS |
| `post_tap.py` | Post `hold.py tap` | dev room data post, 10 Hz Q taps (dev.keys 128) capture in < 9.5 s | PASS, 7.80-7.82 s (Post: 7.83) |
| `post_hold.py` | Post `hold.py hold`, Post2 | `feel.dataPostHold 0`: a 4 s hold is LP2's one press (not captured); on: holding Q captures in the 10 Hz tap time +-10% (7.02-8.58 s), presses from the hold | PASS (LP2d, Post2 2026-11-06): 7.68 s, 73 presses; off: dest 0 |
| `post_flat.py` | Post `slope.py` | s104's flat post (picked by position, Post2: the record order changes between loads): no idle drift, a tap capture doesn't move you | PASS: 0 cm, captured in 7.80 s |
| `post_slope.py` | Post `slope.py`, Post2 | s104's sloped post (~25 deg) from the downhill side: a hold capture succeeds and moves you < 2 cm (`[Feel] DataPostStandFirm`); idle creep only recorded (separate finding) | PASS (LP2d, Post2 2026-11-06): 0.5 cm moved, captured in 7.69 s, 46.6 cm undone; idle creep 5.8 cm/s |
| `move_run.py` | Stride2 `m.py` / `suite.py` | s104 start: W run speed, direction vs camera, camera steady; W+LShift sprint faster, same direction | PASS: run 3.75 m/s, sprint 6.32 m/s, off 0.1 / -4.5 deg |
| `flicker_s104.py` | Flake `survey.py` + `stats.py` | `fx on`, survey points 0-2: 150 still frames + a 330-frame 360 deg turn, one-frame spikes of the frame mean | PASS: still 0/0/0, turning 1/0/0 (limit 3) |
| `fp_steady.py` | Visor2 `jitter.py` / `vsboard.py` | first person at the s104 start: run / sprint frame by frame (time step), eye vs your position < 4 cm peak-to-peak per axis and < 0.5 cm per frame, still first person; FOV per mode (TP 70, FP 90, VS 80) and no overshoot while boarding a spawned uVs05 (Q via dev.keys 128) | PASS (LP2f, Visor2 2026-11-06): run 1.6 / 1.2 cm, sprint 1.6 / 1.1 cm (head 6.7 / 8.1, 14.7 / 6.1); FOV 70 / 90 / 80, peak 90 |
| `s111_chain.py` | Hatch / Hive / lead (s111 door, uAk40, clear) | door 1 open after the load, zone s0 wakes group 6, `mission kill boss` -> `unit_killed` uAk40 -> `lp1_clear` | PASS: clear 1.0 s after the kill |
| `lp1_interior_filter.py` | Lumen3 2026-11-06 | s104 free camera: street weight 0, warehouse 1; camera through the warehouse door both ways (time paused, read every update): no step > 0.15, one direction, 0.5-1.0 s; `[LP1Look] InteriorFilter=0` -> 0 | PASS (LP2t): max step 0.067, 0.67 s |
| `lp1_look_match.py` | Lumen3 2026-11-07 | per stage in lp1_look_fit.json: matched free-camera views with LP1Filter on; full (FilterGamma / FilterSaturation 1): game = fit prediction within 6 % per view, zone mean luma within 8 % of real LP1 and channels within 8 levels; half (0.5 / 0.5): game = prediction, brightness kept within 5 %; LP1Filter=0 off | see notes\lp1-look.md |
| `s104_parking_lot.py` | Lot (Chris's 2026-11-06 s104 spots) | walk (W + `dev.turn` steering) from Chris's spots through LP1's VS-only walls into the parking passage and through the warehouse doorway | LP2x: FAIL with the old mission collision, PASS with the fixed `redirect_mission_s104.txt` (99 / 109 cm) |
| `exposure_setting.py` | Expo 2026-11-07 | per game EXPOSURE / BRIGHTNESS + GAMMA: paused free-camera views in LP2 1-1, the aArea_2_18 cut-scene, s104 street + warehouse, an LP1 demo, s111: EV -1 < 0 < +1, the other game's key changes nothing, back to 0 = same picture; BRIGHTNESS lifts / sinks p5 with clipping kept; GAMMA; the settings row path (`keys.sel` / `keys.step`) | PASS (LP2o, 253 s) |
| `walk_s104.py` (opt-in) | Walker (`work\lp1ref\walk.py`) | on foot, no teleport along a leg: Chris's s104 spots (parking passage, warehouse doorway, parking-lot drift to the mound) + route legs 0-2 of `routes\s104.json`: reached, no fall, not slower than LP1 (`routes\s104.lp1.json`) by > 25 % + 2 s; a leg LP1 doesn't finish either is only recorded | PASS (LP2n, 56 s) |
| `walk_s223.py` (opt-in) | Walker | s223 start pit: grapple up to the walkway (aimed with `dev.turn` / `dev.turnY`, `rc.press 6`), walkway to the platform, route legs 1-3: grapple lifts you, reached, vs LP1's times | PASS (LP2n, 53 s; grapple 1040 cm) |
| `noclip_no_fall_death.py` | Hover 2026-11-08 (Chris: noclip kills after a while) | s104 + LP2 1-1: fly 120 s 50 m up and 30 s under the floor (alive, cJump fall timers 0), fly off 3 m / 20 m up (lands, alive), god mode falling off the map (alive, no abyss death flags), no fly: falling off the map kills (~13 s) | PASS (LP2h single + split, 492 s): deaths 13.4 / 13.5 s |
| `roll_feel_lp2.py`, `roll_feel_lp1.py` (tags roll, feel) | Roll 2026-11-28 (Chris's two feel bugs) | LP2 1-1 / LP1 s104: gun and T-ENG swaps pressed during a roll (and between DoubleRoll rolls) are held and start right after the roll on the upper body, never a swap motion over the roll (`feel.swapRollFrames` 0; `[Feel] SwapAfterRoll=0` shows 41 frames); a roll during a fresh swap starts it over after; crouched + W and C at once stands up, moving 0.4 s first rolls, standing + running rolls at once, `CrouchRollDelay=0` = old | PASS (LP2b, 60 fps): 72 s / 40 s |
| `reload_bonus_damage.py` (tags reload, damage, feel) | Fix2 2026-11-30 | LP2 1-3, MG on a spawned uHmA0: plain hits take life with no bonus line; a PERFECT active reload (rc.press 7, then 8 at 48.5 %) -> `feel: perfect-reload bonus: a + b` with b = 15 % of a (the damage-core hook reads the attacker from the core's 3rd argument and returns the core's float) | PASS (LP2s): 20 + 3.0 per shell |
| `lp1_lp2_roundtrip.py` (tags warp, lp1, continue) | Fix2 2026-12-02 | s104 -> LP2 1-3 -> s104 -> death -> Retry -> LP2 1-3 -> s223: the LP2 chapter unloads the LP1 stage (event lp1_stage_unloaded, mission status (none), LP1 audio gain off, LP1 voice gone, MISSION FAILED idle, fx / state save without a stage); back on s104 a plain load with its zones armed, Retry at h7; s223 after LP2 a mission start | PASS (LP2f default + split) |
| `menus_click_to_edit.py` | Menus 2026-11-28 | pause menu by door input (`menu.*`): hovering every row keeps the page, a click opens MODIFIERS / SETTINGS; the wheel over a value changes nothing, a click edits, the wheel then changes it, Esc / Enter end editing (page stays), < > step once, keys / pad direct; CHANGE RULES MID-GAME Off hides MODIFIERS | PASS (LP2b, default + split, 30 s) |
| `s223_lp1_lights.py` | Lumen10 (s223-VI06) | s223: LP1's hangar uSpotLight present (cone 62.6, group 0x2000); the corridor capsule shadow light dims the character lights to ~0.1, open hall 1.0 (door `lights shadows`); stair view v07 has no white lamp box (type-14 glare quads off) | PASS (LP2d, Lumen10 2026-12-02): scale 0.100 / 1.000, bright share 0.0001 |

Full run, split build, copy started by the runner: `work\scratch\probe\suite_final.json` / `.txt`.

## For Merge's smoke.py

Proposal in the shared `Probe.md`: after its stops, while the copy still runs, smoke.py calls
`python work\scenarios\run.py work\scenarios\suite --copy <copy> --tags quick --json <smoke dir>\scenarios.json`
(attaches to the running copy: no second start, no quit) and counts exit code 1 as a FAIL stop.
