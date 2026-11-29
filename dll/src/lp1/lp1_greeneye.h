// LP1's Green Eye (uAk10) weak points 1:1 (GreenEye, 2026-11-28): part-break / stage effects, the break SE, the
// sacs' and core's glow, switched-off hit shapes that let shots through. Code: lp1_greeneye.cpp. Notes:
// notes\engine\lp1.md "Green Eye break effects, sound, glow, shapes (GreenEye)".
#pragma once

// lp1_tough.cpp (Tough5's GeLook) -> lp1_greeneye.cpp. Any thread; queued, handled on the game thread.
void Lp1GreenEyeOnBreak(void* unit, int part);    // a weak part's life reached 0 (LP1 0x00781460)
void Lp1GreenEyeOnStage(void* unit, int stage);   // stage 1 (shell opens) / 2 (core) began (LP1 uAk10::vfunc_53)

// lp1_tough.cpp -> lp1_greeneye.cpp: the Green Eye's LP1 part state (false = not a Green Eye with LP1 look data)
struct Lp1GeState {
    int stage = 0;
    bool broken[12] = {};
    float ratio[12] = {};       // part life left / part life (LP1 0x00701D00 / 0x00701E20)
    bool shapeOn[64] = {};      // LP1's hit shape on/off (+0x87) for shapes 0x30..0x3D; others true
};
bool Lp1ToughGeState(void* unit, Lp1GeState* out);

// lp1_akfix.cpp's uAkrid::vfunc_77 hook asks here first: true = out[0..2] is LP1's glow scale for this material
bool Lp1GreenEyeGlow(void* unit, unsigned material, float* out);

void Lp1GreenEyeInstall();   // Lp1MissionInstall (mission.cpp)
