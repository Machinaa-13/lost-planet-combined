// Engaged without a target (Squad7, team/vs31 2026-12-24). Notes: notes\engine\ai-and-think.md "Engaged without a target".
//
// Crash: cThinkEmVs31::vfunc_137_engaged+0x1C reads (target +0x1F) with target = cThink::getTarget(0) = null (LP2p train 36,
// 20261224-135034, two workers at once in s123; the same address on LP2d 20261108-170219). Both times `cheat notarget on`
// came 0.0-0.1 s before: the door applies it in the area update on the game thread while enemy thinks run on LP2's move
// workers, so a think that chose its engaged mode with you as its target asked getTarget again a moment later and got
// null from our notarget filter (dev\cheats.cpp hkGetTarget). LP2's own getTarget can also answer null (no live forced
// target +0xB0 / +0x104 and the player slot's controller gone or without a unit: a co-op guest leaving, a controller
// changing units), but only between frames in LP2's own code, so a player should not meet it; not seen without notarget.
//
// Five engaged functions (think mode 0x85, cThinkEnemy vtable slot 137; thiscall (a, unit), RET 8) read the target
// without a check; every other getTarget caller tests it (scratch xrefs, 60 calls): cThinkEmAk00 0x00953E70 (model kind
// 0x16 / 0x96), cThinkEmVs04 0x00978280 and cThinkEmVsC6 0x00981B00 (unit +0x1C == 3), cThinkEmVs05 0x009790F0 (+0x1C == 0),
// cThinkEmVs31 0x0097BA60. Ours does that branch itself with one getTarget answer: null = not engaged this tick (no script
// step; the next target update leaves the mode), else LP2's table by target kind (+0x1F == 1: human). Other branches: LP2's.
// [General] EngagedTargetGuard=1 (0 = LP2's code). Door: `read engaged.guarded`.
#include "lpc.h"

namespace {

typedef unsigned char u8;
using Eng_t = void(__fastcall*)(u8* think, void* edx, void* a, u8* unit);
using GetTarget_t = u8*(__fastcall*)(u8* think, void* edx, unsigned slot);
using RunTable_t = unsigned(__fastcall*)(u8* ctx, void* edx, void* a, u8* unit, uintptr_t table);
const GetTarget_t GetTarget = (GetTarget_t)0x00905560;   // cThink::getTarget (through our notarget hook, as LP2's call)
const RunTable_t RunTable = (RunTable_t)0x00936090;      // cThinkScript::runTable, ctx = think + 0x224 (lp1_akai.cpp hooks it)
constexpr int kCtx = 0x224;

enum { AK00, VS04, VS05, VS31, VSC6, N };
struct Fn { uintptr_t at; uintptr_t human, other; const char* name; };
const Fn kFn[N] = {
    {0x00953E70, 0x017780E0, 0x01778178, "cThinkEmAk00::vfunc_137_engaged"},
    {0x00978280, 0x01792080, 0x01792138, "cThinkEmVs04::vfunc_137_engaged"},
    {0x009790F0, 0x017936F8, 0x017937B0, "cThinkEmVs05::vfunc_137_engaged"},
    {0x0097BA60, 0x0179C6E8, 0x0179C6E8, "cThinkEmVs31::vfunc_137_engaged"},
    {0x00981B00, 0x017AEB40, 0x017AEBF8, "cThinkEmVsC6::vfunc_137_engaged"},
};
Eng_t o[N];
int g_on = 1;
volatile LONG g_guarded[N], g_ran[N];

bool Pilot(const u8* unit) { return unit && unit[0x25A5] == 1; }   // the VS flag the Vs* functions test first
// true = this call takes the branch that reads the target
bool TargetBranch(int k, const u8* unit) {
    if (!unit) return false;   // LP2 would read unit +0x1C first anyway (Ak00 / Vs04 / Vs05 / VsC6); leave it to LP2
    switch (k) {
    case AK00: { u8 kind = unit[0x1E]; return kind == 0x16 || kind == 0x96; }
    case VS04: return !Pilot(unit) && unit[0x1C] == 3;
    case VS05: return !Pilot(unit) && unit[0x1C] == 0;
    case VS31: return !Pilot(unit);
    case VSC6: return unit[0x1C] == 3;
    }
    return false;
}

template <int K> void __fastcall hk(u8* think, void* edx, void* a, u8* unit) {
    bool mine = false;
    if (g_on && think) {
        __try { mine = TargetBranch(K, unit); } __except (EXCEPTION_EXECUTE_HANDLER) { mine = false; }
    }
    if (!mine) { o[K](think, edx, a, unit); return; }
    u8* t = GetTarget(think, nullptr, 0);
    if (!t) {
        LONG n = InterlockedIncrement(&g_guarded[K]);
        if (n <= 3 || n % 100 == 0) Log("engaged guard: %s %p: no target (%ld so far): not engaged this tick", kFn[K].name, think, n);
        return;
    }
    InterlockedIncrement(&g_ran[K]);
    RunTable(think + kCtx, nullptr, a, unit, t[0x1F] == 1 ? kFn[K].human : kFn[K].other);
}

}  // namespace

long EngagedGuardCount() {   // door read engaged.guarded
    long n = 0;
    for (int k = 0; k < N; k++) n += g_guarded[k];
    return n;
}

void EngagedGuardInstall() {
    g_on = GetPrivateProfileIntW(L"General", L"EngagedTargetGuard", 1, (g_gameDir + L"\\LPC.ini").c_str());
    if (!g_on) { Log("engaged guard: [General] EngagedTargetGuard=0 (LP2's code)"); return; }
    void* hks[N] = {(void*)hk<AK00>, (void*)hk<VS04>, (void*)hk<VS05>, (void*)hk<VS31>, (void*)hk<VSC6>};
    int ok = 0;
    for (int k = 0; k < N; k++) {
        char what[96];
        _snprintf_s(what, _TRUNCATE, "%s 0x%08X (engaged guard: no target = not engaged)", kFn[k].name, (unsigned)kFn[k].at);
        ok += HookCode((void*)kFn[k].at, hks[k], (void**)&o[k], what) ? 1 : 0;
    }
    Log("engaged guard: [General] EngagedTargetGuard=1, %d of %d engaged functions hooked", ok, (int)N);
}
