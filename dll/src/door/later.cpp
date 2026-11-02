// Dev door: module commands in the single dinput8.dll build (no lpc_game.dll). The split build (build.bat <out>
// split) gets the real ones from module\modhost.cpp. notes\door.md "Hot-swappable module".
#ifndef LPC_SPLIT_HOST
#include "door_internal.h"

namespace door {

Json ModuleStatus() {
    Json j = Json::Object();
    j["split"] = false;
    j["note"] = "single dinput8.dll build: no lpc_game.dll to reload (build.bat <out> split makes one)";
    return j;
}
Json ModuleReload(const std::string&, const std::string&, std::string* why) {
    *why = "this copy runs the single dinput8.dll build: reload-module needs the split build (build.bat <out> split)";
    return Json();
}

}  // namespace door

// crash.cpp: a fault inside a module call resumes in the original function (split build only)
bool ModuleFaultRecover(EXCEPTION_POINTERS*) { return false; }
void* HostSlotTrampoline(void*) { return nullptr; }  // watch.cpp: no host-owned hooks in the single build
#endif
