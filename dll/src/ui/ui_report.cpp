// Action Report after every mission / chapter (Atrium, 2026-11-02; Chris: a Halo carnage report replacing LP2's results
// screen). Notes: notes\ingame-menu.md "Action Report". Under [UI] NewPause.
//
// LP2: when the scene is aCampaignResult (its results flow, 0x0089FF30), LP2's result screens (uIdAreaResult /
// uIdChapterResult / uIdMissionComplete) are hidden and get no input, and ours shows. The scene keeps running, so its
// bookkeeping and saving stay LP2's (save notices become Relay's corner toasts). NEXT LEVEL answers LP2's screens the way
// a press does (the pad's decide trigger, sPlanetPad +0x7B8 bit 0x10000000, every 0.35 s) until the scene moves on to
// the next chapter: LP2's own flow decides where (aCampaignResult state 2: requestArea(mEpisodeNo, +0x25B)).
// QUIT TO MAIN MENU does the same and then switches to aTitle once the results flow has finished (so the save runs).
// RESTART MISSION is the Start menu's (ui_ingame.cpp). CHANGE LOADOUT opens Tailor's screen (ui_custom.cpp) over the
// report and comes back to it.
// LP1 stages (Forge's mission runtime, src\lp1\mission.h): when its status says the mission is cleared, ours shows and
// Forge's own "Mission complete" panel is closed; NEXT LEVEL = Lp1MissionNextNow.
#include "ui_internal.h"
#include "ui_ingame.h"
#include "ui_custom.h"
#include "../lp1/mission.h"
#include "../door/json.h"
#include "../rebuild/rebuild.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace {
using namespace ui;
typedef unsigned char u8;

bool g_on;
std::atomic<bool> g_up;            // the report shows
std::atomic<int> g_req;            // 1 next, 2 quit (game thread), 3 restart
std::atomic<int> g_busy;           // the action running: 1 next, 2 quit, 3 restart
bool g_lp1;                        // the report is for an LP1 mission
int g_sel;
float g_t;
int g_lastGauge = -1;              // Battle Gauge % last seen in gameplay
ULONGLONG g_pressTick, g_busyTick;
bool g_wasCleared;
std::atomic<bool> g_release;       // the player picked: let LP2's results flow leave the scene
std::atomic<bool> g_holding;       // we are holding it at its exit
bool g_holdOk;                     // the hold hook is in (else today's behaviour: LP2 moves on by itself)
bool g_test;                       // opened by the door in gameplay (look only)
ULONGLONG clearTick;               // lead 2026-11-03: when the LP1 clear was seen (the report opens ReportDelay s later)
bool g_gaveBack;                   // this results scene is LP2's own (our presses didn't move it on): don't reopen

struct Report {
    StatsSnapshot s;
    std::vector<Challenge> ch;
    std::string title, sub;
    int gauge = -1;
};
std::mutex g_lock;
Report g_rep;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int GaugeNow() {  // cockpit (local player record +0x6BC) +0x90 value, +0x94 shown; x 0x016F7C08 = percent
    u8* rec = nullptr; u8* ck = nullptr; u8 shown = 0; int v = 0; float k = 0.f;
    if (!Rd((void*)0x01852078, &rec) || !rec || !Rd(rec + 0x6BC, &ck) || !ck || !Rd(ck + 0x94, &shown) || !shown) return -1;
    if (!Rd(ck + 0x90, &v) || !Rd((void*)0x016F7C08, &k)) return -1;
    int p = (int)(v * k);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
void PressDecide() {
    __try { u8* pad = *(u8**)0x018DE7F4; if (pad) *(unsigned*)(pad + 0x7B8) |= 0x10000000; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool ToTitle() {
    __try {
        u8* area = *(u8**)0x018D0CD4;
        if (!area) return false;
        using F = void(__thiscall*)(void*, void*);
        ((F)(*(void***)area)[9])(area, (void*)0x01855294);  // aTitle::DTI
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
const char* Scene() { const char* s = CurrentScene(); return s ? s : ""; }

void Open(bool lp1) {
    Report r;
    r.s = StatsNow();
    r.ch = ChallengesNow();
    r.gauge = g_lastGauge;
    const std::string& k = r.s.chapterKey;
    if (lp1) {
        r.title = "LOST PLANET  -  MISSION COMPLETE";
        door::Json j = Lp1MissionJson("status");
        std::string mn = j.str("mission_name");
        r.sub = (mn.empty() ? "" : mn + "   -   ") + "stage " + j.str("stage", k.size() > 4 ? k.substr(4) : "");
    } else {
        r.title = "LOST PLANET 2  -  CHAPTER COMPLETE";
        r.sub = k.size() > 4 ? "Episode " + k.substr(4, k.find('-') - 4) + "  -  Chapter " + k.substr(k.find('-') + 1) : k;
    }
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_rep = r;
    }
    g_lp1 = lp1;
    g_sel = 0;
    g_t = 0.f;
    g_busy = 0;
    g_up = true;
    g_test = false;
    g_release = false;
    g_holding = false;
    InputReset();
    Log("report: action report up (%s, %s): %d players, %zu challenges", lp1 ? "LP1 mission" : "LP2 chapter", k.c_str(),
        (int)r.s.party.size(), r.ch.size());
}

}  // namespace

// LP2's 32:9 side art (uIdSurroundSideBack, a plain cUnit, not a Flash movie, so the Flash hide misses it: its own draw
// vfunc_09 0x00F3F650, __thiscall (viewport), RET 4). It frames LP2's menus and results in the side bands; Chris saw its
// teal lines behind the report. Skipped while one of our full-screen panels is up (report, pause menu, alert box).
using SideDraw_t = void(__fastcall*)(void*, void*, int);
SideDraw_t oSideDraw;
void __fastcall hkSideDraw(void* self, void* edx, int vp) {
    if (g_up || IngameVisible() || IngameAlertVisible() || CustomMenuUp()) return;  // Tailor 2026-11-02: + the loadout room
    oSideDraw(self, edx, vp);
}

// Hold (Chris: the report waits for the player, Halo style). aCampaignResult::vfunc_07 0x0089FF30 (__thiscall, no args,
// plain RET; state byte +4, sub-state +5): state 1 runs the result screens, LP2's own timers and the saves (inner state
// +0x34: 5 / 8 call the storage save 0x008646C0(2, 0), 6 / 9 wait for it); states 2, 3, 4 are the exits (2 =
// requestArea(next chapter), 3 / 4 = another scene through sPlanetArea vtable +0x24). We let everything in state 1 run
// (screens, timers, saves) and skip the update only once it has reached an exit state, until the player picks.
using ResultUpd_t = void(__fastcall*)(u8*, void*);
ResultUpd_t oResultUpd;
void __fastcall hkResultUpd(u8* self, void* edx) {
    u8 st = 0;
    if (g_on && g_up && !g_release && Rd(self + 4, &st) && st >= 2 && st <= 4) {
        if (!g_holding) { g_holding = true; Log("report: holding LP2's results flow at its exit (state %u) until a pick", st); }
        return;
    }
    oResultUpd(self, edx);
}

// Tailor 2026-11-02: one install for every user of the side-art skip (the report, and the loadout room, which runs
// without [UI] NewPause too)
void SideArtInstall() {
    static bool done;
    if (done) return;
    done = true;
    HookCode((void*)0x00F3F650, (void*)hkSideDraw, (void**)&oSideDraw, "uIdSurroundSideBack draw 0x00F3F650 (side art off under our panels)");
}

void ReportInstall() {  // [UI] ActionReport (default 1): 0 = LP2's own results flow untouched
    g_on = IniInt(L"UI", L"ActionReport", 1) != 0;
    if (g_on) g_holdOk = HookCode((void*)0x0089FF30, (void*)hkResultUpd, (void**)&oResultUpd, "aCampaignResult::vfunc_07 0x0089FF30 (report hold)");
    if (g_on && !g_holdOk) Log("report: the hold hook failed: LP2's results flow will move on by itself (as before)");
    if (g_on) SideArtInstall();
    Log("report: action report %s ([UI] ActionReport)", g_on ? "on" : "off (LP2's results screens)");
}
bool ReportVisible() { return g_on && g_enabled && g_up; }

void ReportGameThread() {  // dev\warp.cpp hkAreaMove via IngameGameThread
    if (!g_on) return;
    const char* sc = Scene();
    bool gameplay = !strncmp(sc, "aArea_", 6) && rb::CameraIfFresh();
    if (gameplay) { int g = GaugeNow(); if (g >= 0) g_lastGauge = g; }
    ULONGLONG now = GetTickCount64();
    // LP2: the results scene
    bool results = !strcmp(sc, "aCampaignResult");
    if (!results) g_gaveBack = false;
    if (results && !g_up && !g_busy && !g_gaveBack) Open(false);
    // LP1: Forge's mission cleared (checked once a second; status is a bigger read)
    static ULONGLONG lastLp1;
    if (!g_up && !g_busy && Lp1MissionOn() && now - lastLp1 > 1000) {
        lastLp1 = now;
        door::Json j = Lp1MissionJson("status");
        bool cleared = j.flag("cleared");
        // lead 2026-11-03 (Chris: "the game ends abruptly"): the report opens [UI] ReportDelay seconds (default 10)
        // after the LP1 clear, so the boss's death / the gate rising / the music play out first
        if (cleared && !g_wasCleared) { clearTick = now; Log("report: LP1 mission cleared: report in %d s", IniInt(L"UI", L"ReportDelay", 10)); }
        if (cleared && clearTick && now - clearTick >= (ULONGLONG)IniInt(L"UI", L"ReportDelay", 10) * 1000) {
            clearTick = 0;
            Lp1MissionClosePanel();
            Open(true);
        }
        if (!cleared) clearTick = 0;
        g_wasCleared = cleared;
    }
    int req = g_req.exchange(0);
    if (req && g_busy) req = 0;  // one action at a time
    if (req) {
        if (req == 1 || req == 2) g_release = true;  // LP2's flow may leave now (restart keeps it held: Warp loads over it)
        g_busy = req;
        g_busyTick = now;
        std::string why;
        if (req == 1 && g_lp1) Log("report: next mission (LP1): %s", Lp1MissionNextNow(&why) ? "requested" : why.c_str());
        else if (req == 1) Log("report: next level: answering LP2's results screens until the scene moves on");
        else if (req == 2) Log("report: quit to main menu (%s)", g_lp1 ? "now" : "after LP2's results flow, so it saves");
        else if (req == 3) { IngameRequestAction(3); Log("report: restart mission"); }
        if (req == 2 && g_lp1) ToTitle();
    }
    int busy = g_busy;
    if (busy == 1 || busy == 2) {
        if (results && !g_lp1 && now - g_pressTick > 350) { g_pressTick = now; PressDecide(); }
        if (results && !g_lp1 && now - g_busyTick > 20000) {  // LP2's screens didn't take our presses: give them back
            g_up = false; g_busy = 0; g_gaveBack = true;
            Log("report: LP2's results screens didn't move on in 20 s: showing LP2's own screens (input back to them)");
            return;
        }
        if (!results && !g_lp1 && busy == 2 && strcmp(sc, "aTitle")) { Log("report: results flow done (scene %s) -> title", sc); ToTitle(); }
    }
    if (busy) {  // the report goes once the scene has moved on (LP2), or a moment after the request (LP1)
        bool done = g_lp1 ? now - g_busyTick > 2500 : (!results && now - g_busyTick > 800);
        if (done) {
            g_up = false;
            g_busy = 0;
            g_wasCleared = false;
            Log("report: closed (scene %s)", sc);
        }
    }
    if (g_up && !busy && !results && !g_lp1 && !g_test && strcmp(sc, "aCampaignResult")) {  // left without us (shouldn't happen)
        g_up = false;
        Log("report: closed: LP2 left the results scene by itself (%s)", sc);
    }
}

bool ReportDoor(const char* what, double v) {
    if (!g_on) return false;
    if (!strcmp(what, "open")) { Open(v == 1); g_test = true; return true; }  // test: show it now (1 = as for LP1)
    if (!strcmp(what, "action")) { if (!g_up || v < 1 || v > 3) return false; g_req = (int)v; return true; }
    if (!strcmp(what, "results")) {  // test: LP2's own results scene from gameplay (sPlanetArea vtable +0x24, aCampaignResult)
        __try {
            u8* area = *(u8**)0x018D0CD4;
            using F = void(__thiscall*)(void*, void*);
            ((F)(*(void***)area)[9])(area, (void*)0x01854D70);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    return false;
}

// ---------------------------------------------------------------- drawing (Present thread)
namespace {
const char* kActs[4] = {"NEXT LEVEL", "CHANGE LOADOUT", "RESTART MISSION", "QUIT TO MAIN MENU"};
bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}
void RT(ImDrawList* dl, Font f, float r, float y, ImU32 c, const char* s) { Text(dl, f, ImVec2(r - TextWidth(f, s), y), c, s); }
std::string FitS(Font f, std::string s, float w) {
    if (TextWidth(f, s.c_str()) <= w) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str()) > w) s.pop_back();
    return s + "...";
}
std::string Clock(float sec) { char b[32]; int s = (int)sec; sprintf_s(b, "%d:%02d", s / 60, s % 60); return b; }

std::vector<std::string> Awards(const PartyRow& r, const std::vector<PartyRow>& all, const StatLine& ch) {
    std::vector<std::string> a;
    int maxScore = 0, maxKills = 0, maxDmg = 0;
    for (auto& o : all) { maxScore = (std::max)(maxScore, o.score); maxKills = (std::max)(maxKills, o.kills); maxDmg = (std::max)(maxDmg, o.damage); }
    if (r.score > 0 && r.score == maxScore) a.push_back("MVP");
    if (r.kills > 0 && r.kills == maxKills) a.push_back("Most Kills");
    if (r.damage > 0 && r.damage == maxDmg) a.push_back("Heavy Hitter");
    if (r.deaths == 0 && ch.seconds > 60.f && r.present) a.push_back("Untouchable");
    if (r.you && ch.posts >= 2) a.push_back("Signal Boost");
    if (r.you && ch.killsInVs >= 5) a.push_back("Ironclad");
    return a;
}
}  // namespace

void ReportFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    // lead 2026-11-03 (Chris: the report stayed up after QUIT TO MAIN MENU): its close step runs in ReportGameThread
    // (the sPlanetArea update), which doesn't run at the title, so close it here once the title is up
    if (!strcmp(Scene(), "aTitle")) {
        g_up = false; g_busy = 0; g_release = false; g_holding = false;
        g_wasCleared = true; clearTick = 0;   // the LP1 status stays "cleared" until the next mission loads: don't reopen
        Log("report: closed (title is up)");
        return;
    }
    if (CustomActive()) {  // CHANGE LOADOUT: Tailor's screen over the report; back here when it closes
        unsigned nav = in.nav;
        if (in.rclick) nav |= NavBack;
        CustomFrame(dl, W, H, dt, in, nav);
        return;
    }
    Report r;
    { std::lock_guard<std::mutex> l(g_lock); r = g_rep; }
    g_t += dt;
    float a = fminf(1.f, g_t * 4.f);
    // lead 2026-11-02: an LP1 clear opens the report in the middle of the fight (Space = jump and the mouse button =
    // fire are also accept here): no input for its first 1.5 s, so a press meant for the game can't pick NEXT LEVEL
    bool armed = g_t >= (g_lp1 ? 1.5f : 0.4f);
    unsigned nav = armed ? in.nav : 0u;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 7, 11, (int)(205 * a)));  // LP2's results soldier stays faint
    float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    bool wide = band >= H * 0.62f;
    float lx, lw, rx, rw, top = H * 0.17f, bottom = H * 0.80f;
    if (wide) { lx = H * 0.07f; lw = band - H * 0.11f; rx = W - band + H * 0.04f; rw = band - H * 0.11f; }
    else { float x0 = (W - fminf(W, center)) * 0.5f + H * 0.06f, ww = fminf(W, center) - H * 0.12f; lx = x0; lw = ww * 0.56f; rx = x0 + ww * 0.60f; rw = ww * 0.40f; }
    // heading
    Text(dl, Font::Title, ImVec2(lx, H * 0.05f), Alpha(col::Ice, a), "ACTION REPORT", FontSize(Font::Title) * 0.1f);
    AccentLine(dl, ImVec2(lx, H * 0.05f + FontSize(Font::Title) * 1.3f), H * 0.2f, a);
    Text(dl, Font::Small, ImVec2(lx, H * 0.12f), Alpha(col::OrangeText, a), FitS(Font::Small, r.title + "   -   " + r.sub, lw).c_str());
    float pad = H * 0.025f;
    Panel(dl, ImVec2(lx - pad, top - pad), ImVec2(lx + lw + pad, bottom), a);
    Panel(dl, ImVec2(rx - pad, top - pad), ImVec2(rx + rw + pad, bottom), a);
    // players
    {
        float x = lx, y = top, w = lw;
        Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), "SQUAD", FontSize(Font::Item) * 0.08f);
        y += H * 0.06f;
        float cK = x + w * 0.46f, cD = x + w * 0.58f, cM = x + w * 0.72f, cA = x + w * 0.86f, cS = x + w;
        Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "PLAYER");
        RT(dl, Font::Small, cK, y, Alpha(col::OrangeText, a), "KILLS");
        RT(dl, Font::Small, cD, y, Alpha(col::OrangeText, a), "DEATHS");
        RT(dl, Font::Small, cM, y, Alpha(col::OrangeText, a), "DAMAGE");
        RT(dl, Font::Small, cA, y, Alpha(col::OrangeText, a), "ACCURACY");
        RT(dl, Font::Small, cS, y, Alpha(col::OrangeText, a), "SCORE");
        y += H * 0.035f;
        auto rows = r.s.party;
        std::stable_sort(rows.begin(), rows.end(), [](const PartyRow& p, const PartyRow& q) { return p.score > q.score; });
        float rh = H * 0.072f;
        for (auto& p : rows) {
            if (y > bottom - rh) break;
            ImVec2 p0(x - H * 0.008f, y - H * 0.006f), p1(x + w, y + rh - H * 0.01f);
            dl->AddRectFilled(p0, p1, Alpha(p.you ? IM_COL32(255, 122, 26, 55) : IM_COL32(20, 28, 38, 170), a));
            if (p.you) dl->AddRectFilled(ImVec2(p0.x - H * 0.004f, p0.y), ImVec2(p0.x, p1.y), Alpha(col::Orange, a));
            Text(dl, Font::Body, ImVec2(x, y), Alpha(p.you ? col::OrangeText : col::Ice, a), FitS(Font::Body, p.name, cK - x - w * 0.1f).c_str());
            char b[24];
            sprintf_s(b, "%d", p.kills); RT(dl, Font::Body, cK, y, Alpha(col::Ice, a), b);
            sprintf_s(b, "%d", p.deaths); RT(dl, Font::Body, cD, y, Alpha(col::Ice, a), b);
            sprintf_s(b, "%d", p.damage); RT(dl, Font::Body, cM, y, Alpha(col::Ice, a), b);
            RT(dl, Font::Body, cA, y, Alpha(col::Muted, a), "-");
            sprintf_s(b, "%d", p.score); RT(dl, Font::Body, cS - H * 0.008f, y, Alpha(col::Ice, a), b);
            std::string aw;
            for (auto& s : Awards(p, rows, r.s.chapter)) aw += (aw.empty() ? "" : "   ") + s;
            if (!aw.empty()) Text(dl, Font::Small, ImVec2(x, y + FontSize(Font::Body) * 1.15f), Alpha(col::Orange, a), FitS(Font::Small, aw, w).c_str());
            y += rh;
        }
        Text(dl, Font::Small, ImVec2(x, bottom - H * 0.045f), Alpha(col::Muted, a),
             FitS(Font::Small, "Score: 100 a kill, 1 per 10 damage, 300 a data post, -50 a death. Accuracy isn't tracked yet.", w).c_str());
    }
    // chapter
    {
        float x = rx, y = top, w = rw;
        Text(dl, Font::Item, ImVec2(x, y), Alpha(col::Ice, a), "MISSION", FontSize(Font::Item) * 0.08f);
        y += H * 0.06f;
        const StatLine& c = r.s.chapter;
        char v[64];
        auto row = [&](const char* k, const std::string& val, ImU32 col_ = 0) {
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), k);
            RT(dl, Font::Small, x + w, y, Alpha(col_ ? col_ : col::Ice, a), val.c_str());
            y += H * 0.03f;
        };
        row("Time", Clock(c.seconds));
        sprintf_s(v, "%d  (%d humans, %d Akrid, %d VS)", c.kills, c.killsHm, c.killsAk, c.killsVs); row("Your kills", v);
        sprintf_s(v, "%d", (int)c.damage); row("Your damage", v);
        sprintf_s(v, "%d", c.deaths); row("Your deaths", v);
        sprintf_s(v, "%d", c.posts); row("Data posts", v);
        if (r.gauge >= 0) { sprintf_s(v, "%d%%", r.gauge); row("Battle Gauge at the end", v, r.gauge <= 25 ? IM_COL32(235, 80, 70, 255) : col::OrangeText); }
        if (r.s.lp2.ok && !g_lp1) {
            sprintf_s(v, "Akrid %d  humans %d  VS %d  GJ %.0f", r.s.lp2.killAkS + r.s.lp2.killAkM, r.s.lp2.killHm, r.s.lp2.killVs, r.s.lp2.gjPoint);
            row("LP2's count", v);
            sprintf_s(v, "%d", r.s.lp2.retry); row("Retries", v);
        }
        y += H * 0.015f;
        Text(dl, Font::Small, ImVec2(x, y), Alpha(col::OrangeText, a), "CHALLENGES");
        y += H * 0.032f;
        int shown = 0;
        for (auto& ch : r.ch) {
            if (!ch.doneNow) continue;
            Text(dl, Font::Small, ImVec2(x, y), Alpha(col::Ice, a), FitS(Font::Small, "Completed: " + ch.name + "  -  " + ch.text, w).c_str());
            y += H * 0.028f;
            shown++;
        }
        if (!shown) {  // the closest ones
            for (auto& ch : r.ch) {
                if (shown >= 3 || y > bottom - H * 0.06f) break;
                if (ch.type == "nodeaths" || ch.type == "time" || ch.target <= 0) continue;
                sprintf_s(v, "%s  %d / %d", ch.name.c_str(), ch.progress, ch.target);
                Text(dl, Font::Small, ImVec2(x, y), Alpha(col::IceDim, a), FitS(Font::Small, v, w).c_str());
                y += H * 0.028f;
                shown++;
            }
        }
    }
    // actions
    int busy = g_busy;
    float by = bottom + H * 0.04f, bh = H * 0.06f, gap = H * 0.015f;
    float total = wide ? (W - lx * 2.f) : (rx + rw - lx);
    float bw = fminf((total - gap * 3.f) / 4.f, H * 0.42f);
    if (wide) bw = fminf(bw, (rw + pad - gap) * 0.5f);  // two under each panel, inside the band
    float bx = wide ? lx : lx;
    if (!busy) {
        if (nav & (NavRight | NavDown)) g_sel = (g_sel + 1) % 4;
        if (nav & (NavLeft | NavUp)) g_sel = (g_sel + 3) % 4;
    }
    bool accept = !busy && (nav & NavAccept);
    for (int i = 0; i < 4; i++) {
        // 32:9: two buttons under each panel (the middle stays clear); 16:9: one row
        float x0 = bx + i * (bw + gap);
        if (wide) x0 = i < 2 ? lx + i * (bw + gap) : rx + (i - 2) * (bw + gap);
        ImVec2 b0(x0, by), b1(x0 + bw, by + bh);
        bool hov = !busy && Inside(in, b0, b1);
        if (hov && in.mouseMoved) g_sel = i;
        if (hov && in.click && armed) { g_sel = i; accept = true; }  // lead 2026-11-02: armed
        bool sel = g_sel == i;
        dl->AddRectFilled(b0, b1, Alpha(sel ? IM_COL32(255, 122, 26, 75) : IM_COL32(14, 20, 28, 220), a));
        dl->AddRect(b0, b1, Alpha(sel ? col::Orange : col::SteelEdge, a));
        if (i == 0) dl->AddRectFilled(ImVec2(b0.x, b1.y - H * 0.004f), ImVec2(b1.x, b1.y), Alpha(col::Orange, a));  // the default
        std::string t = FitS(Font::Body, kActs[i], bw - H * 0.02f);
        float tw = TextWidth(Font::Body, t.c_str());
        Text(dl, Font::Body, ImVec2(x0 + (bw - tw) * 0.5f, by + (bh - FontSize(Font::Body)) * 0.5f), Alpha(sel ? col::OrangeText : col::Ice, a), t.c_str());
    }
    if (accept) {
        if (g_sel == 1) { CustomOpen(); Log("report: change loadout"); }
        else g_req = g_sel == 0 ? 1 : g_sel == 2 ? 3 : 2;
        InputReset();
    }
    const char* hint = busy == 1 ? (g_lp1 ? "Loading the next mission..." : "Saving and loading the next chapter...")
                     : busy == 2 ? "Saving, then back to the main menu..." : busy == 3 ? "Restarting the mission..."
                     : in.pad ? "A  select     D-PAD  move" : "ENTER  select     ARROWS  move";
    Text(dl, Font::Small, ImVec2(lx, by + bh + H * 0.025f), Alpha(busy ? col::OrangeText : col::IceDim, a), hint);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
}
