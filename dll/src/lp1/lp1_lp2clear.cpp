// LP2's own area clear stays off on LP1 stages (Fence 2026-11-07, Mirror's Mission 2 gap #1).
// Notes: notes\lp1-missions.md "LP2's area clear on LP1 stages (Fence)"; notes\engine\lp1.md (same heading).
//
// What happened (s105, 3 of 3 runs): ~5 s after AreaSet zone s30 woke group 80, LP2 went to its results scene
// (aCampaignResult, "Action Report") although LP1 just leaves a VS standing there. The chain is LP2's, not ours:
//   1. aArea_1_08's VS FSM e001 (tool\fsm\aArea_1_08\e001, cFSMVS, 21 states: drive to points, shoot, ...) ends in
//      state s000e "Sync Flag Set" No 0 (Event Sync Flag 0).
//   2. 1-08's area FSM ea002 (aArea_1_08.arc tool\FSM\aArea_1_08\ea002, cFSMArea, 2 states) waits on
//      "Event Sync Flag (flag)"[0] and then runs "Flag Set" Type 3 No 0.
//   3. "Flag Set" (cFSMOrder process LAB_0102E600, FlagParameter Type +4 / No +8 / Set Value +0xC; registered in
//      cFSMOrder::vfunc_10 0x010331F0): Type 3 -> 0x0102D9F0 -> clearArea 0x0084DBC0(No) (call at 0x0102E696).
//      Type 3 is LP2's area request word (Type 0..4 -> jump table 0x0102E6B4; Type 3 skips area 6-20 No 2).
//   4. clearArea (__thiscall on g_sMain 0x018D08AC, bit index; RET 4) ORs 0x80000000 >> No into sPlanetMain
//      mRequestFlag (+0x14744) and posts message 0x10A. aAreaEpisodeBase::vfunc_07_update 0x0087B8C0 sees bit 0
//      (mRequestFlag < 0) -> clear sequence -> sGameManager::requestGameOver(0xC) (0x007F3060) -> aCampaignResult.
//      Bit 1 (0x40000000) is its failure branch (state 4).
// LP1 stages borrow aArea_1_08, so its FSMs (and any LP2 unit whose code calls clearArea: 66 callers in 35
// functions) can end any of the 37 stages the same way. LP1 clears belong to our mission runtime
// (Lp1MissionRequestClear -> our Action Report), never to LP2's area flags.
//
// Fix: a hook on clearArea. While an LP1 stage is up (aArea_1_08 + LP1 tables), a request for bit 0 (area cleared)
// that comes from LP2's own code (return address inside LP2DX11.exe) is dropped and logged with the caller.
// Our own calls (door ui.clear, anything in our DLLs) still go through. Other bits pass (logged once per bit), so
// LP2's Battle Gauge failure / retry is untouched; [LP1Test] LP2ClearGate=2 drops bit 1 (failure) as well.
//   LPC.ini [LP1Test] LP2ClearGate=1   ; 0 = off (LP2 may end LP1 stages), 1 = drop LP2's area clear (default),
//                                      ; 2 = also drop LP2's area failure bit
#include "../lpc.h"
#include "mission.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: CProfileGateClearArea
#include <intrin.h>
#include <cstdio>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

namespace {

using ClearArea_t = void(__fastcall*)(void* main, void* edx, int bit);
ClearArea_t oClearArea;
int g_mode = 1;
volatile LONG g_dropped, g_passed, g_ours;
volatile LONG g_pendBit = -1;              // last dropped / passed request, reported from the mission frame
volatile LONG g_pendCaller, g_pendDropped;
volatile LONG g_seenBits;                  // bits LP2 asked for on LP1 stages (log once each)

bool FromExe(DWORD ret) {
    return ret >= 0x00400000 && ret < 0x00400000 + kExeSizeOfImage;
}

void __fastcall hkClearArea(void* main, void* edx, int bit) {
    DWORD caller = (DWORD)(uintptr_t)_ReturnAddress();
    // Forge9m 2026-12-22: a Construct profile (LP1 stages and LP2 chapters): LP2's own clear / failure bit ends nothing
    // (MISSION: the end callback; dev\construct_profile.cpp)
    if (CProfileGateClearArea(bit, FromExe(caller))) {
        if (Lp1BossStageUp()) InterlockedIncrement(&g_dropped);
        return;
    }
    if (g_mode > 0 && Lp1BossStageUp()) {
        if (!FromExe(caller)) {
            InterlockedIncrement(&g_ours);
        } else {
            bool drop = bit == 0 || (bit == 1 && g_mode >= 2);
            // the mission lock is not taken here (FSMs may run off the game thread): the frame hook reports it
            InterlockedExchange(&g_pendCaller, (LONG)caller);
            InterlockedExchange(&g_pendDropped, drop ? 1 : 0);
            InterlockedExchange(&g_pendBit, bit & 31);
            if (drop) { InterlockedIncrement(&g_dropped); return; }
            InterlockedIncrement(&g_passed);
        }
    }
    oClearArea(main, edx, bit);
}

double g_lastDropLog = -1e9;

void OnFrame(const char*, double now, float) {
    LONG bit = InterlockedExchange(&g_pendBit, -1);
    if (bit < 0) return;
    DWORD caller = (DWORD)g_pendCaller;
    bool drop = g_pendDropped != 0;
    LONG mask = 1L << bit;
    if (!drop && (InterlockedOr(&g_seenBits, mask) & mask)) return;   // passed bits: once each
    if (drop && now - g_lastDropLog < 10.0) return;                    // an FSM state may repeat it every frame
    if (drop) g_lastDropLog = now;
    DWORD off = 0;
    const char* fn = SymbolNear(caller, &off);
    Lp1MissionLog("fence: LP2 area request bit %ld (clearArea 0x0084DBC0) from 0x%08X %s+0x%X: %s (%ld dropped so far)",
                  bit, (unsigned)caller, fn ? fn : "?", (unsigned)off,
                  drop ? "DROPPED (LP1 clears are the mission runtime's)" : "passed", (long)g_dropped);
}

const Lp1StageHook kHook = {"fence: LP2 area clear gate", nullptr, nullptr, OnFrame, nullptr, nullptr};

}  // namespace

long Lp1ClearGateDropped() { return g_dropped; }   // for a door field / scenario if wanted

void Lp1LP2ClearInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_mode = GetPrivateProfileIntW(L"LP1Test", L"LP2ClearGate", 1, ini.c_str());
    // Forge9m 2026-12-22: hooked whatever the mode (Construct's profile gate is in it; with mode 0 it only passes on)
    HookCode((void*)0x0084DBC0, (void*)hkClearArea, (void**)&oClearArea, "clearArea 0x0084DBC0 (LP2 area clear gate on LP1 stages, Fence; Construct profile)");
    if (g_mode > 0) Lp1MissionAddHook(&kHook);
    Log("lp1 fence: [LP1Test] LP2ClearGate=%d (1 = LP2's own area clear dropped on LP1 stages, 2 = failure bit too)", g_mode);
}
