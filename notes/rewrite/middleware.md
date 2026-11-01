# Full rewrite sizing: middleware, UI and networking (Weave)

Date: 2026-11-01. Teammate: Weave (one of four rewrite-sizing teammates). Read-only: game files in `game\LP2` and `source-files\` were only read, the game was not started, and Ghidra was the private copy `ghidra-copies\weave` in read-only mode. Scripts, command files and decompiles are in `work\scratch\rewrite\weave\` (git-ignored).

## Summary

1. **Physics (Havok → Jolt):** the survey holds up against the code (134 glue functions / 52 KB, 77 entry points, 526 call sites). A standalone engine needs very little Havok data: only the 141 `rHkCollision` static-mesh packfiles, which we already parse. Ragdolls, VS wrecks and breakables are 14 Capcom XFS rigs, not Havok files. **40 / 50 / 65 h + 3–5 play sessions.**
2. **UI (Scaleform):** LP2 has **278 .gfx files = 167 distinct screens** after merging the language copies. 57 of those are radar-map images and ~10 are 360/PS3 variants, which leaves **~95 real screens** and 4.0 MB of unique ActionScript 2 bytecode. Replace them with our own UI. The V1 menus are already planned that way, so the standalone extra is the HUD, the VS HUD, radar/PDA, briefing, loading, results, cut-ins and subtitles. **110 / 150 / 200 h** (Versus/online screens excluded: +40–80 h if wanted).
3. **Networking:** the GFWL session layer (1,633 functions / 360 KB) is replaced by a native session layer on our existing `IPlatform` (Steam/Local). The game-side sync has to be rewritten: `sPlanetNetwork`, the `cNetAct`/`cNetWep`/`cNetItem`/`cNetRule` replication block, `cNetGameManager` and 288 `cThinkNetPuppet*` classes, ~1,150 functions / ~185 KB in all. **75 / 115 / 170 h + 4–8 multi-PC sessions.**
4. **Audio:** it isn't middleware. It is **XAudio2 2.6** (COM) under Capcom's own MT sound engine: MS-ADPCM inside `SPAC` packages, plain Ogg Vorbis `.sngw`, linked libvorbis. No CRI, XACT or DirectSound in LP2. The output backend and decoders take 12–22 h (miniaudio). The MT sound engine (714 functions / 181 KB) is Capcom code: 60–140 h, unless a game-code teammate owns it. **Video:** 6 WMV files in total (WMV3 + WMA Pro), on Media Foundation, 6–12 h. Cutscenes are in-engine, not video.
5. **Other third-party code is trivial:** zlib 1.2.1, libvorbis, MSVC 2008 CRT, no libjpeg (not linked). **Total for my area: 306 / 433 / 614 h + 10–19 sessions with Chris/friends** (246 / 343 / 474 h if the MT sound engine is counted under game code instead).

**Pace assumption, used throughout:** code that must behave like Capcom's is estimated at the measured rebuild pace from `pace-log.md` / `rebuild-loop.md`: ~1–1.5 KB/h for branchy functions (≥400 bytes) and ~30/h for small ones. Format and converter work is estimated in hours, per the pace rule. Design-led work (our own UI screens) is estimated per screen. In this project, format and analysis work has come in 5–10× under estimate; code-pace work hasn't been tested at scale yet.

---

## 1. Physics: Havok → Jolt

### Checked against the code

| Survey claim (`rewrite-track.md` §2) | Check | Result |
|---|---|---|
| 134 glue / 52 KB, 77 entry points, ~520 sites | `havok_glue.csv` / `havok_entry.csv` / `havok_calls.csv` recount | 134 / 52,295 B, 77, 526 user + 232 direct + 7 vtable sites. **Holds** |
| `sHavok` lock + cm↔m in every wrapper | decomp `0x00808A90` (motion type), `0x00808E50` (ray cast), `0x00805FA0` (contact buffer), `0x0080AFC0` (constraint) | All take the critical section and set `+0x6911`. Ray cast scales by `DAT_0136B6FC` (0.01) and uses filter `0x0FFFFF00` + `hkpClosestRayHitCollector`. Contact buffer: 127 pairs × 0x90 at `+0x1070`, count at `+0x5870`. **Holds** |
| Body cinfo `0x0080A640` | decomp | Builds the quaternion from a 3×3 matrix and copies mass, friction and restitution from the Capcom descriptor (+0x30..+0x48). Flags +0x30 & 3 → motion type 2/3 (dynamic), 4 (keyframed), 5 (fixed). Ends in `addEntity`. Straight Jolt `BodyCreationSettings` |
| Area world from packfile `0x00809E00` | decomp | `hkBinaryPackfileReader` from memory → versioning → `hkRootLevelContainer` → first rigid body, filter info set to `0x0FFFFF00`, added to the world. **Only static mesh data comes from Havok files** |
| Game objects hold raw `hkpRigidBody*` (risk 1: inline field reads) | `FindOffset` on `0xB50` (uShell body) / `0x23F8` (VS body), decomp `uShell01::vfunc_35` `0x00DF52C0` and `vfunc_70` `0x00DF91E0` | In every uShell use sampled, the pointer goes straight into glue calls (`0x008083D0`, `0x00808670`). No inline reads seen. The offsets are reused by unrelated classes, so the scan can't prove there are none. **No counter-evidence** |

### What a standalone engine needs beyond the glue

| Need | Data found (`work\scratch\rewrite\weave\lp2_arc_types.txt`) | What to do |
|---|---|---|
| Static collision from Havok files | `rHkCollision`: **334 entries / 141 distinct files** (area `hava*` + object `*_havok` / `*atari`), all binary packfiles (`57E0E057 10C0C010`; one entry is a PNG). The graph is always MOPP + `hkpSimpleMeshShape` | **Convert at load (or once at install) from the player's own files** into a Jolt `MeshShape` (MOPP ignored). `work\lp1-port\lp1_hkx.py` (`triangles_of`) already reads them; port it to C++ and add a cache. 3–5 h |
| Havok materials | `rHkMaterial`: 12 entries, `havokdata\hava1xx`, a **Capcom** table, not Havok | Small reader, 1–2 h |
| Ragdolls / VS wrecks / breakables | `rHavokConstraintLayout`: **14 distinct rigs**: `hm20`, `hm20_female`, `vs00`/`01`/`03`/`04`/`05`/`06`, `om4007`, `om4012_0..3`, `om4019`. All are **XFS** (Capcom's format; our converter reads it) | Jolt `Ragdoll` / constraints built from the XFS parameters. Ragdoll → `SwingTwistConstraint`, limited hinge → `HingeConstraint`, ball-socket → `PointConstraint`, generic → `SixDOFConstraint`. The 153 VS classes share the 6 wreck rigs |
| Props / debris collision linked to model joints | `rHavokLinkCollisionLayout`: **3,396 entries / 1,129 distinct**, XFS | Keyframed/dynamic Jolt bodies per joint; parameters as they are |
| Vehicles | `rHavokVehicleData`: 1 file (`om8600`, plain XML), dev unit only | Nothing (unused, per the survey) |
| Movers that crush/push | `rDynamicSbc` (3) is SBC, not Havok | Collision teammate (SBC) |
| Physics sounds/effects | `rSoundPhysicalSe` reads contacts | Contact events go out through one buffered queue (the current 127-pair buffer), read by sound/effects code |
| No Havok shipped at all | Visual debugger and job thread pool are in the exe | Drop the debugger; Jolt's `JobSystemThreadPool` |

### Choice and estimate

**Replace with Jolt (MIT), natively 64-bit.** The standalone version is a little simpler than the in-exe swap: it has no ABI matching and no mirrored `hkpRigidBody` field offsets. In exchange it needs a clean physics API for the rewritten game code, plus the data readers above.

| Part | h (low–high) |
|---|---|
| Foundation: Jolt in the engine, layers ↔ `hkpGroupFilter` info, cm↔m at the API edge, world step | 4–8 |
| Physics API for game code (handles; the ~40 operations the glue offers) | 4–6 |
| Body factory: sphere/box/capsule/cylinder/hull/compound (`0x0080D260` 3.6 KB, `0x0080A640` 1 KB) | 5–7 |
| Data: `rHkCollision` → MeshShape + cache, `rHkMaterial`, XFS hlc/hcl readers | 6–10 |
| Contacts → buffered events (damage, sound, effects) | 4–6 |
| Ragdoll / constraint rigs (14 rigs; builder `0x0080B1C0` 6.9 KB + 4 constraint builders) | 8–12 |
| Ray casts (27 sites: AI sight, VS beam) | 2–3 |
| Integration buffer | 5–10 |
| **Total** | **40 / 50 / 65 h** + 3–5 play sessions (grenade feel, breakables, deaths, VS wrecks) |

---

## 2. UI: Scaleform GFx

### Screens counted (read in memory from `game\LP2\nativePC` arcs; `gfx_stats.csv`, `gfx_names.txt`)

- **2,988 arcs scanned. 710 `rFlash` entries = 278 distinct .gfx files**: 270 `GFX`, 8 `CFX`; SWF v8 (108) and v9 (170). **All ActionScript 2** (`DoAction` / `DoInitAction`); no `DoABC` (AS3) anywhere.
- **Merging the 11 language copies gives 167 distinct screens.** Of those, 57 are `cockpit\radermap\rader_map_*` (images only, 2 bytes of AS each), 5 are `common` icon/button libraries, and ~10 are 360/PS3 variants. That leaves **~95 real screens**.
- **ActionScript:** 7.1 MB in total, **4.0 MB unique** (2,237 distinct blocks). Every screen carries its own logic and class copies.
- **Game ↔ Flash interface:** ~550 literal paths and calls in the exe (`_root.*` 198, `mc_main.*` 126, `mc_ChildSwf.*` 40, `IGame.*` 7…), plus paths built at run time. The screens are driven by `SetVariable` / `Invoke` on paths such as `mc_Top.mc_lobby.PL0._x`.

| Folder (distinct screens) | Unique AS (KB) | What | Standalone V1? |
|---|---|---|---|
| `cockpit` (15) + `radermap` (57) | 279 | on-foot HUD, lock-on, damage, radar images | **yes** (HUD) |
| `cockpit_sp` (6) | 83 | VS / special HUDs | **yes** |
| `pda` (4) | 175 | PDA / map | yes |
| `briefing` (10), `loading` (1), `goal` (1), `cutin` (1) | 108 / 24 / 34 / 104 | mission briefing, loading, objectives, dialogue cut-ins | yes |
| `campaign_result` (3), `epclear` (5) | 176 / 22 | chapter/area results, episode clear | yes |
| `etc` (10), `alert` (1), `system` (2), `common` (5) | 309 / 13 / 32 / 0 | popups, GJ, save icon, message system, icons | yes |
| `title` (4), `mainmenu` (11), `campaign` (3), `option` (3) | 105 / 474 / 207 / 234 | front end | **already ours in the V1 plan** |
| `mypage` (9), `playermatch` (3), `online` (3), `rankmatch`/`ranking`/`influencematch` (3), `gachagacha` (1), `training` (3), `shortcut` (1), `benchmark` (2) | ~1,600 together | Versus, online, customize, records, training | no (Versus later; loadout is ours in V1) |

### The C++ side (tracker `UI/Flash` = 2,839 functions / 859 KB), split by owning screen class (callers walked up to 6 levels; `uiown.py`)

| Group | Functions | Bytes |
|---|---|---|
| Versus / online / mypage / training / customize | 1,014 | 338 KB |
| Campaign flow + options (title, main menu, campaign, briefing, loading, results, options) | 558 | 201 KB |
| HUD / in-game (cockpit, PDA, battle messages, alerts, event pad, virtual cursor) | 454 | 160 KB |
| Shared between groups | 173 | 49 KB |
| Flash core bridge (`uFlash`, `uPlanetFlash`, `sFlash`, `sPlanetFlash`, `rFlash*`) | 172 | 33 KB |
| Other (guide, shortcut icons, PC settings, `cGFx*` font cache/pad/render) | ~470 | ~80 KB |

Sampled:
- **`uIdCampaignLobby`:** `vfunc_39` `0x00EBB080`, `vfunc_06` `0x00EBE5B0`, `vfunc_05` `0x00EB9CD0`. `vfunc_39` is pure presentation: it sets NVIDIA 3D-Vision depth on every lobby clip (`mc_Top.mc_lobby.PL0..PL3.rendererFloat`; another hard 4).
- **`uIdCockpitGFx::vfunc_06`** `0x00EE09D0` (2.8 KB) and `vfunc_14` `0x00ED3D00`: read `sGameManager` / `sNetRuleMediator` / `sMain` state and push scale and visibility into Flash.
- **`uPlanetFlash::createProperty`** `0x00F4AB70`, `0x00F4BF40` (57 callers).
- **Message popup helper** `0x00EFA8E0`.
- Most of the C++ is "read game state, set a Flash variable". The rules (scores, GJ triggers, lock-on choice) mostly live in game code (`sGameManager`, `cTarget`), not in the screen classes.

**Text and localisation:**
- `rFlashMessage` = `MES\0` files: **28 tables × 11–12 languages (346 entries)**, loaded by `0x0084A430` (MsgAlert … MsgTraining, MsgEventEP0–6/Pro/Epi for cutscene text).
- The format is trivial (`rFlashMessage::vfunc_09` `0x00780230`: count, then per entry an id + n strings).
- LP1 uses `MSG1` files (`message\mes_usa\msg_eng_0x.msg`).
- Fonts are GFx glyph textures (`flash\common\font_region1–4.grd/.gnd`, `FontConfig.gfc`). Our UI uses its own fonts instead: Noto (OFL) covers JP/RU/CZ/PL/HU/SK.

### Choice

**Our own UI for everything** (decided for the menus already). The HUD and in-game screens get their own designs, read the same game state as the Capcom controllers did, and get their art from the player's files where useful (icons, radar images and portraits are textures in the arcs).

Considered and **not recommended as the main path**:
- **Ruffle (MIT/Apache, good AS2 support)** hosting Capcom's .gfx after a GFX→SWF tag conversion. It would keep Capcom's art and AS logic, read from the player's own files.
- But the 2,839 C++ controller functions would still have to be rewritten, because they are Capcom code.
- It also needs Scaleform AS2 extensions shimmed (`gfxExtensions`, IME, image substitution, `IGame` mouse calls), a Rust renderer embedded in ours, and the HUD stays a 16:9 layer. That is more work, at the mercy of Ruffle's fidelity.
- Keep it as a stopgap option for a low-value screen (credits, benchmark), nothing more.

### Estimate (standalone extra on top of the V1 plan; V1 already builds main menu, lobby, settings, loadout and pause as our UI)

| Part | h (low–high) |
|---|---|
| Foundation on our renderer: text (CJK/Cyrillic), MES + MSG1 loaders, tag parser (button icons, colours), focus/navigation for pad + M/K, safe area / 32:9 docking, `.tex` icon import | 15–25 |
| Reading the Capcom controllers for the rules (HUD 160 KB, flow 201 KB): what shows when | 15–30 |
| On-foot HUD (15 cockpit screens: gauges, thermal energy, weapons/ammo/grenades, lock-on, damage direction, data posts, GJ popups, co-op cards, boss gauge, battle messages) | 35–55 |
| VS HUD (6 cockpit_sp screens + the VS parts of cockpit) | 8–15 |
| Radar + PDA (57 LP2 radar images extracted from the .gfx; LP1 radar maps generated from our floor maps) | 10–18 |
| In-game flow: loading, briefing (10), results (3) + episode clear (5), game over/continue, goal, cut-in (id243), cutscene subtitles + cinescope bars, alerts/popups/save icon | 25–45 |
| Chris review fixes | 2–12 |
| **Total** | **110 / 150 / 200 h** + 2–4 review sessions |
| Optional: Versus/online/records screens (~40 screens, 1,014 functions) | +40–80 h |

Cross-check at code pace: HUD + flow + shared + core is 1,357 functions / 443 KB. Porting it 1:1 would be ~300+ h. The design-led estimate is lower because roughly half of those bytes only set Flash variables, and that work disappears with our own UI.

---

## 3. Networking

### What exists and what goes

| Layer | Size | Standalone fate |
|---|---|---|
| GFWL session layer (`sNetworkLibraryXbox`, `NetworkSessionManagerLive/Broadcast` 110-slot interface, `NetworkXboxSession`, peers, `NetworkBuffer`) at `0x401000`–`0x460000` | **1,633 functions / 360 KB** (206 big = 186 KB) | **Gone.** It is Xbox-Live-shaped and we have no reason to emulate it. A native session layer replaces it |
| Our `xlive.dll` (`work\xlive`, 3,729 lines) | `platform.h` / `platform_steam.cpp` / `platform_local.cpp` ≈ 820 lines; `emu_*` ≈ 1,500 lines | **The `IPlatform` part carries over as it is** (Steam lobbies, NetworkingMessages, invites, the one-PC Local test path). The XSession/XNet emulation is dropped |
| Packet primitives (`0x0041CE30`–`0x0041D290`: write u8/u16/u32/float, read …) | 32 small functions | Our bitstream (1–2 h) |
| Game network systems `sGameNetwork` (`0x00802000`–`0x00805000`) + `sPlanetNetwork` (`0x00857000`–`0x0085F000`, object 0x1136E0) | 169 functions / 41 KB | Rewrite |
| Replication block `cNetAct` / `cNetActAk/Hm/Vs` / `cNetPartsBreak` / `cNetItem` / `cNetRule` / `cNetStorage` / `cNetGameManager` / `cNetWep` (`0x00FFB900`–`0x01018200`) | **365 functions / 111 KB** (68 big = 76 KB) | Rewrite |
| Remote units: `cThinkNetPuppet` + **288** per-type subclasses (ctor `0x0092A3C0` has 283 callers) | 620 functions / 32 KB (mostly tiny overrides) | Rewrite as data-driven puppets |
| `sNetRuleMediator` (object 0x3480; host rules, lobby records `+0x1A8 + slot × 0x7C`) | `createProperty` 25 KB + logic spread over ~40 functions | Rewrite as our host-rules struct (V1 already wants host rules) |
| Code outside that calls into the replication block | 156 functions / 75 KB, mostly lobby UI | Counted under UI and game code |

**How sync works, from the samples:**
- **The serializer primitives have only 158 direct users outside the GFWL block (56 KB), nearly all in the replication block.** Units don't write packets themselves: each unit has a `cNet*` controller object that packs and unpacks its state.
- `cNetAct::vfunc_15` `0x00FFD710` (pack) and `vfunc_30` `0x00FFDB10` (unpack) handle the per-character state: position, 8 sub-slots with weapon/target pointers, 4 entries per slot, special cases per VS type byte (`0x26`/`0x76`/`0x96`/`0xA6`/`0xC6`, `0xB9`/`0xCD`/`0xF4`).
- `cNetWep::vfunc_16` `0x01017D00` unpacks the weapon loadout. **Objects are referenced by 8-bit indices into `sGameManager::WpPtr[256]` / `EmPtr[256]`** (`0xFF` = none).
- `cThinkNetPuppet::vfunc_07` `0x009323A0` / `vfunc_123` `0x00932C10`: the remote unit's "think" that applies the received state, with per-type branches (VS, Akrid).
- `sPlanetNetwork::vfunc_13` `0x0085C280` builds the session info (episode/area/difficulty, `FUN_00EB20D0(4, 3, difficulty)`). `vfunc_31` `0x0085C0E0` keeps a per-packet RTT ring (`mPacketRTT`).
- `cNetGameManager::vfunc_06` `0x0100E1A0` (4 KB): the in-mission join/start/late-join state machine (`mIsStartLater`, `mSelfLeaveFlag`).
- `FUN_00FFBDD0` / `FUN_00FFEC60` (3.2 KB each): the big dispatchers in the block. `FUN_01011DF0` (2.3 KB, 21 callers).

### Choice and estimate

**A native session layer on `IPlatform`, plus a rewritten replication layer.**
- The wire format can be our own: nobody mixes Capcom clients with ours.
- The *semantics* stay the same: host-authoritative enemies and rules, per-unit controller objects, puppets on the clients. Behaviour has to match.

| Part | h (low–high) |
|---|---|
| Session layer: lobby = session, members, join handshake, ready/start/end, version key, invites, drop/leave, host leaves (migration is a V1 stretch goal) | 15–30 |
| Game-side sync: `sPlanetNetwork`/`sGameNetwork`, the replication block, `cNetGameManager`, puppets, host rules. Code pace: ~110 big functions ≈ 100 KB → 65–100 h, ~1,050 small → ~35 h; low end if the puppets become data-driven | 60–135 |
| Voice: Steam overlay voice is free; in-game voice via Steam Voice if wanted | 0–8 |
| **Total** | **75 / 115 / 170 h** + 4–8 multi-PC sessions with friends (the slow part) |

---

## 4. Audio and video

**Found:**

| What | Evidence |
|---|---|
| Output API = **XAudio2 2.6** (DirectX June 2010) via COM | Imports have no dsound, xaudio or XACT. `CLSID_XAudio2` 2.6 `{3EDA9B49-…}` at `0x012E4AD8`, `IID_IXAudio2` at `0x012E4AE8`. `CoCreateInstance` from `0x0056D490` / `0x0056D040` / `0x005804E0`; `0x0057FEA0` calls slot 0x10 `GetDeviceDetails` and slot 0x28 `CreateMasteringVoice` |
| Sound engine = **Capcom's own** `sSound` → `sPlanet2Sound` | `sSound` ctor `0x00572D60` (0x41A00-byte object, 128 voices × 0x4E0, own `MultiBandEQ` DSP, its own thread). Tracker `Sound` = **714 functions / 181 KB** (76 big = 121 KB) |
| Sound effects | `rSoundPackage` = `SPAC` → RIFF WAVE, **format tag 2 = MS-ADPCM**, `smpl` loop chunks (4,401 entries / 567 distinct) |
| Music | `.sngw` / `rSoundSourceMusic` = **plain Ogg Vorbis** (`OggS`), decoded by linked **libvorbis** (`0x012EA3B0` area) |
| Sound data formats | `SREQ` (rSoundRequest 3,194), `DNRS` (rSoundRandom), `STRQ` (stream requests); XFS for `rSoundMotionSe`, `rSoundSubMixer`, `rPlanetReverb` |
| Not present | CRI: the function map's "cri string" hits are "Critical…", so it's a false positive. LP1 uses DirectSound, which doesn't matter here (LP1 content runs on the LP2 engine) |
| **Video = Windows Media Format SDK** `WMCreateSyncReader` (WMVCore) | Only 2 LP2 movies: `title_bg_ep01.wmv` (98 MB, WMV3 MP@HL + WMA 10 Pro 5.1) and `e612_gyakusaisei.wmv` (6.8 MB, WMV3 MP@ML). LP1 has 4 (`titlemenu1–3`, `demoloop`). `rMovie*` code is 27 functions / 5 KB. **All story cutscenes are in-engine**, so they're renderer/animation work |

**Choice:**
- **Audio:** miniaudio (MIT-0) for device and mixing; dr_wav (MS-ADPCM) and stb_vorbis or libvorbis (BSD) for decoding. Using XAudio2 2.9 straight from Windows is an equal alternative; neither needs shipping anything Capcom's.
- **Video:** Media Foundation source reader (in Windows, 64-bit, decodes WMV3 + WMA Pro). FFmpeg (LGPL, DLL) is the fallback if MF is missing on N editions.

| Part | h (low–high) |
|---|---|
| Audio backend: voices, submixes, 3D pan, port of the MultiBandEQ/reverb DSP, MS-ADPCM + Vorbis decode | 8–14 |
| Formats: SPAC, SREQ, DNRS, STRQ (XFS ones via our converter) | 4–8 |
| MT sound engine rewrite (requests, generators, motion/physical SE, BGM sections, submixers): code pace 80–120 h for the big part + ~21 h small; low end if behaviour is matched by ear rather than by code | 60–140 |
| **Audio total** | **72 / 105 / 160 h** + 1–2 listening sessions |
| Video: MF reader → texture + audio into our mixer, blurred-sides fill rule (`menu-direction.md`), LP1/LP2 title swap | **6 / 8 / 12 h** |

*If a game-code teammate counts `sSound` as game code, only 12–22 h of audio stays here.*

---

## 5. Other third-party code

| Library | In LP2 | Standalone | h |
|---|---|---|---|
| zlib | 1.2.1 (strings `inflate 1.2.1` / `deflate 1.2.1`), used by arcs and GFx | zlib or miniz | 0.5 |
| JPEG | **Not linked**: Scaleform logs `libjpeg not included` / `Jpeg System is not installed` (`0x0116A280`, `0x01149B30`) | nothing | 0 |
| Vorbis | libvorbis | stb_vorbis or libvorbis (in audio above) | 0 |
| MSVC 2008 CRT | 860 functions | our toolchain's CRT. Check what game logic depends on: `rand()` sequences (co-op sync), x87 vs SSE float results, `qsort` order | 2–4 |
| nvapi (3D Vision stereo, `g_sNvStereo`) | used even in Flash screens | drop | 0 |
| AVIFIL32 / MSVFW32 (in-game video capture) | dev feature | drop | 0 |
| WTSAPI32, dbghelp, IMM32 | session lock notice, crash dumps, IME | small own code / drop | 1–2 |
| XInput 1_3 (delay-loaded), DirectInput 8, D3DCompiler_42 | | input / renderer teammates | — |
| Havok Visual Debugger, `hkCpuJobThreadPool` | | drop / Jolt jobs | 0 |
| **Total** | | | **3 / 5 / 7 h** |

---

## 6. Totals

| Part | Low | Likely | High | Sessions |
|---|---|---|---|---|
| Physics (Jolt) | 40 | 50 | 65 | 3–5 |
| UI (own, V1-scope delta) | 110 | 150 | 200 | 2–4 |
| Networking | 75 | 115 | 170 | 4–8 multi-PC |
| Audio (incl. MT sound engine) | 72 | 105 | 160 | 1–2 |
| Video | 6 | 8 | 12 | — |
| Other third-party | 3 | 5 | 7 | — |
| **Total** | **306** | **433** | **614** | **10–19** |
| without the MT sound engine | 246 | 343 | 474 | |
| optional Versus/online UI | +40 | +60 | +80 | |

## 7. Legal / licensing (only as far as shipping privately to friends goes)

- **Licences:** Jolt (MIT), miniaudio (MIT-0/PD), dr_wav/stb_vorbis (PD/MIT-0), libvorbis (BSD), Dear ImGui (MIT), zlib (zlib), Noto fonts (OFL), FreeType (FTL, needs a credit line) or stb_truetype (PD), Ruffle if ever used (MIT/Apache). **All fine to pass to friends.** FFmpeg is LGPL: fine as a separate DLL.
- **Steamworks:** `steam_api.dll` is redistributable with an app. Running under Spacewar 480 is the existing project decision, and it's normal for private testing.
- **What we must not ship:** Havok, Scaleform, XAudio2 2.6 redist and WMVCore are not shipped. The standalone design doesn't need any of them. Media Foundation is part of Windows.
- **Capcom data** (.gfx, radar images, icons, fonts, sounds, movies) is read from each player's own install at run time or converted on their PC, as with everything else. Nothing goes into git.

## 8. Risks

1. **Interfaces with the game-code teammates.**
   - Physics, UI, net and audio are services the rewritten game code calls.
   - Without an agreed API early (body handles, contact events, HUD state model, net controller per unit, sound request API), work gets redone.
   - This is the biggest schedule risk in my area.
2. **Network behaviour, not wire format.**
   - The puppet/controller semantics (who is authoritative, interpolation, hit confirmation, late join) must match LP2 or co-op feels wrong.
   - Only multi-PC sessions with friends verify that, and they are slow to schedule.
3. **8-bit object ids** (`WpPtr[256]`, `EmPtr[256]`).
   - Replicated enemy and weapon references are bytes.
   - Co-op enemy scaling and >4 players must stay under 255 live objects, or our protocol widens them. Our protocol should widen them from day one.
4. **Hidden 4s in the replication block.**
   - The `< 4` loops in `cNetAct` look like per-slot entries, not players.
   - The lobby/HUD code has hard `PL0..PL3`.
   - New code must not copy them (the CLAUDE.md "more than 4 players" rule).
5. **Physics feel:** the same as `rewrite-track.md` risk 3. Grenade bounce and ragdolls need tuning sessions, and they affect gameplay.
6. **Physics determinism in co-op.** If clients simulate grenades locally from replicated launch data, every peer must run the same Jolt build and settings. Use one engine build per lobby version key.
7. **UI rules hidden in Capcom code.**
   - Score tallies, GJ conditions and radar icon choice are spread between the screen classes and game code.
   - Missing one shows up only in play. The 15–30 h reading budget is there for that.
8. **The audio engine's size is uncertain.** 181 KB was tagged by class name and callers. Some untagged `sGameManager` / `cResItem` code calls into it, and some of the tagged code may be game logic.
9. **Media Foundation on Windows N editions:** WMV decoding is missing without the Media Feature Pack, so keep FFmpeg as the fallback. The same applies to today's WMVCore build.
10. **Estimates at code pace are untested at this scale.** Pace so far comes from the camera rebuild (~2 KB owned). Format and analysis work has come in 5–10× under estimate, but the code-pace numbers here could be off in either direction.

## What I looked at (for the record)

- **Data:**
  - All 2,988 LP2 arcs, entry types by MT type id (`arcscan.py` → `lp2_arc_types.txt`).
  - All 278 .gfx parsed in memory, with SWF tags and AS blocks hashed (`gfxscan.py`, `gfxas.py`).
  - SPAC / sngw / MES / XFS magic checks; LP2 and LP1 PE imports (`peimp.py`); exe strings and CLSIDs; WMV ASF headers.
- **Tables:** `function_map.csv`, `tracker.csv`, `calls.csv`, `havok_*.csv`, `dti.csv` (`size.py`, `size2.py`, `ser.py`, `uiown.py`).
- **Ghidra (weave copy, read-only), 33 functions decompiled:**
  - **Havok glue:** `0x0080A640`, `0x00808A90`, `0x00808E50`, `0x00805FA0`, `0x00809E00`, `0x0080AFC0`, `0x00807280`, `0x0080B1C0`; uShell01 `0x00DF52C0`, `0x00DF91E0`.
  - **Flash:** `0x00EBB080`, `0x00EBE5B0`, `0x00EB9CD0`, `0x00EE09D0`, `0x00ED3D00`, `0x00F4AB70`, `0x00F4BF40`, `0x00EFA8E0`, `0x0084A430`, `0x00780230`.
  - **Network:** `0x0092A3C0`, `0x00FFDB10`, `0x00FFD710`, `0x01017D00`, `0x009323A0`, `0x00932C10`, `0x0085C280`, `0x0085C0E0`, `0x0100E1A0`, `0x00FFBDD0`, `0x01011DF0`, `0x0100F2E0`, `0x0100F330`.
  - **Audio/video:** `0x00572D60`, `0x0057FEA0`, `0x00580350`, `0x00568BF0`.
  - **Scans and references:** `FindOffset` scan for `0xB50` / `0x23F8`; references to `CoCreateInstance`, `WMCreateSyncReader`, `XInputGetState`.

## Pace (estimate vs actual)

| Work | Estimate | Actual |
|---|---|---|
| Reading existing notes and data | 30 min | ~5 min |
| Arc/gfx/sound/movie scans (data side) | 1.5 h | ~5 min |
| Ghidra sampling (4 headless runs, 33 decompiles, offset scan) | 1.5 h | ~6 min |
| Sizing scripts (subsystems, serializer users, UI ownership) | 1 h | ~4 min |
| This note | 1 h | ~5 min |
| **Total** | **5.5 h** | **~25 min** (~08:57 → 09:22) |
