// LP1's Akrid T-ENG on LP1 stages (Dead4, 2026-12-22; parity m01-EN02). Notes: notes\engine\lp1.md "Akrid T-ENG: when
// a frozen Akrid gives its thermal energy (Dead4)", lp1-rules\units.md "The Akrid base".
//
// Measured (LP1u vs ours, s104, work\scratch\dead4\lp1c_*.json / ours_*.json): LP1 and LP2 share the whole T-ENG path of
// an Akrid: hits on its T-ENG joints release part of what it carries (LP1 0x007BBC40 = LP2 0x00B175E0: damage / max life
// x carried max, 4 pickups), a kill by damage drops the rest in 16 pickups (LP1 damage core 0x00716950 -> uAkrid
// vfunc_319 0x0076ECA0 with +0x1224 = LP2 uAkrid::vfunc_315 0x00A44740 with mEnergy +0x18E4), the ice carcass holds
// (450 LP1 frames = 15.0 s for uAk00 / uAk09 / uAk01, 90 = 3 s for uAk0B), then its class value (param +0x184, LP1
// +0x17C: Dongo 50, Chryatis 150) comes out in 4 pickups and it shatters (LP1 0x00703250 step 2 = LP2 vfunc_321);
// shooting the carcass breaks it at once with that value in 1 pickup (LP1 act 0xF 0x007035B0 = LP2 0x17 vfunc_322).
// What LP2 adds, and this file takes away on LP1 stages for Akrid (type byte 3):
//   1. item crates (uOm7004): when the freeze starts, vfunc_321 step 0 calls 0x00CE1EC0(pos, 2, dir, 3 or 8, 0x12 / 0x11,
//      600, unit) by the death motion (+0x1E: 3 for the Chryatis' fall 0x75), and at a kill by shots 0x009C29F0 (thiscall
//      unit, pos, dir, count, item; RET 0x10, from uCharacterBase::vfunc_317) drops one more. LP1 has none. Dropped.
//   2. a doubled kill drop (uCharacterBase::vfunc_315 0x009C2B10 / uAkrid::vfunc_315): LP2's damage core passes
//      mEnergy x 2 when 0x007E8080 (difficulty 0 / 3 + a game-manager mode) and unlock bit (0, 10) say so; LP1
//      always passes what the Akrid carries (+0x1224). The amount becomes mEnergy.
//   3. what an Akrid carries: LP1's class value (uAk00 350, uAk0E 200; LP2's params give 700 / 400), see Carry().
// [LP1Test] Lp1AkridTeng=1 (0 = LP2's way). Door: akteng [log | reset]: every T-ENG drop (0x00CE3FE0 sets, 0x00CE3C70
// single pickups) with its caller, the kill drops and the boxes dropped.
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include <cstdint>
#include <cstring>
#include <deque>
#include <intrin.h>
#include <string>
#include <vector>

#pragma intrinsic(_ReturnAddress)

using door::Json;
bool Lp1BossStageUp();   // lp1_boss.cpp

namespace {

using Drop_t = int(__cdecl*)(float* pos, unsigned amount, float* dir, unsigned count, int life);
Drop_t oDrop;
using One_t = int(__cdecl*)(float* pos, int amount, float* dir, int life, int flag);
One_t oOne;
using Box_t = int(__cdecl*)(float* pos, int kind, float* dir, int count, int item, int life, unsigned char* unit);
Box_t oBox;
using Kill_t = void(__fastcall*)(unsigned char* self, void* edx, float* pos, float amount);
volatile LONG g_carry;
using Items_t = void(__fastcall*)(unsigned char* self, void* edx, float* pos, float* dir, int count, int item);
Items_t oItems;
Kill_t oKill, oKillBase;
volatile LONG g_boxes, g_kills, g_halved;
int g_on = 1;
struct Call { double t; uintptr_t ret; unsigned amount, count; int life; float pos[3]; const char* did; };
std::deque<Call> g_calls;
SRWLOCK g_lock = SRWLOCK_INIT;
volatile LONG g_n;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

const char* Who(uintptr_t r) {
    if (r == 0x009CA331) return "freeze start (vfunc_321 step 0)";
    if (r >= 0x009CA1D0 && r < 0x009CA700) return "shatter (vfunc_321 step 2)";
    if (r > 0x009C2B10 && r < 0x009C2CD0) return "kill drop pickup (vfunc_315)";
    if (r >= 0x00B16470 && r < 0x00B16700) return "FUN_00B16470";
    if (r >= 0x00B175E0 && r < 0x00B17900) return "hit release (FUN_00B175E0 = LP1 0x007BBC40)";
    if (r == 0x00A44740) return "kill drop (uAkrid::vfunc_315)";
    if (r == 0x009C2B10) return "kill drop (uCharacterBase::vfunc_315)";
    if (r == 0x009C29F0) return "item crates (FUN_009C29F0)";
    if (r >= 0x009CA7A0 && r < 0x009CAA00) return "shot carcass (vfunc_322)";
    return "other";
}

int __cdecl hkDrop(float* pos, unsigned amount, float* dir, unsigned count, int life) {
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    Call c = {door::Now(), ret, amount, count, life, {0, 0, 0}, "kept"};
    if (pos) { Rd(pos, &c.pos[0]); Rd(pos + 1, &c.pos[1]); Rd(pos + 2, &c.pos[2]); }
    InterlockedIncrement(&g_n);
    AcquireSRWLockExclusive(&g_lock);
    g_calls.push_back(c);
    if (g_calls.size() > 200) g_calls.pop_front();
    ReleaseSRWLockExclusive(&g_lock);
    return oDrop(pos, amount, dir, count, life);
}

void Note(uintptr_t ret, unsigned amount, unsigned count, int life, const float* pos, const char* did) {
    Call c = {door::Now(), ret, amount, count, life, {0, 0, 0}, did};
    if (pos) { Rd(pos, &c.pos[0]); Rd(pos + 1, &c.pos[1]); Rd(pos + 2, &c.pos[2]); }
    AcquireSRWLockExclusive(&g_lock);
    g_calls.push_back(c);
    if (g_calls.size() > 200) g_calls.pop_front();
    ReleaseSRWLockExclusive(&g_lock);
}

bool LpAkrid(unsigned char* u) {
    uint32_t type = 0;
    return g_on > 0 && u && Rd(u + 0x1C, &type) && (type >> 24) == 3 && Lp1BossStageUp();
}

int __cdecl hkOne(float* pos, int amount, float* dir, int life, int flag) {
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    if (!(ret >= 0x00CE3FE0 && ret < 0x00CE4210)) { InterlockedIncrement(&g_n); Note(ret, (unsigned)amount, 1, life, pos, "single"); }
    return oOne(pos, amount, dir, life, flag);
}

int __cdecl hkBox(float* pos, int kind, float* dir, int count, int item, int life, unsigned char* unit) {
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    if (ret == 0x009CA331 && LpAkrid(unit)) {   // uCharacterBase::vfunc_321 step 0 (the freeze starts)
        InterlockedIncrement(&g_boxes);
        Note(ret, (unsigned)item, (unsigned)count, life, pos, "boxes dropped (LP1 has none)");
        return 0;
    }
    return oBox(pos, kind, dir, count, item, life, unit);
}

void __fastcall hkItems(unsigned char* self, void* edx, float* pos, float* dir, int count, int item) {
    if (LpAkrid(self)) {   // uCharacterBase::vfunc_317's item crates at a hit / kill: LP1's Akrid drop none
        InterlockedIncrement(&g_boxes);
        Note((uintptr_t)0x009C29F0, (unsigned)item, (unsigned)(count & 0xFFFF), 600, pos, "boxes dropped (LP1 has none)");
        return;
    }
    oItems(self, edx, pos, dir, count, item);
}

// 3. what an Akrid carries: LP2's class params give some LP1 classes another T-ENG (s104: uAk00 700, LP1 350; uAk0E 400,
//    LP1 200). LP1's class param record +0x04 (lp1-rules\units.md "Per-class numbers") -> mEnergyMax +0x18E0 and
//    mEnergy +0x18E4 (scaled by the same ratio: what was already released stays released), set on the unit walk every
//    0.25 s of LP1 mission frames and again before a kill drop reads them. Bosses (uAk10 / uAk15 / uAk40) keep their own rules.
float Lp1Carry(unsigned cls) {
    switch (cls) {
    case 0x00: return 350.f;   // uAk00 Chryatis 0x00CA4918
    case 0x01: return 10.f;    // uAk01 Trilid 0x00CA0F30
    case 0x09: case 0x89: return 150.f;   // uAk09 / uAk89 Dongo 0x00CA1638
    case 0x0B: return 15.f;    // uAk0B Sepia 0x00CA18E8
    case 0x0D: case 0x0E: return 200.f;   // nests 0x00CA1A08 / 0x00CA1AF8
    case 0x80: return 2000.f;  // uAk80 0x00CA4738
    default: return -1.f;
    }
}

void Carry(unsigned char* self) {
    uint32_t type = 0;
    float mx = 0.f, e = 0.f;
    if (!LpAkrid(self) || !Rd(self + 0x1C, &type) || !Rd(self + 0x18E0, &mx) || !Rd(self + 0x18E4, &e)) return;
    const float want = Lp1Carry((type >> 16) & 0xFF);
    if (want < 0.f || mx == want || mx <= 0.f) return;
    const float ne = e * want / mx;
    __try { *(float*)(self + 0x18E0) = want; *(float*)(self + 0x18E4) = ne; } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    InterlockedIncrement(&g_carry);
}

void OnFrame(const char*, double now, float) {   // every LP1 mission frame: new Akrid get LP1's carried T-ENG
    static double last = 0.0;
    if (g_on <= 0 || now - last < 0.25) return;
    last = now;
    unsigned char* su = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) return;   // g_sPlanetUnit: line i at +0x20 + 0x18 i, first unit +0xC, next +0xC
    for (int line = 0; line < 64; line++) {
        unsigned char* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            Carry(u);
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}

const Lp1StageHook kHook = {"Akrid T-ENG (Dead4)", nullptr, nullptr, OnFrame, nullptr, nullptr};

float KillAmount(unsigned char* self, float amount, uintptr_t who) {
    Carry(self);
    float e = 0.f;
    const char* did = "kill drop";
    if (LpAkrid(self) && Rd(self + 0x18E4, &e) && e >= 0.f && amount > e + 0.5f) {   // LP1: what it carries, never x2
        amount = e; did = "kill drop (LP2's x2 -> what it carries, LP1)"; InterlockedIncrement(&g_halved);
    }
    InterlockedIncrement(&g_kills);
    Note(who, (unsigned)(amount + 0.5f), who == 0x00A44740 ? 16 : 1, 600, nullptr, did);
    return amount;
}

void __fastcall hkKill(unsigned char* self, void* edx, float* pos, float amount) {
    oKill(self, edx, pos, KillAmount(self, amount, 0x00A44740));
}

void __fastcall hkKillBase(unsigned char* self, void* edx, float* pos, float amount) {
    oKillBase(self, edx, pos, KillAmount(self, amount, 0x009C2B10));
}

}  // namespace

namespace door {
Json AkTengCommand(const std::vector<std::string>& args, const std::string&) {
    Json j = Json::Object();
    std::string sub = args.empty() ? "log" : args[0];
    j["ok"] = true;
    j["enabled"] = g_on; j["calls"] = (double)g_n; j["boxes_dropped"] = (double)g_boxes; j["kill_drops"] = (double)g_kills; j["kill_x2_undone"] = (double)g_halved; j["carry_set"] = (double)g_carry;
    Json a = Json::Array();
    AcquireSRWLockExclusive(&g_lock);
    for (const Call& c : g_calls) {
        Json e = Json::Object();
        char b[32]; _snprintf_s(b, _TRUNCATE, "0x%08X", (unsigned)c.ret);
        e["t"] = c.t; e["ret"] = Json(std::string(b)); e["who"] = Json(std::string(Who(c.ret)));
        e["amount"] = (double)c.amount; e["count"] = (double)c.count; e["life"] = (double)c.life; e["did"] = Json(std::string(c.did));
        Json p = Json::Array(); for (float v : c.pos) p.push(Json((double)v)); e["pos"] = p;
        a.push(e);
    }
    if (sub == "reset") g_calls.clear();
    ReleaseSRWLockExclusive(&g_lock);
    j["log"] = a;
    return j;
}
}  // namespace door

void Lp1AkTengInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1AkridTeng", 1, (g_gameDir + L"\\LPC.ini").c_str());
    bool ok = HookCode((void*)0x00CE3FE0, (void*)hkDrop, (void**)&oDrop, "T-ENG pickup sets 0x00CE3FE0 (log, Dead4)");
    ok = HookCode((void*)0x00CE3C70, (void*)hkOne, (void**)&oOne, "T-ENG single pickup 0x00CE3C70 (log, Dead4)") && ok;
    ok = HookCode((void*)0x00CE1EC0, (void*)hkBox, (void**)&oBox, "item drop 0x00CE1EC0 (no Akrid freeze-start boxes on LP1 stages, Dead4)") && ok;
    ok = HookCode((void*)0x009C29F0, (void*)hkItems, (void**)&oItems, "item drop 0x009C29F0 (no Akrid item crates on LP1 stages, Dead4)") && ok;
    ok = HookCode((void*)0x009C2B10, (void*)hkKillBase, (void**)&oKillBase, "uCharacterBase::vfunc_315 0x009C2B10 (LP1's kill drop = what it carries, Dead4)") && ok;
    ok = HookCode((void*)0x00A44740, (void*)hkKill, (void**)&oKill, "uAkrid::vfunc_315 0x00A44740 (LP1's kill drop = what it carries, Dead4)") && ok;
    Lp1MissionAddHook(&kHook);
    Log("lp1 akteng: [LP1Test] Lp1AkridTeng=%d (LP1's Akrid T-ENG: carried value, no item crates, kill drop x1)%s", g_on, ok ? "" : ": HOOK FAILED");
}
