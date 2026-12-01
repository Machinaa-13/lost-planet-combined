// LP1's own models for uVs04 / uVs05 / uVsE3 on LP1 stages (VsModel2, 2026-11-26). Notes: notes\engine\rendering.md
// "VS models: LP1's extra bones (VsModel2)", notes\lp1-missions.md "LP1 VS models with all their bones (VsModel2)".
//
// Data: work\lp1-port\lp1_vs08.py --model vs05 | vs04 | vse3 -> lpc\vs\<name>\<name>_full.mod (+ textures). Those models
// carry LP2's class skeleton (vs22\vs05 26 bones, vs23\vs04 37, vse3 7) plus every LP1 bone LP2's lacks, with LP1's
// parents and bind (vs05 68 bones, vs04 70). Nothing of ours drives the extra bones: LP2's own vs04 / vs05 motion lists
// already carry LP1's tracks for them (arms 14..26), LP2's VS code aims the leg pistons 29/30 + 33/34 by joint ID
// (uVitalSuit::vfunc_88 0x00B672C0 / uVs05::vfunc_53 -> 0x00B37E50, the same calls as LP1's), and the rest keep their
// bind pose under their LP1 parent, which is what real LP1 does (measured: notes).
//
// How a unit gets the model: the same class-model step swap as lp1_squadlook.cpp does for uVs00 (Squad4 / VsModel):
// while uVs04 / uVs05 / uVsE3::vfunc_41 (the unit's class resource set-up; thiscall, plain RET) runs for a unit on an
// LP1 stage, the class model step FUN_00F8F380 (thiscall(cResMan; unit), RET 4; hooked in lp1_squadlook.cpp, which
// asks Lp1VsModelsApply below) sees LP1's model in the class holder (cResMan +4 -> +0x18) instead of LP2's; the holder
// gets LP2's model back when vfunc_41 returns. Our references to the models (and their textures) are taken once per run.
//
// Light: LP1 lights VSs like humans (mLightGroup 0x2002, VsLook); a VS wearing one of our LP1 models gets our humans'
// 0x12000 after its class vfunc_52 (uVs04 0x00B66A20 (shared by its clones), uVs05 0x00B6ED80, uVsE3 0x00C08AA0; all
// thiscall, plain RET), like lp1_squadlook.cpp's uVs00 hook.
//
// [LP1Test] Lp1VsModels=1 (0 = LP2's models), Lp1VsModelsLight=1. Door: vsmodel [status] | joints <unit addr|you>.
#include "../door/door_internal.h"
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include "../door/json.h"
#include <cstdint>
#include <string>
#include <vector>

void* Lp1VsModelsApply(unsigned char* resman, unsigned char* unit);   // lp1_squadlook.cpp's class-model step hook
bool Lp1VsModelsWanted();

namespace {

typedef unsigned char u8;
int g_on = 1, g_light = 1;

struct VsClass {
    const char* cls;        // LP2 class
    unsigned type;          // unit +0x1C high word
    u8* resman;             // the class cResMan (vfunc_41: MOV ECX before the model step)
    void* vfunc41;
    const char* model;      // our LP1 model
    const char* convert;    // the converter command that writes it
    void* held;             // our reference (kept for the run)
    bool tried;
    volatile LONG swaps;
};
VsClass g_cls[] = {
    {"uVs05", 0x0205, (u8*)0x0186B018, (void*)0x00B6EC90, "lpc\\vs\\vs05\\vs05_full", "--model vs05", nullptr, false, 0},
    {"uVs04", 0x0204, (u8*)0x0186AF30, (void*)0x00B66920, "lpc\\vs\\vs04\\vs04_full", "--model vs04", nullptr, false, 0},
    {"uVsE3", 0x02E3, (u8*)0x0186C4D8, (void*)0x00C08950, "lpc\\vs\\vse3\\vse3_full", "--model vse3", nullptr, false, 0},
};
const int kN = sizeof(g_cls) / sizeof(g_cls[0]);

using Bool_t = bool(__fastcall*)(u8* self, void* edx);
using Void_t = void(__fastcall*)(u8* self, void* edx);
Bool_t o41[kN];
Void_t o52[3];
using GetRes_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);

// the unit whose vfunc_41 runs now (game thread) and the swap made for it
u8* g_cur; int g_curCls = -1; u8* g_holder; void* g_old; unsigned g_oldC; bool g_swapped;
volatile LONG g_lights;

bool Rd(const void* p, unsigned* out) { __try { *out = *(const unsigned*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

bool LP1Stage() {   // an LP1 stage (also while its units are created, before the mission data loads)
    return Lp1TablesLoaded() && (Lp1MissionStage().size() || Lp1CurrentTable().find("redirect_env_full_s") != std::string::npos);
}
void* SafeRes(void* dti, const char* path) {
    Lp2LockSnap snap;
    __try {
        void* sr = *(void**)0x018D0CCC;
        return sr ? ((GetRes_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_vsmodels.cpp:SafeRes")) { return nullptr; }
}
bool FileThere(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    return GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) != INVALID_FILE_ATTRIBUTES;
}
std::vector<std::string> Textures(const char* model) {   // the .mod's texture list (header +0x1C count, +0x2C offset)
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model, model + strlen(model)) + L".mod";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return out;
    unsigned char h[0x80] = {};
    if (fread(h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h, "MOD", 3)) {
        unsigned n = *(unsigned*)(h + 0x1C), off = *(unsigned*)(h + 0x2C);
        if (n < 64 && !fseek(f, (long)off, SEEK_SET))
            for (unsigned i = 0; i < n; i++) { char b[65] = {}; if (fread(b, 1, 64, f) != 64) break; out.push_back(b); }
    }
    fclose(f);
    return out;
}
// LP2's loader makes a missing file a fatal error (Safety 2026-11-26): no .mod / texture on disk = don't ask at all.
void* Held(int i) {
    VsClass& c = g_cls[i];
    if (c.held || c.tried) return c.held;
    c.tried = true;
    std::string mod = std::string(c.model) + ".mod";
    if (!FileThere(mod)) { Log("lp1 vsmodels: %s MISSING (run work\\lp1-port\\lp1_vs08.py %s): %s keeps LP2's model", mod.c_str(), c.convert, c.cls); return nullptr; }
    std::vector<std::string> tex = Textures(c.model);
    for (auto& t : tex) {
        std::string f = t.find('.') == std::string::npos ? t + ".tex" : t;
        if (!FileThere(f)) { Log("lp1 vsmodels: %s MISSING (run work\\lp1-port\\lp1_vs08.py %s): %s keeps LP2's model", f.c_str(), c.convert, c.cls); return nullptr; }
    }
    for (auto& t : tex) SafeRes((void*)0x018E16B0, t.c_str());   // textures first (rTexture), kept: our reference
    c.held = SafeRes((void*)0x018E16D0, c.model);                 // rModel
    Lp1MissionLog("vsmodels: %s %s for %s", c.model, c.held ? "loaded" : "did NOT load (LP2's model stays)", c.cls);
    return c.held;
}

template <int I>
bool __fastcall hk41(u8* self, void* edx) {
    void* m = (g_on && LP1Stage()) ? Held(I) : nullptr;
    if (!m || g_cur) return o41[I](self, edx);
    g_cur = self; g_curCls = I; g_swapped = false;
    bool r = o41[I](self, edx);
    bool did = g_swapped;
    if (g_swapped) { __try { *(void**)(g_holder + 0x18) = g_old; *(unsigned*)(g_holder + 0xC) = g_oldC; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    g_swapped = false; g_cur = nullptr; g_curCls = -1;
    g_holder = nullptr;   // LiveUnit 2026-11-30: only used inside this vfunc_41 call (the sweep found it holding a freed part)
    LONG n = did ? InterlockedIncrement(&g_cls[I].swaps) : 0;
    void* now = nullptr; Rd(self + 0xE0, (unsigned*)&now);
    if (!did || n <= 64)
        Lp1MissionLog("vsmodels: %s %p set up %s (mpModel %p, LP1 model %p), resources %s", g_cls[I].cls, self,
                      did ? "with LP1's model" : "WITHOUT the swap (class model step not seen)", now, m, r ? "ok" : "FAILED");
    return r;
}
Bool_t const kHk41[kN] = {hk41<0>, hk41<1>, hk41<2>};

bool HeldModel(void* m) {
    if (!m) return false;
    for (auto& c : g_cls) if (c.held == m) return true;
    return false;
}
unsigned CopyJoints(unsigned arr, unsigned n, float (*buf)[22], unsigned* ids, unsigned* w4) {
    unsigned i = 0;
    __try {
        for (; i < n; i++) {
            const u8* J = (const u8*)(uintptr_t)(arr + 0x90 * i);
            ids[i] = J[7];                                   // bone ID (byte 3 of +4)
            w4[i] = *(const unsigned*)(J + 4);
            for (int k = 0; k < 4; k++) buf[i][k] = *(const float*)(J + 0x20 + 4 * k);
            for (int k = 0; k < 16; k++) buf[i][4 + k] = *(const float*)(J + 0x50 + 4 * k);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return i;
}
template <int I>
void __fastcall hk52(u8* self, void* edx) {
    o52[I](self, edx);
    if (!g_light) return;
    __try {
        if (HeldModel(*(void**)(self + 0xE0))) {
            *(unsigned*)(self + 0x14C) = 0x12000;
            if (InterlockedIncrement(&g_lights) <= 8)
                Lp1MissionLog("vsmodels: %p (LP1 model) light group 0x12000 (LP1: VSs share the humans' lights)", self);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void* const k52[3] = {(void*)0x00B6ED80, (void*)0x00B66A20, (void*)0x00C08AA0};   // uVs05, uVs04 (+ clones), uVsE3
Void_t const kHk52[3] = {hk52<0>, hk52<1>, hk52<2>};

}  // namespace

// lp1_squadlook.cpp's hook on the class model step FUN_00F8F380 asks this first: while our vfunc_41 runs for `unit`
// and the step is for its class cResMan, LP1's model goes into the holder (put back when vfunc_41 returns).
void* Lp1VsModelsApply(unsigned char* resman, unsigned char* unit) {
    if (!g_cur || unit != g_cur || g_curCls < 0 || g_swapped || resman != g_cls[g_curCls].resman) return nullptr;
    void* m = g_cls[g_curCls].held;
    if (!m) return nullptr;
    __try {
        u8* holder = *(u8**)(resman + 4);
        if (!holder || !*(void**)(holder + 0x18)) return nullptr;
        g_holder = holder; g_old = *(void**)(holder + 0x18); g_oldC = *(unsigned*)(holder + 0xC);
        *(void**)(holder + 0x18) = m;
        g_swapped = true;
        return m;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool Lp1VsModelsWanted() { return g_on != 0; }

void Lp1VsModelsInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1VsModels", 1, ini.c_str());
    g_light = GetPrivateProfileIntW(L"LP1Test", L"Lp1VsModelsLight", 1, ini.c_str());
    if (g_on) {
        for (int i = 0; i < kN; i++)
            HookCode(g_cls[i].vfunc41, (void*)kHk41[i], (void**)&o41[i], "VS class set-up vfunc_41 (LP1 VS models, VsModel2)");
        if (g_light)
            for (int i = 0; i < 3; i++)
                HookCode(k52[i], (void*)kHk52[i], (void**)&o52[i], "VS vfunc_52 light group (LP1 VS models, VsModel2)");
    }
    Log("lp1 vsmodels: [LP1Test] Lp1VsModels=%d Lp1VsModelsLight=%d (uVs05 / uVs04 / uVsE3 wear LP1's models on LP1 stages)", g_on, g_light);
}

// ---------------------------------------------------------------- door: vsmodel [status] | joints <addr|you>
namespace door {

Json VsModelCommand(const std::vector<std::string>& args, const std::string& agent) {
    (void)agent;
    std::string sub = args.empty() ? "status" : Lower(args[0]);
    Json j = Json::Object();
    j["ok"] = true;
    if (sub == "joints") {
        // one unit's joints: id, parent index, local quaternion (+0x20) and world matrix (+0x50) (unit +0x250 count,
        // +0x254 array of 0x90). Reads only (pipe thread): pair it with "time pause" for one frame's values.
        unsigned addr = 0;
        if (args.size() > 1 && Lower(args[1]) == "you") {
            void* p = Lp1MissionPlayer();
            addr = (unsigned)(uintptr_t)p;
        } else if (args.size() > 1) addr = strtoul(args[1].c_str(), nullptr, 0);
        unsigned n = 0, arr = 0;
        if (!addr || !Rd((u8*)addr + 0x250, &n) || !Rd((u8*)addr + 0x254, &arr) || !arr || n > 256) {
            j["ok"] = false; j["error"] = "vsmodel joints <unit addr|you>: no joint table"; return j;
        }
        char b[24]; _snprintf_s(b, _TRUNCATE, "0x%08X", addr); j["unit"] = Json(std::string(b));
        unsigned mdl = 0; Rd((u8*)addr + 0xE0, &mdl);
        j["lp1_model"] = HeldModel((void*)(uintptr_t)mdl);
        static float buf[256][22];
        static unsigned ids[256], w4[256];
        unsigned got = CopyJoints(arr, n, buf, ids, w4);
        if (got < n) { j["ok"] = false; j["error"] = "fault reading the joints"; }
        Json js = Json::Array();
        for (unsigned i = 0; i < got; i++) {
            Json e = Json::Array();
            e.push(Json(ids[i]));
            e.push(Json(w4[i]));
            for (int k = 0; k < 20; k++) e.push(Json(buf[i][k]));
            js.push(e);
        }
        j["format"] = "id, word +4, quat x y z w (+0x20), world 4x4 (+0x50)";
        j["joints"] = js;
        return j;
    }
    j["enabled"] = g_on; j["light"] = g_light;
    j["lp1_stage"] = LP1Stage();
    Json cl = Json::Array();
    for (auto& c : g_cls) {
        Json e = Json::Object();
        e["class"] = c.cls; e["model"] = c.model;
        char b[24]; _snprintf_s(b, _TRUNCATE, "%p", c.held); e["held"] = Json(std::string(b));
        e["swaps"] = (double)c.swaps;
        cl.push(e);
    }
    j["classes"] = cl;
    j["light_sets"] = (double)g_lights;
    if (sub != "status") { j["ok"] = false; j["error"] = "vsmodel [status] | joints <unit addr|you>"; }
    return j;
}
}  // namespace door
