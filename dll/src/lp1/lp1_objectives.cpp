// LP1 objectives (Brief, 2026-11-07). Header: lp1_objectives.h. Data: lpc\lp1_objectives.json
// (work\lp1-port\lp1_objectives.py). Notes: notes\ingame-menu.md "Current objective", notes\engine\lp1.md "Objectives".
//
// LP1 (LostPlanetDX10.exe): the PDA uIdPda00 draws its mission page in 0x00988ED0: per mission (g_curStageWord >> 20
// & 0xF) 9 ids from the table 0x00C1AF58 (index + 0x1A4 in msg_eng_00: 4 lines "Mission Objectives", 1 "Destination",
// 4 "Other"); mission 0 draws nothing. That text never changes during a mission, so the converter adds our own
// per-stage steps, each with a "show" and a "done" condition on LP1's own state, evaluated here:
//   flag [kind, no]   Lp1MissionTest (mission.h numbering)       zone "h3"/"s0"   fired (mission runtime "zones")
//   clear             mission [7] bit 0x1 (KIND 15 NO 31)        bosses_down      every boss seen alive is gone
//   any / all         lists of the above
// Ticked rows stay ticked until the stage loads again (the hook's onLoad also runs after a checkpoint restart: the
// rows are evaluated again from the restored flags).
#include "../lpc.h"
#include "lp1_objectives.h"
#include "mission.h"
#include "../door/json.h"
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: no objectives in Construct's EMPTY profile
#include <mutex>
#include <set>

using door::Json;

namespace {

struct Step { std::string text, radio; bool optional = false, ours = true; Json show, done; bool hasShow = false; };
struct StageObj { int mission = -1; std::vector<Step> steps; };
struct MissionText { std::string title, objective, destination, other; };

std::mutex g_lock;                         // the data + the state copy
bool g_loaded;
std::string g_loadWhy;
std::vector<std::pair<std::string, StageObj>> g_stages;
MissionText g_missions[12];
MissionText g_m7Other;                     // mission 7 outside s132 (LP1's 0x00988ED0 special case)
MissionText g_rundown[12];                 // Brief 2026-11-08: intermission rundown in the player's language
std::string g_rdLang, g_rdHead[3];         // language code; headings objectives / destination / other

// game thread only
std::string g_stage;                       // stage the latches belong to
std::vector<char> g_shown, g_done;
bool g_bossSeen;
ULONGLONG g_next;
Lp1ObjState g_state;                       // guarded by g_lock

bool ReadFile(const std::wstring& path, std::string* out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[65536];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

bool Load(std::string* why) {
    std::string text;
    if (!ReadFile(g_gameDir + L"\\nativePC\\lpc\\lp1_objectives.json", &text)) {
        *why = "no lpc\\lp1_objectives.json (run work\\lp1-port\\lp1_objectives.py)";
        return false;
    }
    Json j;
    if (!Json::parse(text, j)) { *why = "lpc\\lp1_objectives.json: bad JSON"; return false; }
    std::vector<std::pair<std::string, StageObj>> stages;
    MissionText ms[12], m7;
    if (const Json* m = j.get("missions"); m && m->type == Json::Obj)
        for (auto& kv : m->o) {
            int no = atoi(kv.first.c_str());
            if (no < 0 || no >= 12) continue;
            ms[no] = {kv.second.str("title"), kv.second.str("objective"), kv.second.str("destination"), kv.second.str("other")};
            if (const Json* o = kv.second.get("other_stages")) m7 = {ms[no].title, "", o->str("destination"), o->str("other")};
        }
    if (const Json* s = j.get("stages"); s && s->type == Json::Obj)
        for (auto& kv : s->o) {
            StageObj so;
            so.mission = (int)kv.second.num("mission", -1);
            if (const Json* st = kv.second.get("steps"); st && st->type == Json::Arr)
                for (auto& e : st->a) {
                    Step x;
                    x.text = e.str("text");
                    x.radio = e.str("radio");
                    x.optional = e.flag("optional");
                    x.ours = e.flag("ours", true);
                    if (const Json* c = e.get("show")) { x.show = *c; x.hasShow = true; }
                    if (const Json* c = e.get("done")) x.done = *c;
                    so.steps.push_back(x);
                }
            stages.emplace_back(kv.first, so);
        }
    // Brief 2026-11-08: the intermission rundown in the player's language ([General] Language), English fallback
    MissionText rd[12];
    std::string rdLang, rdHead[3];
    if (const Json* L = j.get("languages"); L && L->type == Json::Obj) {
        static const char* const kMap[][2] = {{"English", "eng"}, {"French", "fra"}, {"German", "ger"}, {"Italian", "ita"},
                                              {"Spanish", "spa"}, {"Japanese", "jpn"}, {"Korean", "kra"}};
        std::string want = "eng";
        for (auto& m : kMap) if (_stricmp(g_cfg.language.c_str(), m[0]) == 0) want = m[1];
        const Json* lj = L->get(want);
        if (!lj) { want = "eng"; lj = L->get(want); }
        if (lj) {
            rdLang = want;
            if (const Json* h = lj->get("headings")) { rdHead[0] = h->str("objectives"); rdHead[1] = h->str("destination"); rdHead[2] = h->str("other"); }
            if (const Json* m = lj->get("missions"); m && m->type == Json::Obj)
                for (auto& kv : m->o) {
                    int no = atoi(kv.first.c_str());
                    if (no >= 0 && no < 12) rd[no] = {kv.second.str("title"), kv.second.str("objective"), kv.second.str("destination"), kv.second.str("other")};
                }
        }
    }
    std::lock_guard<std::mutex> l(g_lock);
    for (int i = 0; i < 12; i++) g_rundown[i] = rd[i];
    g_rdLang = rdLang;
    for (int i = 0; i < 3; i++) g_rdHead[i] = rdHead[i];
    g_stages = stages;
    for (int i = 0; i < 12; i++) g_missions[i] = ms[i];
    g_m7Other = m7;
    g_loaded = true;
    g_stage.clear();   // re-latch on the next tick
    return true;
}

struct Ctx { std::set<std::string> fired; int bossesLive = 0; bool bossSeen = false, clear = false; };

bool Eval(const Json& c, const Ctx& x) {
    if (c.type != Json::Obj) return false;
    if (const Json* a = c.get("any")) { for (auto& e : a->a) if (Eval(e, x)) return true; return false; }
    if (const Json* a = c.get("all")) { for (auto& e : a->a) if (!Eval(e, x)) return false; return !a->a.empty(); }
    if (const Json* f = c.get("flag"); f && f->type == Json::Arr && f->a.size() == 2)
        return Lp1MissionTest((int)f->a[0].n, (int)f->a[1].n);
    if (const Json* z = c.get("zone")) return x.fired.count(z->s) != 0;
    if (c.get("clear")) return x.clear;
    if (c.get("bosses_down")) return x.bossSeen && x.bossesLive == 0;
    return false;
}

void OnLoad(const char* stage) { (void)stage; g_stage.clear(); }   // game thread (mission frame): re-latch next tick
const Lp1StageHook kHook = {"objectives (Brief)", nullptr, OnLoad, nullptr, nullptr, OnLoad};

}  // namespace

void Lp1ObjectivesInstall() {
    std::string why;
    if (!Load(&why)) { g_loadWhy = why; Log("lp1 objectives: %s", why.c_str()); }
    else Log("lp1 objectives: %d stages from lpc\\lp1_objectives.json", (int)g_stages.size());
    Lp1MissionAddHook(&kHook);
}

bool Lp1ObjectivesReload(std::string* why) {
    if (!Load(why)) return false;
    *why = "reloaded";
    return true;
}

void Lp1ObjectivesTick() {
    ULONGLONG now = GetTickCount64();
    if (now < g_next) return;
    g_next = now + 250;
    std::string stage = Lp1MissionOn() ? Lp1MissionStage() : std::string();
    StageObj copy;   // a copy: the door's reload may replace g_stages
    const StageObj* so = nullptr;
    {
        std::lock_guard<std::mutex> l(g_lock);
        for (auto& kv : g_stages) if (kv.first == stage) { copy = kv.second; so = &copy; }
    }
    if (!so) {
        std::lock_guard<std::mutex> l(g_lock);
        g_state = Lp1ObjState();
        g_stage.clear();
        return;
    }
    if (stage != g_stage) {
        g_stage = stage;
        g_shown.assign(so->steps.size(), 0);
        g_done.assign(so->steps.size(), 0);
        g_bossSeen = false;
    }
    Ctx x;
    {
        Json zj = Lp1MissionJson("zones");
        if (const Json* zs = zj.get("zones"))
            for (auto& z : zs->a) if (z.flag("fired") || z.num("fires") > 0) x.fired.insert(z.str("zone"));   // set zones never get "fired"
    }
    void* units[4];
    const char* names[4];
    x.bossesLive = Lp1MissionBosses(units, names, 4);
    if (x.bossesLive > 0) g_bossSeen = true;
    x.bossSeen = g_bossSeen;
    x.clear = Lp1MissionTest(15, 31);
    Lp1ObjState s;
    s.valid = true;
    s.stage = stage;
    s.mission = so->mission;
    for (size_t i = 0; i < so->steps.size(); i++) {
        const Step& st = so->steps[i];
        if (!g_done[i] && Eval(st.done, x)) g_done[i] = 1;
        if (!g_shown[i] && (g_done[i] || !st.hasShow || Eval(st.show, x))) g_shown[i] = 1;
        // the first open (not done, not optional) step is the current one even before its "show" holds
        bool firstOpen = s.current < 0 && !g_done[i] && !st.optional;
        if (!g_shown[i] && !firstOpen) continue;
        Lp1ObjRow r;
        r.text = st.text; r.radio = st.radio; r.done = g_done[i] != 0; r.optional = st.optional; r.ours = st.ours;
        if (s.current < 0 && !r.done && !r.optional) s.current = (int)s.rows.size();
        s.rows.push_back(r);
    }
    std::lock_guard<std::mutex> l(g_lock);
    if (s.mission >= 0 && s.mission < 12) {
        const MissionText& m = (s.mission == 7 && stage != "s132") ? g_m7Other : g_missions[s.mission];
        s.title = g_missions[s.mission].title;
        s.objective = s.mission == 7 && stage != "s132" ? std::string() : m.objective;
        s.destination = m.destination;
        s.other = m.other;
        // Brief 2026-11-08: what LP1's intermission showed before this mission (missions 1..11)
        const MissionText& r = g_rundown[s.mission];
        if (s.mission > 0 && !r.objective.empty()) {
            s.rdLang = g_rdLang;
            s.rdHeadObjectives = g_rdHead[0]; s.rdHeadDestination = g_rdHead[1]; s.rdHeadOther = g_rdHead[2];
            s.rdTitle = r.title; s.rdObjective = r.objective; s.rdDestination = r.destination; s.rdOther = r.other;
        }
    }
    g_state = s;
}

bool Lp1ObjectivesNow(Lp1ObjState* out) {
    if (CProfileEmptyNow()) { *out = Lp1ObjState(); return false; }   // Forge9m 2026-12-22: EMPTY: no mission, no objectives
    std::lock_guard<std::mutex> l(g_lock);
    *out = g_state;
    return g_state.valid;
}

// Menus 2026-11-28: the mission title for the campaign lobby's stage names
std::string Lp1MissionTitle(int mission) {
    std::lock_guard<std::mutex> l(g_lock);
    return mission >= 0 && mission < 12 ? g_missions[mission].title : std::string();
}

// Flow 2026-11-24: one mission's intermission rundown (the InterMission screen between missions, ui_intermission.cpp)
bool Lp1RundownFor(int mission, Lp1ObjState* out) {
    std::lock_guard<std::mutex> l(g_lock);
    if (mission < 1 || mission >= 12 || g_rundown[mission].objective.empty()) return false;
    const MissionText& r = g_rundown[mission];
    out->mission = mission;
    out->rdLang = g_rdLang;
    out->rdHeadObjectives = g_rdHead[0]; out->rdHeadDestination = g_rdHead[1]; out->rdHeadOther = g_rdHead[2];
    out->rdTitle = r.title; out->rdObjective = r.objective; out->rdDestination = r.destination; out->rdOther = r.other;
    return true;
}
