// Pace 2026-11-25: VS walk speed on LP1 stages (parity m01-PF21 / m01-PF11). Notes: notes\engine\units-and-characters.md
// "VS walk speed on LP1 stages, wire pull timing (Pace)".
//
// Real LP1 (game\LP1t, s104's uVs05, W held from a standstill): act 0x0200, 159 cm at 0.5 s, 478 at 1 s, 1121 at 2 s,
// then a steady ~635 cm/s. LP1's VS walk step (uVitalSuit vfunc_332 0x007BD020) plays the forward / back motions 0x14 /
// 0x15 (and 0x16 / 0x17 sideways) at mBaseMotSpd; vs05's 0x14 moves 808.9 cm in 38 frames = 639 cm/s.
// Ours walked ~300 cm/s (478 cm at 2 s). LP2's walk step (uVitalSuit::vfunc_336 0x00B196E0, mode 0 step 2) plays the
// SAME motions 0x14 / 0x15 (getters at vtable +0x7F8 / +0x7FC) from the same vs05 motion data, but it starts with two
// special cases for LP2's own scenes: in area 6-01 the uVs00 family (VS types 0 / 0x25 / 0x50 / 0x75 / 0x95 / 0xA5) and
// in area 1-08 (LP2's prologue) the uVs05 family (types 5 / 0x22 / 0x55 / 0x72 / 0x92 / 0xA2: uVsA2 is 1-08's own VS)
// use the slow step-1 walk instead (vfunc_335 0x00B290A0: motions 0x10 / 0x12, and in 1-08 the root motion scaled by
// uVitalSuit mNullTransScaleRatio108 +0x25D0). LP1 stages run inside the borrowed area aArea_1_08 (episode 1, area 8),
// so every LP1 uVs05 got LP2's prologue walk.
// Here, only while an LP1 stage is loaded ([LP1Test] VsMoveLp1=1): the two "area == 0x108" compares (step 2 at
// 0x00B19742 `mov ecx, 0x108`, step 1 at 0x00B29928 `mov eax, 0x108`) compare against 0xFFFF instead (no such area),
// so the walk is LP2's normal one, which is LP1's. Restored when the LP1 stage goes away: LP2's own 1-08 keeps its
// prologue walk, every other LP2 chapter never had the special case.
#include "../lpc.h"
#include "mission.h"
#include <cstring>
#include <string>

namespace {
typedef unsigned char u8;

struct Site {
    u8* at;            // the imm32 of the mov
    const char* what;
    bool patched;
};
Site g_sites[] = {
    {(u8*)0x00B19743, "uVitalSuit::vfunc_336 (walk step 2) area 1-08 check", false},
    {(u8*)0x00B29929, "uVitalSuit::vfunc_335 (walk step 1) area 1-08 root-motion scale", false},
};
constexpr unsigned kArea108 = 0x108, kNoArea = 0xFFFF;
int g_on = 1;
bool g_checked = false, g_ok = false;

bool Imm(u8* at, unsigned* out) {
    __try { *out = *(unsigned*)at; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SetImm(u8* at, unsigned v) {
    DWORD old = 0;
    if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(unsigned*)at = v;
    VirtualProtect(at, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    return true;
}
bool Check() {   // the exe's bytes are what we expect (b9 / b8 08 01 00 00 66 3b c1 / c8)
    if (g_checked) return g_ok;
    g_checked = true;
    g_ok = true;
    for (auto& s : g_sites) {
        unsigned v = 0;
        u8 op = 0;
        __try { op = s.at[-1]; } __except (EXCEPTION_EXECUTE_HANDLER) { op = 0; }
        if (!Imm(s.at, &v) || v != kArea108 || (op != 0xB8 && op != 0xB9)) {
            Log("lp1 vs move: %s at %p is not 'mov r32, 0x108' (op %02X imm %08X): left alone", s.what, s.at, op, v);
            g_ok = false;
        }
    }
    return g_ok;
}
void Apply(bool on, const char* why) {
    if (!Check()) return;
    for (auto& s : g_sites) {
        if (s.patched == on) continue;
        if (SetImm(s.at, on ? kNoArea : kArea108)) s.patched = on;
    }
    Lp1MissionLog("vs move: LP2's prologue (area 1-08) VS walk %s (%s)", on ? "off: LP1 stages walk at LP1's speed" : "back on", why);
}

void OnLoad(const char* stage) {
    if (g_on) Apply(true, stage ? stage : "LP1 stage");
}
void OnUnload(const char* stage) { Apply(false, stage ? stage : "stage unloaded"); }
// The landing after a VS jump (act 0x0300, last part: motion 0x1F on layer 0). LP2's vs04 / vs05 motion lists are
// LP1's except 0x1F..0x23: LP2's landing 0x1F has 28 frames, LP1's 21 (LP1 m00_s220 / m10_s100 vs04 / vs05_mot), so
// ours stood up 0.22 s later (s104 uVs05: act back to 0 at 3.14 s, LP1 2.92). On LP1 stages the player's uVs04 /
// uVs05 plays that landing at 28 / 21 speed (layer 0: motion id +0x2A4, frame count +0x2C0, speed +0x2C8).
int g_landOn = 1;
unsigned g_landFrames = 0;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Landing() {
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0, type = 0;
    unsigned short act = 0;
    if (!me || !Rd(me + 0x1F, &cat) || cat != 2 || !Rd(me + 0x1E, &type) || (type != 4 && type != 5)) return;
    if (!Rd(me + 0xB78, &act) || act != 0x0300) return;
    unsigned id = 0;
    float frames = 0, spd = 0;
    if (!Rd(me + 0x2A4, &id)) return;
    if ((id & 0xFFFF) != 0x1F || !Rd(me + 0x2C0, &frames) || !Rd(me + 0x2C8, &spd)) return;
    if (frames < 22.f || frames > 40.f) return;   // LP1's own 21-frame landing (or something else): leave it
    float want = frames / 21.f;
    if (spd > 0.5f && spd < want - 0.01f) { Wr(me + 0x2C8, want); if (g_landFrames++ == 0) Lp1MissionLog("vs move: VS landing at LP1's 21 frames (%.0f-frame motion at %.2f)", frames, want); }
}
void OnFrame(const char*, double, float) {
    if (g_on && !g_sites[0].patched && g_ok) Apply(true, "LP1 stage frame");
    if (g_landOn) Landing();
}
const Lp1StageHook kHook = {"vs move: LP1 VS walk speed (Pace)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};
}  // namespace

bool Lp1VsMoveActive() { return g_sites[0].patched; }
unsigned Lp1VsLandFrames() { return g_landFrames; }

void Lp1VsMoveInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"VsMoveLp1", 1, (g_gameDir + L"\\LPC.ini").c_str());
    g_landOn = GetPrivateProfileIntW(L"LP1Test", L"VsLandLp1", 1, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 vs move: %s ([LP1Test] VsMoveLp1=%d): on LP1 stages the VS walks without LP2's area 1-08 prologue walk", g_on ? "on" : "off", g_on);
}
