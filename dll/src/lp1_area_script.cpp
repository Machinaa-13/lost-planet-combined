// aArea_1_08's own prologue script, switched off for LP1 stages (job 06, Permafrost).
//
// Stops aArea_1_08's own prologue script while an LP1 stage borrows the area. It is what ends 1-08 after about
// 3.7 minutes and pulls two AI partners away from the player.
//
// What aArea_1_08::vfunc_07 (0x00889360, the area's per-frame update, __thiscall, no stack args, plain ret)
// does on top of the base update aAreaEpisodeBase::vfunc_07 (0x0087B8C0, called at its end):
//   1. Partners into VS: for players 1 and 3 (2 in some modes) that ride a VS, it moves the VS to positions from a
//      runtime table at 0x01873480 and sets it up for scripted driving (+0x5F0 = 4, ...). Those are the partners that
//      vanish from LP1 stages: their VS is put at LP2 positions and driven by 1-08's VS FSM (e001,
//      cFSMVS::MovePositionParameter) towards LP2's pickup.
//   2. Events: state this+0x288: 0 -> plays the opening event (switches to aEvent), 1 -> next, 2 -> waits for
//      bit 0x4000 of [0x018D08AC]+0x14594. That bit is set by aEvent::vfunc_08 (0x008A33F0 -> 0x007E59D0
//      +0x7E5B1F) when the event finishes, i.e. straight after the opening cutscene.
//   3. Timer: once that bit is seen (this+6 = 1), this+0x26C (loaded from the float 6540.0 at 0x01380328, used
//      nowhere else) counts down by the frame time ([0x018D08AC]+0x68, 30 units per second), and at < 0 it calls
//      0x0084DBC0(0): area cleared -> aCampaignResult -> aArea_1_14. 6540 / 30 = 218 s, which matches Chris's
//      run: playable at 21:16:28, aCampaignResult at 21:20:12 (224 s, including the cutscene's tail). The AreaHit
//      zones are not involved, which is why AreaHit_off didn't stop it. No data file controls this; it is code.
//
// Fix: while LP1 redirect tables are loaded, run only the base update and skip 1-08's script (mode 1, default), or
// keep the script but make the countdown never finish (mode 2: patch the 6540.0 constant to 3.4e38; the opening
// cutscene and the partner/VS step still run).
//   LPC.ini [LP1Test] AreaScript=1   ; 1 = skip 1-08's own script (no opening cutscene, no partner VS step, no
//                                    ;     timed end); 2 = keep it but never end; 0 = unchanged (vanilla behaviour)
// Only acts when a redirect table is loaded (vanilla 1-08 without LP1Test is untouched).
// Warp (2026-11-01): mode 1's hook is now always installed and decides per area instance (Lp1TablesLoaded() at the
// instance's first update), because dev\warp.cpp switches tables at runtime (Lp1SetTable). Mode 2 still decides once
// at start-up.
//
#include "lpc.h"
#include <cstdint>

bool Lp1TablesLoaded();  // lp1_redirect.cpp

namespace {

using Update_t = void(__fastcall*)(BYTE* self, void* edx);
Update_t oUpdate;
const Update_t BaseUpdate = (Update_t)0x0087B8C0;  // aAreaEpisodeBase::vfunc_07
int g_mode;
bool g_logged;

// Warp: tables can change at runtime, and the switch happens while the old 1-08 is still running for a frame or two.
// The old instance must keep its decision (else its script starts the opening event, which replaces the pending area
// reload), so the decision is taken once per instance: again only after an area has exited (AreaExitCount, warp.cpp).
unsigned g_decidedAt = ~0u;
bool g_skip;

void __fastcall hkUpdate(BYTE* self, void* edx) {
    if (g_decidedAt != AreaExitCount()) {
        g_decidedAt = AreaExitCount();
        g_skip = Lp1TablesLoaded();
        g_logged = false;
    }
    if (g_mode == 1 && g_skip) {
        if (!g_logged) { Log("lp1 area: aArea_1_08 script skipped (base update only)"); g_logged = true; }
        BaseUpdate(self, edx);
        return;
    }
    oUpdate(self, edx);
}

}  // namespace

void Lp1AreaScriptInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_mode = GetPrivateProfileIntW(L"LP1Test", L"AreaScript", 1, ini.c_str());
    if (g_mode == 0) return;
    if (g_mode == 2) {
        if (!Lp1TablesLoaded()) return;  // mode 2 is a one-time patch: only when a table is loaded at start-up
        float* timer = (float*)0x01380328;  // 6540.0f, only read by aArea_1_08::vfunc_07 (0x008898EB)
        DWORD old;
        if (VirtualProtect(timer, 4, PAGE_READWRITE, &old)) {
            Log("lp1 area: aArea_1_08 end timer %.0f -> never", *timer);
            *timer = 3.4e38f;
            VirtualProtect(timer, 4, old, &old);
        }
        return;
    }
    HookCode((void*)0x00889360, (void*)hkUpdate, (void**)&oUpdate, "aArea_1_08::vfunc_07 0x00889360");
}
