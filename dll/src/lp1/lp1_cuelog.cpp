// Cue log for LP1 stages (Sound, 2026-11-24): what our build actually plays, as door events, so a tour's cue list can
// be diffed against real LP1's (work\lp1ref\cues.py; LP1 side: lp1door.cpp lp1_music / lp1_music_res /
// lp1_music_fade / lp1_se_req / lp1_radio_voice). Notes: notes\engine\sound.md "Cue lists (Sound)".
//
//   * SE: every sSound SE request 0x00577010 (thiscall sSound, rSoundRequest* res, request, owner, 0, unit;
//     RET 0x14; nobody else hooks it) -> door event "cue_se" {path, request}, one per (bank, request) per 0.25 s
//     (LP1's lp1_se_req uses the same rule).
//   * Music: the stream request 0x005778F0 is ui_music.cpp's hook, so instead the stream voices are polled every
//     game update (sSound +0x27020 + i * 0x800, count +0x3CEEC; +0x10 state, +0x14 status, +0x20 request, +0x78
//     level, +0x4E8 the owner rSoundStreamRequest, path at +4): "cue_stream" {path, request, level} when a voice
//     starts playing, "cue_stream_end" {path, request, seconds} when it ends, "cue_stream_level" when its level moved
//     by more than 0.15 since the last report (fades, level zones).
// Switch: [LP1Test] CueLog=1 (default 1; door events only, nothing changes in the game).
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include <cstdint>
#include <intrin.h>   // Tracer 2026-11-29: _AddressOfReturnAddress
#include <cstdio>
#include <map>
#include <mutex>
#include <string>

namespace door { void ProbeEvent(const char* kind, const Json& data); }   // door/probe.cpp (Sound 2026-11-24)
using door::Json;

namespace {

BYTE** const kSound = (BYTE**)0x0185289C;    // sPlanet2Sound*
constexpr uint32_t kVoices = 0x27020, kVoiceSize = 0x800, kVoiceCount = 0x3CEEC;
bool g_on = false;

double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
bool CopyPath(const BYTE* res, char* b) {
    __try { memcpy(b, res + 4, 64); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
std::string Path(const BYTE* res) {
    char b[65] = {0};
    if (!res) return "";
    if (!CopyPath(res, b)) return "?";
    b[64] = 0;
    return b;
}

// ---------------------------------------------------------------- SE requests
using SePlay_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5);
SePlay_t oSePlay = nullptr;
std::mutex g_seLock;
std::map<std::string, double> g_seLast;
void __fastcall hkSePlay(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5) {
    { void TracerNoteCaller(void*); TracerNoteCaller(_AddressOfReturnAddress()); }   // Tracer 2026-11-29: exact caller for door `who` (dev/tracer.cpp)
    // Sound6 2026-11-26: LP2 class banks LP1's motion SEs replace (lp1_unitsfx.cpp); Sound10: + the request number
    bool Lp1UnitSfxDropReq(const BYTE* res, int req, bool at);
    if (res && Lp1UnitSfxDropReq(res, req, false)) return;
    if (g_on && Lp1MissionOn() && res) {
        std::string p = Path(res);
        char k[96];
        _snprintf_s(k, _TRUNCATE, "%s#%d", p.c_str(), req);
        bool ev = false;
        {
            std::lock_guard<std::mutex> l(g_seLock);
            double now = Now();
            double& t = g_seLast[k];
            if (now - t > 0.25) { t = now; ev = true; }
        }
        if (ev) {
            Json j = Json::Object();
            j["path"] = p;
            j["request"] = req;
            door::ProbeEvent("cue_se", j);
        }
    }
    oSePlay(snd, edx, res, req, owner, a4, a5);
}

// Sound 2026-11-24: the positional SE request 0x00577060 (res, request, owner, const float pos[4], a, b; RET 0x18):
// "cue_se" with sub 1, as LP1's 0x0047D070 (doors, roof pieces: lp1_doorsfx.cpp, lp1_objsfx.cpp; LP2's own users too)
// Sound13 2026-12-09: LP1's shut-out volume zones (s223's 6; LP1 sSeGenerator 0x00697EC0) are converted into the
// stage's WALL seg (work\lp1-port\lp1_sound_amb.py wall_seg). LP2 applies a wall seg per voice through the voice's
// update callback (queueSe argument 8 = SePlayAt a5 / SeAttach a6): 0x0082D360 -> 0x0082D270 -> factor 0x00F506E0.
// LP2's own unit SEs pass the global 0x01852898 (0x0082D360 while walls are on; sPlanet2Sound::vfunc_06 clears it while
// the camera runs a cut-scene or SeWall_Off_Flag is set); ours (lp1_unitsfx / objsfx / wp03 ...) passed 0, so the walls
// never touched an LP1 sound. On LP1 stages a request without a callback gets the global one. [LP1Test] SoundWalls=1.
bool g_walls = true;
volatile bool g_lp1Stage = false;   // set every game update (Lp1CueLogFrame)
int Lp1SeWallCbImpl(int cb) {
    if (cb || !g_walls || !g_lp1Stage) return cb;
    return *(volatile int*)0x01852898;
}
using SePlayAt_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6);
SePlayAt_t oSePlayAt = nullptr;
void __fastcall hkSePlayAt(BYTE* snd, void* edx, BYTE* res, int req, int owner, const float* pos, int a5, int a6) {
    { void TracerNoteCaller(void*); TracerNoteCaller(_AddressOfReturnAddress()); }   // Tracer 2026-11-29: exact caller for door `who` (dev/tracer.cpp)
    void Lp1SoundLoopNoteRequest(const void* res, int req);   // Loop 2026-11-29: lp1_soundloop.cpp (a fresh request of a bank)
    if (res) Lp1SoundLoopNoteRequest(res, req);
    // Sound 2026-11-24: LP2 sounds LP1 replaces on its stages (not logged: lp1_objsfx.cpp: LP2's own uOm8601 request 80)
    bool Lp1ObjSfxSubst(const BYTE* res, int req, const float* pos);
    if (res && Lp1ObjSfxSubst(res, req, pos)) return;
    bool Lp1UnitSfxDropReq(const BYTE* res, int req, bool at);   // Sound6 2026-11-26 (lp1_unitsfx.cpp); Sound10: + request
    if (res && Lp1UnitSfxDropReq(res, req, true)) return;
    bool Lp1UnitSfxSubst(const BYTE* res, int req, const float* pos);   // Sound7 2026-11-26: LP2 requests LP1's replace (lp1_unitsfx.cpp)
    if (res && Lp1UnitSfxSubst(res, req, pos)) return;
    if (g_on && Lp1MissionOn() && res) {
        std::string p = Path(res);
        char k[96];
        _snprintf_s(k, _TRUNCATE, "%s#%d@", p.c_str(), req);
        bool ev = false;
        {
            std::lock_guard<std::mutex> l(g_seLock);
            double now = Now();
            double& t = g_seLast[k];
            if (now - t > 1.0) { t = now; ev = true; }   // one per bank + request per second (LP1's lp1_se_req sub 1 rule)
        }
        if (ev) {
            Json j = Json::Object();
            j["path"] = p;
            j["request"] = req;
            j["sub"] = 1;
            door::ProbeEvent("cue_se", j);
        }
    }
    a5 = Lp1SeWallCbImpl(a5);   // Sound13 2026-12-09: LP1 shut-out zones (below)
    oSePlayAt(snd, edx, res, req, owner, pos, a5, a6);
}

// ---------------------------------------------------------------- stream voices
struct Voice { BYTE* res = nullptr; int req = -1; double t0 = 0; float level = -1, reported = -1; bool on = false; std::string path; };
Voice g_v[16];
struct Raw { bool on; BYTE* res; int req; float lv; };
bool ReadVoice(BYTE* snd, uint32_t i, Raw* r) {
    __try {
        BYTE* v = snd + kVoices + i * kVoiceSize;
        uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
        r->on = (st != 0 && ss != 2) || ss == 1 || ss == 5;   // as lp1_voice.cpp's CollectL1
        r->res = *(BYTE**)(v + 0x4E8);
        r->req = *(int*)(v + 0x20);
        r->lv = *(float*)(v + 0x78);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
BYTE* SoundPtr(uint32_t* n) {
    __try { BYTE* s = *kSound; *n = s ? *(uint32_t*)(s + kVoiceCount) : 0; return s; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
void PollStreams() {
    uint32_t n = 0;
    BYTE* snd = SoundPtr(&n);
    if (!snd) return;
    if (n > 16) n = 16;
    double now = Now();
    for (uint32_t i = 0; i < 16; i++) {
        Raw r{false, nullptr, -1, 0.f};
        if (i < n && !ReadVoice(snd, i, &r)) r.on = false;
        bool on = r.on;
        BYTE* res = r.res;
        int req = r.req;
        float lv = r.lv;
        if (on && !res) on = false;
        Voice& g = g_v[i];
        if (g.on && (!on || res != g.res || req != g.req)) {
            Json j = Json::Object();
            j["path"] = g.path;
            j["request"] = g.req;
            j["seconds"] = (double)(int)((now - g.t0) * 100.0) / 100.0;
            j["voice"] = (int)i;
            door::ProbeEvent("cue_stream_end", j);
            g.on = false;
        }
        if (on && !g.on) {
            g.on = true; g.res = res; g.req = req; g.t0 = now; g.level = lv; g.reported = lv; g.path = Path(res);
            Json j = Json::Object();
            j["path"] = g.path;
            j["request"] = req;
            j["level"] = (double)(int)(lv * 100.f) / 100.0;
            j["voice"] = (int)i;
            door::ProbeEvent("cue_stream", j);
        } else if (on) {
            g.level = lv;
            if (lv - g.reported > 0.15f || g.reported - lv > 0.15f) {
                g.reported = lv;
                Json j = Json::Object();
                j["path"] = g.path;
                j["request"] = req;
                j["level"] = (double)(int)(lv * 100.f) / 100.0;
                j["voice"] = (int)i;
                door::ProbeEvent("cue_stream_level", j);
            }
        }
    }
}

// ---------------------------------------------------------------- SE voices of our LP1 packages (ambience beds, zone
// SEs LP2's own generator starts without passing 0x00577010): 128 x 0x4E0 at sSound +0x20, +0x10 state, +0x14 status,
// +0x4D0 the rSoundPackage (path at +4). "cue_sev" {path} when a voice of an lpc\ package starts, "cue_sev_end".
struct SeV { BYTE* pkg = nullptr; bool on = false; double t0 = 0; std::string path; };
SeV g_sev[128];
std::map<std::string, double> g_sevLast;   // LP2 packages: last event time
bool ReadSeVoice(BYTE* snd, uint32_t i, bool* on, BYTE** pkg) {
    __try {
        BYTE* v = snd + 0x20 + i * 0x4E0;
        uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
        *on = (st != 0 && ss != 2) || ss == 1 || ss == 5;
        *pkg = *(BYTE**)(v + 0x4D0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void PollSeVoices() {
    uint32_t n = 0;
    BYTE* snd = SoundPtr(&n);
    if (!snd) return;
    double now = Now();
    for (uint32_t i = 0; i < 128; i++) {
        bool on = false;
        BYTE* pkg = nullptr;
        if (!ReadSeVoice(snd, i, &on, &pkg)) on = false;
        if (on && !pkg) on = false;
        SeV& g = g_sev[i];
        if (g.on && (!on || pkg != g.pkg)) {
            if (!g.path.empty() && _strnicmp(g.path.c_str(), "lpc\\", 4) == 0) {   // ends: our LP1 packages only
                Json j = Json::Object();
                j["path"] = g.path;
                j["seconds"] = (double)(int)((now - g.t0) * 100.0) / 100.0;
                door::ProbeEvent("cue_sev_end", j);
            }
            g.on = false;
        }
        if (on && !g.on) {
            g.on = true; g.pkg = pkg; g.t0 = now;
            std::string p = Path(pkg);
            // lpc\ packages (our LP1 banks, ambience): every start; LP2's own banks (units, footsteps, weapons):
            // one event per package per 2 s, so the cue list shows which banks play (m01-AU07..AU10)
            bool lp1 = _strnicmp(p.c_str(), "lpc\\", 4) == 0;
            bool voice = p.find("\\voice\\") != std::string::npos && p.find("\\voice\\sound\\") == std::string::npos;   // positional LP1 banks (lp1_se3d.py) count
            g.path.clear();
            if (lp1 && !voice) g.path = p;
            else if (!lp1 && !p.empty() && p != "?") {
                double& last = g_sevLast[p];
                if (now - last > 2.0) { last = now; g.path = p; }
            }
            if (!g.path.empty()) {
                Json j = Json::Object();
                j["path"] = g.path;
                door::ProbeEvent("cue_sev", j);
            }
        }
    }
}

}  // namespace

int Lp1SeWallCb(int cb) { return Lp1SeWallCbImpl(cb); }   // Sound13: also lp1_unitsfx.cpp hkSeAttach

void Lp1CueLogInstall() {
    g_walls = GetPrivateProfileIntW(L"LP1Test", L"SoundWalls", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"CueLog", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    // the positional request hook also carries lp1_objsfx.cpp's LP2-sound filter, so it goes in with CueLog=0 too
    bool at = HookCode((void*)0x00577060, (void*)hkSePlayAt, (void**)&oSePlayAt, "sSound SE request at a position 0x00577060 (cue log + LP1 object sounds, Sound)");
    // Sound10 2026-11-29: the plain request hook carries lp1_unitsfx's LP2-bank drop too (player voice, HM_COMMON ...),
    // so it goes in with CueLog=0 as well (hkSePlay logs only when g_on)
    bool ok = HookCode((void*)0x00577010, (void*)hkSePlay, (void**)&oSePlay, "sSound SE request 0x00577010 (cue log + LP2 bank drops, Sound)") && at;
    if (!g_on) { Log("lp1 cue log: off ([LP1Test] CueLog=0; the SE hooks stay for the LP2 bank drops%s)", ok ? "" : ", FAILED"); return; }
    Log("lp1 cue log: on (door events cue_se%s / cue_stream / cue_stream_end / cue_stream_level / cue_sev)", ok ? "" : " FAILED");
}
// every game update (lp1_voice.cpp Lp1VoiceFrame)
void Lp1CueLogFrame() {
    g_lp1Stage = Lp1MissionOn() && !Lp1MissionStage().empty();   // Sound13: wall callback gate
    if (g_on && Lp1MissionOn()) { PollStreams(); PollSeVoices(); }
    void Lp1SoundLoopFrame();   // Loop 2026-11-29: our LP1 SEs never outlive their wave (lp1_soundloop.cpp)
    if (Lp1MissionOn()) Lp1SoundLoopFrame();
}
