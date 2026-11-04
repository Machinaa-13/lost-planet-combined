// The dev room (Lab, 2026-11-03): our own test level (work\lp1-port\dev_room.py -> nativePC\lpc\dev\, loaded like an
// LP1 stage on aArea_1_08 through lpc\redirect_devlight_<preset>.txt;lpc\redirect_dev.txt) plus the door commands
// that go with it: dev room|light|pose|stand|clear|time|weapon|status, party off|on|status, spawn <class> <pad|here>.
// Notes: notes\dev-room.md. Dev builds only (door commands; [Dev] Enabled=1 for spawning / weapons).
#pragma once
#include <string>
#include <vector>

// "lpc\redirect_devlight_<preset>.txt;lpc\redirect_dev.txt" (preset "" = the last one / [Dev] DevRoomLight / neutral)
std::string DevRoomTables(const std::string& preset);
bool DevRoomExists();                                         // lpc\redirect_dev.txt is there
bool DevRoomActive();                                         // the loaded tables are the dev room's
bool DevRoomWarp(const std::string& preset, std::string* why);  // queue the load (Warp API); any thread
// a named pad (lpc\dev\devroom.txt: stand, hm1, ak1, arena, vs1..3, range10/25/50/100, ...) -> centimetres
bool DevRoomPad(const std::string& name, float xyz[3]);
void DevRoomNoteSpawn(void* unit, void* ctrl);                // door spawn: remembered for 'dev clear'
void DevRoomFrame();                                          // game thread, start of the sPlanetArea update
bool DevRoomPartyOff();                                       // party off is in force (sticky across loads)

namespace door { struct Json; Json DevRoomCommand(const std::string& cmd, const std::vector<std::string>& args, const std::string& agent); }
