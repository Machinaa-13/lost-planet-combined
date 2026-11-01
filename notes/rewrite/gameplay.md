# Full rewrite: gameplay share (Gauntlet, 2026-11-01)

Question: what would a standalone engine (no Capcom exe at run time) cost for **gameplay**: enemies, AI, map objects, weapons, Vital Suits, player, shared characters, mission logic, and the gameplay part of "untagged". Evidence from the function map, a new class census, a clone scan, a data-file census of the test install, and ~60 decompiled functions (LP2 private Ghidra copy, LP1 main project, both read-only). No game start, no git, no edits outside `notes\` and `work\scratch\rewrite\gauntlet\`.

## Summary

1. **Gameplay is ~6.2 MB of LP2's 12.5 MB game code (about half)**, ~24,000 of the 41,440 game functions: 4.5 MB in the tagged gameplay subsystems plus ~1.7 MB of the 4.6 MB "untagged" (and ~0.5 MB more that is mixed). About **1,290 classes carry their own behaviour code**; a typical one is small (median 0.7–2.7 KB by category), but a few base classes hold a lot (`uHuman` 205 KB, `uVitalSuit` 117 KB, `uAkC0` boss 111 KB, `uCharacterBase` 92 KB).
2. **Content is data-driven, behaviour is not.** Placement (722 ObjSets), LP2 mission flow (832 `rAIFSM` files on a fixed vocabulary of ~130 commands), triggers, nav, hit volumes, motions and effects are files a new engine can read as-is. But *what each unit does* is hand-written C++: the code that interprets data is only ~7% of gameplay code. Stats (`rWepParam`, `rCharaParam`, `rHitParam`) have reader classes but **no archive ships one**: the numbers are in the exe.
3. **Code is mostly unique**: near-clones are only ~8% of gameplay bytes (13–15% in VS and map objects). Pruning by "never placed" saves little, because LP1 content places many classes LP2 never does.
4. **LP1 on top is smaller than feared**: `cStage100`…`cStage620` are 47-byte stubs. LP1 campaign flow is ~50 KB of code (92 unregistered per-stage classes, 18 KB, plus `cMissionBase`/`cStageBase`/`cEventExec*`) with the rest in schedulers and AreaHit data. LP1-only gameplay classes are ~570 KB (boss `uAk10`, 162 objects, LP1's own shell family).
5. **Estimate (gameplay only, write + verify): ~2,600 / ~5,550 / ~10,000 hours (low / likely / high)**, plus **~40–75 play sessions** (Chris, some with friends). The likely case is ~140 working weeks for one stream. The pace for big branchy code (1–1.5 KB/h) has never been measured on gameplay; it drives the whole range.

## 1. Method

- **Class census** (`work\scratch\rewrite\gauntlet\census.py`): each vtable override/new slot from `dti_vfuncs.csv` belongs to its class. A target shared by several classes goes to their common ancestor. This fix matters: `uHuman`'s vtable was observed only up to slot 67, so naively its 615 inherited slots landed on `uHm00`. Helpers whose every caller belongs to one class (call-graph fixpoint over `calls.csv`) are added to that class. The same thing is done at category level.
- **Categories**, by class name: Akrid (`uAk*`, `cThinkEmAk*`), human enemies (`uHm<nn>`, `cThinkEmHm*`, `HmGenerator`), Vital Suits (`uVs*`, `uVitalSuit`, `cThink*Vs`), weapons (`uWp*`, `uShell*`, `uWeapon`), map objects (`uOm*`, `cThinkOm*`), player (`cThinkPl*`, `cThinkPlayer`, `uCtrlPlayer`, `cPlayer`), shared characters (`uCharacter`, `uCharacterBase`, `uFighter`, `uHuman`, `cThink`, `cScrAdj`), AI core (`cAI*`, `rAI*`, `cThinkPlanAI`, `rIntelligenceBox` …), FSM (`cFSM*`, `AIFSM`), net puppets (`cThinkNet*`, `cNetAct*`).
- **Untagged attribution**: first by category ownership, then by a majority vote of callers, then by address neighbours (MSVC keeps a translation unit together, so the nearest tagged functions on both sides are good evidence).
- **Work kinds** per function: `createProperty` (slot 3, field registration), trivial (getDTI/dtor/newInstance or < 32 B), leaf (< 250 B), "math" (≥ 1 KB with ≤ 3 callees: inlined matrix/joint code), branchy (the rest).
- **Clones** (`clones.py`): function bytes from the unpacked exe, with call targets and absolute addresses masked. Exact clones by hash, near clones by MinHash (Jaccard ≥ 0.7, size within 30%).
- **Data census** (`arcscan.py`, `placed.py`): every `.arc` under `game\LP2\nativePC` (2,951 archives, 45,333 unique entries, header reads only), and every LP2 ObjSet decoded with `tools\osf`.
- **LP1**: `ExportFunctions.java` run read-only on `ghirdra-projects\LP1` (`LostPlanetDX10.exe`) into scratch, then the same census (`census_lp1.py`).

Outputs: `class_census.csv`, `partition.csv` (every game function → category), `lp1_class_census.csv`, `arc_types.csv`, `placed.json`, and the decompiles `lp2_out1/2.txt` and `lp1_out1/2.txt`. All of them are in `work\scratch\rewrite\gauntlet\` (git-ignored).

## 2. Census

### 2.1 Classes per category (LP2)

"Own code" = own vtable functions + exclusive helpers. "With code" = > 200 B of own code. Median / p90 are over the classes with code.

| Category | Classes | With code | Own code | Median | p90 | Biggest |
|---|---|---|---|---|---|---|
| Enemy: Akrid | 180 | 131 | 1,131 KB | 1.7 KB | 27.7 KB | `uAkC0` 111 KB (boss), `uAk00` 67 KB, `uAk60` 61 KB, `uAkC4` 52 KB, `uAk0B` 51 KB |
| Enemy: humans (+ `cThinkEnemy`) | 181 | 106 | 149 KB | 0.7 KB | 1.2 KB | `uHm40` 20 KB, `cThinkEnemy` 20 KB, `cThinkEmHm40` 19 KB |
| Vital Suits | 417 | 200 | 934 KB | 1.1 KB | 13.5 KB | `uVitalSuit` 117 KB, `uVs03` 65 KB, `uVsCB` 43 KB, `uVs42` 38 KB, `cThinkPlVs` 25 KB |
| Weapons | 181 | 169 | 684 KB | 2.5 KB | 9.1 KB | `uShell01` 33 KB (grenade), `uWeapon` 31 KB, `uShell00` 22 KB, `uWp00` 22 KB |
| Map objects | 706 | 430 | 840 KB | 0.7 KB | 7.4 KB | `uOm868d` 17 KB, `uOm866b` 16 KB, `uOm86b8` 15 KB, `uOm7100` 12 KB (data post); top 10 = 16% |
| Player | 52 | 6 | 73 KB | 4.1 KB | 37 KB | `cThinkPlayer` 36 KB, `uCtrlPlayer` 26 KB; the 189 `cThinkPlHm*/PlVs*` are stubs |
| Characters (shared) | 10 | 10 | 406 KB | 10.7 KB | 210 KB | `uHuman` 205 KB, `uCharacterBase` 92 KB, `cThink` 50 KB, `uCharacter` 30 KB, `uFighter` 16 KB |
| AI core | 255 | 166 | 202 KB | 0.5 KB | 2.5 KB | `cThinkPlanAI` 18 KB, `cAIPlanMoveTrace` 13 KB, `rIntelligenceBox` 11 KB |
| FSM | 105 | 59 | 71 KB | 0.5 KB | 1.6 KB | `cFSMCharacterBase` 14 KB, `cFSMTaskCtrl` 8 KB, `cFSMOrder` 7 KB |
| Net puppets | 293 | 11 | 42 KB | 1.3 KB | 7.2 KB | `cNetAct` 16 KB; the 280 `cThinkNetPuppet*` are stubs |

**~1,290 classes need behaviour code.** Most are small; the weight sits in the base classes and the big units. Thin subclasses with only a few slots (`cThinkEmAk0E` 0.5 KB, `cThinkPlHm*`, `cThinkNetPuppet*`, the `uVs25/75/95` colour variants of `uVs00`) are where the counts are inflated.

### 2.2 Partition of all 41,440 game functions

| Group | Functions | Bytes |
|---|---|---|
| Gameplay categories (class-owned or tracker-tagged; includes 1,990 functions / 0.52 MB the tracker had as untagged) | 20,725 | **5.03 MB** |
| Untagged → gameplay by caller vote or address neighbours | 3,538 | **1.19 MB** |
| Untagged → mixed (callers/neighbours disagree; counted half) | 1,354 | 0.52 MB |
| Untagged → other (engine classes: `uModel` 231 KB, `uEffect` 137 KB, `uCnsIK`, `uChain`, `uSimSoftBody`, `sCollision`, `sGameManager`, `sPlanetMain` …) | 6,087 | 2.27 MB |
| Non-gameplay subsystems (rendering, UI, network, area loading, sound, camera, input, Havok glue, MT core, save) | ~9,700 | 3.2 MB |

**Gameplay ≈ 6.2 MB firm, 6.5 MB with half of "mixed"**: about half of all game code. Of the 4.6 MB "untagged", ~1.7 MB is gameplay (37%), ~0.5 MB is mixed, and the rest is engine.

Engine-side classes that gameplay leans on hard and that I assume another teammate rebuilds (they are not in my numbers): `uModel` (motion layers, 231 KB), `uEffect`, `uCnsIK`/`uChain`/`uSwingModel`, `sCollision` + `cScrAdj` internals, `sSound`, schedulers, `sGameManager`/`sPlanetMain` game state, the Havok glue.

### 2.3 What kind of work it is

| Category | Total | createProperty | Trivial | Leaf (count) | Math | Branchy (count) |
|---|---|---|---|---|---|---|
| Akrid | 1,215 KB | 56 | 30 | 207 KB (1,835) | 65 | 857 KB (1,138) |
| Humans | 150 KB | 8 | 3 | 46 KB (465) | 3 | 90 KB (161) |
| Vital Suits | 988 KB | 78 | 20 | 164 KB (1,635) | 66 | 660 KB (900) |
| Weapons | 752 KB | 78 | 15 | 156 KB (1,477) | 28 | 475 KB (592) |
| Map objects | 905 KB | 39 | 31 | 230 KB (2,177) | **255** | 351 KB (544) |
| Player | 85 KB | 3 | 1 | 14 KB (175) | 12 | 55 KB (68) |
| Characters (shared) | 473 KB | 57 | 4 | 50 KB (462) | 42 | 320 KB (386) |
| AI core | 313 KB | 55 | 37 | 59 KB (630) | 31 | 130 KB (161) |
| FSM | 106 KB | 42 | 8 | 17 KB (181) | 2 | 37 KB (39) |
| Net puppets | 42 KB | 2 | 2 | 8 KB (90) | 2 | 28 KB (41) |
| Untagged → gameplay | 1,185 KB | 0 | 15 | 210 KB (2,031) | 157 | 803 KB (863) |
| Untagged → mixed | 516 KB | 0 | 7 | 75 KB (725) | 128 | 305 KB (333) |
| **All** | **6.7 MB** | **0.42** | **0.18** | **1.24 MB (11,883)** | **0.79** | **4.1 MB (5,226)** |

- **createProperty (0.42 MB) is mechanical.** It is the field registration list, and our `EmuProps` emulation already recovers it, so a generator produces the field schema.
- **"Math" (0.79 MB) shrinks a lot.** It is mostly inlined x87 matrix and joint code. `uAkC0::vfunc_15` (17.6 KB) and `uOm868d::vfunc_15` (11 KB) are per-frame joint solvers that become a few dozen lines with a math library.
- **The real load is ~4.1 MB of branchy code plus ~11,900 leaf functions.**

### 2.4 Clones and pruning

- **Clones**: exact clones (masked) are 348 KB (5.4%); near clones beyond the first of each group are 494 KB (7.6%) of the 6.5 MB.
  - By category: VS 13%, map objects 15%, weapons 9%, humans 28% (on a small base), Akrid 5%, the rest ≤ 4%.
  - So copy-paste families exist (VS colour variants, `uOm86XX` props, `uWpCategory` guns), but they don't change the order of magnitude.
- **Pruning by placement**: LP2's own ObjSets place 448 unit classes (722 sets).
  - The unplaced classes still hold real code: 260 KB in Akrid, 322 KB in VS, 350 KB in objects.
  - Many of them are LP1 units (`uVs41`/`uVs42`, `uHm40`, `uAk08`, `uAk15` …) that the LP1 campaign places, units that code or FSMs spawn (bosses such as `cThinkEmAkC0`), or base classes.
  - Only dev/test units (`uHavokTool*` and similar) are safe to drop. Assume ≤ 5% savings.

### 2.5 LP1 (same method)

| LP1 category | Classes | Own code | Notes |
|---|---|---|---|
| Akrid | 87 | 601 KB | **LP1-only: 8 classes, 113 KB** (`uAk10` 69 KB, `uAk1A` 18 KB, `uAk1B` 15 KB, `cThinkEmAk10` 11 KB) |
| Map objects | 342 | 544 KB | **LP1-only: 162 classes, 213 KB** (doors/lifts `uOm83xx`, debris `uOm82xx/86xx`: `uOm8604` 16 KB, `uOm863b` 13 KB, `uOm8304Base` 10 KB, `uOm8305` 10 KB) |
| Weapons | 83 | 299 KB | **LP1-only: 53 classes, 185 KB**: LP1's own projectile family `uShellModel*` / `uShellEffect*` (LP2 uses `uShellNN`) |
| Vital Suits | 99 | 422 KB | LP1-only: 8 small classes (`cThinkNpcVs*`, `uVs02`, `uVs08`), 6 KB |
| Humans + `cThinkEnemy` | 31 | 59 KB | LP1-only: `uHm6A` |
| Player / shared characters | 36 | 234 KB | all names shared with LP2 |
| Mission flow | 62 | 68 KB | **campaign part ~50 KB**; the rest is versus (`cChapter0E` 18 KB), title/demo menus, `cTrans` |
| FSM | 27 | 6 KB | LP1's own `cFSMManager`/`cFSM::State` family (LP1 has no `rAIFSM`) |

The shared-name classes are separate implementations: 1.65 MB in LP1 against 1.98 MB in LP2 for the same class names. The hybrid already runs LP1 content on LP2's classes (Thermal, `lp1-enemies.md`). That is the parity target I assume here, not original-LP1 behaviour.

## 3. What I looked at

~60 functions decompiled. Difficulty means how hard it is to reproduce exactly, for co-op players who would notice: **E** = easy (mechanical), **M** = moderate (branchy, but local state), **H** = hard (many engine calls, flags shared with other systems, RNG/network).

| Address | Function (size) | Finding | Diff. |
|---|---|---|---|
| `0x009B5570` | `uCharacterBase::vfunc_57` mode dispatch | switch on mode byte (`+0x19`): 0–0x41 → vtable slots 92–110; mode 4 has a network branch (`g_sPlanetNetwork+0x20` bit 1) | E |
| `0x00C594E0` | `uHuman::vfunc_92` mode 0 (457 lines) | pure step → slot table (63 cases), with variants for weapon state and `mUCharFlag2 & 0x10000` | E |
| `0x00C613F0` | `uHuman::vfunc_94` mode 2 | same pattern, 50 cases, 45 virtual calls | E |
| `0x00C4D0D0` / `0x00C4D1C0` | `uHuman::vfunc_565/566` swap put-away/draw | ~50 lines each: zero `mSpd`, play hard-coded motion 0x146/0x1E4, end at frame 4.0 or on the layer's "finished" flag | E, but there are **hundreds** (uHuman has 682 slots, uVitalSuit 758) |
| `0x00C61BA0` | `uHuman::vfunc_594` T-ENG step | multi-phase step, 9 helpers, motion frames | M |
| `0x00c5c4c0` | `uHuman::vfunc_373` (6.4 KB) | 64 ifs, 27 tuning constants in .rdata, uses delta time | M–H |
| `0x009D3970` | `uCharacterBase::vfunc_49` position adjust | calls `cScrAdj` + floor checks; depends on the SBC/collision rebuild | M (engine-bound) |
| `0x009d4210` | `uCharacterBase::vfunc_151` (9.4 KB) | 249 ifs, 72 helpers, 10 network checks, 13 `sGameManager` reads: damage/state core | **H** |
| `0x0093b830` / `0x009367d0` | `cThinkPlayer` update + helper (3 KB each) | input → action requests; 102 ifs in the helper | M–H |
| `0x0098afe0` | `cThinkEnemy::vfunc_07` | enemy brain tick, 30 ifs | M |
| `0x0096eb00` | `cThinkEmHm40::vfunc_18` | damage-reaction choice: flag tests, weapon-class checks (`uWp1b` DTI), **RNG** (`FUN_007dd700() % 3`) | H |
| `0x0095ae80` | `cThinkEmAk0E::vfunc_134` | 24 lines; a typical thin think subclass | E |
| `0x00967950` | `cThinkEmAkC9::vfunc_142` | target choice loops over **all 16** `sGameManager::mpPlayer` | M |
| `0x0091dfc0` | `cThinkPlanAI::vfunc_09` | partner AI planning, 63 ifs | M–H |
| `0x00a48510` | `uAk0E::vfunc_52` setup | reads ObjSet `userData` 1–7 (spawn counts, intervals); **hard-coded fix for area 6-13 at one position** | M |
| `0x00a487d0` / `0x00a475b0` | `uAk0E` helpers (2.9 KB each) | spawn/generator logic | M |
| `0x00aca850` | `uAkC0::vfunc_15` (17.6 KB) | boss joint/procedural pose: inlined matrix math | M (shrinks a lot) |
| `0x00abe0a0` | `uAkC0` helper (7 KB) | boss attack logic, 33 constants | H |
| `0x00a6c790` | `uAk14::vfunc_467` (median Akrid) | 393 B attack step | E–M |
| `0x00c31150` | `uHm40::vfunc_94` | soldier mode-2 table: 72 cases, 73 virtual calls | E |
| `0x00b3d980` | `uVitalSuit::vfunc_53` (4.2 KB) | VS update: 89 ifs, 55 cases, network and game-manager reads | H |
| `0x00b2a830` | `uVitalSuit::vfunc_337` | **194 cases switching on the VS type byte (`+0x1E`)**: per-type behaviour lives in the base class | M–H |
| `0x00b465b0`, `0x00b64fb0`, `0x00b424b0` | `uVs00::vfunc_162`, `uVs03` helper, `uVs25` (colour variant) | VS weapons/arms; `uVs25`/`75`/`95` are byte clones | M / E |
| `0x009447c0` | `cThinkPlVs::vfunc_185` (18.7 KB) | player VS control for all VS types in one function, **255 cases** | H |
| `0x00c8b2f0` | `uWp00::vfunc_70` | hit callback: target kind, collision material, sub-hit routing | M–H |
| `0x00cd2680` | `uWp31::vfunc_450` (shotgun) | network and game-manager checks | M |
| `0x00df91e0` | `uShell01::vfunc_70` (6 KB) | grenade contact response, 165 cases | H (Havok feel) |
| `0x00e1cae0`, `0x00cbfbe0` | `uShell1d::vfunc_99`, `uWp67::vfunc_356` (median weapon) | 1.4 KB / 0.8 KB, shot logic | M |
| `0x00c84d80` | `uWeapon::vfunc_338` | 7 network checks | H |
| `0x00d6ddf0`, `0x00ce5710` | `uOm868d::vfunc_15` (11 KB), `uOm4006::vfunc_14` (5 KB) | joint/transform math, 0–2 calls | M (shrinks) |
| `0x00d925e0` | `uOm86b9::vfunc_53` (median prop) | activates on `g_sMain->mDataBoxFlag` bit `userData[0]`, plays motion, spawns effect | E |
| `0x00cfff50`, `0x00D49E90` | `uOm7100::vfunc_52` (data post), `uOm7003::vfunc_96` (snow mound) | known from `lp1-enemies.md` | M |
| `0x01026f90`, `0x010331f0` + 6 more `vfunc_10` | FSM command registration | named commands with handler + parameter DTI ("Motion Set", "Life Set", "Area Hit Set", "Call Request Set" …); **8 tables, ~9.6 KB, ~130 commands** | E–M per command |
| `0x01020230`, `0x0074b340` | FSM handlers / `cAIFSM` | small handlers | E |
| `0x00889360` | `aArea_1_08::vfunc_07` | per-area code: cutscene steps + the 6540-frame timer | M |
| `0x00ffbdd0` | `cNetAct` (3.2 KB) | unit state replication | H |
| LP1 `0x009c9060`, `0x009cc020`, `0x009cb3e0` | `cStageBase` teardown, mission loader | load `tool\mission%x0\s%03x(scr/obj)` schedulers, `SoundN\seg`, sky files | M |
| LP1 `0x009c6190` (973 B), `0x009c6b20`, `0x009c5130` | per-stage update functions | **mission logic on a global flag word** (`[0x00D47AE4]+0x10428/0x1042C`), timers on the frame delta (`+0x68`), distance checks | M |
| LP1 table dump `0x00C22800`+ | per-stage vtables | **92 unregistered per-stage(-part) classes**, 16 slots each; 299 unique functions, 18 KB, in `0x009C4280`–`0x009C9060` | |
| LP1 `0x009cf8f0`, `0x009cfe90`, `0x009a1910` | `cMissionBase` slots, `cEventExecPuppetDemo` | mission state (stage number, next stage, pause, event exec) | M |

**Patterns that matter for the estimate:**
- **The action system is many small step functions, not a few big ones.** Mode handlers are dispatch tables. Each step is a 50–200-line state machine with hard-coded motion numbers and frame thresholds. That is easy to port one by one, but they are numerous, and their exact frame numbers *are* the feel.
- **Per-type behaviour often lives in base-class switches** (`uVitalSuit::vfunc_337` with 194 cases, `cThinkPlVs::vfunc_185` with 255). Per-class "own code" undercounts per-type logic, but the byte totals are right.
- **Network checks are everywhere.** 8 of the 38 LP2 functions in batch 1 read `g_sNetRuleMediator`/`g_sPlanetNetwork` (`uCharacterBase::vfunc_151` 10 times, `uWeapon::vfunc_338` 7 times). Replication is inside gameplay code, not only in `cNetAct`.
- **Content fixes hide in code**: `uAk0E` moves a generator in area 6-13; `aArea_1_08` has its own timer. Expect dozens of these; only playing every chapter finds them.

## 4. Data-driven vs code

What a new engine can read **as-is** from each player's files (counts are unique entries in the test install):

| Data | Files | What it drives | Code a new engine needs |
|---|---|---|---|
| `rObjSet` (OSF) | 722 | every placed unit, its think class, arms, userData | reader done (`tools\osf`) |
| `rAIFSM` (XFS) | 832 | LP2 mission flow, scripted unit behaviour | XFS reader done; FSM core + **~130 command handlers** (FSM 106 KB) |
| `rAreaHitLayout` / `rAreaSetLayout` / `rAreaTerritoryLayout` / `rAreaBarrierEdit` | 151 / 78 / – / 6 | triggers, spawn zones, checkpoints, barriers | small readers; semantics in area/FSM code |
| `rInitPosSet` | 495 | spawn points | reader |
| `rHmGenerator` (+ control) | 202 | human spawners | `HmGenerator` classes (~8 KB) |
| `rIntelligenceBox`, `rAIWayPoint` (+ graph), `rAINavigationMeshList`, `rThinkTable`, `rThinkScript`, `rThinkPlanAI`, `rAIPositionEvaluationFuncList` | 92, 58, 55, 31, 25, 5, 1 | AI areas, routes, nav, think tuning, partner plans | AI core (313 KB) interprets them |
| `rMotionList` / `rMotion` | 3,038 / 312 | all animation | engine motion system (not mine); **which** motion plays is in code |
| `rHit` | 352 | hit volumes and per-attack hit data | reader + damage code |
| `rHavokLinkCollisionLayout`, `rHavokConstraintLayout` | 1,129 / 14 | body links, ragdoll rigs | physics teammate (Jolt plan) |
| `rBtnAct`, `rObjAdj`, `rCollisionObj` | 83 / 286 / 38 | button prompts, object attach points | readers |
| `rScheduler` | 1,277 | timelines (cutscenes, LP1 stage scripts, scenery) | scheduler interpreter (engine; LP1 needs it for mission flow) |
| `rEffectList`, `rEffectProvider`, `rSoundMotionSe`, `rSoundSeGenerator` | 3,655, 527, 403, 336 | effects and sounds per motion/event | engine |

**What is not in the data:**
- **Per-unit behaviour**: attacks, damage reactions, AI decisions, VS weapons, object gimmicks. That is all C++, ~1,290 classes.
- **Tuning stats.** `rWeaponParamLayout` (`rWepParam`), `rCharaParamLayout`, `rHitParamLayout` and `rShellHitParamLayout` exist as reader classes (`vfunc_06` returns the extension), but **none of the 45,333 archive entries is one of them**. So weapon damage, character life and shell parameters are compiled into the exe, either as constants in code (`uHuman::vfunc_373` reads 27 .rdata constants) or as `createProperty` defaults (`mLifeMax` is registered in `uCharacterBase::createProperty`; `mVirtualLife` in `uAk0A`/`uAkC0`/`uAk0E`).
- Motion numbers, frame thresholds and per-area exceptions.

**Share:**
- **By content, LP2 is strongly data-driven.** Per-area C++ is tiny: 100 `aArea_<ep>_<ch>` classes hold 51 KB in total, median 325 B (biggest `aArea_5_05`, 3.8 KB). Mission flow is the FSM.
- **By code**, the interpreters of data (FSM, AI core, generators) are **~0.45 MB, about 7% of gameplay code**. The other ~93% is hand-written behaviour that has to be ported function by function.
- **By effort**, the data side (readers + FSM + AI services) is ~5–8% of the gameplay hours. The format readers are hours each (pace rule).

## 5. Estimate

### 5.1 Pace assumptions

| Work kind | Low-hours case | Likely | High-hours case | Basis |
|---|---|---|---|---|
| Leaf functions (< 250 B) | 40 / h | 30 / h | 20 / h | measured on the camera (`rebuild-loop.md`: 17 leaves in ~30 min) |
| Branchy code | 3 KB / h | **1.5 KB / h** | 1 KB / h | `rebuild-loop.md` estimate, **never measured on code this big** |
| "Math" code | 6 KB / h | 4 KB / h | 3 KB / h | collapses to library calls |
| createProperty, trivial | generator | generator | generator | `EmuProps` output → schema |
| Verification (shadow mode + fixes), on top of writing | +30% | +50% | +80% | the rebuild loop (≥ 2 real situations, zero mismatches); gameplay needs a state-snapshot harness |
| Clone discount | per category, 4–28% (§2.4) | | | |

I assume the engine layer (motion, collision/`cScrAdj`, effects, sound, physics, resources, schedulers) exists with MT-compatible semantics. Gameplay is ported **onto** it as a faithful transliteration of the decompiled code into our own data structures. Not redesigned: co-op players notice when something behaves differently.

### 5.2 Per category, hours (write + verify)

| Category | Gameplay code | Low | Likely | High | Evidence |
|---|---|---|---|---|---|
| Enemy: Akrid | 1,215 KB | 420 | 920 | 1,660 | 131 classes with code; bosses 50–110 KB each; 857 KB branchy |
| Enemy: humans | 150 KB | 40 | 90 | 160 | thin subclasses over `uHuman`; 28% clones |
| Vital Suits | 988 KB | 310 | 670 | 1,200 | `uVitalSuit` 117 KB + 200 VS classes; type switches in the base |
| Weapons | 752 KB | 240 | 510 | 910 | 169 classes; shells tied to the Havok feel |
| Map objects | 905 KB | 240 | 470 | 830 | 430 classes, median 0.7 KB; 255 KB is joint math |
| Player | 85 KB | 30 | 65 | 120 | `cThinkPlayer`, `uCtrlPlayer` |
| Characters (shared) | 473 KB | 160 | 340 | 620 | `uHuman` 205 KB (action steps), `uCharacterBase` 92 KB (damage/state core) |
| AI core | 313 KB | 80 | 170 | 300 | path finding, boids, plans, condition trees |
| Mission logic (FSM) | 106 KB | 20 | 45 | 80 | ~130 commands + core |
| Net puppets / `cNetAct` | 42 KB | 15 | 30 | 60 | replication glue (network teammate: transport) |
| Untagged → gameplay | 1,185 KB | 430 | 920 | 1,650 | helpers of the above (§2.2) |
| Untagged → mixed (half) | 258 KB | 90 | 190 | 330 | |
| **Sum** | **6.5 MB** | **2,070** | **4,420** | **7,910** | |

### 5.3 Fixed costs on top

| Item | Low | Likely | High |
|---|---|---|---|
| Gameplay shadow harness: snapshot a ~9–10 KB unit object before/after, record side-effect calls (spawn shell/effect/sound, requests), pin the RNG | 40 | 80 | 150 |
| Gameplay data readers (~20 formats; OSF and XFS already done) | 20 | 40 | 80 |
| Field-schema generator from `createProperty` emulation (0.42 MB of registration code) | 8 | 20 | 40 |
| Co-op parity: host/puppet behaviour, the network checks spread through unit code | 40 | 100 | 200 |
| Integration and debugging buffer (10%) | 220 | 470 | 840 |
| **LP2 gameplay total** | **~2,400** | **~5,130** | **~9,220** |

### 5.4 LP1 extras

| Item | Low | Likely | High |
|---|---|---|---|
| LP1-only classes, ~520 KB of unit code (`uAk10` boss + 2 Akrid, 162 objects, the `uShellModel*`/`uShellEffect*` family, NPC VS AI) | 170 | 350 | 640 |
| LP1 campaign flow, ~50 KB (92 per-stage classes, `cMissionBase`, `cStageBase`, `cChapterSingleGame`, `cEventExec*`, the mission flag word) | 15 | 40 | 80 |
| LP1 data readers / converters (AreaHit/AreaSet semantics, LP1 schedulers, routes) | 15 | 30 | 60 |
| **LP1 total** | **~200** | **~420** | **~780** |
| *Optional:* original-LP1 behaviour for the 1.65 MB of shared-name classes, instead of LP2's | +550 | +1,100 | +2,000 |

### 5.5 Total

**Gameplay, LP2 + LP1: ~2,600 / ~5,550 / ~10,000 hours.** At 40 h/week of focused work in one stream that is ~65 / ~140 / ~250 weeks. Teammates can run categories in parallel: Akrid, VS, weapons and objects barely share code below the shared character classes. But verification funnels through play.

**Play sessions (not in the hours):**
- every LP2 chapter at least twice solo with shadow mode on (~2 × 12 h)
- the 37 LP1 stages twice (~2 × 10 h)
- targeted boss/VS sessions
- co-op runs with friends
- **≈ 30–60 sessions with Chris and 6–15 with friends, ~40–75 in total.** The number scales with how many classes are swapped per session.

**Effect on "% owned":** gameplay is ~24,000 of the 41,440 tracked functions (~58% of functions, ~50% of the bytes). Finishing it alone moves the number from 0.04% to ~50% by bytes.

## 6. Risks

1. **Behavioural parity is the real cost.**
   - Hard-coded motion numbers and frame thresholds (`0x146` at frame 4.0), flag words shared across systems (`mStatus`, `mUCharFlag0/2`, `mMomentFlag`, `g_sMain->mDataBoxFlag`), and one-off content fixes in code (`uAk0E` in 6-13).
   - A rewrite that is "close" will feel wrong. Shadow mode only verifies what is played, so rarely seen branches (versus-only VS types, boss phases) stay unverified until someone plays them.
2. **The pace is unmeasured.** The 1–1.5 KB/h is an estimate from the camera scope. Calibrate it before committing: the rewrite track's overnight batch should port a median prop (`uOm86b9`, 0.7 KB), a median Akrid (`uAk14` + `cThinkEmAkC9`, ~3.4 KB), one VS (`uVs00` + its think) and the swap steps (`uHuman::vfunc_565/566`, already understood), then verify them in shadow mode. That gives a measured KB/h for exactly this code.
3. **Frame-rate dependence.**
   - MT runs gameplay on a 30-units-per-second delta (`g_sMain->mTrueDeltaTime`, per-line `mDeltaTime`). LP1 per-stage code uses `[0x00D47AE4]+0x68` with a constant fallback, and timers count in those units (1-08: 6540 = 218 s).
   - But many decisions are evaluated **once per update** (random rolls like `rand % 3`, edge checks), so their odds change with the frame rate.
   - For parity, the new engine should run gameplay on a fixed tick (30 or 60 Hz) and interpolate rendering. This also follows the "nothing frame-rate dependent" rule.
4. **Network sync of gameplay.**
   - Replication is not a layer you can swap: unit code branches on the network role all over (8 of the 38 batch-1 functions). Host-owned units drive puppets on clients (`cThinkNetPuppet*`, `cNetAct*`).
   - Host authority (our decision) keeps clients from having to be deterministic. But the host's new engine must produce the same replicated state, in the same packet format, as Capcom's code, *or* both sides must run the new engine (mixed hybrid/standalone lobbies are then impossible, so the engine version goes into the lobby key).
   - Many loops already go to 16 players (`mpPlayer[16]` in `cThinkEmAkC9`), which suits the "more than 4" goal.
5. **Tuning data lives in the exe.** With no param files shipped, the standalone engine must still read numbers out of each player's own `LP2DX11.exe` at run time (as a data file, the way we read archives), or we would be putting Capcom data in our source, which the ground rules forbid. This needs a table extractor (constants in .rdata, property defaults, motion IDs). Budget: inside the readers line, but it is a design constraint: the exe becomes a required data file, not a program.
6. **LP1 mission logic.**
   - Smaller than expected: ~50 KB of code, plus schedulers and AreaHit data. But it rests on a global mission-flag word that LP1's schedulers, AreaHit zones and per-stage code all write.
   - Its meaning has to be reverse-engineered per stage. That is play-session work: 37 stages, 306 code-spawned records (Thermal §4).
   - The finding also helps the hybrid: the cStage port Thermal sized at 1–1.5 weeks is a ~50 KB job.
7. **Physics feel.** Grenades (`uShell01`, 165-case contact response), ragdolls and VS wrecks depend on Havok behaviour (Jolt risks in `rewrite-track.md`). Gameplay code ported faithfully on top of different physics still plays differently.
8. **Engine-API coupling.** Gameplay calls deep into `uModel` motion layers (`vtable +0x38C/+0x390` play-motion calls everywhere), `cScrAdj`/`sCollision`, effects and sound. If the engine teammates change those semantics, gameplay parity breaks silently. **Pin the engine API first, with its own shadow tests.**
9. **Census fuzz.**
   - The untagged split is by call graph and address neighbourhood (±0.5 MB "mixed").
   - Class ownership ignores helpers shared between two classes (3.25 MB is shared or indirect; it is counted in the partition, not per class).
   - "Math" vs "branchy" is a heuristic.
   - Expect ±15% on sizes. The pace uncertainty (3×) dominates.

## 7. Pace log

| Work | Estimate | Actual |
|---|---|---|
| Read existing notes, tracker, CSVs | 30 min | ~2 min |
| Class census + LCA fix + untagged attribution + partition (`census.py`) | 1.5 h | ~4 min |
| Data census of 2,951 archives + ObjSet placement scan | 1 h | ~2 min |
| LP1 function export (read-only) + LP1 census + per-stage table dump | 1 h | ~3 min |
| ~60 decompiles (2 LP2 batches, 2 LP1 batches) and reading them | 2–3 h | ~5 min (headless runs in the background) |
| Clone scan (`clones.py`) | 1 h | ~1 min |
| Estimate model + this note | 1 h | ~5 min |
| **Total** | **~8 h** | **~20 min** (09:06 → ~09:26 wall clock) |
