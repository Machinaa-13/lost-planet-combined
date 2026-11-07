// Who killed you (Obit, 2026-11-06). Chris: "when getting killed by an enemy, even a regular one, it doesn't specify
// what enemy it is". LP2's kill notices name enemies only by category ("Enemy Akrid killed CK", MsgBattle 189-191).
// We record every player character's death in LP2's own death record (cThink 0x00912590) with the unit that dealt
// the killing hit, and put the real name into LP2's notice ("Dongo killed CK"); deaths LP2 posts no notice for (a fall,
// the environment) get one of ours in the same style. Notes: notes\engine\hud-flash.md "Who killed you".
// Switch: LPC.ini [UI] KillerNames=1 (default 1; 0 = LP2's notices unchanged).
#pragma once
#include <cstddef>

void ObitInstall();     // ui_hud.cpp HudInstall (before its NewHud early-out): hooks 0x00912590
// LP2 notice HTML (uMessage2 createMessage style 259, game thread) -> the same notice with LP2's generic killer label
// replaced by the real killer, or the whole line for a fall / own grenade. false = leave it as it is.
bool ObitRewriteNotice(const char* html, char* out, size_t cap);
// Present thread, every HUD frame: samples the players' heights (fall detection). Returns a notice of our own (LP2
// notice HTML) for a player death LP2 posted no notice for within 1 s, else nullptr.
const char* ObitFrame();
// The last few deaths as text for the door / tests ("CK|Dongo|enemy|uAk09|0x03090000"), newest first, '\n' separated.
int ObitRecent(char* out, size_t cap);
