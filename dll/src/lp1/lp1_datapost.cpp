// LP1 data posts on LP1 stages (Map223, 2026-12-02; s223 review pairs r21 / r23 / r24 / cp1 in
// work\scratch\map223\review\pairs).
//
// 1. No goal outline. LP1 draws its posts plain; ours had a white silhouette around every post, near or far. The outline
//    is LP2's: uCharacter::vfunc_05 0x009B3690 calls setOutlineByType 0x009B35F0, which gives every object whose type
//    id is 0x0671xxxx (uOm71xx: data posts) outline style 3 (+0xCEE mOutlineFilterUniqueId = outlineFilterId(3) =
//    3 * 64 + 1 = 193). The uCharacter ctor 0x009AB1F0 leaves the id at -1 (= no outline). On LP1 stages each mission
//    frame puts uOm71xx units back to -1 (+0xCEE, and +0xCE6 Org, so FUN_009ADF20's clear rule can't bring 193 back).
//    LP2 chapters keep it. [LP1Test] Lp1DataPostOutline=0 (1 = keep LP2's outline). [Feel] ObjectiveMarkers=1 (the V1
//    "objective markers" Modern feel toggle; default 0 = LP1) also keeps it. Both read at every LP1 stage load.
// 2. LP1's idle glow (round 2). LP1's post that isn't captured spawns effect 0x50000EA (captureUpdate 0x00877DA0, offline
//    branch; FUN_0067C1C0's switch: group 1 of sl_OM om710002): a big glow sprite on joint 6 and an upward trail, the lit
//    orange cap and the beam above it. work\lp1-port\lp1_postfx.py converts it to lpc\fx\unit\post_idle.efl (joint
//    offsets from LP2's post model, steady); each uOm7100 on an LP1 stage gets one, kept until the stage goes. (The
//    textures are not it: LP1's om7100 BM / MM average the same as LP2's.) LP2's own blue lamps stay (resident effect).
//    [LP1Test] Lp1PostGlow=1.
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace {

typedef unsigned char u8;
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;
constexpr int kTypeId = 0x1C, kOutlineId = 0xCEE, kOutlineOrg = 0xCE6;
constexpr DWORD kOm7100Vtable = 0x01562788;
int g_outline = 0;      // 1 = keep LP2's outline
int g_glow = 1;         // [LP1Test] Lp1PostGlow
long g_cleared = 0;
bool g_logged;

using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Spawn_t = u8*(__thiscall*)(void* mgr, void* efl, const float* pos, const float* rot, uint32_t p4, float loopFrame);
constexpr uintptr_t kGetResource = 0x0049FE10, kResMgr = 0x018D0CCC, kSpawn = 0x008424A0, kEffectMgr = 0x018DE7F0;
constexpr uintptr_t kEflGetDTI = 0x0067FA10, kTexGetDTI = 0x00544790, kEanGetDTI = 0x00756080;   // as lp1_doorlamps.cpp
constexpr int kEffectLine = 0x30;
void* g_efl;
bool g_loaded;
struct Glow { u8* fx; unsigned exits; };
std::map<u8*, Glow> g_glows;   // post -> its glow (this area instance)
int g_glowSpawned;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool IsPost(u8* u) {   // setOutlineByType's test: category 6, model byte 0x71
    DWORD fl = 0, id = 0;
    if (!Rd(u + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2) || !Rd(u + kTypeId, &id)) return false;
    return (id >> 24) == 6 && ((id >> 16) & 0xFF) == 0x71;
}

// ---- the glow (the same spawn / follow / alive steps as lp1_doorlamps.cpp's lamps)
bool FileThere(const std::string& rel, const wchar_t* ext) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w + ext).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
void* DtiFrom(uintptr_t getDti) {   // the getDTI stub is "mov eax, imm32; ret"
    __try { const u8* q = (const u8*)getDti; return q[0] == 0xB8 ? *(void**)(q + 1) : nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void* LoadRes(uintptr_t getDti, const std::string& path) {
    const wchar_t* ext = getDti == kTexGetDTI ? L".tex" : getDti == kEanGetDTI ? L".ean" : L".efl";
    if (!FileThere(path, ext)) return nullptr;   // a missing file is fatal to LP2's loader
    void* dti = DtiFrom(getDti);
    void* mgr = nullptr;
    if (!dti || !Rd((void*)kResMgr, &mgr) || !mgr) return nullptr;
    Lp2LockSnap snap;
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, dti, path.c_str(), 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_datapost.cpp LoadRes")) { return nullptr; }
}
void LoadGlow() {
    g_loaded = true;
    int ok = 0, n = 0;
    if (FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\fx\\unit\\post_fx.txt").c_str(), L"rb")) {   // textures first
        char line[512], cls[32], path[300];
        while (fgets(line, sizeof(line), f))
            if (sscanf_s(line, "res %31s %299s", cls, (unsigned)sizeof(cls), path, (unsigned)sizeof(path)) == 2) {
                n++;
                if (LoadRes(!strcmp(cls, "rTexture") ? kTexGetDTI : kEanGetDTI, path)) ok++;
            }
        fclose(f);
    }
    g_efl = LoadRes(kEflGetDTI, "lpc\\fx\\unit\\post_idle");
    Lp1MissionLog("map223: data post glow list %s, %d / %d textures + anims (work\\lp1-port\\lp1_postfx.py)",
                  g_efl ? "ok" : "missing", ok, n);
}
bool FxAlive(u8* fx, unsigned exits) {
    u8* su = nullptr;
    u8* e = nullptr;
    if (!fx || exits != AreaExitCount() || !Rd((void*)kPlanetUnit, &su) || !su || !Rd(su + 0x20 + kEffectLine * 0x18 + 0xC, &e)) return false;
    for (int guard = 0; e && guard < 16384; guard++) {
        if (e == fx) return true;
        if (!Rd(e + 0xC, &e)) break;
    }
    return false;
}
void FxFollow(u8* fx, u8* post) {
    __try { memcpy(fx + 0x30, post + 0x30, 12); memcpy(fx + 0x40, post + 0x40, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
u8* FxSpawn(void* efl, u8* post) {
    void* mgr = nullptr;
    float p[4] = {}, r[4] = {};
    if (!Rd((void*)kEffectMgr, &mgr) || !mgr || !efl || !Rd(post + 0x30, &p[0]) || !Rd(post + 0x34, &p[1]) || !Rd(post + 0x38, &p[2])) return nullptr;
    u8* u = nullptr;
    Lp2LockSnap snap;
    __try { u = ((Spawn_t)kSpawn)(mgr, efl, p, r, 0, 0.f); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_datapost.cpp FxSpawn")) { u = nullptr; }
    if (u) FxFollow(u, post);
    return u;
}
void GlowPost(u8* post) {
    if (!g_loaded) LoadGlow();
    if (!g_efl) return;
    auto it = g_glows.find(post);
    if (it != g_glows.end() && FxAlive(it->second.fx, it->second.exits)) { FxFollow(it->second.fx, post); return; }
    if (u8* fx = FxSpawn(g_efl, post)) {
        g_glows[post] = Glow{fx, AreaExitCount()};
        if (g_glowSpawned++ < 8) Lp1MissionLog("map223: data post %p: LP1 idle glow on (om710002 group 1)", post);
    }
}

void OnFrame(const char*, double, float) {
    if (g_outline && !g_glow) return;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            if (IsPost(u)) {
                DWORD vt = 0;
                if (g_glow && Rd(u, &vt) && vt == kOm7100Vtable) GlowPost(u);
                short id = -1;
                if (!g_outline && Rd(u + kOutlineId, &id) && id != -1) {
                    __try { *(short*)(u + kOutlineId) = -1; *(short*)(u + kOutlineOrg) = -1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
                    g_cleared++;
                    if (!g_logged) { g_logged = true; Lp1MissionLog("map223: data post %p: LP2 outline %d cleared (LP1 has none)", u, id); }
                }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
}
void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_outline = GetPrivateProfileIntW(L"LP1Test", L"Lp1DataPostOutline", 0, ini.c_str()) ||
                GetPrivateProfileIntW(L"Feel", L"ObjectiveMarkers", 0, ini.c_str());
    g_glow = GetPrivateProfileIntW(L"LP1Test", L"Lp1PostGlow", 1, ini.c_str());
}
void OnLoad(const char*) { ReadIni(); }
void OnUnload(const char*) {
    g_logged = false;
    g_glows.clear();   // the area's units (and our effects) are gone with it
}
const Lp1StageHook kHook = {"map223: LP1 data posts", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

long Lp1DataPostOutlinesCleared() { return g_cleared; }

void Lp1DataPostInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Log("lp1 data posts: LP2 goal outline %s, LP1 idle glow %s ([LP1Test] Lp1DataPostOutline / Lp1PostGlow, [Feel] "
        "ObjectiveMarkers)", g_outline ? "kept" : "cleared", g_glow ? "on" : "off");
}
