# Steamworks seam plan (job 05, track C)

Date: 2026-10-30. Read-only analysis of `LP2DX11.exe` (unpacked) in the LP2 Ghidra project, plus our exports. No code written. Addresses are LP2 virtual addresses. Scratch tools and decompile output are in `work\scratch\trackC\` (untracked).

## Summary

| | Finding |
|---|---|
| What LP2 talks to | **Games for Windows Live**, through about 120 `xlive.dll` ordinals (XSocket/XNet/XSession/XUser/XNotify/XInvite...). The exe has no Steam code. |
| What's installed | `Lost Planet 2\xlive.dll` (274 KB) is a community **"xlive-dummy"** stub (built 2025, 5377 ordinal exports, imports WS2_32). It makes sign-in and offline play work. Online play is dead because there's no Live service behind it. |
| How LP2's network code is built | Clean layers (below). Every online/LAN feature goes through a **110-slot session-manager interface** with a **Live** and a **Broadcast (= System Link)** implementation. Transport is UDP over `XSocket*`. |
| Player limit in the network layer | **16.** The member table and member-index pool have 16 entries each (`NetworkSessionManagerLive` member stride 0xCC at +0x13CAC; reserve pool "\x01"×16 in `reserveMemberIndex` 0x00415570). `sGameManager::mpPlayer[16]`; `sNetRuleMediator` arrays are all [16]. |
| What sets the campaign's 4 | **Not a network constant.** The host creates its session from `sNetRuleMediator::openSlot` (+0x70, u8) and `privateSlot` (+0x71, u8) (`FUN_01005180` → `FUN_01002de0` → session manager slot 16). The Create Game menu fills those. Campaign game logic (HUD, spawns, AI partners, Flash lobby cards) is where the remaining 4s live (see "4-player limits"). |
| Recommended seam | **Replace the xlive layer, not the game code.** Write our own `xlive.dll`: network ordinals go to Steam; everything else forwards to the existing dummy (renamed). LP2's own session logic stays untouched (matchmaking, host migration, member protocol, voice routing). |
| Steam AppID | **Spacewar (480)**, per the project decision in `CLAUDE.md`. Our lobbies carry a private tag, so only ours show up. (A first draft of this plan said LP2's own 45750; that was wrong because it ignored the decision. For reference: LP2 = 45750, LP1 = 6510, from the appmanifests.) |
| Estimate | **~5–8 weeks** to working co-op with friends on Steam (4 players). **+2–4 weeks** for 5–16-player co-op, depending on what campaign code assumes 4. |

## 1. How LP2's network code is layered

From log strings and vtables (`work\scratch\trackC\net_funcs.csv`: 266 functions at 0x00402000–0x0045B000):

| Layer | Classes | What they do |
|---|---|---|
| System | `sNetwork` (g 0x018DE3AC), `sNetworkLibraryXbox` (vt 0x016D6460, 41 slots, object 0x188) | Start-up and platform: XLive init, sign-in, IP/QoS status, System Link port |
| Platform glue | `NetworkXboxMediator` (0x00403F10–0x00405E20; object at `DAT_018DE39C`) | Sign-in state, XUIDs, invites (`setNotifyLiveInviteAccepted`), friends, mute list, achievements, rich-presence contexts (`setContextGameMode`), `checkMultiplayer` |
| Session manager (interface) | `NetworkSessionManager` base; **Live** vtable 0x016D37C0, **Broadcast** vtable 0x016D5F18 (110 slots each); also `...Pat` and `...Mcs` (other platforms/dev, unused on PC) | Requests (create / search / join / leave / lock / chat / invite / match / start / end / host migration) as state machines, plus member management and a management/custom message protocol |
| XSession wrapper | `NetworkXboxSession` (0x0041DFB0–0x00421C50) | `_create`, `_joinLocal/_joinRemote`, `_leaveRemote`, `_migrateHost`, `_start/_end`, `_arbitrationRegister`, `_modify`, `_delete` (straight XSession* calls) |
| Peers / transport | `NetworkPeerLive` (send/receive/connect), `NetworkMultipleUdpLive` (UDP socket over `XSocketSendTo`), `NetworkSingleTcp`, `NetworkBuffer`, `NetworkUnitPacket(Pool)` | Packets between members (max payload checked) |
| Voice | `NetworkXboxVoice` (0x00444CF0–0x00445810) | XHV voice engine |
| Online services (skip) | `NetworkRankingLive`, `NetworkStorageLive`, `NetworkCommunityLive` | Leaderboards, title storage, community |
| Game side | `sGameNetwork` (vt 0x0136DE68, object 0x28ED0) → `sPlanetNetwork` (g 0x01852144, vt 0x01379F30, object 0x1136E0), `sNetRuleMediator` (g 0x01852850), `cNetGameManager` | Game state sync, rules, session properties. Gets the active session manager from `FUN_004020C0(0)` and calls its vtable |

### The session-manager interface (the 110 slots)

- **Slots 13–23 and 38–50** are shared request wrappers: each stores a `NetworkRequest` with up to 3 args, and a thunk that jumps to the implementation's `move*` slot. Example: slot 16 (+0x40) is **createSession(total, private)** → request +0x1C → thunk 0x004039B0 → slot 89 (+0x164).
- **Slots 87–109** are the per-implementation state machines:
  - 89: `moveCreateSession` (Live 0x00406FF0; Broadcast 0x00423940)
  - 95: Broadcast `moveInquireSession` 0x00424C80
  - 97: `moveLockSession`
  - 99: `moveChatSession`
  - 102: `moveInviteSession`
  - 104: `moveMatchSession` (Live 0x00409030)
  - 105: `moveStartSession`
  - 107: `moveEndSession`
- **Slots 51–67:** queries (e.g. 53 = max join, read into `sGameNetwork::mSessionMaxJoin` +0x3C by `sGameNetwork::vfunc_06` 0x00802A40).
- `NetworkSessionManager::move` (0x00402CF0) runs up to 21 request types with exclusion rules.

**Game-side use of the interface:** 162 call sites of `FUN_004020C0`. A tally of slots per call site is in `scan_calls_to.py`. Only one site creates a session: `FUN_01002DE0`, called from `FUN_01005180` (host start). That function builds the session properties per mode and then creates the session from `openSlot` / `privateSlot`:
- mode 0 = campaign: episode/area/difficulty
- mode 2 = versus
- modes 3/6/4 = others

## 2. System Link path

- **Start-up:** `sNetworkLibraryXbox::vfunc_17` (0x00429E40) logs `NETWORK_TARGET_GFWL` and calls, in order:
  1. XNetStartup (ord 51)
  2. XOnlineStartup (5310)
  3. XWSAStartup(2.2) (ord 1)
  4. `setSystemLinkPort` (0x0042A950): sets port **3074 (0x0C02)** through XNetSetSystemLinkPort (ord 84; it logs that name)
  5. `updateSystemLinkPort` (0x0042AA20)
  6. `updateIpStatus` (0x0042A470)
- **Which path a session takes:** `NetworkXboxSession::_create` (0x0041F270) logs "SystemLink" vs "Live" from the session flags (`(flags & 0xE0) == 0 or 0x40` = System Link). `NetworkXboxMediator::checkMultiplayer` (0x00405D20) refuses System Link if the port isn't set ("SystemLink port is not effective").
- **Discovery:** `NetworkSessionManagerBroadcast` (0x00424C80–0x00429A80) uses UDP broadcast on that port:
  - `putManagementMessageSearch` (0x00425E40) sends a 19-byte search packet
  - `moveInquireSession` collects up to **32 sessions** (`0x20 < count` check)
  - `connectMember` (0x004291F0) adds the connection; it formats the peer address as `%02x%02x%02x%02x%04x` (IP:port)
- **What this means:** System Link is plain LAN UDP through XSocket. Our `xlive.dll` can map XSocket onto real Winsock for LAN play. That also gives us a **no-Steam test path**: two PCs on a LAN.
- **Quick test, no code:** the installed dummy imports WS2_32, so it may already implement XSocket on Winsock. If Chris and a friend on the same LAN (or a VPN like ZeroTier) try **System Link** campaign, we learn whether the dummy carries sockets. That shapes step 1 below.

## 3. The 4-player limits

| Where | Address | Size / form | What it is | Status |
|---|---|---|---|---|
| Session size (all modes) | `sNetRuleMediator +0x70 / +0x71` (`openSlot`, `privateSlot`, u8), read in `FUN_01005180` (0x01005180) | u8 each | Total and private slots passed to createSession. The campaign value comes from the Create Game menu | Confirmed path; the menu's campaign cap of 4 is not yet located |
| Rule struct copy | `sNetRuleMediator +0x28`, 0x64 bytes (`gameRule`); set by `FUN_00872BF0`; 16 callers (UI 0x00E99xxx–0x00EA3xxx, 0x00EF6xxx, `cNetGameManager::vfunc_06` 0x0100E1A0) | 100 bytes | Every menu that sets rules writes openSlot/privateSlot at rule +0x48 / +0x49 | The menu cap is one of these callers |
| Versus create menu | `uIdBattlePlayerCreate` accessors `openSlot` (0x12) / `privateSlot` (0x13) | s8 | Versus lobby slot pickers (up to 16) | Reflected; useful as a model |
| Member capacity | `NetworkSessionManagerLive`: loops `< 0x10` at 0x0040F040 (joinMember), 0x00409030 (moveMatchSession); reserve pool 0x00415570 | 16 | Network capacity | **Already 16**, nothing to change |
| Game players | `sGameManager::mpPlayer[16]` (+0x28), `mPlayerNum` (+0x254, u8; Versus/training sets 16 at 0x00873D1F, offline sets 1) | 16 | Player objects | **Already 16** |
| Campaign UI | `uIdCampaign::vfunc_05` 0x00EB3CB0: loop `cmp eax,4` at 0x00EB3D59 over a 4-entry table at 0x017EA72C | 4 entries | Campaign Flash menu table. Could be player cards or menu items | Candidate, needs a runtime look |
| Campaign session props | `FUN_00EB20D0(4, 3, difficulty, …)` in `FUN_01005180` and `sPlanetNetwork::vfunc_13` (0x0085C3A7) | arg 4 | Campaign session property builder; 4 may be a max-players property | Candidate |
| Teams | `sNetRuleMediator::teamRanking[TEAM_RED..YELLOW]` (+0x1A44, 4 × s8) | 4 | Versus teams, not player count | Not a limit for co-op |

**What this means for more than 4 players (stretch goal):**
- The network layer and the core player arrays already hold 16. Raising the campaign session size is one byte (`openSlot`) at host start.
- The unknown part is the campaign itself. Which systems assume 4 players: the Flash lobby/HUD cards, spawn and entry points per area, AI partner slots, `cThinkPlHm*` partner logic, cutscene player placement, and the results screen (`aCampaignResult::vfunc_07` 0x0089FF30, which switches on a 0–4 value).
- **Plan:** after Steam co-op works with 4, run a 5-player test with `openSlot` patched and our crash logging on, then fix what breaks. This needs at least 5 real players, or a test build that lets one PC join twice (Steam allows only one instance per account; a dev build with Spacewar plus a second Steam account works).

## 4. Seam options

### A (recommended): our own `xlive.dll`

- Rename the dummy to `xlive_dummy.dll`. Our `xlive.dll` exports the same ordinals:
  - **network/session ordinals:** our code
  - **everything else:** forwarded to the dummy
  - Profile/save, content and protected-data ordinals stay exactly as they work today, so saves are not at risk.
- **Mapping:**
  | GFWL | Steam |
  |---|---|
  | XUserGetName / XUserGetXUID / sign-in state (5262/5263/5267...) | `ISteamUser` (persona name, SteamID as XUID) |
  | XNADDR / XNKID / XNKEY (XNetXnAddrToInAddr 57, XNetInAddrToXnAddr, XNetRegisterKey 55...) | Encode the 64-bit SteamID inside the 36-byte XNADDR; give each peer a fake IN_ADDR |
  | XSocketCreate/Bind/SendTo/RecvFrom (3/11/24/20...) on VDP port 3074 | `ISteamNetworkingMessages` SendMessageToUser / ReceiveMessagesOnChannel (UDP-like, NAT punch + Valve relay included). Keep the VDP header (game data + voice) intact |
  | XSessionCreate/Modify/Delete/JoinLocal/JoinRemote/LeaveRemote/Start/End/MigrateHost (5300...) | `ISteamMatchmaking` lobby: create, set lobby data (session props + XNKID), join, leave, change owner |
  | XSessionSearch(Ex)/SearchByID (5319/5320...) | `RequestLobbyList` filtered on our private tag + version, then game mode, episode, difficulty; results mapped to XSESSION_SEARCHRESULT |
  | XNetQosLookup/Listen/Release (70/69/72) | Fake QoS (latency from Steam ping location) |
  | XShowGameInviteUI / XInviteGetAcceptedInfo / XNotify invite accepted (5208/5315/651) | `ActivateGameOverlayInviteDialog`, `GameLobbyJoinRequested_t` callback → XN_LIVE_INVITE_ACCEPTED notification |
  | Rich presence (XUserSetContext/Property 5277/5276) | `SetRichPresence` with "connect" (status text is limited under Spacewar) |
  | Ranking / stats / storage / achievements | Return "not available". Skipped per the job |
- **Host authority:** unchanged. LP2's own model, where the session host is the game host and LP2's `migrateSessionHost` / `reselectSessionHost` handle migration, keeps running. The Steam lobby owner just follows the XSession host (`SetLobbyOwner` when LP2 migrates).
- **Why A:**
  - zero changes to the 30+ game-side `move*` state machines and the member protocol
  - quickest path to playing
  - all of it is our code ("own what we change")
  - also fixes System Link for LAN parties

### B: our own `NetworkSessionManagerSteam` (110-slot vtable) + `NetworkPeerSteam`

- Cleaner long-term, and needed if we ever drop GFWL semantics entirely (e.g. a Halo-style lobby hub, see `menu-direction.md`).
- But it re-implements ~23 state machines and LP2's management/custom message protocol (search, join answers, member info, drop notices, host migration).
- **Do it later, if at all.** Option A's lobby is enough for a Halo-style hub, because the hub can drive LP2's existing requests.

## 5. Risks

1. **VDP and voice:** LP2 packs game data and voice into VDP packets. The Steam transport must keep packet boundaries and the header layout. Voice can stay on XHV (forwarded), or use Steam voice later.
2. **XNADDR/XNKID semantics:** LP2 compares XNADDRs byte-wise (joinMember's "Reject already joined console"). The encoding must be stable per player.
3. **What the dummy already fakes** (sign-in, XUID, privileges): our layer must agree with it, e.g. the same XUID for the same player. Check which ordinals the dummy really implements before forwarding.
4. **Host migration and arbitration:** `moveMatchSession` waits for arbitration results (`XSessionArbitrationRegister`). That's for ranked; for co-op it must just return success with all members.
5. **NAT/QoS:** LP2 refuses some joins by NAT type (`natType` is logged in `addMemberSelf`, from XOnlineGetNatType 5324). Report "open" NAT, since Steam relays.
6. **Steam API in the process:** our layer loads `steam_api.dll` itself and initializes as Spacewar (`SteamAppId=480` set by our launcher, or `steam_appid.txt` next to the exe), separate from the LP2 install.
   - Friends must start the game before accepting an invite (as decided).
   - Lobby search filters on our private tag plus a version key.
   - Rich presence text is limited under Spacewar, but the "connect" key for join-from-friends-list still works.
7. **"No GFWL anywhere" (CLAUDE.md):** option A keeps LP2's *calls* into `xlive.dll`, but the DLL that answers them is ours and never talks to Live; the network ordinals all go to Steam. If WC reads the rule as "the dummy must go too", the non-network ordinals (sign-in, profile, content, protected data) get our own small implementations instead of forwarding, which is about +1 week. If WC wants no xlive-shaped interface at all, that's option B.
8. **More than 4 players:** campaign assumptions are unknown until tested (section 3).
9. **Testing:** needs a second PC or a second Steam account (Steam allows one instance per account).

## 6. Estimate and order

| Step | What | Time |
|---|---|---|
| 0 | Chris + a friend try System Link over LAN/VPN with today's dummy (no code) | 1 evening |
| 1 | `xlive.dll` proxy: forward all 5377 ordinals to the dummy, plus a log of every network call. Play offline unchanged; record which ordinals LP2 really uses in a session | 2–3 days |
| 2 | Transport: XNet/XSocket on `ISteamNetworkingMessages` (XNADDR = SteamID) | 1–2 weeks |
| 3 | Sessions: XSession* on Steam lobbies, search, join, invites, rich presence "connect" | 2–3 weeks |
| 4 | User/QoS/NAT fakes, error paths, host migration test | 3–5 days |
| 5 | Play tests with Chris and friends (2–4 players), fixes | 1–2 weeks |
| 6 | Stretch: 5–16-player co-op (openSlot patch, campaign fixes from crash logs) | 2–4 weeks |

**Total: ~5–8 weeks to 4-player Steam co-op; +2–4 weeks for more players.**
