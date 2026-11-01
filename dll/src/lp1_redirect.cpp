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
// Reference counting (job 06 D.1c, checked in 0x0049FE10 / 0x004A0230 / 0x0049E4A0): every successful
// getResource returns the caller exactly one reference (+0x44): a cache hit increments it (any flags, 0x80 or not),
// a fresh load creates the resource with 1 (cResource ctor 0x0049CEF0) and registers it, or, if another thread
// registered the same key meanwhile, increments that one and deletes its own copy. 0x80 only means "don't load on
// a miss". So forcing (flags & ~0x80) | 0x01 on a redirect leaves no extra reference: the caller's later
// releaseResource (0x0049E4A0, -1, unregister + delete at 0) balances it. The redirected resource is cached under
// the LP1 path, so a later non-redirected request for the LP2 path gets LP2's own resource. No change needed.
//
#include "lpc.h"
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>
#include <functional>

namespace {

using GetResource_t = void*(__fastcall*)(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
GetResource_t oGetResource;

struct Target {
    std::string to;
    std::vector<std::string> scenes;  // lower-case; empty = default scope (RedirectScene)
    bool all = false;                 // '*' given explicitly: every scene, ignoring RedirectScene
};
std::unordered_map<std::string, std::vector<Target>> g_map;  // "rtexture|scr\area1\a101\a101_bm-12" -> targets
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

bool LoadTable(const std::wstring& file) {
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
        g_map[Lower(col[0]) + "|" + Lower(col[1])].push_back(t);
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

void* __fastcall hkGetResource(void* self, void* edx, BYTE* dti, const char* path, uint32_t flags) {
    if (path && g_logRequests > 0 && (g_logFilter.empty() || Lower(path).find(g_logFilter) != std::string::npos)) {
        const char* cls = DtiName(dti);
        EnterCriticalSection(&g_lock);
        bool log = g_logRequests-- > 0;
        LeaveCriticalSection(&g_lock);
        if (log) Log("lp1 request: %s %s (flags 0x%X, scene %s)", cls ? cls : "?", path, flags, CurrentScene());
    }
    if (path && (!g_pool.empty() || !g_map.empty())) {
        const char* cls = DtiName(dti);
        if (cls) {
            std::string scene = SceneNow();
            if (!g_pool.empty() && (g_defaultScenes.empty() || InList(g_defaultScenes, scene))) {
                if (const char* to = PatternTarget(cls, path)) {
                    void* r = oGetResource(self, edx, dti, to, LoadFlags(flags));
                    LogHit("lp1: %s %s -> %s %s (pattern)", cls, path, to, r ? "ok" : "FAILED (null)");
                    if (r) return r;
                    return oGetResource(self, edx, dti, path, flags);  // fall back to the game's own texture
                }
            }
            auto it = g_map.empty() ? g_map.end() : g_map.find(Lower(cls) + "|" + Lower(path));
            if (it != g_map.end()) {
                for (const Target& t : it->second) {
                    if (!InScope(t, scene)) continue;
                    void* r = oGetResource(self, edx, dti, t.to.c_str(), LoadFlags(flags));
                    LogHit("lp1: %s %s -> %s %s", cls, path, t.to.c_str(), r ? "ok" : "FAILED (null)");
                    return r;
                }
                EnterCriticalSection(&g_lock);
                bool log = g_scopeLog-- > 0;
                LeaveCriticalSection(&g_lock);
                if (log) Log("lp1: %s %s not redirected (scene %s out of scope)", cls, path, scene.c_str());
            }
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

bool Lp1TablesLoaded() { return !g_map.empty(); }  // used by lp1_area_script.cpp

void Lp1RedirectInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    wchar_t rel[4096] = {}, prefix[MAX_PATH] = {}, pool[4096] = {}, scope[1024] = {}, filt[MAX_PATH] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Redirect", L"", rel, 4096, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"PatternPrefix", L"", prefix, MAX_PATH, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"PatternPool", L"", pool, 4096, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"RedirectScene", L"", scope, 1024, ini.c_str());
    GetPrivateProfileStringW(L"LP1Test", L"LogFilter", L"", filt, MAX_PATH, ini.c_str());
    g_logRequests = GetPrivateProfileIntW(L"LP1Test", L"LogRequests", 0, ini.c_str());
    g_scopeLog = GetPrivateProfileIntW(L"LP1Test", L"LogScope", 20, ini.c_str());
    if (filt[0]) g_logFilter = Lower(Narrow(filt));
    for (auto& s : SplitList(Narrow(scope), ',')) g_defaultScenes.push_back(Lower(s));
    InitializeCriticalSection(&g_lock);
    for (auto& t : SplitList(Narrow(rel), ';')) {
        std::wstring wt(t.begin(), t.end());
        std::wstring file = g_gameDir + L"\\nativePC\\" + wt;
        size_t before = g_lines;
        if (LoadTable(file)) Log("lp1: %zu resource redirects from %s", g_lines - before, t.c_str());
        else Log("lp1: redirect table not found: %ls", file.c_str());
    }
    if (!g_map.empty())
        Log("lp1: default scene scope: %s", g_defaultScenes.empty() ? "every scene" : Narrow(scope).c_str());
    if (prefix[0] && pool[0]) {
        g_prefix = Lower(Narrow(prefix));
        for (auto& p : SplitList(Narrow(pool), ';')) g_pool.push_back(p);
        Log("lp1: pattern redirect %s*_BM-* -> %zu LP1 textures", g_prefix.c_str(), g_pool.size());
    }
    if (g_map.empty() && g_pool.empty() && g_logRequests <= 0) return;
    HookCode((void*)0x0049FE10, (void*)hkGetResource, (void**)&oGetResource, "sResource::getResource 0x0049FE10");
}
