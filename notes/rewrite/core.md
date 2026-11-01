# Full rewrite sizing: engine core and platform (Atlas, 2026-11-01)

Scope: MT core (MtObject/MtDTI/MtProperty, allocators, containers, streams, math/geometry), main loop and threads, the unit/move-line system, resources and archives, area loading and scene flow, input, save/load, sound, config/game state, movies, plus the 64-bit question. Rendering, UI/Scaleform, physics/Havok, network, AI, characters, weapons and mission FSMs belong to the other three teammates.

Ghidra: private copy `ghidra-copies\atlas`, read-only, 3 headless runs (≈85 functions read by hand, 270 resource-loader functions scanned by script). Decompiles stay in `work\scratch\rewrite\atlas\` (git-ignored). The game was not started. Nothing under `D:\Steam` was written. No git commits.

## Summary (5 lines)

1. **Size:** my area is **5,238 of 41,440 game functions, 1.09 MB of 12.5 MB (8.7 % of game bytes)**. Of that, 141 KB is `createProperty` registration code that can be generated from data we already have, and ~17 KB is dev/editor-only code.
2. **Effort, focused hours:** **low 306 / likely 526 / high 877 h**. Without the three items that overlap the mission-logic/gameplay teammates (scene-flow classes, the 212 per-chapter area classes, `sGameManager` game state): **246 / 421 / 707 h**. Pace: measured ~30 small functions/h and ~1.25 KB/h for big branchy code, discounted where an open-source library replaces the code.
3. **Easy:** the platform layer is thin, and good libraries exist for all of it: SDL3 (window, input, raw mouse, gamepads), **FAudio** (an open reimplementation of the exact XAudio2 2.6 API LP2 uses, reverb included), libvorbis, zlib, mimalloc, enkiTS, ffmpeg for the two WMV movies. MT's allocators, containers and streams become STL. **Hard:** area/scene code is the integration hub (one 4 KB function touches 20+ singletons), MT's own sound engine sits above XAudio2 (230 KB), and so does the 165 KB geometry library.
4. **64-bit:** no shipping file stores real pointers, but **10 formats are loaded whole and relocated in place** (32-bit offset slots overwritten with pointers): LMT, MOT, SDL, CFG, SPKG, LCM, FCA, FCP, GMD and SCS. The XFS class table is relocated the same way, and MOD/SBC records have pointer-sized runtime slots. A 64-bit engine needs a parse-into-own-structs reader for each of these. Havok packfiles are 32-bit-layout but go away with Jolt. Everything else (ARC, XFS objects, OSF, TEX, SBC, LNV, saves) is pointer-free.
5. **How to build it:** write the core as portable C++ that compiles **both** into the x86 DLL (shadow-verify against Capcom's code, and ship V1 features from it) **and** into the x64 standalone. Pure functions (math, RNG, hashing, parsers) can be differential-fuzzed in-process against the original exe. Start the standalone single-threaded: the game's locks are already conditional on a global multithread flag.

## 1. Sizing

Script: `python work\py\rewrite_size_core.py [--csv out.csv]` (new; reads `tracker.csv`, `function_map.csv`, `calls.csv`).

How functions are assigned:
- By class name (regex table in the script).
- Unnamed functions by translation-unit neighbourhood: the named functions before and after it agree, within 0x4000 bytes. MSVC lays out each .obj contiguously.
- Then by callers (every named caller in one bucket), 3 passes.
- Of the 5,238: 2,666 by class name, 1,901 by neighbourhood, 651 by callers, 20 shared helpers. Neighbourhood works well inside one .obj but is fuzzy at the borders, so expect ±10–15 % on the totals.

| Bucket | What | Functions | Bytes | of which createProperty (generatable) | Port-pace hours* |
|---|---|---|---|---|---|
| core_rt | MtObject, MtDTI, MtProperty, allocators, MtArray, streams, MtFile, MtThread, perf, RNG | 270 | 29,676 | 4,302 | 10 |
| math_geom | MtGeom* (segment, capsule, AABB/OBB, cylinder, triangle, convex), GJK/EPA/Minkowski, quadtree, FCurve | 415 | 164,678 | 3,291 | 109 |
| main_loop | sMain, sApp, sPlanetMain, window proc, worker pool, sTool/sBenchmark (dev) | 294 | 75,669 | 11,135 | 32 |
| unit | sUnit, sPlanetUnit, cUnit (move lines) | 54 | 7,140 | 2,437 | 2 |
| resource | sResource, sPlanetResource, cResource, rArchive, sArchiveManager, cResMan/cResItem | 322 | 60,979 | 8,428 | 25 |
| area_core | sArea, sPlanetArea, cArea, aAreaEpisodeBase, sAreaHit/Set/Territory/Barrier, rArea*, ScrList, sSectionList, rObjSet | 614 | 121,501 | 16,655 | 60 |
| scene_flow | other `a*` scene classes (aTitle, aMainMenu, aLobby, aBattle*, aEvent, aGameOver, aCampaignResult…) | 480 | 83,733 | 0 | 36 |
| area_chapters | the 212 `aArea_<ep>_<ch>` classes (826 of the 974 functions are ≤ 64 B) | 974 | 86,422 | 331 | 49 |
| input | sPad, sPlanetPad, sMouse, sKeyboard, cKeyCommand, sVibration, sVibMgr, sCursor | 225 | 70,036 | 13,483 | 30 |
| save | sSaveLoadManager, sStorage, sPlanetStorage, rSaveData | 96 | 21,626 | 1,550 | 10 |
| sound | sSound (MT engine), sPlanet2Sound, rSound*, uSound*, uPlanet2Se*, rPlanetReverb/EQ | 955 | 230,223 | 39,219 | 99 |
| config | sGameManager (game state), sPlanetConfig, cInfoConfig | 452 | 121,120 | 37,819 | 45 |
| movie | rMovie*, uMovie (WMV) | 67 | 12,059 | 2,540 | 4 |
| core_util | unnamed helpers in the MT block called from 3+ buckets | 20 | 4,576 | 0 | 2 |
| **Total** | | **5,238** | **1,089,438** | **141,190** | **514** |

\* "Port pace" is a straight function-for-function rebuild: (functions ≤ 512 B) / 30 per hour + (bytes in bigger functions) / 1,250 per hour. It excludes createProperty, getDTI/dtor/MyDTI stubs and dev code. It's an anchor, not the estimate (section 4).

Size bands (functions / bytes, ≤64 B | 65–512 B | 513 B–2 KB | > 2 KB): the totals are 2,497 / 72 K | 2,323 / 395 K | 344 / 326 K | 74 / 296 K. **57 % of the bytes are in ~420 big functions.** The biggest ones in my area:
- `sGameManager::createProperty` 0x007E9800, 33.9 KB (generatable)
- ScrList dispatcher 0x0087E290, 17 KB
- `sPlanet2Sound::createProperty` 0x0082D840, 10.9 KB
- `sPlanet2Sound` update 0x008304C0, 8.6 KB
- sound helper 0x0075E370, 7.5 KB
- dev SysMenu 0x004A8540, 7 KB
- geometry tests 0x007AA8F0 (7.1 KB) and 0x0079E570 (6 KB)
- input helper 0x0085F250, 5.5 KB (not read)
- `sSound::createProperty` 0x00573A70, 5.3 KB

Context:
- **createProperty is 978 KB = 7.8 % of all game code** (all teammates), and all of it can be generated from `work\structure\class_fields.csv` (the emulated property lists: name, type, count, attr per field). That's worth one generator for the whole rewrite.
- Not counted: 277 functions (172 KB) with mixed callers and 310 (84 KB) with no callers at all. Some of those are mine; e.g. `0x007BA970` / `0x007BF870` are MtProperty text dumpers. They are dev-only.
- Not in the tracker at all: library code (Havok, Scaleform, CRT, plus libvorbis/zlib/libjpeg in the "other" library bucket).

## 2. What I looked at

Pure = self-contained logic. Thin = OS/API wrapper. Tangled = reaches into many other systems' globals.

| Address | Function | Finding | Kind |
|---|---|---|---|
| 0x0078F840 | `MtDTI::MtDTI` | 196 B. Links into the parent list and a 256-bucket hash; id = CRC32 & 0x7FFFFFFF or explicit | pure, trivial |
| 0x0045AA80 | `MtPropertyList::add` | Copies a 0x28 descriptor into a pooled node | pure, trivial |
| 0x00792000 | MtProperty getter | Switch on property type, copies a value (matrix = 64 B) | pure |
| 0x007B28E0 / 0x007B2AC0 | `MtHeapAllocator` alloc/free | Size-class free lists (bucket = float exponent of size/16), 0x20-byte headers, optional critical section, optional zero-fill | replace (mimalloc / new) |
| 0x0078ED60 | `MtFile::open` | CreateFileA with mode table, retries with Sleep(16), disk-free check, 2 KB buffer | thin |
| 0x007B41E0 | `MtFileStream` seek | Forwards to the file vtable | thin |
| 0x007BCBC0 | XFS reader | Reads the header, **relocates the class-definition table in place and overwrites each type ID with its `MtDTI*`**, then deserializes by property name/type | pure, 64-bit issue |
| 0x007BE290 / 0x007C2680 | XFS writer / XML reader | The writer converts name pointers to offsets. Both are dev side | drop / reuse xfs8.py |
| 0x007B18B0 | RNG | xorshift128 (t = x ^ x<<15 …). Gameplay randomness, must match for co-op determinism | pure, trivial |
| 0x007B37A0 | save hash | **SHA-1** with its init constants XORed with 0xBEEFF00D | pure |
| 0x007B3CD0 / 0x007B3780 | save cipher | XOR with the **first byte** of the key "shiorasikunai" (= 0x73, the known "XOR 0x73") | pure, trivial |
| 0x0079E570 | geometry test | 6 KB float-only intersection logic, 8 callers | pure, big |
| 0x0045BD50 | `sMain::vfunc_06` frame timer | QPC; frame limiter with Sleep and a spin; delta clamp (`mDeltaTimeBorder`, `mDeltaTimeLimite`); `mGlobalSpeed` multiplier; fixed-step mode | pure |
| 0x00854720 | `sPlanetMain::vfunc_06` the frame | **~80 system calls in a fixed order** through slots +0x18 (update), +0x20, +0x24, +0x28, +0x2C, +0x30 | trivial to rewrite; the order is the spec |
| 0x0084E630 | `sPlanetMain::vfunc_05` | Resets 50 systems, then the flag arrays | trivial |
| 0x0045DEC0 | window proc | DefWindowProc, terminal-services session notify, paint | replace (SDL3) |
| 0x004A8540 | dev SysMenu | 7 KB debug menu drawing | drop |
| 0x0045C990 | worker pool | **11 worker threads** with ideal processors 1–11, event pairs | replace (enkiTS / own pool) |
| 0x00867BD0 | `sPlanetUnit` ctor | `mIsUpdateParallel = true`, plus its own update thread | design point |
| 0x0057DDC0 / 0x007C8AD0 | `MtThread` | CreateThread wrapper (used by sound) | replace |
| 0x004A1520 | `sUnit::vfunc_08` move one line | Unit state machine (1 → init → 2 active; 3 → 4 kill; 4 → delete); calls vfunc +0x14/+0x18 inline, or pushes (unit, fn) into `sMain`'s job list when the line is parallel | pure, small |
| 0x004A10A0 | `sUnit::vfunc_14` | Per-line draw/job dispatch, filtered by flags (`&7 == 2`, `0x4800`, viewport mask) | pure, small |
| 0x004A1900 | add unit to line | Doubly linked list; line index stored in flag bits 3–9 | pure, trivial |
| 0x0049FE10 | `sResource::getResource` | Key = (type, path hash), refcount +0x44. Flags: 0x80 cache only, 1 sync, 2 async, 0x100, 0x200 direct, 4/0x20 forced | moderate |
| 0x0049FFF0 | resource hash lookup | 4096 × 4-way table, key shifted per probe round | replace (hash map) |
| 0x0049F7A0 | path to type | Strips the root, maps extension to class, copies foreign files into `<root>\temp` | moderate |
| 0x0049FC40 / 0x004A0230 / 0x004A0060 | create / sync / async load | Interlocked load counter, loader thread hand-off | moderate |
| 0x004A63B0 | `rArchive` load | 'ARC\0' or 'ARCS' v8; 0x50-byte entries; quality bits 29–31 of the size; an 8-byte reference-entry variant | pure; Python reader exists |
| 0x00545F20 | `rModel` load | MOD 0xC5 parsed into separately allocated arrays; mesh +0x2C rewritten as a pointer | 64-bit: own struct |
| 0x00FD9300 + 0x00FD8BF0 | `rObjSet` load | Whole file kept raw, sub-table pointers computed from counts. Records hold no pointers | 64-bit safe |
| 0x007154E0 | `rMotionList` load | LMT v0x38: **relocates offsets to pointers in place** at 3 levels | 64-bit issue |
| 0x00556BF0 | `rScheduler` load | SDL v0x14: in-place relocation, **plus type ID + path → `getResource` pointer written into the file buffer** | 64-bit issue |
| 0x006802B0 / 0x006978A0 | EFL / SPAC loaders | Header check, copy into own buffers | safe |
| 0x00582BD0 | `rSoundRequest` slot 10 | A *writer* ('SREQ' v0x12). Resource slot 10 is save = editor code, 30 KB across 101 classes | drop |
| 0x006DE9A0 | `rSoundSourceOggVorbis` | Stock libvorbisfile (`ov_open_callbacks`, info, comment, pcm_total) + LoopStart=/LoopEnd= comments | replace with libvorbis (same decoder) |
| 0x0083B7A0 | `requestArea` | Area-table scan, campaign progress into `sGameManager` / `sNetRuleMediator`, DTI find-by-name, switch | tangled, small |
| 0x0083C6D0 | `sPlanetArea` scene switch | 8-deep scene stack (`mpArea[8]`, `mAreaPt`), aReset/aError rules (DTI chain walk by name pointer), episode/area/progress under `sGameManager`'s lock | tangled |
| 0x004A5640 | `cArea::vfunc_05` | Package path `sa\<Area>\…` (or the `L` low-shader variant) → `getResource` | small |
| 0x00887840 | `aAreaEpisodeBase::vfunc_06` | Loads `Tool\ScrList\<area>`; **touches 20+ singletons** (99 `g_sMain` uses, 35 `g_sGameManager`, sound, network, flash, AI, collision, Havok…) | tangled, 4 KB |
| 0x0087E290 | ScrList dispatcher | 17 KB; routes each ScrList mType to its system | tangled, big |
| 0x00888B80 | `aArea_1_01::vfunc_07` | Chapter step script: switch on step; event playback, fades, flags, goto next | mission-like |
| 0x00861F20 | `sPlanetPad::vfunc_06` | Keyboard/mouse → pad merge; reads the tutorial manager, info manager, flash, area stack, render state | tangled |
| 0x00693EA0 / 0x00693320 / 0x0056BFB0 / 0x0056C0B0 | sKeyboard / sMouse / sPad / XInputGetState | Edge detection + key repeat, ClipCursor/ShowCursor, XInput state + vibration | thin, replace (SDL3) |
| 0x00867010 | `sPlanetStorage::vfunc_06` | 3.9 KB save/load UI state machine (message popups) | UI-coupled |
| 0x00867F00 | save build | **10 per-system section writers** into a 0x5000 buffer → SHA-1 → XOR | pure + format |
| 0x008647F0 | storage init | `NativePC\sname.bin` | small |
| 0x00572D60 | `sSound` ctor | **128 voices** (0x4E0 each), 0x800 × 8, 1024 × 0x40, 21 MultiBandEQ, sound thread, two critical sections | MT engine |
| 0x0056D490 / 0x0057FEA0 / 0x005804E0 | XAudio2 init | `CoCreateInstance` of **XAudio2** (CLSID 3eda9b49…, which I read as the 2.6 CLSID; IID_IXAudio2), mastering voice, a COM effect object (CLSID cecec95a…, most likely XAudio2FX AudioReverb, with `rSoundReverb` `rev_win` files as its parameters), 4 submix voices at 48 kHz | replace (FAudio) |
| 0x00573990 | `sSound` update | Frame-time scale, then 4 update passes | MT engine |
| 0x008304C0 | `sPlanet2Sound` update | 8.6 KB; listener from camera, zones | game sound |
| 0x00F4DBD0 | `uSoundSe::vfunc_06` | Sound-emitter unit: per-player mask, play/stop through vtable | small |
| 0x008408C0 | `sPlanetConfig` ctor | Graphics option table (enum names HIGH/ON/HIGHEST) registered in sApp's config list | data |
| 0x00555400 | movie | `WMVCore!WMCreateSyncReader` | replace (ffmpeg / MF) |
| 0x00877BC0 / 0x0056D040 | Game Explorer ratings / WMI hardware probe | | drop |
| 270 loader functions | every `cResource` slot 9 + its direct helpers | Script `scratch\rewrite\atlas\fixscan.py`: 59 classes load through the XFS reader (22 of them ship files); in-place relocation in the 10 formats of §5. Weak single hits in LNV, GWAY and NAV are counting loops (LNV is proven pointer-free by our round trip; GWAY/NAV not checked) | |

## 3. Reuse instead of rewrite

| Need | Original | Replace with | Effect |
|---|---|---|---|
| Window, message pump, cursor clip | Win32 (CreateWindowEx, WTS, ClipCursor) | **SDL3** | ~all of the platform window code |
| Keyboard, mouse, raw mouse | DirectInput 8 | SDL3 (raw relative mouse is what we want anyway) | sKeyboard/sMouse device layer |
| Gamepad + rumble | XInput 1.3 | SDL3 gamepad | sPad device layer |
| Audio device, voices, submixes, reverb | **XAudio2 2.6** + XAudio2FX AudioReverb | **FAudio** (zlib licence; the same API including the reverb parameters, runs on x64) | MT's voice/submix code ports almost line for line; reverb/EQ sound the same |
| Ogg Vorbis (BGM `sngw`, 381 loose + 92 in archives, 1.6 GB) | libvorbisfile (linked in) | libvorbis / vorbisfile (same decoder, bit-exact) or stb_vorbis | |
| zlib (ARC entries) | zlib 1.2.1 (linked in) | zlib-ng or miniz | |
| Allocators | MtHeapAllocator, MtBlockAllocator, MtVirtualAllocator (TLSF-like, CS-locked) | mimalloc / system heap | Only budgeting/stat fields need emulating, and only for the dev overlay |
| Containers, strings, streams | MtArray (grow ×2 + 2), MtString, Mt*Stream | STL (vector, string, span) + one small stream class | |
| Threads, jobs | 11-thread pool, MtThread, events | enkiTS or a small std::thread pool | |
| Math | MT SSE vector/matrix (16-byte vec3) | DirectXMath (MIT, header-only, x64) or glm | Keep 16-byte vec3 layout in hot structs |
| Geometry queries | MtGeom*, GJK/EPA | Own clean code from standard algorithms (Ericson, RTCD); optionally Jolt's GJK/EPA once Jolt is in | Verify by differential fuzzing (§6) |
| Hashing | CRC32 (type IDs), SHA-1 (save) | any; CRC32 is already in `mtlib.py` | |
| Movies | WMVCore (WMV9, 2 files + LP1's) | ffmpeg (libavcodec wmv3, LGPL dynamic) or Media Foundation | |
| Config.ini | GetPrivateProfileString | inih / own | |
| Reflection (createProperty) | 978 KB of hand-unrolled registration code | **Generated** from `class_fields.csv` (+ hand fixes for the 7 incomplete emulation runs) | 141 KB in my area, 978 KB overall |

## 4. Estimate per sub-area

Pace assumptions (`notes\pace-log.md`, `rebuild-loop.md`):
- Measured rebuild pace: ~30 small functions/h, ~1–1.5 KB/h of big branchy code. I use 1.25 KB/h.
- Format/parser work: hours to a day per format.
- Where a library replaces code, I estimate the glue plus the parts that must behave the same, not the original bytes.
- Hours are focused Claude work. Chris sessions are listed separately.

| Sub-area | Evidence | Low | Likely | High | Chris sessions |
|---|---|---|---|---|---|
| Core runtime + reflection (DTI registry, property system, generator for createProperty, RNG, CRC, SHA-1, streams) | 30 KB of small pure code; the generator replaces 141 KB here and 978 KB overall | 10 | 18 | 30 | – |
| Math / geometry library | 165 KB, 87 functions > 512 B, all pure float logic; port pace 109 h; clean reimplementation + fuzzing | 25 | 45 | 80 | – |
| Main loop, app, window, timing, thread pool | Frame order is a ~80-line list; frame timer pure; window/threads → SDL3/enkiTS; dev menus dropped | 15 | 25 | 45 | – |
| Unit / move-line system | 7 KB; clean state machine; the flag bits are the contract gameplay code reads | 4 | 6 | 12 | – |
| Resource system, archives, file IO, loader threads | 61 KB; refcounted cache, flags, async thread, ARC/ARCS, path roots; zlib lib | 15 | 25 | 45 | – |
| Area core (scene stack, area table, ScrList interpreter, AreaHit/Set/Territory/Barrier systems, section list) | 122 KB; the integration hub; 17 KB dispatcher + 4 KB loader touching 20+ systems | 40 | 70 | 110 | shared playthroughs |
| Scene-flow classes (`a*`) | 84 KB; many menu scenes are replaced by our own UI; keep game/event/result/game-over flow | 15 | 30 | 50 | – |
| Per-chapter area classes (212) | 86 KB, mostly tiny overrides + step scripts like `aArea_1_01::vfunc_07`; **overlaps mission logic** | 25 | 40 | 60 | every chapter played once |
| Input (devices → SDL3; pad merge, key config `cKeyCommand`, vibration, cursor) | 70 KB (13 KB generatable); merge logic tangled with game state; we own input in V1 anyway | 12 | 22 | 35 | 1 (feel) |
| Save / load (format, 10 section writers, storage state machine) | 22 KB; format known (header 0x20, SHA-1, XOR 0x73, 0x5000 body); sections not yet decoded | 6 | 12 | 20 | 1 (old save loads) |
| Sound engine (MT voices/requests/packages/sequences/curves/EQ/reverb/streams + LP2 `sPlanet2Sound` + sound units) on FAudio | 230 KB (39 KB generatable); port pace 99 h; FAudio removes the backend risk | 45 | 70 | 110 | 1–2 (ear test) |
| Game state + config (`sGameManager`, `sPlanetConfig`, `cInfoConfig`, Config.ini) | 121 KB (38 KB generatable); `sGameManager` has 3,907 fields, 315 KB of state; **overlaps gameplay** | 20 | 35 | 60 | – |
| Movies (WMV via ffmpeg/MF into a texture) | 12 KB + library | 4 | 8 | 15 | – |
| C++ format readers for my area, 64-bit clean | ARC/ARCS, generic XFS (59 types), save, cfg/gpr, and 7 binary sound formats with no reader yet (SPAC, SREQ, DNRS, SEG, SCST, SDST, STRQ); ports of our Python readers | 20 | 35 | 60 | – |
| Differential test harness (same C++ in the x86 DLL vs Capcom's functions) | extends the existing shadow mode | 10 | 15 | 25 | – |
| Integration and debugging buffer (~15 %) | threading, ordering, boot of the first chapter | 40 | 70 | 120 | – |
| **Total** | | **306** | **526** | **877** | **3–4 + shared playthroughs** |
| Total without the three overlap items (scene flow, chapters, game state) | | 246 | 421 | 707 | |

Calendar:
- Critical path: core runtime → resources/archives → unit + main loop → area core → integration. That's ~200 h likely and has to be done in order.
- Sound, input, math, save, movies and the format readers (~250 h) are independent and can go to parallel teammates.
- With 3 parallel workers, my area is about **200–250 h of wall-clock work**. The standalone still can't boot a chapter until the other teammates' renderer and gameplay pieces exist.

## 5. 64-bit findings

Most of the 64-bit work is already done once you write explicit parsers; the problems below come from formats that were loaded whole and used in place.

| Item | What the 32-bit code does | What a 64-bit engine must do |
|---|---|---|
| **In-place relocated formats**: LMT (`lmt`, 3,573 files, 453 MB), MOT, SDL (`sdl`, 1,926 files), CFG, SPKG (shader packages: renderer), LCM (camera lists), FCA, FCP (facial), GMD (messages), SCS | Loads the whole file, then overwrites 32-bit offset fields with absolute pointers (`*p = *p + base`). SDL also writes resource pointers over type-ID/path slots | Parse into own structs, or keep offsets and resolve on access (`base + off`). LMT is the big one (animation data, performance-sensitive): owned by whoever does animation, but the reader is format work, hours to a day |
| XFS class table (22 shipping types: fsm, ahl, asl, rsl, ips, hlc, hcl, mse, ssq, smx, pai, …; all mission/area/param data) | Relocated in place; type ID overwritten with `MtDTI*` in a 4-byte slot | Our reader builds its own tables (`tools\xfs\xfs8.py` already does). The object stream has no pointers (nested objects, class indices, strings) |
| MOD | Mesh record +0x2C (and +0x34/+0x38/+0x3C) are runtime pointer slots, garbage in files | Own mesh struct; never memcpy records |
| SBC | Part record has a "tool pointer" u32 (garbage) | Ignore the field in the parser |
| Havok packfiles (`hkx`, 334 files; `hkm`) | Havok 6.6 binary packfiles with 4-byte pointer layout, loaded by Havok | Irrelevant with Jolt: we parse the mesh ourselves (`lp1_hkx.py`); port the parser to C++ |
| OSF, EFL, TEX, ARC, SBC, LNV, WAY, SPAC… | Header + counts + fixed records or offsets | 64-bit safe with explicit parsing |
| Save file | Per-system writers pack fields into 0x5000 bytes | Safe if each section is written field by field. **Not yet checked**: whether any writer memcpys a struct that contains pointers |
| MtProperty offsets (`class_fields.csv`) | Absolute addresses at runtime; offsets are 32-bit layouts (pointers 4 bytes) | Use them for **names and types only**; 64-bit structs get their own layout. Nothing on disk depends on offsets (XFS matches fields by name and type) |
| Type IDs, path hashes, resource keys | 31-bit CRC, 64-bit resource key | Fine |
| Code idioms | Pointer ↔ int casts throughout (decompiler noise and real `int` arithmetic on addresses); flags packed beside pointers in u32 fields (unit line in bits 3–9 of the flags word, not of a pointer) | A clean rewrite avoids them. Nothing found that packs bits into pointers |
| The hybrid | Capcom's exe is 32-bit, so our DLL is x86 | 64-bit is only possible in the full standalone. That's why the core should be one portable code base built for both |

## 6. Method recommendations

- **One code base, two targets.** The engine core compiles into the x86 DLL (swap in per system, shadow-verify, ship V1 features) and into the x64 standalone. Owned systems then move straight across.
- **Differential fuzzing for pure code.** Math/geometry, RNG, CRC/SHA-1 and parsers: the x86 DLL calls Capcom's function and ours on the same random inputs, thousands per second. That covers the 165 KB geometry library without play sessions.
- **Generate reflection.** One generator over `class_fields.csv` gives the DTI registry, property tables and XFS deserialization for every class. 7.8 % of all game code becomes data.
- **Start single-threaded.** Every `cSystem` lock is taken only when the system's own flag (+0x1C) or the global multithread flag (`DAT_018DE3A5`) is set. Unit lines have a per-line parallel bit, `sPlanetUnit::mIsUpdateParallel` exists, and `sUnit::vfunc_14` has an inline path. So the original code knows a serial mode. Add parallel unit updates back once behaviour matches.
- **Drop dev code early:** sTool / sBenchmark / SysMenu, resource slot-10 writers, XFS writer, property dumpers, Game Explorer, WMI probe. Our ImGui overlay replaces the dev menus.

## 7. Risks and unknowns

1. **Area code is the hub.** Scene switching and ScrList loading reach into 20+ systems. The standalone can't boot a chapter until most of the other teammates' systems exist. Mitigation: build area/unit/resource inside the hybrid first, where Capcom's other systems are still there.
2. **Threading.** Unit lines run as jobs on 11 workers, plus dedicated unit, render, resource and sound threads. Changing the scheduling can surface latent races or ordering differences. Mitigation: serial first (above).
3. **Hidden contracts.** ScrList mType numbers (at least up to 39 in use), unit flag bits (state, 0x400 move, 0x4800 draw, viewport mask), resource flags (0x80/1/2/0x100/0x200), and the system update order. Misreading one gives subtle bugs, not crashes.
4. **Sound behaviour.** FAudio removes the backend risk. The MT request/sequence/curve logic still has to match by ear. 7 binary sound formats have no reader yet. LP1's sound files are the same MT family (`spc`, `srq`, `srd`, `sds`, `scs` exist in LP1's type list) but the versions are unchecked, and no LP1 sound converter exists.
5. **Save compatibility.** The layouts of the 10 per-system sections are not decoded. Loading existing LP2 saves needs that work (hours).
6. **Boundaries.** Half of my area's functions are unnamed and assigned by neighbourhood or callers (±10–15 % on totals). Scene flow, chapters and `sGameManager` overlap other teammates; the total is shown with and without them.
7. **Not checked:** the ADPCM variant in `rSoundSourceADPCM`; whether WMV movies exist for LP1 or only LP2 (LP2 ships 2 loose `.wmv`, 105 MB); the 'ARCS' archive variant (flash cut-ins); what `0x0087E290` does per mType (only the entry was read).
8. **Licences:** FAudio, SDL3, zlib, enkiTS (zlib), mimalloc (MIT), libvorbis (BSD), DirectXMath (MIT), ffmpeg (LGPL, dynamic). All fine for a private project.

## 8. Files

- `work\py\rewrite_size_core.py`: bucket sizing (new, our own code).
- `work\scratch\rewrite\atlas\`: command files and Ghidra output `out1..3.txt` (decompiled, git-ignored), plus:
  - `core_buckets.csv`: every game function's bucket
  - `fixscan.py`: in-place relocation scan
  - `inventory.py` / `inventory.txt`: resource types in the test install: 2,951 archives, 75 types, counts and MB
  - `magic.py` / `magic.txt`: file magic and version per type
