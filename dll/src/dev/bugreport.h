// One-key bug report (Report, 2026-11-29; Chris is the only player: his feedback should reach the team with everything
// needed, not a screenshot without the HUD and a guess from LPC.log). [Dev] ReportKey (VK code, default 0x78 = F9;
// Settings > KEYBINDS "BUG REPORT"; [Dev] Report=0 turns it off) writes
//   game\<copy>\reports\<yyyymmdd-hhmmss>_<stage>\
//     shot_ui.png     the full frame after our HUD / menus drew (what Chris saw)
//     shot_game.png   the same frame before our UI drew (the game's own picture)
//     report.txt      time, build, stage / area / checkpoint / flags, position, facing, camera, act / motion, VS /
//                     cut-scene / menu, partners, key settings, fps, the note
//     state.json      the raw door reads report.txt is made from
//     lpc_log.txt     the last 60 s of LPC.log
//     events.jsonl    the last 30 s of the door's event ring (sounds, zones, flags, units ...; empty with [Dev] Door=0)
//     settings.ini    a copy of LPC.ini
//     note.txt        the one line typed into the note box (Enter saves, Esc skips), when there is one
// then shows "Report saved" (corner notice). Render thread: two GPU copies at the key press and a non-blocking readback
// a frame or two later; everything else runs on a worker thread. Lead side: work\tools\reports.py.
// Door: `report [key]` (as the key), `report type <text>`, `report enter|esc`, `report status`, `report now [note]`.
// Notes: notes\dev-overlay.md "Bug report key (F9)", notes\how-to-report-a-bug.md.
#pragma once
#include <windows.h>
#include <string>

struct IDXGISwapChain;

void BugReportInstall();                          // main.cpp Init(), after ShotInstall
void BugReportSetKey(int vk);                     // ui\ui_keys.cpp KEYBINDS page (live)
int BugReportKey();
void BugReportPresentBefore(IDXGISwapChain* sc);  // overlay.cpp hkPresent, before our UI draws: key, game-frame copy
void BugReportPresentAfter(IDXGISwapChain* sc);   // overlay.cpp hkPresent, after it drew: full-frame copy, note box
void BugReportNoteDone(const std::string& text, bool saved);  // ui\ui_bugnote.cpp: the box closed (saved = Enter)
