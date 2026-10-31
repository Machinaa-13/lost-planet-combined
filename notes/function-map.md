# Function map of LP2 (`LP2DX11.exe.unpacked.exe`)

Date: 2026-10-30. Job: WC function-map prompt (steps 0–5). All scripts and data are in `work\` (git, 6 commits).
Main output: `work\function-map\function_map.csv`, one row per function: address, size, name, class, caller and callee counts, strings, bucket + evidence, subsystem + evidence.

## Before anything else: Ghidra had missed a third of the functions

The original analysis had disassembled 94% of `.text` but only made 40,641 functions. Code that is reached **only through vtables** (all of MT's virtual functions, every class's DTI and `newInstance`, most ctors) was never turned into functions, or wasn't disassembled at all.
`Discover.java` seeded from MT's type descriptors and from every vtable-like pointer table, then let Ghidra analyze the new code.

| | Before | After |
|---|---|---|
| Functions | 40,641 | **60,846** (+20,205) |
| Bytes inside function bodies | 13.9 MB | 15.2 MB of 16.1 MB `.text` |

Backup of the project before any write: `D:\Lost Planet Combined\ghidra-backups\LP2-before-function-map-2026-10-30`.

## Counts per bucket

| Bucket | Functions | Code bytes | Main evidence |
|---|---|---|---|
| Game (Capcom + MT Framework) | 41,001 | 12.3 MB | 22,356 are proven MT class code (DTI / vtables); the rest have no library evidence |
| Static initializers | 7,808 | 0.21 MB | compiler-generated init stubs at `0x12FC000`+, for every library (own bucket since the job-02 review) |
| Havok | 7,804 | 1.79 MB | RTTI vtables (1,865 hits), `hk` strings, address range `0x1040000`–`0x1130000` and `0x1240000`–`0x12F0000` |
| Scaleform GFx | 3,041 | 0.61 MB | demangled `G*` namespaces, GFx strings, range `0x1140000`–`0x1200000` |
| MSVC runtime | 860 | 0.16 MB | Function ID (522), demangled CRT names, range `0x1200000`–`0x1260000` |
| DirectX / other middleware | 332 | 0.08 MB | import thunks (D3D11, DXGI, XInput, XLive, Winsock, AVI), a little zlib / libjpeg / vorbis / CRI |

How sure: library assignments are direct evidence (3,623), callers (1,448), or address region / neighbourhood (6,966). The **region fill is the weakest part**. Library code is linked in contiguous blocks, so it's mostly right, but the borders are fuzzy by a few functions.
The 7,808 static initializer stubs (`0x12FC000`+) belong to every library, so they now have their own bucket, `static_init`.

## Functions with a real name

**22,980 of 60,846** have a non-default name:
- ~22,300 from this job (MT class names, all in the game bucket), each with an `LPC MT DTI` bookmark in Ghidra recording confidence and evidence
- 784 from Ghidra's analysis (Function ID, demangler), plus 4 imports

Of the 41,001 game functions, 22,260 are named and 18,741 are still `FUN_…`.
Our names are structural: `sCamera::vfunc_08`, `sCamera::sCamera` (ctor), `uIdMainMenu::MyDTI::newInstance`. They say which class and slot a function belongs to, not what it does.

## Counts per subsystem (game functions)

| Subsystem | Functions | of which by class name / string / callers |
|---|---|---|
| Enemy | 5,125 | 3,194 / 0 / 1,931 |
| AI | 3,070 | 2,457 / 85 / 528 |
| Weapons | 2,895 | 2,251 / 17 / 627 |
| UI/Flash | 2,847 | 1,042 / 439 / 1,366 |
| Rendering | 2,112 | 1,272 / 54 / 786 |
| Area loading | 1,842 | 1,431 / 28 / 383 |
| Network | 1,740 | 897 / 323 / 520 |
| Sound | 746 | 374 / 73 / 299 |
| Player | 648 | 452 / 0 / 196 |
| Mission logic (FSM) | 619 | 489 / 24 / 106 |
| Camera | 264 | 144 / 22 / 98 |
| Input | 168 | 100 / 15 / 53 |
| Save | 67 | 24 / 4 / 39 |
| **Tagged total** | **22,041** of 41,001 (per-row counts above are from the first run, before static_init was split out; ~100 fewer now) | 2,529 of 3,545 classes tagged |

Biggest untagged families: Vital Suits (`uVitalSuit`, `uVs00`…`uVsF0`, ~2,000 functions), `uCharacterBase` / `uFighter` / `uCharacter` (shared character code), `uOm*` (map objects: trains, ships, doors), MT core (`Mt*`, `sMain`, `sUnit`).
These are used by players and enemies alike, so they don't fit one tag. A "Characters & Vital Suits" tag would be the obvious addition if WC wants one.

Rules are regexes on class names (`work\py\subsystems.py`), so they're easy to adjust. Known judgement calls:
- `cThinkNetPuppet*` (remote copies of other players' units) count as Network.
- `cFSM*` (FSM order parameters) count as Mission logic, although many drive characters.
- `uHm<nn>` (numbered humans) count as Enemy.

## Key subsystems

Addresses are virtual addresses in the unpacked exe. "DTI" is the class's static type object, "vtable" its class vtable, "size" its object size.
Every class's slot 3 is its **property registration** (`createProperty`). It lists every reflected field by name, so it's the fastest way to learn a class's layout.

### Camera: confidence high for classes, medium for function meanings

| Class | Size | DTI | vtable | ctor | Role |
|---|---|---|---|---|---|
| `sCamera` (← cSystem) | 0xD50 | 0x018E1710 | 0x016E3F84 | 0x0054CD00 | Camera manager. Holds **8 viewports** (`sCamera::Viewport`, 0x1A0 each, from offset 0x30). `vfunc_05` 0x0054CF50 resets the viewports; `vfunc_08` 0x0054CE90 runs per-viewport setup each frame |
| `uCtrlCamera` (← uControl) | 0x19D0 | 0x01855B5C | 0x0138E6B8 | 0x008F7E30 | **The gameplay third-person camera.** Properties (`vfunc_03` 0x008EE9E0) include `CheckDist`, `PosDist`, `TgtDist`, `SightMargin`, `CenterOfsX/Y`, `mDefaultFov` |
| `uCtrlCamera::` `ViewControl`, `SightControl`, `PosAdjust`, `CenterAdjust`, `QuakeControl`, `ZoomControl`, `ChangePos`, `MotionCameraControl` | | | | | Parts of uCtrlCamera: aim speed and acceleration (`SightControl`), distance and side offset (`PosAdjust`: `mLenMax`, `mSideLenMax`…), centering (`CenterAdjust`), shake (`Quake*`) |
| `uCamera` → `uPlanetCamera` → `uCustomCamera`; `uFreeCamera`, `uMotionCamera`, `uEventMotionCamera` | | | | | Camera objects: in-game, customize screen, free/debug, cutscene |
| `rCameraList` / `rCameraListXml` | | | | | Camera parameter resource files |

For our camera options (distance, height, shoulder swap, shake, FOV), the fields are in `uCtrlCamera::PosAdjust`, `CenterAdjust` and `QuakeControl`, and FOV is `mDefaultFov` in `uCtrlCamera`.

### Input: confidence high

| Class | Size | DTI | vtable | ctor | Role |
|---|---|---|---|---|---|
| `sPad` (← cSystem) | 0x5D8 | 0x018E1930 | 0x016E54A4 | 0x0056B910 | Base pad manager. XInput; button map `LEFT…RSTICK_HORZ`; `sPad::Pad` (0x2C0) per pad, `sPad::Map` button mapping |
| `sPlanetPad` (← sPad) | 0x1268 | 0x01852BD4 | 0x0137A288 | 0x00861AB0 | **LP2's input merger**: `mIsNowKeyBoardInput`, `mIsNowMouseInput`, `mIsMouse2StickNative`, `mNetPadId` (`vfunc_03` 0x00861160). This is where keyboard and mouse get turned into pad input |
| `sMouse` / `sPlanetMouse` | 0xA8 | 0x018E22FC | 0x016E9758 | 0x00692DE0 | DirectInput mouse (`MouseBaseSpeed`) |
| `sKeyboard` / `sPlanetKeyboard` | 0xA40 | 0x018E231C | 0x016E97A0 | 0x00693700 | DirectInput keyboard, key repeat, Windows-key hook |
| `cKeyCommand`, `cKeyCommand::CmdWork` | | 0x018C5EA4 | 0x016449DC | 0x00F7DBF0 | Key-command bindings (rebinding) |
| `uIdKeyboardConfig` | | 0x018C54E8 | 0x016370D0 | 0x00F05580 | Key config screen (Flash) |

Menus talk to the mouse through Flash calls (`IGame.setEnableMouse`, `IGame.mouseSelectMc`), e.g. 0x00F2C220 and 0x00F4B010.

### UI / Flash: confidence high

- Base chain: `cUnit` → `uFlash` (vtable 0x016F59C0) → **`uPlanetFlash`** (size 0x190, vtable 0x0163F6C0, ctor 0x00F4BD80, called by 92 screens) → each screen `uId*`.
- 66 screens derive from uPlanetFlash: `uIdMainMenu` (vtable 0x01637780, ctor 0x00F0F670), `uIdCampaignLobby`, `uIdOption` (0x01639A50), `uIdPdaGFx`, `uIdCockpitGFx` (the HUD), `uIdNowLoading01`, `uIdMissionComplete`, `uIdChapterResult`, plus the battle and lobby screens.
- `sFlash` (← cSystem, vtable 0x016F584C, ctor 0x0077A950) is the Flash system. `sPlanetFlash` is LP2's version. `uFlash::vfunc_03` 0x0077BC40 shows the per-movie parameters (`mpFlashDef`, `mWidth`, `mHeight`, `TextureRendering`).
- 0x00EFA8E0 (49 callers) is the shared message, yes/no and select popup helper (`_root.setMessageWindow`…). 0x0084A430 loads the message tables (`MsgAlert`, `MsgCampaign`, …).
- Scaleform itself (3,041 functions) sits underneath at `0x1140000`–`0x1200000`.

### Network: confidence high for structure, medium for the GFWL layer

Two layers:
1. **GFWL / Xbox Live wrapper**, plain C++ classes without DTI, at `0x401000`–`0x460000`. Their names are only in log strings: `NetworkXboxSession` (0x0041E2D0, 0x00421C50, 0x0041F270), `NetworkSessionManagerLive` (0x00407F00), `NetworkRankingLive`, `NetworkXboxMediator` (0x00404150), `NetworkSessionStable`, `NetworkConnectionMcs`.
   MT-side owner: **`sNetworkLibraryXbox`** (← cSystem, size 0x188, vtable 0x016D6460, 41 virtual slots), next to the generic `sNetwork` (vtable 0x016C1A10).
2. **Game network**: `sGameNetwork` (size 0x28ED0, vtable 0x0136DE68, ctor 0x00804BB0) → **`sPlanetNetwork`** (size 0x1136E0, vtable 0x01379F30, ctor 0x00857340).
   - Replication: `cNetCtrl` → `cNetAct`, `cNetActVs`, `cNetWep`.
   - Remote units: `cThinkNetPuppet{HM,AK,VS}` (~280 classes, one per unit type).
   - Rules: `sNetRuleMediator` (game rules, bots, start weapons; `vfunc_03` 0x00822070, 24 KB).
   - Connection: `cNetConnect` (vtable 0x0164DEE4).
   - Lobby and match flow: `aBattle*`, `aCampaignLobby`, `aCampaignLobbySplit`.
- `FUN_0092A3C0` has 283 callers and is network-tagged; worth a look.

For Steamworks, `sNetworkLibraryXbox` plus the `Network*Live` classes is the layer to replace. `sPlanetNetwork` and everything above it can probably stay.

### Area loading: confidence medium-high

- `sArea` (← cSystem, 0x384C, vtable 0x016E11BC, ctor 0x004A1BF0) → **`sPlanetArea`** (0x38C0, vtable 0x013716F8, ctor 0x0083D9A0): area / scene manager.
- `cArea` (vtable 0x016E162C) is the base of 51 scene classes (`aTitle`, `aPowerOn`, `aMenu`, `aGame`, `aCampaign`, `aEvent`, `aGameOver`…) and of `aAreaEpisodeBase`. That one has **212 per-chapter classes**: `aArea_1_01`…`aArea_6_20`, `aArea_TUTOREAL_*`, `aArea_ONLINE_*`, `aArea_BLOODY_*`, `aArea_EN_*`, `aArea_ST_*`.
- **0x0083B7A0** (201 callers): "go to area (episode, chapter)". It scans a 16-byte-per-entry table at **0x017465F8** for the pair, finds the area class by name through **0x0078F910** (MtDTI find-by-name), and switches to it through vtable +0x24. Fallback is `aArea_1_01`. This is the hook for adding LP1 missions as new areas.
- `cArea::vfunc_05` 0x004A5640 builds the area's package path (`sa\<AreaName>\…`, with an `L` variant) and requests it from the resource manager.
- `sResource` / `sPlanetResource` (vtable 0x016E0DF8, ctor 0x0049DC00): resource and archive loading, `rArchive` (vtable 0x016E1708). Its properties show `mRootDirectory`, `mForceHDDCache`, `BuildArchive`.
- `sAreaHit`, `sAreaSet`, `sAreaTerritory` (ctors 0x007D77B0, 0x007D8380, 0x007D9210) consume the per-chapter AreaHit and AreaSet files. Their layout readers `rAreaHitLayout::LayoutInfo::vfunc_03` (0x00FC3510) and `rAreaSetLayout::LayoutInfo::vfunc_03` (0x00FC49B0) list the same field names our XFS converter sees (`SHAPE`, `CHECK TRIGGER`, `CHECK FLAG1 KIND`…).
- `rObjSet` / `rObjSetXml` (ctor 0x00FDBA60): enemy/object placement (the OSF files).

## Surprises

1. **Missing functions**: 20k functions were invisible before this job (above). Any earlier count based on 40,641 was low.
2. **MT's reflection is complete and in the exe.** 3,545 classes with name, parent, size and ID, plus a property list per class with field names. For the rebuild we can recover most struct layouts mechanically, not by hand.
3. **Class IDs**: 1,851 classes carry an explicit structured type ID instead of a name hash (e.g. `uCtrlCamera = 0x10100000`, `uAk01EventModel = 0x07030100`). Files probably reference classes by these IDs.
4. **The LP2 scene layer is one class per chapter** (`aArea_<ep>_<ch>`), chosen from a table. Adding LP1 campaigns may mean adding table entries and area classes rather than patching a level loader.
5. **The GFWL code is separable**: a self-contained block at the start of `.text`, owned by one MT system (`sNetworkLibraryXbox`).
6. `sPlanetPad` already merges keyboard and mouse into pad input, so mouse support in menus partly exists (Flash `IGame.setEnableMouse`).

## Caveats

- Vtable lengths are approximate (see `notes\mt-dti.md`). A few vtables overrun into an unreferenced neighbour. (Job 02 correction: `cArea` really has 11 slots; slot 9 is a second DTI-returning virtual, not a second vtable.)
- 25 classes had their vtable picked by "most code references" (medium confidence). 18 classes have no vtable. (Job 02: the `aEpisodeBase`/`aGame` conflict is fixed. getDTI must be at slot 4, which corrected 16 vtables; see `notes\structure.md`.)
- 906 vtable entries point inside an existing function after a non-terminal instruction, so they were left alone. Some could be functions Ghidra merged.
- Subsystem tags come from names, not behaviour. Mistakes are possible at the edges (see judgement calls above).

## What was ambiguous and how I read it

- Python and Git weren't installed. I installed Python 3.12.10 and Git 2.56 with winget (approved in chat).
- The project folder is spelled `ghirdra-projects` on disk (CLAUDE.md says `ghidra-projects`). I left it as is; the scripts use the real name.
- "Create `work\` as a git repo": done. Notes stay in `notes\` for WC, with copies in `work\notes\` so they're versioned. `CLAUDE.md` was copied to the project root and into `work\notes\`.
- Step 1 export ran on the improved project (after discovery) rather than the original 40,641 functions.
- `vfunc_NN` uses the slot index in decimal. Slot 0 is `dtor`, slot 4 `getDTI`. Slot 3 is left as `vfunc_03` although it's clearly `createProperty`; renaming it is a one-line change.
- Large regenerable dumps (`calls.csv`, `vtables_raw.csv`, `dti_vtables.csv`) are gitignored. `dti_vfuncs.csv` (only new and overridden slots) is committed instead.

## What next

1. **Rename slot 3 to `createProperty`** and export each class's property list (field name, type, offset) by decompiling or emulating `vfunc_03`. That gives struct layouts for all 3,545 classes.
2. **Map the singletons**: each `s*` system stores its instance in a global (e.g. `0x018D0CCC` resource manager, `0x018520C0` and `0x01852850` used by area code). Naming those globals makes the decompiled code readable.
3. **Name the MtDTI API**: `0x0078F840` ctor, `0x0078F910` find-by-name, `0x00791410` CRC32, allocator `[0x0184FBD8]`, `_purecall` `0x01224E1D`. Add these to the names list.
4. Decode the 0x017465F8 area table (episode, chapter → area class) and the structured class IDs.
5. Start the swap-in decompile with Camera (`uCtrlCamera` and its parts) and Input (`sPlanetPad`), as CLAUDE.md suggests. Both are small and well bounded.
6. Run the same pipeline on LP1 (`LostPlanetDX10.exe`). MT DTI should look nearly the same in MT1, so most scripts carry over (DTI ctor address and slot layout need checking).

## Files

| File | What |
|---|---|
| `work\function-map\function_map.csv` | **Main output**: every function with bucket, evidence, subsystem |
| `functions.csv`, `functions_classified.csv` | Step 1 export; step 2 classification |
| `dti.csv`, `dti_classes.csv`, `dti_vfuncs.csv` | MT classes: descriptor, hierarchy and sizes, introduced and overridden vtable slots |
| `names_to_apply.csv` | Every name and label applied to Ghidra, with confidence and evidence |
| `subsystem_classes.csv` | Class → subsystem |
| `discover-report.txt`, `split-report.txt`, `progress.json` | Discovery stats, job progress |
| `work\ghidra-scripts\*.java`, `work\py\*.py` | The pipeline. `python py\run_function_map.py` runs pending steps; `--only X`, `--redo X`; a `work\STOP` file stops it between steps |
