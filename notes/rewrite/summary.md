# Full rewrite: the combined answer (Keystone, 2026-11-01)

For Chris and WC. This combines the four sizing notes:
- [core.md](core.md): engine core and platform (Atlas)
- [render.md](render.md): rendering (Prism)
- [gameplay.md](gameplay.md): enemies, VS, weapons, objects, AI, missions (Gauntlet)
- [middleware.md](middleware.md): physics, UI, networking, audio/video (Weave)

History: [decision-full-rewrite.md](../decision-full-rewrite.md), [rewrite-track.md](../rewrite-track.md), [pace-log.md](../pace-log.md).

"Full rewrite" here means a standalone Lost Planet Combined program that runs both campaigns from each player's own game files, with no Capcom exe running. Ideally it is 64-bit, with a new renderer, Jolt instead of Havok, and our own UI instead of Scaleform.

(Saved by the main session from Keystone's report, because Keystone's tools blocked it from writing files. One correction: Keystone wrote that Steam co-op still fails to join on one PC. That changed in run 7 on 2026-10-31, when the second instance joined. The real Steam test with a friend's PC is still open. See [steam-coop.md](../steam-coop.md).)

---

## The answer on one screen

**How big:**
- About **9,000 hours** of focused work. The honest range is **4,700 to 15,300 hours**.
- On top of that, about **60 to 110 play sessions with Chris**, 10 to 25 of them with friends on their own PCs.

**How long:**
- **At the pace the estimates use:** about **1.5 years** with four teammates in parallel (range 9 months to 2.5 years). With one teammate, over 4 years.
- **If Claude teammates turn out to port big game code several times faster:** about **a year**. That speed is **not measured yet**. At that speed, Chris's play sessions decide the schedule, not the coding.

**Where the size comes from:**
- Gameplay is three fifths. Every enemy, Vital Suit, weapon and prop runs its own hand-written code: about 1,290 classes.
- Rendering and effects are another fifth.
- Engine core, physics, UI and networking together are the rest, and they are the cheap part.

**What V1 already pays for:** only about 300–350 of the hours: camera, input, the Steam session layer, LP1 mission flow, and probably our own HUD. Almost all of the 9,000 is extra beyond V1.

**What the decision is really about:**
- Roughly the first 1,000 hours are worth doing anyway, because they pay off inside the hybrid: Jolt, our own HUD, a new graphics backend, our own sound and network sync, and 64-bit-safe readers.
- The go / no-go is about the remaining **~8,000 hours**: porting all gameplay code, all drawing code and the engine core, and then dropping the exe.

**Recommendation:**
1. **Stay hybrid for V1.** The trigger the plan set for this decision is Steam co-op working with a friend, and that test is still open.
2. Keep writing our code so it compiles both into the DLL and into a future standalone program.
3. Decide with a measured number, not a guess.

**The single next step:** the **calibration batch** proposed by Gauntlet.
- Port four real gameplay pieces, verify them in shadow mode, and time it.
- That's one overnight run plus one or two play sessions.
- It turns the 4× uncertainty into a measured number. Thresholds are in §5.

---

## 1. One total, with the overlaps removed

The four teammates' numbers, added as they are, give 4,442 / 8,449 / 14,521 h.

**Double counts removed:**

| Overlap | What happened | Fix | Low / likely / high |
|---|---|---|---|
| Scene flow, the 212 `aArea_<ep>_<ch>` chapter classes, `sGameManager` (core vs gameplay) | Checked function by function (Atlas `core_buckets.csv` vs Gauntlet `partition.csv`): gameplay leaves area loading, `sGameManager` and `sPlanetMain` out, so the code is counted once, in core. The real byte overlap is ~0.1 MB, inside both notes' ±15 % | Kept in core, no hours removed. The play-session overlap is real (chapter playthroughs) | 0 h; sessions merged |
| MT sound engine (core vs middleware) | Both priced it, and both priced the sound readers | Keep Weave's larger figure; drop core's sound row and 4 / 6 / 8 h of duplicate readers | −49 / −76 / −118 |
| Movies | Counted three times | Keep render's | −10 / −16 / −27 |
| Replication (`cNetAct`, `cThinkNetPuppet*`) | In Weave's game-side sync and in Gauntlet's "Net puppets" | Drop Gauntlet's row; keep its co-op parity line | −15 / −30 / −60 |

**Gaps added (nobody sized these).** About **1.9 MB of game code (15 %) was outside all four areas**. About 0.5 MB of it is covered by Prism's class-level pricing. The rest is not:

| Gap | Size | Allowance | Note |
|---|---|---|---|
| Animation and character rigs (`uModel` motion layers, `uCnsIK`, `uChain`, `uSwingModel`, `uJointAnimator`, `uFacial`, `uAdhesion`, customisation models), collision queries (`sCollision`, `rCollision`), ~0.6–0.8 MB of unnamed helpers | ~1.0–1.3 MB | **300 / 550 / 900 h** | Rough figure, not sampled |
| Camera (`uCtrlCamera`, 283 functions / 208 KB) | 0.2 MB | **60 / 75 / 90 h** | V1 already owns it |
| DXVK test | – | 2 / 5 / 8 h | Prism's cheap experiment |

**Result:**

| Area | Low | Likely | High | Play sessions |
|---|---|---|---|---|
| Engine core and platform (after removals) | 253 | 442 | 744 | 3–4 |
| Rendering and effects | 1,230 | 1,940 | 3,030 | 15–30 |
| Gameplay, LP2 + LP1 (after removals) | 2,585 | 5,520 | 9,940 | 40–75 |
| Physics, UI, networking, audio (after removals) | 300 | 425 | 602 | 10–19 |
| Unclaimed engine code | 300 | 550 | 900 | (inside gameplay's) |
| Camera (V1) and DXVK test | 62 | 80 | 98 | – |
| **Total** | **~4,700** | **~9,000** | **~15,300** | **~60–110** |
| of which V1 needs anyway (camera, input, Steam session layer, LP1 mission flow and readers) | 117 | 189 | 295 | |
| of which V1 probably needs (own HUD and in-game screens) | 110 | 150 | 200 | |
| **Rewrite-only extra** | **~4,500** | **~8,600** | **~14,800** | |

**Play sessions are the real bottleneck.** The notes add up to 68–128 sessions; merging those that test several things at once gives **~60–110, likely ~80**. 10–25 of them need friends on their own PCs.
- Shadow mode only checks code that actually runs.
- Feel can only be judged by playing.
- Sessions don't run in parallel or overnight.
- At 2 a week, 80 sessions is about 9 months. **That is the floor on the calendar, however fast the code gets written.**

## 2. Hours into calendar

Assumptions: one stream is one teammate at ~40 focused hours a week; four streams in parallel; plus ~25 % for work that has to happen in order.

**(a) At the pace the notes used:**
- ~30 small functions an hour, measured on Claude in job 04.
- ~1–1.5 KB of big branchy code an hour, estimated, never measured.
- Verification adds 30–80 %.

| | Low | Likely | High |
|---|---|---|---|
| One stream | 2.3 years | 4.3 years | 7.4 years |
| Four streams | ~9 months | **~1.4 years** | ~2.3 years |

**(b) What the pace log suggests.** Research, format and converter work estimated at 4–8 h finished in 20–25 min, 10–20× faster. Examples:
- SBC writer: 1–2 weeks estimated, ~2.5 h actual.
- Walk tables for all 37 stages: 2–3 weeks estimated, ~1.5 h actual.
- These four sizing notes: 5.5–8 h each estimated, ~20–25 min each actual.

**For porting big branchy gameplay code that speed-up is unproven.** Verification, integration and play sessions don't speed up the same way.

A plausible case: writing 3–5× faster, verification ~2× faster, sessions unchanged.
- That brings the likely total to ~3,000–4,400 h, about 5–7 months of four streams.
- But 60–110 sessions at ~2 a week take 7–13 months.
- **So (b) is about a year, and the sessions set the pace.** If the calibration batch shows no speed-up, (a) stands.

## 3. Build order: milestones that keep the game playable

The hybrid DLL keeps running Capcom's code for everything not yet owned. Each system is written once, as portable C++. It builds into the x86 DLL (swapped in and shadow-verified there) and later into the x64 standalone. Nothing is written twice.

| # | Milestone | Hours (low / likely / high) | Sessions | What Chris gets | V1 anyway? |
|---|---|---|---|---|---|
| 0 | Steam co-op working (job 06) | not rewrite cost | friends | Co-op; the decision trigger | **V1** |
| 1 | **Calibration batch** (§5) | one overnight run | 1–2 | A measured pace; go / stay | half (the swap steps are V1's "swap while moving") |
| 2 | Portable core library: reflection generated from `class_fields.csv`, RNG/CRC/SHA-1, math, resource cache, **64-bit-safe readers** (ARC, XFS, OSF, SBC, MOD, TEX + the 10 in-place formats), differential fuzz harness | 104 / 192 / 352 | 0 | Groundwork; the launcher's LP1 conversion can use it | partly |
| 3 | DXVK drop-in test | 2–8 | 1 short | Maybe Vulkan, and a Steam Deck / Linux path | no |
| 4 | **Jolt inside the hybrid** (134 glue functions) | 40 / 50 / 65 | 3–5 | No more Havok | no; carries over 1:1 |
| 5 | **Own HUD and in-game screens** | 110 / 150 / 200 | 2–4 | Edge HUD at 32:9, HUD scale, accessibility, ping; Scaleform no longer draws in game | **probably V1** |
| 6 | **Own graphics backend inside the hybrid** (D3D12/Vulkan replaying Capcom's draw commands; shaders reused) | 150 / 200 / 280 | 2–3 | V2's new renderer with the LP2 look | V2 item |
| 7 | Own sound on FAudio, plus movies | 78 / 115 / 176 | 1–2 | Hooks for captions and sound indicators | partly |
| 8 | **Own network sync** with wide object IDs | 60 / 93 / 140 | 4–8 with friends | More than 4 players; enemy scaling past the 255-object cap; Horde 16 | session layer V1 |
| — | **Decision point:** everything above is ~800–1,000 h and pays off in the hybrid. Below is the ~8,000 h only the standalone needs | | | | |
| 9 | Rendering producers class by class (materials, lights, shadows, 44 filters, 46 effect types, LP1 effects), checked by frame diffs | 1,074 / 1,730 / 2,734 | 15–30 | Full control of the look | no |
| 10 | **Gameplay class by class, shadow-verified** | 2,527 / 5,390 / 9,680 | 40–75 | Modifiers, mixed enemies, movement presets, co-op scaling fully ours | parts; LP1 mission flow V1 |
| 11 | Engine core swap, plus the unclaimed animation/IK/collision code; boot the x64 standalone and drop the exe | 468 / 843 / 1,384 | shared with 10 | The standalone program. The exe stays on disk only as a data file (§6) | no |
| V1 | Camera, input, Steam session layer, LP1 mission flow and readers | 117 / 189 / 295 | in V1 sessions | | **V1** |

**Rules for the order:**
- Pin the engine interfaces first (motion, collision, effects, sound requests, physics handles), each with its own shadow tests.
- Start single-threaded; the game's locks already depend on a global multithread flag.
- Run gameplay on a fixed tick.

## 4. Pieces V1 already pays for

- **Own UI:** main menu, lobby, settings, loadout, pause. The HUD is very likely V1 as well, at 110–200 h.
- **Steam networking:** the `IPlatform` layer in `work\xlive` carries over. The session layer is 15–30 h.
- **LP1 mission flow, ~50 KB of code:**
  - `cStage100…620` are 47-byte stubs.
  - The real flow is 92 small per-stage classes (18 KB) plus `cMissionBase` / `cStageBase` / `cEventExec*`, all built on one global mission-flag word.
  - That's 30 / 70 / 140 h, and it shrinks the hybrid's own estimate too.
- **Camera and input:** 60–90 h and 12–35 h.

## 5. Calibration: turn the 4× range into a real number

| Piece | Size | Why this one |
|---|---|---|
| Median prop `uOm86b9` | 0.7 KB | Typical of 430 map-object classes |
| Median Akrid `uAk14` + `cThinkEmAkC9` | ~3.4 KB | Typical enemy body and think |
| One Vital Suit `uVs00` + `cThinkPlVs00` | ~34 KB | Big and branchy. If it doesn't finish overnight, that's the answer |
| Weapon-swap steps `uHuman::vfunc_565/566` | ~1 KB | Already understood, and V1 needs them |

**How:**
- A rewrite-track job on a private Ghidra copy.
- A minimal harness: unit-object snapshot, a recorder for side-effect calls, a pinned RNG.
- Time every phase.
- 1–2 Chris sessions.
- Measure **end-to-end KB per hour, written and verified**. The estimates assume about 1 KB/h.

**What the result means** (total ≈ 9,000 × (0.15 + 0.85 ÷ speed-up)):

| End-to-end pace | Rewrite total | Meaning |
|---|---|---|
| **4 KB/h or more** | ~3,300 h or less | **Go**, after V1 |
| 2–4 KB/h | ~3,300–5,200 h | Stay hybrid; do milestones 2–8; re-measure on a bigger batch |
| Under 2 KB/h | 5,200–9,000 h or more | Stay hybrid; own only what V1 and V2 need |

**Also required for a go:**
- Mismatches converge in at most 2 fix rounds per class.
- One session can verify a whole batch.

## 6. Hard findings that matter whatever the decision

1. **Replicated units and weapons use 8-bit IDs.** `sGameManager::WpPtr[256]` / `EmPtr[256]`, with 0xFF meaning none (`cNetWep::vfunc_16` 0x01017D00). In co-op at most 255 live enemies or weapons can be referenced on the wire. This affects V1 enemy scaling now, plus more than 4 players and Horde 16. Our protocol widens these IDs from day one. Many loops already handle 16 players; the hard 4s are the lobby and HUD `PL0..PL3`.
2. **Gameplay stats live only in the exe.** No archive entry is an `rWepParam` / `rCharaParam` / `rHitParam`. A standalone build must read each player's own `LP2DX11.exe` as a data file, because Capcom data can't go in our source.
3. **64-bit needs proper readers** for LMT, MOT, SDL, CFG, SPKG, LCM, FCA, FCP, GMD and SCS, plus the XFS class table and the runtime slots in MOD/SBC. Everything else is pointer-free.
4. **Shaders are reusable as they are:** 66,228 unique SM 5.0 DXBC blobs with full reflection.
5. **Save container decoded:** 0x20 header, SHA-1 with init constants XORed with 0xBEEFF00D, body XORed with 0x73 (from the key "shiorasikunai"), 0x5000 bytes. The 10 section layouts are not decoded yet.
6. **Some gameplay timing depends on frame rate:** per-update rolls such as `rand() % 3`.
7. **Network checks are spread through unit code,** so the engine build belongs in the lobby version key. Gameplay randomness is xorshift128 (0x007B18B0).
8. **Content fixes hide in code,** e.g. `uAk0E` moves a generator in area 6-13, and `aArea_1_08` has its own 6540-frame timer.
9. **Free wins:** `createProperty` (978 KB, 7.8 % of game code) can be generated from data we already have. Libraries cover the platform: SDL3, FAudio, libvorbis, zlib, ffmpeg or Media Foundation, Jolt, NVRHI.
10. **Coverage:** 15 % of game code was outside all four areas, priced above as an allowance; whoever plans milestone 11 should size it properly.

## 7. Method and limits

- Every number comes from the four notes, except the gap allowance and the session merge, which are Keystone's own.
- The overlap and coverage checks joined `work\scratch\rewrite\atlas\core_buckets.csv`, `work\scratch\rewrite\gauntlet\partition.csv` and `work\rebuild\tracker.csv`.
- Sizes are ±15 %, small next to the up-to-4× pace uncertainty, which the calibration batch fixes.
