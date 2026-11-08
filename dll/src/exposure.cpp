// Expo 2026-11-07: Settings > DISPLAY, per game (Chris: "LP1 and LP2 should have different exposure settings" / "and
// brightness too"): EXPOSURE (LP1) / (LP2), BRIGHTNESS (LP1) / (LP2), plus one GAMMA. Personal, live, saved to LPC.ini
// [Display] ExposureLP1 / ExposureLP2 (EV) / BrightnessLP1 / BrightnessLP2 / Gamma. The game is picked per frame: LP1
// while an LP1 redirect table is loaded (LP1 stages and their cut-scenes, our LP1 demos), LP2 otherwise (LP2 chapters,
// LP2's own cut-scenes). notes\engine\rendering.md "Exposure, brightness, gamma settings (Expo)", notes\lp1-look.md.
//
// EXPOSURE (EV, -2.0 .. +2.0, 0 = the game's own / LP1: our matched look): scene exposure BEFORE tone mapping, like a
//   camera. LP2 tone-maps with uToneMapControl mToneMapFactor[i] (+0x94) = 1 / (mMidGray (+0xBC) x adapted luminance
//   clamped to mMin / mMaxLuminance), computed in its update (vfunc_06 0x0047D640) and handed to the tone-map pass by
//   vfunc_14 0x0047DCD0 (thiscall, one argument = the draw context, ret 4) as one constant block (pointer at ctx +0xC54):
//     [0] 1 / (mCompressRange x f)  [1] mCompressRange x f  [2] 1 / f  [3] f.     (smaller f = brighter picture)
//   We hook vfunc_14 and, after the original wrote the block, divide f by 2^EV (and fix the derived values). The unit is
//   not changed: the area scheduler, LP2's eye adaptation (it measures the HDR scene before the tone map), Lumen2's
//   mMidGray writer (lp1_lights.cpp) and Lumen3's fixed LP1 exposure (mMin = mMaxLuminance) work underneath; EV
//   multiplies on top. Every uToneMapControl is covered, cut-scene ones too, also while the game is paused.
//   Bloom: its bright pass works on the exposed picture with a fixed threshold (measured in 1-1: +1 EV gave 5x the bloom
//   and twice the blooming area), so we scale uBloomFilter mBloomThrethold (+0x50) by 2^(EV x k) around its draw
//   (vfunc_09 0x0047B9D0, thiscall, one argument, ret 4). k = [Display] BloomFollow (default 0.5): 0 = the game's fixed
//   threshold (blooms out fast), 1 = the same highlights bloom at every EV (bloom stays flat), 0.5 = in between: more
//   highlights bloom as you raise the exposure, like a camera, without blowing out.
// BRIGHTNESS (0.50 .. 1.50, 1.00 = off): output black level AFTER tone mapping, like a monitor's brightness. White stays
//   white (highlight clipping unchanged): out = bl + (1 - bl) x in, bl = (BRIGHTNESS - 1) x 0.2 (1.50 lifts black to
//   0.10, 0.50 sinks it by 0.10). Applied through the scene's colour-correct pass (uColorCorrectFilter::vfunc_09
//   0x00479800, thiscall, one argument, ret 4): its colour matrix (+0x330, 4x4, rows = R G B inputs + translation row
//   +0x360) gets our map composed after it for the call, then the scheduler's matrix is put back.
// GAMMA (0.50 .. 2.00, 1.00 = off, both games): the same pass raises the scene to 1 / mGamma (+0x430, vector3); we
//   multiply mGamma by our value for the call. > 1 = brighter mid tones.
// Both colour-correct changes apply once per frame, to the area's own uPlanetColorCorrectFilter (or a plain
// uColorCorrectFilter); respawn / synchro overlays are left alone. Menus and HUD (Flash, our ImGui UI) are drawn after
// the scene filters: not affected.
// Migration (once): [LP1Look] Brightness (Lumen2, a multiplier on LP1's mMidGray = exactly an exposure multiplier)
// becomes ExposureLP1 = log2(Brightness), and [LP1Look] Brightness is set to 1.0.
#include "lpc.h"
#include <cmath>
#include <cstdlib>
#include <string>

namespace {

enum { kLP1 = 0, kLP2 = 1 };
volatile float g_ev[2];                 // [Display] ExposureLP1 / ExposureLP2
volatile float g_scale[2] = {1.f, 1.f}; // 2^EV
volatile float g_bright[2] = {1.f, 1.f};// [Display] BrightnessLP1 / BrightnessLP2
volatile float g_gamma = 1.f;           // [Display] Gamma
volatile float g_bloomK = 0.5f;         // [Display] BloomFollow
DWORD g_lastRead;                       // ini re-read (door "write ini:Display.ExposureLP2 1" applies within 2 s)
volatile LONG g_tmDraws, g_ccDraws, g_bloomDraws, g_ccApplied;
const wchar_t* kEvKey[2] = {L"ExposureLP1", L"ExposureLP2"};
const wchar_t* kBrKey[2] = {L"BrightnessLP1", L"BrightnessLP2"};

float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }
std::wstring IniStrW(const wchar_t* sec, const wchar_t* key) {
    wchar_t b[64];
    GetPrivateProfileStringW(sec, key, L"", b, 64, Ini().c_str());
    return b;
}
float IniFloat(const wchar_t* key, float def) {
    std::wstring s = IniStrW(L"Display", key);
    if (s.empty()) return def;
    float v = (float)_wtof(s.c_str());
    return std::isfinite(v) ? v : def;
}
int Game() { return Lp1TablesLoaded() ? kLP1 : kLP2; }

void SetEV(int g, float ev) {
    ev = Clamp(roundf(ev * 10.f) / 10.f, -2.f, 2.f);
    if (ev == g_ev[g]) return;
    g_ev[g] = ev;
    g_scale[g] = powf(2.f, ev);
    Log("exposure: %s %+.1f EV (x%.3f)", g ? "LP2" : "LP1", ev, (float)g_scale[g]);
}
void SetBright(int g, float b) {
    b = Clamp(roundf(b * 100.f) / 100.f, 0.5f, 1.5f);
    if (b == g_bright[g]) return;
    g_bright[g] = b;
    Log("exposure: %s brightness %.2f (black level %+.3f)", g ? "LP2" : "LP1", b, (b - 1.f) * 0.2f);
}
void SetGamma(float v) {
    v = Clamp(roundf(v * 100.f) / 100.f, 0.5f, 2.f);
    if (v == g_gamma) return;
    g_gamma = v;
    Log("exposure: gamma %.2f", v);
}

void ReadIni() {
    g_lastRead = GetTickCount();
    for (int g = 0; g < 2; g++) { SetEV(g, IniFloat(kEvKey[g], 0.f)); SetBright(g, IniFloat(kBrKey[g], 1.f)); }
    SetGamma(IniFloat(L"Gamma", 1.f));
    g_bloomK = Clamp(IniFloat(L"BloomFollow", 0.5f), 0.f, 1.f);
}
void MaybeReread() {
    if (GetTickCount() - g_lastRead > 2000) ReadIni();
}

// [LP1Look] Brightness (Lumen2's LP1 BRIGHTNESS row, a multiplier on mMidGray) -> [Display] ExposureLP1, once
void Migrate() {
    if (!IniStrW(L"Display", L"ExposureLP1").empty()) return;   // already set (by us or by hand): nothing to do
    std::wstring old = IniStrW(L"LP1Look", L"Brightness");
    float b = old.empty() ? 1.f : (float)_wtof(old.c_str());
    if (!(b >= 0.25f && b <= 4.f)) b = 1.f;
    float ev = Clamp(roundf(log2f(b) * 10.f) / 10.f, -2.f, 2.f);
    wchar_t v[32];
    swprintf_s(v, L"%.1f", ev);
    WritePrivateProfileStringW(L"Display", L"ExposureLP1", v, Ini().c_str());
    if (!old.empty() && b != 1.f) {
        WritePrivateProfileStringW(L"LP1Look", L"Brightness", L"1.0", Ini().c_str());
        Lp1LookSetBrightness(1.f);
        Log("exposure: migrated [LP1Look] Brightness %.2f -> [Display] ExposureLP1 %+.1f EV ([LP1Look] Brightness now 1.0)", b, ev);
    }
}

// ---------------------------------------------------------------- exposure: uToneMapControl::vfunc_14
using Draw_t = void(__fastcall*)(BYTE* self, void* edx, BYTE* ctx);
Draw_t oTmDraw, oCcDraw, oBloomDraw;
void __fastcall hkTmDraw(BYTE* self, void* edx, BYTE* ctx) {
    oTmDraw(self, edx, ctx);
    InterlockedIncrement(&g_tmDraws);
    MaybeReread();
    float s = g_scale[Game()];
    if (s == 1.f) return;
    __try {
        float* d = *(float**)(ctx + 0xC54);
        if (!d) return;
        float f = d[3] / s;
        if (!(f > 0.f) || !std::isfinite(f)) return;
        float c = d[1] / s;   // mCompressRange x f
        d[3] = f; d[2] = 1.f / f;
        if (c != 0.f && std::isfinite(c)) { d[1] = c; d[0] = 1.f / c; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// ---------------------------------------------------------------- bloom threshold: uBloomFilter::vfunc_09
void __fastcall hkBloomDraw(BYTE* self, void* edx, BYTE* ctx) {
    InterlockedIncrement(&g_bloomDraws);
    float k = g_bloomK, s = k == 0.f ? 1.f : k == 1.f ? g_scale[Game()] : powf(g_scale[Game()], k);
    float* t = nullptr;
    float save = 0.f, want = 0.f;
    if (s != 1.f) {
        __try { t = (float*)(self + 0x50); save = *t; want = save * s; *t = want; } __except (EXCEPTION_EXECUTE_HANDLER) { t = nullptr; }
    }
    oBloomDraw(self, edx, ctx);
    if (t) { __try { if (*t == want) *t = save; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
}

// ---------------------------------------------------------------- brightness + gamma: uColorCorrectFilter::vfunc_09
const void* g_vtOk[8]; int g_vtOkN;      // vtables of uPlanetColorCorrectFilter / uColorCorrectFilter
const void* g_vtNo[16]; int g_vtNoN;     // other colour-correct classes (respawn, synchro, ...)
unsigned g_ccFrame = ~0u;

bool Eligible(BYTE* self) {
    const void* vt = *(const void**)self;
    for (int i = 0; i < g_vtOkN; i++) if (g_vtOk[i] == vt) return true;
    for (int i = 0; i < g_vtNoN; i++) if (g_vtNo[i] == vt) return false;
    const char* name = "";
    using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
    BYTE* dti = ((GetDTI_t)(*(void***)self)[4])(self, nullptr);
    if (dti) name = *(const char**)(dti + 4);
    bool ok = !_stricmp(name, "uPlanetColorCorrectFilter") || !_stricmp(name, "uColorCorrectFilter");
    if (ok && g_vtOkN < 8) g_vtOk[g_vtOkN++] = vt;
    if (!ok && g_vtNoN < 16) g_vtNo[g_vtNoN++] = vt;
    Log("exposure: colour-correct class %s: brightness / gamma %s", name, ok ? "apply" : "left alone");
    return ok;
}

void __fastcall hkCcDraw(BYTE* self, void* edx, BYTE* ctx) {
    InterlockedIncrement(&g_ccDraws);
    float gam = g_gamma, bl = (g_bright[Game()] - 1.f) * 0.2f;
    bool doG = false, doB = false;
    float gSave[3] = {}, gWant[3] = {}, mSave[16] = {}, mWant[16] = {};
    float* gm = (float*)(self + 0x430);
    float* mx = (float*)(self + 0x330);
    __try {
        unsigned frame = *(unsigned*)0x018D0CC4;   // the renderer's frame stamp (render targets are stamped with it + 1)
        if ((gam != 1.f || bl != 0.f) && frame != g_ccFrame && Eligible(self)) {
            g_ccFrame = frame;
            if (gam != 1.f) {
                doG = true;
                for (int k = 0; k < 3; k++) { gSave[k] = gm[k]; gWant[k] = gm[k] * gam; gm[k] = gWant[k]; }
            }
            if (bl != 0.f) {   // out = bl + (1 - bl) x (the area's matrix applied to in), per R G B column
                doB = true;
                float a = 1.f - bl;
                for (int i = 0; i < 16; i++) mSave[i] = mx[i];
                for (int r = 0; r < 4; r++)
                    for (int c = 0; c < 4; c++)
                        mWant[r * 4 + c] = c < 3 ? mSave[r * 4 + c] * a + (r == 3 ? bl : 0.f) : mSave[r * 4 + c];
                for (int i = 0; i < 16; i++) mx[i] = mWant[i];
            }
            InterlockedIncrement(&g_ccApplied);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { doG = doB = false; }
    oCcDraw(self, edx, ctx);
    __try {   // the scheduler's values back, unless someone wrote new ones meanwhile
        if (doG) for (int k = 0; k < 3; k++) if (gm[k] == gWant[k]) gm[k] = gSave[k];
        if (doB) for (int i = 0; i < 16; i++) if (mx[i] == mWant[i]) mx[i] = mSave[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

}  // namespace

// game: 0 = LP1, 1 = LP2. Settings > DISPLAY writes the ini itself; these apply from the next frame.
float ExposureEV(int game) { return g_ev[game & 1]; }
void ExposureSetEV(int game, float ev) { SetEV(game & 1, ev); }
float ExposureBrightness(int game) { return g_bright[game & 1]; }
void ExposureSetBrightness(int game, float b) { SetBright(game & 1, b); }
float DisplayGamma() { return g_gamma; }
void DisplaySetGamma(float v) { SetGamma(v); }
int ExposureGame() { return Game(); }
void ExposureCounts(long* tm, long* cc, long* bloom, long* ccApplied) {
    if (tm) *tm = g_tmDraws;
    if (cc) *cc = g_ccDraws;
    if (bloom) *bloom = g_bloomDraws;
    if (ccApplied) *ccApplied = g_ccApplied;
}

void ExposureInstall() {
    Migrate();
    ReadIni();
    bool a = HookCode((void*)0x0047DCD0, (void*)hkTmDraw, (void**)&oTmDraw, "uToneMapControl::vfunc_14 0x0047DCD0 (exposure)");
    bool b = HookCode((void*)0x00479800, (void*)hkCcDraw, (void**)&oCcDraw, "uColorCorrectFilter::vfunc_09 0x00479800 (brightness / gamma)");
    bool c = HookCode((void*)0x0047B9D0, (void*)hkBloomDraw, (void**)&oBloomDraw, "uBloomFilter::vfunc_09 0x0047B9D0 (bloom threshold x exposure)");
    Log("exposure: LP1 %+.1f EV brightness %.2f, LP2 %+.1f EV brightness %.2f, gamma %.2f (hooks %s / %s / %s)",
        (float)g_ev[0], (float)g_bright[0], (float)g_ev[1], (float)g_bright[1], (float)g_gamma, a ? "ok" : "FAILED",
        b ? "ok" : "FAILED", c ? "ok" : "FAILED");
}
