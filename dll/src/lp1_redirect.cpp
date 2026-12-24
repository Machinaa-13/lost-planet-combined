// LP1 resource redirects with scene scoping (job 06 D.1b, Permafrost; integrated 2026-10-31). What's new in job 06:
//   1. Scene scoping. A table line can name the scene(s) it applies to in an optional 4th column:
//          class <TAB> LP2 path <TAB> new path [<TAB> scene[,scene...]]
//      `*` or an empty column = every scene. Lines without the column use the default scope from
//      LPC.ini [LP1Test] RedirectScene=aArea_1_08[,aArea_...] (empty/missing = every scene, i.e. today's behaviour).
//      The scope check uses CurrentArea() (intro.cpp: the scene passed to the scene switch 0x0083C6D0, except that an
//      aEvent cutscene keeps the area it plays in, because 1-08 loads its schedulers after switching to aEvent). It changes
//      when the switch is requested, i.e. before the new area loads its script list, schedulers and models, so a
//      table scoped to aArea_1_08 also covers 1-08's own loading and its cutscenes, and stops applying in
//      aCampaignResult and in the next area (1-14).
//   2. Same LP2 path, different targets per scene: one key can have several lines (one per scene); the first
//      line whose scope matches wins. This is what the other Mission05 stages need (each borrows its own LP2 area,
//      and 1-08 / 1-14 share map a601).
//   3. Several tables: Redirect=lpc\a.txt;lpc\b.txt (loaded in order; with per-line scenes they don't clash).
//   4. The texture pattern pool (PatternPrefix/PatternPool) follows RedirectScene too.
//   5. LogScope=N: log the first N redirects skipped because the scene didn't match (default 20).
// Unchanged: the getResource hook, LoadFlags(), LogRequests / LogFilter.
//
// Runtime table switch (2026-11-01, Warp, src\dev\warp.cpp): Lp1SetTable("lpc\\a.txt;...") swaps the loaded tables
// while the game runs (the map is swapped under an SRW lock; the hook copies its target before calling the game), so a
// stage can be changed without a restart. The getResource hook is now always installed (it returns at once when no
// table / pattern pool / request log is active). The new table applies to every request from then on; Warp then
// reloads aArea_1_08 so the area asks for all its resources again (notes\warp.md: why nothing stale survives).
// [LP1Test] ExtraRedirect=<tables, ';'-separated> (2026-11-01): appended after every LP1 table set that loads (at
// start and on every Lp1SetTable), never on its own (no stage table = plain LP2 = no extras). Stage lines come first,
// so on a shared key the stage table wins. First user: lpc\redirect_lp1_objmasks.txt (Thermal, LP1 object masks).
// [Redirect] Always=<tables, ';'-separated> (2026-11-02): loaded once at start and applied in every area, LP1 stage
// or not, after the stage tables (stage lines win on a shared key). Not switched by Warp, and doesn't count as "an
// LP1 stage is loaded" (Lp1TablesLoaded). First user: lpc\redirect_motion.txt (upper-body swap motions, swapmove.cpp).
//
// Reference counting (job 06 D.1c, checked in 0x0049FE10 / 0x004A0230 / 0x0049E4A0): every successful
// getResource returns the caller exactly one reference (+0x44): a cache hit increments it (any flags, 0x80 or not),
// a fresh load creates the resource with 1 (cResource ctor 0x0049CEF0) and registers it, or, if another thread
// registered the same key meanwhile, increments that one and deletes its own copy. 0x80 only means "don't load on
// a miss". So forcing (flags & ~0x80) | 0x01 on a redirect leaves no extra reference: the caller's later
// releaseResource (0x0049E4A0, -1, unregister + delete at 0) balances it. The redirected resource is cached under
// the LP1 path, so a later non-redirected request for the LP2 path gets LP2's own resource. No change needed.
//
#include "lpc.h"
#include "dev/debugkit.h"  // DebugKit 2026-11-29: getResource timing for the spike watch
#include "shell/fileuse.h"  // Hearth (job 08 B): file-use log for the shell
#include "lp1/mission.h"    // Forge 2026-11-02: Lp1MissionPrefix (LP1 mission mode)
#include "dev/construct_profile.h"   // Forge9m 2026-12-22: CProfileRedirect
#include <algorithm>  // Forge8: stable_partition
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
#include <functional>

std::string Lp1CharsTables();      // lead 2026-11-02: src\lp1\lp1_chars.cpp (LP1 character tables, CHARACTERS rule)
std::string Lp1AkridTables();      // Kin2 2026-11-07: src\lp1\lp1_akrid.cpp (LP1 Akrid models: lpc\akrid\)
std::string Lp1BossTables();       // Hive2 2026-11-24: src\lp1\lp1_boss.cpp (LP1 rock-rain textures: lpc\boss\)
std::string Lp1Wp03Tables();       // Wp03 2026-12-02: src\lp1\lp1_wp03.cpp (LP1 energy gun textures: lpc\wp03\)
const char* Lp1Lm7Twin(const char* cls, const char* path);   // Look7 2026-12-22: src\lp1\lp1_lm7.cpp (BC7 lightmaps)
bool Lp1LightmapUnlisted(const char* cls, const char* path);   // Look9 2026-12-23: same file
std::string Lp1BossStageTable(const std::string& tables);   // Hive2 2026-11-24: src\lp1\lp1_boss.cpp

namespace {

using GetResource_t = void*(__fastcall*)(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
GetResource_t oGetResource;

struct Target {
    std::string to;
    std::vector<std::string> scenes;  // lower-case; empty = default scope (RedirectScene)
    bool all = false;                 // '*' given explicitly: every scene, ignoring RedirectScene
};
using Map = std::unordered_map<std::string, std::vector<Target>>;
Map g_map;  // "rtexture|scr\area1\a101\a101_bm-12" -> targets
SRWLOCK g_mapLock = SRWLOCK_INIT;   // Warp: g_map is swapped at runtime (Lp1SetTable); readers take it shared
volatile LONG g_mapSize;            // keys in g_map (read without the lock)
std::string g_tableNames;           // the Redirect value the map came from (under g_mapLock), without the extras
std::string g_extraTables;          // [LP1Test] ExtraRedirect, appended to every non-empty table set
Map g_always;                       // [Redirect] Always: every area, fixed after install (read without a lock)
std::vector<std::string> g_defaultScenes;                     // RedirectScene, lower-case; empty = every scene
CRITICAL_SECTION g_lock;
int g_hits, g_scopeLog;
size_t g_lines;

std::string Lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    for (auto& c : s) if (c == '/') c = '\\';
    return s;
}

std::vector<std::string> SplitList(const std::string& s, char sep) {
    std::vector<std::string> out;
    for (size_t a = 0, b; a <= s.size(); a = b + 1) {
        b = s.find(sep, a);
        if (b == std::string::npos) b = s.size();
        std::string t = s.substr(a, b - a);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(0, 1);
        if (!t.empty()) out.push_back(t);
    }
    return out;
}

const char* DtiName(BYTE* dti) {
    __try { return dti ? *(const char**)(dti + 4) : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool LoadTable(const std::wstring& file, Map& map) {
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return false;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
        if (s.empty() || s[0] == '#') continue;
        auto col = SplitList(s, '\t');
        if (col.size() < 3) continue;
        Target t;
        t.to = col[2];
        if (col.size() >= 4) {
            if (col[3] == "*") t.all = true;
            else for (auto& sc : SplitList(col[3], ',')) t.scenes.push_back(Lower(sc));
        }
        map[Lower(col[0]) + "|" + Lower(col[1])].push_back(t);
        g_lines++;
    }
    fclose(f);
    return true;
}

bool InList(const std::vector<std::string>& list, const std::string& scene) {
    for (auto& s : list) if (s == scene) return true;
    return false;
}

// Does this target apply in the current scene?
bool InScope(const Target& t, const std::string& scene) {
    if (t.all) return true;
    if (!t.scenes.empty()) return InList(t.scenes, scene);
    return g_defaultScenes.empty() || InList(g_defaultScenes, scene);
}

std::string SceneNow() {
    const char* s = CurrentArea();  // a fixed char buffer in intro.cpp; copy before use. aEvent counts as its area
    return Lower(s ? std::string(s) : std::string());
}

// getResource flags (0x0049FE10): bit 0x80 = only look in what is already loaded (archives); if the resource is not
// cached it returns null without touching the disk. 0x01 = load from file now, 0x02 = load in the background.
// Models request their textures with 0x80 (they expect them from an archive), so a redirect to one of our loose
// files must clear 0x80 and set 0x01. (No reference leak: see the note at the top.)
uint32_t LoadFlags(uint32_t flags) { return (flags & ~0x80u) | 0x01u; }

// [LP1Test] LogRequests=N: log the first N resource requests (class + path), to see what goes through here.
int g_logRequests;
std::string g_logFilter;  // [LP1Test] LogFilter: only log paths containing this (case-insensitive)
// [LP1Test] PatternPrefix / PatternPool: every rTexture under the prefix whose name contains "_BM-" (colour map)
// is swapped for one of the pool textures (picked by a hash of the path, so the same surface keeps its texture).
std::string g_prefix;
std::vector<std::string> g_pool;

const char* PatternTarget(const char* cls, const char* path) {
    if (g_pool.empty() || _stricmp(cls, "rTexture")) return nullptr;
    std::string p = Lower(path);
    if (p.compare(0, g_prefix.size(), g_prefix) || p.find("_bm-") == std::string::npos) return nullptr;
    size_t h = std::hash<std::string>{}(p);
    return g_pool[h % g_pool.size()].c_str();
}

void LogHit(const char* fmt, const char* cls, const char* path, const char* to, const char* what) {
    EnterCriticalSection(&g_lock);
    bool log = g_hits++ < 200;
    LeaveCriticalSection(&g_lock);
    if (log) Log(fmt, cls, path, to, what);
}

void* __fastcall hkGetResourceBody(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
// DebugKit 2026-11-29: the spike watch times the outermost getResource call of each thread (class, path, flags)
void* __fastcall hkGetResource(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags) {
    if (!DkResourceTiming()) return hkGetResourceBody(self, edx, dti, path, flags);
    static thread_local int depth;
    double t0 = depth++ ? 0.0 : FtNowMs();
    void* r = hkGetResourceBody(self, edx, dti, path, flags);
    if (--depth == 0 && t0 != 0.0) DkNoteResource(DtiName(dti), path, flags, FtNowMs() - t0);
    return r;
}

void* __fastcall hkGetResourceBody(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags) {
    if (path && FileUseOn()) FileUseResource(DtiName(dti), path, false);  // Hearth (job 08 B): file-use log
    if (path) {   // Forge9m 2026-12-22: Construct EMPTY on an LP2 chapter: inert AreaSet / AreaHit layouts (dev\construct_profile.cpp)
        if (const char* to = CProfileRedirect(DtiName(dti), path)) {
            void* r = oGetResource(self, edx, dti, to, LoadFlags(flags));
            if (r) return r;
            Log("lp1: construct profile layout %s FAILED (null): the chapter's own", to);
        }
    }
    if (path && g_logRequests > 0 && (g_logFilter.empty() || Lower(path).find(g_logFilter) != std::string::npos)) {
        const char* cls = DtiName(dti);
        EnterCriticalSection(&g_lock);
        bool log = g_logRequests-- > 0;
        LeaveCriticalSection(&g_lock);
        if (log) Log("lp1 request: %s %s (flags 0x%X, scene %s)", cls ? cls : "?", path, flags, CurrentScene());
    }
    if (path && (!g_pool.empty() || g_mapSize || !g_always.empty())) {
        const char* cls = DtiName(dti);
        if (cls) {
            std::string scene = SceneNow();
            if (!g_pool.empty() && (g_defaultScenes.empty() || InList(g_defaultScenes, scene))) {
                if (const char* to = PatternTarget(cls, path)) {
                    if (FileUseOn()) FileUseResource(cls, to, true);  // Hearth (job 08 B): file-use log
                    void* r = oGetResource(self, edx, dti, to, LoadFlags(flags));
                    LogHit("lp1: %s %s -> %s %s (pattern)", cls, path, to, r ? "ok" : "FAILED (null)");
                    if (r) return r;
                    return oGetResource(self, edx, dti, path, flags);  // fall back to the game's own texture
                }
            }
            // Warp: look up under the shared lock and copy the target, so Lp1SetTable can swap the map meanwhile and
            // the game's getResource (which may call back in here for dependencies) runs without the lock held
            bool found = false, matched = false;
            std::string to;
            if (g_mapSize) {
                AcquireSRWLockShared(&g_mapLock);
                auto it = g_map.find(Lower(cls) + "|" + Lower(path));
                if (it != g_map.end()) {
                    found = true;
                    for (const Target& t : it->second)
                        if (InScope(t, scene)) { to = t.to; matched = true; break; }
                }
                ReleaseSRWLockShared(&g_mapLock);
            }
            if (!matched && !g_always.empty()) {
                auto it = g_always.find(Lower(cls) + "|" + Lower(path));
                if (it != g_always.end())
                    for (const Target& t : it->second)
                        if (InScope(t, scene)) { to = t.to; matched = true; break; }
            }
            if (matched)
                if (const char* twin = Lp1Lm7Twin(cls, to.c_str())) to = twin;   // Look7: the lightmap's BC7 twin
            if (matched) {
                if (FileUseOn()) FileUseResource(cls, to.c_str(), true);  // Hearth (job 08 B): file-use log
                void* r = oGetResource(self, edx, dti, to.c_str(), LoadFlags(flags));
                LogHit("lp1: %s %s -> %s %s", cls, path, to.c_str(), r ? "ok" : "FAILED (null)");
                return r;
            }
            if (found) {
                EnterCriticalSection(&g_lock);
                bool log = g_scopeLog-- > 0;
                LeaveCriticalSection(&g_lock);
                if (log) Log("lp1: %s %s not redirected (scene %s out of scope)", cls, path, scene.c_str());
            }
            // Look9 2026-12-23: a model asks for its light map from the cache only; without a table line nothing loads it
            // and its whole model is missing (models and tables from different versions). Load it anyway, and say so.
            void* r = oGetResource(self, edx, dti, path, flags);
            return r || !Lp1LightmapUnlisted(cls, path) ? r : oGetResource(self, edx, dti, path, LoadFlags(flags));
        }
    }
    return oGetResource(self, edx, dti, path, flags);
}

std::string Narrow(const wchar_t* w) {
    char buf[4096];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof(buf), nullptr, nullptr);
    return buf;
}

}  // namespace

bool Lp1TablesLoaded() { return g_mapSize != 0; }  // used by lp1_area_script.cpp, dev\warp.cpp

// Hive2 2026-11-24: a stage's own extra table (src\lp1\lp1_boss.cpp: lpc\boss\redirect_<stage>.txt), for a loaded LP1 set.
// Map111 2026-12-02: its lines go FIRST on a shared key (the most specific table wins): s111's nest bake overrides
// lpc\akrid\redirect_lp1_akrid.txt's self-line for lpc\akrid\ak0d_BM-00.
// Hive7 2026-12-22: at launch too. warp.cpp saves the last stage's tables in LPC.ini and doesn't switch when they are
// already loaded, so quitting in s111, starting again and continuing there drew the raw nests and eggs.
// Test: scenarios\relaunch_stage_tables.py.
static void AddStageTable(const std::string& tables, Map& m, const char* when) {
    if (m.empty()) return;
    std::string st = Lp1BossStageTable(tables);
    size_t keys = m.size();
    Map extra;
    if (st.empty() || !LoadTable(g_gameDir + L"\\nativePC\\" + std::wstring(st.begin(), st.end()), extra)) return;
    for (auto& kv : extra) {
        auto& v = m[kv.first];
        v.insert(v.begin(), kv.second.begin(), kv.second.end());
    }
    Log("lp1: stage extra table %s (+%zu keys, %zu lines first)%s", st.c_str(), m.size() - keys, extra.size(), when);
}

// Warp (src\dev\warp.cpp): use these tables instead of the current ones, from the next resource request on.
// `tables` = the [LP1Test] Redirect format ("lpc\\a.txt;lpc\\b.txt", relative to nativePC); "" = no LP1 tables
// (plain LP2). Returns false and keeps the old tables if a named table is missing. RedirectScene is unchanged.
bool Lp1SetTable(const std::string& tables) {
    Map fresh;
    // Forge 2026-11-02: LP1 mission mode ([LP1Test] Mission=1) loads lpc\redirect_mission_<stage>.txt FIRST (its lines
    // win), i.e. an inert AreaSet so src\lp1\mission.cpp wakes the groups. g_tableNames keeps the plain set.
    std::string pre = Lp1MissionPrefix(tables);
    // Forge8 (ForgeCheck 14): Construct's play-test nav table goes first of all: the first line for a path wins, and a
    // mission prefix (s223's grapple nav) named the same nav file, so the rebuilt nav was never used there
    std::vector<std::string> list = SplitList(pre.empty() ? tables : pre + ";" + tables, ';');
    std::stable_partition(list.begin(), list.end(), [](const std::string& t) {
        size_t sl = t.find_last_of("\\/");
        return Lower(sl == std::string::npos ? t : t.substr(sl + 1)).rfind("construct_bake_", 0) == 0;
    });
    for (auto& t : list) {
        std::wstring wt(t.begin(), t.end());
        std::wstring file = g_gameDir + L"\\nativePC\\" + wt;
        if (!LoadTable(file, fresh)) { Log("lp1: Lp1SetTable: table not found: %ls (tables unchanged)", file.c_str()); return false; }
    }
    if (!fresh.empty())  // ExtraRedirect: after the stage's own lines, only with an LP1 stage
        for (auto& t : SplitList(g_extraTables, ';')) {
            std::wstring wt(t.begin(), t.end());
            size_t keys = fresh.size();
            if (LoadTable(g_gameDir + L"\\nativePC\\" + wt, fresh)) Log("lp1: extra table %s (+%zu keys)", t.c_str(), fresh.size() - keys);
            else Log("lp1: extra table not found: %s", t.c_str());
        }
    AddStageTable(tables, fresh, "");
    AcquireSRWLockExclusive(&g_mapLock);
    g_map.swap(fresh);
    g_tableNames = tables;
    InterlockedExchange(&g_mapSize, (LONG)g_map.size());
    ReleaseSRWLockExclusive(&g_mapLock);
    EnterCriticalSection(&g_lock);
    g_hits = 0;  // log the new table's first redirects too
    LeaveCriticalSection(&g_lock);
    Log("lp1: tables switched at runtime to '%s' (%ld keys)", tables.empty() ? "(none)" : tables.c_str(), g_mapSize);
    return true;  // the old map (now in `fresh`) is freed here, outside the lock
}

bool RedirectAlways(const char* cls, const char* path) {  // g_always is fixed after install: no lock
    return g_always.count(Lower(cls) + "|" + Lower(path)) != 0;
}

std::string Lp1CurrentTable() {
    AcquireSRWLockShared(&g_mapLock);
    std::string s = g_tableNames;
    ReleaseSRWLockShared(&g_mapLock);
    return s;
}

void Lp1RedirectInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t rel[4096] = {}, prefix[MAX_PATH] = {}, pool[4096] = {}, scope[1024] = {}, filt[MAX_PATH] = {}, extra[4096] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Redirect", L"", rel, 4096, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"ExtraRedirect", L"", extra, 4096, ini.c_str());
    g_extraTables = Narrow(extra);
    {   // lead 2026-11-02: LP1 characters (src\lp1\lp1_chars.cpp), unless the ini already lists them
        std::string ch = Lp1CharsTables();
        std::string ak = Lp1AkridTables();   // Kin2 2026-11-07: LP1 Akrid models, appended like the characters
        if (!ak.empty()) ch += (ch.empty() ? "" : ";") + ak;
        std::string boss = Lp1BossTables();   // Hive2 2026-11-24: LP1 rock-rain / boss textures (src\lp1\lp1_boss.cpp)
        if (!boss.empty()) ch += (ch.empty() ? "" : ";") + boss;
        std::string wp03 = Lp1Wp03Tables();   // Wp03 2026-12-02: LP1 energy gun textures (src\lp1\lp1_wp03.cpp)
        if (!wp03.empty()) ch += (ch.empty() ? "" : ";") + wp03;
        for (auto& t : SplitList(ch, ';'))
            if (Lower(g_extraTables).find(Lower(t)) == std::string::npos) g_extraTables += (g_extraTables.empty() ? "" : ";") + t;
    }
    GetPrivateProfileStringW(L"LP1Test", L"PatternPrefix", L"", prefix, MAX_PATH, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"PatternPool", L"", pool, 4096, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"RedirectScene", L"", scope, 1024, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"LogFilter", L"", filt, MAX_PATH, ini.c_str());
    g_logRequests = GetPrivateProfileIntW(L"LP1Test", L"LogRequests", 0, ini.c_str());
    g_scopeLog = GetPrivateProfileIntW(L"LP1Test", L"LogScope", 20, ini.c_str());
    if (filt[0]) g_logFilter = Lower(Narrow(filt));
    for (auto& s : SplitList(Narrow(scope), ',')) g_defaultScenes.push_back(Lower(s));
    InitializeCriticalSection(&g_lock);
    std::string pre = Lp1MissionPrefix(Narrow(rel));  // Forge 2026-11-02: mission mode table first (see Lp1SetTable)
    for (auto& t : SplitList(pre.empty() ? Narrow(rel) : pre + ";" + Narrow(rel), ';')) {
        std::wstring wt(t.begin(), t.end());
        std::wstring file = g_gameDir + L"\\nativePC\\" + wt;
        size_t before = g_lines;
        if (LoadTable(file, g_map)) Log("lp1: %zu resource redirects from %s", g_lines - before, t.c_str());
        else Log("lp1: redirect table not found: %ls", file.c_str());
    }
    if (!g_map.empty())  // ExtraRedirect: after the stage's own lines, only with an LP1 stage
        for (auto& t : SplitList(g_extraTables, ';')) {
            std::wstring wt(t.begin(), t.end());
            size_t before = g_lines;
            if (LoadTable(g_gameDir + L"\\nativePC\\" + wt, g_map)) Log("lp1: %zu resource redirects from %s (extra)", g_lines - before, t.c_str());
            else Log("lp1: extra table not found: %s", t.c_str());
        }
    AddStageTable(Narrow(rel), g_map, " at launch");
    wchar_t always[4096] = {};
    GetPrivateProfileStringW(L"Redirect", L"Always", L"", always, 4096, ini.c_str());
    for (auto& t : SplitList(Narrow(always), ';')) {
        std::wstring wt(t.begin(), t.end());
        size_t before = g_lines;
        if (LoadTable(g_gameDir + L"\\nativePC\\" + wt, g_always)) Log("lp1: %zu resource redirects from %s (always)", g_lines - before, t.c_str());
        else Log("lp1: always table not found: %s", t.c_str());
    }
    g_tableNames = Narrow(rel);  // Warp
    InterlockedExchange(&g_mapSize, (LONG)g_map.size());
    if (!g_map.empty()) Log("lp1: tables at launch '%s' (%ld keys)", g_tableNames.c_str(), g_mapSize);
    if (!g_map.empty())
        Log("lp1: default scene scope: %s", g_defaultScenes.empty() ? "every scene" : Narrow(scope).c_str());
    if (prefix[0] && pool[0]) {
        g_prefix = Lower(Narrow(prefix));
        for (auto& p : SplitList(Narrow(pool), ';')) g_pool.push_back(p);
        Log("lp1: pattern redirect %s*_BM-* -> %zu LP1 textures", g_prefix.c_str(), g_pool.size());
    }
    // Warp: always hooked now, so tables can be switched at runtime (Lp1SetTable); with nothing active it only returns
    HookCode((void*)0x0049FE10, (void*)hkGetResource, (void**)&oGetResource, "sResource::getResource 0x0049FE10");
}
