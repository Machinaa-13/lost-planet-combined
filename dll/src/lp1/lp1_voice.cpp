// LP1 radio voices and scripted audio cues for LP1 missions in LP2 (Chime, 2026-11-02). Header: lp1_voice.h.
// Notes: notes\lp1-missions.md "Voices and audio cues (Chime, 2026-11-02)", notes\engine\sound.md "SE requests".
//
// What LP1 does (LostPlanetDX10.exe):
//   * uIdMessage00 (the radio window) holds 13 SE banks soundN\se\RV\RV_xxxx (one per mission part, 0x0095BFF0). When
//     a radio message opens it looks the message number up in its mission's table {message, request, closeKind}
//     (0x0095C910, tables 0x00CBCC78 ..) and plays that request (0x0068BEC0); when the line has ended it plays
//     request 4 (a click, 0x0095C310); when the window closes request 1 (closeKind 0) or 3 (0x0095C4E0). Messages
//     without a table entry are silent. Many entries point at a silent 0.16 s wave (lines LP1 never recorded).
//   * Music: FUN_00690FC0(slot, BGM number) on LP1's BGM manager (0x00CD39B0). The stage start table 0x00C706B8
//     (cScr load 0x009CC020 -> 0x00691EE0) gives s104 BGM00002 (done by lp1_sound.py's autostart), none for s111 /
//     s223 (their seg zones start music: done by lp1_sound.py). Code starts: uAk00-family state 5 / 0x10 (0x00734500,
//     0x00734C90: "appears") -> BGM 5 on slot 2 (s104's BGM00005), cThinkEmAk10 event command 0xF -> BGM 7 (s223's
//     BGM00007), result screen (0x006918A0) -> BGM 0x36 (results theme). Event ops: 0x1B quake SE (EF_QUAKE request
//     0), 0x1C music fade (slot, frames), 0x18 shot effect + WP_COMMON SE.
// What we do (LP2 side, notes\engine\sound.md "SE requests (Chime)"):
//   * banks: lp1_voice.py turned each RV bank into an LP2 rSoundPackage + rSoundRequest (lpc\voice\RV_xxxx), built
//     on LP2's own radio request (aArea_1_08 RV_aArea_1_08 #0x14: 2D, -1200 cents like LP1). We load the package,
//     then the request (getResource 0x0049FE10, flag 1; the request's own package lookup ORs in 0x80 and finds ours
//     in the cache), and keep one reference each for the session.
//   * play: sSound SE request 0x00577010 (thiscall sSound, res, request, owner, 0, 0; RET 0x14), the call LP2's own
//     SE wrapper 0x00832F00 makes; stop: 0x005776E0 (res, request, owner, 1; RET 0x10). Music: the stream request
//     0x005778F0 (Chorus) on the stage's STRQ (lpc\<stage>\sound\bgm) or our lpc\voice\cues.stq.
//   * sync: mission.cpp queues subtitle pages (one message after the other). Lp1VoiceOnShow mirrors that queue with
//     the same page times (page_seconds.txt, from the same MSG1 decode), so each line starts when its first page
//     shows, even when it waited behind another message.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_voice.h"
#include "lp1_ak10.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: LP2 locks left held by a fault in a guarded sound call
#include "lp1_demo.h"   // Sound 2026-11-24: Lp1DemoBusy (OpeningHush)   // lead 2026-11-03: Lp1Ak10Active (the real uAk10 plays its own music)
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <vector>

using door::Json;
namespace door { void ProbeEvent(const char* kind, const Json& data); }   // door/probe.cpp (Sound 2026-11-24)
void Lp1CueLogFrame();                                                     // lp1_cuelog.cpp (Sound 2026-11-24)

namespace {

// Cine2 2026-11-06: the Action Report takes LP1's clear (same keys as mission.cpp's ReportTakesClear, which is local there)
bool ReportTakesClear() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    return GetPrivateProfileIntW(L"UI", L"NewMenus", 1, ini.c_str()) && GetPrivateProfileIntW(L"UI", L"NewPause", 1, ini.c_str()) &&
           GetPrivateProfileIntW(L"UI", L"ActionReport", 1, ini.c_str());
}

typedef unsigned char u8;

// ---------------------------------------------------------------- LP2
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound* (as ui_music.cpp)
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kSreqDti = (BYTE*)0x018E19F0;            // rSoundRequest::DTI
BYTE* const kSpacDti = (BYTE*)0x018E241C;            // rSoundPackage::DTI
BYTE* const kStrqDti = (BYTE*)0x018E19D0;            // rSoundStreamRequest::DTI
constexpr DWORD kPlanetMain = 0x018D08AC, kPlanetUnit = 0x018D0CD0;
constexpr int kEnemySetFlag = 0x14680;               // sPlanetMain: woken ObjSet groups (mission.cpp)
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(BYTE* res);
using SePlay_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a4, int a5);    // RET 0x14
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);          // RET 0x10
using Stream_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a, int b);      // RET 0x14
const GetResource_t GetResource = (GetResource_t)0x0049FE10;
const Release_t Release = (Release_t)0x0049D2F0;
const SePlay_t SePlay = (SePlay_t)0x00577010;
const SeStop_t SeStop = (SeStop_t)0x005776E0;
const Stream_t StreamRequest = (Stream_t)0x005778F0;
// stream voices (Chorus): count +0x3CEEC, voice i at +0x27020 + i*0x800; +0x10 state, +0x14 status, +0x20 request,
// +0xC8 delay, +0x4E8 stream request
constexpr uint32_t kVoices = 0x27020, kVoiceSize = 0x800, kVoiceCount = 0x3CEEC;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)
bool NativeFile(const std::string& rel) {
    std::wstring w(rel.begin(), rel.end());
    DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
BYTE* RawGetResource(BYTE* dti, const char* path) {
    Lp2LockSnap lp2snap97;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        return sr ? GetResource(sr, nullptr, dti, path, 1) : nullptr;   // flag 1: load our loose file now
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap97, "lp1_voice.cpp:97")) { Log("lp1 voice: getResource fault %08X (%s)", GetExceptionCode(), path); return nullptr; }
}
BYTE* LoadRes(BYTE* dti, const std::string& path, const char* ext) {
    // LP2 makes a resource file it can't open a fatal error ("Failed open file"): check first
    if (!NativeFile(path + ext)) { Log("lp1 voice: %s%s missing (run work\\lp1-port\\lp1_voice.py; relink the copy)", path.c_str(), ext); return nullptr; }
    return RawGetResource(dti, path.c_str());
}
// Hang 2026-11-25: LP2's sound calls hold the sSound queue lock and the sResource lock; a fault inside them (addRef
// DebugBreak()s on a freed request) must give those back, or the next sound job freezes the game (lp2_locks.h)
bool SafeSePlay(BYTE* res, int req) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s || !res) return false; SePlay(s, nullptr, res, req, -1, 0, 0); return true; }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice SE play"); return false; }
}
bool SafeSeStop(BYTE* res, int req) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s || !res) return false; SeStop(s, nullptr, res, req, -1, 1); return true; }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice SE stop"); return false; }
}
bool SafeStream(BYTE* res, int req) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s || !res) return false; StreamRequest(s, nullptr, res, req, -1, 0, 0); return true; }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice stream request"); return false; }
}
bool StreamPlaying(BYTE* res, int req) {   // a stream voice of this request is busy (start requests only)
    __try {
        BYTE* snd = *kSound;
        if (!snd || !res) return false;
        uint32_t n = *(uint32_t*)(snd + kVoiceCount);
        if (n > 16) n = 16;
        for (uint32_t i = 0; i < n; i++) {
            BYTE* v = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
            bool busy = (st != 0 && ss != 2) || ss == 1 || ss == 5 || *(float*)(v + 0xC8) > 0.f;
            if (busy && *(BYTE**)(v + 0x4E8) == res && *(int*)(v + 0x20) == req) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

int ListStreams(char out[][128], int max) {   // busy stream voices: "path#request (state/status)"
    int k = 0;
    __try {
        BYTE* snd = *kSound;
        uint32_t n = snd ? *(uint32_t*)(snd + kVoiceCount) : 0;
        if (n > 16) n = 16;
        for (uint32_t i = 0; i < n && k < max; i++) {
            BYTE* v = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
            if (!((st != 0 && ss != 2) || ss == 1 || ss == 5)) continue;
            BYTE* r = *(BYTE**)(v + 0x4E8);
            char p[80] = "?";
            if (r) strncpy_s(p, (const char*)(r + 4), _TRUNCATE);
            _snprintf_s(out[k++], 128, _TRUNCATE, "%s#%d (%u/%u)", p, *(int*)(v + 0x20), st, ss);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return k;
}

// ---------------------------------------------------------------- data (lpc\voice\*.txt from lp1_voice.py)
struct Row { std::string part, stages, bank, text; int mission = -1, msg = -1, request = -1, close = 1; float voice = 0, pages = 0; bool voiced = false; };
std::vector<Row> g_rows;
std::map<int, float> g_pageSec;                       // msg_eng_02 message -> subtitle seconds
struct Track { int bgm, request, k; };
std::map<std::string, std::vector<Track>> g_music;    // stage -> LP1 tracks of lpc\<stage>\sound\bgm.stq
bool g_on = true, g_init = false;

std::vector<std::string> Split(const std::string& s, char c) {
    std::vector<std::string> o;
    size_t a = 0;
    for (;;) { size_t b = s.find(c, a); o.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
    return o;
}
template <class F> int ReadLines(const char* rel, F f) {
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\voice\\" + std::wstring(rel, rel + strlen(rel));
    FILE* fp = _wfopen(p.c_str(), L"rb");
    if (!fp) return -1;
    char line[1024];
    int n = 0;
    while (fgets(line, sizeof(line), fp)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.empty() || s[0] == '#') continue;
        f(Split(s, '\t'));
        n++;
    }
    fclose(fp);
    return n;
}
void LoadTables() {
    g_rows.clear(); g_pageSec.clear(); g_music.clear();
    int a = ReadLines("voice_table.txt", [](const std::vector<std::string>& c) {
        if (c.size() < 10) return;
        Row r;
        r.part = c[0]; r.mission = atoi(c[1].c_str()); r.stages = c[2]; r.msg = atoi(c[3].c_str()); r.bank = c[4];
        r.request = atoi(c[5].c_str()); r.voice = (float)atof(c[6].c_str()); r.voiced = c[7] == "1";
        r.close = atoi(c[8].c_str()); r.pages = (float)atof(c[9].c_str()); if (c.size() > 10) r.text = c[10];
        g_rows.push_back(r);
    });
    int b = ReadLines("page_seconds.txt", [](const std::vector<std::string>& c) { if (c.size() >= 2) g_pageSec[atoi(c[0].c_str())] = (float)atof(c[1].c_str()); });
    int m = ReadLines("stage_music.txt", [](const std::vector<std::string>& c) {
        if (c.size() >= 4) g_music[c[0]].push_back(Track{atoi(c[1].c_str()), atoi(c[2].c_str()), atoi(c[3].c_str())});
    });
    Log("lp1 voice: %d voice rows, %d message times, %d stage music rows (lpc\\voice)%s", a, b, m,
        a < 0 ? ": voice_table.txt missing (run work\\lp1-port\\lp1_voice.py): voices off" : "");
}

// ---------------------------------------------------------------- banks
struct Bank { BYTE* spc = nullptr; BYTE* srq = nullptr; bool tried = false; };
std::map<std::string, Bank> g_banks;
Bank* GetBank(const std::string& name) {
    Bank& b = g_banks[name];
    if (!b.tried) {
        b.tried = true;
        std::string path = "lpc\\voice\\" + name;
        b.spc = LoadRes(kSpacDti, path, ".spc");   // the package first: the request's own lookup is cache-only (0x80)
        if (b.spc) b.srq = LoadRes(kSreqDti, path, ".srq");
        Log("lp1 voice: bank %s %s (package %p, request %p)", name.c_str(), b.srq ? "ok" : "FAILED", b.spc, b.srq);
    }
    return b.srq ? &b : nullptr;
}
BYTE* g_cues = nullptr; bool g_cuesTried = false;
BYTE* Cues() {
    if (!g_cuesTried) {
        g_cuesTried = true;
        if (NativeFile("lpc\\voice\\BGM00036.sngw")) g_cues = LoadRes(kStrqDti, "lpc\\voice\\cues", ".stq");
        Log("lp1 voice: cue stream request lpc\\voice\\cues %s", g_cues ? "ok" : "FAILED");
    }
    return g_cues;
}

// ---------------------------------------------------------------- state
std::string g_stage;            // the LP1 stage our per-stage state belongs to
int g_mission = -1;
BYTE* g_stageStrq = nullptr;    // our reference on lpc\<stage>\sound\bgm (released on stage change)
bool g_stageStrqTried = false;
struct Item { int kind, no; const Row* row; double start, total, voiceEnd = 0; int step = 0; bool direct = false;
              double click4 = 0, click4b = 0;   // Sound 2026-11-24: LP1's request-4 clicks (Tick)
              bool deferred = false; };          // Sound8 2026-11-28: started while the radio window was frozen (no voice)
std::deque<Item> g_items;       // mirrors mission.cpp's subtitle queue
double g_queueEnd = 0;
struct Line { BYTE* res = nullptr; int req = -1; double until = 0; std::string what; } g_line;
std::deque<std::string> g_events;   // last 30, for the door
int g_spoken = 0, g_clicks = 0, g_cueCount = 0;
// stage cues
bool g_bossSeen = false, g_bossDown = false, g_clearSeen = false;
bool g_ak10Music = false;         // s223: BGM00007 started for uAk10
double g_resultsAt = 0;          // the results theme waits for a running fade (or it would fade too)
bool g_resultsArmed = false;      // Cine2 2026-11-06: mission clear seen; the theme starts when the Action Report opens
std::set<u8*> g_ak00Engaged;
std::set<u8*> g_bgm5Owners;       // Sound 2026-11-24: uAk00 that played BGM 5 (their death fades it, LP1 0x0072DBA0)
bool g_openingHush = false;      // Sound 2026-11-24: OpeningHush (s223 opening demos)
double g_stageT0 = 0;
double g_nextUnitScan = 0;
// Sound8 2026-11-28: LP1's radio window is frozen while a puppet demo runs. cEventExecPuppetDemo::update 0x009A1910 sets
// sPlanetMain +0x103B4 bit 0x200000 from its first update (the request, before its fade out and s223's 120-unit wait)
// to its end (state 6, after the fade back in); uIdMessage00::vfunc_14 0x0095C2D0 returns false then, so
// uIdMessage00::vfunc_15_update (voices, the request-4 click, the close click) doesn't run. sMessage itself goes on
// (its gate is +0x103B0 & 0x4080000): messages still start and end, unheard. vfunc_14 keeps latching the newest
// message that starts (+0x30 / +0x32), and when the window runs again it plays that voice (late), then clicks the
// close if no message is up any more (+0x28: the window was open). s223 message 6 (h14, 0.07 s before 13/13 starts
// d22x01) therefore has no click 4 in LP1, message 9 (during d22x01) is never heard, message 8 (at its end) speaks
// 1.0 s after it is shown (the fade back in).
bool g_radioFrozen = false;
const Row* g_latched = nullptr;   // the newest message that started frozen (its voice plays at the thaw)
double g_latchedStart = 0;
const Row* g_closeRow = nullptr;  // a close click that fell into the freeze
bool RadioFrozen() { return Lp1DemoBusy(); }

void Event(const char* fmt, ...) {
    char b[400];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    Log("lp1 voice: %s", b);
    { Json j = Json::Object(); j["text"] = std::string(b); door::ProbeEvent("lp1_audio", j); }   // Sound 2026-11-24: cue lists
    g_events.push_back(b);
    while (g_events.size() > 30) g_events.pop_front();
}

bool InList(const std::string& list, const std::string& st) {
    if (list == "*") return true;
    for (auto& s : Split(list, ',')) if (s == st) return true;
    return false;
}
const Row* FindRow(int kind, int no) {
    if (kind != 2 && kind != 33) return nullptr;   // the radio file (msg_eng_02), as mission.cpp's MSG_FILE_FOR_KIND
    int m = Lp1MissionNumber();
    std::string st = Lp1MissionStage();
    for (auto& r : g_rows) if (r.mission == m && r.msg == no && InList(r.stages, st)) return &r;
    return nullptr;
}
// Sound 2026-11-24: page_seconds.txt sums the wait codes at n / 30 s; LP1 shows a page n / 60 s (mission.cpp)
float PageSeconds(int no) { auto it = g_pageSec.find(no); return (it == g_pageSec.end() ? 6.f : it->second) * Lp1RadioPageScale(); }

void StopLine() {
    if (g_line.res) SafeSeStop(g_line.res, g_line.req);
    g_line = Line();
}
bool StartLine(const Row* r, double now) {
    Bank* b = GetBank(r->bank);
    if (!b) return false;
    StopLine();
    if (!r->voiced) { Event("%s message %d: LP1 has no voice for it (silent placeholder)", r->part.c_str(), r->msg); return true; }
    if (!SafeSePlay(b->srq, r->request)) { Event("%s message %d: SE request FAILED", r->part.c_str(), r->msg); return false; }
    g_line.res = b->srq; g_line.req = r->request; g_line.until = now + r->voice;
    char w[96]; _snprintf_s(w, _TRUNCATE, "%s #%d (msg %d)", r->bank.c_str(), r->request, r->msg); g_line.what = w;
    g_spoken++;
    Event("speak %s message %d: %s request %d, %.2f s \"%s\"", r->part.c_str(), r->msg, r->bank.c_str(), r->request, r->voice, r->text.c_str());
    return true;
}
void Click(const Row* r, int req) {
    // Sound 2026-11-24: LP1's radio clicks come from uIdMessage00::vfunc_15_update, which only clicks while sMessage
    // shows the window; sMessage stops updating under a demo (sPlanetMain +0x103B0 & 0x4080000): s223 message 6 (zone
    // with 13/12, d22x01 1.1 s later) has its voice but no click in LP1
    if (RadioFrozen()) {   // Sound8 2026-11-28: from the demo's request to the end of its fade back in (LP1 +0x103B4 0x200000)
        if (req != 4) g_closeRow = r;
        Event("click %d skipped: a cut-scene runs (LP1's radio window doesn't update from a demo's request to its fade back in)", req);
        return;
    }
    Bank* b = GetBank(r->bank);
    if (b && SafeSePlay(b->srq, req)) g_clicks++;
}

void ReleaseStage() {
    Lp2LockSnap snap;
    if (g_stageStrq) { __try { Release(g_stageStrq); } __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice release"); } }
    g_stageStrq = nullptr;
    g_stageStrqTried = false;
}
BYTE* StageStrq() {
    if (!g_stageStrqTried && !g_stage.empty()) {
        g_stageStrqTried = true;
        std::string p = "lpc\\" + g_stage + "\\sound\\bgm";
        g_stageStrq = LoadRes(kStrqDti, p, ".stq");   // the area loaded it through the redirect: a cache hit
    }
    return g_stageStrq;
}

extern int g_fadeN;                       // music fades (below)
void LoadZones(const std::string& st);    // LP1 music start zones (below)
unsigned g_exits = ~0u;                   // AreaExitCount at our last stage set-up: a reload of the same stage counts too
void OnStage(const std::string& st, double now) {
    if (st == g_stage && Lp1MissionNumber() == g_mission && AreaExitCount() == g_exits) return;
    g_exits = AreaExitCount();
    if (!g_stage.empty()) Event("stage %s gone: line stopped, %d queued item(s) dropped", g_stage.c_str(), (int)g_items.size());
    StopLine();
    g_items.clear();
    g_latched = nullptr; g_closeRow = nullptr; g_radioFrozen = false;   // Sound8 2026-11-28
    g_queueEnd = 0;
    ReleaseStage();
    g_stage = st;
    g_mission = Lp1MissionNumber();
    g_bossSeen = g_bossDown = g_clearSeen = false;
    g_ak00Engaged.clear();
    g_bgm5Owners.clear();
    g_ak10Music = false;
    g_fadeN = 0;
    g_resultsAt = 0;
    g_resultsArmed = false;   // Cine2 2026-11-06
    LoadZones(st);
    g_openingHush = true;   // Sound 2026-11-24 (OpeningHush)
    g_stageT0 = now;
    if (st.empty()) return;
    for (auto& r : g_rows)   // preload this mission's bank so the first line doesn't wait for the disk
        if (r.mission == g_mission && InList(r.stages, st)) { GetBank(r.bank); break; }
    Event("stage %s (mission %d)", st.c_str(), g_mission);
}

// ---------------------------------------------------------------- music fades (our own, per stream voice)
// A stream request's fade / stop sections only reach voices their OWN request started (match mode 0: a voice whose
// play section had mode 0, which every LP1 track's has, is matched by its owner STRQ; mode 2 "any" never applies
// to it: 0x0057B680 / 0x0057AD10). And the game's timed fade-all (+0x42ACC, 0x00833D80) also releases the area's
// kept stream requests at its end. So we fade the LP1 voices ourselves with the calls fade-all makes per voice:
// sPlanet2Sound vtable slot 11 (res, voice +0x1C, voice +0x24, float level 0..1; RET 0x10) every frame, then the
// stream stop 0x00577D80 (res, voice +0x1C, voice +0x24, 1; RET 0x10). Voice +0x2C = its first group ('L1' = LP1
// track), +0x78 = its level.
using VoiceLevel_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int a, int b, float level);
using StreamStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int a, int b, int flag);
const StreamStop_t StreamStop = (StreamStop_t)0x00577D80;
constexpr int kGroupL1 = 0x4C31;
struct FadeVoice { BYTE* res; int a, b; float start; };
FadeVoice g_fade[16];
int g_fadeN = 0;
double g_fadeT0 = 0, g_fadeLen = 0;
int CollectL1(FadeVoice* out, int max, BYTE* except, int onlyReq = -1) {
    int k = 0;
    __try {
        BYTE* snd = *kSound;
        uint32_t n = snd ? *(uint32_t*)(snd + kVoiceCount) : 0;
        if (n > 16) n = 16;
        for (uint32_t i = 0; i < n && k < max; i++) {
            BYTE* v = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
            if (!((st != 0 && ss != 2) || ss == 1 || ss == 5)) continue;
            BYTE* r = *(BYTE**)(v + 0x4E8);
            if (!r || r == except || *(int*)(v + 0x2C) != kGroupL1) continue;
            if (onlyReq >= 0 && *(int*)(v + 0x20) != onlyReq) continue;   // Sound 2026-11-24: one track (FadeTrack)
            out[k++] = FadeVoice{r, *(int*)(v + 0x1C), *(int*)(v + 0x24), *(float*)(v + 0x78)};
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return k;
}
// Hang 2026-11-25: a fade keeps raw request pointers for its whole length, but the request is only alive while its
// voice holds it (+0x4E8): a voice that ends by itself under the fade (d22x01's soundtrack tail when uAk10's BGM 7
// cross-fades at "Wayne! Over here!") releases it, and LP2 frees it. The level / stop calls queue that request and
// addRef it (0x0049E450: DebugBreak on a refcount < 1) inside the sSound queue + sResource locks: the fault, caught
// here, left both locks held and the next frame hung (game\LP2u 20261125-142844, LP2s 142236 / 143808). So each
// call first checks the voice still plays that request, and a fault gives the locks back.
bool VoiceStillHolds(const FadeVoice& f) {
    __try {
        BYTE* snd = *kSound;
        uint32_t n = snd ? *(uint32_t*)(snd + kVoiceCount) : 0;
        if (n > 16) n = 16;
        for (uint32_t i = 0; i < n; i++) {
            BYTE* v = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
            if (!((st != 0 && ss != 2) || ss == 1 || ss == 5)) continue;
            if (*(BYTE**)(v + 0x4E8) == f.res && *(int*)(v + 0x1C) == f.a && *(int*)(v + 0x24) == f.b) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}
int g_fadeGone = 0;   // fade voices that ended by themselves (dropped, not touched)
void SafeVoiceLevel(const FadeVoice& f, float level) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (s) ((VoiceLevel_t)(*(void***)s)[11])(s, nullptr, f.res, f.a, f.b, level); }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice fade level"); }
}
void SafeVoiceStop(const FadeVoice& f) {
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (s) StreamStop(s, nullptr, f.res, f.a, f.b, 1); }
    __except (Lp2LockFilter(GetExceptionCode())) { Lp2LockHeal(snap, "lp1 voice stream stop"); }
}
int StartFade(float seconds, BYTE* except, double now) {
    g_fadeN = CollectL1(g_fade, 16, except);
    g_fadeT0 = now;
    g_fadeLen = seconds;
    if (seconds <= 0.f) { for (int i = 0; i < g_fadeN; i++) SafeVoiceStop(g_fade[i]); int n = g_fadeN; g_fadeN = 0; return n; }
    return g_fadeN;
}
// Sound 2026-11-24: fade only one LP1 track of this stage (LP1 fadeBgm on its slot); joins a running fade
bool FadeTrack(int bgmNo, float seconds, double now) {
    auto it = g_music.find(g_stage);
    if (it == g_music.end()) return false;
    for (auto& t : it->second) {
        if (t.bgm != bgmNo) continue;
        FadeVoice f[16];
        int k = CollectL1(f, 16, nullptr, t.request);
        if (!k) { Event("fade BGM%05d: not playing", bgmNo); return false; }
        if (g_fadeN) { for (int i = 0; i < k && g_fadeN < 16; i++) g_fade[g_fadeN++] = f[i]; }   // rides the running fade
        else { for (int i = 0; i < k; i++) g_fade[i] = f[i]; g_fadeN = k; g_fadeT0 = now; g_fadeLen = seconds; }
        Event("fade BGM%05d over %.1f s (%d voice(s))", bgmNo, seconds, k);
        return true;
    }
    return false;
}
void FadeTick(double now) {
    if (!g_fadeN) return;
    for (int i = 0; i < g_fadeN;) {   // Hang 2026-11-25: voices that ended under the fade are no longer ours to touch
        if (VoiceStillHolds(g_fade[i])) { i++; continue; }
        g_fadeGone++;
        Event("fade: a voice (request %p, %d/%d) ended by itself under the fade: dropped", g_fade[i].res, g_fade[i].a, g_fade[i].b);
        g_fade[i] = g_fade[--g_fadeN];
    }
    if (!g_fadeN) return;
    double k = g_fadeLen > 0 ? 1.0 - (now - g_fadeT0) / g_fadeLen : 0.0;
    if (k <= 0.0) { for (int i = 0; i < g_fadeN; i++) SafeVoiceStop(g_fade[i]); g_fadeN = 0; return; }
    for (int i = 0; i < g_fadeN; i++) SafeVoiceLevel(g_fade[i], (float)(g_fade[i].start * k));
}
bool FadeRunning() { return g_fadeN != 0; }

// ---------------------------------------------------------------- LP1 music start zones (lpc\<stage>\sound\bgm.seg)
// lp1_sound.py turned LP1's music zones into an LP2 SEG. LP2's generator doesn't start a second track while you are
// already inside another music zone (s111: the hive's BGM00020 zone lies inside the stage-wide BGM00008 one, and
// BGM00020 never started; tested). LP1 starts a zone's track when you enter it, on the current music slot (the old
// track goes: FUN_00690FC0). So we watch the start zones too: entering one whose track isn't playing starts it and
// fades the other LP1 tracks out over 1 s. Zones LP2 does run are seen as "already plays" and left alone.
struct MusicZone { int shape = 1; float pts[4][3] = {}; float h[4] = {}; int request = -1; bool inside = false; };
std::vector<MusicZone> g_zones;
void LoadZones(const std::string& st) {
    g_zones.clear();
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(st.begin(), st.end()) + L"\\sound\\bgm.seg";
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return;
    std::vector<unsigned char> d;
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(f);
    if (d.size() < 16 || memcmp(d.data(), "SEG\0", 4) != 0) return;
    unsigned nrec = *(unsigned short*)(d.data() + 6), rsz = *(unsigned short*)(d.data() + 10);
    if (rsz != 0x2C0 || d.size() < 16 + (size_t)nrec * rsz) return;
    for (unsigned i = 0; i < nrec; i++) {
        const uint32_t* w = (const uint32_t*)(d.data() + 16 + i * rsz);
        const float* fl = (const float*)w;
        if (!(w[0x1D] & 2)) continue;              // SUCCESS 2 = stream
        int req = (int)w[0x40];
        if (req < 1000 || req % 1000 != 0) continue;   // start requests only (level / fade zones stay LP2's)
        MusicZone z;
        z.shape = (int)w[0];
        for (int k = 0; k < 4; k++) { z.pts[k][0] = fl[4 + 4 * k]; z.pts[k][1] = fl[5 + 4 * k]; z.pts[k][2] = fl[6 + 4 * k]; z.h[k] = fl[0x14 + k]; }
        z.request = req;
        g_zones.push_back(z);
    }
}
bool InZone(const MusicZone& z, const float p[3]) {
    bool in = false;   // crossing test in x/z over the 4 corners
    for (int i = 0, j = 3; i < 4; j = i++) {
        float xi = z.pts[i][0], zi = z.pts[i][2], xj = z.pts[j][0], zj = z.pts[j][2];
        if (((zi > p[2]) != (zj > p[2])) && (p[0] < (xj - xi) * (p[2] - zi) / (zj - zi) + xi)) in = !in;
    }
    if (!in) return false;
    float y0 = z.pts[0][1], top = y0 + z.h[0];
    if (z.shape == 3)   // 4 corners with a height each: the lowest floor to the highest top
        for (int k = 0; k < 4; k++) { y0 = z.pts[k][1] < y0 ? z.pts[k][1] : y0; top = z.pts[k][1] + z.h[k] > top ? z.pts[k][1] + z.h[k] : top; }
    return p[1] >= y0 - 50.f && p[1] <= top;
}
int g_zoneStarts = 0;
bool StartRequest(int req, bool crossfade, double now);
bool StartBgm(int bgmNo, bool crossfade, double now);
void WatchZones(double now) {
    if (g_zones.empty()) return;
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3];
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return;
    for (size_t i = 0; i < g_zones.size(); i++) {
        MusicZone& z = g_zones[i];
        bool in = InZone(z, p);
        if (in && !z.inside) {
            // Map223 2026-12-02 (MissionDiff: BGM00006 started twice at the s223 start, LP1 once after d22x00): no
            // start while a cut-scene is pending / playing or before the mission runtime has set the stage up (the
            // opening is decided in the stage hooks' load); the zone stays armed and starts its track after
            if (Lp1DemoBusy() || Lp1MissionStage() != g_stage) continue;
            z.inside = true;
            BYTE* res = StageStrq();
            if (res && !StreamPlaying(res, z.request)) {
                Event("music zone %d entered (request %d not playing): LP1 starts its track here", (int)i, z.request);
                g_zoneStarts++;
                StartRequest(z.request, true, now);
            }
        } else if (!in) z.inside = false;
    }
}

// ---------------------------------------------------------------- units (as mission.cpp: sPlanetUnit move lines)
template <class F> void EachUnit(F f) {
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            f(u, line);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
bool Alive(u8* u) { DWORD fl = 0; return Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }
bool GroupAwake(int g) {
    u8* pm = Ptr(kPlanetMain);
    unsigned w = 0;
    return g >= 0 && g < 128 && pm && Rd(pm + kEnemySetFlag + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}

// s104: LP1's uAk00 family starts BGM 5 (on its slot 2) when it appears (states 5 / 0x10, 0x00734500 / 0x00734C90).
// LP2 runs its own uAk00 code, so we take "woken, alive and within 40 m of you" as the appearance, once per unit.
// Sound 2026-11-24 (WP-H, s104-AU03): LP1's state05 plays it only for variant 6 (unit +0xB88; s104's mound / parking lot
// uAk00, group 41); variant 5 (the roof Akrid, group 42) plays it when it lands (state10 step 7: lp1_audit.cpp calls
// Lp1MusicLayer); the 40 m rule started it ~6 s early at the wake. Each unit that played it (flag +0x232B) fades it
// out over 30 frames when it dies (uAk00::vfunc_326 0x0072DBA0) or goes away (dtor 0x00728F90: fadeBgm(2, 0, 30, 1)):
// LP1 s104 tour, group 41 deleted by zone 5 -> BGM00005 off 1 s later. WatchAk00Owners does that.
void WatchAk00(double now) {
    if (now < g_nextUnitScan) return;
    g_nextUnitScan = now + 0.25;
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3];
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) return;
    u8* hit = nullptr;
    EachUnit([&](u8* u, int) {
        DWORD t = 0;
        if (hit || !Rd(u + 0x1C, &t) || (t & 0xFFFFFF00) != 0x03000000 || g_ak00Engaged.count(u) || !Alive(u)) return;
        if ((t & 0xFF) != 6) return;   // Sound 2026-11-24: LP1 state05 checks variant 6 (the roof one, 5, plays at its landing)
        u8 g = 0xFF;
        Rd(u + 0xCD1, &g);
        if (!GroupAwake(g)) return;
        float q[3];
        if (!Rd(u + 0x30, &q[0]) || !Rd(u + 0x34, &q[1]) || !Rd(u + 0x38, &q[2])) return;
        float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        if (dx * dx + dy * dy + dz * dz < 4000.f * 4000.f) hit = u;
    });
    if (!hit) return;
    g_ak00Engaged.insert(hit);
    Event("s104: uAk00 %p woke within 40 m: LP1 plays BGM00005 here (its own slot 2, over the stage track)", hit);
    StartBgm(5, false, now);
    g_bgm5Owners.insert(hit);
}
// Sound 2026-11-24: a uAk00 that played BGM 5 fades it out (1 s) when it dies or is deleted (LP1 0x0072DBA0 / 0x00728F90)
void WatchAk00Owners(double now) {
    if (g_bgm5Owners.empty()) return;
    std::set<u8*> alive;
    EachUnit([&](u8* u, int) { if (g_bgm5Owners.count(u) && Alive(u)) alive.insert(u); });
    for (auto it = g_bgm5Owners.begin(); it != g_bgm5Owners.end();) {
        if (alive.count(*it)) { ++it; continue; }
        Event("s104: uAk00 %p that played BGM00005 is dead / gone: LP1 fadeBgm(2, 0, 30, 1)", *it);
        it = g_bgm5Owners.erase(it);
        FadeTrack(5, 1.f, now);
    }
}

// s223: LP1's uAk10 (group 10, woken by AreaSet s0 once mission [5].1 is set) gets think command 0xF, which plays
// BGM 7 on the current slot (cThinkEmAk10 0x006E8400). uAk10 is LP1-only (no unit in LP2), so the group's wake is
// our "it attacks" moment: BGM00007 replaces BGM00006 there (cross-fade 1 s).
void WatchS223(double now) {
    if (Lp1Ak10Active()) return;   // lead 2026-11-03: the real uAk10 (lp1_ak10.cpp) runs LP1's think and starts BGM 7 itself
    if (g_ak10Music || !GroupAwake(10)) return;
    g_ak10Music = true;
    Event("s223: uAk10's group 10 woke: LP1's think command 0xF music (BGM00007)");
    StartBgm(7, true, now);
}

// Every LP1 boss (Lp1MissionBosses): music fades when it is down; mission clear (mission [7] bit 0x1) plays LP1's
// results theme from mission 1 on (LP1's result screen, 0x006918A0; the prologue goes on without one).
void WatchBossAndClear(double now) {
    void* units[4];
    const char* names[4];
    int n = Lp1MissionBosses(units, names, 4);
    if (n > 0 && !g_bossSeen) { g_bossSeen = true; Event("boss %s is up", names[0]); }
    if (g_bossSeen && n == 0 && !g_bossDown) {
        g_bossDown = true;
        Event("boss down: the stage music fades (2 s)");
        Lp1MusicFade(2.f);
    }
    if (g_resultsAt && now >= g_resultsAt && !FadeRunning()) { g_resultsAt = 0; Lp1AudioCue("results"); }
    bool clear = Lp1MissionTest(15, 31);
    if (clear && !g_clearSeen) {
        g_clearSeen = true;
        // Flow2 2026-11-25 (Chris: a report after every mission, even LP1): the prologue's Action Report gets it too
        if (g_mission >= 1 || ReportTakesClear()) {
            if (!FadeRunning()) StartFade(0.5f, nullptr, now);
            // Cine2 2026-11-06 (Chris: "the results music starts the moment the boss dies"): in LP1 the clear cut-scene
            // (d11x00, its own soundtrack) plays first and the results theme belongs to the result screen. With the
            // Action Report on (it opens after the closing demos + [UI] ReportDelay) the theme waits for it
            // (Lp1VoiceReportOpened); with LP1's own clear panel (no report, no demo) it starts now as before.
            if (ReportTakesClear()) {
                g_resultsArmed = true;
                Event("mission %d clear: LP1's results theme waits for the Action Report", g_mission);
            } else {
                Event("mission %d clear: LP1's results theme next (clear panel)", g_mission);
                g_resultsAt = g_fadeT0 + g_fadeLen + 0.1;
            }
        }
        else Event("mission %d clear: no results theme (LP1's prologue has no result screen)", g_mission);
    }
}

void Tick(double now) {
    bool frozen = RadioFrozen();   // Sound8 2026-11-28: LP1's frozen radio window (see g_radioFrozen)
    if (g_radioFrozen && !frozen) {
        Item* up = nullptr;
        for (Item& it : g_items) if (it.step >= 1 && it.step < 3 && it.row) { up = &it; }
        if (g_latched) {
            Event("radio window runs again: the voice of message %d (started under the demo) plays now", g_latched->msg);
            StartLine(g_latched, now);
            if (up && up->row == g_latched && up->start == g_latchedStart) {
                up->voiceEnd = now + g_latched->voice; up->deferred = false;
            }
        }
        if (up) up->click4 = now + 0.14;
        else if (g_closeRow) Click(g_closeRow, g_closeRow->close);
        g_latched = nullptr; g_closeRow = nullptr;
    }
    g_radioFrozen = frozen;
    for (size_t i = 0; i < g_items.size();) {
        Item& it = g_items[i];
        if (it.step == 0 && now >= it.start) {
            if (now > it.start + it.total) { it.step = 3; }   // missed while the game didn't update: skip it
            else if (frozen && it.row) {   // Sound8 2026-11-28: shown unheard; the window latches it for the thaw
                it.step = 1; it.deferred = true;
                g_latched = it.row; g_latchedStart = it.start;
                Event("%s message %d starts while a cut-scene runs: no voice now (LP1's radio window is frozen)", it.row->part.c_str(), it.row->msg);
            }
            else {
                it.step = 1;
                if (it.row) {
                    StartLine(it.row, now);
                    it.voiceEnd = now + it.row->voice;
                    // Sound 2026-11-24 (LP1 uIdMessage00::vfunc_15_update 0x0095CC70): the end click (request 4) waits
                    // for isSePlaying(line) == 0, which is already true a few frames after the line was requested
                    // (the SE queue hasn't started it yet): LP1 clicks 0.14 s after every line starts (measured on 8
                    // lines in s104 / s223), not at its end. A later page of the same message re-arms it while the
                    // line still plays: then it clicks again when the line ends (+0.4 s; s104 58 / 48).
                    it.click4 = now + 0.14;
                    float first = 0.f;
                    if (Lp1MissionPages(it.kind, it.no, &first) > 1 && it.row->voiced && it.row->voice > first)
                        it.click4b = it.voiceEnd + 0.4;
                }
            }
        }
        if (it.step >= 1 && it.row && it.click4 && now >= it.click4) { Click(it.row, 4); it.click4 = 0; }   // LP1 0x0095C310
        if (it.step >= 1 && it.row && it.click4b && now >= it.click4b) { Click(it.row, 4); it.click4b = 0; }
        if (it.step >= 1 && now >= it.start + it.total) {                                      // window closes
            // Sound 2026-11-24: LP1's close click (0x0095C4E0) plays when no message is up any more; a queued message
            // that starts at once keeps the window open (s104: no click between 58 and 65, 65 and 45)
            bool next = false;
            for (size_t k = i + 1; k < g_items.size(); k++)
                if (g_items[k].start <= it.start + it.total + 0.1) { next = true; break; }
            if (it.row && it.step < 3 && !next) Click(it.row, it.row->close);
            it.step = 3;
        }
        if (it.step == 3) { g_items.erase(g_items.begin() + i); continue; }
        i++;
    }
    if (g_line.res && now > g_line.until + 0.5) g_line = Line();
}

bool StartRequest(int req, bool crossfade, double now) {
    BYTE* res = StageStrq();
    if (!res) return false;
    if (StreamPlaying(res, req)) return true;
    int faded = crossfade ? StartFade(1.0f, nullptr, now) : 0;   // LP1: the slot's old track goes (the new one has no voice yet)
    bool ok = SafeStream(res, req);
    g_cueCount++;
    Event("music: lpc\\%s\\sound\\bgm request %d %s%s", g_stage.c_str(), req, ok ? "requested" : "FAILED",
          faded ? " (other LP1 tracks fade out over 1 s)" : "");
    return ok;
}
bool StartBgm(int bgmNo, bool crossfade, double now) {
    auto it = g_music.find(g_stage);
    if (it != g_music.end())
        for (auto& t : it->second)
            if (t.bgm == bgmNo) {
                BYTE* res = StageStrq();
                if (res && StreamPlaying(res, t.request)) { Event("BGM%05d already plays", bgmNo); return true; }
                Event("music: BGM%05d", bgmNo);
                return StartRequest(t.request, crossfade, now);
            }
    Event("music: BGM%05d is not one of %s's tracks", bgmNo, g_stage.c_str());
    return false;
}

void InitOnce() {
    if (g_init) return;
    g_init = true;
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Voices", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    LoadTables();
    if (g_rows.empty()) g_on = false;
}

// [Dev] AudioInBackground=1 (test aid, default 0): LP2 mutes itself while its window isn't the active one
// (sPlanetMain::vfunc_06 0x00854BBB sets sSound TotalMasterVol +0x3CF08 to 1 or 0 every frame through 0x00575CF0,
// thiscall (float level, int convert), RET 8, from the window-active byte at [0x018D0CC0] + 0x20). Agents' copies
// run in the background, so for loopback recordings we keep the level the game would have in front.
// Volume 2026-11-07: the hook itself is in ui\ui_volume.cpp now (with [Audio] MasterVolume / MuteWhenUnfocused).

// Map223 2026-12-02: LP2's BGM seg zone start (uSoundSeGenerator::zoneStart -> 0x0082BFF0, thiscall (res, request,
// owner, a4, a5), RET 0x14, sound / game thread) asked for the stage track at every s223 load; the opening demo then
// stopped it (OpeningHush) and LP1's own zone logic (WatchZones) started it again after the demo: two starts where LP1
// has one. On LP1 stages this module's WatchZones starts the stage track (LP1's music zones), so LP2's zone request for
// lpc\<stage>\sound\bgm is dropped while the stage is new (until our set-up ran, then 2 s: LP2's zone start came 0.5..2 s after it) or a cut-scene is
// pending / playing. [LP1Test] DropZoneMusic=1 (0 = LP2's zone request as before).
using ZoneStream_t = void(__fastcall*)(BYTE* self, void* edx, BYTE* res, int req, int owner, int a4, int a5);
ZoneStream_t oZoneStream = nullptr;
volatile bool g_demoBusyCached = false;   // Lp1DemoBusy() as of the last voice frame (game thread)
int g_dropZoneMusic = 1;
volatile long g_zoneDrops = 0;
bool StagePath(BYTE* res) {   // lpc\sNNN\sound\bgm (the LP1 stage STRQs of lp1_sound.py)
    char p[68] = {};
    __try { strncpy(p, (const char*)(res + 4), sizeof(p) - 1); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return _strnicmp(p, "lpc\\s", 5) == 0 && strlen(p) == 18 && _stricmp(p + 8, "\\sound\\bgm") == 0;
}
void __fastcall hkZoneStream(BYTE* self, void* edx, BYTE* res, int req, int owner, int a4, int a5) {
    if (g_dropZoneMusic && res && StagePath(res) &&
        (AreaExitCount() != g_exits || Now() - g_stageT0 < 2.0 || g_demoBusyCached)) {   // no lp1_demo lock here: any thread
        long n = InterlockedIncrement(&g_zoneDrops);
        if (n <= 20) Log("lp1 voice: LP2 zone music request %d dropped (new stage / cut-scene: LP1 starts its track itself)", req);
        return;
    }
    oZoneStream(self, edx, res, req, owner, a4, a5);
}

const Lp1StageHook kHook = {"voices + audio cues (Chime)", nullptr, nullptr, nullptr, nullptr,
                            [](const char*) { StopLine(); g_items.clear(); g_queueEnd = 0; }};

}  // namespace

// ================================================================ API
void Lp1VoiceInstall() {
    InitOnce();
    Lp1MissionAddHook(&kHook);
    Log("lp1 voice: %s ([LP1Test] Voices; door 'mission audio')", g_on ? "ON" : "off");
    g_dropZoneMusic = GetPrivateProfileIntW(L"LP1Test", L"DropZoneMusic", 1, (g_gameDir + L"\\LPC.ini").c_str());   // Map223 2026-12-02
    if (g_on && g_dropZoneMusic)
        HookCode((void*)0x0082BFF0, (void*)hkZoneStream, (void**)&oZoneStream,
                 "FUN_0082BFF0 BGM seg zone stream request (LP1 stages: LP1 starts its own track, Map223)");
    // Volume 2026-11-07: [Dev] AudioInBackground moved into ui\ui_volume.cpp's hook on the same function (master
    // volume, mute when unfocused); two hooks on 0x00575CF0 can't both go in
}

// Cine2 2026-11-06: ui_report.cpp Open(lp1) (game thread): the results theme of a cleared LP1 mission starts now
void Lp1VoiceReportOpened() {
    InitOnce();
    if (!g_on || !g_resultsArmed) return;
    g_resultsArmed = false;
    g_resultsAt = Now();          // WatchBossAndClear starts it once no fade runs
    Event("action report up: LP1's results theme (mission %d)", g_mission);
}

// Sound 2026-11-24 (s223): LP1 plays Mission 0's opening demos as flow rows before the stage, and BGM00006 starts at
// Mission00 (LP1k: d22x00 at 0.0, BGM00006 4.06 s, nothing before). Ours loads s223 first, LP2's seg zone starts
// BGM00006 at the spawn and the opening demo faded it 0.8 s later (heard). While the stage's first demo is pending /
// playing, stage tracks (voices of lpc\<stage>\soundgm) are stopped at once; the demo's end re-arms the zones
// (lp1_demo.cpp), which starts it as LP1 does. Demo soundtracks (their own STRQ) are left alone.
void OpeningHush() {
    if (!g_openingHush) return;
    if (!Lp1DemoBusy()) { if (Now() - g_stageT0 > 3.0) g_openingHush = false; return; }
    BYTE* res = StageStrq();
    if (!res) return;
    FadeVoice v[16];
    int k = CollectL1(v, 16, nullptr);
    int n = 0;
    for (int i = 0; i < k; i++) if (v[i].res == res) { SafeVoiceStop(v[i]); n++; }
    static double lastLog = 0;   // once per opening (the stop takes a few frames)
    if (n && Now() - lastLog > 5.0) { lastLog = Now(); Event("opening demo: %d stage track voice(s) stopped (LP1 plays the opening before the stage music)", n); }
}

void Lp1VoiceFrame() {
    InitOnce();
    Lp1CueLogFrame();   // Sound 2026-11-24: stream voice starts / ends as door events
    if (!g_on || !Lp1MissionOn()) return;
    double now = Now();
    std::string st = Lp1MissionStage();
    OnStage(st, now);
    if (st.empty()) return;
    Tick(now);
    Lp2LockCheckIdle("lp1 voice frame");   // Hang 2026-11-25: a lock leaked by an unguarded path shows in LPC.log
    FadeTick(now);
    g_demoBusyCached = Lp1DemoBusy();   // Map223 2026-12-02: for hkZoneStream (sound thread)
    OpeningHush();
    WatchZones(now);
    WatchBossAndClear(now);
    if (st == "s104") { WatchAk00(now); WatchAk00Owners(now); }
    if (st == "s223") WatchS223(now);
}

void Lp1VoiceOnShow(int kind, int no) {
    InitOnce();
    if (!g_on) return;
    double now = Now();
    OnStage(Lp1MissionStage(), now);
    Item it{kind, no, FindRow(kind, no), 0, PageSeconds(no)};
    it.start = g_queueEnd > now ? g_queueEnd : now;
    g_queueEnd = it.start + it.total;
    if (it.row && it.start > now + 0.05) Event("message %d queued: its line starts with its subtitle in %.1f s", no, it.start - now);
    g_items.push_back(it);
    Tick(now);   // an empty queue: the line starts now, with the page
}

bool Lp1VoicePlay(int kind, int no) {
    InitOnce();
    if (!g_on) return false;
    const Row* r = FindRow(kind, no);
    if (!r) return false;
    double now = Now();
    Item it{kind, no, r, now, r->voice + 0.4};
    it.direct = true;
    g_items.push_front(it);
    Tick(now);
    return r->voiced;
}
void Lp1VoiceStop() { if (g_init) StopLine(); }
float Lp1VoiceSeconds(int kind, int no) { InitOnce(); const Row* r = FindRow(kind, no); return r && r->voiced ? r->voice : 0.f; }

// Sound 2026-11-24: LP1 uAk00::state05 / state10: playBgm(2, 5); 0x006913a0(2, 0x7F, 0, 0); 0x0068f080(2, 0). On a
// slot that already plays the track playBgm returns early (the level call puts it back to full; ours keeps its level).
bool Lp1MusicLayer(int bgmNo, void* owner) {
    if (owner && bgmNo == 5) g_bgm5Owners.insert((u8*)owner);   // its death fades the track (LP1 +0x232B)
    InitOnce();
    if (!g_on || g_stage.empty()) return false;
    double now = Now();
    auto it = g_music.find(g_stage);
    if (it == g_music.end()) return false;
    for (auto& t : it->second) {
        if (t.bgm != bgmNo) continue;
        BYTE* res = StageStrq();
        if (res && StreamPlaying(res, t.request)) {
            Event("layer BGM%05d: already plays (LP1 playBgm(2, %d) returns early there)", bgmNo, bgmNo);
            return true;
        }
        Event("layer BGM%05d: LP1 playBgm(2, %d) on slot 2 (over the stage track)", bgmNo, bgmNo);
        return StartRequest(t.request, false, now);
    }
    Event("layer BGM%05d is not one of %s's tracks", bgmNo, g_stage.c_str());
    return false;
}

bool Lp1MusicBgm(int bgmNo) {
    InitOnce();
    if (!g_on || g_stage.empty()) return false;
    return StartBgm(bgmNo, true, Now());   // LP1 FUN_00690FC0(-1, n): the current slot, the old track goes
}
// Cine2 2026-11-08 (Chris: skipping Mission 0's opening cut-scene took the level's music away): stop only the stream
// voices one STRQ started. A cut-scene soundtrack's stop request (lp1_demo.py: command 2, mode 2 "any request", group
// 'L1') stopped every LP1 track, so the stage track the start zone restarts when the camera comes back went too.
// Cine2 2026-11-08: after a cut-scene, the music zone you stand in starts its track again (if it isn't playing):
// WatchZones only starts a zone's track on entering it, and you never left it while the demo played.
void Lp1MusicRearmZones() {
    InitOnce();
    for (auto& z : g_zones) z.inside = false;
    if (!g_zones.empty()) Event("music zones re-armed after a cut-scene (%d)", (int)g_zones.size());
}

int Lp1MusicStopOwn(void* strq) {
    FadeVoice v[16];
    int k = 0;
    __try {
        BYTE* snd = *kSound;
        uint32_t n = snd ? *(uint32_t*)(snd + kVoiceCount) : 0;
        if (n > 16) n = 16;
        for (uint32_t i = 0; i < n && k < 16; i++) {
            BYTE* p = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(p + 0x10), ss = *(uint32_t*)(p + 0x14);
            if (!((st != 0 && ss != 2) || ss == 1 || ss == 5)) continue;
            if (*(BYTE**)(p + 0x4E8) != (BYTE*)strq) continue;
            v[k++] = FadeVoice{(BYTE*)strq, *(int*)(p + 0x1C), *(int*)(p + 0x24), *(float*)(p + 0x78)};
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    for (int i = 0; i < k; i++) SafeVoiceStop(v[i]);
    return k;
}

bool Lp1MusicFade(float seconds) {
    InitOnce();
    if (!g_on) return false;
    int n = StartFade(seconds, nullptr, Now());
    g_cueCount++;
    Event("music: %s %d LP1 track(s)%s", seconds <= 0.f ? "stop" : "fade out", n,
          seconds > 0.f ? (std::string(" over ") + std::to_string(seconds).substr(0, 4) + " s").c_str() : "");
    return n > 0;
}
bool Lp1AudioCue(const char* name) {
    InitOnce();
    if (!g_on || !name) return false;
    std::string s(name);
    for (auto& ch : s) ch = (char)tolower((unsigned char)ch);
    auto words = Split(s, ' ');
    const std::string& w0 = words[0];
    if (w0 == "quake") {   // real-time event op 0x1B: SE EF\EF_QUAKE request 0 (LP1 0x006A87E0)
        Bank* b = GetBank("EF_QUAKE");
        bool ok = b && SafeSePlay(b->srq, 0);
        g_cueCount++;
        Event("cue quake: EF_QUAKE request 0 %s", ok ? "played" : "FAILED");
        return ok;
    }
    if (w0 == "se" && words.size() > 2) {   // Ak10 2026-11-03: any converted LP1 SE bank under lpc\voice, one request (2D)
        std::string bank = words[1];
        for (auto& ch : bank) ch = (char)toupper((unsigned char)ch);
        Bank* b = GetBank(bank);
        int req = (int)strtol(words[2].c_str(), nullptr, 0);
        bool ok = b && SafeSePlay(b->srq, req);
        g_cueCount++;
        Event("cue se: %s request %d %s", bank.c_str(), req, ok ? "played" : "FAILED");
        return ok;
    }
    if (w0 == "results") {
        BYTE* c = Cues();
        bool ok = c && SafeStream(c, 10);
        g_cueCount++;
        Event("cue results: BGM00036 (cues request 10) %s", ok ? "requested" : "FAILED");
        return ok;
    }
    if (w0 == "intermission") {   // Flow 2026-11-24: BGM00001 (cues request 11) under LP1's InterMission screen
        BYTE* c = Cues();
        bool ok = c && SafeStream(c, 11);
        g_cueCount++;
        Event("cue intermission: BGM00001 (cues request 11) %s", ok ? "requested" : "FAILED (lp1_voice.py cues: request 11?)");
        return ok;
    }
    if (w0 == "fade") return Lp1MusicFade(words.size() > 1 ? (float)atof(words[1].c_str()) : 2.f);
    if (w0 == "stop") return Lp1MusicFade(0.f);
    if (w0 == "bgm" && words.size() > 1) return Lp1MusicBgm(atoi(words[1].c_str()));
    if (w0 == "se3d" && words.size() > 2) {   // Sound 2026-11-24: se3d <bank> <request> [metres ahead]: a positional LP1 bank at you
        bool Lp1ObjSfxTest(const char* bank, int req, float metres);
        bool ok = Lp1ObjSfxTest(words[1].c_str(), atoi(words[2].c_str()), words.size() > 3 ? (float)atof(words[3].c_str()) : 0.f);
        Event("cue se3d %s %s: %s", words[1].c_str(), words[2].c_str(), ok ? "played" : "FAILED");
        return ok;
    }
    if (w0 == "voice" && words.size() > 2) return Lp1VoicePlay(atoi(words[1].c_str()), atoi(words[2].c_str()));
    if (w0 == "click" && words.size() > 1) {
        for (auto& r : g_rows) if (r.mission == Lp1MissionNumber()) { Click(&r, atoi(words[1].c_str())); Event("cue click %s", words[1].c_str()); return true; }
        return false;
    }
    Event("cue '%s' unknown", name);
    return false;
}

Json Lp1VoiceJson() {
    InitOnce();
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    j["stage"] = g_stage;
    j["mission"] = g_mission;
    j["rows"] = (int)g_rows.size();
    j["spoken"] = g_spoken;
    j["clicks"] = g_clicks;
    j["cues"] = g_cueCount;
    j["line"] = g_line.res ? g_line.what : std::string();
    j["line_left_s"] = g_line.res ? g_line.until - Now() : 0.0;
    Json banks = Json::Object();
    for (auto& b : g_banks) { char p[48]; _snprintf_s(p, _TRUNCATE, "%s", b.second.srq ? "loaded" : "failed"); banks[b.first] = p; }
    j["banks"] = banks;
    Json items = Json::Array();
    double now = Now();
    for (auto& it : g_items) {
        Json x = Json::Object();
        x["msg"] = it.no; x["voice"] = it.row ? it.row->voiced : false; x["in_s"] = it.start - now; x["total_s"] = it.total; x["step"] = it.step;
        items.push(x);
    }
    j["queue"] = items;
    j["boss_seen"] = g_bossSeen; j["boss_down"] = g_bossDown; j["clear_seen"] = g_clearSeen;
    j["ak00_engaged"] = (int)g_ak00Engaged.size();
    Json sv = Json::Array();   // the sound engine's stream voices (what music plays)
    char lines[16][128];
    int ns = ListStreams(lines, 16);
    for (int i = 0; i < ns; i++) sv.push(lines[i]);
    j["streams"] = sv;
    Json ev = Json::Array();
    for (auto& e : g_events) ev.push(e);
    j["events"] = ev;
    return j;
}
