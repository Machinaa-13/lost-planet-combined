// LP1's Akrid class-code sounds that aren't motion events (Sound14, 2026-12-22). Notes: notes\engine\sound.md
// "Akrid class-code sounds (Sound14)". The rules are LP1's; each hook sits on LP2's twin of the LP1 function.
//
//   LP1 function            LP2 twin                        what LP1 plays (AK_COMMON_00 = the class's slot 3)
//   uAk00 hit   0x00726EC0  uAk00::vfunc_178  0x009F1730    armour 2; else 4 + 0 (soft core out) or 4 + 10
//   uAk0B hit   0x00763500  uAk0B::vfunc_178  0x00A374E0    soft shape 0; else 4 + 7
//   uAk0D/0E hit 0x0076E2C0 vfunc_178         0x00A43D80    10
//   uAk15/40 hit 0x0079D8B0 uAk15::vfunc_178  0x00A6F1D0    core 0; plates 13; glowing plate own bank 0x5A + 5
//   uAk10 hit   0x007741C0  slot 178, asked in lp1_ak10.cpp weak point 5 + 0; else 2
//   uAk00 dying 0x0072DBA0 / dead 0x00730D30   0x009FAC50 / 0x009FECF0    0x1A / 0x1B, + 0x18 / 0x19 per arm it still has
//   uAk0B dying 0x00763CD0 / dead 0x00763D40   0x00A3DFA0 / 0x00A3E0C0    0x18 / 0x19, in the air 0x1F / 0x20
//   nests break 0x0076D360 / 0x0076E330        0x00A44370 / 0x00A46620    own bank 6 + 5 + 11
//   uAk09 sheds a plate 0x00757700             0x00A2AC60                 4 per plate
//   uAk00 loses a part  0x00731330             0x009FF750                 arms 4 + 11; armour 4..6 own bank 0x31
//
// LP1's uAk15 / uAk40 hit also asks AK_COMMON_00 0x70, past the end of the bank: silent in LP1, left out.
// Positions: LP1 takes the hit point on the shape; we take the hit's own point (hit +0x180 node, +0x20).
// Lp1UnitSfxPlayClass plays nothing for a class without a row in the stage's unitsfx.txt, so LP2's stages stay as they
// are. [LP1Test] AkridCodeSe=1. Log per kind: "lp1 aksound: ..." (first 40), counts by Lp1AkSoundCounts.
#include "../lpc.h"
#include "mission.h"
#include <cstring>

bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos);   // lp1_unitsfx.cpp

namespace {

using u8 = uint8_t;
int g_on = 1;
volatile LONG g_n, g_logged;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Vec(const u8* p, float o[3]) { return Rd(p, &o[0]) && Rd(p + 4, &o[1]) && Rd(p + 8, &o[2]); }

void Play(u8* u, int slot, int req, const float* p, const char* why) {
    if (!Lp1UnitSfxPlayClass(u, slot, req, p)) return;
    InterlockedIncrement(&g_n);
    if (InterlockedIncrement(&g_logged) > 40) return;
    uint32_t ty = 0;
    Rd(u + 0x1C, &ty);
    Log("lp1 aksound: %s: type %04X slot %d request %d at %.0f %.0f %.0f", why, (ty >> 16) & 0xFFFF, slot, req, p[0], p[1], p[2]);
}
void PlayAtUnit(u8* u, int slot, int req, const char* why) {
    float p[3];
    if (Vec(u + 0x30, p)) Play(u, slot, req, p, why);
}
bool JointAt(u8* u, int id, float o[3]) {   // +0x258 id map, +0x254 joints (0x90 each, world position +0x80)
    u8* map = nullptr; u8* j = nullptr; u8 i = 0xFF;
    return Rd(u + 0x258, &map) && Rd(u + 0x254, &j) && map && j && Rd(map + id, &i) && i != 0xFF && Vec(j + i * 0x90 + 0x80, o);
}

// ---- hits (slot 178, thiscall (hit), RET 4)
struct Hit { u8* node; int shape; uint32_t attr; float pos[3]; };
bool ReadHit(u8* u, u8* hit, Hit* h) {
    int st = 0;
    if (!u || !hit) return false;
    h->node = nullptr; h->attr = 0;
    if (Rd(hit + 0x184, &st) && st == 1) Rd(hit + 0x180, &h->node);
    __try { h->shape = ((int(__fastcall*)(u8*, void*, u8*))0x00F99140)(u + 0x10D0, nullptr, hit); }   // cHitList::shapeIndex
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (h->shape == -1) return false;
    if (h->node) { Rd(h->node + 0x58, &h->attr); return Vec(h->node + 0x20, h->pos); }
    return Vec(u + 0x30, h->pos);
}
bool AskSlot(u8* u, int off, uint32_t a) {   // a bool(int) class test
    __try { return (((int(__fastcall*)(u8*, void*, uint32_t))(*(void***)u)[off / 4])(u, nullptr, a) & 0xFF) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool GetsThrough(u8* u, uint32_t attr) {   // LP1 slot 196 (+0x310) = LP2 slot 209 (+0x344): the attack hurts this unit
    __try { return (((int(__fastcall*)(u8*, void*, uint32_t, uint32_t))(*(void***)u)[0x344 / 4])(u, nullptr, attr, 0xFFFFFFFF) & 0xFF) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}
bool PartGone(u8* u, int part) {   // LP1 0x00701E50 = LP2 0x009B75F0 (part), RET 4
    __try { return (((int(__fastcall*)(u8*, void*, int))0x009B75F0)(u, nullptr, part) & 0xFF) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}

using Hit_t = void(__fastcall*)(u8*, void*, u8*);
Hit_t oHit00, oHit0B, oHitNest, oHit15;

void __fastcall hkHit00(u8* u, void* edx, u8* hit) {
    Hit h;
    if (g_on && ReadHit(u, hit, &h)) {
        bool soft = AskSlot(u, 0x350, (uint32_t)h.shape);   // slot 212: the open core (LP1 slot 203, same rule)
        if (h.node && !soft && !GetsThrough(u, h.attr)) Play(u, 3, 2, h.pos, "hit (armour)");
        else {
            Play(u, 3, 4, h.pos, "hit");
            Play(u, 3, soft ? 0 : 10, h.pos, soft ? "hit (soft)" : "hit (hard)");
        }
    }
    oHit00(u, edx, hit);
}
void __fastcall hkHit0B(u8* u, void* edx, u8* hit) {
    Hit h;
    if (g_on && ReadHit(u, hit, &h) && h.node) {   // LP1 0x007BB320 / 0x007016A0 need the hit's node
        if (AskSlot(u, 0x350, (uint32_t)h.shape)) Play(u, 3, 0, h.pos, "hit (soft)");
        else { Play(u, 3, 4, h.pos, "hit"); Play(u, 3, 7, h.pos, "hit (hard)"); }
    }
    oHit0B(u, edx, hit);
}
void __fastcall hkHitNest(u8* u, void* edx, u8* hit) {
    Hit h;
    if (g_on && ReadHit(u, hit, &h)) Play(u, 3, 10, h.pos, "nest hit");
    oHitNest(u, edx, hit);
}
void __fastcall hkHit15(u8* u, void* edx, u8* hit) {
    Hit h;
    if (g_on && ReadHit(u, hit, &h) && h.node && h.shape >= 0 && h.shape <= 0x1A) {
        uint32_t mf = 0;
        Rd(u + 0x1138, &mf);
        if (h.shape == 0) Play(u, 3, 0, h.pos, "hit (core)");
        else if (h.shape >= 0x14 && h.shape <= 0x18 && (mf & 0x20)) { Play(u, 0, 0x5A, h.pos, "hit (glowing plate)"); Play(u, 3, 5, h.pos, "hit (glowing plate)"); }
        else Play(u, 3, 13, h.pos, "hit (plate)");
    }
    oHit15(u, edx, hit);
}

// ---- dying (slot 323, no arguments) / dead (slot 324, one argument)
using V0_t = void(__fastcall*)(u8*);
using V1_t = void(__fastcall*)(u8*, void*, int);
V0_t oDying00, oDying0B, oBreak0D, oBreak0E, oShed09, oPart00;
V1_t oDead00, oDead0B;
bool Airborne(u8* u) { uint32_t st = 0; return Rd(u + 0xCC0, &st) && (st & 0x40); }

void __fastcall hkDying00(u8* u) {
    if (g_on) {
        PlayAtUnit(u, 3, 0x1A, "dying");
        for (int part = 1; part >= 0; part--) if (!PartGone(u, part)) PlayAtUnit(u, 3, 0x18, "dying (arm)");
    }
    oDying00(u);
}
void __fastcall hkDead00(u8* u, void* edx, int a) {
    if (g_on) {
        PlayAtUnit(u, 3, 0x1B, "dead");
        for (int part = 1; part >= 0; part--) if (!PartGone(u, part)) PlayAtUnit(u, 3, 0x19, "dead (arm)");
    }
    oDead00(u, edx, a);
}
void __fastcall hkDying0B(u8* u) {
    if (g_on) PlayAtUnit(u, 3, Airborne(u) ? 0x1F : 0x18, "dying");
    oDying0B(u);
}
void __fastcall hkDead0B(u8* u, void* edx, int a) {
    if (g_on) PlayAtUnit(u, 3, Airborne(u) ? 0x20 : 0x19, "dead");
    oDead0B(u, edx, a);
}

// ---- nests break: the act's step 0 (+0x1B) runs once
void NestBreak(u8* u, V0_t orig) {
    u8 step = 0xFF;
    Rd(u + 0x1B, &step);
    if (g_on && step == 0) { PlayAtUnit(u, 0, 6, "nest breaks"); PlayAtUnit(u, 3, 5, "nest breaks"); PlayAtUnit(u, 3, 11, "nest breaks"); }
    orig(u);
}
void __fastcall hkBreak0D(u8* u) { NestBreak(u, oBreak0D); }
void __fastcall hkBreak0E(u8* u) { NestBreak(u, oBreak0E); }

// ---- parts: mIsPartsBreakReq +0x1956[n] == 1 is taken (and cleared) by the function
void __fastcall hkShed09(u8* u) {
    if (g_on) for (int i = 0; i < 4; i++) { u8 r = 0; if (Rd(u + 0x1956 + i, &r) && r == 1) PlayAtUnit(u, 3, 4, "plate off"); }
    oShed09(u);
}
void __fastcall hkPart00(u8* u) {
    if (g_on) {
        static const int joint[7] = {0x26, 0x22, -1, -1, 0x26, 0x22, 0x2B};
        for (int i = 0; i < 7; i++) {
            u8 r = 0; float p[3];
            if (joint[i] < 0 || !Rd(u + 0x1956 + i, &r) || r != 1 || !JointAt(u, joint[i], p)) continue;
            if (i < 2) { Play(u, 3, 4, p, "arm off"); Play(u, 3, 11, p, "arm off"); }
            else Play(u, 0, 0x31, p, "armour off");
        }
    }
    oPart00(u);
}

}  // namespace

// lp1_ak10.cpp's slot 178 (the Green Eye runs on LP2's uAk20 body): LP1 uAk10::vfunc_164
void Lp1AkSoundGreenEyeHit(void* unit, void* hit) {
    Hit h;
    if (!g_on || !ReadHit((u8*)unit, (u8*)hit, &h)) return;
    if (h.node && !GetsThrough((u8*)unit, h.attr)) return;
    if (h.shape >= 0x30 && h.shape <= 0x3D) { Play((u8*)unit, 3, 5, h.pos, "Green Eye weak point"); Play((u8*)unit, 3, 0, h.pos, "Green Eye weak point"); }
    else Play((u8*)unit, 3, 2, h.pos, "Green Eye armour");
}

// lp1_crumble.cpp's hkEmerge: the mound Akrid bursts out of the snow (LP1 uAk00 plays AK_0000 0x9B in that step)
void Lp1AkSoundBurst(void* unit) { if (g_on) PlayAtUnit((u8*)unit, 0, 0x9B, "bursts out of the snow"); }

long Lp1AkSoundCount() { return g_n; }

void Lp1AkSoundInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"AkridCodeSe", 1, ini.c_str());
    if (g_on <= 0) { Log("lp1 aksound: off ([LP1Test] AkridCodeSe=0)"); return; }
    struct { DWORD at; void* hk; void** o; const char* what; } T[] = {
        {0x009F1730, (void*)hkHit00, (void**)&oHit00, "uAk00::vfunc_178 0x009F1730 (LP1 hit SEs, Sound14)"},
        {0x00A374E0, (void*)hkHit0B, (void**)&oHit0B, "uAk0B::vfunc_178 0x00A374E0 (LP1 hit SEs, Sound14)"},
        {0x00A43D80, (void*)hkHitNest, (void**)&oHitNest, "uAk0D/0E vfunc_178 0x00A43D80 (LP1 nest hit SE, Sound14)"},
        {0x00A6F1D0, (void*)hkHit15, (void**)&oHit15, "uAk15::vfunc_178 0x00A6F1D0 (LP1 hive boss hit SEs, Sound14)"},
        {0x009FAC50, (void*)hkDying00, (void**)&oDying00, "uAk00::vfunc_323 0x009FAC50 (LP1 dying SEs, Sound14)"},
        {0x009FECF0, (void*)hkDead00, (void**)&oDead00, "uAk00::vfunc_324 0x009FECF0 (LP1 dead SEs, Sound14)"},
        {0x00A3DFA0, (void*)hkDying0B, (void**)&oDying0B, "uAk0B::vfunc_323 0x00A3DFA0 (LP1 dying SEs, Sound14)"},
        {0x00A3E0C0, (void*)hkDead0B, (void**)&oDead0B, "uAk0B::vfunc_324 0x00A3E0C0 (LP1 dead SEs, Sound14)"},
        {0x00A44370, (void*)hkBreak0D, (void**)&oBreak0D, "uAk0D break act 0x00A44370 (LP1 nest SEs, Sound14)"},
        {0x00A46620, (void*)hkBreak0E, (void**)&oBreak0E, "uAk0E break act 0x00A46620 (LP1 nest SEs, Sound14)"},
        {0x00A2AC60, (void*)hkShed09, (void**)&oShed09, "uAk09::vfunc_162 0x00A2AC60 (LP1 plate SE, Sound14)"},
        {0x009FF750, (void*)hkPart00, (void**)&oPart00, "uAk00::vfunc_162 0x009FF750 (LP1 part SEs, Sound14)"},
    };
    int ok = 0;
    for (auto& t : T) ok += HookCode((void*)(uintptr_t)t.at, t.hk, t.o, t.what) ? 1 : 0;
    Log("lp1 aksound: LP1 Akrid hit / death / nest / part sounds on: %d of %d hooks ([LP1Test] AkridCodeSe)", ok, (int)(sizeof T / sizeof T[0]));
}
