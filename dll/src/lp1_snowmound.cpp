// Snow-coloured dig mounds in LP1 stages (Cache, 2026-11-02; notes\lp1-enemies.md "Dig piles", engine\weapons.md
// "Buried pickups / dig piles"). LP2's own chapters keep the dirt look. [LP1Test] SnowMounds=1 (default) / 0 = off.
//
// Only uOm8100, the mound LP1's piles use (uOm8103 / 8104 are LP2's rubble / scrap-metal piles). Two things make it
// look like dirt on LP1 snow:
// 1. The colour map (model\om\om8100\om8100_BM-00). The models and textures are always resident (aPowerOn, loaded at
//    boot), so a scene-scoped redirect line never sees them requested in an LP1 stage. Instead, while an LP1 stage is
//    up, the renderer texture of each colour map is swapped for our snow version (work\lp1-port\snow_mound.py ->
//    nativePC\lpc\snowmound\om8100_BM-00.tex, same size / format / mips; list in lpc\snowmound\swap.txt) and swapped
//    back in every other scene.
//      rTexture (0x018E16B0, size 0xE8): +0xCC = the nDraw::Texture* that rTexture::vfunc_09 0x00544870 creates on
//      load; models keep rTexture* in their materials, and the draw reads +0xCC, so the swap shows at once. Both
//      rTextures are held (one reference each) for the rest of the session.
// 2. The light group. uOm8100::initMound (vfunc_52 0x00D0A940) sets uBaseModel::mLightGroup (+0x14C) to
//    (old & ~0x2000) | 0x800000: only light group 0x800000, which in aArea_1_08 is a dim warm light (a white texture
//    comes out tan, ~40-50 % of the ground's brightness). In LP1 stages each mound is moved to group 0x2000 (the
//    sun group characters get; measured in game: lit side like sunlit snow, shaded side like the snow in shade).
//    Mounds are per-area units, so nothing needs restoring.
// 3. The shadow (Chris, after the first version: "a hard near-black band along the lower right edge"). It is the
//    mound's cast shadow on LP1 ground, which receives LP2's sun shadow at full strength (the fence shadows are just
//    as black). rModel +0x70 = the mesh table (0x30 per mesh, +00 u16 pass mask); pass bit 0x0008 is the
//    shadow-caster pass (LP2's terrain mask 0xFDF7 has it off; clearing it on the mound removes only its shadow,
//    tested bit by bit through the door). Cleared in LP1 stages ("meshmask" line in swap.txt), restored elsewhere.
// What did NOT work (tested, LP2x): a white _MM mask, editing the resident model's material constants (+0x40..; the
// constants are taken per instance at creation, uBaseModel::mpMaterials), copying a whole material from a modified
// model copy. The light group is what makes them dark.
#include "lpc.h"
#include "lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <string>
#include <vector>

namespace {

using GetResource_t = void*(__fastcall*)(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kTextureDti = (BYTE*)0x018E16B0;          // rTexture::DTI
constexpr int kDrawTex = 0xCC;                        // rTexture: nDraw::Texture*
constexpr int kLightGroup = 0x14C;                    // uBaseModel::mLightGroup
constexpr uint32_t kMoundGroup = 0x800000, kSunGroup = 0x2000;

struct Pair {
    std::string lp2;    // resident texture
    std::string snow;   // ours, under nativePC (no extension)
    BYTE* orig = nullptr;
    BYTE* ours = nullptr;
    void* saved = nullptr;  // the original nDraw::Texture*
    bool failed = false;
};
// nativePC\lpc\snowmound\swap.txt (written by snow_mound.py): "<resident texture path><TAB><our texture path>" per line
std::vector<Pair> g_pairs;
// "meshmask<TAB><resident model><TAB><first mesh pass mask hex><TAB><first mesh vertex count><TAB><mesh count><TAB><bits
// to clear hex>": the rModel's mesh table (0x30 per mesh, +00 u16 pass mask, +02 u16 vertex count; found behind one of
// the rModel's pointers by the first mesh's mask / vertex count) gets those pass bits cleared in LP1 stages, restored
// elsewhere. Used to stop the mound casting its hard black shadow onto LP1 ground.
struct MeshMask {
    std::string model;
    uint32_t sigMask = 0, sigVerts = 0, clear = 0;
    int count = 0;
    BYTE* meshes = nullptr;
    std::vector<uint16_t> saved;
    bool failed = false;
};
std::vector<MeshMask> g_masks;
BYTE* const kModelDti = (BYTE*)0x018E16D0;            // rModel::DTI
bool g_loaded;
int g_enabled = -1;
bool g_swapped;
unsigned g_tick;
int g_relit;

void LoadPairs() {
    g_loaded = true;
    std::wstring file = g_gameDir + L"\\nativePC\\lpc\\snowmound\\swap.txt";
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) { Log("lp1 snow mounds: no lpc\\snowmound\\swap.txt (run work\\lp1-port\\snow_mound.py); light group only"); return; }
    char line[600];
    while (fgets(line, sizeof(line), f)) {
        char a[300] = {}, b[300] = {};
        char m[300] = {};
        unsigned sm = 0, sv = 0, cl = 0;
        int cnt = 0;
        if (!strncmp(line, "meshmask\t", 9) &&
            sscanf_s(line + 9, "%299[^\t]\t%x\t%u\t%d\t%x", m, (unsigned)sizeof(m), &sm, &sv, &cnt, &cl) == 5) {
            MeshMask mm;
            mm.model = m; mm.sigMask = sm; mm.sigVerts = sv; mm.count = cnt; mm.clear = cl;
            g_masks.push_back(mm);
            continue;
        }
        if (line[0] == '#' || sscanf_s(line, "%299[^\t\r\n]\t%299[^\t\r\n]", a, (unsigned)sizeof(a), b, (unsigned)sizeof(b)) != 2) continue;
        Pair p;
        p.lp2 = a;
        p.snow = b;
        g_pairs.push_back(p);
    }
    fclose(f);
    Log("lp1 snow mounds: %zu textures to swap, %zu mesh pass masks in LP1 stages", g_pairs.size(), g_masks.size());
}

BYTE* Get(const char* path, uint32_t flags) {
    Lp2LockSnap lp2snap99;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        if (!sr) return nullptr;
        return (BYTE*)((GetResource_t)0x0049FE10)(sr, nullptr, kTextureDti, path, flags);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap99, "lp1_snowmound.cpp:99")) { return nullptr; }
}

BYTE* GetModel(const char* path) {
    Lp2LockSnap lp2snap107;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        if (!sr) return nullptr;
        return (BYTE*)((GetResource_t)0x0049FE10)(sr, nullptr, kModelDti, path, 0x80);  // resident: cache only
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap107, "lp1_snowmound.cpp:107")) { return nullptr; }
}
BYTE* FindMeshes(BYTE* mdl, uint32_t mask, uint32_t verts, int* where) {
    for (int i = 0; i < 0x220; i += 4) {
        Lp2LockSnap lp2snap115;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
        __try {
            BYTE* blk = *(BYTE**)(mdl + i);
            if ((uintptr_t)blk < 0x10000 || ((uintptr_t)blk & 3)) continue;
            if (*(uint16_t*)blk == mask && *(uint16_t*)(blk + 2) == verts) { *where = i; return blk; }
        } __except (Lp2LockFault(GetExceptionCode(), lp2snap115, "lp1_snowmound.cpp:115")) {}
    }
    return nullptr;
}
bool SetU16(BYTE* p, uint16_t v) { __try { *(volatile uint16_t*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint16_t GetU16(BYTE* p) { __try { return *(uint16_t*)p; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }

// FindMeshes probes every pointer-sized word of the rModel and read through the non-pointers ahead of the mesh table
// (2 access violations per session at the first LP1 stage, swallowed until Hang's lock guard logged them). The table
// is at rModel+0x70 (measured: "meshes @... (rModel+0x70)"), so look there first, and only read memory VirtualQuery
// says is committed and readable; the old scan stays as the fallback for a model laid out differently.
bool Readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi;
    if ((uintptr_t)p < 0x10000 || !VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    if (!(mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
BYTE* MeshesAt(BYTE* mdl, int i, uint32_t mask, uint32_t verts) {
    if (!Readable(mdl + i, 4)) return nullptr;
    BYTE* blk = *(BYTE**)(mdl + i);
    if (((uintptr_t)blk & 3) || !Readable(blk, 4)) return nullptr;
    return (*(uint16_t*)blk == mask && *(uint16_t*)(blk + 2) == verts) ? blk : nullptr;
}
BYTE* FindMeshesSafe(BYTE* mdl, uint32_t mask, uint32_t verts, int* where) {
    constexpr int kMeshTable = 0x70;   // rModel: mesh table pointer
    if (BYTE* b = MeshesAt(mdl, kMeshTable, mask, verts)) { *where = kMeshTable; return b; }
    for (int i = 0; i < 0x220; i += 4)
        if (BYTE* b = MeshesAt(mdl, i, mask, verts)) { *where = i; return b; }
    return nullptr;
}

void Masks(bool on) {
    for (MeshMask& m : g_masks) {
        if (m.failed) continue;
        if (on) {
            if (!m.meshes) {
                BYTE* mdl = GetModel(m.model.c_str());
                int where = 0;
                m.meshes = mdl ? FindMeshesSafe(mdl, m.sigMask, m.sigVerts, &where) : nullptr;
                if (!m.meshes || m.count <= 0 || m.count > 64) { Log("lp1 snow mounds: %s mesh table not found (model %p)", m.model.c_str(), mdl); m.failed = true; continue; }
                m.saved.resize(m.count);
                for (int i = 0; i < m.count; i++) m.saved[i] = GetU16(m.meshes + 0x30 * i);
                Log("lp1 snow mounds: %s meshes @%p (rModel+0x%X), pass mask %04X: clearing %04X", m.model.c_str(), m.meshes, where, m.saved[0], m.clear);
            }
            for (int i = 0; i < m.count; i++) SetU16(m.meshes + 0x30 * i, (uint16_t)(m.saved[i] & ~m.clear));
        } else if (m.meshes) {
            for (int i = 0; i < m.count; i++) SetU16(m.meshes + 0x30 * i, m.saved[i]);
        }
    }
}

bool FileThere(const char* rel) {
    std::string s = rel;
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(s.begin(), s.end()) + L".tex";
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool SetDrawTex(BYTE* tex, void* v) {
    __try { *(void* volatile*)(tex + kDrawTex) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void* DrawTex(BYTE* tex) {
    __try { return *(void**)(tex + kDrawTex); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

void Swap(bool on) {
    int n = 0;
    for (Pair& p : g_pairs) {
        if (p.failed) continue;
        if (on) {
            if (!p.orig) p.orig = Get(p.lp2.c_str(), 0x80);  // cache only: it is resident
            if (!p.ours) {
                // LP2 treats a resource file it can't open as fatal: check the file first
                if (!FileThere(p.snow.c_str())) { Log("lp1 snow mounds: %s.tex missing (run work\\lp1-port\\snow_mound.py)", p.snow.c_str()); p.failed = true; continue; }
                p.ours = Get(p.snow.c_str(), 1);
            }
            void* mine = p.ours ? DrawTex(p.ours) : nullptr;
            if (!p.orig || !mine) { Log("lp1 snow mounds: %s: %s", p.lp2.c_str(), p.orig ? "our texture failed to load" : "not resident"); p.failed = true; continue; }
            if (!p.saved) p.saved = DrawTex(p.orig);
            if (SetDrawTex(p.orig, mine)) n++;
        } else if (p.orig && p.saved) {
            if (SetDrawTex(p.orig, p.saved)) n++;
        }
    }
    Log("lp1 snow mounds: %s (%d of %zu colour maps)", on ? "snow colour on" : "LP2 dirt colour back", n, g_pairs.size());
}

// ---- light group of the live mounds (sPlanetUnit move lines, walked as dev\shotcam.cpp / dev\dig.cpp do)
const char* UnitClass(BYTE* obj) {
    Lp2LockSnap lp2snap183;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
        BYTE* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap183, "lp1_snowmound.cpp:183")) { return "?"; }
}
BYTE* LineFirst(int line) {
    __try {
        BYTE* su = *(BYTE**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        return su ? *(BYTE**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
BYTE* NextUnit(BYTE* u) {
    __try { return *(BYTE**)(u + 0xC); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool Relight(BYTE* u) {
    __try {
        uint32_t* g = (uint32_t*)(u + kLightGroup);
        if ((*g & kMoundGroup) && !(*g & kSunGroup)) { *g = (*g & ~kMoundGroup) | kSunGroup; return true; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}
void RelightMounds() {
    for (int line = 0; line < 64; line++) {
        int n = 0;
        for (BYTE* u = LineFirst(line); u && n < 4096; u = NextUnit(u), n++) {
            const char* c = UnitClass(u);
            if (!strcmp(c, "uOm8100") && Relight(u)) {  // 8103 / 8104 are LP2's rubble / scrap piles: left alone
                if (g_relit++ < 20) Log("lp1 snow mounds: %s %p moved to light group 0x%X", c, u, kSunGroup);
            }
        }
    }
}

}  // namespace

void Lp1SnowMoundFrame() {
    if (g_enabled < 0) {
        g_enabled = GetPrivateProfileIntW(L"LP1Test", L"SnowMounds", 1, (g_gameDir + L"\\LPC.ini").c_str());
        Log("lp1 snow mounds: [LP1Test] SnowMounds=%d", g_enabled);
    }
    if (!g_enabled || (++g_tick & 7)) return;
    if (!g_loaded) LoadPairs();
    const char* area = CurrentArea();
    bool want = Lp1TablesLoaded() && area && !_stricmp(area, "aArea_1_08");
    if (want != g_swapped) {
        Swap(want);
        Masks(want);
        g_swapped = want;
    }
    if (want) RelightMounds();  // mounds appear with their items (area load, later spawn groups): walk every 8 frames
}
