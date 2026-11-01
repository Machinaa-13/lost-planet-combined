# Steam co-op: our own xlive.dll (job 06, track A)

Teammate: Datapost. Date: 2026-10-31. Code: `work\xlive\` (uncommitted; the main session commits). Scratch: `work\scratch\datapost\` (untracked).

## Summary

| Step | State | Evidence |
|---|---|---|
| 1. Proxy + call log | **Done, running in game** | 163 ordinals (same set as the dummy); now 69 forward untouched and 94 are ours (they log to `xlive.log`). Verified against the dummy's own PDB, the XDK stack sizes and LP2's call sites at build time. Offline play is unchanged (main's sessions, 2026-10-31). |
| 2. One-PC test path | **Works in game: B joins A's System Link session** (2026-10-31, run 7) | Two instances run side by side (`game\LP2` + `game\LP2b`); the unfocused one keeps running. A: System Link Create Game. B: Quick Match → search answer → QoS probe → join → both register each other as session members. Whether the mission start and in-mission sync work is the next check. Outside the game: `test\loopback_test.exe` passes every check, including storage and the async QoS probe. |
| 3. Transport on Steam | **Built (SDK 1.65), not yet run** | Compiles against `work\third_party\steamworks_sdk\sdk`; `steam_api.dll` delay-loaded. Steam wasn't running on this PC; the failure path is clean ("no network"). |
| 4. Sessions on lobbies | **Same** | XSession on lobbies, search with filters, join, invites (`GameLobbyJoinRequested_t`, `GameRichPresenceJoinRequested_t`, `+connect_lobby`), rich presence "connect". Tested on Local. |
| 5. Fakes and errors | **Same** | Open NAT, arbitration always succeeds, QoS from ping, Live sign-in, member-left → connect status LOST, host migration republishes the lobby, online extras (storage/stats) answer cleanly. |

**Not blocked any more:** the SDK arrived (1.65). Next: the AI-slot rerun on Local, then a Steam run with Steam started.

## In-game results so far (2026-10-31)

| Run | Result |
|---|---|
| Step-1 build, offline (main) | 40 s of prologue, no crash, nothing visible changed |
| Local, run 1 | Both instances start (mutex `sPlanetMain` renamed). Right after the title, both showed the dummy's message box: caption `_XStorageBuildServerPath@0`, text "Unkown Function". OK = process exit. Cause: we report "signed in to Live", so `sPlanetNetwork` starts title-storage downloads (`NetworkStorageLive` 0x418A50–0x419440) |
| Fix | The dummy has exactly 4 fatal stubs: 5304, 5307, 5308, 5344 (code references to its "Unkown Function" string). The whole storage/stats/achievement family is now ours (see below). LP2's call sites showed `XStorageBuildServerPath` and `XStorageEnumerate` take 28 bytes, not 32 |
| Local, run 2 | No box. A: Campaign → Connection Type → System Link → Create Game → lobby "Standing by…" (`XSessionCreate(0x21, 4+0)`, `JoinLocal`). B: Quick Match → 22-byte broadcast to `255.255.255.255:1001` → A answers 150 bytes → B runs `XNetQosLookup(A, probes 0)` → **B hosts its own session instead of joining**. Custom Match does the same. Both hosts had **AI PLAYERS = 3**, so A's 4 slots are probably full (Chris's observation). The rerun with AI = 0 is pending. The answer is LP2's own data, which we pass through; the next build logs it in full |
| Also seen | `XNetGetOpt(STARTUP_PARAMS)` failed in the dummy (WSAEINVAL) before every search/host: now ours. LP2's System Link management traffic runs on port **1001** (not 3074). `XUserGetName` caller 0x00805064 (game side) gets "Player1", network callers get "CK #n": the save-protection split works |

| Local, run 3 (20:03) | Both instances **crashed** in aCampaign at the same instant (EIP=0). Cause: **our bug.** A stale third instance in the Local registry "invited" both; LP2 called `XInviteGetAcceptedInfo` into an 84-byte stack buffer (`FUN_004047C0`, `sub esp,0x54`); we wrote 88 bytes (8-byte padding), which zeroed its return address. Fixed: `XINVITE_INFO` is packed to 84. The registry now heartbeats (v2, a stale slot is reaped after 10 s), and invites older than 10 s or from a dead instance are dropped |
| Local, run 4 (20:05, AI = 0) | No crash. B still hosts instead of joining, so **not the AI slots**. The answer decodes cleanly: A's XSESSION_INFO, public 4 / open 3, 8 properties, the host name |
| Diagnostic added | LP2's network debug log was compiled out: sNetworkLibraryXbox vtable 0x016D6460 slots 8–10 are `xor eax,eax; ret`, but every caller still passes its message. We point those slots at xlive.log (`game[level]: …`). The answer handler `0x0040C100` checks the request nonce, then the target XUID, then a "match" check (`FUN_00415150`), and the search ends on "Differ title version" in some cases. The next run names the reason |

| Local, run 5 (20:17) | LP2's own log named the next blockers. (1) `XUserGetContext` (5289) was still the dummy's, answering `ERROR_INVALID_PARAMETER`, so LP2 couldn't read back `X_CONTEXT_GAME_TYPE/MODE`. (2) `setSessionBinary: size is over cfgQosDataLimitDiv4 53>0`: our `XNetGetOpt(STARTUP_PARAMS)` returned LP2's all-zero params verbatim, where 0 means "default", so the host never published its 53-byte session binary as QoS data. (3) The `XUserGetSigninInfo` ONLINE/OFFLINE flags were swapped on our side. All three fixed |
| Local, run 6 (20:27) | Host publishes `XNetQosListen(cb 53, flags 0x5)`. B still hosts: LP2's `moveInquireSession` (0x409B50) hands each session's **QoS data** to the game (event 9) and the game only offers sessions with data. Our lookup found QoS data only through a listed lobby, and on System Link there is none. Fixed by making QoS a real asynchronous probe over our transport (below) |
| **Local, run 7 (20:3x)** | **B joins A.** `applySessionInfo: Join to … by search` → `Create a copy session as peer` (XSessionCreate 0x20) → `Join (93)` / `JoinAns (108)` → `XSessionJoinRemote` on both sides → `XNetConnect` → both register each other (`NetworkMultipleUdpLive::add`, voice talkers) and exchange connection messages (`Establish`, `EntrySession`, `NotifyState`, …) |

**QoS probe (how it works now):**
- `XNetQosLookup` sends a 15-byte probe to each target peer on control port 0xFFFE and returns `cxnqosPending = n`.
- The target answers with the data it holds through `XNetQosListen` for that session id, but only while it's listening.
- The entry then fills in `COMPLETE | TARGET_CONTACTED | DATA_RECEIVED` with the measured RTT, and the pending count drops.
- Probes nobody answers complete after 2 s as not contacted.
- The same path serves Steam and the invite flow (aTitle `FUN_0084AE70` → `FUN_008585A0` polls the invite host's QoS data).

**Struct packing (from LP2's code, not the headers):**
- `XINVITE_INFO` = **84** bytes, i.e. packed 4 (LP2's stack buffer is exactly that).
- `XUSER_PROPERTY` = **24**: stride 0x18, type at +8, value at +16 (`0x0040C100`).
- `XSESSION_SEARCHRESULT` = 92.
- LP2 allocates search results as `numResults × 0x1AC + 8` and treats `ERROR_INSUFFICIENT_BUFFER` as an error. Our results now pack into that space.

**Online extras (Local/Steam mode only; Dummy mode unchanged):**
- `XStorageBuildServerPath`/`ByXuid` return a path `lpc:/title|user/<facility>/<item>`.
- `XStorageDownloadToMemory` completes "not found" (status 1627, extended error 0x80070002).
- Uploads, deletes and `XUserWriteAchievements` succeed; the data is discarded.
- `XStorageEnumerate` returns 0 items. The progress calls report 100 %.
- `XUserReadStats`, `CreateStatsEnumeratorByRank` and `EstimateRankForRating` fail cleanly.

## What was built

```
work\xlive\
  build.bat            full build (Dummy + Local, + Steam when the SDK is present);  build.bat step1 = Dummy only
  install.bat          renames game\LP2\xlive.dll -> xlive_dummy.dll (only if not done), copies ours, records it in LPCNet.installed
  uninstall.bat        removes our files, renames the dummy back (tested: the dummy comes back byte-identical)
  tools\gen_def.py     ordinal table -> src\xlive.def (our 94), src\forwards.inc (69 forwarders), src\ordinals.inc; PDB cross-check
  tools\verify_exports.py   run by build.bat: same ordinals as the dummy, forwarders correct, wrapper stack sizes = XDK
  tools\make_second_instance.ps1   game\LP2b from hard links + install.bat into it (created 2026-10-31)
  tools\start_two_instances.ps1    Backend=Local in both folders, starts A then B (-Off: back to Dummy)
  tools\remove_second_instance.ps1 deletes game\LP2b only;  tools\ini.ps1: Set-IniValue helper
  src\main.cpp         DllMain, LPCNet.ini, lazy load of the dummy, CallStd (ESP-safe calls), mutex patch,
                       LP2's own network debug log -> xlive.log (GameNetLog=1)
  src\log.cpp          xlive.log, throttled per-ordinal call log + call-count summary every 60 s and at exit
  src\wrappers.cpp     the 94 exports (network, session, user, UI, storage/stats)
  src\emu_net.cpp      addressing, VDP/UDP sockets, XNet, QoS, overlapped/handles, XNotify, user
  src\emu_session.cpp  XSession on lobbies, search, arbitration, migration, invites, UI
  src\platform.h       IPlatform: identity, datagrams, lobbies, overlay, presence, events
  src\platform_local.cpp   one-PC platform (shared memory + 127.0.0.1)
  src\platform_steam.cpp   Steam platform (flat API, Spacewar 480), compiled only with the SDK
  test\probe_dummy.cpp, test\loopback_test.cpp, test\build_tests.bat
```

`LPCNet.ini` (game folder, written on first start):

```ini
[Net]
Backend=Dummy        ; Dummy = old behaviour + call log | Local = two instances on this PC | Steam
Log=1                ; 0 off, 1 throttled call log (xlive.log), 2 every call
MultiInstance=0      ; 1 = allow a second LP2 on this PC (needed for Backend=Local tests)
SignInLive=1         ; Local/Steam: report the player as signed in online
VersionKey=lpc-net-1 ; only lobbies with the same key are listed
SteamAppId=480       ; Steam: Spacewar
; GameNetLog=1       ; LP2's own network debug log into xlive.log as game[level]: ... (default on)
; LocalSlot=1        ; Local: force the instance slot (default: first free)
```

### How it fits together

```
LP2 (unchanged session logic: NetworkSessionManagerLive/Broadcast, member protocol, host migration)
  │ xlive ordinals
our xlive.dll ── 69 ordinals forwarded ──► xlive_dummy.dll (profile, saves, content, protected data, XLive UI)
  │ 94 ordinals (Backend=Dummy: log + dummy)
  ▼ Backend=Local / Steam
emulation (emu_*.cpp): sockets, XNet, QoS, XSession, XNotify, invites, user
  ▼ IPlatform
LocalPlatform (one PC)    SteamPlatform (Spacewar 480: NetworkingMessages, lobbies, overlay)
```

- **Addressing:** each player has a 64-bit id (Steam: SteamID64; Local: the same shape, `0x01100001_00A000nn`).
  - Fake IPv4 `10.x.y.z` from the low 24 bits of the id. It's deterministic, so every process agrees without a table exchange.
  - XNADDR: `ina` = `inaOnline` = fake IP, port 3074, MAC `02 4C` + id, `abOnline` = id + `"LPC1"`. Stable per player, as LP2's byte-wise "already joined" check needs.
  - XUID = `0x0009000000000000 | low 32 bits` (online-looking). Machine id = player id.
- **Transport:**
  - One datagram = 6-byte header (`'L' 1 dstPort srcPort`) + the payload exactly as LP2 sent it. So the VDP layout (2-byte game-data length, game data, voice) and packet boundaries are untouched.
  - Broadcast (`255.255.255.255` or `x.x.x.255`) goes to every other instance (Local) or to the other members of our lobbies (Steam).
  - Ports are virtual per process, so two instances can both bind 3074.
- **Sessions:**
  - Every hosted session (Live or System Link) gets a lobby with data: `tag`, `ver`, `mode`, `info` (hex XSESSION_INFO), `slots`, `ctx`/`props` (the host's contexts/properties, used as search filters), `qos` (the host's XNetQosListen data), `host`.
  - `XSessionCreate` without HOST joins the lobby whose session id matches.
  - Search: the lobby list is filtered on tag + version (by the platform), then by `mode=live` and the search contexts/properties.
  - Arbitration returns every member as a trustworthy registrant.
- **Invites:** the platform's JoinRequested (Steam: `GameLobbyJoinRequested_t` or `+connect_lobby <id>`) → join the lobby → read its `info` → `XN_LIVE_INVITE_ACCEPTED` → `XInviteGetAcceptedInfo` returns the host's session. `XShowGameInviteUI` opens Steam's invite dialog for the current lobby.
- **System Link over Steam, for free:** because a friend who accepts an invite joins the lobby, LP2's System Link broadcast search reaches the host. So System Link co-op over Steam may work before the Live path is debugged.
- **Saves are protected:**
  - The save folder is `Documents\CAPCOM\LOST PLANET 2\<gamer name>\` (today: `Player1`, the dummy's name).
  - Our name and XUID go only to LP2's network layer (callers in `0x401000`–`0x460000`). Game-side callers keep `Player1` and the dummy's XUID.
  - `XUserGetName`/`GetSigninInfo`/`GetSigninState` log their caller address, so the split can be checked and tuned.
  - Profile/save/content ordinals are forwarded, never touched.

## Ordinal → name mapping (verified)

- **The dummy really exports 163 ordinals.** Its export table has 5,377 slots, but only 163 are filled. Ours exports exactly those 163. Every LP2 import (120 xlive ordinals) is among them.
- **Names:** the table in `gen_def.py` is the public xlive.lib mapping. It is cross-checked against the dummy's PDB (`game\LP2\xlive.pdb`): the public symbols give `name@stackbytes` at each export address. **All 163 names match.** Two only match up to typos in the dummy's own symbols (`XNetGetXnAddPlatform` = 82, `XStrageEnumerate` = 5306).
- **Where I'm less sure:** the storage group 5304–5309 / 5344 / 5345, and 5346 / 5376 / 5377. Public lists differ on these; ours follows the dummy's PDB. They're all forwarded and not network-related, so a wrong name there changes nothing.
- **Stack sizes:** the dummy declares 13 functions with fewer stack bytes than the XDK, most of them `@0`.
  - Two of those are ordinals we implement: `XShowMessageBoxUI` (5266, dummy 0 / XDK 36) and `XNetGetXnAddrPlatform` (82, dummy 0 / XDK 8). Our wrappers pop the XDK amount and call the dummy through `CallStd`, which restores ESP, so these two are now stack-correct.
  - The other 11 are forwarded storage/ranking/marketplace functions, unchanged from today.
- **Linker note:** `link.exe` 14.44 rejects `name=module.#n` forwarders in a .def file or on the command line (LNK2001). They work as `#pragma comment(linker, "/export:...")` directives, so `forwards.inc` is generated that way.

## What the dummy does (probed outside the game, `test\probe_dummy.cpp`)

| Call | Dummy returns | Consequence |
|---|---|---|
| `XNetGetTitleXnAddr` | `XNET_GET_XNADDR_NONE`, placeholder XNADDR `00 ed be ef …` | No usable network identity |
| `XNetGetEthernetLinkStatus` | 0 (no link) | LP2's "connect more than one PC with an Ethernet cable" |
| `XSessionCreate` | fails (-1), no handle | **System Link can't work with the dummy, not even on a LAN.** Plan step 0 (LAN test with today's dummy) is moot |
| `XNetXnAddrToInAddr` / `XnAddrToMachineId` | 0.0.0.0 / -1 | |
| `XSocket*` | real Winsock UDP (VDP → UDP) | Sockets work but carry nothing useful without sessions |
| `XUserGetSigninInfo` | state 1 (local), name `Player1`, XUID `e000000014da14da` for every player | Two players would collide: our layer gives each its own |
| `XUserCheckPrivilege` | `ERROR_NOT_LOGGED_ON` | |
| `XUserSetContext`/`SetProperty` | garbage in EAX (`0x69363B80`) | Harmless so far; LP2 ignores it |
| `XNotify` | `XN_SYS_SIGNINCHANGED` (param 1) once | |
| profile settings | files `ProflieSetting\title_specific{0}.bin` | Why profile ordinals must stay forwarded |

## Call log results (in game, Backend=Dummy)

From main's first session (offline play; System Link create/search logs still to come):

- **Start-up:** `XNetStartup` → `XOnlineStartup` → `XNetGetEthernetLinkStatus` → `XNetGetTitleXnAddr` (NONE) → `XNetXnAddrToMachineId` (fails) → sign-in queries → `XWSAStartup` → `XNetSetSystemLinkPort(3074)` / `Get` → `XNotifyCreateListener(0xEF)` → `XN_SYS_SIGNINCHANGED`.
- A second thread polls `XNetGetEthernetLinkStatus` + `XNetGetBroadcastVersionStatus(1)` about 50 times a second. That's the System Link lobby's cable check.
- `XUserGetSigninInfo` is called about 100 times a second (main thread). Flags alternate 1 (offline XUID: 0) and 2 (online: `e000000014da14da`).
- Contexts: `0x8001` (presence) = 0/1/3/5 by screen, title contexts 0 and 1. Properties `0x10000009`, `0x1000000A` (int32). These become lobby search data in Local/Steam mode.
- `XUserCheckPrivilege(XUSER_INDEX_ANY, 252 = communications)` → not logged on.
- No XSocket or XSession traffic in offline play. **Offline play is unchanged.**

**System Link session flow in LP2, as seen with Backend=Local and LP2's own log (run 7, 2026-10-31 20:33):**

| Step | Host A | Joiner B |
|---|---|---|
| Create | `XSessionCreate(0x21 = HOST\|PEER_NETWORK, 4+0)` → `openXSession` → `XNetQosListen(kid, 53-byte session binary, ENABLE\|SET_DATA)` → `XSessionJoinLocal` | |
| Search | answers `Search` with `SearchAns` (150 bytes: XSESSION_INFO, slots, 8 properties, host name) | broadcasts `Search` (22 bytes) to `255.255.255.255:1001` (LP2's management port, not 3074) |
| Inquire | answers the QoS probe with the session binary | `XNetQosLookup` → session binary (event 9) → "Search Results: CK #1, 1 player, Standing by" |
| Join | `Join (93)` → `XNetXnAddrToInAddr` → `XSessionJoinRemote(B)` → `JoinAns (108)` → `XNetConnect` | `Create a copy session as peer` (`XSessionCreate 0x20`) → `Join` → `XSessionJoinRemote(A)` → `XSessionJoinLocal` → `XNetConnect` |
| Lobby → mission | `XSessionModify` (2/2), `XSessionStart` → INGAME, `NotifyState 1` | same |

Both instances loaded aCampaignLobby → aArea_OP_1 → aEvent at the same moment (20:34:31). The co-op skip-vote counter showed "1 2".

## Test paths (one PC)

| Path | Works? | Notes |
|---|---|---|
| Two LP2 instances, **Backend=Local** (ours) | **Yes: works in game.** Search, join, lobby, mission start (2026-10-31) | LP2's single-instance check is `FUN_0045D630`: `CreateMutexA` → on `ERROR_ALREADY_EXISTS`, `FindWindowW` + restore + quit. `MultiInstance=1` renames that one mutex per process (IAT patch, matched by return address `0x0045D646`). The exe has no Steam code (SteamStub was removed) and the dummy has no instance check. |
| System Link over loopback **with the dummy** | No | The dummy can't create sessions and has no address |
| Steam dev setup on one PC | Not on one Windows account | Steam runs one client per Windows session. A second account needs a second PC, a VM, or a second Windows user with its own Steam (fast user switching). Spacewar works for any account. Option for later: one instance on Local is not possible against Steam (different platforms don't talk). |
| Real LAN, two PCs, no Steam | Not built | Would be a small `LanPlatform` (UDP broadcast on the LAN): about 1–2 h if wanted |

**Two instances: same folder or a second folder?**
- **Same folder works:** the second instance writes `xlive.1.log`.
- What's shared:
  - `LPC.log` belongs to the first instance (`work\dll` opens it share-read only)
  - both windows are borderless at the full desktop size (alt-tab between them)
  - both use the same save in Documents
- **Cleaner, and now in place:** `game\LP2b` (created 2026-10-31 19:3x with main's OK), made by `work\xlive\tools\make_second_instance.ps1`.
  - 3,940 NTFS hard links to `game\LP2`, so about 0 extra disk space.
  - The 7 per-instance files are real copies, and the script checks that their link count is 1: `xlive.dll`, `xlive_dummy.dll`, `dinput8.dll`, `LPC.sym`, `LPC.ini`, `LPCNet.ini`, `LPC.laa`.
  - Logs, `crash\` and the install markers are not copied.
  - LP2b's `LPC.ini` is `Mode=Windowed`, `Resolution=1600x900`; its `LPCNet.ini` is `LocalSlot=1`.
  - Something that patches a linked file in place (e.g. `laa.py` on `LP2DX11.exe`) changes both folders. That's intended.
  - After reinstalling our DLLs into `game\LP2`, run the script again to refresh LP2b's copies.
  - Remove with `tools\remove_second_instance.ps1`. It deletes only a folder named `LP2b`, and refuses while that copy is running.
- **Start both:** `powershell -ExecutionPolicy Bypass -File work\xlive\tools\start_two_instances.ps1`. It sets `Backend=Local` + `MultiInstance=1` in both folders, then starts A, waits 4 s, and starts B. `-Off` sets both folders back to `Backend=Dummy`.
- **The unfocused instance keeps running** (checked 2026-10-31), so no background hook is needed.
- **Local registry:**
  - It is the shared memory `Local\LPCNet_Local_v2`. It disappears when every process that maps it has exited.
  - Each slot has a heartbeat; a hung or WER-suspended process is reaped after 10 s.
  - Invites older than 10 s, or from a dead instance, are ignored.

## Checklists for Chris

### (a) Two instances on your PC (no Steam needed)

1. The main session installs the full build: `work\xlive\build.bat`, then `work\xlive\install.bat`, with LP2 closed.
2. If our DLLs were reinstalled since, run `work\xlive\tools\make_second_instance.ps1` first, so `game\LP2b` has the same build.
3. Run `work\xlive\tools\start_two_instances.ps1`. It switches both folders to `Backend=Local` and starts A (`game\LP2`, full screen) and B (`game\LP2b`, a 1600×900 window).
   - **Success:** two game windows, instead of the first one popping to the front.
4. Window 1: **Campaign → Connection Type: System Link → Create Game**. Any AI PLAYERS setting is fine; it isn't what blocked joining. The "connect more than one PC with an Ethernet cable" message is gone. Wait in the lobby ("Standing by…").
5. Alt-tab to window 2: **Campaign → System Link → Quick Match** (or Custom Match).
   - **Success:** "Search Results: CK #1, 1 player, Standing by". Select it, and both lobbies show 2 soldiers.
   - Cosmetic: each window calls its *own* player "Player1" (the save-folder name, kept on purpose); the other player shows as "CK #1"/"CK #2".
6. Window 1: **Start Game → Begin the Mission → Yes**.
   - **Success:** both windows load the same chapter (they did, 2026-10-31), the cutscene skip counter shows both players, and in gameplay each sees the other move.
7. Optional: the in-game invite (window 2 receives it automatically on Local), and the Online option (we report "signed in online").
8. Send `xlive.log` and `xlive.1.log` (both in `game\LP2`, or the second one in `game\LP2b`), plus `LPC.log` and any `crash\` file.
9. To go back to normal: `start_two_instances.ps1 -Off`. To remove the second folder: `tools\remove_second_instance.ps1`. To remove our xlive.dll entirely: `work\xlive\uninstall.bat`.

### (b) The real test with a friend (Steam build)

**Before the friend test:** a single-PC Steam check on Chris's PC.
1. Start Steam.
2. Set `LPCNet.ini` to `Backend=Steam`, `MultiInstance=0`, then start the game.
3. Host a System Link game.
4. **Success:** `xlive.log` shows `steam: signed in as <id> '<your Steam name>'` and `emu: session … has lobby …`. Shift+Tab → Spacewar → "Invite to game" lists your friends.
5. If `steam: SteamAPI_InitFlat failed`, the log says why; most often Steam isn't running.

**Each person:**
- Steam is running and signed in, and the two of you are Steam friends.
- Their own LP2 from Steam, plus our files:
  - **An unwrapped `LP2DX11.exe` made from the friend's own copy.** CLAUDE.md keeps ours private, so the friend runs Steamless on their own `LP2DX11.exe`. WC/main to decide how to package this (e.g. a script that unwraps and installs on the friend's PC). Our DLLs check the exe version and need the unwrapped one.
  - `dinput8.dll` + `LPC.ini` + `LPC.sym` (work\dll), `xlive.dll` + `steam_api.dll` (work\xlive), the dummy renamed `xlive_dummy.dll`.
  - `LPCNet.ini`: `Backend=Steam`, the same `VersionKey` as the host.
- **Both start the game from `LP2DX11.exe` first** (decided). Steam shows you both as playing "Spacewar". That's expected.

**Host (Chris):**
1. Campaign → System Link → Create Game. Wait in the lobby.
2. Invite: Shift+Tab → Spacewar → the friend → **Invite to game** (Steam's dialog). The in-game invite button opens the same dialog, if LP2 shows one in this lobby.

**Friend:**
1. Accept the invite in Steam (chat window or overlay). That puts the friend in Chris's Steam lobby.
2. On Steam, LAN "broadcasts" go to the other members of your lobbies. So once in the lobby, **Campaign → System Link → Quick Match** finds Chris's game, just like on Local.
3. Alternatively, LP2 may react to the invite itself (`XN_LIVE_INVITE_ACCEPTED`): on Local that path needs the QoS probe, which now works, but it isn't tested in game yet.
4. Join from the friends list ("Join game", via rich presence `connect`) also works while the game runs.
- **Success:**
  - both in the same lobby, with Steam names
  - the mission starts on both PCs, in the same chapter, and each sees the other
  - `xlive.log` shows `steam: signed in as …`, `emu: session … has lobby …` and `peer … is 10.x.y.z`
- **If the host quits:** the friend's game shows LP2's normal disconnect / host-migration behaviour (we report the host as LOST). Send logs.

## Steam backend (SDK 1.65 in place)

1. The SDK is at `work\third_party\steamworks_sdk\sdk\` (gitignored; referenced, never copied into git).
2. `build.bat` defines `LPC_HAVE_STEAM`, links `steam_api.lib` **delay-loaded** (Dummy/Local start without `steam_api.dll`), and copies the SDK's `steam_api.dll` into `build\`.
   - `install.bat` installs it next to the exe and records it in `LPCNet.installed`, but never over a `steam_api.dll` that isn't ours.
   - `make_second_instance.ps1` runs install.bat on `game\LP2b` too.
3. It compiled with no fixes.
   - Init uses `SteamAPI_InitFlat`, which gives an error text.
   - App id from `LPCNet.ini SteamAppId=480` (env `SteamAppId`/`SteamGameId`, no `steam_appid.txt`).
4. Smoke test without the game: start Steam, then run `work\scratch\datapost\steamtest\loopback_test.exe steam`. `xlive.log` should show `steam: signed in as …` and `emu: session … has lobby …`.
5. With Steam running, in game: `Backend=Steam` on one PC. Host a System Link game; the log shows the lobby. Open the invite dialog from the lobby.
6. Then a second PC/account: System Link over the lobby first, then the online path, then invites, then the host leaving mid-mission.
7. One PC can't test Steam networking with itself (one Steam account, one client). **Local stays the one-PC path.**

**Design decisions to confirm with WC:**
- Lobbies are **public**, filtered by tag + version. Steam's `RequestLobbyList` doesn't return friends-only lobbies, so search needs public ones. If WC wants invite-only, set `k_ELobbyTypeFriendsOnly`; invites and join-from-friends-list still work, but search doesn't.
- Steam lobby owner vs LP2 host after migration: LP2 picks the new host. Steam picks a new lobby owner on its own when the owner leaves. When we become LP2's host and also own the lobby, we republish `info`; otherwise the lobby keeps stale host data until ownership matches. The friends-list join of a running game could then point at the old host. Fine for 2–4 friends; fix if seen.
- `XUserAreUsersFriends` uses Steam friends.
- `XFriendsCreateEnumerator` still goes to the dummy, so LP2's own friends list stays empty. Steam's overlay replaces it.

## More than 4 players (note only, not built)

The network layer and the player arrays already hold 16:
- `NetworkSessionManagerLive` member table and index pool: 16
- `sGameManager::mpPlayer[16]`
- `sNetRuleMediator` arrays: [16]

The "more than 4" work is:
- `openSlot` (`sNetRuleMediator +0x70`, set from the Create Game menu) at host start
- the campaign code that assumes 4: Flash lobby/HUD cards, spawn points, AI partner slots, results screen (see `steamworks-plan.md` §3)

Nothing new in our xlive.dll hard-codes 4. Lobby size = LP2's slot count, the Local platform has 8 slots, and search results are not capped at 4.

## Pace (estimate vs actual)

| Work | Estimate | Actual |
|---|---|---|
| Step 1: proxy + call log + install scripts + ordinal verification | 2 h (plan said 2–3 days) | ~20 min (18:57 → ~19:15, incl. the linker forwarder workaround) |
| Step 2: one-PC path (single-instance check, Local platform, socket/XNet emulation, loopback test) | 4 h | ~15 min to a passing two-process test (~19:30) |
| Steps 3–5 logic (sessions, search, invites, QoS, fakes) on the platform interface | 4 h (plan: 1–2 wk + 2–3 wk + 3–5 days) | included in the above; tested on Local. Steam adapter written, not compiled |
| Fix after the first in-game run: storage/stats family as ours (find the fatal stubs, check stack sizes at LP2's call sites) | 1 h | ~15 min (19:35 → ~19:50) |
| SDK build of the Steam backend (fixes, delay-load, install of steam_api.dll in LP2/LP2b) | 1–2 h | ~15 min (no compile fixes needed) |
| LP2b, start/remove scripts | 30 min | ~15 min |
| In-game debugging on Local: 7 runs with main from the first box to "both in the mission" (dummy fatal stubs, invite-buffer overflow, stale registry, XUserGetContext, startup-param defaults, XUID flags, LP2's own net log, async QoS probe) | 1–3 days (mostly waiting on play sessions) | **~1 h 15 min** (19:32 → 20:34), the main session driving the menus |
| First Steam run in game | 1 h | — (Steam wasn't running on this PC) |
| Remaining: Steam check on Chris's PC, then Chris + a friend; in-mission sync; invites; host leaving | 1 evening of play + fixes as found | — |

Totals: about 3 h 40 min of work (18:57 → ~20:40) for steps 1–2 done in game and steps 3–5 built. The plan estimated 5–8 weeks to 4-player Steam co-op; what's left is the Steam/friend testing.

As with job 05: the code goes fast. What stays slow is in-game verification and anything that needs a second PC or a friend.
