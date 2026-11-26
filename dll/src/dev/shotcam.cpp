// Chapter-shot tools (Lens, 2026-11-02) for clean screenshots through the dev door:
//   door write shot.hideHud 1        every uFlash::vfunc_09 draw (0x0077B770) is skipped: HUD, reticle, subtitles
//   door write shot.hideParty 1      partners (PL_CHAR line 13 of sPlanetUnit, see party.cpp) are put next to your
//                                    character every frame, so hiding yourself (fly + teleport out of frame) hides
//                                    them too
// The camera: devreecam.cpp (door `freecam on|off|pose|read`). Dev builds only (fields live in the door).
#include "../lpc.h"
#include "shotcam.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <map>
#include <string>

ShotCam g_shotCam;

bool ShotHideHud() { return g_shotCam.hideHud != 0; }

void ShotCamFrame(void* ctrlCamera) {
    if (!g_shotCam.hideParty || !ctrlCamera) return;
    __try {
        uint8_t* me = *(uint8_t**)((uint8_t*)ctrlCamera + 0x200);
        uint8_t* su = *(uint8_t**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        uint8_t* u = (me && su) ? *(uint8_t**)(su + 0x20 + 13 * 0x18 + 0xC) : nullptr;
        for (int n = 0; u && n < 32; n++, u = *(uint8_t**)(u + 0xC)) {
            if (u == me) continue;
            float* mp = (float*)(me + 0x30);
            float* up = (float*)(u + 0x30);
            up[0] = mp[0] + 60.f * (n + 1); up[1] = mp[1]; up[2] = mp[2];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_shotCam.hideParty = 0;
    }
}

// ---------------------------------------------------------------- unit list and per-class draw switch (Lens 2026-11-02)
// sPlanetUnit (g 0x018D0CD0): move lines at +0x20, 0x18 bytes each, first unit at +0xC, next unit at +0xC (party.cpp).
// Class name: getDTI = vtable slot 4, MtDTI name at +4. Draw = vtable slot 9 (uFlash::vfunc_09 is the Flash draw,
// RET 4; uEffect::vfunc_09 builds the particle vertices). ShotHideClass swaps slot 9 of that class's vtable for a
// stub that skips the draw while the class is hidden; the stub looks the original up by the object's vtable.
static const char* UnitClass(uint8_t* obj) {
    Lp2LockSnap lp2snap39;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap39, "shotcam.cpp:39")) { return "?"; }
}

static uint8_t* LineFirst(int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;
        return su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
static uint8_t* NextUnit(uint8_t* u) {
    __try { return *(uint8_t**)(u + 0xC); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
static void** VTable(uint8_t* u) {
    __try { return *(void***)u; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

std::string ShotListUnits() {
    std::string out;
    for (int line = 0; line < 64; line++) {
        uint8_t* u = LineFirst(line);
        if (!u) continue;
        std::map<std::string, int> counts;
        for (int n = 0; u && n < 4096; n++, u = NextUnit(u)) counts[UnitClass(u)]++;
        char b[32];
        _snprintf_s(b, _TRUNCATE, "%d:", line);
        out += b;
        for (auto& [k, c] : counts) { _snprintf_s(b, _TRUNCATE, " %d", c); out += " " + k + b; }
        out += '\n';
    }
    return out;
}

struct Hidden { void** vtable; void* original; bool hidden; bool autoHidden; char name[64]; };  // autoHidden: Horizon (lp1_weather.cpp)
static Hidden g_hidden[16];
static int g_hiddenCount;

using Draw_t = void(__fastcall*)(void*, void*, void*);
static void __fastcall hkClassDraw(void* self, void* edx, void* arg) {
    void** vt = *(void***)self;
    for (int i = 0; i < g_hiddenCount; i++)
        if (g_hidden[i].vtable == vt) {
            if (!g_hidden[i].hidden && !g_hidden[i].autoHidden) ((Draw_t)g_hidden[i].original)(self, edx, arg);
            return;
        }
}

// game thread (door job). Finds a live unit of that class to get its vtable; false + why if none
static bool HideClass(const char* cls, bool hide, bool automatic, std::string* why) {
    for (int i = 0; i < g_hiddenCount; i++)
        if (!_stricmp(g_hidden[i].name, cls)) { (automatic ? g_hidden[i].autoHidden : g_hidden[i].hidden) = hide; return true; }
    if (!hide) return true;
    if (g_hiddenCount >= 16) { *why = "too many classes"; return false; }
    void** vt = nullptr;
    for (int line = 0; line < 64 && !vt; line++)
        for (uint8_t* u = LineFirst(line); u; u = NextUnit(u))
            if (!_stricmp(UnitClass(u), cls)) { vt = VTable(u); break; }
    if (!vt) { *why = std::string("no live unit of class ") + cls; return false; }
    Hidden& h = g_hidden[g_hiddenCount];
    h.vtable = vt;
    h.original = vt[9];
    h.hidden = !automatic;
    h.autoHidden = automatic;
    strncpy_s(h.name, cls, _TRUNCATE);
    DWORD old;
    if (!VirtualProtect(&vt[9], 4, PAGE_READWRITE, &old)) { *why = "VirtualProtect failed"; return false; }
    g_hiddenCount++;  // visible to the stub before the slot points at it
    vt[9] = (void*)hkClassDraw;
    VirtualProtect(&vt[9], 4, old, &old);
    Log("shot: draw of %s (vtable %p, slot 9 %p) now switchable", cls, vt, h.original);
    return true;
}

bool ShotHideClass(const char* cls, bool hide, std::string* why) { return HideClass(cls, hide, false, why); }
// Horizon 2026-11-02: a second, independent hide flag for automatic switches (LP1 stage weather zones, lp1_weather.cpp);
// the draw is skipped while either flag is set, so the door / photo mode switch (the user's) still wins
bool ShotAutoHideClass(const char* cls, bool hide, std::string* why) { return HideClass(cls, hide, true, why); }

bool ShotClassHidden(const char* cls) {
    for (int i = 0; i < g_hiddenCount; i++)
        if (!_stricmp(g_hidden[i].name, cls)) return g_hidden[i].hidden;
    return false;
}
