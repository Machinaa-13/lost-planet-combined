// Mission 0 parity fixes (Akfix, 2026-11-24). Notes: notes\lp1-missions.md "Green Eye's reach, s223 sounds and nests
// (Akfix, 2026-11-24)".
//
// s223-EN13: the tutorial Akrid's entrance sound. LP1 uAk09::vfunc_52 (0x00754930, the set-up at the wake) ends with
// playSeByName("EF\EF_AK09_TOJO\EF_AK09_TOJO", 0, unit, unit, 1) when the stage is 0x223 (and the unit's +0xB80 / +0xB84
// let it through: s223's one uAk09, group 20). LP2's uAk09::vfunc_52 has no such call, so ours was silent.
// Here: on s223, the first frame a uAk09 is awake (cUnit +0xD80 bit 21 clear, set-up done: +0x18 low byte set), the
// converted bank plays request 0 (lp1_audit.py writes lpc\voice\EF_AK09_TOJO; Lp1AudioCue "se EF_AK09_TOJO 0", 2D as
// every converted LP1 SE). Once per unit. [LP1Test] Ak09Tojo=1 (0 = off).
//
// s111-VI02: the boss's glowing sac. It is uAk40's own model (ak15, material 2: the abdomen sac, `_TM` glow, file glow
// colour (0.72, 0.59, 0) in LP1 and LP2 alike). Both games scale that colour per frame by life (the Akrid glow table,
// LP2 uAkrid +0x2318 / LP1 +0x1A1C, read by LP2 uAkrid::vfunc_77 0x00B16230 / LP1 uAkrid::vfunc_216 0x007BB950):
//   LP1 (uAk09 update 0x00754B00, also uAk15 / uAk40's) FUN_007BBB20(material 2, life ratio r):
//       f = clamp((r - 0.2) x 1.25, 0, 1), table = (255, 255 f, 255 f, intensity (2 - r) x 3) -> scale (a, a f, a f)
//       = white x 3 at full life: a bright yellow sac, going red and brighter as it is hurt.
//   LP2 (uAk09::vfunc_53 0x00A24070 -> FUN_00B163C0 -> FUN_00B14B10) uses LP2's Dongo colour curves (vtable +0x6BC..
//       +0x6C8): (227, 100, 0) x 3 at full life: the dull orange sac ours showed (measured 210 / 106 / 40 vs LP1's 238 /
//       198 / 96 in the same view).
// Here: vfunc_77 is hooked; for a uAk40 (type 0x0340xxxx) on an LP1 stage, material 2 gets LP1's value. [LP1Test]
// Ak40Glow=1 (0 = LP2's).
// GreenEye2 2026-11-29: LP1 hands the shader the table's scale TIMES the material's own colour: uCharacter::vfunc_19
// 0x0070A900 loads material +0x60 / +0x64 / +0x68 (the file's glow floats 20..22) and MULSS-es them by vfunc_216's
// scale (0x0070A9A9..0x0070AA02). LP2's uCharacter::vfunc_24 0x009AF090 instead STORES vfunc_77's value into +0x60..
// +0x68, so returning the scale alone replaced ak15's (0.72, 0.59, 0) with white x 3. Now: scale x file colour, as
// LP1 ([LP1Test] Ak40GlowFile=0.72,0.59,0; Ak40GlowMul=1, 0 = the scale alone as before). The Green Eye does the
// same in lp1_greeneye.cpp (Lp1GreenEyeGlow).
#include "../lpc.h"
#include "mission.h"
#include "lp1_voice.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "lp1_greeneye.h"   // GreenEye 2026-11-28
#include <unordered_set>

bool Lp1BossStageUp();   // lp1_boss.cpp: an LP1 stage is up (aArea_1_08 + an LP1 table set)

namespace {

using u8 = unsigned char;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // g_sPlanetUnit: line i at +0x20 + 0x18 i, first unit +0xC
constexpr int kAkridLine = 23;
bool g_tojo = true, g_ak40Glow = true;
float g_glowGain[3] = {1.f, 1.f, 1.f};   // [LP1Test] Ak40GlowGain=r,g,b on top of LP1's value (re-read every 2 s)
float g_glowFile[3] = {0.72f, 0.59f, 0.f};   // [LP1Test] Ak40GlowFile: ak15 material 2's file glow colour (LP1 = LP2)
bool g_glowMul = true;                        // [LP1Test] Ak40GlowMul (GreenEye2 2026-11-29)
double g_gainRead;
long g_glowCalls;
std::unordered_set<u8*> g_seen;
long g_played;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void OnLoad(const char*) { g_seen.clear(); }
void OnUnload(const char*) { g_seen.clear(); }

void ReadGain(double now) {
    if (now - g_gainRead < 2.0) return;
    g_gainRead = now;
    wchar_t b[64] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Ak40GlowGain", L"1,1,1", b, 64, (g_gameDir + L"\\LPC.ini").c_str());
    float v[3] = {1.f, 1.f, 1.f};
    if (swscanf_s(b, L"%f,%f,%f", &v[0], &v[1], &v[2]) == 3)
        for (int i = 0; i < 3; i++) g_glowGain[i] = v[i] >= 0.f && v[i] < 20.f ? v[i] : 1.f;
}

void OnFrameAny(const char*, double now, float) { ReadGain(now); }

void OnFrame(const char*, double, float) {
    if (!g_tojo) return;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 4000; n++) {
        DWORD type = 0, f = 0, d80 = 0, act = 0;
        if (Rd(u + 0x1C, &type) && (type & 0xFFFF0000) == 0x03090000 && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) &&
            Rd(u + 0xD80, &d80) && !((d80 >> 21) & 1) && Rd(u + 0x18, &act) && (act & 0xFF) && !g_seen.count(u)) {
            g_seen.insert(u);
            bool ok = Lp1AudioCue("se EF_AK09_TOJO 0");
            g_played++;
            Lp1MissionLog("akfix: uAk09 %p awake: SE EF_AK09_TOJO 0 %s (LP1 uAk09::vfunc_52 0x00754930 on s223)", u,
                          ok ? "played" : "FAILED (voices off or lpc\\voice\\EF_AK09_TOJO missing: lp1_audit.py)");
        }
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}

// ---- uAk40 sac glow (LP2 uAkrid::vfunc_77 0x00B16230: thiscall (float* out, unsigned material), RET 8)
using Glow_t = float*(__fastcall*)(u8* self, void* edx, float* out, unsigned mat);
Glow_t oGlow;
using GetLife_t = float(__thiscall*)(u8*);   // 0x009B6F80 (life is stored XOR-ed)
float* __fastcall hkGlow(u8* self, void* edx, float* out, unsigned mat) {
    float* r = oGlow(self, edx, out, mat);
    if (out && Lp1GreenEyeGlow(self, mat, out)) return r;   // GreenEye 2026-11-28: the Green Eye's sacs / core (lp1_greeneye.cpp)
    if (!g_ak40Glow || mat != 2 || !out) return r;
    DWORD type = 0;
    if (!Rd(self + 0x1C, &type) || (type & 0xFFFF0000) != 0x03400000 || !Lp1BossStageUp()) return r;
    float life = 0.f, maxl = 0.f;
    Lp2LockSnap lp2snap92;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { life = ((GetLife_t)0x009B6F80)(self); } __except (Lp2LockFault(GetExceptionCode(), lp2snap92, "lp1_akfix.cpp:92")) { return r; }
    Rd(self + 0x18D4, &maxl);
    float ratio = maxl != 0.f ? life / maxl : 0.f;
    float f = ratio < 0.2f ? 0.f : (ratio - 0.2f) * 1.25f;
    if (f > 1.f) f = 1.f;
    if (f < 0.f) f = 0.f;
    float a = ((1.f - ratio) + 1.f) * 3.f;   // LP1 table: (255, 255 f, 255 f, a) -> x a / 255
    out[0] = a * g_glowGain[0]; out[1] = f * a * g_glowGain[1]; out[2] = f * a * g_glowGain[2]; out[3] = 0.f;
    if (g_glowMul) for (int i = 0; i < 3; i++) out[i] *= g_glowFile[i];   // LP1 0x0070A900: scale x material +0x60
    g_glowCalls++;
    return r;
}

const Lp1StageHook kHook = {"akfix (s223 sounds)", "s223", OnLoad, OnFrame, nullptr, OnUnload};
const Lp1StageHook kHook111 = {"akfix (s111 boss glow gain)", "s111", nullptr, OnFrameAny, nullptr, nullptr};

}  // namespace

long Lp1AkfixTojoPlayed() { return g_played; }
long Lp1AkfixGlowCalls() { return g_glowCalls; }

void Lp1AkfixInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_tojo = GetPrivateProfileIntW(L"LP1Test", L"Ak09Tojo", 1, ini.c_str()) != 0;
    g_ak40Glow = GetPrivateProfileIntW(L"LP1Test", L"Ak40Glow", 1, ini.c_str()) != 0;
    g_glowMul = GetPrivateProfileIntW(L"LP1Test", L"Ak40GlowMul", 1, ini.c_str()) != 0;
    {
        wchar_t b[64] = {};
        GetPrivateProfileStringW(L"LP1Test", L"Ak40GlowFile", L"0.72,0.59,0", b, 64, ini.c_str());
        float v[3];
        if (swscanf_s(b, L"%f,%f,%f", &v[0], &v[1], &v[2]) == 3) for (int i = 0; i < 3; i++) g_glowFile[i] = v[i];
    }
    Lp1MissionAddHook(&kHook);
    Lp1MissionAddHook(&kHook111);
    ReadGain(1e9);
    bool hooked = HookCode((void*)0x00B16230, (void*)hkGlow, (void**)&oGlow, "uAkrid::vfunc_77 0x00B16230 (uAk40 sac glow as LP1, Akfix; + the Green Eye, GreenEye)");   // GreenEye 2026-11-28: always (Lp1GreenEyeGlow)
    Log("lp1 akfix: [LP1Test] Ak09Tojo=%d (s223 tutorial Akrid entrance SE), Ak40Glow=%d (s111 boss sac glow as LP1%s), "
        "Ak40GlowMul=%d (x file colour %.2f %.2f %.2f)", g_tojo, g_ak40Glow, g_ak40Glow ? (hooked ? ", hooked" : ", HOOK FAILED") : "",
        g_glowMul, g_glowFile[0], g_glowFile[1], g_glowFile[2]);
}
