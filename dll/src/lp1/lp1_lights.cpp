// LP1 lighting and look at run time (Lumen2, 2026-11-03). notes\lp1-look.md "s223 lighting and effects (Lumen2)".
// Door: lights units <class>      live units of a class (address, move line) for raw reads / writes
#include "../door/door_internal.h"
#include "../lpc.h"
#include <string>
#include <vector>

namespace {

uint8_t* LineFirst(int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        return su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
uint8_t* NextUnit(uint8_t* u) {
    __try { return *(uint8_t**)(u + 0xC); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
const char* UnitClass(uint8_t* obj) {
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
}

}  // namespace

// every live unit of a class (all move lines); class "" = all
void Lp1LightsFind(const char* cls, std::vector<std::pair<uint8_t*, int>>& out) {
    for (int line = 0; line < 64; line++)
        for (uint8_t* u = LineFirst(line); u; u = NextUnit(u))
            if (!cls || !*cls || !_stricmp(UnitClass(u), cls)) out.push_back({u, line});
}

namespace door {

Json LightsCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    if (sub == "units") {
        std::vector<std::pair<uint8_t*, int>> us;
        Lp1LightsFind(arg(1).c_str(), us);
        Json j = Json::Object(); j["ok"] = true;
        Json a = Json::Array();
        for (auto& [u, line] : us) {
            char b[96];
            _snprintf_s(b, _TRUNCATE, "0x%08X line %d %s", (unsigned)(uintptr_t)u, line, UnitClass(u));
            a.push(Json(b));
        }
        j["units"] = a;
        return j;
    }
    Json e = Json::Object(); e["ok"] = false; e["error"] = "lights units <class>";
    return e;
}

}  // namespace door
