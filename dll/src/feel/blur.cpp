// Motion blur off everywhere (MotionBlur=0, the default).
//
// LP2 has one motion-blur pass, uMotionBlurFilter (camera blur + object stretch blur), with two scene wrappers:
//   uInGameMotionBlurFilter (gameplay): its update 0x008BDE40 maps sPlanetConfig +0x28 (Config.ini
//     MotionBlurQuality: 1 HIGH, 2 MIDDLE, 4 LOW, 8 NONE) to an enable flag; LOW and NONE already skip the draw.
//   uEventMotionBlurFilter (cutscenes): draws unless the setting is NONE.
// Both call the base draw uMotionBlurFilter::vfunc_09 (0x0046E1C0, __thiscall, one argument, RET 4). Skipping
// it is what the game itself does at NONE, so this is the game's own "off" path, applied to every instance,
// without changing Config.ini (the PC SETTINGS menu would otherwise save it).
#include "feel.h"

namespace feel {

using Draw_t = void(__fastcall*)(void*, void*, int);
static Draw_t oDraw;
static volatile LONG g_skipped;

static void __fastcall hkDraw(void* self, void* edx, int arg) {
    if (g_set.blurOff) {
        if (InterlockedIncrement(&g_skipped) == 1) Log("feel: motion blur draw skipped (MotionBlur=0)");
        return;
    }
    oDraw(self, edx, arg);
}

void BlurInstall() {
    if (!g_set.blurOff) return;  // MotionBlur=1: the game's own setting, nothing hooked
    HookCode((void*)kMotionBlurDraw, (void*)hkDraw, (void**)&oDraw, "feel: uMotionBlurFilter draw 0x0046E1C0");
}

}  // namespace feel
