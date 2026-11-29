// LP1 unit sounds on LP1 stages: footsteps and the step request, by LP1's rules and LP1's banks (Sound5, 2026-11-26;
// parity m01-AU07 / AU09, s223-AU10). Data: work\lp1-port\lp1_unitsfx.py (lpc\<stage>\sound\unitsfx.txt, unit\*,
// floormat.bin). Notes: notes\engine\sound.md "Unit sounds (Sound5)", notes\lp1-missions.md "Unit sounds (Sound5)".
//
// LP2's foot contact (uHuman::vfunc_236 0x00C76760, the same per-foot ground test as LP1's 0x00715A80) calls the
// unit's footstep SE, vtable slot 332 = uCharacterBase::vfunc_332 0x009B7C40 (thiscall unit, const float* pos, int
// joint, int material; RET 0xC; the same function in uHuman / uHm41 / uFighter). LP2's plays its own material bank
// (0x00834DD0) and the costume's leg bank (HM_2600_LEG_A ...); LP2's uHm41 (our squad) plays nothing.
// On an LP1 stage, for your character and the squad (uHm41 vtable 0x01514690), ours does LP1's 0x00690CF0 instead:
//   n = (LP1 joint 3 = LP2 joint 4 ? 1 : 0), LP1's "+ 2" (uFighter::vfunc_382 0x00718BA0: cUnit mRno == 1 / 0 / 2) left
//       out: rare in LP1, true for every walking unit in LP2 (see the hook);
//   the class's foot bank (MT_FOOT_BOOTS for you, MT_FOOT_HM41 for the squad) request n, and the stage's material bank
//   for the LP1 floor material under the foot (LP1's Havok ray from ~60 cm above to ~115 cm below the contact, the
//   material word of LP1's havsNNN = floormat.bin) request 0x10 + n; both random sets of LP1's own DNRS;
//   the class's slot-0 bank request `step` (128): LP1's walk / run motions ask for it within a frame of each
//   foot-down. It doesn't exist in HM_4100 / is kind 0 in HM_0000, so LP1 plays nothing there; ours asks the same
//   (same cue rows, same silence).
//   Units other than you farther than [LP1Test] UnitSfxCull (2500 cm, LP1's 25 m x the camera factor 1) are silent.
// LP1 plays these attached to the foot joint (sSound type 1 sub 2); ours plays them at the contact point (0x00577060,
// type 1 sub 1): a step is short, the difference is the few cm a foot moves while it sounds.
// Switch: [LP1Test] UnitSfx=1 (0 = LP2's own footsteps). LPC.log "lp1 unitsfx:" lines; door events cue_se.
#include "../lpc.h"
#include "mission.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound*
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
BYTE* const kSrndDti = (BYTE*)0x018E23FC;            // rSoundRandom::DTI (.srd)
constexpr DWORD kVtHm41 = 0x01514690;                // uHm41::vftable
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(BYTE* res);
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
using FootSe_t = void(__fastcall*)(u8* self, void* edx, const float* pos, int joint, int material);   // RET 0xC
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const Release_t Release = (Release_t)0x0049D2F0;
const SePlayAt_t SePlayAt = (SePlayAt_t)0x00577060;   // sSound: SE request at a position (RET 0x18)
FootSe_t oFootSe = nullptr;

bool g_on = true;
float g_cull = 2500.f;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGet(BYTE* dti, const char* path) {
    Lp2LockSnap snap;
    __try { BYTE* sr = *kPlanetResource; return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp RawGet")) { return nullptr; }
}
void RawRelease(BYTE* r) {
    if (!r) return;
    Lp2LockSnap snap;
    __try { Release(r); } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp Release")) {}
}

// ---------------------------------------------------------------- stage data
struct Bank {
    std::string path;
    BYTE* spc = nullptr; BYTE* srd = nullptr; BYTE* srq = nullptr;
    bool tried = false;
};
struct Klass { std::string se0, foot; };
struct Floor {
    std::vector<float> v;          // xyz (cm)
    std::vector<uint32_t> t;       // a, b, c, material
    std::vector<uint32_t> start, ref;
    float x0 = 0, z0 = 0, cell = 400; uint32_t nx = 0, nz = 0;
};
std::string g_stage;
std::map<std::string, Bank> g_banks;
std::map<std::string, Klass> g_classes;
std::string g_material[256];
int g_step = -1;
// Sound6 2026-11-26: Akrid motion SEs (LP1 playMotionSe 0x0068DDF0 by LP1's motion number and frame)
struct MotEv { int frame, slot, req, joint, atpos; };
struct AkClass {
    std::string se0, se3;
    std::map<int, int> remap;                 // our motion -> LP1's (uAk0D / uAk0E: lp1_akrid.AK0D_SLOTS)
    std::map<int, std::vector<MotEv>> ev;     // LP1 motion -> events in frame order
};
std::map<int, std::string> g_akType;          // unit type word >> 16 -> class
std::map<std::string, AkClass> g_akrid;
std::vector<std::string> g_drop;              // LP2 banks LP1 classes replace here (lower case paths)
struct UnitMot { int mot = -1; float frame = 0; unsigned seen = 0; };
// Sound7 2026-11-26: Akrid deaths (LP1 uAkrid vfunc_326 when it goes down, vfunc_327 when it is gone) and LP2 SE
// requests that LP1's own replace on LP1 stages (the machine gun's WP_10)
struct Death { int slot = 3, dying = -1, dead = -1; };
std::map<std::string, Death> g_death;
struct AkLife { std::string cls; float pos[3] = {0, 0, 0}; bool down = false; unsigned seen = 0; };
std::map<u8*, AkLife> g_akLife;
struct Subst { std::string lp2; int req; std::string b1; int r1; std::string b2; int r2; };
std::vector<Subst> g_subst;
unsigned g_deaths, g_substN;
std::map<u8*, UnitMot> g_unitMot;
unsigned g_tick, g_motSe, g_dropped, g_vsSteps;
// Sound6 2026-11-26: which LP2 motions your character and the squad play (layer 0), for the LP2 -> LP1 motion map:
// per (who, motion) the number of starts; logged at the stage's end ("lp1 unitsfx: motions")
std::map<std::pair<int, int>, unsigned> g_humMot;
std::map<u8*, int> g_humLast;
Floor g_floor;
unsigned g_steps, g_squadSteps, g_noMat, g_culled, g_plays;
double g_lastSummary;

BYTE* BankRes(const std::string& name) {
    auto it = g_banks.find(name);
    if (it == g_banks.end()) return nullptr;
    Bank& b = it->second;
    if (!b.tried) {
        b.tried = true;
        const std::string& p = b.path;
        if (NativeFile(p + ".spc") && NativeFile(p + ".srq") && (b.spc = RawGet(kSpacDti, p.c_str())) != nullptr) {
            if (NativeFile(p + ".srd")) b.srd = RawGet(kSrndDti, p.c_str());   // before the .srq: its loader asks the cache
            b.srq = RawGet(kSreqDti, p.c_str());
        }
        Log("lp1 unitsfx: bank %s %s%s", p.c_str(), b.srq ? "ok" : "missing (work\\lp1-port\\lp1_unitsfx.py; relink the copy)",
            b.srq && !b.srd ? " (no random sets)" : "");
    }
    return b.srq;
}
// Board3 2026-11-28: banks held for Lp1UnitSfxPlayerSe's longer climb / get-off SEs: our own reference taken at the first
// play on a stage and given back 15 s after that stage unloads (a voice still playing when OnUnload's ReleaseAll freed
// the bank: two crashes at a warp right after a climb, sResource::releaseResource / a stage object's first update)
struct HeldBank { BYTE* spc; BYTE* srd; BYTE* srq; ULONGLONG until; };
std::vector<HeldBank> g_held;
bool g_heldThisStage = false;
void ReleaseHeld(bool all) {
    ULONGLONG t = GetTickCount64();
    for (size_t i = 0; i < g_held.size();) {
        HeldBank& h = g_held[i];
        if (all || (h.until && t >= h.until)) {
            RawRelease(h.srq); RawRelease(h.srd); RawRelease(h.spc);
            g_held.erase(g_held.begin() + i);
        } else {
            i++;
        }
    }
}
void ReleaseAll() {
    for (auto& kv : g_banks) {
        RawRelease(kv.second.srq); RawRelease(kv.second.srd); RawRelease(kv.second.spc);
        kv.second.srq = kv.second.srd = kv.second.spc = nullptr;
    }
}

bool LoadFloor(const std::string& stage) {
    g_floor = Floor();
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\sound\\floormat.bin").c_str(), L"rb");
    if (!f) return false;
    struct { char m[4]; uint32_t ver, nv, nt; float x0, z0, cell; uint32_t nx, nz; } h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.m, "LPFM", 4) && h.ver == 1 && h.nx && h.nz &&
              (uint64_t)h.nx * h.nz < 4000000 && h.nv < 4000000 && h.nt < 4000000;
    if (ok) {
        g_floor.x0 = h.x0; g_floor.z0 = h.z0; g_floor.cell = h.cell; g_floor.nx = h.nx; g_floor.nz = h.nz;
        g_floor.v.resize((size_t)h.nv * 3);
        g_floor.t.resize((size_t)h.nt * 4);
        g_floor.start.resize((size_t)h.nx * h.nz + 1);
        ok = fread(g_floor.v.data(), 4, g_floor.v.size(), f) == g_floor.v.size() &&
             fread(g_floor.t.data(), 4, g_floor.t.size(), f) == g_floor.t.size() &&
             fread(g_floor.start.data(), 4, g_floor.start.size(), f) == g_floor.start.size();
        if (ok) {
            g_floor.ref.resize(g_floor.start.back());
            ok = fread(g_floor.ref.data(), 4, g_floor.ref.size(), f) == g_floor.ref.size();
        }
        for (size_t i = 0; ok && i < g_floor.t.size(); i += 4)
            ok = g_floor.t[i] < h.nv && g_floor.t[i + 1] < h.nv && g_floor.t[i + 2] < h.nv;
        for (size_t i = 0; ok && i < g_floor.ref.size(); i++) ok = g_floor.ref[i] < h.nt;
    }
    fclose(f);
    if (!ok) g_floor = Floor();
    return ok;
}
// LP1's material ray (0x00661760, called by 0x0070FB00): from 10 cm above its ground test's start (50 cm up from the
// foot) to 100 cm below its end (15 cm + down): about 60 cm above to 115 cm below the contact; the first triangle hit.
// (Our feet stand on the walk collision, which on s223's walkways is up to ~30 cm under LP1's Havok surface.)
int FloorMaterial(float x, float y, float z) {
    const Floor& F = g_floor;
    if (!F.nx) return -1;
    int gx = (int)floorf((x - F.x0) / F.cell), gz = (int)floorf((z - F.z0) / F.cell);
    if (gx < 0 || gz < 0 || gx >= (int)F.nx || gz >= (int)F.nz) return -1;
    size_t k = (size_t)gz * F.nx + gx;
    float top = y + 60.f, bot = y - 115.f, best = -1e30f;
    int mat = -1;
    for (uint32_t i = F.start[k]; i < F.start[k + 1]; i++) {
        const uint32_t* t = &F.t[(size_t)F.ref[i] * 4];
        const float* a = &F.v[(size_t)t[0] * 3]; const float* b = &F.v[(size_t)t[1] * 3]; const float* c = &F.v[(size_t)t[2] * 3];
        float d = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
        if (fabsf(d) < 1e-6f) continue;                        // vertical triangle: a vertical ray doesn't meet it
        float u = ((x - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (z - a[2])) / d;
        float v = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / d;
        if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) continue;
        float h = a[1] + u * (b[1] - a[1]) + v * (c[1] - a[1]);
        if (h <= top && h >= bot && h > best) { best = h; mat = (int)(t[3] & 0xFF); }
    }
    return mat;
}

bool PlayAt(const std::string& bank, int req, const float* p) {
    if (bank.empty() || bank == "-") return false;
    BYTE* r = BankRes(bank);
    if (!r) return false;
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; float q[4] = {p[0], p[1], p[2], 0.f}; SePlayAt(s, nullptr, r, req, -1, q, 0, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp PlayAt")) { return false; }
    g_plays++;
    return true;
}

void OnLoad(const char* stage) {
    ReleaseAll();
    g_banks.clear(); g_classes.clear();
    for (auto& m : g_material) m.clear();
    g_step = -1;
    g_akType.clear(); g_akrid.clear(); g_drop.clear(); g_unitMot.clear(); g_death.clear(); g_akLife.clear(); g_subst.clear();
    g_motSe = g_dropped = 0;
    g_stage = stage ? stage : "";
    g_steps = g_squadSteps = g_noMat = g_culled = g_plays = 0;
    g_lastSummary = 0;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(g_stage.begin(), g_stage.end()) + L"\\sound\\unitsfx.txt").c_str(), L"rb");
    if (!f) { Log("lp1 unitsfx: %s: no lpc\\%s\\sound\\unitsfx.txt (work\\lp1-port\\lp1_unitsfx.py): LP2's footsteps stay", g_stage.c_str(), g_stage.c_str()); g_stage.clear(); return; }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char a[64] = {0}, b[256] = {0}, c[64] = {0}, d[64] = {0}, e[64] = {0}, g[64] = {0}, h[64] = {0}, w[64] = {0};
        int n = 0, j = 0;
        if (sscanf_s(line, "bank %63s %255s", a, 64, b, 256) == 2) { g_banks[a].path = b; continue; }
        if (sscanf_s(line, "class %63s %63s %63s %63s %63s %63s %63s", a, 64, w, 64, c, 64, d, 64, e, 64, g, 64, h, 64) == 7)
            { g_classes[a] = Klass{c, h}; continue; }   // class <who> se0 <A> se3 <B> foot <C>
        if (sscanf_s(line, "material %d %63s", &n, a, 64) == 2 && n >= 0 && n < 256) { g_material[n] = a; continue; }
        if (sscanf_s(line, "step %d %d", &n, &j) == 2) { g_step = n; continue; }
        {   // akrid <cls> type <hex> se0 <A> se3 <B> [remap ours:lp1:frames,...]
            char t[16] = {0}, r[256] = {0};
            int k = sscanf_s(line, "akrid %63s type %15s se0 %63s se3 %63s remap %255s", a, 64, t, 16, c, 64, d, 64, r, 256);
            if (k >= 4) {
                AkClass& K = g_akrid[a];
                K.se0 = c; K.se3 = d;
                g_akType[(int)strtoul(t, nullptr, 16)] = a;
                for (char* q = r; k == 5 && *q;) {
                    int x = 0, y = 0, z = 0;
                    if (sscanf_s(q, "%d:%d:%d", &x, &y, &z) == 3) K.remap[x] = y;
                    char* comma = strchr(q, ',');
                    if (!comma) break;
                    q = comma + 1;
                }
                std::string lp2 = std::string("sound\\se\\ak\\") + c + "\\" + c;   // LP2's own class bank of that name
                for (auto& ch : lp2) ch = (char)tolower((unsigned char)ch);
                if (strcmp(a, "uAk10") == 0) lp2 = "sound\\se\\ak\\ak_2000\\ak_2000";       // ours: an LP2 uAk20 body
                if (strcmp(c, "-") != 0) g_drop.push_back(lp2);
                continue;
            }
            {   // death <cls> <slot> <dying> <dead>; subst <lp2 path> <req> <bank1|-> <req1> <bank2|-> <req2>
                Death D;
                if (sscanf_s(line, "death %63s %d %d %d", a, 64, &D.slot, &D.dying, &D.dead) == 4) { g_death[a] = D; continue; }
                Subst S{};
                char p2[128] = {0}, x[64] = {0}, y[64] = {0};
                if (sscanf_s(line, "subst %127s %d %63s %d %63s %d", p2, 128, &S.req, x, 64, &S.r1, y, 64, &S.r2) == 6) {
                    S.lp2 = p2; S.b1 = x; S.b2 = y;
                    for (auto& ch : S.lp2) ch = (char)tolower((unsigned char)ch);
                    g_subst.push_back(S);
                    continue;
                }
            }
            MotEv m{};
            int mot = 0;
            if (sscanf_s(line, "mse %63s %d %d %d %d %d %d", a, 64, &mot, &m.frame, &m.slot, &m.req, &m.joint, &m.atpos) == 7)
                { g_akrid[a].ev[mot].push_back(m); continue; }
        }
    }
    fclose(f);
    bool fl = LoadFloor(g_stage);
    int mats = 0;
    for (auto& m : g_material) mats += !m.empty();
    size_t nev = 0;
    for (auto& kv : g_akrid) for (auto& m : kv.second.ev) nev += m.second.size();
    Log("lp1 unitsfx: %s: %zu banks, %zu classes, %d materials, step request %d, floor %s (%zu triangles), %zu Akrid classes "
        "(%zu motion SEs), %zu LP2 banks replaced", g_stage.c_str(), g_banks.size(), g_classes.size(), mats, g_step,
        fl ? "ok" : "MISSING", g_floor.t.size() / 4, g_akrid.size(), nev, g_drop.size());
}
void OnUnload(const char*) {
    for (auto& h : g_held) if (!h.until) h.until = GetTickCount64() + 15000;   // Board3: after the stage's voices
    g_heldThisStage = false;
    if (!g_humMot.empty()) {
        std::string a[2];
        for (auto& kv : g_humMot) {
            char b[32];
            _snprintf_s(b, _TRUNCATE, " %X:%u", kv.first.second, kv.second);
            a[kv.first.first] += b;
        }
        Log("lp1 unitsfx: motions (LP2 number:starts) you:%s", a[0].c_str());
        Log("lp1 unitsfx: motions (LP2 number:starts) squad:%s", a[1].c_str());
        g_humMot.clear(); g_humLast.clear();
    }
    ReleaseAll();
    g_banks.clear(); g_classes.clear(); g_stage.clear(); g_floor = Floor();
    g_akType.clear(); g_akrid.clear(); g_drop.clear(); g_unitMot.clear(); g_death.clear(); g_akLife.clear(); g_subst.clear();
    Log("lp1 unitsfx: VS steps %u, Akrid deaths %u, LP2 requests replaced %u", g_vsSteps, g_deaths, g_substN);
    g_deaths = g_substN = 0;
    g_vsSteps = 0;
    Log("lp1 unitsfx: unloaded (%u steps, %u squad, %u without a material, %u culled, %u SE requests; %u Akrid motion SEs, %u LP2 SEs dropped)",
        g_steps, g_squadSteps, g_noMat, g_culled, g_plays, g_motSe, g_dropped);
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
template <class F> void EachUnit(F f) {   // sPlanetUnit move lines (as lp1_objsfx.cpp)
    u8* su = Ptr(0x018D0CD0);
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
bool JointPos(u8* u, int id, float out[3]) {   // LP1 0x006A1BD0 by joint id -> LP2 +0x258 id map, +0x254 joints (0x90)
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}
// One unit's layer-0 motion (+0x2A4 number, +0x2B8 frame): every LP1 event whose frame it passed since the last update
bool LifeOf(u8* u, float* out) {   // 0x009B6F80 (as lp1_squad.cpp's GetLife), thiscall, float
    using GetLife_t = float(__thiscall*)(u8*);
    Lp2LockSnap snap;
    __try { *out = ((GetLife_t)0x009B6F80)(u); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_unitsfx.cpp LifeOf")) { return false; }
}
void MotionSe(u8* u, const AkClass& K) {
    unsigned short mot = 0xFFFF; float fr = 0.f;
    if (!Rd(u + 0x2A4, &mot) || !Rd(u + 0x2B8, &fr) || (mot >> 8) != 0) return;   // bank 0 only (the class's own list)
    UnitMot& st = g_unitMot[u];
    st.seen = g_tick;
    int m = mot;
    auto rm = K.remap.find(m);
    int lp1 = rm != K.remap.end() ? rm->second : m;
    float from = st.mot == m ? st.frame : -1.f;
    bool wrap = st.mot == m && fr + 0.5f < st.frame;
    st.mot = m; st.frame = fr;
    auto it = K.ev.find(lp1);
    if (it == K.ev.end()) return;
    float p0[3];
    if (!Rd(u + 0x30, &p0[0]) || !Rd(u + 0x34, &p0[1]) || !Rd(u + 0x38, &p0[2])) return;
    for (const MotEv& e : it->second) {
        float f = (float)e.frame;
        bool hit = wrap ? (f > from || f <= fr) : (f > from && f <= fr);
        if (!hit) continue;
        float p[3] = {p0[0], p0[1], p0[2]};
        float j[3];
        if (JointPos(u, e.joint, j) && fabsf(j[0] - p0[0]) + fabsf(j[1] - p0[1]) + fabsf(j[2] - p0[2]) < 6000.f)
            { p[0] = j[0]; p[1] = j[1]; p[2] = j[2]; }
        static const std::string none;
        const std::string& bank = e.slot == 0 ? K.se0 : e.slot == 3 ? K.se3 : none;
        if (PlayAt(bank, e.req, p)) g_motSe++;
    }
}
void OnFrame(const char*, double now, float) {
    if (!g_held.empty()) ReleaseHeld(false);   // Board3
    if (g_stage.empty()) return;
    if (g_on && !g_akType.empty()) {
        g_tick++;
        EachUnit([&](u8* u) {
            DWORD t = 0;
            if (!Rd(u + 0x1C, &t) || (t >> 24) != 3) return;   // Akrid
            auto c = g_akType.find((int)((t >> 16) & 0xFFFF));
            if (c == g_akType.end()) return;
            auto k = g_akrid.find(c->second);
            if (k != g_akrid.end()) MotionSe(u, k->second);
            auto d = g_death.find(c->second);
            if (d != g_death.end() && k != g_akrid.end()) {
                AkLife& L = g_akLife[u];
                L.cls = c->second; L.seen = g_tick;
                Rd(u + 0x30, &L.pos[0]); Rd(u + 0x34, &L.pos[1]); Rd(u + 0x38, &L.pos[2]);
                float life = 1.f;
                if (!L.down && LifeOf(u, &life) && life <= 0.f) {
                    L.down = true;
                    unsigned char var = 0;
                    Rd(u + 0xB88, &var);   // uAk09: variants 16..18 die without it (LP1 0x00757D60)
                    bool skip = c->second == "uAk09" && var >= 0x10 && var <= 0x12;
                    if (!skip && PlayAt(d->second.slot == 0 ? k->second.se0 : k->second.se3, d->second.dying, L.pos)) g_deaths++;
                }
            }
        });
        for (auto it = g_akLife.begin(); it != g_akLife.end();) {
            if (it->second.seen == g_tick) { ++it; continue; }
            if (it->second.down) {   // gone after it died: LP1's vfunc_327
                auto d = g_death.find(it->second.cls);
                auto k = g_akrid.find(it->second.cls);
                if (d != g_death.end() && k != g_akrid.end())
                    PlayAt(d->second.slot == 0 ? k->second.se0 : k->second.se3, d->second.dead, it->second.pos);
            }
            it = g_akLife.erase(it);
        }
        for (auto it = g_unitMot.begin(); it != g_unitMot.end();) it = it->second.seen == g_tick ? std::next(it) : g_unitMot.erase(it);
    }
    if (g_on) {   // human motion census (squad = uHm41 vtable, you)
        u8* me = (u8*)Lp1MissionPlayer();
        EachUnit([&](u8* u) {
            DWORD vt = 0;
            if (!Rd(u, &vt) || (vt != kVtHm41 && u != me)) return;
            unsigned short mot = 0xFFFF;
            if (!Rd(u + 0x2A4, &mot)) return;
            int& last = g_humLast[u];
            if (last != (int)mot + 1) { last = (int)mot + 1; g_humMot[{u == me ? 0 : 1, (int)mot}]++; }
        });
    }
    if (now - g_lastSummary < 60.0) return;
    if (g_lastSummary > 0 && (g_steps || g_motSe))
        Log("lp1 unitsfx: %s: %u steps (%u squad), %u without a material, %u culled, %u SE requests; %u Akrid motion SEs (%zu units), %u LP2 SEs dropped",
            g_stage.c_str(), g_steps, g_squadSteps, g_noMat, g_culled, g_plays, g_motSe, g_unitMot.size(), g_dropped);
    g_lastSummary = now;
}
const Lp1StageHook kHook = {"unit sounds (Sound5)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

// Sound6 2026-11-26: a VS's steps (uVitalSuit's slot 332 is the same 0x009B7C40): LP1's 0x00690CF0 VS branch = the
// floor material's bank request 0x15 + (joint & 1) (LP1 adds 2 under mRno 1 / 0 / 2 as for humans: left out the same
// way); no foot bank. LP1 s223 tour: MT_METAL 21 / 22 under the VS. LP2's own VS steps are not played on LP1 stages.
bool VsStep(u8* self, const float* pos, int joint) {
    float p[3];
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return true;
    float uy = 0;
    if (Rd(self + 0x34, &uy) && fabsf(uy - p[1]) < 300.f) p[1] = uy;
    u8* me = (u8*)Lp1MissionPlayer();
    float m[3];
    if (me != self && me && Rd(me + 0x30, &m[0]) && Rd(me + 0x34, &m[1]) && Rd(me + 0x38, &m[2])) {
        float dx = p[0] - m[0], dy = p[1] - m[1], dz = p[2] - m[2];
        if (dx * dx + dy * dy + dz * dz > g_cull * g_cull) { g_culled++; return true; }
    }
    int mat = FloorMaterial(p[0], p[1], p[2]);
    g_vsSteps++;
    if (mat >= 0 && !g_material[mat].empty()) PlayAt(g_material[mat], 0x15 + (joint & 1), p);
    return true;
}

void __fastcall hkFootSe(u8* self, void* edx, const float* pos, int joint, int material) {
    const Klass* k = nullptr;
    bool squad = false;
    if (g_on && !g_stage.empty() && self && pos) {
        DWORD vt = 0, ty = 0;
        Rd(self, &vt);
        if (Rd(self + 0x1C, &ty) && (ty >> 24) == 2 && VsStep(self, pos, joint)) return;   // a VS
        void* me = Lp1MissionPlayer();
        auto it = g_classes.end();
        if ((void*)self == me) it = g_classes.find("player");
        else if (vt == kVtHm41) { it = g_classes.find("uHm41"); squad = true; }
        if (it != g_classes.end()) k = &it->second;
    }
    if (!k) { oFootSe(self, edx, pos, joint, material); return; }
    float p[3];
    if (!Rd(pos, &p[0]) || !Rd(pos + 1, &p[1]) || !Rd(pos + 2, &p[2])) return;
    // The height: the unit's own (its root stands on the floor). For the squad LP2 hands over a contact ~75 cm under
    // the floor on s223's walkways and ramps (its ground test's end point: LP1's walk SBC there is 1489, LP2's point
    // 1414; s223 run b), which put LP1's material ray under the floor.
    float uy = 0;
    if (Rd(self + 0x34, &uy) && fabsf(uy - p[1]) < 200.f) p[1] = uy;
    if (squad) {
        u8* me = (u8*)Lp1MissionPlayer();
        float m[3];
        if (me && Rd(me + 0x30, &m[0]) && Rd(me + 0x34, &m[1]) && Rd(me + 0x38, &m[2])) {
            float dx = p[0] - m[0], dy = p[1] - m[1], dz = p[2] - m[2];
            if (dx * dx + dy * dy + dz * dz > g_cull * g_cull) { g_culled++; return; }
        }
    }
    // LP1 adds 2 when uFighter::vfunc_382 (cUnit mRno == 1 / 0 / 2) holds; in LP1's logs that is rare (s223: never,
    // squad or Wayne; s104: a few of Wayne's steps) while LP2's mRno is 1 / 0 / 2 for every unit walking normally,
    // so the bytes don't mean the same here: ours keeps LP1's usual 0 / 1 (open: which LP1 state that is).
    int n = joint == 4 ? 1 : 0;
    g_steps++;
    if (squad) g_squadSteps++;
    PlayAt(k->foot, n, p);
    int mat = FloorMaterial(p[0], p[1], p[2]);
    if (mat >= 0 && !g_material[mat].empty()) PlayAt(g_material[mat], 0x10 + n, p);
    else if (++g_noMat <= 8) Log("lp1 unitsfx: %s step at %.0f %.0f %.0f: no LP1 floor material %d (%s)", squad ? "squad" : "your", p[0], p[1], p[2], mat, mat < 0 ? "ray missed" : "no bank");
    if (g_step >= 0) { float q[3] = {p[0], p[1] + 90.f, p[2]}; PlayAt(k->se0, g_step, q); }
}

// Sound6 2026-11-26: LP2's own class banks of the Akrid classes above (sound\se\AK\AK_0100\AK_0100, ...; the uAk10
// body's AK_2000) are dropped on LP1 stages: LP1's motion SEs play instead. Their attached requests go through
// 0x00577090 (type 1 sub 2: res, request, owner, unit, joint, a, b; RET 0x1C; LP2's motion SE 0x00834760 / 0x00834B30);
// lp1_cuelog.cpp's hooks on 0x00577010 / 0x00577060 ask Lp1UnitSfxDrop too.
using SeAttach_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, void* unit, int joint, int a6, int a7);
SeAttach_t oSeAttach = nullptr;
bool CopyPath(const BYTE* res, char* p) {
    __try { memcpy(p, res + 4, 64); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool DropRes(const BYTE* res) {
    if (!g_on || g_drop.empty() || !res) return false;
    char p[65] = {0};
    if (!CopyPath(res, p)) return false;
    for (char* q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    for (const std::string& d : g_drop)
        if (d == p) { g_dropped++; return true; }
    return false;
}
void __fastcall hkSeAttach(BYTE* snd, void* edx, BYTE* res, int req, int owner, void* unit, int joint, int a6, int a7) {
    if (DropRes(res)) return;
    oSeAttach(snd, edx, res, req, owner, unit, joint, a6, a7);
}

}  // namespace

bool Lp1UnitSfxDrop(const BYTE* res) { return DropRes(res); }
// Sound7 2026-11-26: an LP2 SE request at a position that LP1's own replace on LP1 stages (lp1_cuelog.cpp's 0x00577060
// hook asks first): true = handled (LP1's played instead, or dropped)
bool Lp1UnitSfxSubst(const BYTE* res, int req, const float* pos) {
    if (!g_on || g_subst.empty() || !res) return false;
    char p[65] = {0};
    if (!CopyPath(res, p)) return false;
    for (char* q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    for (const Subst& S : g_subst) {
        if (S.req != req || S.lp2 != p) continue;
        float q[3] = {0, 0, 0};
        if (pos) { Rd(pos, &q[0]); Rd(pos + 1, &q[1]); Rd(pos + 2, &q[2]); }
        if (S.r1 >= 0) PlayAt(S.b1, S.r1, q);
        if (S.r2 >= 0) PlayAt(S.b2, S.r2, q);
        g_substN++;
        return true;
    }
    return false;
}

// Board3 2026-11-28: one of your character's LP1 motion SEs (slot 0 = the player's se0 bank, HM_0000) at a position; lp1_vspilot.cpp plays LP1's climb / get-off motion SEs through it
bool Lp1UnitSfxPlayerSe(int slot, int req, const float* pos) {
    if (!g_on || g_stage.empty() || !pos) return false;
    auto it = g_classes.find("player");
    if (it == g_classes.end()) return false;
    if (slot != 0) return false;   // (the class row's se3 isn't kept; LP1's climb / get-off SEs are all slot 0)
    if (!g_heldThisStage) {        // our own reference to the bank for as long as its voices may play (see HeldBank)
        g_heldThisStage = true;
        auto bk = g_banks.find(it->second.se0);
        if (bk != g_banks.end() && BankRes(it->second.se0)) {
            const std::string& p = bk->second.path;
            HeldBank h{RawGet(kSpacDti, p.c_str()), NativeFile(p + ".srd") ? RawGet(kSrndDti, p.c_str()) : nullptr,
                       RawGet(kSreqDti, p.c_str()), 0};
            g_held.push_back(h);
        }
    }
    return PlayAt(it->second.se0, req, pos);
}

// GreenEye 2026-11-28: one of an LP1 Akrid's own SE slots (0 = its class bank, 3 = AK_COMMON_00; unitsfx.txt "akrid"
// rows) at a position: lp1_greeneye.cpp's part-break SE (LP1 0x00781460: uAk10 slot 0 request 0x35 at the shape).
// Game thread. false = UnitSfx off, the class has no row here, or the bank is missing.
bool Lp1UnitSfxPlayClass(void* unit, int slot, int req, const float* pos) {
    DWORD ty = 0;
    if (!g_on || !unit || !pos || !Rd((const BYTE*)unit + 0x1C, &ty)) return false;
    auto t = g_akType.find((int)(ty >> 16));
    if (t == g_akType.end()) return false;
    auto k = g_akrid.find(t->second);
    if (k == g_akrid.end()) return false;
    return PlayAt(slot == 0 ? k->second.se0 : slot == 3 ? k->second.se3 : std::string(), req, pos);
}

void Lp1UnitSfxInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"UnitSfx", 1, ini.c_str()) != 0;
    g_cull = (float)GetPrivateProfileIntW(L"LP1Test", L"UnitSfxCull", 2500, ini.c_str());
    if (!g_on) { Log("lp1 unitsfx: off ([LP1Test] UnitSfx=0)"); return; }
    bool ok = HookCode((void*)0x009B7C40, (void*)hkFootSe, (void**)&oFootSe, "uCharacterBase::vfunc_332 0x009B7C40 (LP1 footsteps, Sound5)");
    if (ok) Lp1MissionAddHook(&kHook);
    bool at = HookCode((void*)0x00577090, (void*)hkSeAttach, (void**)&oSeAttach, "sSound SE request attached 0x00577090 (LP2 Akrid banks dropped on LP1 stages, Sound6)");
    Log("lp1 unitsfx: LP1 Akrid motion SEs %s", at ? "on" : "on (LP2's own class banks NOT dropped: hook failed)");
    Log("lp1 unitsfx: %s ([LP1Test] UnitSfx: LP1 footsteps / step request for you and the squad on LP1 stages)", ok ? "on" : "NOT HOOKED");
}
