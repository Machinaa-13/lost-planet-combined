# Making the hybrid seamless (Chris, 2026-10-30, for WC)

Chris: "if the full rewrite is gone we might as well make this as seamless as possible if it's hybrid". After dropping the standalone rewrite, he wants the hybrid to feel like one finished game, not a mod setup. What that means in practice (Claude Code's proposal):

## For each player (Chris and friends)

| Today | Seamless |
|---|---|
| A manually made test copy of LP2 with an unwrapped exe swapped in, a `dinput8.dll` dropped in, `LPC.ini` edited by hand | **One installer/launcher** (`LostPlanetCombined.exe`). It finds both games through Steam's `libraryfolders.vdf` and checks their versions. It builds its own private runtime folder from the player's own copies, including unwrapping that player's own exe with Steamless, so nothing is distributed and nothing is written to the Steam folders. It starts the game with our DLL injected. |
| Settings in `LPC.ini` | All settings in our in-game menus; the ini stays only for developer switches |
| LP1 content converted by our scripts | The launcher converts LP1 content from the player's own LP1 copy on first run (with a progress bar), and again only when something changes |
| GFWL dummy `xlive.dll` from the internet | **Our own `xlive.dll`, fully ours** (network ordinals on Steam; sign-in/profile/content handled by us), so there's no third-party dummy and no GFWL anything (matches the CLAUDE.md rule) |
| Updates by hand | The launcher updates our files (we share builds privately within the group) |

**Chris (2026-10-30): "the executable for Lost Planet Combined, it will just be that UI".**
- `LostPlanetCombined.exe` has no launcher window of its own.
- Starting it goes straight to our title screen: LP1/LP2 title video, logo at the correct aspect, blurred sides (see `menu-direction.md`).
- First-run setup happens inside that same UI: finding both games, unwrapping the player's own exe, converting LP1 content with a progress bar. So do settings and updates.

## Steam: the one real decision

"Seamless" changes the Spacewar trade-off:

| | Spacewar (480), current decision | LP2's own AppID (45750) |
|---|---|---|
| Friends list shows | "Spacewar" | "Lost Planet 2" |
| Accept an invite while the game is closed | Launches Spacewar, not our game. You must start the game first (the current rule) | Steam launches LP2. If each player sets LP2's **Launch Options** in Steam to our launcher (a Steam setting, nothing written to the Steam folder), the invite cold-starts Lost Planet Combined and joins the lobby |
| Start from Steam library | Needs a "non-Steam game" shortcut | The normal "Play" button on Lost Planet 2 |
| Steam overlay, invites, P2P/relay | Work | Work |
| Lobby isolation | Private tag needed | Private tag + version key still used. Real LP2 players can't see our lobbies, because the untouched game doesn't use Steam lobbies |
| Requirement | Everyone has Spacewar | Everyone owns LP2 (needed anyway for the files) |

Claude Code recommended LP2's own AppID with the launch-option trick (invites cold-start the game, the Play button works).

**Chris's answer (2026-10-30): keep Spacewar.** The CLAUDE.md decision stands: Spacewar (480), a private lobby tag, and the rule to start the game before accepting invites. Everything else on this page still applies. The launcher can add itself to Steam as a non-Steam game shortcut so it starts from the library.
