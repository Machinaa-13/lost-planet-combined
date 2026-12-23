// LP1 real-time cut-scenes (puppet demos) played by LP2's own scheduler (Cine, 2026-11-03). Header: lp1_demo.h.
// Notes: notes\lp1-missions.md "LP1 cut-scenes (Cine, 2026-11-03)"; engine: notes\engine\lp1.md "Cut-scenes".
//
// How it works:
//   LP1 demos are rScheduler timelines; work\lp1-port\lp1_demo.py turns them into LP2 SDL v20 timelines (camera unit
//   + camera list, actors with their converted motions and LP1 models, fades) under lpc\demo\<name>\. LP2's scheduler
//   unit plays them: 0x007E4D30 (path, move line, loop, pause; RET 0x10) is what LP2's FSM order "Scheduler Set"
//   calls (area manager 0x008794D0). The timeline's sCamera record points viewport 0 at its uEventMotionCamera, so we
//   keep the viewport's camera and put it back at the end, before the scheduler unit dies (vtable +0x30 = kill; its
//   own units die with it, uScheduler::vfunc_12 0x00551660).
//   Like LP1's cEventExecPuppetDemo (0x009A1910: fade out, stop the world, play, fade in) we fade to black, hide and
//   freeze the gameplay characters (sPlanetUnit lines, cUnit +4 bits 0x400 move / 0x800 draw), hide the HUD (Flash),
//   start the soundtrack (LP1's own Ogg through a generated stream request), show LP1's cut-scene subtitles
//   (msg_eng_01) by the scheduler's frame, and give everything back at the end.
//   Resources are loaded before the start (getResource flag 1): textures first (LP2 models ask for theirs cache-only),
//   then models / motions / the camera list; the scheduler's own lookups (flag 1, 0x00556BF0) then hit the cache.
#include "../lpc.h"
#include "../liveunit.h"
#include "../door/door_internal.h"
#include "../dev/warp.h"      // Cine2 2026-11-24: WarpStatus (a skip during a stage change drops the demo)
#include "../dev/shotcam.h"   // g_shotCam.hideHud: skip LP2's Flash draws (HUD) while a demo plays
#include "mission.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: guarded release / stream calls give LP2's locks back
#include "lp1_demo.h"
#include "lp1_voice.h"         // Chime: Lp1MusicFade (the stage music goes quiet under the demo's soundtrack)
#include "imgui.h"
#include "../ui/ui_internal.h"
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>   // Cine2 2026-11-06: g_known
#include <vector>
#include <xinput.h>

using door::Json;

namespace {

typedef unsigned char u8;

// ---------------------------------------------------------------- LP2
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound*
BYTE** const kCamera = (BYTE**)0x018D0CDC;           // g_sCamera: mViewport[8] at +0x30 (0x1A0 each), mpCamera +4
BYTE** const kPlanetUnit = (BYTE**)0x018D0CD0;       // g_sPlanetUnit: line i at +0x20 + 0x18 i (+0xC first unit)
BYTE* const kDtiTexture = (BYTE*)0x018E16B0;
BYTE* const kDtiModel = (BYTE*)0x018E16D0;
BYTE* const kDtiMotionList = (BYTE*)0x018E2F00;
BYTE* const kDtiCameraList = (BYTE*)0x018E249C;
BYTE* const kDtiScheduler = (BYTE*)0x018E17B0;
BYTE* const kDtiStrq = (BYTE*)0x018E19D0;
BYTE* const kDtiCoord = (BYTE*)0x018E223C;           // Cine2 2026-11-06: uCoord (mpParent +0x24), uEffect
BYTE* const kDtiEffect = (BYTE*)0x018E20BC;
BYTE* const kDtiFacialAnim = (BYTE*)0x018E245C;      // Cine2 2026-11-06: rFacialAnimation (.fca), rFacialPattern (.fcp)
BYTE* const kDtiFacialPattern = (BYTE*)0x018E243C;
constexpr uintptr_t kEflGetDti = 0x0067FA10;          // Cine2 2026-11-08: rEffectList::getDTI (mov eax, &DTI; ret)
constexpr uintptr_t kEanGetDti = 0x00756080;          // rEffectAnim::getDTI
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(BYTE* res);
using PlaySched_t = BYTE*(__stdcall*)(const char* path, int line, char loop, char pause);   // RET 0x10
using Kill_t = void(__fastcall*)(BYTE* unit, void* edx);                                   // vtable +0x30
using Stream_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a, int b);   // RET 0x14
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const Release_t Release = (Release_t)0x0049D2F0;
const PlaySched_t PlaySched = (PlaySched_t)0x007E4D30;
const Stream_t StreamRequest = (Stream_t)0x005778F0;
constexpr int kSchedLine = 5;          // the line LP2's area manager starts its event schedulers on
constexpr uint32_t kMove = 0x400, kDraw = 0x800;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
BYTE* DtiOf(uintptr_t getDti) {   // Cine2 2026-11-08: the DTI a getDTI stub returns
    const BYTE* c = (const BYTE*)getDti;
    BYTE* d = nullptr;
    BYTE op[6] = {};
    for (int i = 0; i < 6; i++) if (!Rd(c + i, &op[i])) return nullptr;
    return op[0] == 0xB8 && op[5] == 0xC3 && Rd(c + 1, &d) ? d : nullptr;
}
double NowS() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* LoadRes(BYTE* dti, const char* path) {
    Lp2LockSnap lp2snap99;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap99, "lp1_demo.cpp:99")) { Log("lp1 demo: getResource fault %08X (%s)", GetExceptionCode(), path); return nullptr; }
}
// Hang 2026-11-25: LP2's release / stream calls run inside the sResource / sSound locks; a fault must give them back
void SafeRelease(BYTE* r) {
    Lp2LockSnap snap;
    __try { if (r) Release(r); } __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 demo release"); }
}
BYTE* SafePlay(const char* path) {
    Lp2LockSnap lp2snap110;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { return PlaySched(path, kSchedLine, 0, 0); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap110, "lp1_demo.cpp:110")) { Log("lp1 demo: scheduler start fault %08X (%s)", GetExceptionCode(), path); return nullptr; }
}
bool UnitAlive(BYTE* u) {   // cUnit +4 low 3 bits: 1 / 2 = alive (3 / 4 = dying)
    uint32_t f = 0;
    if (!u || !Rd(u + 4, &f)) return false;
    return (f & 7) == 1 || (f & 7) == 2;
}
void SafeKill(BYTE* u) {
    Lp2LockSnap lp2snap119;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        if (!UnitAlive(u)) return;
        Kill_t k = (*(Kill_t**)u)[0x30 / 4];
        k(u, nullptr);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap119, "lp1_demo.cpp:119")) { Log("lp1 demo: scheduler kill fault %08X", GetExceptionCode()); }
}
bool SafeStream(BYTE* res, int req) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s || !res) return false; StreamRequest(s, nullptr, res, req, -1, 0, 0); return true; }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 demo stream request"); return false; }
}
BYTE** ViewportCamera() {
    BYTE* c = nullptr;
    if (!Rd(kCamera, &c) || !c) return nullptr;
    return (BYTE**)(c + 0x30 + 4);
}
void CopyStr(char* out, size_t n, const char* s) {
    __try { strncpy_s(out, n, s, _TRUNCATE); } __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
    for (size_t i = 0; out[i]; i++) if (out[i] < 0x20 || out[i] > 0x7E) { out[0] = 0; break; }   // not a path
}
float SchedFrame(BYTE* u) { float f = -1.f; if (u) Rd(u + 0x28, &f); return f; }
// Is this unit still on one of sPlanetUnit's move lines (line < 0: any)? An area reload (warp, restart, quit)
// frees every unit of the old area: a pointer we kept (the scheduler, the area's own camera) is then stale even if
// its memory still reads like a unit. Only units found here are touched.
bool OnLine(BYTE* unit, int line) {
    BYTE* pu = nullptr;
    if (!unit || !Rd(kPlanetUnit, &pu) || !pu) return false;
    for (int l = line < 0 ? 0 : line; l <= (line < 0 ? 63 : line); l++) {
        BYTE* u = nullptr;
        Rd(pu + 0x20 + 0x18 * l + 0xC, &u);
        for (int guard = 0; u && guard < 8192; guard++) {
            if (u == unit) return true;
            BYTE* nx = nullptr;
            if (!Rd(u + 0xC, &nx)) break;
            u = nx;
        }
    }
    return false;
}
bool InGameScene() { const char* s = CurrentScene(); return s && !strcmp(s, "aArea_1_08"); }
// Cine2 2026-11-24: a stage change is under way (a warp loading or driving menus, the scene not the game's, or the
// viewport camera already 0): a skip then drops the demo instead of ending it (no camera / world given back)
bool StageChanging() {
    WarpState ws = WarpStatus();
    if (ws == WarpState::Loading || ws == WarpState::Menus) return true;
    if (!InGameScene()) return true;
    BYTE** vc = ViewportCamera();
    BYTE* now = nullptr;
    return !vc || !Rd(vc, &now) || !now;
}

// Cine2 2026-11-06: class of a live unit (getDTI = vtable slot 4, MtDTI name +4, parent +0x10)
BYTE* UnitDti(BYTE* u) {
    Lp2LockSnap lp2snap172;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
        return ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap172, "lp1_demo.cpp:172")) { return nullptr; }
}
const char* DtiName(BYTE* dti) {
    const char* n = nullptr;
    return dti && Rd(dti + 4, &n) && n ? n : "?";
}
bool Derives(BYTE* u, BYTE* want) {
    BYTE* d = UnitDti(u);
    for (int guard = 0; d && guard < 32; guard++) {
        if (d == want) return true;
        if (!Rd(d + 0x10, &d)) return false;
    }
    return false;
}
// every unit on sPlanetUnit's move lines -> its class name (static strings in the exe)
void LineUnits(std::unordered_map<BYTE*, const char*>* out, bool names) {
    BYTE* pu = nullptr;
    if (!Rd(kPlanetUnit, &pu) || !pu) return;
    for (int l = 0; l < 64; l++) {
        BYTE* u = nullptr;
        Rd(pu + 0x20 + 0x18 * l + 0xC, &u);
        for (int guard = 0; u && guard < 8192; guard++) {
            (*out)[u] = names ? DtiName(UnitDti(u)) : nullptr;
            BYTE* nx = nullptr;
            if (!Rd(u + 0xC, &nx)) break;
            u = nx;
        }
    }
}

bool Focused() {
    HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}
// Diff2 2026-12-10 (P8, m01-CS19): which keys skip. Real LP1 (LP1b, d11x00, one key at a time): only Esc skips;
// Enter, Space, Backspace, Tab, E, F, Q, numpad Enter and both mouse buttons do not. LP1's flow demo (0x009D0420) and
// puppet demo (0x009A1910) test pad bit 8 (sPad +0x5E0; MT's pad order: 0x8 = Start, which Esc is on the keyboard).
// [LP1Test] DemoSkipKeys=0 (default) = LP1's: Esc / pad Start; 1 = the old wider set (Esc / Enter / Space / pad B / Start).
int g_skipKeys = 0;
// Diff3 2026-12-22: test input for the skip keys (door lp1.demoSkipTest; copies run unfocused, so the real keys can't
// be pressed there): bits 1 Esc, 2 Enter, 4 Space, 8 pad Start, 16 pad B, held while set. 0 = the real keys / pad.
std::atomic<int> g_skipTest{0};
using XGet_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
bool PadSkip() {
    static XGet_t get = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE x = GetModuleHandleW(L"xinput1_3.dll");
        if (!x) x = GetModuleHandleW(L"xinput1_4.dll");
        get = x ? (XGet_t)GetProcAddress(x, "XInputGetState") : nullptr;
    }
    if (!get) return false;
    XINPUT_STATE s = {};
    if (get(0, &s) != ERROR_SUCCESS) return false;
    return (s.Gamepad.wButtons & (g_skipKeys ? (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START) : XINPUT_GAMEPAD_START)) != 0;
}
bool SkipPressed() {
    if (int t = g_skipTest.load()) {
        bool k = (t & 1) || (g_skipKeys && (t & 6));
        bool p = (t & 8) || (g_skipKeys && (t & 16));
        return k || p;
    }
    if (!Focused()) return false;
    bool k = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) ||
             (g_skipKeys && ((GetAsyncKeyState(VK_RETURN) & 0x8000) || (GetAsyncKeyState(VK_SPACE) & 0x8000)));
    return k || PadSkip();
}

// ---------------------------------------------------------------- data
struct Sub { int on = 0, off = 0, msg = 0; std::string text; };
struct Demo {
    std::string name, sdl, stq, why;
    int frames = 0, play = 10, stop = 2;
    std::vector<std::pair<std::string, std::string>> preload;   // class, path
    std::vector<Sub> subs;
    std::vector<int> narrowCuts;                                   // cut numbers shown 16:9 (fallback list)
    std::vector<std::pair<int, int>> cuts;                         // frame, cut
    bool hideScenery = false;      // the demo brings its own scenery (d22x06 / d22x00 / d70000): the stage's goes
    bool hasLook = false;          // Cine2 2026-11-07: lpc\demo\<name>\lp1_look.txt (LP1's grade, lp1_interior.cpp)
    std::vector<std::string> ownFilters;   // Cine2 2026-11-08: LP2 filter classes the timeline brings (the area's go)
};

bool ReadDemo(const std::string& name, Demo* d) {
    std::wstring wn(name.begin(), name.end());
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\demo\\" + wn + L"\\demo.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { d->why = "no lpc\\demo\\" + name + "\\demo.json (run work\\lp1-port\\lp1_demo.py build, relink the copy)"; return false; }
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { d->why = "demo.json: bad JSON"; return false; }
    d->name = name;
    d->sdl = j.str("sdl");
    d->frames = (int)j.num("frames");
    if (const Json* p = j.get("preload"))
        for (auto& e : p->a)
            if (e.type == Json::Arr && e.a.size() >= 2) d->preload.push_back({e.a[0].s, e.a[1].s});
    if (const Json* s = j.get("subtitles"))
        for (auto& e : s->a) {
            Sub x;
            x.on = (int)e.num("on"); x.off = (int)e.num("off"); x.msg = (int)e.num("msg"); x.text = e.str("text");
            d->subs.push_back(x);
        }
    if (const Json* a = j.get("audio")) {
        if (a->type == Json::Obj) { d->stq = a->str("stq"); d->play = (int)a->num("play", 10); d->stop = (int)a->num("stop", 2); }
    }
    if (const Json* c = j.get("cuts"))
        for (auto& e : c->a) d->cuts.push_back({(int)e.num("frame"), (int)e.num("cut")});
    if (const Json* c = j.get("narrow_cuts"))
        for (auto& e : c->a) d->narrowCuts.push_back((int)e.n);
    d->hideScenery = j.flag("hide_scenery");
    if (const Json* o = j.get("own_filters"))   // Cine2 2026-11-08
        for (auto& e : o->a) if (e.type == Json::Str) d->ownFilters.push_back(e.s);
    d->hasLook = NativeFile("lpc\\demo\\" + name + "\\lp1_look.txt");   // Cine2 2026-11-07
    if (d->sdl.empty() || d->frames <= 0) { d->why = "demo.json: no timeline"; return false; }
    if (!NativeFile(d->sdl + ".sdl")) { d->why = d->sdl + ".sdl missing"; return false; }
    return true;
}

std::string BaseName(const char* name) {
    std::string s = name ? name : "";
    size_t p = s.find_last_of("\\/");
    if (p != std::string::npos) s = s.substr(p + 1);
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

// ---------------------------------------------------------------- state
enum class St { Idle, FadeOut, Playing, Ending, FadeIn, Hold };
const char* StName(St s) {
    switch (s) {
    case St::Idle: return "idle"; case St::FadeOut: return "fade out"; case St::Playing: return "playing";
    case St::Ending: return "ending"; case St::FadeIn: return "fade in";
    case St::Hold: return "hold black";
    }
    return "?";
}
struct Hidden { BYTE* unit; uint32_t bits; };

std::mutex g_m;                  // state shared with the Present thread (draw) and the door
bool g_on = true, g_skipOn = true;
int g_aspect = 0;
std::vector<int> g_hideLines = {12, 13, 15, 23, 34, 38, 39};
const std::vector<int> kSceneryLines = {35, 44, 48};   // uScr scenery, effects, weather (the stage's own look)
std::vector<std::string> g_queue;   // demos that follow the playing one (LP1's flow: d22x06 -> d22x00, d22x02 -> d70000)
bool g_chain = false;               // the next demo starts from black with the world still hidden
bool g_missionEnd = false;          // Cine2 2026-11-08: the playing list is a mission's end (no stage music after it)
// Cine5 2026-11-25 (s223-VI11): after a mission's closing demos LP1 goes from black straight to its InterMission
// screen; ours faded the stage back in first (~1 s of the s223 bay, camera inside the parked VS) and the screen then
// faded in over it. Hold: the world is given back under black and the flow goes on (not busy); the black stays until
// the next screen is drawn (Lp1DemoScreenUp from mission.cpp's draw), which then fades in from black. [LP1Test]
// DemoHoldBlack=0 = the old fade back in.
bool g_holdBlack = true;
std::atomic<bool> g_screenUp{false};   // the flow's next screen (InterMission) drew: the hold ends
std::atomic<bool> g_holding{false};    // Lp1DemoHolding (ui_intermission: fade in from black)
constexpr double kHoldMax = 5.0;       // no screen came (door-played list, flow off): fade back in after this
bool g_intro = true;                // [LP1Test] DemoIntro: Mission 0's opening demos on a fresh s223 load
// Runner 2026-11-28: door 'mission demo nointro' (scenarios\lib.py warp, demos=False): the NEXT LP1 stage load plays no
// opening demos (one shot, consumed by that load whatever the stage; expires after 120 s). A test start, not LP1's flow.
double g_noIntroUntil = 0;          // NowS() deadline; 0 = none pending (under g_m)
std::vector<BYTE*> g_pending;      // references of a dropped demo, released a second later (Step)
double g_pendingAt = 0;
int g_debug = 0;                    // [LP1Test] DemoDebug (tests): 1 no stream stop / 4 no scheduler end, on a drop
bool g_cutMusic = false;            // Sound13: stop the stage music when the soundtrack starts (StartScheduler)
bool g_stale = false;               // seen outside the game scene (title, menus) while not idle: drop at the next step
std::vector<int> g_hiddenLines;
St g_st = St::Idle;
Demo g_demo;
std::string g_who, g_last, g_lastWhy;
double g_t0 = 0, g_stT = 0;      // start / state change (s)
float g_frame = 0;
float g_black = 0;               // our full-screen black (0..1)
int g_subIdx = -1;
// LiveUnit 2026-11-30: the scheduler unit and the saved viewport camera are LiveUnits. Their "still there" tests were
// "on a move line" only; after a stage change a NEW unit at the old address passed them (Drop gave the world back to it,
// EndScheduler killed it / put it back as the viewport camera). Now they also need the same area instance (sameArea()).
LiveUnit g_sched;
LiveUnit g_savedCam;
BYTE* g_strq = nullptr;
std::vector<BYTE*> g_res;
std::vector<Hidden> g_hidden;
uint8_t g_savedHud = 0;
bool g_skipHeld = false, g_skipped = false;
std::atomic<int> g_skipCount{0};    // Cine2 2026-11-08: skips so far (ui_cutscene.cpp: the HUD is back at once)
// Cine2 2026-11-06 (Chris's crash skipping d11x00 with [LP1Test] Effects=1): every unit that was on a move line while the
// world was frozen (HideWorld, EndScheduler). A frozen unit doesn't run its move, so an effect frozen under the demo whose
// parent unit (uCoord mpParent +0x24) died meanwhile keeps the freed pointer and, given back, reads the parent's joint
// matrix through a garbage vtable (0x005B8CE7 uEffect::shared_5b8cd0). FixOrphans detaches (and ends) those first.
std::unordered_map<BYTE*, const char*> g_known;
int g_orphans = 0;                  // detached at world back (door demo status)
bool g_orphanFix = true;            // [LP1Test] DemoOrphanFix (1 default; 0 = old behaviour, for the repro)
int g_played = 0;
std::vector<std::string> g_log;

void Note(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Log("lp1 demo: %s", b);   // (not Lp1MissionLog: we may hold g_m here, and the draw thread takes g_m under the
                              // mission lock)
    g_log.push_back(b);
    if (g_log.size() > 40) g_log.erase(g_log.begin());
}

void SetState(St s) { g_st = s; g_stT = NowS(); }

// Cine2 2026-11-06: units still on a line whose parent was a known unit that is gone: parent cleared (the coord then
// uses its own matrix), effects also ended (kill, vtable +0x30). Called before the frozen units move again.
int FixOrphans(const char* when) {
    if (g_known.empty()) return 0;
    std::unordered_map<BYTE*, const char*> cur;
    bool fix = g_orphanFix;
    LineUnits(&cur, false);
    int n = 0, eff = 0;
    for (auto& e : cur) {
        BYTE* u = e.first;
        BYTE* par = nullptr;
        if (!Rd(u + 0x24, &par) || !par || cur.count(par)) continue;
        auto k = g_known.find(par);
        if (k == g_known.end() || !Derives(u, kDtiCoord)) continue;
        bool isEff = Derives(u, kDtiEffect);
        if (fix && !Wr(u + 0x24, (BYTE*)nullptr)) continue;
        if (fix && isEff) SafeKill(u);
        if (isEff) eff++;
        n++;
        if (n <= 16) Note("%s: %s %p: parent %p (%s) is gone -> %s", when, DtiName(UnitDti(u)), u, par, k->second,
                          !fix ? "LEFT ([LP1Test] DemoOrphanFix=0)" : isEff ? "detached, effect ended" : "detached");
    }
    if (n) Note("%s: %d units had a parent that died under the demo (%d effects ended)", when, n, eff);
    g_orphans += n;
    return n;
}
void RememberUnits() { LineUnits(&g_known, true); }

// hide + freeze the gameplay units (LP1 stops and hides the world under a demo too)
std::vector<int> HideLines(bool scenery) {
    std::vector<int> v = g_hideLines;
    if (scenery) v.insert(v.end(), kSceneryLines.begin(), kSceneryLines.end());
    return v;
}
// Cine2 2026-11-08: the stage's light-space shadow (line 6, uInGameLightSpaceShadow) is fitted to the area, not to the
// demo's close-ups: it put LP1 faces in shadow (d11x00 f1633: Luka's face black, lit only at the edges). LP1 demos
// draw characters without the stage shadow; ours goes off with the world and comes back with it.
// [LP1Test] DemoStageShadow=1 keeps it.
constexpr int kShadowLine = 6;
std::vector<Hidden> g_shadowOff;
bool g_stageShadow = false;
void StageShadowBack();
bool StageUnitOff(const char* cls) {   // the stage's shadow, and the area filters the demo brings its own of
    if (!g_stageShadow && strstr(cls, "Shadow")) return true;
    for (auto& f : g_demo.ownFilters) if (f == cls) return true;
    return false;
}
void StageShadowOff() {
    if (!g_shadowOff.empty()) StageShadowBack();   // a chained demo: back first, then its own set
    BYTE* pu = nullptr;
    if (!Rd(kPlanetUnit, &pu) || !pu) return;
    BYTE* u = nullptr;
    Rd(pu + 0x20 + 0x18 * kShadowLine + 0xC, &u);
    for (int guard = 0; u && guard < 4096; guard++) {
        uint32_t f = 0;
        if (!Rd(u + 4, &f)) break;
        uint32_t bits = f & (kMove | kDraw);
        if (bits && ((f & 7) == 1 || (f & 7) == 2) && StageUnitOff(DtiName(UnitDti(u)))) {
            g_shadowOff.push_back({u, bits});
            Wr(u + 4, f & ~(kMove | kDraw));
        }
        BYTE* nx = nullptr;
        if (!Rd(u + 0xC, &nx)) break;
        u = nx;
    }
}
void StageShadowBack() {
    for (auto& h : g_shadowOff) {
        uint32_t f = 0;
        if (OnLine(h.unit, kShadowLine) && Rd(h.unit + 4, &f)) Wr(h.unit + 4, f | h.bits);
    }
    if (!g_shadowOff.empty()) Note("stage shadow / filters back (%zu units)", g_shadowOff.size());
    g_shadowOff.clear();
}

void HideWorld(bool scenery) {
    g_hidden.clear();
    RememberUnits();   // Cine2 2026-11-06
    g_hiddenLines = HideLines(scenery);
    BYTE* pu = nullptr;
    if (!Rd(kPlanetUnit, &pu) || !pu) return;
    for (int line : g_hiddenLines) {
        BYTE* u = nullptr;
        Rd(pu + 0x20 + 0x18 * line + 0xC, &u);
        for (int guard = 0; u && guard < 4096; guard++) {
            uint32_t f = 0;
            if (!Rd(u + 4, &f)) break;
            uint32_t bits = f & (kMove | kDraw);
            if (bits && ((f & 7) == 1 || (f & 7) == 2)) {
                g_hidden.push_back({u, bits});
                Wr(u + 4, f & ~(kMove | kDraw));
            }
            BYTE* nx = nullptr;
            if (!Rd(u + 0xC, &nx)) break;
            u = nx;
        }
    }
}
void ShowWorld() {
    // only units still on one of the lines (a unit killed meanwhile may be gone)
    BYTE* pu = nullptr;
    int back = 0;
    FixOrphans("world back");   // Cine2 2026-11-06: before the frozen effects move again
    StageShadowBack();   // Cine2 2026-11-08
    if (Rd(kPlanetUnit, &pu) && pu) {
        for (int line : g_hiddenLines) {
            BYTE* u = nullptr;
            Rd(pu + 0x20 + 0x18 * line + 0xC, &u);
            for (int guard = 0; u && guard < 4096; guard++) {
                for (auto& h : g_hidden)
                    if (h.unit == u) {
                        uint32_t f = 0;
                        if (Rd(u + 4, &f)) { Wr(u + 4, f | h.bits); back++; }
                        h.unit = nullptr;
                        break;
                    }
                BYTE* nx = nullptr;
                if (!Rd(u + 0xC, &nx)) break;
                u = nx;
            }
        }
    }
    Note("world back: %d of %zu hidden units restored", back, g_hidden.size());
    {   // Cine2 2026-11-06: which ones went away under the demo (by class)
        std::unordered_map<std::string, int> gone;
        for (auto& h : g_hidden)
            if (h.unit) { auto k = g_known.find(h.unit); gone[k != g_known.end() && k->second ? k->second : "?"]++; }
        std::string s;
        for (auto& g : gone) { if (!s.empty()) s += ", "; s += g.first + " x" + std::to_string(g.second); }
        if (!s.empty()) Note("gone under the demo: %s", s.c_str());
    }
    g_hidden.clear();
    g_known.clear();
}

void ReleaseAll() {
    for (BYTE* r : g_res) SafeRelease(r);
    g_res.clear();
    if (g_strq) { SafeRelease(g_strq); g_strq = nullptr; }
}

bool StartScheduler(std::string* why) {
    StageShadowOff();   // Cine2 2026-11-08: per demo (a chained one may bring other filters)
    // preload (textures before the models that ask for them cache-only)
    int ok = 0, miss = 0;
    double t0 = NowS();
    for (auto& p : g_demo.preload) {
        const std::string& cls = p.first;
        std::string ext = cls == "rTexture" ? ".tex" : cls == "rModel" ? ".mod" : cls == "rMotionList" ? ".lmt" : cls == "rCameraList" ? ".lcm" : "";
        BYTE* dti = cls == "rTexture" ? kDtiTexture : cls == "rModel" ? kDtiModel : cls == "rMotionList" ? kDtiMotionList : cls == "rCameraList" ? kDtiCameraList : nullptr;
        if (cls == "rFacialAnimation") { ext = ".fca"; dti = kDtiFacialAnim; }        // Cine2 2026-11-06: faces
        else if (cls == "rFacialPattern") { ext = ".fcp"; dti = kDtiFacialPattern; }
        else if (cls == "rEffectList") { ext = ".efl"; dti = DtiOf(kEflGetDti); }    // Cine2 2026-11-08: demo effects
        else if (cls == "rEffectAnim") { ext = ".ean"; dti = DtiOf(kEanGetDti); }
        if (!dti || ext.empty()) continue;
        if (!NativeFile(p.second + ext)) { miss++; Note("missing %s%s (skipped)", p.second.c_str(), ext.c_str()); continue; }
        BYTE* r = LoadRes(dti, p.second.c_str());
        if (r) { g_res.push_back(r); ok++; } else { miss++; Note("load FAILED: %s %s", cls.c_str(), p.second.c_str()); }
    }
    Note("%s: %d resources loaded, %d missing, %.2f s", g_demo.name.c_str(), ok, miss, NowS() - t0);
    BYTE** vc = ViewportCamera();
    g_savedCam.clear();
    { BYTE* c = nullptr; if (vc && Rd(vc, &c)) g_savedCam.set(c); }
    {   // the timeline itself first: a load failure is told apart from a scheduler failure
        BYTE* r = LoadRes(kDtiScheduler, g_demo.sdl.c_str());
        BYTE* data = nullptr;
        if (r) Rd(r + 0x60, &data);
        Note("timeline %s: resource %p, data %p", g_demo.sdl.c_str(), r, data);
        if (r) g_res.push_back(r);
    }
    g_sched.set(SafePlay(g_demo.sdl.c_str()));
    if (!g_sched.raw()) { *why = "LP2 didn't start the scheduler (" + g_demo.sdl + ")"; return false; }
    // Sound13 2026-12-09: LP1 stops the stage track outright as the demo's soundtrack is requested (s223 d22x01: BGM00006
    // 'fade frames 0 stop 1' 0.05 s before the d22x01 request, 3 of 3 LP1 refs). Ours faded it over 0.3 s before the
    // preload above (0.6-0.8 s of it), so ~0.8 s of silence came before the soundtrack. Now: the stop, here, right before
    // the soundtrack request (before it, so the stop can't take the soundtrack too).
    if (g_cutMusic) { g_cutMusic = false; Lp1MusicFade(0.f); }
    if (!g_demo.stq.empty() && NativeFile(g_demo.stq + ".stq")) {
        g_strq = LoadRes(kDtiStrq, g_demo.stq.c_str());
        bool s = g_strq && SafeStream(g_strq, g_demo.play);
        Note("soundtrack %s request %d: %s", g_demo.stq.c_str(), g_demo.play, s ? "playing" : "FAILED");
    }
    Note("%s: scheduler unit %p on line %d, %d frames; viewport camera was %p", g_demo.name.c_str(), g_sched.raw(), kSchedLine,
         g_demo.frames, g_savedCam.raw());
    return true;
}

void EndScheduler(const char* why) {
    BYTE** vc = ViewportCamera();
    BYTE* now = nullptr;
    if (vc) Rd(vc, &now);
    bool schedLive = g_sched.sameArea() && OnLine(g_sched.raw(), kSchedLine);
    // camera back before the event camera dies with the scheduler, but only the area's own (still live) camera and
    // only over the demo's: after an area reload the saved one is freed and the new area has set its own (Ak10's
    // crashes 2026-11-03: sCamera::vfunc_06 called a freed camera)
    // Cine2 2026-11-24: not when the viewport camera is already 0: the area is being torn down (a skip racing a warp
    // put the old area's camera back and the next sPlanetMain frame crashed, LP2r 20261124-181804)
    bool restore = vc && now && g_savedCam.raw() && now != g_savedCam.raw() && schedLive && g_savedCam.sameArea() && OnLine(g_savedCam.raw(), -1);
    if (restore) Wr(vc, g_savedCam.raw());
    else if (now != g_savedCam.raw()) Note("camera left as it is (%p): saved %p %s, scheduler %s", now, g_savedCam.raw(),
                                     g_savedCam.sameArea() && OnLine(g_savedCam.raw(), -1) ? "live" : "gone", schedLive ? "live" : "gone");
    if (g_strq && g_skipped) Lp1MusicStopOwn(g_strq);   // Cine2 2026-11-08: was SafeStream(stop): its "any request" stop took the stage music too
    if (schedLive) RememberUnits();   // Cine2 2026-11-06: the scheduler's own units (they die with it)
    if (schedLive) SafeKill(g_sched.raw());
    Note("%s %s at frame %.0f / %d (%.1f s); camera %p -> %p", g_demo.name.c_str(), why, g_frame, g_demo.frames,
         NowS() - g_t0, now, g_savedCam.raw());
    g_sched.clear();
}

// The area went away under the demo (warp, restart, death reload, quit to title): forget the scheduler, the saved
// camera and the hidden units without touching them (they belong to the old area), stop the soundtrack, give the
// HUD back. g_m held.
void Drop(const char* why) {
    if (g_st == St::Idle && g_queue.empty()) return;
    Note("%s: %s dropped (%s)", g_demo.name.c_str(), StName(g_st), why);
    if (g_strq && !(g_debug & 1)) Lp1MusicStopOwn(g_strq);   // Cine2 2026-11-08: only the demo's own soundtrack
    // A checkpoint restart unloads the stage BEFORE LP2 tears the area down (the mission runtime reloads at once):
    // then the scheduler, the area's camera and our frozen units are all still there and are given back as at a
    // normal end. When the area is already gone (warp: the runtime sees the new stage after the old area went),
    // everything is only forgotten. EndScheduler / ShowWorld touch nothing that isn't on a move line.
    bool areaLive = g_savedCam.sameArea() && OnLine(g_savedCam.raw(), -1);   // the area's own camera = the area is still there
    if (g_sched.raw() && !(g_debug & 4)) EndScheduler("stopped");
    if (areaLive) ShowWorld();
    else if (!g_hidden.empty()) Note("%zu hidden units forgotten (their area is gone)", g_hidden.size());
    g_shadowOff.clear();   // Cine2 2026-11-08 (ShowWorld gave them back, or they went with their area)
    g_sched.clear();
    g_savedCam.clear();
    g_hidden.clear();
    g_known.clear();   // Cine2 2026-11-06
    g_hiddenLines.clear();
    g_queue.clear();
    g_chain = false;
    g_shotCam.hideHud = g_savedHud;
    // our references go a second later, after the old area's units are gone (released in the same frame as the
    // restart's area switch, the switch hung or LP2 crashed in sResource release: 2026-11-03, DemoDebug 2 test)
    for (BYTE* r : g_res) g_pending.push_back(r);
    if (g_strq) g_pending.push_back(g_strq);
    g_res.clear();
    g_strq = nullptr;
    g_pendingAt = NowS();
    g_black = 0;
    g_holding = false;   // Cine5 2026-11-25
    g_subIdx = -1;
    SetState(St::Idle);
}

// ---------------------------------------------------------------- the frame (game thread, mission frame)
void Step(float dt) {
    std::lock_guard<std::mutex> l(g_m);
    if (!g_pending.empty() && !g_sched.raw() && NowS() - g_pendingAt > 1.0) {
        Note("%zu references of the dropped demo released", g_pending.size());
        for (BYTE* r : g_pending) SafeRelease(r);
        g_pending.clear();
    }
    if (g_stale) { g_stale = false; Drop("left the game scene"); return; }
    if (g_sched.raw() && g_st == St::Playing && !(g_sched.sameArea() && OnLine(g_sched.raw(), kSchedLine))) { Drop("scheduler unit gone: area reloaded"); return; }
    double t = NowS() - g_stT;
    switch (g_st) {
    case St::Idle:
        return;
    case St::FadeOut:
        g_black = (float)std::fmin(1.0, t / 0.35);
        if (t >= 0.4) {
            std::string why;
            if (!g_chain) {
                g_savedHud = g_shotCam.hideHud;
                g_shotCam.hideHud = 1;
                HideWorld(g_demo.hideScenery);
                g_cutMusic = true;   // Sound13: was Lp1MusicFade(0.3f) here (see StartScheduler)
            } else if (g_demo.hideScenery && g_hiddenLines.size() == g_hideLines.size()) {
                ShowWorld();                       // the chained demo needs the scenery lines hidden as well
                HideWorld(true);
            }
            g_chain = false;
            if (!StartScheduler(&why)) {
                Note("%s not played: %s", g_demo.name.c_str(), why.c_str());
                g_cutMusic = false;
                g_lastWhy = why;
                ShowWorld();
                g_shotCam.hideHud = g_savedHud;
                ReleaseAll();
                SetState(St::FadeIn);
                return;
            }
            g_t0 = NowS();
            g_played++;
            Note("%s playing (%zu hidden units)", g_demo.name.c_str(), g_hidden.size());
            SetState(St::Playing);
        }
        return;
    case St::Playing: {
        // the timeline starts black (its own fade filter): ours goes away under it
        g_black = (float)std::fmax(0.0, 1.0 - t / 0.25);
        if (!UnitAlive(g_sched.raw())) { Note("scheduler unit dying"); g_frame = (float)g_demo.frames; EndScheduler("gone"); SetState(St::Ending); return; }
        g_frame = SchedFrame(g_sched.raw());
        bool skip = g_skipOn && SkipPressed();
        if (skip && !g_skipHeld && t > 0.5) {
            g_skipHeld = skip;
            g_skipped = true; g_skipCount++;
            if (StageChanging()) { Drop("skipped during a stage change"); return; }   // Cine2 2026-11-24
            EndScheduler("skipped"); SetState(St::Ending); return;
        }
        g_skipHeld = skip;
        if (g_frame >= (float)g_demo.frames - 1.f) { EndScheduler("ended"); SetState(St::Ending); return; }
        g_subIdx = -1;
        for (size_t i = 0; i < g_demo.subs.size(); i++)
            if (g_frame >= g_demo.subs[i].on && g_frame < g_demo.subs[i].off) g_subIdx = (int)i;
        return;
    }
    case St::Ending:
        // black while the event script does what follows the demo (kills, teleport), then give the world back
        g_black = 1.f;
        g_subIdx = -1;
        if (t >= 0.15) {
            ReleaseAll();
            while (!g_queue.empty()) {             // LP1's flow goes on to the next demo from black
                std::string n = g_queue.front();
                g_queue.erase(g_queue.begin());
                Demo nd;
                if (!ReadDemo(n, &nd)) { Note("queued %s not played: %s", n.c_str(), nd.why.c_str()); continue; }
                g_demo = nd;
                g_frame = 0;
                g_subIdx = -1;
                g_skipped = false;
                g_chain = true;
                Note("next in the flow: %s", n.c_str());
                SetState(St::FadeOut);
                return;
            }
            ShowWorld();
            g_shotCam.hideHud = g_savedHud;
            if (g_missionEnd && g_holdBlack) {   // Cine5 2026-11-25: LP1 goes from black to the next screen
                g_screenUp = false;
                g_holding = true;
                Note("mission end: black held for the flow's next screen");
                SetState(St::Hold);
            } else SetState(St::FadeIn);
        }
        return;
    case St::Hold:
        g_black = 1.f;
        if (g_screenUp.exchange(false)) {
            Note("mission end: the next screen is up after %.2f s of black", t);
            g_black = 0;
            g_holding = false;
            g_missionEnd = false;
            SetState(St::Idle);
        } else if (t >= kHoldMax) {
            Note("mission end: no screen after %.1f s of black: fade back in", t);
            g_holding = false;
            SetState(St::FadeIn);
        }
        return;
    case St::FadeIn:
        g_black = (float)std::fmax(0.0, 1.0 - t / 0.5);
        if (t >= 0.5) {
            g_black = 0;
            SetState(St::Idle);
            // Cine2 2026-11-08 (Chris: the level's music was gone after the opening cut-scene): the demo faded the
            // stage track out at its start and nothing restarted it (LP1 plays its demos as flow rows before the
            // stage, whose start zone then starts the music). Back in gameplay, the music zone you stand in starts
            // its track again, watched or skipped. Not after a mission's last demos (the results theme follows).
            if (!g_missionEnd && g_queue.empty()) Lp1MusicRearmZones();
            g_missionEnd = false;
        }
        return;
    }
}

bool PlayLocked(const std::string& n, const char* who);
void OnLoad(const char* stage) {
    // Mission 0's opening (LP1 flow: d22x06 -> d22x00 -> Mission00): on a fresh s223 (none of its mission flags set,
    // i.e. not a checkpoint restart)
    {
        std::lock_guard<std::mutex> l(g_m);
        if (g_st != St::Idle || g_stale) { g_stale = false; Drop("a stage loaded"); }
    }
    bool noIntro = false;   // Runner 2026-11-28: door 'mission demo nointro', consumed by this load (any stage)
    {
        std::lock_guard<std::mutex> l(g_m);
        noIntro = g_noIntroUntil > 0 && NowS() < g_noIntroUntil;
        g_noIntroUntil = 0;
    }
    if (!g_on || !g_intro || !stage || _stricmp(stage, "s223")) return;
    if (Lp1MissionWord(13) || Lp1MissionWord(14)) return;
    {   // a checkpoint restart (also one at the stage start, all flags 0) doesn't replay the opening: only a mission
        // start, where the runtime's checkpoint is the stage start (a restart's says "arrival from restart ...")
        Json st = Lp1MissionJson("status");
        const Json* cp = st.get("checkpoint");
        std::string from = cp ? cp->str("from") : std::string();
        if (from != "stage start") { Log("lp1 demo: s223 loaded from checkpoint '%s': no opening demos", from.c_str()); return; }
    }
    if (noIntro) {
        std::lock_guard<std::mutex> l(g_m);
        Note("s223 mission start: opening demos not played (door 'mission demo nointro': a test start)");
        return;
    }
    std::lock_guard<std::mutex> l(g_m);
    if (g_st != St::Idle) return;
    std::vector<std::string> list;
    for (const char* n : {"d22x06", "d22x00"})
        if (NativeFile(std::string("lpc\\demo\\") + n + "\\demo.json")) list.push_back(n);
    if (list.empty()) return;
    g_queue.assign(list.begin() + 1, list.end());
    if (!PlayLocked(list[0], "s223 fresh start (LP1 flow before Mission00)")) g_queue.clear();
}
void OnUnload(const char* stage) {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st == St::Idle) return;
    // the old area is already gone when the mission runtime sees the new stage: drop, don't restore or kill
    Drop((std::string("stage ") + (stage ? stage : "?") + " unloaded").c_str());
}

const Lp1StageHook kHook = {"LP1 cut-scenes (Cine)", nullptr, OnLoad, nullptr, nullptr, OnUnload};   // frames: Lp1DemoFrame

int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    return (int)GetPrivateProfileIntW(sec, key, def, ini.c_str());
}

}  // namespace

// ---------------------------------------------------------------- API
int Lp1DemoSkipKeys() { return g_skipKeys; }
void Lp1DemoSetSkipKeys(int v) { g_skipKeys = v ? 1 : 0; Log("lp1 demo: skip keys %s (door)", g_skipKeys ? "Esc / Enter / Space / pad B / Start" : "LP1's Esc / pad Start"); }
int Lp1DemoSkipTest() { return g_skipTest.load(); }
void Lp1DemoSetSkipTest(int bits) { g_skipTest = bits & 31; }
void Lp1DemoInstall() {
    g_on = IniInt(L"LP1Test", L"Demos", 1) != 0;
    g_aspect = IniInt(L"LP1Test", L"DemoAspect", 0);
    g_skipOn = IniInt(L"LP1Test", L"DemoSkip", 1) != 0;
    g_skipKeys = IniInt(L"LP1Test", L"DemoSkipKeys", 0);   // Diff2: 0 = LP1's Esc / Start
    g_intro = IniInt(L"LP1Test", L"DemoIntro", 1) != 0;
    g_debug = IniInt(L"LP1Test", L"DemoDebug", 0);
    g_orphanFix = IniInt(L"LP1Test", L"DemoOrphanFix", 1) != 0;   // Cine2 2026-11-06
    g_holdBlack = IniInt(L"LP1Test", L"DemoHoldBlack", 1) != 0;   // Cine5 2026-11-25
    g_stageShadow = IniInt(L"LP1Test", L"DemoStageShadow", 0) != 0;   // Cine2 2026-11-08
    wchar_t buf[256];
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    GetPrivateProfileStringW(L"LP1Test", L"DemoHideLines", L"", buf, 256, ini.c_str());
    if (buf[0]) {
        g_hideLines.clear();
        for (wchar_t* p = buf; *p;) {
            int v = (int)wcstol(p, &p, 10);
            if (v > 0 && v < 64) g_hideLines.push_back(v);
            while (*p && (*p < L'0' || *p > L'9')) p++;
        }
    }
    Lp1MissionAddHook(&kHook);
    Log("lp1 demo: installed (Demos=%d, DemoAspect=%d, DemoSkip=%d, %zu hide lines)", g_on, g_aspect, g_skipOn, g_hideLines.size());
}

// Cine4 2026-11-25: the playing timeline's effect units (scheduler slots: +0x24 count, +0x38 table of 0x34, kind 2 =
// unit at +8) -> lp1_fx, which sizes the LP1 GPU flakes among them by [Display] WeatherParticles (d22x06's snow)
void DemoGpuUnits() {
    void* units[128]; int n = 0;
    std::string name;
    {
        std::lock_guard<std::mutex> l(g_m);
        int cnt = 0; BYTE* tab = nullptr;
        if (g_sched.raw() && g_st == St::Playing && Rd(g_sched.raw() + 0x24, &cnt) && Rd(g_sched.raw() + 0x38, &tab) && tab && cnt > 0) {
            name = g_demo.name;
            for (int i = 0; i < cnt && i < 4096 && n < 128; i++) {
                uint8_t kind = 0; BYTE* u = nullptr;
                if (!Rd(tab + 0x34 * i + 4, &kind) || kind != 2 || !Rd(tab + 0x34 * i + 8, &u) || !u) continue;
                if (Derives(u, kDtiEffect)) units[n++] = u;
            }
        }
    }
    Lp1FxDemoUnits(name.c_str(), units, n);
}

void Lp1DemoPostFrame();   // Cine9 2026-12-02: lp1_demopost.cpp (LP1 colour space / TV / HSV / radial / feedback passes)
void Lp1DemoClothFrame();  // Cine9 2026-12-02: lp1_cloth.cpp (LP1 cut-scene cloth chains)
void Lp1DemoFrame(float dt) { Step(dt); DemoGpuUnits(); Lp1DemoFogFrame(); Lp1DemoPostFrame(); Lp1DemoClothFrame(); }   // Fog 2026-11-24: + the demo's LP1 fog (lp1_demofog.cpp)   // mission.cpp Lp1MissionFrame, every frame of a loaded LP1 stage

bool Lp1DemoHas(const char* name) {
    std::string n = BaseName(name);
    return !n.empty() && NativeFile("lpc\\demo\\" + n + "\\demo.json");
}

bool Lp1DemoPlay(const char* name, const char* who) {
    std::lock_guard<std::mutex> l(g_m);
    if (g_stale) { g_stale = false; Drop("new demo after leaving the game scene"); }
    return PlayLocked(BaseName(name), who);
}

namespace {
bool PlayLocked(const std::string& n, const char* who) {
    g_last = n;
    if (!g_on) { g_lastWhy = "[LP1Test] Demos=0"; Note("%s: %s not played ([LP1Test] Demos=0)", who, n.c_str()); return false; }
    if (g_st != St::Idle && g_st != St::FadeIn) { g_lastWhy = "another demo plays"; Note("%s: %s not played (%s plays)", who, n.c_str(), g_demo.name.c_str()); return false; }
    Demo d;
    if (!ReadDemo(n, &d)) { g_lastWhy = d.why; Note("%s: %s not played: %s", who, n.c_str(), d.why.c_str()); return false; }
    g_demo = d;
    g_who = who ? who : "";
    g_frame = 0;
    g_subIdx = -1;
    g_skipped = false;
    g_skipHeld = SkipPressed();     // a key still held from before doesn't skip at once
    g_lastWhy.clear();
    Note("%s: %s requested (%d frames, %.1f s, %zu resources, %zu subtitles)", g_who.c_str(), n.c_str(), d.frames,
         d.frames / 30.0, d.preload.size(), d.subs.size());
    g_chain = false;
    SetState(St::FadeOut);
    return true;
}
}  // namespace

bool Lp1DemoPlayList(const char* names, const char* who) {
    std::vector<std::string> list;
    std::string s = names ? names : "";
    for (size_t a = 0, b; a <= s.size(); a = b + 1) {
        b = s.find(';', a);
        if (b == std::string::npos) b = s.size();
        if (b > a) list.push_back(BaseName(s.substr(a, b - a).c_str()));
    }
    std::lock_guard<std::mutex> l(g_m);
    std::vector<std::string> have;
    for (auto& n : list) if (NativeFile("lpc\\demo\\" + n + "\\demo.json")) have.push_back(n);
    if (have.empty()) { Note("%s: none of %s converted", who ? who : "?", s.c_str()); return false; }
    if (!PlayLocked(have[0], who)) return false;
    g_queue.assign(have.begin() + 1, have.end());
    return true;
}

bool Lp1DemoMissionEnd(int mission, const char* who) {
    // LP1's flow after a mission's last stage (campaign table 0x00B57D58): Mission00 -> d22x02 -> d70000 ->
    // InterMission01 -> Mission01 -> d11x00 -> InterMission02 (nothing plays at Mission01's start but InterMission01)
    bool ok = mission == 0 ? Lp1DemoPlayList("d22x02;d70000", who)
            : mission == 1 ? Lp1DemoPlayList("d11x00", who) : false;   // Mission01 -> d11x00 -> InterMission02
    if (ok) { std::lock_guard<std::mutex> l(g_m); g_missionEnd = true; }   // Cine2 2026-11-08: no stage music after these
    return ok;
}

bool Lp1DemoBusy() {
    std::lock_guard<std::mutex> l(g_m);
    if (g_stale || !InGameScene()) return false;
    return (g_st != St::Idle && g_st != St::Hold) || !g_queue.empty();   // Cine5 2026-11-25: Hold lets the flow go on
}

void Lp1DemoScreenUp() { g_screenUp = true; }   // Cine5 2026-11-25 (Present thread, no lock)
bool Lp1DemoHolding() { return g_holding; }     // Cine5 2026-11-25 (any thread, no lock)

const char* Lp1DemoLookName() {   // Cine2 2026-11-07 (game thread)
    static char name[32];
    std::lock_guard<std::mutex> l(g_m);
    bool on = !g_stale && g_demo.hasLook && (g_st == St::FadeOut || g_st == St::Playing || g_st == St::Ending);
    strncpy_s(name, on ? g_demo.name.c_str() : "", _TRUNCATE);
    return name;
}

bool Lp1DemoNow(char* name, size_t n, float* frame) {   // Fog 2026-11-24 (game thread): lp1_demofog.cpp
    std::lock_guard<std::mutex> l(g_m);
    if (g_stale || g_st != St::Playing || !g_sched.raw()) return false;
    strncpy_s(name, n, g_demo.name.c_str(), _TRUNCATE);
    *frame = SchedFrame(g_sched.raw());
    return *frame >= 0.f;
}

int Lp1DemoSkipCount() { return g_skipCount.load(); }   // Cine2 2026-11-08 (any thread)

// Break4 2026-12-22 (s223-WC04): the demo's own scene is on screen (not the fade-out / resource load before it)
bool Lp1DemoScenePlaying() {
    std::lock_guard<std::mutex> l(g_m);
    if (g_stale || !InGameScene()) return false;
    return g_st == St::Playing;
}

bool Lp1DemoPlaying() {
    std::lock_guard<std::mutex> l(g_m);
    if (g_stale || !InGameScene()) return false;
    return g_st == St::FadeOut || g_st == St::Playing;
}

void Lp1DemoSkip(const char* who) {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st != St::Playing) return;
    g_skipped = true;
    g_skipCount++;   // Cine2 2026-11-08
    Note("skip (%s)", who ? who : "?");
    if (StageChanging()) { Drop("skipped during a stage change"); return; }   // Cine2 2026-11-24
    EndScheduler("skipped");
    SetState(St::Ending);
}

bool Lp1DemoOverlayWanted() {
    std::lock_guard<std::mutex> l(g_m);
    if (g_st != St::Idle && !InGameScene()) {
        // quit to title / a menu scene during a demo: no black, no hidden HUD (Flash menus) out there; the game
        // thread drops the rest when it next runs a stage step (Step / OnLoad)
        if (!g_stale) { g_stale = true; g_shotCam.hideHud = g_savedHud; Log("lp1 demo: %s: scene %s during the demo", g_demo.name.c_str(), CurrentScene()); }
        return false;
    }
    return g_st != St::Idle && !g_stale;
}

static std::atomic<int> g_subDrawn{0};   // Roar7: 1 = the last Present drew a demo subtitle (door 'mission demo' subtitle_drawn)
void Lp1DemoDraw(bool covered) {
    // Roar7 2026-12-23: the subtitle, the fades and the 16:9 bars go on ImGui's foreground list, over everything: with
    // our pause menu (or another full-screen menu of ours) open over a cut-scene they lay on top of it (seen at 13:50,
    // "They killed our comrades..." across the MODIFIERS page). Nothing while covered; the demo runs on, so whatever
    // is still due shows again when the menu closes.
    if (covered) { g_subDrawn = 0; return; }
    float black, frame;
    std::string text;
    bool narrow = false;
    {
        std::lock_guard<std::mutex> l(g_m);
        if (g_st == St::Idle) { g_subDrawn = 0; return; }
        black = g_black;
        frame = g_frame;
        if (g_subIdx >= 0 && g_subIdx < (int)g_demo.subs.size()) text = g_demo.subs[g_subIdx].text;
        if (g_st == St::Playing) {
            int cut = -1;
            for (auto& c : g_demo.cuts) if (frame >= c.first) cut = c.second;
            narrow = g_aspect == 1;
            for (int nc : g_demo.narrowCuts) if (nc == cut) narrow = true;
        }
    }
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    // 16:9 fallback: black side bars when the screen is wider than 16:9 (DemoAspect=1 or a cut in demo.json
    // "narrow_cuts" that shows LP1's set edges at 32:9)
    if (narrow && W > H * 16.f / 9.f + 1.f) {
        float w169 = H * 16.f / 9.f, bar = (W - w169) * 0.5f;
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(bar, H), IM_COL32(0, 0, 0, 255));
        dl->AddRectFilled(ImVec2(W - bar, 0), ImVec2(W, H), IM_COL32(0, 0, 0, 255));
    }
    g_subDrawn = text.empty() ? 0 : 1;
    if (!text.empty()) {
        // LP1's cut-scene lines: one or two centred lines low on the 16:9 area, ice-white with a shadow
        float scale = H / 1080.f;
        ImFont* body = ui::GetFont(ui::Font::Body);
        if (!body) body = ImGui::GetFont();
        float fs = body == ImGui::GetFont() ? 30.f * scale : ui::FontSize(ui::Font::Body) * 1.1f;
        ImVec2 ts = body->CalcTextSizeA(fs, FLT_MAX, H * 1.2f, text.c_str());
        ImVec2 p(floorf(W * 0.5f - ts.x * 0.5f), floorf(H * 0.86f - ts.y * 0.5f));
        dl->AddText(body, fs, ImVec2(p.x + 2 * scale, p.y + 2 * scale), IM_COL32(0, 0, 0, 200), text.c_str());
        dl->AddText(body, fs, p, IM_COL32(232, 242, 250, 255), text.c_str());
    }
    if (black > 0.001f) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(0, 0, 0, (int)(black * 255.f + 0.5f)));
}

Json Lp1DemoJson() {
    std::lock_guard<std::mutex> l(g_m);
    Json j = Json::Object();
    j["ok"] = true;
    j["demos_on"] = g_on;
    j["nointro_pending"] = g_noIntroUntil > 0 && NowS() < g_noIntroUntil;   // Runner 2026-11-28
    j["state"] = StName(g_st);
    j["demo"] = g_demo.name;
    j["who"] = g_who;
    j["frame"] = (double)g_frame;
    j["frames"] = g_demo.frames;
    j["seconds"] = g_st == St::Playing ? NowS() - g_t0 : 0.0;
    j["subtitle"] = g_subIdx >= 0 && g_subIdx < (int)g_demo.subs.size() ? g_demo.subs[g_subIdx].text : std::string();
    j["subtitle_drawn"] = g_subDrawn.load() != 0;   // Roar7 2026-12-23: false while one of our full-screen menus covers it
    char b[32];
    _snprintf_s(b, _TRUNCATE, "%p", g_sched.raw()); j["scheduler"] = b;
    BYTE** vc = ViewportCamera();
    BYTE* cam = nullptr;
    if (vc) Rd(vc, &cam);
    _snprintf_s(b, _TRUNCATE, "%p", cam); j["viewport_camera"] = b;
    _snprintf_s(b, _TRUNCATE, "%p", g_savedCam.raw()); j["saved_camera"] = b;
    // the scheduler's units (debug): slot table +0x38 (0x34 each: +0 record, +4 kind byte, +8 unit), count +0x24
    Json us = Json::Array();
    if (g_sched.raw() && UnitAlive(g_sched.raw())) {
        uint32_t n = 0;
        BYTE* tab = nullptr;
        Rd(g_sched.raw() + 0x24, &n);
        Rd(g_sched.raw() + 0x38, &tab);
        for (uint32_t i = 0; tab && i < n && i < 8192; i++) {   // Cine10: was 256 (d22x00: 3016 slots, 331 units; its cloth actors sit past 256)
            BYTE* rec = nullptr; u8 kind = 0; BYTE* u = nullptr;
            Rd(tab + 0x34 * i, &rec); Rd(tab + 0x34 * i + 4, &kind); Rd(tab + 0x34 * i + 8, &u);
            if (!rec || kind != 2 || !u) continue;
            Json e = Json::Object();
            _snprintf_s(b, _TRUNCATE, "%p", u); e["unit"] = b;
            uint32_t f = 0; Rd(u + 4, &f);
            _snprintf_s(b, _TRUNCATE, "0x%08X", f); e["flags"] = b;
            BYTE* mdl = nullptr; Rd(u + 0xE0, &mdl);
            const char* mp = mdl ? (const char*)(mdl + 4) : nullptr;   // cResource path: inline at +4
            char path[96] = "";
            if (mp) CopyStr(path, sizeof(path), mp);
            e["model"] = path;
            uint32_t nj = 0; BYTE* jt = nullptr; Rd(u + 0x250, &nj); Rd(u + 0x254, &jt);
            e["joints"] = (int)nj;
            float p[3] = {0, 0, 0};
            if (jt) { Rd(jt + 0x80, &p[0]); Rd(jt + 0x84, &p[1]); Rd(jt + 0x88, &p[2]); }
            Json jp = Json::Array(); for (float v : p) jp.push(Json((double)v));
            e["joint0"] = jp;
            us.push(e);
        }
    }
    j["units"] = us;
    j["hidden_units"] = (int)g_hidden.size();
    j["orphans_fixed"] = g_orphans;   // Cine2 2026-11-06
    j["resources"] = (int)g_res.size();
    j["played"] = g_played;
    Json q = Json::Array();
    for (auto& s : g_queue) q.push(Json(s));
    j["queue"] = q;
    j["last"] = g_last;
    j["last_why"] = g_lastWhy;
    Json lg = Json::Array();
    for (auto& s : g_log) lg.push(Json(s));
    j["log"] = lg;
    return j;
}

namespace door {
// mission demo [status] | demo play <name> | demo skip  (mission_door.cpp; area lp1:demo)
Json DemoCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(1));
    if (sub.empty() || sub == "status") return Lp1DemoJson();
    Job j;
    j.agent = agent;
    j.area = "lp1:demo";
    j.kind = "mission";
    for (size_t i = 0; i < args.size(); i++) { if (i) j.target += " "; j.target += args[i]; }
    if (sub == "play") {
        std::string n = arg(2);
        for (size_t i = 3; i < args.size(); i++) n += ";" + args[i];
        std::string who = "door " + agent;
        j.apply = [n, who](Applied& a, std::string* why) -> Step {
            if (!Lp1DemoPlayList(n.c_str(), who.c_str())) {
                std::lock_guard<std::mutex> l(g_m);
                *why = g_lastWhy.empty() ? "not started" : g_lastWhy;
                return Step::Failed;
            }
            a.oldv = "-"; a.newv = "playing " + n;
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "skip") {
        std::string who = "door " + agent;
        j.apply = [who](Applied& a, std::string*) -> Step { Lp1DemoSkip(who.c_str()); a.oldv = "-"; a.newv = "skipped"; a.watchSeconds = 0; return Step::Done; };
    } else if (sub == "nointro") {   // Runner 2026-11-28: the next LP1 stage load plays no opening demos (one shot)
        j.apply = [](Applied& a, std::string*) -> Step {
            std::lock_guard<std::mutex> l(g_m);
            a.oldv = g_noIntroUntil > 0 ? "pending" : "-";
            g_noIntroUntil = NowS() + 120.0;
            a.newv = "the next LP1 stage load plays no opening demos (one shot, 120 s)";
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else {
        Json e = Json::Object();
        e["ok"] = false;
        e["error"] = "mission demo [status] | demo play <name> | demo skip | demo nointro";
        return e;
    }
    return Submit(j);
}
}  // namespace door
