// LP1's Akrid glow-map scale on every LP1 stage (Lumen11, 2026-12-02; the lead's item 0, Map111's s111 tour r10-r12).
// Notes: notes\engine\rendering.md "Akrid glow maps: LP2 already multiplies them by the albedo; the scale is the gap".
//
// Both games light an Akrid's slot-5 map (_TM) the same way: it is a LIGHT MAP added to the diffuse light, and the sum is
// multiplied by the albedo. LP1 XfMaterialStandard (shader10.arc, the SH-lit "AdditionalMap" variants, e.g. blob 0x11809c):
// diffuse += TM.r x gXfLightMapScale, colour = albedo x diffuse + specular. LP2's character pixel shaders with a
// tEmissionMap (RenderDoc, s111: a7206257c8a1b1fe, afd85e0d56cf74f7, 2bcae2b60af634dc): diffuse += TM.r x fLightMapScale
// (CBMaterial), colour = albedo x diffuse + specular: the same formula, NOT an emissive added on top.
// What differs is the scale. LP1 uCharacter::vfunc_19 0x0070A900 hands the shader the Akrid glow table's value TIMES the
// material's file colour (+0x60 = the file's floats 20..22); a class that never set its table entry (uAkrid::vfunc_216
// 0x007BB950 -> FUN_005D9DC0 default) gives (1, 1, 1) x file colour. LP2's uCharacter::vfunc_24 0x009AF090 instead STORES
// LP2's own class value (uAkrid::vfunc_77 0x00B16230: LP2's colour curves, e.g. (1.96, 0.86, 0) on the s111 uAk01) into
// +0x60, replacing the file colour: LP2's Akrid read darker / browner / redder than LP1's on LP1 stages.
// LP1's table users in Missions 0 / 1: uAk09 (Dongo, update 0x00754B00: FUN_007BBB20(material 2, life / max life):
// f = clamp((r - 0.2) x 1.25, 0, 1), scale (a, a f, a f) with a = ((1 - r) + 1) x 3), uAk10 (Green Eye,
// lp1_greeneye.cpp) and uAk15 = our uAk40 (lp1_akfix.cpp). Everything else: (1, 1, 1) x file colour.
// Here: uCharacter::vfunc_24 is hooked; on an LP1 stage, for an Akrid (type 0x03xxxxxx) whose glow LP2 drives (mUCharFlag2
// +0xD84 bit 28), +0x60..+0x68 becomes LP1's scale x the material's file colour after LP2's own write. The file colour is
// remembered per material the first time it is seen (before LP2's first write) and again whenever the slot holds
// something other than the value written last (a material made anew). Left alone: the Green Eye and uAk40 (their own
// LP1 rules in the vfunc_77 hook).
// The nests uAk0D (Hive7 2026-12-22, s111-OB04): were left alone while Map111's bake stood in for LP1's glow. But LP2 writes
// its own pulsing orange, up to (2.7, 1.2, 0), into the nests near the player (LP1: file colour (0.8, 0.24, 0)), so on
// s111 they follow the same rule now and lp1_boss.py's bake is refitted for it. Other stages' nests have no bake and keep
// LP2's glow: LP1's weaker one alone would leave them nearly black. [LP1Test] NestGlowLp1=0: LP2's value on the nests.
// [LP1Test] AkridGlowLp1=1 (0 = LP2's values). Counters: Lp1AkGlowWrites() / Lp1AkGlowMaterials().
#include "../lpc.h"
#include "mission.h"
#include "lp1_greeneye.h"
#include "../lp2_locks.h"
#include <unordered_map>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up

namespace {

using u8 = unsigned char;
struct Mat { float file[3]; float last[3]; };
std::unordered_map<u8*, Mat> g_mats;
SRWLOCK g_lock = SRWLOCK_INIT;
bool g_on = true, g_nest = true;
volatile LONG g_writes, g_skipped;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool LifeOf(u8* self, float* life) {
    Lp2LockSnap snap;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { *life = ((float(__thiscall*)(u8*))0x009B6F80)(self); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_akglow.cpp LifeOf")) { return false; }
}
bool Wr3(u8* p, const float* v) {
    __try { ((float*)p)[0] = v[0]; ((float*)p)[1] = v[1]; ((float*)p)[2] = v[2]; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

using V24_t = void(__fastcall*)(u8* self, void* edx, u8* mat);
V24_t oV24;

// its own function: a std::string in hkV24 would clash with the __try there (C2712)
bool NestStage() { return Lp1MissionStage() == "s111"; }

void __fastcall hkV24(u8* self, void* edx, u8* mat) {
    DWORD flag2 = 0, type = 0;
    unsigned cls = 0;
    bool mine = g_on && mat && self && Rd(self + 0xD84, &flag2) && (flag2 & 0x10000000) && Rd(self + 0x1C, &type) &&
                (type >> 24) == 3 && (cls = (type >> 16) & 0xFF) != 0x40 && (cls != 0x0D || (g_nest && NestStage())) && Lp1BossStageUp();
    if (!mine) { oV24(self, edx, mat); return; }
    float cur[3] = {};
    DWORD w0 = 0;
    if (!Rd(mat + 0x60, &cur[0]) || !Rd(mat + 0x64, &cur[1]) || !Rd(mat + 0x68, &cur[2]) || !Rd(mat + 0x10, &w0)) {
        oV24(self, edx, mat); return;
    }
    unsigned id = (w0 >> 15) & 0xFF;
    float tmp[4];
    if (Lp1GreenEyeGlow(self, id, tmp)) { InterlockedIncrement(&g_skipped); oV24(self, edx, mat); return; }   // its own rule
    float file[3];
    AcquireSRWLockExclusive(&g_lock);
    auto it = g_mats.find(mat);
    if (it == g_mats.end() || memcmp(it->second.last, cur, sizeof cur)) {
        if (g_mats.size() > 50000) g_mats.clear();
        Mat m; memcpy(m.file, cur, sizeof cur); memcpy(m.last, cur, sizeof cur);
        it = g_mats.insert_or_assign(mat, m).first;
    }
    memcpy(file, it->second.file, sizeof file);
    ReleaseSRWLockExclusive(&g_lock);
    oV24(self, edx, mat);
    float s[3] = {1.f, 1.f, 1.f};
    if (cls == 0x09 && id == 2) {   // LP1 uAk09 0x00754B00 -> FUN_007BBB20(2, life / max life)
        float life = 0.f, maxl = 0.f;
        if (!LifeOf(self, &life)) return;
        Rd(self + 0x18D4, &maxl);
        float r = maxl != 0.f ? life / maxl : 0.f;
        float f = r < 0.2f ? 0.f : (r - 0.2f) * 1.25f;
        if (f > 1.f) f = 1.f;
        float a = ((1.f - r) + 1.f) * 3.f;
        s[0] = a; s[1] = a * f; s[2] = a * f;
    }
    float v[3] = {s[0] * file[0], s[1] * file[1], s[2] * file[2]};
    if (!Wr3(mat + 0x60, v)) return;
    AcquireSRWLockExclusive(&g_lock);
    auto j = g_mats.find(mat);
    if (j != g_mats.end()) memcpy(j->second.last, v, sizeof v);
    ReleaseSRWLockExclusive(&g_lock);
    InterlockedIncrement(&g_writes);
}

}  // namespace

long Lp1AkGlowWrites() { return g_writes; }
long Lp1AkGlowMaterials() { AcquireSRWLockShared(&g_lock); long n = (long)g_mats.size(); ReleaseSRWLockShared(&g_lock); return n; }

void Lp1AkGlowInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"AkridGlowLp1", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    g_nest = GetPrivateProfileIntW(L"LP1Test", L"NestGlowLp1", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (!g_on) { Log("lp1 akglow: [LP1Test] AkridGlowLp1=0: LP2's Akrid glow-map scales on LP1 stages"); return; }
    bool ok = HookCode((void*)0x009AF090, (void*)hkV24, (void**)&oV24,
                       "uCharacter::vfunc_24 0x009AF090 (LP1 Akrid glow-map scale x file colour on LP1 stages, Lumen11)");
    Log("lp1 akglow: [LP1Test] AkridGlowLp1=1 (LP1's glow table x file colour for LP2 Akrid on LP1 stages)%s", ok ? "" : ": HOOK FAILED");
}
