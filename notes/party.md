# Party: characters and partner catch-up (2026-10-31)

Code: `work\dll\src\party.cpp`. Chris asked for it after partners got stranded in s104's canyons.

## Where the characters are

- `sPlanetUnit` (g `0x018D0CD0`) keeps its move lines at +0x20, 0x18 bytes each: vtable, name, id, first unit (+0xC), last unit (+0x10), delta time. Names include RESERVED_00, EVENT_SCHEDULER, PL_CTRL (12), **PL_CHAR (13)**, PL_PILOT (15), CAM_CTRL, CONTROL (22), **CHARACTER (23)**, OBJECT0/1, SCR, WEAPON, EQUIP_WEAPON, SHELL and EFFECT0–3.
- `cUnit`: next at +0xC, previous at +0x10; flags at +4, where `(flags >> 3) & 0x3F` = move line. `uCoord::mPos` at +0x30, in cm, y up.
- **PL_CHAR** = the party: you (`uHm22`) and the AI partners (`uHm27`). **CHARACTER** = everyone else (s104: 24 LP1 Akrid).
- Each party character is driven by a `uCtrlPlayer` (0x180 bytes) on PL_CTRL, with the character at +0x40. Yours is the one the camera follows: `uCtrlCamera::mpModel` (+0x200). Only yours has the depth-of-field filter at +0x134. No AI flag found yet.
- `sGameManager::mpPlayer[16]` (+0x28) are per-player records 0x900 bytes apart, not characters. The F1 table read them before; it now reads PL_CHAR.

## Catch-up

`LPC.ini [Coop] PartnerCatchUp=1` (default on), `CatchUpDistance=40` (m).

- Your position is sampled every 0.25 s. It's kept on a 64-entry trail only after two steady samples in a row (height change < 10 cm), so trail spots are places you stood on.
- A partner gets moved when it is more than 40 m away, more than ~55° off the camera direction, and wasn't moved in the last 5 s.
  - It goes to the newest trail spot 3–25 m from you that is at least 1 s old. Partners moved together get different spots.
  - If you stood still, it goes to your own spot, with 0.6 m steps between partners.
- **Fall guard:** if a moved partner drops more than 8 m within 3 s, it is put back exactly on the trail spot (once).
- **Skipped:** while flying (F5), in cutscenes, and online (`g 0x01852144 +0x20` bit 1), since we can't yet tell AI from remote humans.
- Each move is logged: `party: catch-up uHm27 83 m away, (...) -> (...)`.

**Tested on s211:** flew 75–84 m away and landed. All three partners were moved next to me within a few seconds and stayed on the ground. The first version used 1.8 m sideways offsets, and one partner landed inside a rock and fell 110 m; that's why the current version uses separate trail spots and the fall guard.

**Not done:**
- partners in a VS (do they move to PL_PILOT?)
- downed partners
- an AI flag for co-op
