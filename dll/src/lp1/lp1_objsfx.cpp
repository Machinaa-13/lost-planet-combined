// LP1 object sounds LP2's ported object code leaves out (Sound, 2026-11-24; parity s104-AU06).
//
// s104's 4 roof pieces (uOm8601, group 42, LP1 type 06 86 01 xx): when the roof Akrid breaks the warehouse skylight
// they drop. LP1 plays, at each piece, its bank OM\OM_8601 (LP1 SE "at a position", 0x0047D070): request 12 as they
// start to fall, 13 when they land. LP2's uOm8601 plays nothing (and doesn't move them where we can watch it); the
// moments are LP1's (OnFrame), played with sSound 0x00577060 (positional request, lpc\voice\sound\OM_8601P from
// work\lp1-port\lp1_se3d.py).
// Switch: [LP1Test] ObjectSfx=1 (0 = off). Door command: none (LPC.log "lp1 objsfx:" lines; door event cue_se).
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdint>
#include <cstring>
#include <array>
#include <map>
#include <vector>
#include <string>

namespace {

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound*
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
constexpr DWORD kPlanetUnit = 0x018D0CD0;
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const SePlayAt_t SePlayAt = (SePlayAt_t)0x00577060;   // sSound: SE request at a position (RET 0x18)

bool g_on = true;
volatile bool g_s104Up = false;   // s104 loaded (Lp1ObjSfxSubst)
volatile bool g_s111Up = false;   // s111 loaded
BYTE* g_nest = nullptr;           // lpc\voice\sound\OM_860FP
BYTE* g_bank = nullptr;
bool g_tried = false;
struct Piece { float y = 0, y0 = 0; bool seen = false, falling = false; int still = 0; double t = 0; };
std::map<u8*, Piece> g_pieces;
unsigned g_falls, g_lands;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap lp2snap51;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* sr = *kPlanetResource; return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap51, "lp1_objsfx.cpp:51")) { return nullptr; }
}
BYTE* Bank() {
    if (!g_tried) {
        g_tried = true;
        const char* path = "lpc\\voice\\sound\\OM_8601P";
        if (NativeFile(std::string(path) + ".spc") && NativeFile(std::string(path) + ".srq") && RawGet(kSpacDti, path))
            g_bank = RawGet(kSreqDti, path);
        Log("lp1 objsfx: bank %s %s", path, g_bank ? "ok" : "missing (work\\lp1-port\\lp1_se3d.py; relink the copy)");
    }
    return g_bank;
}
bool PlayAt(int req, const float* p) {
    BYTE* r = Bank();
    Lp2LockSnap lp2snap66;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; float q[4] = {p[0], p[1], p[2], 0.f}; SePlayAt(s, nullptr, r, req, -1, q, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap66, "lp1_objsfx.cpp:66")) { return false; }
}
bool CopyPath64(const BYTE* res, char* out) {
    __try { memcpy(out, res + 4, 64); out[64] = 0; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
template <class F> void EachUnit(F f) {   // sPlanetUnit move lines (as lp1_voice.cpp)
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            f(u);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}

bool g_flag = false;
struct Pending { double at; int req; float pos[3]; };
std::vector<Pending> g_pending;
void OnLoad(const char*) { g_pieces.clear(); g_pending.clear(); g_flag = Lp1MissionTest(13, 1); g_s104Up = true; }
// LP2's uOm8601 doesn't move the pieces where we can see it (they are drawn at the break, removed later), so the
// sounds follow LP1's moments (LP1k s104 run3): the roof breaks = mission 13/1 (uAk00 state10 step 5, with SE
// EF_AK00_TOJO 6): request 12 at each of group 42's pieces (all four in the same frame); they land 2.4 / 2.8 s later
// (request 13 x2 on the floor under them; LP1 also knocks a floor piece then: request 12 once more at 2.3 s).
void OnFrame(const char* stage, double now, float) {
    if (!g_on || !stage || strcmp(stage, "s104")) return;
    bool f = Lp1MissionTest(13, 1);
    if (f && !g_flag) {
        std::vector<std::array<float, 3>> roof;
        EachUnit([&](u8* u) {
            DWORD t = 0;
            float p[3];
            if (!Rd(u + 0x1C, &t) || (t & 0xFFFFFF00) != 0x06860100) return;   // uOm8601 (LP1 type 06 86 01 xx)
            if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
            unsigned char g = 0xFF;
            Rd(u + 0xCD1, &g);   // ObjSet group (as lp1_voice.cpp)
            if (g == 42) roof.push_back({p[0], p[1], p[2]});   // group 42: the skylight pieces (y -15100..-15180)
        });
        for (auto& r : roof) { PlayAt(12, r.data()); g_falls++; }
        Log("lp1 objsfx: s104 roof breaks (13/1): OM_8601 request 12 at %d roof piece(s); landing in 2.4 / 2.8 s", (int)roof.size());
        const float floorY = -17140.f;
        for (size_t i = 0; i < roof.size() && i < 2; i++)
            g_pending.push_back({now + (i ? 2.77 : 2.37), 13, {roof[i][0], floorY, roof[i][2]}});
        if (!roof.empty()) g_pending.push_back({now + 2.30, 12, {roof[0][0], floorY, roof[0][2]}});
    }
    g_flag = f;
    for (size_t i = 0; i < g_pending.size();) {
        if (now >= g_pending[i].at) {
            PlayAt(g_pending[i].req, g_pending[i].pos);
            if (g_pending[i].req == 13) g_lands++;
            Log("lp1 objsfx: OM_8601 request %d at %.0f %.0f %.0f", g_pending[i].req, g_pending[i].pos[0], g_pending[i].pos[1], g_pending[i].pos[2]);
            g_pending.erase(g_pending.begin() + i);
        } else i++;
    }
}
void OnUnload(const char*) { g_pieces.clear(); g_pending.clear(); g_s104Up = false; }
const Lp1StageHook kHook = {"object sounds (Sound)", "s104", OnLoad, OnFrame, nullptr, OnUnload};
const Lp1StageHook kHook111 = {"object sounds s111 (Sound)", "s111", [](const char*) { g_s111Up = true; }, nullptr, nullptr,
                               [](const char*) { g_s111Up = false; }};

}  // namespace

void Lp1ObjSfxInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"ObjectSfx", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    if (g_on) { Lp1MissionAddHook(&kHook); Lp1MissionAddHook(&kHook111); }
    Log("lp1 objsfx: %s ([LP1Test] ObjectSfx: s104 roof pieces OM_8601 12 / 13, positional)", g_on ? "on" : "off");
}
// Sound 2026-11-24: door "mission audio cue se3d <bank> <request> [m]" (lp1_voice.cpp): any positional LP1 bank of
// lpc\voice\sound\ (OM_8601P, OM_8317P, ...) at your position + m metres along x, to check it is heard and fades
namespace {
bool PlayRaw(BYTE* r, int req, const float* p) {
    Lp2LockSnap lp2snap143;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* s = *kSound; if (!s || !r) return false; SePlayAt(s, nullptr, r, req, -1, p, 0, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap143, "lp1_objsfx.cpp:143")) { return false; }
}
}  // namespace
bool Lp1ObjSfxTest(const char* bank, int req, float metres) {
    std::string path = std::string("lpc\\voice\\sound\\") + bank;
    if (!NativeFile(path + ".spc") || !NativeFile(path + ".srq") || !RawGet(kSpacDti, path.c_str())) return false;
    BYTE* r = RawGet(kSreqDti, path.c_str());
    u8* me = (u8*)Lp1MissionPlayer();
    float p[4] = {0, 0, 0, 0};
    if (!r || !me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return false;
    p[0] += metres * 100.f;
    if (!PlayRaw(r, req, p)) return false;
    Log("lp1 objsfx: test %s request %d at %.1f m", path.c_str(), req, metres);
    return true;
}

// Sound 2026-11-24: LP2's own uOm8601 asks for its bank sound\se\OM\OM_8601 request 80 as a piece breaks off and
// again as it lands (s104 run5: 120.75 / 123.08 s); LP1's pieces play LP1's OM_8601 12 / 13 (above). On s104 with
// ObjectSfx on, LP2's request is dropped (lp1_cuelog.cpp's hook on 0x00577060 asks here first).
// s111: LP2's uOm860f (the hive nests) plays its own bank sound\se\OM\OM_860F request 0 where LP1's plays its
// OM_860F request 12 (LP1k run3: 4 x 12 by the nests): on s111 LP2's request becomes LP1's, at the same position.
// Returns true when LP2's request is handled here (dropped or replaced).
bool Lp1ObjSfxSubst(const BYTE* res, int req, const float* pos) {
    if (!g_on || (!g_s104Up && !g_s111Up)) return false;
    char p[65] = {0};
    if (!CopyPath64(res, p)) return false;
    if (g_s104Up && req == 80 && _stricmp(p, "sound\\se\\om\\om_8601\\om_8601") == 0) return true;
    if (g_s111Up && req == 0 && _stricmp(p, "sound\\se\\om\\om_860f\\om_860f") == 0) {
        if (!g_nest) {
            const char* path = "lpc\\voice\\sound\\OM_860FP";
            if (NativeFile(std::string(path) + ".spc") && NativeFile(std::string(path) + ".srq") && RawGet(kSpacDti, path))
                g_nest = RawGet(kSreqDti, path);
            if (!g_nest) return false;   // no LP1 bank: LP2's sound stays
        }
        float q[4] = {pos ? pos[0] : 0.f, pos ? pos[1] : 0.f, pos ? pos[2] : 0.f, 0.f};
        PlayRaw(g_nest, 12, q);
        return true;
    }
    return false;
}
