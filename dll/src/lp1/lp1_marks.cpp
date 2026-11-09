// LP1 target marks (Results, 2026-11-08; Chris: "there are also those coins around LP1, maybe we can do something with
// that; we can add them to the after action report as well"). Header: lp1_marks.h. Data: lpc\lp1_marks.json
// (work\lp1-port\lp1_marks.py). Notes: notes\lp1-missions.md "Target marks and the LP1 rank (Results, 2026-11-08)".
//
// LP1's target marks are uOm7003 objects with a letter number in userData[1]; each mission's marks spell a word (LP1
// table 0x00B581F0: EARTH, STORM, ...), one set per difficulty (userData[15], spawned by Match's lp1_match.cpp). LP2
// has the same class with the same code: shooting one runs uOm7003::vfunc_96 (0x00D49E90), which after 1 s calls
// 0x00D48E20 (__thiscall on sInfoManager, (u8 letter), RET 4: sInfoManager +0x734 |= 1 << letter) and removes it. We
// hook 0x00D48E20 on LP1 stages and keep the letters found in this run of the mission (LP1: cInfoGame +0x2B4). The
// Action Report shows them and saves the ever-found letters per mission and level at the clear (as LP1 merges +0x2B4
// into its save then), LPCStats.ini [Marks.<player>].
//
// A run starts when the mission's first stage loads (a new mission, or RESTART MISSION) or a stage of another
// mission loads; checkpoint restarts and the walk into the mission's next stage keep it.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_marks.h"
#include <mutex>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;

struct MissionData { std::string word, first, stages; int potential[4] = {}; unsigned placed[4] = {}; };
std::mutex g_lock;
bool g_loaded, g_loadTried;
MissionData g_m[12];
int g_mission = -1, g_runId = 0;
unsigned g_runBits;
std::string g_lastStage;

bool ReadAll(const std::wstring& path, std::string* out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

void LoadOnce() {   // under g_lock
    if (g_loadTried) return;
    g_loadTried = true;
    std::string text;
    Json j;
    if (!ReadAll(g_gameDir + L"\\nativePC\\lpc\\lp1_marks.json", &text) || !Json::parse(text, j)) {
        Log("marks: no lpc\\lp1_marks.json (run work\\lp1-port\\lp1_marks.py): target marks still count, no words");
        return;
    }
    if (const Json* ms = j.get("missions"); ms && ms->type == Json::Obj)
        for (auto& kv : ms->o) {
            int no = atoi(kv.first.c_str());
            if (no < 0 || no >= 12) continue;
            MissionData d;
            d.word = kv.second.str("word");
            d.first = kv.second.str("first");
            if (const Json* s = kv.second.get("stages"); s && s->type == Json::Arr)
                for (auto& e : s->a) d.stages += (d.stages.empty() ? "" : " ") + e.s;
            if (const Json* lv = kv.second.get("levels"); lv && lv->type == Json::Arr)
                for (size_t i = 0; i < lv->a.size() && i < 4; i++) {
                    d.potential[i] = (int)lv->a[i].num("potential", 0);
                    d.placed[i] = (unsigned)lv->a[i].num("letters", 0);
                }
            g_m[no] = d;
        }
    g_loaded = true;
    Log("marks: lp1_marks.json loaded (%s ... %s)", g_m[1].word.c_str(), g_m[11].word.c_str());
}

int Level() {   // LP2 difficulty (sInfoManager +0x5E0: 3 Easy, 0 Normal, 1 Hard, 2 Extreme) -> LP1 level
    __try {
        u8* im = *(u8**)0x01852238;
        if (!im) return -1;
        switch (im[0x5E0]) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return -1; }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

void NewRun(int mission, const char* why) {   // under g_lock
    if (g_runBits) Log("marks: run of mission %d ended (%s): letters 0x%X", g_mission, why, g_runBits);
    g_mission = mission;
    g_runBits = 0;
    g_runId++;
    Log("marks: new run of mission %d (%s): %s", mission, why, mission >= 0 && mission < 12 ? g_m[mission].word.c_str() : "?");
}

void OnLoad(const char* stage) {
    std::lock_guard<std::mutex> l(g_lock);
    LoadOnce();
    int m = Lp1MissionNumber();
    std::string st = stage ? stage : "";
    if (m != g_mission) NewRun(m, ("another mission: " + st).c_str());
    else if (m >= 0 && m < 12 && st == g_m[m].first && !g_lastStage.empty() && g_lastStage != st)
        NewRun(m, ("back to its first stage " + st).c_str());
    else if (m >= 0 && m < 12 && st == g_m[m].first && g_lastStage == st && g_runBits)
        Log("marks: %s loaded again (a checkpoint or reload): the run keeps letters 0x%X", st.c_str(), g_runBits);
    g_lastStage = st;
}
const Lp1StageHook kHook = {"target marks (Results)", nullptr, OnLoad, nullptr, nullptr, nullptr};

// sInfoManager +0x734 |= 1 << letter (uOm7003, the target mark, 1 s after it was shot)
using SetMark_t = void(__fastcall*)(void*, void*, int);
SetMark_t oSetMark;
void __fastcall hkSetMark(void* self, void* edx, int letter) {
    oSetMark(self, edx, letter);
    int b = letter & 0xFF;
    if (Lp1MissionStage().empty() || b <= 0 || b >= 16) return;
    std::lock_guard<std::mutex> l(g_lock);
    unsigned before = g_runBits;
    g_runBits |= 1u << b;
    const std::string& w = g_mission >= 0 && g_mission < 12 ? g_m[g_mission].word : std::string();
    char c = b - 1 < (int)w.size() ? w[b - 1] : '?';
    Log("marks: target mark %c (letter %d of %s) found in %s%s: %d of %zu this run", c, b, w.c_str(),
        Lp1MissionStage().c_str(), before & (1u << b) ? " (again)" : "", Lp1MarkLetterCount(g_runBits), w.size());
    Lp1MissionLog("target mark %c found (%d of %zu)", c, Lp1MarkLetterCount(g_runBits), w.size());
}

}  // namespace

int Lp1MarkLetterCount(unsigned bits) {
    int n = 0;
    for (int i = 1; i < 16; i++) n += (bits >> i) & 1;
    return n;
}

void Lp1MarksResetRun(const char* why) {
    std::lock_guard<std::mutex> l(g_lock);
    NewRun(g_mission, why);
}

Lp1MarksRun Lp1MarksNow() {
    Lp1MarksRun r;
    std::lock_guard<std::mutex> l(g_lock);
    LoadOnce();
    r.mission = g_mission;
    r.level = Level();
    r.runBits = g_runBits;
    r.runId = g_runId;
    if (g_mission >= 0 && g_mission < 12 && !g_m[g_mission].word.empty()) {
        const MissionData& d = g_m[g_mission];
        r.ok = true;
        r.word = d.word;
        r.firstStage = d.first;
        r.stages = d.stages;
        r.potential = r.level >= 0 ? d.potential[r.level] : d.potential[1];
        r.placed = r.level >= 0 ? d.placed[r.level] : d.placed[1];
    }
    return r;
}

void Lp1MarksInstall() {   // [LP1Test] TargetMarks (default 1)
    if (!GetPrivateProfileIntW(L"LP1Test", L"TargetMarks", 1, (g_gameDir + L"\\LPC.ini").c_str())) { Log("marks: off ([LP1Test] TargetMarks=0)"); return; }
    Lp1MissionAddHook(&kHook);
    HookCode((void*)0x00D48E20, (void*)hkSetMark, (void**)&oSetMark, "sInfoManager target mark bit 0x00D48E20 (LP1 target marks)");
}
