WC: Re-read `CLAUDE.md` first. It changed a lot: job 05 results, the pace rule, network seam decision, mouse/keyboard feel rules, personal vs host settings, menu direction, new V1/V2 items, and the rewrite track.

Review of job 05

Accepted, and impressive: LP1 Stage112 playable in LP2 with collision, scenery, Havok floor, partner AI and LP1 lighting, in one evening. The pace log is exactly what WC needed; the rule "format work = hours to a day" is now in CLAUDE.md. The Steamworks plan is thorough.

Answers to the plan's open questions:

* Seam: option A, our own `xlive.dll`. Network/session ordinals go to Steam; everything else forwards to the renamed dummy for now. That satisfies "no GFWL anywhere" (nothing talks to Live). Replacing the dummy's non-network ordinals is later polish.
* Spacewar stays. Private lobby tag + version key.
* Versus stays in the menu (Chris's approved layout). It rides on the same Steam work; no separate versus balancing in this job.

Job 06

Five tracks. Use teammates. Tracks A, B and E need the LP2 Ghidra project, so take turns or read the exe directly. Backups first, resumable, commit per step. Estimate in hours/days per the pace rule, and log estimate vs actual in `notes\pace-log.md`.

Track A (main): Steam co-op

Goal: Chris and a friend in the same LP2 chapter over Steam, invited through the friends list. Follow `steamworks-plan.md` steps 1–5:

1. `xlive.dll` proxy forwarding everything to the renamed dummy, with a log of every network ordinal LP2 actually calls in offline play, System Link create, and System Link search. Offline play must be unchanged.
2. Transport: XNet/XSocket on `ISteamNetworkingMessages` (XNADDR encodes the SteamID, stable per player). Keep VDP packet boundaries and header.
3. Sessions: XSession* on Steam lobbies (private tag + version key), search, join, invites (overlay invite dialog, `GameLobbyJoinRequested_t` → invite-accepted notification), rich presence "connect".
4. QoS/NAT/user fakes (report open NAT, arbitration succeeds), error paths, host leaving.
5. One-PC test path, before needing friends: find a way to run two game instances on this PC talking to each other: System Link over loopback through our `xlive.dll` mapping XSocket onto Winsock, or a Steam dev setup with a second account. Report which works. This is what lets you iterate without waiting on Chris's friends.

* Checklist for Chris: (a) a two-instance test on his own PC, (b) the real test with a friend: what each person starts, how to invite, what success looks like.
* Note for later, don't build now: the network layer and player arrays already hold 16; the "more than 4" work is `openSlot` plus campaign code.

Track B: mouse and camera feel

Goal: mouse and keyboard feel like a native modern PC shooter. Chris's complaints after playing: a slight dead zone, a "shake" when turning, and the 90° quick-turn spinning absurdly fast.

1. Raw mouse input: Windows Raw Input deltas straight into the camera, bypassing `sPlanetPad`'s mouse-to-stick conversion (`mIsMouse2StickNative`). No dead zone, no acceleration, 1:1. Separate sensitivity for on foot, aiming and VS (`LPC.ini` for now).
2. Dead zone / reticle: find out what `uCtrlCamera` `SightMargin` does. Default: locked-center reticle, the camera turns the moment the mouse moves. Keep the original free reticle as an option.
3. Turn shake: motion blur forced off by default (`LPC.ini`, applied everywhere including cutscenes). Then check with Chris whether the shake is gone. If not, find the cause (camera lag/smoothing in `SightControl`, frame pacing) and add a setting.
4. Quick-turn: confirm it's frame-rate dependent (the game runs well above 60 fps here). Fix it to run on real time, unbind it on mouse/keyboard by default, keep it on controller.
5. Frame-rate audit: list other systems that move a fixed amount per frame instead of per second (camera, animation, physics, effects, UI), with what breaks above 60 fps. Fix the ones Chris will notice; list the rest.
6. Checklist for Chris, including blur on/off and old vs new mouse feel.

Track C (small): memory ceiling

1. Check whether `LP2DX11.exe` (our unwrapped copy) has the Large Address Aware flag. If not, set it on our copy in `game\LP2` only, and record it in the install/uninstall scripts.
2. Measure peak memory: LP2 chapter 1-01, and the LP1 Stage112 test with the full redirect table. Report headroom against 2 GB and 4 GB.

Track D: LP1 stages, round two

1. Settle the open items from `lp1-map-test.md` §10: the 1-14 `CreateInputLayout` crash (three-way test), redirect scene scoping (`RedirectScene=`), and the 0x80 → 0x01 reference leak theory.
2. Convert the rest of Mission05's stages (s211 → s112 → s113) so one whole LP1 mission's maps are walkable and visible. Note every new material type or vertex format that appears.
3. Wire LP1's PDA map image into LP2's radar/minimap if it's quick (it was blank in Chris's screenshots).
4. Update the estimate for all 37 stages using the pace rule.

Track E: rewrite-track groundwork (no big rebuilds yet)

1. "% owned" metric: extend `work\rebuild\tracker.csv` to cover all ~41,000 game functions, with a one-line summary script (owned / verified / total, by subsystem). Report today's number.
2. Havok survey, to size a Jolt replacement: every place game code calls Havok, grouped by use (projectiles, ragdolls, debris/props, area world, vehicles). Answer the open question: does Vital Suit movement use Havok vehicle classes or `cScrAdj`?
3. Write it up in `notes\rewrite-track.md`. No rebuilding in this track.

Reports

* Track A: `notes\steam-coop.md`
* Track B: `notes\mouse-camera-feel.md`
* Track C: a section in `notes\first-dll.md`
* Track D: append to `notes\lp1-map-test.md`
* Track E: `notes\rewrite-track.md`
* `notes\pace-log.md`: updated
* A short summary for Chris with all checklists in one place
