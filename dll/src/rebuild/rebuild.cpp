// Rebuild framework implementation: registry, LPC.ini switches, shadow verification, situations, results file.
#include "rebuild.h"
#include "../dev/cheats.h"
#include "../dev/shotcam.h"  // chapter-shot helpers (Lens, 2026-11-02)
#include "../dev/freecam.h"  // free camera / photo-mode core (Lens, 2026-11-02)
#include "../door/door.h"  // DoorEnabled (Keel, job 08)
#include "MinHook.h"
#include "../liveunit.h"
#include <cstdio>
#include <map>
#include <string>

void FirstPersonBefore(void* ctrlCamera);  // Visor 2026-11-05: feel\firstperson.cpp (first-person camera)
void FirstPersonAfter(void* ctrlCamera);   // Visor 2026-11-05
void Lp1CameraBefore(void* ctrlCamera);   // Optic 2026-11-08: feel\lp1camera.cpp (LP1 camera style)
void Lp1CameraAfter(void* ctrlCamera);    // Optic 2026-11-08
bool FirstPersonNeedsCameraHook();         // Visor 2026-11-05: [Feel] FirstPerson on or its key bound

namespace rb {

static std::vector<Info*>& Registry() {
    static std::vector<Info*> r;  // function-local: registrations run during static init of other files
    return r;
}

Info* Register(const Info& info) {
    Info* p = new Info(info);
    Registry().push_back(p);
    return p;
}

// ---------------------------------------------------------------- situations
// LiveUnit 2026-11-30: a LiveUnit. Camera() used to hand out the last camera after a stage change had freed it (until
// the new area's first camera update); now null once its area instance ended or its vtable changed. Not getQuick():
// the camera's own state bits (+4 & 7) are not "1 or 2" in every phase (the player read went null in s104 after a
// same-stage start).
static LiveUnit g_camera;  // uCtrlCamera seen by the camera update this frame
static uint8_t* LiveCamera() { uint8_t* c = g_camera.raw(); return c && g_camera.is(c) ? c : nullptr; }

static volatile DWORD g_cameraTick;  // GetTickCount of the last camera update (dev door: is g_camera still live?)
static volatile LONG g_gameFrame, g_cameraFrame;
void NoteFrame() { InterlockedIncrement(&g_gameFrame); }
void NoteCamera(void* cam) { g_camera.set(cam); g_cameraTick = GetTickCount(); g_cameraFrame = g_gameFrame; }
void* Camera() { return LiveCamera(); }
// Turbo3 2026-12-23: old = more than 0.5 s AND more than 2 game frames without a camera update. By the clock alone one long
// frame (PC at 100 %: 0.6 .. 1.2 s) said "not in gameplay" for a frame: the mission code, the HUD and the door lost the
// player (s104 "--near needs your character", "spawn uAk09: not in gameplay")
void* CameraIfFresh() {
    void* c = LiveCamera();
    if (!c) return nullptr;
    DWORD age = GetTickCount() - g_cameraTick;
    return age < 500 || (age < 10000 && g_gameFrame - g_cameraFrame <= 2) ? c : nullptr;
}

// raw camera state for working out situations (logged by the camera sampler)
void LogCameraState() {
    auto cam = LiveCamera();
    if (!cam) return;
    __try {
        auto model = *(uint8_t**)(cam + 0x200);
        Log("ctrl camera: mode %u view %u side %u zoomLevel %u sniper %u zoomNow %.3f fovNow %.3f modelCat %02X modelId %08X",
            *(uint32_t*)(cam + 0x234), *(uint32_t*)(cam + 0xA60 + 0x08), *(uint32_t*)(cam + 0xA60 + 0x14),
            *(cam + 0xDA4 + 0x08), *(cam + 0xDA4 + 0x24), *(float*)(cam + 0xDA4 + 0x18), *(float*)(cam + 0xDA4 + 0x14),
            model ? *(uint32_t*)(model + 0x1C) >> 24 : 0xFF, model ? *(uint32_t*)(model + 0x1C) : 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

const char* Situation() {
    static char buf[32];
    auto cam = LiveCamera();
    if (!cam) return "menu";
    __try {
        auto model = *(uint8_t**)(cam + 0x200);                          // uCtrlCamera::mpModel
        bool vs = model && (*(uint32_t*)(model + 0x1C) >> 24) == 0x02;   // unit type id category 02 = Vital Suit
        uint8_t zoom = *(cam + 0xDA4 + 0x08);                             // mZoomCtrl.mZoomLevel
        bool sniper = *(cam + 0xDA4 + 0x24) != 0;                         // mZoomCtrl.mIsSniperMode
        uint32_t mode = *(uint32_t*)(cam + 0x234);                        // uCtrlCamera::mMode
        _snprintf_s(buf, _TRUNCATE, "%s-m%u", vs ? "vs" : (zoom || sniper) ? "aim" : "foot", mode);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "unknown";
    }
    return buf;
}

// camera update (0x008EA630, __thiscall, this = uCtrlCamera): note the camera, run the dev tools (fly/speed),
// then run the game's code
// Lens 2026-11-02: the update ends in RET 4 (one stack argument, checked in the exe: three `ret 4` exits); the old
// (self, edx) signature only worked because the compiler made oUpdate a tail jump. Any code after the call needs it.
using Update_t = void(__fastcall*)(void*, void*, void*);
static Update_t oUpdate;
static void __fastcall hkUpdate(void* self, void* edx, void* arg) {
    NoteCamera(self);
    DevFrame(self);
    PartyFrame(self);
    SwapMoveFrame(self);
    SprintFrame(self);    // Stride 2026-11-02: sprint (feel\sprint.cpp)
    CheatsFrame(self);
    FreeCamBefore(self);  // Lens 2026-11-02: puts the game's FOV back before its code reads it
    Lp1CameraBefore(self);  // Optic 2026-11-08: the game's FOV back (LP1 camera style)
    FirstPersonBefore(self);  // Visor 2026-11-05: the game's own camera back before its code runs
    oUpdate(self, edx, arg);
    GrappleCameraFrame(self);  // Stride2 2026-11-03: the game's own aim direction, before the free camera (feel\grapple.cpp)
    FirstPersonAfter(self);  // Visor 2026-11-05: first-person pose over the game's result (the free camera still wins)
    Lp1CameraAfter(self);  // Optic 2026-11-08: LP1's FOV over the result (LP1 camera style)
    FreeCamAfter(self);   // Lens 2026-11-02: free camera pose written over the game's result
    ShotCamFrame(self);   // Lens 2026-11-02: door shot.hideParty
}

// Crumble6 2026-11-29: LP2's camera shake 0x008F3BD0 (fastcall on uCtrlCamera, plain RET; called at the end of
// uCtrlCamera::vfunc_06 0x008F82E0, after the update above): the free camera's pose goes back over the shaken one
// (the shake is scaled by the camera's distance from your character: +-4 m at 160 m, s111-VI21).
using Quake_t = void(__fastcall*)(void*);
static Quake_t oQuake;
static void __fastcall hkQuake(void* self) {
    oQuake(self);
    FreeCamQuakeAfter(self);
}

// ---------------------------------------------------------------- results
struct Stat { unsigned samples = 0, mismatches = 0; std::string first; };
static CRITICAL_SECTION g_lock;
static std::map<std::pair<std::string, std::string>, Stat> g_stats;  // (function, situation)
static unsigned g_mismatchLogs;

static void WriteResults() {
    std::wstring path = g_gameDir + L"\\rebuild-verify.csv";
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"w") || !f) return;
    fprintf(f, "function,address,situation,samples,mismatches,first_mismatch\n");
    EnterCriticalSection(&g_lock);
    for (auto& [k, s] : g_stats) {
        DWORD addr = 0;
        for (auto* i : Registry()) if (k.first == i->name) addr = i->address;
        fprintf(f, "%s,0x%08lx,%s,%u,%u,\"%s\"\n", k.first.c_str(), addr, k.second.c_str(), s.samples, s.mismatches, s.first.c_str());
    }
    LeaveCriticalSection(&g_lock);
    fclose(f);
}

static HANDLE g_stop;      // set by Shutdown (lpc_game.dll unload): the results thread writes once more and ends
static HANDLE g_results;
static DWORD WINAPI ResultsThread(void*) {
    while (WaitForSingleObject(g_stop, 15000) == WAIT_TIMEOUT) WriteResults();
    WriteResults();
    return 0;
}

// ---------------------------------------------------------------- shadow verification
Shadow::Shadow(Info* info, void* self, const std::vector<void*>& argPtrs) : m_info(info), m_self(self) {
    auto add = [&](void* live, int size, int kind, int which) {
        if (!live || size <= 0) return;
        m_regions.push_back(Region{(uint8_t*)live, size, kind, which});
        m_before.emplace_back((uint8_t*)live, (uint8_t*)live + size);
    };
    if (info->thisSize && self) add(self, info->thisSize, 0, 0);
    for (auto& pa : info->args)
        if (pa.index < (int)argPtrs.size()) add(argPtrs[pa.index], pa.size, 1, pa.index);
    for (auto& in : info->inner)
        if (self) add(*(void**)((uint8_t*)self + in.thisOffset), in.size, 2, in.thisOffset);
}

void Shadow::After() {
    for (size_t i = 0; i < m_regions.size(); i++) {
        auto& r = m_regions[i];
        m_after.emplace_back(r.live, r.live + r.size);
        m_scratch.push_back(m_before[i]);
    }
    // inside the scratch copy of *this, point stored pointers at their scratch copies
    for (size_t i = 0; i < m_regions.size(); i++) {
        if (m_regions[i].kind != 2 || m_regions.empty() || m_regions[0].kind != 0) continue;
        *(void**)(m_scratch[0].data() + m_regions[i].which) = m_scratch[i].data();
    }
}

void* Shadow::ScratchArg(int index, void* live) {
    for (size_t i = 0; i < m_regions.size(); i++)
        if (m_regions[i].kind == 1 && m_regions[i].which == index) return m_scratch[i].data();
    return live;
}

bool Shadow::Translate(uint32_t v, uint32_t* live) {
    for (size_t i = 0; i < m_regions.size(); i++) {
        auto base = (uint32_t)(uintptr_t)m_scratch[i].data();
        if (v >= base && v < base + (uint32_t)m_regions[i].size) {
            *live = (uint32_t)(uintptr_t)m_regions[i].live + (v - base);
            return true;
        }
    }
    return false;
}

static bool SameFloatBits(uint32_t a, uint32_t b) {
    float fa, fb;
    memcpy(&fa, &a, 4);
    memcpy(&fb, &b, 4);
    if (!std::isfinite(fa) || !std::isfinite(fb)) return false;
    float scale = std::fabs(fa) > 1.f ? std::fabs(fa) : 1.f;
    return std::fabs(fa - fb) <= 1e-4f * scale;
}

void Shadow::Finish(bool retEqual, const char* retDesc) {
    std::string first = retEqual ? "" : retDesc;
    bool same = retEqual;
    static const char* kinds[] = {"this", "arg", "inner"};
    for (size_t i = 0; i < m_regions.size() && same; i++) {
        auto& game = m_after[i];
        auto& ours = m_scratch[i];
        int n = m_regions[i].size;
        for (int off = 0; off + 4 <= n; off += 4) {
            uint32_t g, o;
            memcpy(&g, game.data() + off, 4);
            memcpy(&o, ours.data() + off, 4);
            if (g == o) continue;
            uint32_t live;
            if (Translate(o, &live) && live == g) continue;      // pointer into a region we copied
            if (m_regions[i].kind == 2 && off == 0) {}           // (no special case)
            if (SameFloatBits(g, o)) continue;
            char d[160];
            _snprintf_s(d, _TRUNCATE, "%s%s+0x%x: game %08X ours %08X", kinds[m_regions[i].kind],
                        m_regions[i].kind == 1 ? std::to_string(m_regions[i].which).c_str() : "", off, g, o);
            first = d;
            same = false;
            break;
        }
        for (int off = n & ~3; off < n && same; off++)
            if (game[off] != ours[off]) { same = false; first = "trailing byte differs"; }
    }
    std::string sit = Situation();
    EnterCriticalSection(&g_lock);
    Stat& s = g_stats[{m_info->name, sit}];
    s.samples++;
    if (!same) {
        s.mismatches++;
        if (s.first.empty()) s.first = first;
    }
    bool logIt = !same && g_mismatchLogs < 200;
    if (logIt) g_mismatchLogs++;
    LeaveCriticalSection(&g_lock);
    if (logIt) Log("rebuild MISMATCH %s [%s]: %s", m_info->name, sit.c_str(), first.c_str());
}

// ---------------------------------------------------------------- install
void InstallAll() {
    InitializeCriticalSection(&g_lock);
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    bool verify = GetPrivateProfileIntW(L"Rebuild", L"Verify", 0, ini.c_str()) != 0;
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (verify || DevEnabled() || DoorEnabled() || FirstPersonNeedsCameraHook())  // the dev door reads the camera / player through it; Visor 2026-11-05: first person
        HookCode((void*)0x008EA630, (void*)hkUpdate, (void**)&oUpdate, "camera update 0x008EA630 (situations, dev tools)");
    if (DevEnabled() || DoorEnabled())   // Crumble6 2026-11-29: the free camera stays still through a camera shake
        HookCode((void*)0x008F3BD0, (void*)hkQuake, (void**)&oQuake, "camera shake 0x008F3BD0 (free camera holds its pose, Crumble6)");
    int used = 0;
    for (Info* i : Registry()) {
        wchar_t group[64], name[96];
        MultiByteToWideChar(CP_UTF8, 0, i->group, -1, group, 64);
        MultiByteToWideChar(CP_UTF8, 0, i->name, -1, name, 96);
        int g = GetPrivateProfileIntW(L"Rebuild", group, 0, ini.c_str());
        i->use = GetPrivateProfileIntW(L"Rebuild", name, g, ini.c_str()) != 0;  // per-function key overrides the group
        i->verify = verify;
        if (!i->use && !i->verify) continue;  // not hooked at all: zero cost, the original runs untouched
        if (HookCode((void*)i->address, i->hook, &i->original, i->name)) used++;
    }
    Log("rebuild: %u functions registered, %d hooked (%s)", (unsigned)Registry().size(), used,
        verify ? "verify mode: originals run, ours shadow-checked" : "use mode where enabled");
    if (verify) g_results = CreateThread(nullptr, 0, ResultsThread, nullptr, 0, nullptr);
}

// ---------------------------------------------------------------- dev door: live switches (game thread, safe point)
std::vector<SwitchInfo> Switches() {
    std::vector<SwitchInfo> v;
    for (Info* i : Registry()) v.push_back(SwitchInfo{i->name, i->address, i->group, i->use, i->verify, i->original != nullptr});
    return v;
}

bool Switch(const char* nameOrGroup, bool use, std::string* before, std::string* why) {
    int n = 0;
    before->clear();
    for (Info* i : Registry()) {
        if (_stricmp(i->name, nameOrGroup) && _stricmp(i->group, nameOrGroup)) continue;
        if (!before->empty()) *before += ",";
        *before += std::string(i->name) + "=" + (i->use ? "1" : "0");
        if (use && !i->original && !HookCode((void*)i->address, i->hook, &i->original, i->name)) {
            *why = std::string("hooking ") + i->name + " failed";
            return false;
        }
        i->use = use;  // hooked but off: the hook runs the original (zero behaviour change)
        n++;
    }
    if (!n) { *why = std::string("no rebuilt function or group named ") + nameOrGroup + " (door rebuild list)"; return false; }
    Log("rebuild: %s -> %s (%d functions, dev door)", nameOrGroup, use ? "ours" : "game's", n);
    return true;
}

void Shutdown() {
    if (g_stop) SetEvent(g_stop);
    if (g_results) { WaitForSingleObject(g_results, 5000); CloseHandle(g_results); g_results = nullptr; }
}

}  // namespace rb
