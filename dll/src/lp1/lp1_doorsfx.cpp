// LP1 door sounds in s223 (Gait 2026-11-08; Chris: "doors in mission 0 - the scripting"). Header: lp1_doorsfx.h.
// Notes: notes\lp1-missions.md "s223 doors and NPC facing (Gait, 2026-11-08)", notes\engine\lp1.md "Doors (Gait)".
//
// LP2's own uOm8317 (uOm8317::vfunc_53 0x00D0CE60, __thiscall, no args, plain RET) is LP1's door update (LP1 uOm8317
// slot 53 0x0087CF70) step for step, minus LP1's sound and light calls (the "port left out the calls" trap of
// notes\engine\lp1.md). LP1 plays, on the door unit, its SE bank OM\OM_8317 (sSe = 0x009AE9F0(0)):
//   * request 12 (the motor) when a motion starts (0x0068D550 + 0x0068BFA0), stopped (0x0068C070) when it ends;
//   * request 13 (the end clunk) when the door is fully open / shut (0x0068D550, request 0xD).
// Every s223 mode does that: mode 0 (opens on [6] bit ud[1], closes when it clears), mode 1 (starts raised 5 m, slams
// down behind you, or shut at once on [5] 0x100 = 13/23 without a sound), mode 4 (opens on [6] bit ud[1], closes on
// [6] 0x8000 / once you are 23 m away behind it). We watch each door's motion (joint 0's local height for modes 0 / 4,
// mPos.y - mInitPos.y for mode 1) around LP2's update and play LP1's requests from our converted bank
// (lpc\voice\OM_8317, work\lp1-port\lp1_doorsfx.py): 12 when it starts moving, 13 when it stops (the bank's own
// request group: 13 ends 12 as LP1's stop does). LP2's SE requests here are 2D (lp1_voice.py's SE template), so a
// door further than [LP1Test] DoorSfxRange (40 m) from your character stays quiet (LP1's 3D fall-off).
// The end gate uOm8318 is Hatch's stand-in (lp1_doors.cpp: hidden 1.5 s after the trigger, then 13/8). LP1 (uOm8318
// update 0x0087BAA0 mode 1) starts the rise then with OM_8318 request 12 and plays 13 at the top (500 cm at 30 cm per
// 1/30 s: 0.55 s) together with [5] 0x800000 (13/8); we play the same two when 13/8 comes.
// Switch: [LP1Test] DoorSfx=1 (0 = silent doors, as before).
#include "../lpc.h"
#include "mission.h"
#include "lp1_doorsfx.h"
#include "lp1_doors.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

namespace {

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound* (lp1_voice.cpp)
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using SePlay_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5);    // RET 0x14
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);          // RET 0x10
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const SePlay_t SePlay = (SePlay_t)0x00577010;
const SeStop_t SeStop = (SeStop_t)0x005776E0;
// Sound 2026-11-24 (s223-AU06): LP1 plays the door sounds AT the door (LP1 0x0047D070, its "request at a position");
// LP2's own is sSound 0x00577060 (thiscall res, request, owner, const float pos[4], a, b; RET 0x18; queue type 1
// sub 1, the position copied). With the positional banks of work\lp1-port\lp1_se3d.py (lpc\voice\sound\OM_8317P /
// OM_8318P: 3D requests) a door is heard where it is and fades with distance as LP1's; without them, the old 2D
// banks within DoorSfxRange. [LP1Test] DoorSfx3D=1 (0 = always the 2D banks).
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
const SePlayAt_t SePlayAt = (SePlayAt_t)0x00577060;
bool g_3d = true;

bool g_on = true;
float g_range = 4000.f;
std::mutex g_lock;

struct Bank { BYTE* srq = nullptr; bool tried = false; };
Bank g_bank[2];   // 0 OM_8317, 1 OM_8318
Bank g_bankP[2];  // Sound 2026-11-24: the positional ones (lpc\voice\sound\OM_8317P / OM_8318P)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap lp2snap70;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* sr = *kPlanetResource; return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap70, "lp1_doorsfx.cpp:70")) { return nullptr; }
}
BYTE* BankOf(int i) {
    Bank& b = g_bank[i];
    if (!b.tried) {
        b.tried = true;
        std::string path = i ? "lpc\\voice\\OM_8318" : "lpc\\voice\\OM_8317";
        // LP2 makes a resource file it can't open a fatal error: check the files first; the package before the request
        if (NativeFile(path + ".spc") && NativeFile(path + ".srq") && RawGet(kSpacDti, path.c_str()))
            b.srq = RawGet(kSreqDti, path.c_str());
        Log("lp1 doorsfx: bank %s %s", path.c_str(), b.srq ? "ok" : "missing (work\\lp1-port\\lp1_doorsfx.py; relink the copy)");
    }
    return b.srq;
}
BYTE* BankP(int i) {   // Sound 2026-11-24
    Bank& b = g_bankP[i];
    if (!b.tried) {
        b.tried = true;
        std::string path = i ? "lpc\\voice\\sound\\OM_8318P" : "lpc\\voice\\sound\\OM_8317P";
        if (g_3d && NativeFile(path + ".spc") && NativeFile(path + ".srq") && RawGet(kSpacDti, path.c_str()))
            b.srq = RawGet(kSreqDti, path.c_str());
        Log("lp1 doorsfx: positional bank %s %s", path.c_str(), b.srq ? "ok" : g_3d ? "missing (work\\lp1-port\\lp1_se3d.py): 2D banks" : "off ([LP1Test] DoorSfx3D=0)");
    }
    return b.srq;
}
bool PlayAt(BYTE* r, int req, const float* pos) {
    Lp2LockSnap lp2snap97;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; float p[4] = {pos[0], pos[1], pos[2], 0.f}; SePlayAt(s, nullptr, r, req, -1, p, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap97, "lp1_doorsfx.cpp:97")) { return false; }
}
// at: the sounding unit (its mPos +0x30) for the positional bank; nullptr / no bank: the 2D bank
bool Play(int bank, int req, u8* at = nullptr) {
    float pos[3];
    if (at && BankP(bank) && Rd(at + 0x30, &pos[0]) && Rd(at + 0x34, &pos[1]) && Rd(at + 0x38, &pos[2]))
        return PlayAt(BankP(bank), req, pos);
    BYTE* r = BankOf(bank);
    Lp2LockSnap lp2snap106;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; SePlay(s, nullptr, r, req, -1, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap106, "lp1_doorsfx.cpp:106")) { return false; }
}
void Stop(int bank, int req) {
    BYTE* r = BankOf(bank);
    Lp2LockSnap lp2snap111;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (s && r) SeStop(s, nullptr, r, req, -1, 1); } __except (Lp2LockFault(GetExceptionCode(), lp2snap111, "lp1_doorsfx.cpp:111")) {}
    BYTE* p = g_bankP[bank].srq;   // Sound 2026-11-24: and the positional one
    Lp2LockSnap lp2snap113;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (s && p) SeStop(s, nullptr, p, req, -1, 1); } __except (Lp2LockFault(GetExceptionCode(), lp2snap113, "lp1_doorsfx.cpp:113")) {}
}

// ---------------------------------------------------------------- uOm8317
struct DoorState { float open = 0.f; bool moving = false, seen = false; int still = 0; unsigned starts = 0, stops = 0; };
std::map<u8*, DoorState> g_doors;
unsigned g_played, g_quiet;
std::string g_last[8];
int g_lastN;

void Note(const char* fmt, ...) {   // game thread, without g_lock held
    char b[200];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_last[g_lastN++ % 8] = b;
    }
    Lp1MissionLog("doorsfx: %s", b);
}

bool Openness(u8* u, float* out) {   // joint 0's local height (modes 0 / 4) + how far the unit is above its start (mode 1)
    u8* jtab = nullptr;
    u8* jsel = nullptr;
    float y = 0.f, iy = 0.f, jy = 0.f;
    if (!Rd(u + 0x34, &y) || !Rd(u + 0xC54, &iy)) return false;   // mPos.y, mInitPos.y (uCharacter +0xC50)
    u8 j = 0xFF;
    if (Rd(u + 0x258, &jsel) && jsel && Rd(jsel, &j) && j != 0xFF && Rd(u + 0x254, &jtab) && jtab)
        Rd(jtab + j * 0x90 + 0x44, &jy);
    *out = jy + (y - iy);
    return true;
}
float DistToPlayer(u8* u) {
    u8* me = (u8*)Lp1MissionPlayer();
    float a[3], b[3];
    if (!me) return 1e9f;
    for (int i = 0; i < 3; i++) if (!Rd(u + 0x30 + i * 4, &a[i]) || !Rd(me + 0x30 + i * 4, &b[i])) return 1e9f;
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

using Update_t = void(__fastcall*)(u8* self, void* edx);
Update_t oUpdate;
void __fastcall hkUpdate(u8* self, void* edx) {
    if (Lp1DoorsHoldUpdate()) return;   // Doors 2026-11-25 (s223-OB11): wait for the flag mirror after an area reload
    oUpdate(self, edx);
    if (!g_on || Lp1MissionStage().empty()) return;
    float o = 0.f;
    if (!Openness(self, &o)) return;
    int what = 0;   // 1 started, 2 stopped
    float dv = 0.f;
    {
        std::lock_guard<std::mutex> l(g_lock);
        DoorState& d = g_doors[self];
        if (!d.seen) { d.seen = true; d.open = o; return; }
        dv = o - d.open;
        d.open = o;
        bool movingNow = fabsf(dv) > 0.5f;
        if (fabsf(dv) > 100.f) { d.moving = false; d.still = 0; return; }   // set in one frame (mode 1 on 13/23: LP1 shuts it silently)
        if (movingNow && !d.moving) { d.moving = true; d.still = 0; d.starts++; what = 1; }
        else if (!movingNow && d.moving && ++d.still >= 2) { d.moving = false; d.stops++; what = 2; }   // two quiet frames
        else if (movingNow) d.still = 0;
    }
    if (!what) return;
    DWORD mode = 0;
    Rd(self + 0xB88, &mode);   // mUserWork_0
    float dist = DistToPlayer(self);
    bool inRange = dist <= g_range || BankP(0) != nullptr;   // Sound 2026-11-24: positional = LP1's own fall-off
    if (what == 1) {
        if (inRange) Play(0, 12, self);
        Note("uOm8317 %p (mode %u) starts %s at %.0f cm: OM_8317 request 12 %s (%.0f m away)", self, mode,
             dv > 0 ? "rising" : "lowering", o, inRange ? "played" : "quiet", dist / 100.f);
    } else {
        Stop(0, 12);
        if (inRange) Play(0, 13, self);
        Note("uOm8317 %p (mode %u) stopped at %.0f cm: OM_8317 request 13 %s", self, mode, o, inRange ? "played" : "quiet");
    }
    std::lock_guard<std::mutex> l(g_lock);
    (inRange ? g_played : g_quiet)++;
}

// ---------------------------------------------------------------- uOm8318 (Hatch's stand-in): the rise's sound on 13/8
bool g_gateFlag;
double g_gateStopAt;
void OnLoad(const char*) {
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_doors.clear();
    }
    g_gateFlag = Lp1MissionTest(13, 8);
    g_gateStopAt = 0;
}
void OnFrame(const char* stage, double now, float) {
    if (!g_on || !stage || strcmp(stage, "s223")) return;
    bool f = Lp1MissionTest(13, 8);
    if (f && !g_gateFlag) {   // LP1: request 12 as the gate starts to rise, 13 at the top 0.55 s later
        Play(1, 12);
        g_gateStopAt = now + 0.55;
        Note("uOm8318 gate rises (13/8): OM_8318 request 12");
    }
    g_gateFlag = f;
    if (g_gateStopAt && now >= g_gateStopAt) {
        g_gateStopAt = 0;
        Stop(1, 12);
        Play(1, 13);
        Note("uOm8318 gate at the top: OM_8318 request 13");
    }
}
void OnUnload(const char*) {
    bool any = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (auto& kv : g_doors) any |= kv.second.moving;
        g_doors.clear();
    }
    if (any) Stop(0, 12);
}
const Lp1StageHook kHook = {"door sounds (Gait)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

std::string Lp1DoorSfxStatus() {
    std::lock_guard<std::mutex> l(g_lock);
    char b[160];
    _snprintf_s(b, _TRUNCATE, "doorsfx %s: %u door(s) watched, %u played, %u quiet (range %.0f m), banks %s / %s",
                g_on ? "on" : "off", (unsigned)g_doors.size(), g_played, g_quiet, g_range / 100.f,
                g_bank[0].srq ? "ok" : g_bank[0].tried ? "missing" : "-", g_bank[1].srq ? "ok" : g_bank[1].tried ? "missing" : "-");
    std::string s = b;
    for (int i = 0; i < 8 && i < g_lastN; i++) s += " | " + g_last[(g_lastN - 1 - i) % 8];
    return s;
}

void Lp1DoorSfxInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"DoorSfx", 1, ini.c_str()) != 0;
    g_range = (float)GetPrivateProfileIntW(L"LP1Test", L"DoorSfxRange", 40, ini.c_str()) * 100.f;
    g_3d = GetPrivateProfileIntW(L"LP1Test", L"DoorSfx3D", 1, ini.c_str()) != 0;   // Sound 2026-11-24
    // Doors 2026-11-25: the update hook stays in with DoorSfx=0 (it carries lp1_doors' reload hold; sounds stay off)
    if (!g_on) Log("lp1 doorsfx: off ([LP1Test] DoorSfx=0)");
    else Lp1MissionAddHook(&kHook);
    HookCode((void*)0x00D0CE60, (void*)hkUpdate, (void**)&oUpdate, "uOm8317::vfunc_53 0x00D0CE60 (LP1 door sounds, Gait)");
}
