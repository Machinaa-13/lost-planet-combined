// LP1 doors (Hatch, 2026-11-02). See lp1_doors.h and notes\lp1-missions.md "LP1 doors (Hatch, 2026-11-02)".
//
// LP2 pieces used (LP2DX11 addresses; notes\engine\rendering.md / units-and-characters.md):
//   uScr (scenery unit, DTI 0x018927BC, newInstance 0x00DD2B20, 0x4B0 bytes) on sPlanetUnit move line 35 (SCR).
//   sUnit::addUnitToLine 0x004A1900 (thiscall (line, unit), RET 8). Unit kill = vtable +0x30 (cUnit::vfunc_12: state 3).
//   uBaseModel::vfunc_17 (+0x44, RET 4) = set mpModel: takes its own reference (rModel +0x44), releases the old one.
//   A scenery uScr only draws at the origin with no rotation (the lightmap scenery shader uses vertex positions as
//   world positions; tested): lp1_doors.py bakes each door into its own world-space model. Its textures must be
//   loaded before the model (the model asks cache-only) and LP2's scenery formats (_NM 31, _MM 25), or nothing draws.
//   cUnit +4 bit 0x800 = Draw (setter 0x00460360).
//   getResource 0x0049FE10 (g_sPlanetResource 0x018D0CCC, rModel DTI 0x018E16D0, rTexture DTI 0x018E16B0),
//   releaseResource 0x0049E4A0.
//   LP2 sPlanetMain (g_sMain 0x018D08AC): mission words [n] at +0x14638 + 4n ([5] +0x1464C, [6] +0x14650; read by
//   uOm8317::vfunc_53 0x00D0CE60), mDataBoxFlag +0x14750.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_vsboard.h"   // Board 2026-11-25
#include "lp1_doors.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct EMPTY opens the doors that wait on the mission
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>
const float* Lp1LightPointAt(const float* point);
void Lp1LightPointSet(int slot, const float* from, const float* to);   // Doors1 2026-12-23: lp1_shadowlights.cpp
bool Lp1VsDoorCylinder();   // VsMove2 2026-11-26: lp1_vsmove.cpp (the VS door-cylinder rule)

using door::Json;

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetResource = 0x018D0CCC, kPlanetUnit = 0x018D0CD0, kPlanetMain = 0x018D08AC;
u8* const kModelDti = (u8*)0x018E16D0;
u8* const kScrDti = (u8*)0x018927BC;
constexpr int kScrLine = 35, kCharLine = 13;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using NewInstance_t = void*(__fastcall*)(void* dti, void* edx);
using AddUnit_t = int(__fastcall*)(void* su, void* edx, unsigned line, void* unit);
using VoidV_t = void(__fastcall*)(void* self, void* edx);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
void** Vt(void* o) { void** v = nullptr; Rd(o, &v); return v; }
void* Slot(void* o, int off) { void** v = Vt(o); void* f = nullptr; if (v) Rd((u8*)v + off, &f); return f; }

struct Door {
    int n = 0;
    std::string kind, cls, rec, model, ud;
    float pos[3] = {}, ang[3] = {}, bmin[3] = {}, bmax[3] = {};
    int flagKind = -1, flagNo = -1, setKind = -1, setNo = -1, loadKind = -1, loadNo = -1;
    bool clear = false;
    bool walk = false;        // Final 2026-11-08: walk=1: LP1's closed door doesn't stop you (s111's iris): drawn, no push-out
    float rise = 0, speed = 0, delay = 0, range = 600;
    // runtime
    u8* unit = nullptr;
    bool failed = false;
    std::string why;
    int state = 0;            // 0 closed, 1 triggered (waiting LP1's delay), 3 open (hidden, no collision)
    double trigAt = 0;
    int force = -1;           // door command: -1 auto, 0 closed, 1 open
    bool coopForced = false;  // CoopSync 2026-12-23: held open because the host's is open (a guest)
    bool hidden = false, flagSet = false;
    int pushes = 0;
    std::map<u8*, int> side;  // per pushed unit: which side of the door it was on (+1 / -1 local z)
    std::map<u8*, float> vsLastY;  // VsMove2 2026-11-26: per VS, its height after the last door check (PushVsCylinder)
    std::map<u8*, std::pair<float, float>> vsLastXZ;  // VsDetail 2026-12-09: per VS, x / z after the last door check
    int vsHolds = 0;          // VsDetail: frames a standing VS was held on the face (no slide after release, as LP1)
    float mat[16] = {};       // model -> world (row-major, row vectors), from doors.txt mat= and pos=
    bool haveMat = false;
    bool loose = false;       // Crumble 2026-11-24: breaking (lp1_crumble.cpp flipbook): drawn, no push-out
    // Hive2 2026-11-24: moving doors as flipbooks (lp1-port\lp1_iris.py): anim=<path %03d> nanim=N animdur=<s>, frame 0
    // closed .. N-1 open; closeon=1: the flag CLOSES the door (s111's iris); se=<bank>:<request> as it shuts
    std::string anim, seBank;
    int nanim = 0, seReq = -1;
    float animdur = 1.f;
    bool closeon = false;
    std::vector<void*> frames;   // our references (rModel), nullptr = not loaded yet
    int nextLoad = 0, shown = -1;
    float apos = -1.f;            // 0 closed .. 1 open; -1 = snap to the state at the first frame
    // Doors1 2026-12-23: lit=<one-joint model>: drawn as a lit unit (uPlanetModel, line 26) that the stage's lights reach and
    // that moves by its position, instead of the grey world-space uScr; joint= LP1's light point in model space
    std::string litModel;
    float joint[3] = {};
    unsigned trans = 0x2F;       // trans= LP1's mTransMode: 0x04 receives a shadow, 0x08 casts one
    bool lit = false;
};

std::recursive_mutex g_lock;
std::string g_stage;
std::vector<Door> g_doors;
struct Mirror { int kind, no; unsigned lastLp2 = 2; int writes = 0; std::string why; };
std::vector<Mirror> g_mirror;
int g_on = -1, g_mirrorOn = 1, g_pushOn = 1, g_vsgateClear = 0;   // VsGateClear: End0 2026-11-08
int g_litOn = 1;    // Doors1 2026-12-23: [LP1Test] DoorLit (0 = the grey uScr stand-ins of before)
int g_holdOn = 1;   // Doors 2026-11-25: [LP1Test] DoorHold (uOm8317 updates wait for the mirror after an area exit)
int g_frames = 0;
double g_now = 0;   // the mission runtime's clock (onFrame)
std::vector<std::string> g_events;

void Event(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Log("lp1 doors: %s", b);
    Lp1MissionLog("doors: %s", b);
    g_events.push_back(b);
    if (g_events.size() > 30) g_events.erase(g_events.begin());
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Doors", 1, ini.c_str());
    g_mirrorOn = GetPrivateProfileIntW(L"LP1Test", L"DoorMirror", 1, ini.c_str());
    g_holdOn = GetPrivateProfileIntW(L"LP1Test", L"DoorHold", 1, ini.c_str());   // Doors 2026-11-25 (s223-OB11)
    g_pushOn = GetPrivateProfileIntW(L"LP1Test", L"DoorPush", 1, ini.c_str());
    g_litOn = GetPrivateProfileIntW(L"LP1Test", L"DoorLit", 1, ini.c_str());
    g_vsgateClear = GetPrivateProfileIntW(L"LP1Test", L"VsGateClear", 0, ini.c_str());
}

bool Vec3(const std::string& s, float* v, int n) {
    float t[6] = {};
    int got = sscanf_s(s.c_str(), "%f,%f,%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5]);
    if (got < n) return false;
    for (int i = 0; i < n; i++) v[i] = t[i];
    return true;
}
bool KindNo(const std::string& s, int* k, int* no) { return sscanf_s(s.c_str(), "%d:%d", k, no) == 2; }

void LoadTable(const std::string& stage) {
    g_doors.clear();
    g_mirror.clear();
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\doors.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        size_t hash = s.find('#');
        if (hash != std::string::npos) s = s.substr(0, hash);
        if (!s.compare(0, 7, "mirror ")) {
            Mirror m{};
            if (sscanf_s(s.c_str() + 7, "%d %d", &m.kind, &m.no) == 2 && m.no >= 0 && m.no < 32) {
                m.lastLp2 = 2;
                g_mirror.push_back(m);
            }
            continue;
        }
        if (s.compare(0, 5, "door ")) continue;
        Door d;
        d.n = atoi(s.c_str() + 5);
        size_t a = 5;
        while (a < s.size()) {
            size_t b = s.find(' ', a);
            if (b == std::string::npos) b = s.size();
            std::string tok = s.substr(a, b - a);
            a = b + 1;
            size_t eq = tok.find('=');
            if (eq == std::string::npos) continue;
            std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
            if (k == "kind") d.kind = v;
            else if (k == "cls") d.cls = v;
            else if (k == "rec") d.rec = v;
            else if (k == "model") d.model = v;
            else if (k == "ud") d.ud = v;
            else if (k == "pos") Vec3(v, d.pos, 3);
            else if (k == "ang") Vec3(v, d.ang, 3);
            else if (k == "box") { float t[6]; if (Vec3(v, t, 6)) { memcpy(d.bmin, t, 12); memcpy(d.bmax, t + 3, 12); } }
            else if (k == "mat") {   // model -> world rotation rows (3 x 4), the same lp1_doors.py baked into the model
                float t[12];
                if (sscanf_s(v.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6],
                             &t[7], &t[8], &t[9], &t[10], &t[11]) == 12) { memcpy(d.mat, t, 48); d.haveMat = true; }
            }
            else if (k == "flag") KindNo(v, &d.flagKind, &d.flagNo);
            else if (k == "setflag") KindNo(v, &d.setKind, &d.setNo);
            else if (k == "setonload") KindNo(v, &d.loadKind, &d.loadNo);
            else if (k == "clear") d.clear = atoi(v.c_str()) != 0;
            else if (k == "walk") d.walk = atoi(v.c_str()) != 0;   // Final 2026-11-08
            else if (k == "rise") d.rise = (float)atof(v.c_str());
            else if (k == "speed") d.speed = (float)atof(v.c_str());
            else if (k == "delay") d.delay = (float)atof(v.c_str());
            else if (k == "range") d.range = (float)atof(v.c_str());
            else if (k == "anim") d.anim = v;                                  // Hive2 2026-11-24
            else if (k == "nanim") d.nanim = atoi(v.c_str());
            else if (k == "animdur") d.animdur = (float)atof(v.c_str());
            else if (k == "lit") d.litModel = v;                               // Doors1 2026-12-23
            else if (k == "joint") Vec3(v, d.joint, 3);
            else if (k == "trans") d.trans = (unsigned)strtoul(v.c_str(), nullptr, 0);
            else if (k == "closeon") d.closeon = atoi(v.c_str()) != 0;
            else if (k == "se") { size_t c = v.find(':'); if (c != std::string::npos) { d.seBank = v.substr(0, c); d.seReq = atoi(v.c_str() + c + 1); } }
        }
        d.mat[12] = d.pos[0]; d.mat[13] = d.pos[1]; d.mat[14] = d.pos[2]; d.mat[15] = 1.f;
        {   // Hive2 2026-11-24: the frame path must hold exactly one %03d
            size_t pc = d.anim.find('%');
            bool ok = pc != std::string::npos && d.anim.compare(pc, 4, "%03d") == 0 && d.anim.find('%', pc + 1) == std::string::npos;
            if (!ok || d.nanim < 2 || d.nanim > 400 || !(d.animdur > 0.f)) { d.anim.clear(); d.nanim = 0; }
            else d.frames.assign(d.nanim, nullptr);
        }
        if (d.n > 0 && !d.model.empty() && !d.kind.empty() && d.haveMat) g_doors.push_back(d);
    }
    fclose(f);
    Event("%s: %zu doors, %zu mirrored flag bits (lpc\\%s\\doors.txt)", stage.c_str(), g_doors.size(), g_mirror.size(), stage.c_str());
}

// ---------------------------------------------------------------- units
bool OnLine(int line, u8* unit) {
    u8* su = Ptr(kPlanetUnit);
    if (!su || !unit) return false;
    u8* u = nullptr;
    if (!Rd(su + 0x20 + line * 0x18 + 0xC, &u)) return false;
    for (int guard = 0; u && guard < 20000; guard++) {
        if (u == unit) return true;
        if (!Rd(u + 0xC, &u)) return false;
    }
    return false;
}

void* SafeGetModel(const char* path) {
    Lp2LockSnap lp2snap211;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        if (!sr) return nullptr;
        return ((GetResource_t)0x0049FE10)(sr, nullptr, kModelDti, path, 1);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap211, "lp1_doors.cpp:211")) { return nullptr; }
}
void SafeRelease(void* res) {
    Lp2LockSnap lp2snap218;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        if (sr && res) ((Release_t)0x0049E4A0)(sr, nullptr, res);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap218, "lp1_doors.cpp:218")) {}
}
// new uScr showing the model, on line 35. It stays at the origin with no rotation: found in game, a scenery uScr with
// a non-identity transform draws nothing (the lightmap scenery shader takes vertex positions as world positions), so
// lp1_doors.py bakes each door's LP1 placement into its own model. nullptr + why on failure.
u8* SafeCreate(void* model, std::string* why) {
    u8* u = nullptr;
    Lp2LockSnap lp2snap228;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u = (u8*)((NewInstance_t)0x00DD2B20)(kScrDti, nullptr);
        if (!u) { *why = "uScr newInstance returned null"; return nullptr; }
        ((SetModel_t)Slot(u, 0x44))(u, nullptr, model);
        u8* su = Ptr(kPlanetUnit);
        if (!su || !((AddUnit_t)0x004A1900)(su, nullptr, kScrLine, u)) { *why = "addUnitToLine failed"; return nullptr; }
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap228, "lp1_doors.cpp:228")) { *why = "faulted while creating the uScr (caught)"; return nullptr; }
}
// Doors1 2026-12-23: LP1's door as a lit unit, made as lp1_crumble_live.cpp's host: LP2's plain uPlanetModel at the
// record's place on line 26, light group 0x2000 / attr 6 as LP2's own objects on LP1 stages (LP1's 0x2002: env_mod.py
// gives LP1's group-2 lights the 0x2000 bit), shadow bits of mTransMode (+0x08, the same in both games) from LP1's class.
constexpr int kLitLine = 26;
void Quat(const float* m, float q[4]) {   // row vectors: v' = v * M
    float r[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i][j] = m[4 * j + i];   // column form
    float tr = r[0][0] + r[1][1] + r[2][2];
    if (tr > 0.f) {
        float s = sqrtf(tr + 1.f) * 2.f;
        q[3] = 0.25f * s; q[0] = (r[2][1] - r[1][2]) / s; q[1] = (r[0][2] - r[2][0]) / s; q[2] = (r[1][0] - r[0][1]) / s;
    } else {
        int i = r[1][1] > r[0][0] ? 1 : 0;
        if (r[2][2] > r[i][i]) i = 2;
        int j = (i + 1) % 3, k = (i + 2) % 3;
        float s = sqrtf((std::max)(0.f, r[i][i] - r[j][j] - r[k][k] + 1.f)) * 2.f;
        q[i] = 0.25f * s; q[3] = (r[k][j] - r[j][k]) / s; q[j] = (r[j][i] + r[i][j]) / s; q[k] = (r[k][i] + r[i][k]) / s;
    }
}
u8* SafeCreateLit(void* model, const float* mat, unsigned trans, std::string* why) {
    u8* u = nullptr;
    float p[4] = {mat[12], mat[13], mat[14], 0}, q[4], s[4] = {1, 1, 1, 0};
    Quat(mat, q);
    Lp2LockSnap snap;
    __try {
        u = (u8*)((NewInstance_t)0x008C2000)((void*)0x01855604, nullptr);
        if (!u) { *why = "uPlanetModel newInstance returned null"; return nullptr; }
        memcpy(u + 0x30, p, 16); memcpy(u + 0x40, q, 16); memcpy(u + 0x50, s, 16);
        *(uint32_t*)(u + 0x14C) = 0x2000; *(uint32_t*)(u + 0x150) = 6;
        *(uint32_t*)(u + 0x08) = (*(uint32_t*)(u + 0x08) & ~0x0Cu) | (trans & 0x0Cu);
        ((SetModel_t)Slot(u, 0x44))(u, nullptr, model);
        u8* su = Ptr(kPlanetUnit);
        if (!su || !((AddUnit_t)0x004A1900)(su, nullptr, kLitLine, u)) { *why = "addUnitToLine failed"; return nullptr; }
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_doors.cpp:lit")) { *why = "faulted while creating the lit unit (caught)"; return nullptr; }
}
bool SafeSetModel(u8* u, void* m) {
    Lp2LockSnap lp2snap238;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((SetModel_t)Slot(u, 0x44))(u, nullptr, m); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap238, "lp1_doors.cpp:238")) { return false; }
}
bool SafeKill(u8* u) {
    Lp2LockSnap lp2snap241;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((VoidV_t)Slot(u, 0x30))(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap241, "lp1_doors.cpp:241")) { return false; }
}
void SetDraw(u8* u, bool on) {
    unsigned f = 0;
    if (!Rd(u + 4, &f)) return;
    unsigned w = on ? (f | 0x800u) : (f & ~0x800u);
    if (w != f) Wr(u + 4, w);
}

// The model loader asks for its textures cache-only (getResource flag 0x80: only what an archive already holds), so
// loose lpc\ textures that no redirect table names never load and the model draws nothing. We load each texture
// the .mod lists (header +0x1C count, +0x2C offset, 64-byte paths) ourselves first; the model's own request then
// finds it cached and takes its own reference, and ours is released.
void* SafeGetTex(const char* path) {
    Lp2LockSnap lp2snap255;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        if (!sr) return nullptr;
        return ((GetResource_t)0x0049FE10)(sr, nullptr, (void*)0x018E16B0, path, 1);   // rTexture DTI
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap255, "lp1_doors.cpp:255")) { return nullptr; }
}
std::vector<std::string> ModelTextures(const std::string& model) {
    std::vector<std::string> out;
    std::wstring file = g_gameDir + L"\\nativePC\\" + std::wstring(model.begin(), model.end()) + L".mod";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return out;
    unsigned char h[0x80] = {};
    if (fread(h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h, "MOD", 3)) {
        unsigned n = *(unsigned*)(h + 0x1C), off = *(unsigned*)(h + 0x2C);
        if (n < 64 && !fseek(f, (long)off, SEEK_SET)) {
            for (unsigned i = 0; i < n; i++) {
                char b[65] = {};
                if (fread(b, 1, 64, f) != 64) break;
                out.push_back(b);
            }
        }
    }
    fclose(f);
    return out;
}

void Create(Door& d) {
    if (d.unit || d.failed) return;
    d.lit = g_litOn > 0 && !d.litModel.empty() &&
            GetFileAttributesW((g_gameDir + L"\\nativePC\\" + std::wstring(d.litModel.begin(), d.litModel.end()) + L".mod").c_str()) != INVALID_FILE_ATTRIBUTES;
    const std::string& model = d.lit ? d.litModel : d.model;
    std::vector<void*> held;
    for (auto& t : ModelTextures(model)) {
        void* r = SafeGetTex(t.c_str());
        void* dt = nullptr;
        if (r) Rd((u8*)r + 0xCC, &dt);   // rTexture +0xCC = nDraw::Texture* (lp1_snowmound.cpp)
        if (r) held.push_back(r); else Event("door %d: texture %s didn't load", d.n, t.c_str());
        if (r && g_frames < 4000) Event("door %d: texture %s = %p (draw texture %p)", d.n, t.c_str(), r, dt);
    }
    void* m = SafeGetModel(model.c_str());
    if (!m) { d.failed = true; d.why = "model " + model + " not loaded (run work\\lp1-port\\lp1_doors.py, relink)"; Event("door %d: %s", d.n, d.why.c_str()); return; }
    std::string why;
    u8* u = d.lit ? SafeCreateLit(m, d.mat, d.trans, &why) : SafeCreate(m, &why);
    SafeRelease(m);   // the unit holds its own reference (uBaseModel::vfunc_17)
    for (void* r : held) SafeRelease(r);   // the model holds its own references now
    if (!u) { d.failed = true; d.why = why; Event("door %d: %s", d.n, why.c_str()); return; }
    d.unit = u;
    unsigned fl = 0; Rd(u + 4, &fl);
    Event("door %d (%s %s, %s) placed at %.0f %.0f %.0f angle %.0f %.0f %.0f: %s %p flags 0x%08X, model %s", d.n, d.cls.c_str(),
          d.rec.c_str(), d.kind.c_str(), d.pos[0], d.pos[1], d.pos[2], d.ang[0], d.ang[1], d.ang[2], d.lit ? "lit unit" : "uScr", u, fl, model.c_str());
}

// ---------------------------------------------------------------- geometry
// world = local.x * row0 + local.y * row1 + local.z * row2 + row3 (MT row-major, row vectors)
void ToLocal(const float* m, const float p[3], float l[3]) {
    float d[3] = {p[0] - m[12], p[1] - m[13], p[2] - m[14]};
    for (int r = 0; r < 3; r++) {
        const float* a = m + 4 * r;
        float len2 = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
        l[r] = len2 > 0 ? (d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) / len2 : 0.f;
    }
}

// ---------------------------------------------------------------- Hive2 2026-11-24: flipbook doors + the door's SE
std::string FramePath(const Door& d, int k) { char b[300]; _snprintf_s(b, _TRUNCATE, d.anim.c_str(), k); return b; }
void ReleaseFrames(Door& d) {
    for (void*& m : d.frames) { SafeRelease(m); m = nullptr; }
    d.nextLoad = 0; d.shown = -1;
}
// a few frames per mission frame (all of them share the door's textures, loaded by Create first); the one needed now
// is loaded at once
// Doors1 2026-12-23: the lit gate moves: LP1 adds rise by rise to the unit's y, speed cm a second (uOm8318 0x0087BAA0:
// 30 per 1/30 s), and its light point goes with it
void StepLit(Door& d, float dt) {
    float target = d.state == 3 ? 1.f : 0.f;
    if (d.apos < 0.f) d.apos = target;
    else if (d.apos != target && d.rise != 0.f && d.speed > 0.f) {
        float step = dt * d.speed / fabsf(d.rise);
        d.apos = d.apos < target ? (std::min)(target, d.apos + step) : (std::max)(target, d.apos - step);
        if (d.apos == target) Event("door %d (%s) is %s", d.n, d.cls.c_str(), target > 0.f ? "all the way open" : "closed");
    }
    float up = d.rise * d.apos;
    Wr(d.unit + 0x34, d.mat[13] + up);
    float from[3], to[3];
    if (!Rd(d.unit + 0x210, &from[0]) || !Rd(d.unit + 0x214, &from[1]) || !Rd(d.unit + 0x218, &from[2])) return;
    for (int k = 0; k < 3; k++)
        to[k] = d.joint[0] * d.mat[k] + d.joint[1] * d.mat[4 + k] + d.joint[2] * d.mat[8 + k] + d.mat[12 + k] + (k == 1 ? up : 0.f);
    Lp1LightPointSet((int)(&d - &g_doors[0]), from, to);
}
void StepAnim(Door& d, float dt) {
    if (d.lit) { if (d.unit) StepLit(d, dt); return; }
    if (!d.nanim || !d.unit) return;
    float target = d.state == 3 ? 1.f : 0.f;
    if (d.apos < 0.f) d.apos = target;
    else if (d.apos != target) {
        float step = dt / d.animdur;
        d.apos = d.apos < target ? (std::min)(target, d.apos + step) : (std::max)(target, d.apos - step);
    }
    int want = (int)floorf(d.apos * (d.nanim - 1) + 0.5f);
    if (want < 0) want = 0;
    if (want >= d.nanim) want = d.nanim - 1;
    if (!d.frames[want]) d.frames[want] = SafeGetModel(FramePath(d, want).c_str());
    for (int i = 0; i < 4 && d.nextLoad < d.nanim; d.nextLoad++) {
        if (d.frames[d.nextLoad]) continue;
        d.frames[d.nextLoad] = SafeGetModel(FramePath(d, d.nextLoad).c_str());
        if (!d.frames[d.nextLoad]) Event("door %d: frame %s didn't load (lp1_doors.py, relink)", d.n, FramePath(d, d.nextLoad).c_str());
        i++;
    }
    if (want != d.shown && d.frames[want] && SafeSetModel(d.unit, d.frames[want])) {
        if (d.shown < 0 || want == 0 || want == d.nanim - 1)
            Event("door %d (%s) shows frame %d of %d (%s)", d.n, d.cls.c_str(), want, d.nanim, want == 0 ? "closed" : want == d.nanim - 1 ? "open" : "moving");
        d.shown = want;
    }
}
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound* (lp1_voice.cpp)
using SePlay_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5);   // 0x00577010, RET 0x14
std::map<std::string, void*> g_seBanks;
void* RawRes(void* dti, const char* path) {
    Lp2LockSnap lp2snap351;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        u8* sr = Ptr(kPlanetResource);
        return sr ? ((GetResource_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap351, "lp1_doors.cpp:351")) { return nullptr; }
}
void* SeBank(const std::string& bank) {
    auto it = g_seBanks.find(bank);
    if (it != g_seBanks.end()) return it->second;
    std::string path = "lpc\\voice\\" + bank;
    void* srq = nullptr;
    std::wstring w(path.begin(), path.end());
    DWORD a1 = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w + L".spc").c_str());
    DWORD a2 = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w + L".srq").c_str());
    // LP2 makes a resource file it can't open a fatal error: check the files first; the package before the request
    if (a1 != INVALID_FILE_ATTRIBUTES && a2 != INVALID_FILE_ATTRIBUTES && RawRes((void*)0x018E241C, path.c_str()))
        srq = RawRes((void*)0x018E19F0, path.c_str());
    Event("SE bank %s %s", path.c_str(), srq ? "ok" : "missing (work\\lp1-port\\lp1_doorsfx.py; relink the copy)");
    g_seBanks[bank] = srq;
    return srq;
}
void PlayDoorSe(Door& d) {
    if (d.seBank.empty() || d.seReq < 0) return;
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3];
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return;
    float dist = sqrtf((p[0] - d.pos[0]) * (p[0] - d.pos[0]) + (p[1] - d.pos[1]) * (p[1] - d.pos[1]) + (p[2] - d.pos[2]) * (p[2] - d.pos[2]));
    if (dist > 4000.f) { Event("door %d: %s request %d quiet (%.0f m away)", d.n, d.seBank.c_str(), d.seReq, dist / 100.f); return; }
    void* r = SeBank(d.seBank);
    bool ok = false;
    Lp2LockSnap lp2snap380;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { BYTE* snd = *kSound; if (snd && r) { ((SePlay_t)0x00577010)(snd, nullptr, (BYTE*)r, d.seReq, -1, 0, 0); ok = true; } }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap380, "lp1_doors.cpp:380")) { ok = false; }
    Event("door %d: LP1 SE %s request %d %s (%.0f m away)", d.n, d.seBank.c_str(), d.seReq, ok ? "played" : "failed", dist / 100.f);
}

bool Blocking(const Door& d) {
    if (!d.unit || d.hidden) return false;
    if (d.kind == "prop") return false;   // Stage2 2026-11-07: LP1-only props (lp1_doors.py PROPS) are drawn only, no push-out
    if (d.loose) return false;            // Crumble 2026-11-24: its break is playing (pieces, no wall)
    if (d.walk) return false;              // Final 2026-11-08: LP1 lets you walk through it closed (game\LP1j, s111 iris)
    return d.state != 3;   // LP1 switches the door's collision off when it opens (+0xF40 / +0x10FC)
}

// VsMove2 2026-11-26 (parity m01-PF11, the s111 "east dip"): LP1's object adjust (cObjAdj, the door's OBJA box) holds a
// VS off the door as an upright cylinder of the VS's own cScrAdj radius: real LP1 (game\LP1t, s111 uVs04 walking east
// along the rock face over the closed door 2, uOm8300 tilted 35 deg, its -z face looking 35 deg up) keeps the VS's foot
// 1.0 x 150 x the face's horizontal share outside the face (foot local z -121..-154 = rim at -30 for r 145..151) and the
// VS rides 120 cm above the dip there (y 1575..1590). Ours pushed a point 200 cm up by r 160 horizontally only (a tilted
// door doesn't lift you), so the VS slid down into the dip (y 1446, foot local z -76). For a VS (category 2) the box
// keeps the cylinder's nearest rim out of the face: a drop into it is given back, the rest goes out sideways; radius / height
// are the VS's own (mScrAdj +0xEB0 / +0xEB4, capsule = height + 2 radius). Rule: Lp1VsDoorCylinder() (lp1_vsmove.cpp,
// the VS capsule rule: LP1 / Hybrid; [LP1Test] VsDoorLp1).
bool PushVsCylinder(Door& d, u8* u, float p[3]) {
    float R = 0, H = 0;
    if (!Rd(u + 0xEB0, &R) || !Rd(u + 0xEB4, &H) || !(R > 10.f && R < 400.f) || !(H > 0.f && H < 1000.f)) return false;
    const float* fw = d.mat + 8;   // local z in world space
    float fl = sqrtf(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]);
    if (fl < 1e-6f) return false;
    float n[3] = {fw[0] / fl, fw[1] / fl, fw[2] / fl};
    float hl = sqrtf(n[0] * n[0] + n[2] * n[2]);
    float Ht = H + 2.f * R;
    float l[3];
    ToLocal(d.mat, p, l);
    int& side = d.side[u];
    if (!side) side = l[2] >= 0.5f * (d.bmin[2] + d.bmax[2]) ? 1 : -1;
    // the cylinder's nearest point to the face on its side: the rim towards the door, at the bottom or the top
    float toward = side > 0 ? -1.f : 1.f;   // +1 = towards +z (you are on the -z side)
    float yNear = (toward * n[1] > 0.f) ? Ht : 0.f;
    float lzNear = l[2] + toward * R * hl + yNear * n[1];   // local z moves 1:1 along the unit normal
    float q[3] = {p[0], p[1] + yNear, p[2]};
    if (hl > 1e-4f) { q[0] += toward * R * n[0] / hl; q[2] += toward * R * n[2] / hl; }
    float lq[3];
    ToLocal(d.mat, q, lq);
    bool overFace = lq[0] > d.bmin[0] && lq[0] < d.bmax[0] && lq[1] > d.bmin[1] && lq[1] < d.bmax[1];
    float pen = side > 0 ? d.bmax[2] - lzNear : lzNear - d.bmin[2];
    if (!overFace || pen <= 0.f) {   // clear of the face: the side follows the cylinder's axis
        side = l[2] >= 0.5f * (d.bmin[2] + d.bmax[2]) ? 1 : -1;
        d.vsLastY[u] = p[1];
        d.vsLastXZ.erase(u);
        return true;
    }
    // VsDetail 2026-12-09 (parity m01-PF11): a VS standing still (mActNo +0xB78 = 0, no walk) on the face stays where
    // it stopped, as in LP1 (s111 door 2: LP1 settles 1595 -> 1577 and stays; ours slid back down the dip at ~70 cm/s,
    // work\scratch\vsmove2\lp1_slope_east.json vs ours_fix3_east.json): its x / z are held at the last check's
    unsigned short actNo = 0xFFFF;
    auto lxz = d.vsLastXZ.find(u);
    if (Rd(u + 0xB78, &actNo) && actNo == 0 && lxz != d.vsLastXZ.end()) {
        float hp[3] = {lxz->second.first, p[1], lxz->second.second};
        float hl2[3];
        ToLocal(d.mat, hp, hl2);
        float hpen = side > 0 ? d.bmax[2] - (hl2[2] + toward * R * hl + yNear * n[1]) : (hl2[2] + toward * R * hl + yNear * n[1]) - d.bmin[2];
        if (hpen <= pen) {   // the held spot is no deeper in the face than this frame's (the VS slid, it wasn't pushed in)
            Wr(u + 0x30, hp[0]); Wr(u + 0x38, hp[2]);
            p[0] = hp[0]; p[2] = hp[2];
            ToLocal(d.mat, p, l);
            lzNear = l[2] + toward * R * hl + yNear * n[1];
            pen = side > 0 ? d.bmax[2] - lzNear : lzNear - d.bmin[2];
            d.vsHolds++;
            if (pen <= 0.f) { d.vsLastY[u] = p[1]; d.vsLastXZ[u] = {p[0], p[2]}; return true; }
        }
    }
    // LP1 keeps the VS's height on the face (y 1575..1591 over the dip while it walks along) and slides it off the face
    // sideways: the part of this frame's drop that went into the face is given back (up to the drop: no climbing), the
    // rest goes out horizontally along the face's normal (as the push for everyone else)
    float m[3] = {side > 0 ? n[0] : -n[0], side > 0 ? n[1] : -n[1], side > 0 ? n[2] : -n[2]};   // out of the face
    float np[3] = {p[0], p[1], p[2]};
    auto it = d.vsLastY.find(u);
    float drop = it != d.vsLastY.end() ? it->second - p[1] : 0.f;
    if (m[1] > 0.1f && drop > 0.f && drop < 60.f) {
        float lift = pen / m[1];
        if (lift > drop) lift = drop;
        np[1] += lift;
        pen -= lift * m[1];
    }
    float hm = sqrtf(m[0] * m[0] + m[2] * m[2]);
    if (pen > 0.f && hm > 1e-3f) {
        float k = (pen + 0.5f) / hm;   // horizontal unit (m.x, m.z) / hm moves local z by hm per cm
        np[0] += m[0] / hm * k;
        np[2] += m[2] / hm * k;
    }
    d.vsLastY[u] = np[1];
    d.vsLastXZ[u] = {np[0], np[2]};
    Wr(u + 0x30, np[0]); Wr(u + 0x34, np[1]); Wr(u + 0x38, np[2]);
    if (d.pushes++ < 5 || (d.pushes % 200) == 0)
        Event("door %d keeps VS %p out (cylinder r %.0f, push %d): %.0f %.0f %.0f -> %.0f %.0f %.0f", d.n, u, R, d.pushes, p[0], p[1], p[2], np[0], np[1], np[2]);
    return true;
}

void PushUnit(Door& d, u8* u, float radius, float height) {
    float p[3];
    if (!Rd(u + 0x30, &p[0]) || !Rd(u + 0x34, &p[1]) || !Rd(u + 0x38, &p[2])) return;
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return;
    {   // VsMove2 2026-11-26: a VS against the box as LP1's upright cylinder (above)
        u8 cat = 0;
        if (Rd(u + 0x1F, &cat) && cat == 2 && Lp1VsDoorCylinder() && PushVsCylinder(d, u, p)) return;
    }
    float c[3] = {p[0], p[1] + height * 0.5f, p[2]}, l[3];
    ToLocal(d.mat, c, l);
    float r = radius, hy = height * 0.5f;
    bool inside = l[0] > d.bmin[0] - r && l[0] < d.bmax[0] + r && l[1] > d.bmin[1] - hy && l[1] < d.bmax[1] + hy &&
                  l[2] > d.bmin[2] - r && l[2] < d.bmax[2] + r;
    int& side = d.side[u];
    if (!inside) { side = l[2] >= 0.5f * (d.bmin[2] + d.bmax[2]) ? 1 : -1; return; }
    if (!side) side = l[2] >= 0.5f * (d.bmin[2] + d.bmax[2]) ? 1 : -1;
    float want = side > 0 ? d.bmax[2] + r + 1.f : d.bmin[2] - r - 1.f;
    float dz = want - l[2];
    const float* fw = d.mat + 8;   // row 2 = local z in world space
    float len2 = fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2];
    if (len2 <= 0) return;
    // push horizontally (drop the vertical part of the door's z axis, so a tilted door doesn't lift you)
    float h[3] = {fw[0], 0.f, fw[2]};
    float hl2 = h[0] * h[0] + h[2] * h[2];
    if (hl2 < 1e-6f) return;
    float k = dz * len2 / hl2;   // move along h so the local z changes by dz: (k*h).fw/len2 = k*hl2/len2
    float np[3] = {p[0] + h[0] * k, p[1], p[2] + h[2] * k};
    Wr(u + 0x30, np[0]); Wr(u + 0x38, np[2]);
    if (d.pushes++ < 5 || (d.pushes % 200) == 0)
        Event("door %d keeps %p out (push %d): %.0f %.0f %.0f -> %.0f %.0f %.0f", d.n, u, d.pushes, p[0], p[1], p[2], np[0], np[1], np[2]);
}

void PushAll(Door& d) {
    if (!g_pushOn || !Blocking(d) || !d.haveMat) return;
    u8* me = (u8*)Lp1MissionPlayer();
    auto radiusOf = [](u8* u, float* r, float* h) {
        u8 cat = 0; Rd(u + 0x1F, &cat);
        if (cat == 2) { *r = 160.f; *h = 400.f; } else { *r = 45.f; *h = 170.f; }
    };
    float r, h;
    if (me) { radiusOf(me, &r, &h); PushUnit(d, me, r, h); }
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (su) Rd(su + 0x20 + kCharLine * 0x18 + 0xC, &u);
    for (int guard = 0; u && guard < 64; guard++) {
        if (u != me) { radiusOf(u, &r, &h); PushUnit(d, u, r, h); }
        if (!Rd(u + 0xC, &u)) break;
    }
}

bool PlayerInVs() {
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    return me && Rd(me + 0x1F, &cat) && cat == 2;
}

// ---------------------------------------------------------------- behaviour
void Trigger(Door& d, double now, const char* why) {
    if (d.state != 0) return;
    d.state = 1;
    d.trigAt = now;
    Event("door %d (%s) triggered: %s", d.n, d.cls.c_str(), why);
    // End0 2026-11-08: LP1's uOm8318 calls lp1_flowAdvance 0x0065EB50 (1, 1) here, which only PRELOADS the next flow row
    // (d22x02; on PC not even that: it needs +0x22B5A). It does not end Mission 0: in real LP1 (game\LP1u) the mission
    // goes on after boarding (gate up, out through it, Green Eye) until cThinkEmAk10 cmd 0x10 (lp1_ak10.cpp). The old
    // clear-at-boarding is kept behind [LP1Test] VsGateClear=1 (default 0) for tests that want the short way.
    if (d.kind == "vsgate" && d.clear && g_vsgateClear) Lp1MissionRequestClear("uOm8318");
    else if (d.kind == "vsgate") Event("door %d (uOm8318): VS boarded: LP1 preloads d22x02 only; the gate rises in %.1f s, the mission goes on", d.n, d.delay);
}

void StepDoor(Door& d, double now, float dt) {
    if (!d.unit) return;
    bool wantOpen = false;
    if (d.force >= 0) {
        wantOpen = d.force == 1;
    } else if ((d.kind == "flag" || d.kind == "lift" || d.kind == "sink" || d.kind == "vsgate") && CProfileEmptyNow()) {
        wantOpen = true;   // Forge9m 2026-12-22: Construct EMPTY: no mission sets their flags, so they stand open
    } else if (d.kind == "flag") {
        // s111: LP1's uAk40 sets mission [5] 0x2000000 in its set-up (slot 52 0x0079E9D0), i.e. when the stage's units
        // are created at load; the door (the hive's entrance) opens on it. We set it once per stage load.
        // Final 2026-11-08: no: LP1 creates a group's units at its wake, so the set-up runs at the boss wake (game\LP1j);
        // lp1_doors.py no longer writes setonload for s111, lp1_final.cpp sets 13/6 at group 6's wake. Kept for old tables.
        if (d.loadKind >= 0 && !d.flagSet) {
            d.flagSet = true;
            if (!Lp1MissionTest(d.loadKind, d.loadNo))
                Lp1MissionFlag(d.loadKind, d.loadNo, 1, "doors: LP1's uAk40 set-up 0x0079E9D0 sets it at stage load (s111)");
        }
        wantOpen = d.flagKind >= 0 && Lp1MissionTest(d.flagKind, d.flagNo);
        if (d.closeon) wantOpen = !wantOpen;   // Hive2 2026-11-24: s111's iris: open until 13/6, then it shuts
    } else if (d.kind == "vsgate") {
        if (d.state == 0 && PlayerInVs() && !Lp1VsRideIn()) Trigger(d, now, "your unit is a VS (LP1 0x0087BAA0 mode 1)");   // Board 2026-11-25: after the ride-in, as LP1
        wantOpen = d.state > 0;
    } else if (d.kind == "static" || d.kind == "prop") {   // Stage2 2026-11-07: + prop (never opens / never removed)
        wantOpen = false;   // Match 2026-11-07: s104's uOm8653 warehouse door: closed until broken (breaking: open item)
    } else if (d.kind == "lift" || d.kind == "sink") {
        wantOpen = d.flagKind >= 0 && Lp1MissionTest(d.flagKind, d.flagNo);
    } else if (d.kind == "near") {
        u8* me = (u8*)Lp1MissionPlayer();
        float p[3], l[3];
        if (me && d.haveMat && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2])) {
            ToLocal(d.mat, p, l);
            float dist = sqrtf((p[0] - d.pos[0]) * (p[0] - d.pos[0]) + (p[1] - d.pos[1]) * (p[1] - d.pos[1]) + (p[2] - d.pos[2]) * (p[2] - d.pos[2]));
            if (d.state == 0) wantOpen = dist < d.range && l[2] > 0;
            else wantOpen = l[2] > d.bmin[2];   // closes once you are behind it
        }
    }
    // state machine. We can't move a scenery uScr (see SafeCreate), so "open" = the door is hidden and lets you through:
    // the s111 shutter at once (LP1 plays its opening motion), the s223 gate after LP1's 1.5 s wait (it then rises).
    if (wantOpen && d.state == 0) Trigger(d, now, d.force == 1 ? "door command" : "its LP1 condition");
    if (!wantOpen && d.state != 0 && !(d.kind == "vsgate" && d.force != 0)) {
        if (d.state == 3) Event("door %d closed again", d.n);
        if (d.state == 3 && d.closeon && d.apos >= 0.f) PlayDoorSe(d);   // Hive2: LP1 0x008839A0 plays request 12 as it shuts
        d.state = 0;
    }
    if (d.state == 1 && now - d.trigAt >= d.delay) {
        d.state = 3;
        Event("door %d open (%s, collision off)", d.n, d.lit && d.rise != 0.f ? "moving" : d.nanim ? "open frame" : "hidden");   // Hive2: flipbook doors stay drawn
        if (d.setKind >= 0) Lp1MissionFlag(d.setKind, d.setNo, 1, "doors: LP1 sets it when the gate is up");
    }
    bool hide = d.state == 3 && !d.nanim && !(d.lit && d.rise != 0.f);   // Hive2: a flipbook door shows its open frame instead
    if (hide != d.hidden) { d.hidden = hide; SetDraw(d.unit, !hide); }
    StepAnim(d, dt > 0.f && dt < 0.25f ? dt : 0.f);
    PushAll(d);
}

// Doors 2026-11-25 (parity s223-OB11): LP2's flag words at sMain +0x14638.. are not reset when an area reloads (a warp
// to the same stage, a restart). A mirrored bit left set by the last run (13/23 after h31) was seen by the new doors'
// first update (uOm8317 mode 1 state 0 + [5] 0x100 -> shut at once, for good) before our mission reloaded its flags
// and the mirror cleared it ~0.5 s later. So a uOm8317 updating first after an area exit holds its update (the door
// stays in its set-up pose, LP1's start: mode 1 5 m up) until the mirror has synced LP2's words for this area instance.
std::atomic<unsigned> g_syncExits{~0u};   // AreaExitCount() at the last mirror sync
std::atomic<int> g_hold{0};               // uOm8317 updates wait for that sync
std::atomic<unsigned> g_holdExits{0};
std::atomic<unsigned long long> g_holdAt{0};
std::atomic<int> g_holds{0}, g_holdTimeouts{0};
void SyncDone() {
    unsigned ex = AreaExitCount();
    g_syncExits = ex;
    if (g_hold && g_holdExits == ex) {
        g_hold = 0;
        Event("uOm8317 updates released: LP2 flag words synced %llu ms after the first held update", GetTickCount64() - g_holdAt.load());
    }
}

void MirrorFlags() {
    if (!g_mirrorOn || g_mirror.empty()) return;
    u8* sm = Ptr(kPlanetMain);
    if (!sm) return;
    for (auto& m : g_mirror) {
        int off = m.kind >= 8 && m.kind < 24 ? 0x14638 + 4 * (m.kind - 8) : m.kind == 0x23 ? 0x14750 : -1;
        if (off < 0) continue;
        unsigned bit = 0x80000000u >> m.no;
        unsigned want = (Lp1MissionWord(m.kind) & bit) ? bit : 0;
        unsigned w = 0;
        if (!Rd(sm + off, &w)) continue;
        if ((w & bit) != want) {
            Wr(sm + off, (w & ~bit) | want);
            m.writes++;
            Event("mirror: LP1 flag %d/%d = %d -> LP2 sMain +0x%X bit 0x%08X (uOm8317)", m.kind, m.no, want ? 1 : 0, off, bit);
        }
        m.lastLp2 = want ? 1 : 0;
    }
}

// ---------------------------------------------------------------- hook
void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on < 0) ReadIni();
    g_stage = stage ? stage : "";
    if (!g_on) { g_doors.clear(); g_mirror.clear(); return; }
    g_litOn = GetPrivateProfileIntW(L"LP1Test", L"DoorLit", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Doors1: each stage load
    LoadTable(g_stage);
    MirrorFlags();   // Doors 2026-11-25: flags are reset / carried / restored by now; sync before the doors move
    SyncDone();
}
void OnFrame(const char* stage, double now, float dt) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on || g_stage != (stage ? stage : "")) return;
    g_frames++;
    g_now = now;
    for (auto& d : g_doors) {
        if (d.unit && ((g_frames + d.n) & 31) == 0 && !OnLine(d.lit ? kLitLine : kScrLine, d.unit)) {
            Event("door %d: our unit %p is gone (area reloaded?); placing it again", d.n, d.unit);
            d.unit = nullptr; d.hidden = false; d.shown = -1;   // Hive2: the flipbook frame goes on again
        }
        if (!d.unit) Create(d);
        StepDoor(d, now, dt);
    }
    MirrorFlags();
    SyncDone();
}
void OnUnload(const char*) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    // the area is reloaded by then: LP2 deleted every unit of the old area; just forget ours
    for (int i = 0; i < (int)g_doors.size(); i++) Lp1LightPointSet(i, nullptr, nullptr);
    for (auto& d : g_doors) ReleaseFrames(d);   // Hive2: our references to the flipbook frames
    g_doors.clear();
    g_mirror.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"doors", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

// Flicker2 2026-11-24: lp1_viscull.cpp (LP1's 200 m draw rule) needs our door units and whether the door logic
// itself wants them hidden. Called on the game thread inside the mission frame (same lock order as OnFrame).
int Lp1DoorsUnits(void** units, bool* hidden, float* pos, int max) {   // pos: 3 floats per door (its LP1 record position; the uScr itself sits at the origin)
    std::lock_guard<std::recursive_mutex> l(g_lock);
    int n = 0;
    for (auto& d : g_doors) if (d.unit && n < max) { units[n] = d.unit; hidden[n] = d.hidden; for (int k = 0; k < 3; k++) pos[n * 3 + k] = d.pos[k]; n++; }
    return n;
}

// Crumble 2026-11-24: lp1_crumble.cpp plays a breakable's LP1 break as a model flipbook on the door's own uScr.
// Game thread, inside the mission frame (same lock order as OnFrame).
void* Lp1DoorUnit(int n, std::string* model) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    // Doors1 2026-12-23: not a lit unit: the flipbook frames are world-space scenery. The live break doesn't need it.
    for (auto& d : g_doors) if (d.n == n) { if (model) *model = d.model; return d.lit ? nullptr : d.unit; }
    return nullptr;
}
void Lp1DoorSetLoose(int n, bool loose) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto& d : g_doors) if (d.n == n) d.loose = loose;
}

// Doors 2026-11-25 (s223-OB11): called by uOm8317's update hook (lp1_doorsfx.cpp, vfunc_53 0x00D0CE60) on the game
// thread, outside the mission frame: lock-free. true = skip this update (not synced for this area instance yet).
bool Lp1DoorsHoldUpdate() {
    if (!g_holdOn) return false;
    unsigned ex = AreaExitCount();
    if (!g_hold) {
        if (g_syncExits == ex || g_stage.empty()) return false;   // synced for this area instance (or no LP1 stage ran here)
        g_holdExits = ex;
        g_holdAt = GetTickCount64();
        g_hold = 1;
        g_holds++;
    }
    if (g_holdExits != ex || GetTickCount64() - g_holdAt > 10000 || strcmp(CurrentScene(), "aArea_1_08") != 0) {
        g_hold = 0;   // no LP1 stage came up here (another area / an LP2 chapter): stop waiting
        g_holdTimeouts++;
        return false;
    }
    return true;
}

void Lp1DoorsInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Log("lp1 doors: %s ([LP1Test] Doors=%d DoorMirror=%d DoorPush=%d DoorLit=%d; door 'mission doors')", g_on ? "on" : "off", g_on, g_mirrorOn, g_pushOn, g_litOn);
}

Json Lp1DoorsJson() {
    // Flicker2 2026-11-24: the mission flag words first, without our lock. The game thread holds the mission lock
    // while it runs our OnFrame (which takes ours); asking Lp1MissionTest under our lock from the pipe thread was the
    // lock-order deadlock Props2 found (it froze game\LP2u's mission frame during a scenario, 2026-11-24).
    unsigned words[24];
    for (int k = 0; k < 24; k++) words[k] = Lp1MissionWord(k);
    auto test = [&](int kind, int no) { return kind >= 0 && kind < 24 && no >= 0 && no < 32 && (words[kind] & (0x80000000u >> no)) != 0; };
    std::lock_guard<std::recursive_mutex> l(g_lock);
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on > 0;
    j["stage"] = g_stage;
    j["push"] = g_pushOn > 0;
    Json a = Json::Array();
    static const char* st[] = {"closed", "triggered", "opening", "open"};
    for (auto& d : g_doors) {
        Json e = Json::Object();
        e["n"] = d.n; e["kind"] = d.kind; e["cls"] = d.cls; e["rec"] = d.rec; e["model"] = d.model;
        Json p = Json::Array(); for (int i = 0; i < 3; i++) p.push(Json((double)d.pos[i])); e["pos"] = p;
        Json g = Json::Array(); for (int i = 0; i < 3; i++) g.push(Json((double)d.ang[i])); e["angle"] = g;
        char b[64];
        _snprintf_s(b, _TRUNCATE, "%p", d.unit); e["unit"] = b;
        e["lit"] = d.lit;   // Doors1 2026-12-23
        if (d.lit && d.unit) {
            float y = 0, c[3] = {}; Rd(d.unit + 0x34, &y); for (int i = 0; i < 3; i++) Rd(d.unit + 0x210 + 4 * i, &c[i]);
            e["y"] = (double)y;
            Json q = Json::Array(); for (int i = 0; i < 3; i++) q.push(Json((double)c[i])); e["lp2_light_point"] = q;
            const float* lp = Lp1LightPointAt(c);
            Json u = Json::Array(); for (int i = 0; i < 3; i++) u.push(Json((double)lp[i])); e["light_point"] = u;   // the one used
        }
        e["state"] = st[d.state & 3];
        e["blocking"] = Blocking(d);
        e["drawn"] = d.unit && !d.hidden;
        e["force"] = d.force < 0 ? "auto" : d.force ? "open" : "closed";
        e["pushes"] = d.pushes;
        if (d.flagKind >= 0) { _snprintf_s(b, _TRUNCATE, "%d:%d = %d", d.flagKind, d.flagNo, test(d.flagKind, d.flagNo) ? 1 : 0); e["flag"] = b; }
        if (d.failed) e["error"] = d.why;
        if (d.haveMat) { Json m = Json::Array(); for (int i = 0; i < 16; i++) m.push(Json((double)d.mat[i])); e["matrix"] = m; }
        u8* me = (u8*)Lp1MissionPlayer();
        float pp[3], lo[3];
        if (me && d.haveMat && Rd(me + 0x30, &pp[0]) && Rd(me + 0x34, &pp[1]) && Rd(me + 0x38, &pp[2])) {
            ToLocal(d.mat, pp, lo);
            Json q = Json::Array(); for (int i = 0; i < 3; i++) q.push(Json((double)lo[i])); e["you_local"] = q;
        }
        a.push(e);
    }
    j["doors"] = a;
    Json m = Json::Array();
    for (auto& x : g_mirror) {
        Json e = Json::Object();
        e["kind"] = x.kind; e["no"] = x.no; e["lp1"] = test(x.kind, x.no); e["writes"] = x.writes;
        m.push(e);
    }
    j["mirror"] = m;
    j["holds"] = g_holds.load(); j["holdTimeouts"] = g_holdTimeouts.load(); j["holding"] = g_hold.load() != 0;   // Doors 2026-11-25
    Json ev = Json::Array();
    for (auto& s : g_events) ev.push(Json(s));
    j["events"] = ev;
    return j;
}

bool Lp1DoorCommandNow(int n, const std::string& what, std::string* result, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto& d : g_doors) {
        if (d.n != n) continue;
        if (what == "open") d.force = 1;
        else if (what == "close") { d.force = 0; if (d.kind == "vsgate") { d.state = 0; } }
        else if (what == "auto") d.force = -1;
        else if (!what.compare(0, 6, "model ")) {   // test: show another model on the door's uScr
            if (!d.unit) { *why = "door not placed"; return false; }
            std::string path = what.substr(6);
            std::vector<void*> held;
            for (auto& t : ModelTextures(path)) if (void* r = SafeGetTex(t.c_str())) held.push_back(r);
            void* m = SafeGetModel(path.c_str());
            if (!m) { *why = "model not loaded: " + path; return false; }
            SafeSetModel(d.unit, m);
            SafeRelease(m);
            for (void* r : held) SafeRelease(r);
        }
        else if (what == "fire") {
            if (d.kind == "flag" && d.flagKind >= 0) Lp1MissionFlag(d.flagKind, d.flagNo, 1, "doors: door command fire");
            else Trigger(d, g_now, "door command fire");
        } else { *why = "open|close|auto|fire|model <path>"; return false; }
        char b[128];
        _snprintf_s(b, _TRUNCATE, "door %d %s (%s, state %d)", n, what.c_str(), d.kind.c_str(), d.state);
        *result = b;
        Event("%s", b);
        return true;
    }
    *why = "no door " + std::to_string(n) + " in " + (g_stage.empty() ? std::string("this stage") : g_stage);
    return false;
}

// test helper for the s223 end (door "mission board"): what LP2's AI does to get a partner into a VS
// (cThink 0x00902560): uCharacterBase::setRideReservedVs 0x009B5EC0 (thiscall (vs): +0x1790 mpRideReservedVs), then
// the action request vfunc_58 (+0xE8, (mode 2, step 0) = ride: walk to the VS and get in; uHuman::vfunc_599..601)
// End0 2026-11-08: the player's own ride path. LP2's uCtrlPlayer boards through cThink::commandRideVs 0x00902560
// (thiscall think, unit, vs; RET 8): think task 2 (+0x9C) = ride, +0xBC = the VS, then requestAction (2, 0),
// setRideReservedVs and resetWeaponsForRide (seen in Chris's log at his own boarding). Without the task state the
// player's controller cancels the bare ride request (Hatch's first try below, kept as the fallback).
u8* PlayerThink(u8* me) {
    // the player's controller (uCtrlPlayer: +0x38 mpThink, +0x40 the unit) sits on its own move line, not on the NPC
    // controllers' line 22: look on every line for a unit whose +0x40 is you and whose +0x38 is an object with an exe vtable
    u8* su = Ptr(kPlanetUnit);
    for (int line = 0; su && line < 48; line++) {
        u8* c = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &c);
        for (int guard = 0; c && guard < 4000; guard++) {
            u8* chr = nullptr; u8* think = nullptr; DWORD vt = 0;
            if (c != me && Rd(c + 0x40, &chr) && chr == me && Rd(c + 0x38, &think) && think && Rd(think, &vt) &&
                vt >= 0x00400000 && vt < 0x02000000) return think;
            if (!Rd(c + 0xC, &c)) break;
        }
    }
    return nullptr;
}
bool SafeRide(u8* think, u8* me, u8* vs) {
    __try {
        ((void(__fastcall*)(void*, void*, void*, void*))0x00902560)(think, nullptr, me, vs);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeBoard(u8* me, u8* vs) {
    if (u8* think = PlayerThink(me)) return SafeRide(think, me, vs);
    Lp2LockSnap lp2snap712;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        ((void(__fastcall*)(void*, void*, void*))0x009B5EC0)(me, nullptr, vs);
        ((void(__fastcall*)(void*, void*, int, int))Slot(me, 0xE8))(me, nullptr, 2, 0);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap712, "lp1_doors.cpp:712")) { return false; }
}
bool Lp1DoorBoardNow(std::string* result, std::string* why) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    u8* me = (u8*)Lp1MissionPlayer();
    u8 cat = 0;
    if (!me || !Rd(me + 0x1F, &cat)) { *why = "no player unit"; return false; }
    if (cat != 1) { *why = "the followed unit is not on foot (category " + std::to_string(cat) + ")"; return false; }
    float p[3];
    if (!Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) { *why = "position unreadable"; return false; }
    u8* su = Ptr(kPlanetUnit);
    u8* best = nullptr; float bd = 1e30f; int bline = -1; DWORD bid = 0;
    for (int line = 0; su && line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            u8 c = 0; unsigned fl = 0; DWORD id = 0; float q[3];
            if (Rd(u + 0x1F, &c) && c == 2 && Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2) && Rd(u + 0x1C, &id) &&
                Rd(u + 0x30, &q[0]) && Rd(u + 0x34, &q[1]) && Rd(u + 0x38, &q[2])) {
                float d2 = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);
                if (d2 < bd) { bd = d2; best = u; bline = line; bid = id; }
            }
            if (!Rd(u + 0xC, &u)) break;
        }
    }
    if (!best) { *why = "no VS unit in the area"; return false; }
    u8* think = PlayerThink(me);
    if (!SafeBoard(me, best)) { *why = "ride request faulted (caught)"; return false; }
    char b[200];
    _snprintf_s(b, _TRUNCATE, "ride requested: VS %p (type 0x%08X, line %d) %.0f cm away (%s)", best, bid, bline, sqrtf(bd),
                think ? "cThink::commandRideVs, the player's own ride" : "bare ride request: your think wasn't found");
    *result = b;
    Event("%s", b);
    return true;
}

bool Lp1DoorIsOpen(int n) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    for (auto& d : g_doors) if (d.n == n) return d.state == 3;
    return false;
}

// CoopSync 2026-12-23 (step 3): doors for co-op. The host's door states ("n:state,..."; 0 closed, >0 opening / open)
// go to its guests; a guest opens what the host opened (a closed door on one PC stops that player completely). Flag
// doors follow the host's mission flags by themselves; the rest (static = broken open, near / vsgate / lift / sink) are
// triggered here. Props never open.
std::string Lp1DoorStatesText() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    std::string s;
    for (auto& d : g_doors) {
        if (!d.unit) continue;
        char b[24];
        _snprintf_s(b, _TRUNCATE, "%s%d:%d", s.empty() ? "" : ",", d.n, d.state > 0 ? 1 : 0);
        s += b;
    }
    return s;
}
int Lp1DoorFollowHost(const std::string& states) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    int opened = 0;
    for (size_t i = 0; i < states.size();) {
        size_t e = states.find(',', i);
        if (e == std::string::npos) e = states.size();
        int n = -1, st = 0;
        if (sscanf_s(states.substr(i, e - i).c_str(), "%d:%d", &n, &st) == 2) {
            for (auto& d : g_doors) {
                if (d.n != n || !d.unit || d.kind == "flag" || d.kind == "prop") continue;   // static: s104's warehouse door, broken on the host
                if (st > 0 && d.force != 1) {
                    d.force = 1;   // held open as by the door command (a plain trigger is shut again by the door's own rule next frame)
                    d.coopForced = true;
                    Event("door %d (%s): open: the host's door is open (co-op)", d.n, d.kind.c_str());
                    opened++;
                } else if (st == 0 && d.coopForced) {   // the host's shut again (a near door behind the team): back to its own rule
                    d.force = -1;
                    d.coopForced = false;
                    Event("door %d (%s): back to its own rule: the host's door is shut (co-op)", d.n, d.kind.c_str());
                    opened++;
                }
            }
        }
        i = e + 1;
    }
    return opened;
}
