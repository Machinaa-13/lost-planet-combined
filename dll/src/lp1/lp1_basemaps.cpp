// LP1's per-placement base maps on LP1 stages (SnowCover 2026-11-28; Chris, s104: "some cars should
// have some snowish look to them", "some snow stuff isn't covering some items"). Header: lp1_basemaps.h.
// Data: work\lp1-port\lp1_basemaps.py -> lpc\basemap\basemaps.txt + lpc\basemap\model\om\...\*.tex.
// Notes: notes\engine\rendering.md "LP1 per-placement base maps", notes\lp1-look.md "Snow on wrecks and pickups".
//
// 1. Base maps. LP1 has no snow shader for objects. Its wrecks get their snow from a second, pre-painted base map that
//    the class's per-material draw callback (vfunc_19) binds over the model's own by the ObjSet record:
//      uOm8613 / uOm8602   uOm86XX::vfunc_19 0x0089BA40   userData[1] 1 = clean (the garage cars), else snow-covered
//      uOm860e (oil drum)  uOm860e::vfunc_19 0x008B4380   userData[1] 1..5 = om860e_BM-01..05 (colour variants)
//      uOm7003 (target mark) uOm7003::vfunc_19 0x008C3F50 the letter of the mission's word: om7003_BM-nn / NM-nn
//    LP2 has the same classes and even loads the cars' second map (uOm8602 +0x2160 / +0x2164, vfunc_41) but never
//    draws it: every wreck is clean, every drum blue-grey, every mark a white disc (dummy_BM).
//    Ours: the converter resolves LP1's rule per placement ("<stage> <class> x y z <old> <new> [<old> <new>]"). On the
//    stage's frames (every 0.25 s) each live unit of a listed class is matched to its line by position (< 1 m, the
//    spawn point; the unit is remembered after that, so a pushed drum keeps its map), and each of its instance
//    materials (uBaseModel +0x124 array of cLP2Material*, count +0x128) whose texture slot (+0x20 base, +0x100.. normal
//    / mask) holds <old> (rTexture +4 = path) gets our rTexture <new>. Each swap takes its own reference
//    (getResource), so a material that releases its slots on destruction stays balanced; the old one's reference is
//    left (it stays resident anyway). Re-checked every scan (a material rebuilt by LP2 gets it again).
// 2. Not done here: ground pickups and marks keep LP2's pale, see-through look near the camera. Their light group
//    (uWeapon::vfunc_53 0x00C7C980 / uOm7003::vfunc_52 0x00D4A190 set 0x4000, a group no aArea_1_08 light has) was
//    tried: moving them to LP1's object lights 0x2000 changed nothing visible (notes\engine\rendering.md).
// [LP1Test] BaseMaps=1 (0 = LP2's maps), read again at every LP1 stage load. LP2 chapters are never touched.
// Door: lp1.basemapSwaps, lp1.basemapUnits; lp1_log lines "basemaps: ...".
#include "../lpc.h"
#include "mission.h"
#include "lp1_basemaps.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {

using u8 = unsigned char;
using GetResource_t = void*(__fastcall*)(void* self, void* edx, u8* dti, const char* path, uint32_t flags);
u8** const kPlanetResource = (u8**)0x018D0CCC;   // g_sPlanetResource
u8* const kTextureDti = (u8*)0x018E16B0;          // rTexture::DTI
constexpr int kSlots[] = {0x20, 0x100, 0x104, 0x108, 0x10C};   // cLP2Material: base, normal, mask, ...

int g_maps = 1;
volatile long g_swaps = 0;
long g_units = 0;
volatile long g_unitsNow = 0;   // units matched in the last scan (door)

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(volatile T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Entry {
    std::string stage, cls;
    float pos[3];
    std::vector<std::pair<std::string, std::string>> pairs;   // old path, our path
};
std::vector<Entry> g_all;
bool g_loaded;
std::vector<const Entry*> g_now;             // this stage's lines
std::map<u8*, const Entry*> g_matched;       // unit -> its line (forgotten when the unit is gone)
std::map<std::string, u8*> g_tex;            // our path -> rTexture (one reference held for the session)
std::map<std::string, bool> g_failed;
double g_next;

void Load() {
    g_loaded = true;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\basemap\\basemaps.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 basemaps: no lpc\\basemap\\basemaps.txt (run work\\lp1-port\\lp1_basemaps.py): LP2's maps"); return; }
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char st[16] = {}, cls[32] = {};
        float x, y, z;
        int used = 0;
        if (sscanf_s(line, "%15s %31s %f %f %f%n", st, (unsigned)sizeof st, cls, (unsigned)sizeof cls, &x, &y, &z, &used) != 5) continue;
        Entry e;
        e.stage = st; e.cls = cls; e.pos[0] = x; e.pos[1] = y; e.pos[2] = z;
        const char* p = line + used;
        char a[200], b[200];
        int n = 0;
        while (sscanf_s(p, "%199s %199s%n", a, (unsigned)sizeof a, b, (unsigned)sizeof b, &n) == 2) {
            e.pairs.push_back({a, b});
            p += n;
        }
        if (!e.pairs.empty()) g_all.push_back(e);
    }
    fclose(f);
    Log("lp1 basemaps: %zu placements in lpc\\basemap\\basemaps.txt", g_all.size());
}

u8* Get(const char* path, uint32_t flags) {
    Lp2LockSnap snap;
    __try {
        u8* sr = *kPlanetResource;
        if (!sr) return nullptr;
        return (u8*)((GetResource_t)0x0049FE10)(sr, nullptr, kTextureDti, path, flags);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_basemaps.cpp:Get")) { return nullptr; }
}
bool FileThere(const std::string& rel) {
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()) + L".tex";
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
u8* Ours(const std::string& path) {
    auto it = g_tex.find(path);
    if (it != g_tex.end()) return it->second;
    if (g_failed.count(path)) return nullptr;
    // LP2 treats a resource file it can't open as fatal: check the file first
    u8* t = FileThere(path) ? Get(path.c_str(), 1) : nullptr;
    if (!t) { g_failed[path] = true; Log("lp1 basemaps: %s.tex %s", path.c_str(), FileThere(path) ? "failed to load" : "missing (run lp1_basemaps.py)"); return nullptr; }
    g_tex[path] = t;
    return t;
}

const char* UnitClass(u8* obj) {
    Lp2LockSnap snap;
    __try {
        using GetDTI_t = u8*(__fastcall*)(void*, void*);
        u8* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_basemaps.cpp:UnitClass")) { return "?"; }
}
u8* LineFirst(int line) {
    u8* su = nullptr, *u = nullptr;
    if (!Rd((void*)0x018D0CD0, &su) || !su) return nullptr;   // g_sPlanetUnit: move lines at +0x20, 0x18 each
    Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    return u;
}

bool SamePath(u8* tex, const std::string& path) {
    char buf[96] = {};
    __try { memcpy(buf, tex + 4, 64); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return !_stricmp(buf, path.c_str());
}

int Apply(u8* u, const Entry& e) {
    u8* arr = nullptr; unsigned n = 0;
    if (!Rd(u + 0x124, &arr) || !arr || !Rd(u + 0x128, &n) || n > 64) return 0;
    int done = 0;
    for (unsigned i = 0; i < n; i++) {
        u8* mat = nullptr;
        if (!Rd(arr + 4 * i, &mat) || !mat) continue;
        for (int off : kSlots) {
            u8* t = nullptr;
            if (!Rd(mat + off, &t) || !t) continue;
            for (auto& pr : e.pairs) {
                if (!SamePath(t, pr.first)) continue;
                u8* mine = Ours(pr.second);
                if (!mine || mine == t) break;
                Get(pr.second.c_str(), 1);   // the material's own reference to it
                if (Wr(mat + off, mine)) { done++; InterlockedIncrement(&g_swaps); }
                break;
            }
        }
    }
    return done;
}

void Scan() {
    std::map<u8*, const Entry*> seen;
    for (int line = 0; line < 64; line++) {
        int guard = 0;
        for (u8* u = LineFirst(line); u && guard < 4096; guard++) {
            u8* next = nullptr;
            Rd(u + 0xC, &next);
            auto m = g_matched.find(u);
            const Entry* e = m != g_matched.end() ? m->second : nullptr;
            if (!e) {
                const char* c = UnitClass(u);
                struct V3 { float v[3]; } q;
                float* p = q.v;
                bool any = false;
                for (const Entry* x : g_now) if (x->cls == c) { any = true; break; }
                if (any && Rd(u + 0x30, &q)) {
                    float best = 100.f * 100.f;
                    for (const Entry* x : g_now) {
                        if (x->cls != c) continue;
                        float dx = p[0] - x->pos[0], dy = p[1] - x->pos[1], dz = p[2] - x->pos[2];
                        float d = dx * dx + dy * dy + dz * dz;
                        if (d < best) { best = d; e = x; }
                    }
                    // two placements of one class never sit within 1 m of each other; still, a line takes one unit
                    if (e) for (auto& s : seen) if (s.second == e) { e = nullptr; break; }
                    if (e) for (auto& s : g_matched) if (s.second == e) { e = nullptr; break; }
                    if (e) {
                        g_units++;
                        int k = Apply(u, *e);
                        if (g_units <= 60)
                            Lp1MissionLog("basemaps: %s %p at (%.0f %.0f %.0f): %d slots -> %s", c, u, p[0], p[1], p[2], k,
                                          e->pairs[0].second.c_str());
                    }
                }
            } else {
                Apply(u, *e);   // a material LP2 rebuilt gets it again
            }
            if (e) seen[u] = e;
            u = next;
        }
    }
    g_matched.swap(seen);
    g_unitsNow = (long)g_matched.size();
}

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_maps = GetPrivateProfileIntW(L"LP1Test", L"BaseMaps", 1, ini.c_str());
}

void OnLoad(const char* stage) {
    ReadIni();   // read again at every LP1 stage load (A/B through the door: write ini + reload)
    if (!g_loaded) Load();
    g_now.clear();
    g_matched.clear();
    if (g_maps) for (const Entry& e : g_all) if (e.stage == stage) g_now.push_back(&e);
    g_next = 0;
    if (!g_now.empty()) Lp1MissionLog("basemaps: %s: %zu placements with LP1's own base map", stage, g_now.size());
}
void OnFrame(const char*, double now, float) {
    if (g_now.empty() || now < g_next) return;
    g_next = now + 0.25;
    Scan();
}
void OnUnload(const char*) { g_now.clear(); g_matched.clear(); g_unitsNow = 0; }
const Lp1StageHook kHook = {"basemaps", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

bool Lp1BaseMapsDoorGet(const char* name, double* v) {
    if (!strcmp(name, "swaps")) { *v = (double)g_swaps; return true; }
    if (!strcmp(name, "units")) { *v = (double)g_unitsNow; return true; }
    return false;
}

void Lp1BaseMapsInstall() {
    static bool done;
    if (done) return;
    done = true;
    ReadIni();
    Lp1MissionAddHook(&kHook);
    Log("lp1 basemaps: [LP1Test] BaseMaps=%d (LP1's per-placement base maps: snowy wrecks, drum colours, target-mark "
        "letters)", g_maps);
}
