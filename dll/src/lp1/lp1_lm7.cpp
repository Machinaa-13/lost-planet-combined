// Look7 2026-12-22: LP1 lightmaps as BC7 on LP1 stages (parity s104-VI04: purple / green blotches on the snow, tinted
// dark halls).
//
// Why: LP1's lightmaps are BC3 with near-white colour and a smooth 8-bit intensity in alpha; ours are the product baked
// into BC1, whose 5:6:5 endpoints are 4 levels off per channel. On a dim texel (20 of 255) that is a visible green or
// purple tint (tint sd 0.016 in LP1's praking1_LM, 0.177 in our bake) and ~6 % darker. LP2's format table has no better
// 4x4 block format, but its format word 27 (a BC3 slot: 16-byte blocks, no shader decode tag in 0x004628D0, not a gamma
// format in 0x00462B60) is used by none of LP2's ~64,000 textures. So: word 27's DXGI entry (table 0x016DE488, read by
// nDraw::Texture's init 0x004628D0) becomes BC7_UNORM, stage_mod writes a BC7 twin <name>_7.tex of every baked lightmap,
// and lpc\lm7\*.txt (rTexture lines) sends the stage's lightmap requests to the twins.
//
// [LP1Look] SmoothLightmaps=1 (default; 0 = the BC1 bakes). Door: lm7.on (live, from the next stage load on), lm7.hits,
// lm7.lines, lm7.failed (light maps a table or a file was missing for). A GPU without BC7 (below feature level 11) keeps BC1.
#include "../lpc.h"
#include <cctype>
#include <d3d11.h>
#include <string>
#include <unordered_map>

namespace {
constexpr uintptr_t kDxgiTable = 0x016DE488;
constexpr int kFmtWord = 27;
std::unordered_map<std::string, std::string> g_twin;   // lower-case path -> twin; fixed after install
volatile LONG g_on, g_hits, g_failed;
bool g_patched;

std::string Low(const char* s) {
    std::string r(s);
    for (auto& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}

void LoadTables() {
    std::wstring dir = g_gameDir + L"\\nativePC\\lpc\\lm7\\";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*.txt").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        FILE* f = _wfopen((dir + fd.cFileName).c_str(), L"rb");
        if (!f) continue;
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            char from[512], to[512];
            if (sscanf_s(line, "rTexture\t%511[^\t\r\n]\t%511[^\t\r\n]", from, (unsigned)sizeof from, to, (unsigned)sizeof to) == 2)
                g_twin[Low(from)] = to;
        }
        fclose(f);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
bool HasFile(const char* path) {
    return GetFileAttributesW((g_gameDir + L"\\nativePC\\" + std::wstring(path, path + strlen(path)) + L".tex").c_str()) !=
           INVALID_FILE_ATTRIBUTES;
}

void Warn(const char* what, const char* path) {
    if (InterlockedIncrement(&g_failed) <= 5) Log((std::string("WARNING: ") + what).c_str(), path);
}
}  // namespace

// main.cpp, before the first resource request
void Lp1Lm7Install() {
    if (!GetPrivateProfileIntW(L"LP1Look", L"SmoothLightmaps", 1, (g_gameDir + L"\\LPC.ini").c_str())) {
        Log("lm7: off ([LP1Look] SmoothLightmaps=0): BC1 lightmaps");
        return;
    }
    LoadTables();
    if (g_twin.empty()) { Log("lm7: no lpc\\lm7 tables: BC1 lightmaps"); return; }
    DWORD* e = (DWORD*)(kDxgiTable + 4 * kFmtWord);
    DWORD old;
    if (*e != DXGI_FORMAT_BC3_UNORM || !VirtualProtect(e, 4, PAGE_READWRITE, &old)) {
        Log("lm7: WARNING: format word %d is %lu, not BC3: BC1 lightmaps kept", kFmtWord, *e);
        return;
    }
    *e = DXGI_FORMAT_BC7_UNORM;
    VirtualProtect(e, 4, old, &old);
    g_patched = true;
    g_on = 1;
    Log("lm7: %zu lightmaps have a BC7 twin ([LP1Look] SmoothLightmaps=1)", g_twin.size());
}

// window.cpp, when LP2's device exists: no BC7 on this GPU = the BC1 bakes
void Lp1Lm7CheckDevice(IDXGISwapChain* sc) {
    if (!g_on || !sc) return;
    ID3D11Device* dev = nullptr;
    UINT sup = 0;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return;
    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_BC7_UNORM, &sup)) || !(sup & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE)) {
        InterlockedExchange(&g_on, 0);
        Log("lm7: this GPU has no BC7 (feature level 0x%X): BC1 lightmaps", (unsigned)dev->GetFeatureLevel());
    }
    dev->Release();
}

// lp1_redirect.cpp: the twin of a resolved texture path, or nullptr
const char* Lp1Lm7Twin(const char* cls, const char* path) {
    if (!g_on || !cls || !path || strcmp(cls, "rTexture")) return nullptr;
    auto it = g_twin.find(Low(path));
    if (it == g_twin.end()) return nullptr;
    if (!HasFile(it->second.c_str())) {   // Look9: LP2 quits with "Failed open file" on a missing one
        Warn("light map %s: no BC7 file, the BC1 one is used", path);
        return nullptr;
    }
    InterlockedIncrement(&g_hits);
    return it->second.c_str();
}

// lp1_redirect.cpp: a light map under lpc\ that no table lists and that isn't loaded yet. True = its file is there, load it.
// Always said in LPC.log: without it the model isn't drawn at all (Look9 2026-12-23).
bool Lp1LightmapUnlisted(const char* cls, const char* path) {
    if (strcmp(cls, "rTexture") || _strnicmp(path, "lpc\\", 4) || Low(path).find("_lm") == std::string::npos) return false;
    bool there = HasFile(path);
    Warn(there ? "light map not in the redirect table, loaded anyway: %s. The lpc tables and models are from different "
                 "versions (a test copy: gamecopy\\relink.py, then restart)"
               : "light map not loaded, its scenery will be missing: %s", path);
    return there;
}

// door fields lm7.* (fields.cpp)
bool Lp1Lm7DoorGet(const char* name, double* v) {
    std::string n = name;
    if (n == "on") *v = g_on;
    else if (n == "hits") *v = g_hits;
    else if (n == "lines") *v = (double)g_twin.size();
    else if (n == "failed") *v = g_failed;
    else return false;
    return true;
}
bool Lp1Lm7DoorSet(double v) {
    if (!g_patched) return false;
    InterlockedExchange(&g_on, v != 0);
    return true;
}
