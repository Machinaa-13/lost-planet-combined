// No button mashing (Mods1, 2026-12-23; Version 1 accessibility list): holding the key does what tapping it fast does.
// Personal setting [Feel] HoldToMash=0 (default) | 1, SETTINGS > GAMEPLAY > HOLD INSTEAD OF MASHING.
//
// LP2 has no key repeat: a held key is one trigger (cPlayer mTrg +0x3C0, low / high word), and everything that wants
// mashing counts triggers. While one of these is asking for presses and its key is held (cPlayer mOn +0x3B8), the
// trigger bit is set kRate times a second for that one call and taken away after it, so nothing else sees it:
//   cThinkHuman::vfunc_05 0x00924460 task 8 (objects you work on), 0xC (repairing a Vital Suit from outside); task 9
//     (data posts) has its own setting, DataPostHold (datapost.cpp). The detour is sprint.cpp's (same function).
//   cThinkPlVs::vfunc_185 0x009447C0: repairing the suit you sit in (only while its press window +0x2558 runs)
//   cKeyCommand::CmdWork::vfunc_21 0x00F7D470: key command 8 = five quick presses (getting free from traps and grabs)
// Only this PC's own input; the game counts the presses as its own, so co-op needs nothing.
#include "feel.h"

namespace feel {

constexpr uintptr_t kLocalPlayer = 0x01852078;
constexpr int kOn = 0x3B8, kTrg = 0x3C0;
constexpr double kRate = 10.0;   // presses a second (DataPostHoldRate's default: a fast tapper)

static double g_last;

static bool Pulse() {
    double t = Now();
    if (t - g_last < 1.0 / kRate) return false;
    g_last = t;
    return true;
}
// Sets the held bits of <lo>/<hi> as triggers on <pl> when a press is due. Returns what was added.
static uint64_t Press(uint8_t* pl, uint32_t lo, uint32_t hi) {
    if (!pl || pl != *(uint8_t**)kLocalPlayer) return 0;
    uint64_t want = ((uint64_t)hi << 32 | lo) & *(uint64_t*)(pl + kOn), &trg = *(uint64_t*)(pl + kTrg);
    if (!want) return 0;
    if (want & trg) { g_last = Now(); return 0; }   // a real press: that one counts
    if (!Pulse()) return 0;
    trg |= want;
    g_set.mashPresses++;
    return want;
}
static void Release(uint8_t* pl, uint64_t added) {
    if (added) *(uint64_t*)(pl + kTrg) &= ~added;
}

uint64_t HoldMashBrain(uint8_t* think, uint8_t* unit) {   // sprint.cpp, before cThinkHuman::vfunc_05
    if (!g_set.holdToMash || !think || !unit) return 0;
    __try {
        uint8_t* pl = *(uint8_t**)kLocalPlayer;
        uint8_t* ctrl = pl ? *(uint8_t**)(pl + 0x480) : nullptr;
        if (!ctrl || *(uint8_t**)(ctrl + 0x40) != unit || think[0x98] != 1) return 0;
        // +0x9C = the task it runs now, +0x98 = that task's step (1 = working); +0x27 is only the next one
        if (think[0x9C] == 8) return Press(pl, 1, 0);
        if (think[0x9C] == 0xC) return Press(pl, 4 | 0x1000 | 0x100000, 0);   // by key set / input device
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}
void HoldMashBrainEnd(uint64_t added) { Release(*(uint8_t**)kLocalPlayer, added); }

using Vs_t = uint32_t(__fastcall*)(uint8_t*, void*, uint8_t*, uint8_t*);
static Vs_t oVs;
static uint32_t __fastcall hkVs(uint8_t* t, void* edx, uint8_t* a, uint8_t* suit) {
    uint64_t add = 0;
    uint8_t* pl = *(uint8_t**)kLocalPlayer;
    if (g_set.holdToMash) {
        __try {
            uint8_t* ctrl = pl ? *(uint8_t**)(pl + 0x480) : nullptr;
            if (ctrl && suit && *(uint8_t**)(ctrl + 0x40) == suit && *(float*)(suit + 0x2558) > 0.f) add = Press(pl, 0x10, 0x02000000);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    uint32_t r = oVs(t, edx, a, suit);
    Release(pl, add);
    return r;
}

using Cmd_t = uint32_t(__fastcall*)(uint8_t*);
static Cmd_t oCmd;
static uint32_t __fastcall hkCmd(uint8_t* w) {
    if (!g_set.holdToMash) return oCmd(w);
    uint8_t* pl = *(uint8_t**)(w + 8);
    uint64_t add = Press(pl, 1, 0);
    uint32_t r = oCmd(w);
    Release(pl, add);
    return r;
}

void HoldMashInstall() {
    HookCode((void*)0x009447C0, (void*)hkVs, (void**)&oVs, "cThinkPlVs::vfunc_185 0x009447C0 (HoldToMash: repair from inside)");
    HookCode((void*)0x00F7D470, (void*)hkCmd, (void**)&oCmd, "cKeyCommand mash command 0x00F7D470 (HoldToMash)");
    Log("feel: HoldToMash=%d (holdmash.cpp)", g_set.holdToMash);
}

}  // namespace feel
