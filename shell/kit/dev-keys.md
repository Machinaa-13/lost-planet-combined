# Dev keys and dev tools (cheat sheet)

All of these are on in this kit (`LPC.ini [Dev] Enabled=1`, `Overlay=1`, `Door=1`). `LPC.ini` is in the game folder
(`<install folder>\game\LPC.ini`).

## Keys

| Key | What |
|---|---|
| **F11** | Developer overlay: **Load a level** (any LP1 stage or LP2 chapter, 1-2 s from gameplay), fly / speed, FOV, position, cheats (god mode, infinite T-ENG, give weapon, spawn a Vital Suit or enemy). While it is open the game gets no input. Key: `[Dev] OverlayKey` (virtual-key code, default `0x7A`) |
| **F5** | Fly on / off: W/S/A/D move, Space up, Ctrl down, Shift faster. No fall death while flying |
| **F6** | Speed x1 / x2 / x4 / x8 |
| **F12** | Screenshot (game frame, full resolution) to `game\shots\`; `LPC.log` gets a `shot:` line with stage, scene and position |
| **F9** | Bug report: screenshot with and without our UI, a state dump and a note box, to `game\reports\<time>\` |
| **F8** | Photo mode |
| **F1** | Emote wheel (`[Controls] EmoteWheelKey`) |
| **Esc** | Pause menu (restart checkpoint / mission, settings, quit) |

## LPC.warp: load a level from a script

Write one line into `game\LPC.warp`; the game runs it within 0.5 s and deletes the file (`[Dev] Enabled=1`):

| Line | Loads |
|---|---|
| `lp1 104` | LP1 stage s104 (stage numbers: `game\nativePC\lpc\stages.txt`) |
| `lp2 3 1` | LP2 episode 3, chapter 1 (`aArea_3_01`) |
| `table redirect_x.txt` | any LP1 table under `nativePC\lpc` |
| `reload` | the last level again |
| `direct 1 8` | from the title straight into the borrowed LP2 area with the current LP1 table, skipping the menus (waits until the boot is done) |

From gameplay a load takes 1-2 s. With the dev door on, `LPC.warp` lines go through the door's queue (logged).

## Quick start

- `[Dev] QuickStart=1`: every launch boots straight into a level (offline, the LP1 table in `[LP1Test] Redirect`, cut-scenes skipped). The overlay's Quick start section has "Go from the title" and "Restart into it".
- `[Dev] SkipCutscenes=1`: skip LP2's `aEvent` / opening cut-scenes always.

## Dev door (scripts)

A local-only named pipe (`\\.\pipe\lpc-door-<game folder name>`, same PC and Windows user only) to read and change the
running game: read state, write live values (undo-able), warp, teleport, screenshots, record a function's calls.
Client: `dev\door.py` (Python 3, standard library; the kit's own Python works):

```
<kit>\python\python.exe <kit>\dev\door.py list
<kit>\python\python.exe <kit>\dev\door.py --instance game --agent me read player
<kit>\python\python.exe <kit>\dev\door.py --instance game --agent me warp lp1 104
<kit>\python\python.exe <kit>\dev\door.py --instance game --agent me shot
```

The instance is the game folder's name (`game` with the default install). Every answer is one JSON object; exit code
0 = ok, 1 = refused / failed, 2 = no door open. Full manual: `docs\door.md` (written for our team: paths like
`game\LP2<x>` and `work\door\door.py` mean your game folder and `dev\door.py`). Level loading: `docs\warp.md`.

`[Dev] Door=0` turns it off.
