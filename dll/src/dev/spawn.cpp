// Developer spawning (Armory, 2026-11-02, job 08 E): "all weapons" and "spawn VS / enemies" from Chris's wishlist.
// Engine notes: notes\engine\weapons.md and vital-suits.md, "Spawning / giving (Armory, 2026-11-02)".
//
// Route: we use the game's own ObjSet spawners, the same code that places an area's enemies and pickups from its
// rObjSet records, with a record we build ourselves:
//   * the loaded rObjSets are at sGameManager (g 0x018520C0) +0x88 [8] (+0x68 [8] = their cObjSetControl). An rObjSet
//     points straight into its OSF file data: +0x68 Hm records (0x130 each), +0x6C Vs (0x140), +0x70 Ak (0x120),
//     +0x74 Om (0x120), +0x78 Wp (0x120); the OSF header (counts u16[5] at +8) sits 0x30 before the Hm records.
//     Record layout = the OSF file record (notes\osf.md): +0x18 unit.enable, +0x19..1B class bytes, +0x40 position,
//     +0x50 angle (degrees), +0x60 scale, +0xC0 userPos[5], +0x110 id.
//   * a template = a record of the same class in a loaded ObjSet (its brain, controller, weapons, userData are what
//     this area already uses, and its resources are loaded). We copy it, move it (userPos too), set group 127 (no
//     zone or script waits on it), clear parent / outline, and call the per-kind spawner (all cdecl, plain RET):
//       Hm 0x00F825C0 (rec, &unit, &ctrl, -1, -1)   Vs 0x00F83DB0 (rec, hmRecords, &unit, &ctrl)
//       Ak 0x00F82730 (rec, &unit, &ctrl, -1, -1)   Om 0x00F82970 (rec, &unit, &ctrl)   Wp 0x00F82BD0 (rec, &unit)
//     They copy what they need from the record (nothing keeps a pointer to it); we still keep our records in a pool.
//     sGameManager +0x2B0 (the group being spawned, copied into unit +0x1160) is set to 127 around the call.
//   * a VS spawns empty by default (controlStatus 0, no controller, riderParam -1, like LP2's 126 parked VS
//     records), so you can board it; kSpawnManned keeps the template's AI pilot.
//   * a weapon into your hands: create it with 0x009AB870 (cat, model, sub, sub2, kind = your +0xCD0, 1, -1, 0)
//     (the generic "create unit by explicit type id": DTI lookup 0x0078F970, newInstance, network index), then
//     0x009D3F80 (thiscall on you; weapon, slot, 0; RET 0xC), the same call pickups and the net code use: your old
//     gun in that slot drops to the ground (or goes to the stowed slot 7 if that is free), the new one is attached
//     (0x009D21E0 -> EQUIP_WEAPON line 0x27) with the game's pickup message. Grenades go to slot 4.
// Safety: a class is spawned only when its resources are surely loaded: it is in the always-resident list
// (0x017315B8, 55 names: uWp08/0a/0c/15-19/30-34/40/41/43/44/6e, uOm7100 ...), or a loaded ObjSet places or holds
// it, or a live unit of it exists. Enemies / Akrid / objects need a template (their brain can't be guessed).
// Thread: everything runs on the game thread at the start of the sPlanetArea update (the door's safe point; the
// area's own zones spawn their groups from area code too), not in the camera update: the unit lines may run in
// parallel there.
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "spawn.h"
#include "imgui.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../lp1/lp1_bandero.h"   // Bandero 2026-12-10: "bandero" = uWp0C variant 0x0B
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>

namespace {

typedef unsigned char u8;

constexpr DWORD kGameManager = 0x018520C0;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr DWORD kDtiHash = 0x018D1F28;      // MtDTI* [256], by id & 0xFF; MtDTI +4 name, +0x14 next, +0x1C id
constexpr DWORD kResidentList = 0x017315B8;  // const char* [55]: classes kept resident (aPowerOn)
constexpr int kRecSize[5] = {0x130, 0x140, 0x120, 0x120, 0x120};
constexpr char kKindChar[5] = {'H', 'V', 'A', 'O', 'W'};
constexpr int kSpawnGroup = 127;

using Create_t = u8*(__cdecl*)(int cat, int model, int sub, int sub2, int kind, int reg, int netIdx, int zero);
using Attach_t = void(__fastcall*)(u8* chr, void* edx, u8* weapon, int slot, int flag);
using SpawnHm_t = char(__cdecl*)(u8* rec, u8** unit, u8** ctrl, int, int);
using SpawnVs_t = char(__cdecl*)(u8* rec, u8* hmRecords, u8** unit, u8** ctrl);
using SpawnAk_t = char(__cdecl*)(u8* rec, u8** unit, u8** ctrl, int, int);
using SpawnOm_t = char(__cdecl*)(u8* rec, u8** unit, u8** ctrl);
using SpawnWp_t = char(__cdecl*)(u8* rec, u8** unit);
using Kill_t = void(__fastcall*)(u8* self, void* edx);
const Create_t CreateUnit = (Create_t)0x009AB870;
const Attach_t AttachWeapon = (Attach_t)0x009D3F80;
const SpawnHm_t SpawnHm = (SpawnHm_t)0x00F825C0;
const SpawnVs_t SpawnVs = (SpawnVs_t)0x00F83DB0;
const SpawnAk_t SpawnAk = (SpawnAk_t)0x00F82730;
const SpawnOm_t SpawnOm = (SpawnOm_t)0x00F82970;
const SpawnWp_t SpawnWp = (SpawnWp_t)0x00F82BD0;

bool g_on;
bool g_construct;   // Forge1 2026-12-08: Construct ([Construct] Enabled=1) places units without the dev tools

// ---------------------------------------------------------------- safe reads
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD addr) { u8* p = nullptr; Rd((void*)addr, &p); return p; }
bool RdBuf(const void* p, void* out, size_t n) {
    __try { memcpy(out, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void CopyName(char* dst, size_t n, const char* src) {  // a game string, guarded
    __try { strncpy_s(dst, n, src, _TRUNCATE); } __except (EXCEPTION_EXECUTE_HANDLER) { dst[0] = 0; }
}

// ---------------------------------------------------------------- classes (MtDTI)
std::map<std::string, DWORD> g_ids;  // lower-case name -> explicit type id (built once)
std::map<DWORD, std::string> g_names;
std::set<DWORD> g_resident;
std::mutex g_classLock;

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((u8)c); return s; }

void BuildClasses() {
    std::lock_guard<std::mutex> l(g_classLock);
    if (!g_ids.empty()) return;
    for (int b = 0; b < 256; b++) {
        u8* d = Ptr(kDtiHash + b * 4);
        for (int n = 0; d && n < 4096; n++) {
            const char* name = nullptr;
            DWORD id = 0;
            u8* next = nullptr;
            if (!Rd(d + 4, &name) || !Rd(d + 0x1C, &id) || !Rd(d + 0x14, &next)) break;
            char buf[64] = {};
            if (name) CopyName(buf, sizeof(buf), name);
            if (buf[0] == 'u') {
                BYTE cat = (BYTE)(id >> 24);
                if (cat == 1 || cat == 2 || cat == 3 || cat == 4 || cat == 6) { g_ids[Lower(buf)] = id; g_names[id] = buf; }
            }
            d = next;
        }
    }
    for (int i = 0; i < 64; i++) {
        const char* name = (const char*)Ptr(kResidentList + i * 4);
        char buf[64] = {};
        if (name) CopyName(buf, sizeof(buf), name);
        if (buf[0] != 'u') break;  // the list ends where the next string table starts
        auto it = g_ids.find(Lower(buf));
        if (it != g_ids.end()) g_resident.insert(it->second);
    }
    Log("spawn: %u unit classes with explicit ids, %u always resident", (unsigned)g_ids.size(), (unsigned)g_resident.size());
}

// "uWp33", "wp33", "0x04330000", or a weapon nickname -> id (0 = unknown)
DWORD ClassId(const char* s, std::string* why) {
    BuildClasses();
    std::string n = Lower(s ? s : "");
    while (!n.empty() && isspace((u8)n.back())) n.pop_back();
    static const std::map<std::string, std::string> nick = {
        {"mg", "uwp30"}, {"machinegun", "uwp30"}, {"machine-gun", "uwp30"}, {"shotgun", "uwp31"},
        {"rifle", "uwp32"}, {"sniper", "uwp32"}, {"rocket", "uwp33"}, {"launcher", "uwp33"}, {"shield", "uwp34"},
        {"grenade", "uwp15"}, {"gatling", "uwp41"}};
    auto k = nick.find(n);
    if (k != nick.end()) n = k->second;
    if (n == "plasma" || n == "0x04320002") return 0x04320002;   // EnemyGuns 2026-12-24: LP2's plasma gun = the rifle's class, variant 2 (uWp34 is its shield)
    if (n == "bandero" || n == "0x040c000b") return kBanderoId;   // Bandero's pistol: LP2's handgun class + variant 0x0B
    if (n.size() > 2 && n[0] == '0' && n[1] == 'x') {
        DWORD id = strtoul(n.c_str(), nullptr, 16);
        std::lock_guard<std::mutex> l(g_classLock);
        if (g_names.count(id)) return id;
        *why = "no unit class has id " + n;
        return 0;
    }
    if (!n.empty() && n[0] != 'u') n = "u" + n;
    std::lock_guard<std::mutex> l(g_classLock);
    auto it = g_ids.find(n);
    if (it == g_ids.end()) { *why = std::string("unknown unit class '") + (s ? s : "") + "' (names like uVs00, uWp33, uAk0D)"; return 0; }
    return it->second;
}
std::string NameOf(DWORD id) {
    if (Lp1BanderoIsId(id)) return "bandero";
    if (id == 0x04320002) return "plasma (uWp32 variant 2)";
    std::lock_guard<std::mutex> l(g_classLock);
    auto it = g_names.find(id);
    if (it != g_names.end()) return it->second;
    char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", id); return b;
}
bool Resident(DWORD id) { if (id == 0x04320002) id = 0x04320000; std::lock_guard<std::mutex> l(g_classLock); return g_resident.count(id) != 0; }

DWORD RecClass(const u8* r) { return (DWORD)r[0x19] << 24 | (DWORD)r[0x1A] << 16 | (DWORD)r[0x1B] << 8; }
DWORD ArmClass(const u8* a) { return (DWORD)a[1] << 24 | (DWORD)a[2] << 16 | (DWORD)a[3] << 8; }  // 5-byte arm param

// ---------------------------------------------------------------- loaded ObjSets
struct Tpl { u8* rec = nullptr; int kind = -1; u8* hmRecords = nullptr; };

// calls f(kind, record, hmRecords) for every used record of every loaded rObjSet (guarded)
template <class F> void EachRecord(F f) {
    u8* gm = Ptr(kGameManager);
    if (!gm) return;
    for (int i = 0; i < 8; i++) {
        u8* os = Ptr((DWORD)(gm + 0x88 + i * 4));
        if (!os) continue;
        u8* base[5] = {};
        for (int k = 0; k < 5; k++) base[k] = Ptr((DWORD)(os + 0x68 + k * 4));
        if (!base[0]) continue;
        u8* hdr = base[0] - 0x30;
        DWORD magic = 0;
        if (!Rd(hdr, &magic) || magic != 0x0046534F) continue;  // "OSF\0"
        for (int k = 0; k < 5; k++) {
            unsigned short cnt = 0;
            if (!base[k] || !Rd(hdr + 8 + k * 2, &cnt)) continue;
            for (int r = 0; r < cnt && r < 512; r++) {
                u8* rec = base[k] + r * kRecSize[k];
                int used = 0;
                u8 en = 0;
                if (!Rd(rec, &used) || !Rd(rec + 0x18, &en)) break;
                if (used == -1 || used == -2) continue;
                f(k, rec, base[0]);
            }
        }
    }
}

// best template for a class: unit.enable 1; for a VS prefer an empty one unless manned (then a rider >= 1000)
Tpl FindTemplate(DWORD id, bool manned) {
    Tpl best, any;
    // Lab 2026-11-03: a disabled record (unit.enable 0, never created at area load) is a template too, used only when
    // no enabled one exists: the dev room's ObjSet keeps its spawn templates that way (work\lp1-port\dev_room.py)
    bool anyEnabled = false;
    EachRecord([&](int, u8* rec, u8*) { if (rec[0x18] == 1 && RecClass(rec) == id) anyEnabled = true; });
    EachRecord([&](int k, u8* rec, u8* hm) {
        if ((rec[0x18] != 1 && (anyEnabled || rec[0x18] != 0)) || RecClass(rec) != id) return;
        if (!any.rec) any = {rec, k, hm};
        if (k == 1) {
            int rider = *(int*)(rec + 0x134);
            bool empty = rec[0x0C] == 0;
            if (manned ? (!empty && rider >= 1000) : empty) { if (!best.rec) best = {rec, k, hm}; }
        } else if (!best.rec) best = {rec, k, hm};
    });
    return best.rec ? best : any;
}

bool HeldByTemplates(DWORD id) {
    bool found = false;
    EachRecord([&](int k, u8* rec, u8*) {
        if (found || (k != 0 && k != 1)) return;
        int arms = k == 0 ? 3 : 4;
        for (int a = 0; a < arms; a++) {
            const u8* p = rec + 0x120 + a * 5;
            if (p[0] == 1 && ArmClass(p) == id) { found = true; return; }
        }
    });
    return found;
}

// ---------------------------------------------------------------- units
u8* LineFirst(int line) {
    u8* su = Ptr(kPlanetUnit);
    return su ? Ptr((DWORD)(su + 0x20 + line * 0x18 + 0xC)) : nullptr;
}
template <class F> void EachUnit(F f) {
    for (int line = 0; line < 48; line++) {
        u8* u = LineFirst(line);
        for (int n = 0; u && n < 8192; n++) {
            if (!f(u, line)) return;
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
bool LiveOfClass(DWORD id) {
    bool found = false;
    EachUnit([&](u8* u, int) { DWORD t = 0; if (Rd(u + 0x1C, &t) && (t & 0xFFFFFF00) == id) { found = true; return false; } return true; });
    return found;
}
bool OnALine(u8* unit) {
    bool found = false;
    EachUnit([&](u8* u, int) { if (u == unit) { found = true; return false; } return true; });
    return found;
}
bool Alive(u8* u) { DWORD f = 0; return Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2); }

u8* Me() {
    u8* cam = (u8*)rb::CameraIfFresh();
    u8* m = nullptr;
    if (cam) Rd(cam + 0x200, &m);
    return m;
}

bool Loaded(DWORD id, std::string* how) {
    if (Lp1BanderoIsId(id)) id &= 0xFFFFFF00;   // its class uWp0C (resident)
    if (Resident(id)) { *how = "resident"; return true; }
    bool placed = false;
    EachRecord([&](int, u8* rec, u8*) { if (!placed && RecClass(rec) == id) placed = true; });
    if (placed) { *how = "placed here"; return true; }
    if (HeldByTemplates(id)) { *how = "held here"; return true; }
    if (LiveOfClass(id)) { *how = "live here"; return true; }
    return false;
}

// our records: never freed (nothing should keep a pointer to them, but it costs 20 KB to be sure)
__declspec(align(16)) u8 g_pool[64][0x140];
int g_poolNext;
u8* NewRecord() { u8* r = g_pool[g_poolNext++ & 63]; memset(r, 0, 0x140); return r; }

// group 127 while the game's spawner runs (it copies sGameManager +0x2B0 into unit +0x1160)
struct GroupSwap {
    u8* gm = Ptr(kGameManager);
    DWORD old = 0;
    GroupSwap() { if (gm) { Rd(gm + 0x2B0, &old); *(DWORD*)(gm + 0x2B0) = kSpawnGroup; } }
    ~GroupSwap() { if (gm) *(DWORD*)(gm + 0x2B0) = old; }
};

char CallSpawner(int kind, u8* rec, u8* hm, u8** unit, u8** ctrl) {
    Lp2LockSnap lp2snap280;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        switch (kind) {
        case 0: return SpawnHm(rec, unit, ctrl, -1, -1);
        case 1: return SpawnVs(rec, hm, unit, ctrl);
        case 2: return SpawnAk(rec, unit, ctrl, -1, -1);
        case 3: return SpawnOm(rec, unit, ctrl);
        case 4: return SpawnWp(rec, unit);
        }
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap280, "spawn.cpp:280")) { return -1; }
    return 0;
}

u8* SafeCreate(DWORD id, u8 kindByte) {
    __try {
        return CreateUnit(id >> 24, (id >> 16) & 0xFF, (id >> 8) & 0xFF, id & 0xFF, kindByte, 1, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return (u8*)-1; }
}
bool SafeAttach(u8* me, u8* w, int slot) {
    __try { AttachWeapon(me, nullptr, w, slot, 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeKill(u8* u) {  // vtable slot 12 = kill (state -> 3; its line deletes it)
    Lp2LockSnap lp2snap301;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Kill_t)(*(void***)u)[12])(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap301, "spawn.cpp:301")) { return false; }
}

int KindOfCategory(DWORD id) {
    switch (id >> 24) { case 1: return 0; case 2: return 1; case 3: return 2; case 6: return 3; case 4: return 4; }
    return -1;
}

// ---------------------------------------------------------------- choices for the overlay
std::vector<SpawnChoice> g_choices;
std::mutex g_choiceLock;
u8* g_choicesFor;  // first loaded rObjSet when the list was built

void RefreshChoices() {
    u8* gm = Ptr(kGameManager);
    u8* first = gm ? Ptr((DWORD)(gm + 0x88)) : nullptr;
    if (first == g_choicesFor && first) return;
    BuildClasses();
    std::map<DWORD, SpawnChoice> m;
    EachRecord([&](int k, u8* rec, u8*) {
        if (rec[0x18] > 1) return;  // Lab 2026-11-03: disabled templates (unit.enable 0) are listed too
        DWORD id = RecClass(rec);
        auto& c = m[id];
        c.kind = kKindChar[k];
        c.templates++;
        if (k == 0 || k == 1)
            for (int a = 0; a < (k == 0 ? 3 : 4); a++) {
                const u8* p = rec + 0x120 + a * 5;
                if (p[0] == 1 && p[1] == 4) { auto& w = m[ArmClass(p)]; w.kind = 'W'; }
            }
    });
    {
        std::lock_guard<std::mutex> l(g_classLock);
        for (DWORD id : g_resident) if ((id >> 24) == 4) m[id].kind = 'W';
    }
    std::vector<SpawnChoice> v;
    for (auto& [id, c] : m) {
        SpawnChoice s = c;
        s.cls = NameOf(id);
        s.resident = Resident(id);
        if (s.cls.rfind("0x", 0) == 0) continue;  // class not in this exe
        v.push_back(s);
    }
    std::lock_guard<std::mutex> l(g_choiceLock);
    g_choices = v;
    g_choicesFor = first;
}

// ---------------------------------------------------------------- queue
struct Req { int what; std::string cls; float x, y, z; bool ahead; float metres; };  // what: 0 hand, 1 pickup, 2 unit
std::deque<Req> g_q;
std::mutex g_qLock;
std::string g_last;  // last result, for the overlay

bool Queue(const Req& r) {
    if (!g_on) { Log("spawn: refused (%s): dev tools off ([Dev] Enabled=1)", r.cls.c_str()); return false; }
    std::string why;
    if (!ClassId(r.cls.c_str(), &why)) { Log("spawn: refused: %s", why.c_str()); return false; }
    std::lock_guard<std::mutex> l(g_qLock);
    if (g_q.size() >= 16) { Log("spawn: refused (%s): queue full", r.cls.c_str()); return false; }
    g_q.push_back(r);
    return true;
}

}  // namespace

// ================================================================ game-thread work
bool SpawnAheadPos(float metres, float xyz[3], float* yawDeg) {
    u8* me = Me();
    if (!me) return false;
    float p[3], q[4];
    if (!RdBuf(me + 0x30, p, sizeof(p)) || !RdBuf(me + 0x40, q, sizeof(q))) return false;
    float fx = 2.f * (q[0] * q[2] + q[3] * q[1]), fz = 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]);
    float len = sqrtf(fx * fx + fz * fz);
    if (len < 1e-4f) { fx = 0.f; fz = 1.f; len = 1.f; }
    fx /= len; fz /= len;
    xyz[0] = p[0] + fx * metres * 100.f;
    xyz[1] = p[1];
    xyz[2] = p[2] + fz * metres * 100.f;
    if (yawDeg) *yawDeg = atan2f(fx, fz) * 57.29578f;
    return true;
}

bool SpawnUnitNow(const char* cls, float x, float y, float z, float yawDeg, int flags, std::string* why,
                  void** unitOut, void** ctrlOut, std::string* what) {
    if (!g_on && !g_construct) { *why = "dev tools off ([Dev] Enabled=1)"; return false; }
    if (!Me()) { *why = "not in gameplay"; return false; }
    DWORD id = ClassId(cls, why);
    if (!id) return false;
    bool manned = (flags & kSpawnManned) != 0;
    Tpl t = FindTemplate(id, manned);
    int kind = t.rec ? t.kind : KindOfCategory(id);
    if (kind < 0) { *why = NameOf(id) + " is not a human, VS, Akrid, object or weapon"; return false; }
    std::string how;
    if (!t.rec) {
        if (kind == 0 || kind == 2 || kind == 3) {
            *why = NameOf(id) + ": no placement of this class in the loaded ObjSets, so its brain and resources are unknown here (try a class from 'spawn list')";
            return false;
        }
        if (!Loaded(id, &how)) { *why = NameOf(id) + " isn't loaded in this area (not resident, not placed or held here, none alive)"; return false; }
    } else how = "template";
    u8* rec = NewRecord();
    if (t.rec) {
        if (!RdBuf(t.rec, rec, kRecSize[kind])) { *why = "template unreadable"; return false; }
        rec[0x18] = 1;  // Lab 2026-11-03: a disabled template spawns enabled
    } else {
        *(int*)rec = kind;
        rec[0x18] = 1;
        rec[0x19] = (u8)(id >> 24); rec[0x1A] = (u8)(id >> 16); rec[0x1B] = (u8)(id >> 8); rec[0x1C] = (u8)id;
        float one[3] = {1.f, 1.f, 1.f};
        memcpy(rec + 0x60, one, 12);
        *(int*)(rec + 0x2C) = -1;   // parent joint none
        *(int*)(rec + 0x110) = 0x1FF;
        if (kind == 1) { *(int*)(rec + 0x134) = -1; *(int*)(rec + 0x138) = -1; }
    }
    float old[3];
    memcpy(old, rec + 0x40, 12);
    float pos[4] = {x, y, z, 0.f};
    memcpy(rec + 0x40, pos, 16);
    ((float*)(rec + 0x50))[1] = yawDeg;
    *(int*)(rec + 4) = kSpawnGroup;
    rec[0x20] = 0;                 // no parent
    memset(rec + 0x30, 0, 5);      // no objective outline
    for (int i = 0; i < 5; i++) {  // patrol / target points move with the unit
        float* up = (float*)(rec + 0xC0 + i * 16);
        if (up[0] != 0.f || up[1] != 0.f || up[2] != 0.f) { up[0] += x - old[0]; up[1] += y - old[1]; up[2] += z - old[2]; }
    }
    if (kind == 1 && !manned) {    // empty VS: like LP2's own parked VS records
        *(int*)(rec + 8) = 0;
        rec[0x0C] = 0; rec[0x0D] = 0;
        *(DWORD*)(rec + 0x10) = 0;
        *(int*)(rec + 0x134) = -1;
        *(int*)(rec + 0x138) = -1;
    }
    u8 *unit = nullptr, *ctrl = nullptr;
    char ok;
    {
        GroupSwap g;
        ok = CallSpawner(kind, rec, t.hmRecords, &unit, &ctrl);
    }
    if (ok == -1) { *why = "the game's spawner faulted (caught)"; return false; }
    if (!ok || !unit) { *why = "the game's spawner said no (rule/difficulty check, or no free network slot)"; return false; }
    char b[160];
    _snprintf_s(b, _TRUNCATE, "%s (%s, %s%s) at %.0f %.0f %.0f", NameOf(id).c_str(), kind == 1 ? (manned ? "manned VS" : "empty VS") : kind == 4 ? "pickup" : "unit",
                how.c_str(), t.rec ? "" : ", default record", x, y, z);
    if (Lp1BanderoIsId(id)) Lp1BanderoAdopt(unit);   // the pickup record has no variant byte: make it Bandero's now
    if (what) *what = b;
    if (unitOut) *unitOut = unit;
    if (ctrlOut) *ctrlOut = ctrl;
    Log("spawn: %s, unit %p ctrl %p", b, unit, ctrl);
    return true;
}

bool SpawnGiveNow(const char* clsOrId, bool toHand, std::string* why, void** unitOut, std::string* what) {
    if (!g_on) { *why = "dev tools off ([Dev] Enabled=1)"; return false; }
    u8* me = Me();
    if (!me) { *why = "not in gameplay"; return false; }
    DWORD id = ClassId(clsOrId, why);
    if (!id) return false;
    if ((id >> 24) != 4) { *why = NameOf(id) + " is not a weapon (uWp..)"; return false; }
    std::string how;
    if (!Loaded(id, &how)) { *why = NameOf(id) + " isn't loaded in this area (not resident, not placed or held here, none alive)"; return false; }
    u8 cat = 0;
    Rd(me + 0x1F, &cat);
    if (toHand && cat != 1) toHand = false;  // in a VS: drop it next to you instead
    if (!toHand) {
        float p[3], yaw = 0.f;
        if (!SpawnAheadPos(1.0f, p, &yaw)) { *why = "no position"; return false; }
        return SpawnUnitNow(clsOrId, p[0], p[1] + 30.f, p[2], yaw, 0, why, unitOut, nullptr, what);
    }
    u8 model = (u8)(id >> 16);
    int slot = (model >= 0x15 && model <= 0x23) ? 4 : 0;  // grenades: the grenade slot
    u8 kindByte = 1;
    Rd(me + 0xCD0, &kindByte);
    u8* w = SafeCreate(id, kindByte);
    if (w == (u8*)-1) { *why = "create faulted (caught)"; return false; }
    if (!w) { *why = "the game refused to create " + NameOf(id) + " (no free network slot?)"; return false; }
    if (!SafeAttach(me, w, slot)) { *why = "attach faulted (caught)"; return false; }
    u8* now = nullptr;
    Rd(me + 0x1688 + slot * 4, &now);
    if (now != w) {
        SafeKill(w);
        *why = "the game didn't attach it (online rules?)";
        return false;
    }
    if (Lp1BanderoIsId(id)) Lp1BanderoAdopt(w);
    char b[128];
    _snprintf_s(b, _TRUNCATE, "%s into slot %d (%s)", NameOf(id).c_str(), slot, how.c_str());
    if (what) *what = b;
    if (unitOut) *unitOut = w;
    Log("spawn: gave %s, weapon %p", b, w);
    return true;
}

bool SpawnKillNow(void* unitV, void* ctrlV, std::string* why) {
    u8* unit = (u8*)unitV;
    u8* ctrl = (u8*)ctrlV;
    if (!unit || !OnALine(unit) || !Alive(unit)) { *why = "the unit is gone already"; return false; }
    if (!SafeKill(unit)) { *why = "kill faulted (caught)"; return false; }
    if (ctrl && OnALine(ctrl) && Alive(ctrl)) SafeKill(ctrl);
    Log("spawn: killed %p (ctrl %p)", unit, ctrl);
    return true;
}

// Forge1 2026-12-08: is a character working this unit right now (uHuman mpActionObjectTarget +0x17A4, e.g. a data
// post being activated)? Killing it then crashes that character's brain: cThinkHuman::vfunc_05_taskStep 0x00924BC5
// reads the nulled target in task 9 sub 1 (LP2d dev room, a partner on a Construct-placed uOm7100).
bool SpawnUnitInUse(void* unit) {
    if (!unit) return false;
    bool used = false;
    EachUnit([&](u8* u, int) {
        BYTE cat = 0;
        u8* t = nullptr;
        if (Rd(u + 0x1F, &cat) && cat == 1 && Rd(u + 0x17A4, &t) && t == (u8*)unit) { used = true; return false; }
        return true;
    });
    return used;
}

std::vector<SpawnHuman> SpawnHumans() {
    std::vector<SpawnHuman> v;
    EachUnit([&](u8* u, int line) {
        BYTE cat = 0;
        SpawnHuman h{u, line, 0, {}};
        if (Rd(u + 0x1F, &cat) && cat == 1 && Rd(u + 0x1C, &h.typeId) && Rd(u + 0x30, &h.pos[0]) && Rd(u + 0x34, &h.pos[1]) && Rd(u + 0x38, &h.pos[2]))
            v.push_back(h);
        return v.size() < 64;
    });
    return v;
}

void SpawnFrame() {
    if (!g_on && !g_construct) return;
    if (!rb::CameraIfFresh()) return;  // gameplay only
    RefreshChoices();
    if (!g_on) return;  // Construct only: the choices, no queue
    Req r;
    {
        std::lock_guard<std::mutex> l(g_qLock);
        if (g_q.empty()) return;
        r = g_q.front();
        g_q.pop_front();
    }
    std::string why, what;
    bool ok;
    if (r.what == 2) {
        float p[3] = {r.x, r.y, r.z}, yaw = 0.f, ahead[3];
        if (SpawnAheadPos(r.ahead ? r.metres : 0.f, ahead, &yaw) && r.ahead) memcpy(p, ahead, sizeof(p));
        ok = SpawnUnitNow(r.cls.c_str(), p[0], p[1], p[2], yaw + 180.f, 0, &why, nullptr, nullptr, &what);
    } else {
        ok = SpawnGiveNow(r.cls.c_str(), r.what == 0, &why, nullptr, &what);
    }
    g_last = ok ? what : r.cls + ": " + why;
    if (!ok) Log("spawn: %s FAILED: %s", r.cls.c_str(), why.c_str());
}

// ================================================================ API
bool SpawnWeapon(const char* c) { return Queue({0, c ? c : ""}); }
bool SpawnWeaponPickup(const char* c) { return Queue({1, c ? c : ""}); }
bool SpawnUnit(const char* c, float x, float y, float z) { return Queue({2, c ? c : "", x, y, z, false, 0.f}); }
bool SpawnUnitAhead(const char* c, float m) { return Queue({2, c ? c : "", 0, 0, 0, true, m}); }
bool SpawnAvailable() { return g_on; }
void SpawnAllowConstruct() { g_construct = true; }  // Forge1 2026-12-08

std::vector<SpawnChoice> SpawnChoices() {
    std::vector<SpawnChoice> v;
    { std::lock_guard<std::mutex> l(g_choiceLock); v = g_choices; }
    // Bandero 2026-12-10: Bandero's pistol (uWp0C variant 0x0B) when its class is resident and the host's ARSENAL
    // lets LP1 weapons in (checked on every call: the cached list above is rebuilt only per area)
    if (Lp1BanderoAllowed() && Resident(kBanderoId & 0xFFFFFF00)) v.push_back({"bandero", 'W', 0, true});
    return v;
}

void SpawnInstall() {
    g_on = DevEnabled();
    if (g_on) Log("spawn: ready (F11 Cheats > Spawn, door 'spawn')");
}

// ================================================================ F11 panel
void SpawnPanel() {
    if (!g_on) return;
    static int weapon = -1, unit = -1;
    static float ahead = 6.f;
    auto list = SpawnChoices();
    std::vector<const SpawnChoice*> wps, units;
    for (auto& c : list) (c.kind == 'W' ? wps : units).push_back(&c);
    if (list.empty()) { ImGui::TextDisabled("Spawn: (in gameplay only)"); return; }
    auto label = [](const SpawnChoice* c) {
        static char b[64];
        if (c->kind == 'W') _snprintf_s(b, _TRUNCATE, "%s%s", c->cls.c_str(), c->resident ? "" : " (this area)");
        else _snprintf_s(b, _TRUNCATE, "%s  %c x%d", c->cls.c_str(), c->kind, c->templates);
        return (const char*)b;
    };
    if (weapon >= (int)wps.size()) weapon = -1;
    if (unit >= (int)units.size()) unit = -1;
    ImGui::SetNextItemWidth(170.f);
    if (ImGui::BeginCombo("##wp", weapon < 0 ? "weapon..." : label(wps[weapon]))) {
        for (int i = 0; i < (int)wps.size(); i++) if (ImGui::Selectable(label(wps[i]), i == weapon)) weapon = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Give") && weapon >= 0) SpawnWeapon(wps[weapon]->cls.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Drop") && weapon >= 0) SpawnWeaponPickup(wps[weapon]->cls.c_str());
    ImGui::SetNextItemWidth(170.f);
    if (ImGui::BeginCombo("##unit", unit < 0 ? "VS / enemy..." : label(units[unit]))) {
        for (int i = 0; i < (int)units.size(); i++) if (ImGui::Selectable(label(units[i]), i == unit)) unit = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Spawn ahead") && unit >= 0) SpawnUnitAhead(units[unit]->cls.c_str(), ahead);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60.f);
    ImGui::DragFloat("m##ahead", &ahead, 0.5f, 2.f, 60.f, "%.0f m");
    if (!g_last.empty()) ImGui::TextDisabled("%s", g_last.c_str());
}
