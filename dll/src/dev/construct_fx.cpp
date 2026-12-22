// Construct's lights, effects and sound emitters (Forge8, 2026-12-22). See construct_fx.h and notes\construct.md
// "Round 8". Engine facts: notes\engine\resources.md (the cache table), effects.md (createEffect, the light line),
// rendering.md (uPointLight), sound.md (SE at a position).
#include "../lpc.h"
#include "construct_fx.h"
#include "../lp2_locks.h"
#include <algorithm>
#include <cstring>
#include <map>

namespace {

typedef unsigned char u8;

constexpr DWORD kPlanetResource = 0x018D0CCC;   // g_sPlanetResource (sResource)
constexpr DWORD kCacheTable = 0x4038;           // sResource: 4096 buckets x 4 cResource* (findCached 0x0049FFF0)
constexpr int kCacheSlots = 4096 * 4;
constexpr DWORD kGetResource = 0x0049FE10;      // sResource::getResource(dti, path, flags), thiscall RET 0xC
constexpr DWORD kRelease = 0x0049E4A0;          // sResource::releaseResource(res), thiscall RET 4
constexpr DWORD kEflGetDTI = 0x0067FA10;        // rEffectList::getDTI (mov eax, DTI; ret)
constexpr DWORD kSreqDti = 0x018E19F0;          // rSoundRequest::DTI
constexpr DWORD kEffectMgr = 0x018DE7F0;        // g_sPlanetEffectVFR
constexpr DWORD kCreateEffect = 0x008424A0;     // sPlanetEffectVFR::createEffect(efl, pos, euler, 0, loopFrame), RET 0x14
constexpr DWORD kSound = 0x0185289C;            // sPlanet2Sound*
constexpr DWORD kSePlayAt = 0x00577060;         // sSound: SE request at a position (res, req, owner, pos[4], 0, 0), RET 0x18
constexpr DWORD kSeStop = 0x005776E0;           // sSound: SE stop (res, req, owner, 1), RET 0x10
constexpr DWORD kPlanetUnit = 0x018D0CD0;       // g_sPlanetUnit
constexpr DWORD kAddToLine = 0x004A1900;        // sUnit::addUnitToLine(line, unit), thiscall RET 8
constexpr DWORD kPointLightNew = 0x00531F80;    // uPointLight::MyDTI::newInstance (no arguments; allocates 0x1E0)
constexpr int kLightLine = 0x3A;                // sPlanetEffectVFR vfunc 20 0x00843120: the effect lights' line

using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using CreateEffect_t = u8*(__fastcall*)(void* mgr, void* edx, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
using SePlayAt_t = void(__fastcall*)(void* snd, void* edx, void* res, int req, int owner, const float* pos, int a5, int a6);
using SeStop_t = void(__fastcall*)(void* snd, void* edx, void* res, int req, int owner, int flag);
using AddToLine_t = int(__fastcall*)(void* sunit, void* edx, unsigned line, void* unit);
using New_t = u8*(__cdecl*)();
using Kill_t = void(__fastcall*)(void* unit, void* edx);

template <class T> bool Rd(const void* p, T* out) { __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
template <class T> bool Wr(void* p, const T& v) { __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

void* MovEaxImm(DWORD fn) {   // a getDTI: B8 imm32 C3
    __try { const u8* q = (const u8*)fn; return q[0] == 0xB8 ? *(void**)(q + 1) : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* EflDti() { static void* d = MovEaxImm(kEflGetDTI); return d; }

// every resident resource of one class: (path, resource). Reads only; a slot another thread is changing is skipped
bool ReadPath(const u8* r, char path[65]) {
    __try { memcpy(path, r + 4, 64); path[64] = 0; return path[0] != 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadSlots(const u8* mgr, void** slots) {
    __try { memcpy(slots, mgr + kCacheTable, kCacheSlots * sizeof(void*)); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class F> void EachCached(void* dti, F f) {
    u8* mgr = nullptr;
    if (!dti || !Rd((const void*)kPlanetResource, &mgr) || !mgr) return;
    static void* slots[kCacheSlots];
    if (!ReadSlots(mgr, slots)) return;
    for (int k = 0; k < kCacheSlots; k++) {
        u8* r = (u8*)slots[k];
        void** vt = nullptr;
        void* getDti = nullptr;
        int refs = 0;
        if (!r || !Rd(r, &vt) || !vt || !Rd(&vt[4], &getDti) || MovEaxImm((DWORD)(uintptr_t)getDti) != dti) continue;
        if (!Rd(r + 0x44, &refs) || refs <= 0) continue;   // cResource mRefCount
        char path[65] = {};
        if (!ReadPath(r, path)) continue;   // cResource mPath (char[64])
        f(std::string(path), (void*)r);
    }
}

// the LP2 calls, each in a helper with no C++ objects (__try)
void* CallGet(void* mgr, void* dti, const char* path) {
    Lp2LockSnap snap;
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path, 0x80); }   // cache only: never loads
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Hold")) { return nullptr; }
}
void CallRelease(void* mgr, void* res) {
    Lp2LockSnap snap;
    __try { ((Release_t)kRelease)(mgr, nullptr, res); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Forget")) {}
}
u8* CallNewLight(u8* su, const float rgb[4], const float pos[4], float start, float end, int* fail) {
    u8* u = nullptr;
    Lp2LockSnap snap;
    __try {
        u = ((New_t)kPointLightNew)();
        if (!u) { *fail = 1; return nullptr; }
        memcpy(u + 0x40, rgb, 16);
        *(DWORD*)(u + 0x28) = 0xFFFFFFFF;   // every light group: characters, VS, objects AND the ground (LP2d 1-8: 0x2000
                                            // lights characters only; LP2's own lamps use 0x10000 / 0x80000010)
        memcpy(u + 0x1A0, pos, 16);
        *(float*)(u + 0x1D0) = start;
        *(float*)(u + 0x1D4) = end;
        if (!((AddToLine_t)kAddToLine)(su, nullptr, kLightLine, u)) { *fail = 2; return nullptr; }
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Light")) { *fail = 3; return nullptr; }
}
u8* CallEffect(u8* mgr, void* res, const float pos[4], const float rot[4]) {
    Lp2LockSnap snap;
    __try { return ((CreateEffect_t)kCreateEffect)(mgr, nullptr, res, pos, rot, 0, 0.f); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Effect")) { return nullptr; }
}
bool CallSound(u8* snd, void* res, int request, const float pos[4]) {
    Lp2LockSnap snap;
    __try { ((SePlayAt_t)kSePlayAt)(snd, nullptr, res, request, -1, pos, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Sound")) { return false; }
}
void CallSoundStop(u8* snd, void* res, int request) {
    Lp2LockSnap snap;
    __try { ((SeStop_t)kSeStop)(snd, nullptr, res, request, -1, 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:SoundStop")) {}
}
bool CallKill(void* unit) {
    Lp2LockSnap snap;
    __try { ((Kill_t)(*(void***)unit)[12])(unit, nullptr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_fx.cpp:Kill")) { return false; }
}

// our own references, one per path, given back when the map changes (ConstructFxForget)
std::map<std::string, void*> g_held;
std::string HeldKey(void* dti, const std::string& path) { return std::to_string((uintptr_t)dti) + "|" + path; }
void* Hold(void* dti, const std::string& path) {
    std::string key = HeldKey(dti, path);
    auto it = g_held.find(key);
    if (it != g_held.end()) return it->second;
    u8* mgr = nullptr;
    if (!dti || !Rd((const void*)kPlanetResource, &mgr) || !mgr) return nullptr;
    void* r = CallGet(mgr, dti, path.c_str());
    if (r) g_held[key] = r;   // a miss is not kept: the map may load it later
    return r;
}

struct Colour { const char* name; float rgb[3]; };
const Colour kColours[] = {
    {"Warm", {1.00f, 0.72f, 0.42f}}, {"White", {1.00f, 1.00f, 1.00f}}, {"Ice blue", {0.55f, 0.75f, 1.00f}},
    {"Thermal orange", {1.00f, 0.45f, 0.08f}}, {"Alarm red", {1.00f, 0.10f, 0.05f}}, {"Green", {0.25f, 1.00f, 0.35f}},
    {"Violet", {0.70f, 0.35f, 1.00f}},
};

}  // namespace

std::vector<std::string> ConstructFxEffects() {
    std::vector<std::string> v;
    EachCached(EflDti(), [&](const std::string& p, void*) { v.push_back(p); });
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
std::vector<std::string> ConstructFxBanks() {
    std::vector<std::string> v;
    EachCached((void*)kSreqDti, [&](const std::string& p, void*) { v.push_back(p); });
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
// rSoundRequest +0x60 = its SREQ v18 data: +8 request count, requests from +0x34, 0xA0 each: +0 u16 number,
// +0x15 byte 3D (notes\engine\sound.md; work\lp1-port\lp1_sound_fmt.py)
std::vector<ConstructFxReq> ConstructFxRequests(const std::string& bank) {
    std::vector<ConstructFxReq> v;
    void* r = Hold((void*)kSreqDti, bank);
    u8* d = nullptr;
    DWORD magic = 0, ver = 0;
    int n = 0;
    if (!r || !Rd((u8*)r + 0x60, &d) || !d || !Rd(d, &magic) || magic != 0x51455253 || !Rd(d + 4, &ver) || ver != 18 || !Rd(d + 8, &n)) return v;
    for (int k = 0; k < n && k < 4096; k++) {
        unsigned short num = 0;
        u8 pos = 0;
        if (!Rd(d + 0x34 + k * 0xA0, &num) || !Rd(d + 0x34 + k * 0xA0 + 0x15, &pos)) break;
        v.push_back({(int)num, pos != 0});
    }
    return v;
}

int ConstructFxColourCount() { return (int)(sizeof(kColours) / sizeof(kColours[0])); }
const char* ConstructFxColourName(int k) { return k >= 0 && k < ConstructFxColourCount() ? kColours[k].name : "?"; }

// uPointLight (uLight): +0x24 attr / flags, +0x28 mGroup, +0x2C mBalance, +0x40 mColor rgb (+0x4C 0); +0x1A0 mPos,
// +0x1D0 mStart, +0x1D4 mEnd (cm: full light inside mStart, none past mEnd), +0x1D8 mpParent (null: world position)
void* ConstructFxLight(const float pos[3], int colour, float bright, float range, std::string* why) {
    u8* su = nullptr;
    if (!Rd((const void*)kPlanetUnit, &su) || !su) { *why = "no unit manager"; return nullptr; }
    const Colour& c = kColours[(std::max)(0, (std::min)(ConstructFxColourCount() - 1, colour))];
    bright = (std::max)(0.05f, (std::min)(8.f, bright));
    range = (std::max)(100.f, (std::min)(5000.f, range));
    // x3: brightness 1 is about LP2's own lamps (their mColor runs 2..3; LP2d 1-8, Forge8)
    float k = bright * 3.f, rgb[4] = {c.rgb[0] * k, c.rgb[1] * k, c.rgb[2] * k, 0.f}, p[4] = {pos[0], pos[1], pos[2], 0.f};
    int fail = 0;
    u8* u = CallNewLight(su, rgb, p, range * 0.25f, range, &fail);
    if (!u) *why = fail == 1 ? "uPointLight newInstance returned null" : fail == 2 ? "not taken by the light line" : "light creation faulted (caught)";
    return u;
}

void* ConstructFxEffect(const std::string& path, const float pos[3], float yaw, std::string* why) {
    void* res = Hold(EflDti(), path);
    u8* mgr = nullptr;
    if (!res) { *why = "this map has no effect " + path + " loaded"; return nullptr; }
    if (!Rd((const void*)kEffectMgr, &mgr) || !mgr) { *why = "no effect manager"; return nullptr; }
    float p[4] = {pos[0], pos[1], pos[2], 0.f}, rot[4] = {0.f, yaw * 3.14159265f / 180.f, 0.f, 0.f};
    u8* fx = CallEffect(mgr, res, p, rot);
    if (!fx) *why = "the effect manager made nothing (pool full?)";
    return fx;
}

bool ConstructFxSound(const std::string& bank, int request, const float pos[3], std::string* why) {
    void* res = Hold((void*)kSreqDti, bank);
    u8* snd = nullptr;
    if (!res) { *why = "this map has no sound bank " + bank + " loaded"; return false; }
    if (!Rd((const void*)kSound, &snd) || !snd) { *why = "no sound system"; return false; }
    float p[4] = {pos[0], pos[1], pos[2], 0.f};
    if (CallSound(snd, res, request, p)) return true;
    *why = "sound request faulted (caught)";
    return false;
}
void ConstructFxSoundStop(const std::string& bank, int request) {
    auto it = g_held.find(HeldKey((void*)kSreqDti, bank));
    u8* snd = nullptr;
    if (it == g_held.end() || !Rd((const void*)kSound, &snd) || !snd) return;
    CallSoundStop(snd, it->second, request);
}

bool ConstructFxKill(void* unit) {
    return unit && CallKill(unit);
}

void ConstructFxForget() {
    u8* mgr = nullptr;
    if (Rd((const void*)kPlanetResource, &mgr) && mgr)
        for (auto& h : g_held) CallRelease(mgr, h.second);
    g_held.clear();
}
