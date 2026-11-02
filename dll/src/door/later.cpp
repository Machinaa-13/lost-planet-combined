// Dev door: the parts planned but not built yet (job 08 scope trim, 2026-11-02). Plans: notes\door.md
// "Not built yet". Each answers with a clear "not built" so agents know to use the fallback.
#include "door_internal.h"

namespace door {

static Json NotBuilt(const char* what) {
    Json j = Json::Object();
    j["ok"] = false;
    j["error"] = std::string(what) + " is not built yet (notes\\door.md, 'Not built yet')";
    return j;
}

Json WatchStart(const std::string&, const Json&, std::string* why) {
    *why = "watch (call recorder) is not built yet (notes\\door.md, 'Not built yet')";
    return Json();
}
Json WatchList() { return Json::Array(); }
Json WatchStop(int) { return NotBuilt("watch"); }
void WatchSafePoint() {}

Json ModuleStatus() {
    Json j = Json::Object();
    j["split"] = false;
    j["note"] = "single dinput8.dll build: no lpc_game.dll to reload (notes\\door.md, 'Not built yet')";
    return j;
}
Json ModuleReload(const std::string&, const std::string&, std::string* why) {
    *why = "reload-module needs the host / lpc_game.dll split, which is not built yet (notes\\door.md)";
    return Json();
}

}  // namespace door

// crash.cpp: a fault inside a module call would resume in the original function (split build only)
bool ModuleFaultRecover(EXCEPTION_POINTERS*) { return false; }
