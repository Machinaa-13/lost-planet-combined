// LP1 Missions 0 / 1: fixes from Mirror's final audit (Final, 2026-11-08). Notes: notes\lp1-m01-final-audit.md (rows 3, 4,
// 6, 9), notes\lp1-missions.md "Final audit fixes (Final, 2026-11-08)". Measured in real LP1 (game\LP1j, lp1door) and
// in game\LP2x. [LP1Test] FinalFixes=1 (default; 0 = all of this off).
//
// 1. LP1's tutorial hint screens, every LP1 stage. cMissionBase::play (LP1 0x009CE6C0) calls cMissionBase::globalHints
//    (0x009CDD80) every frame while system flags 0x6000000 are clear: global[1] (KIND 1) bit n = "hint wanted", global[2]
//    (KIND 2) bit n = "hint shown". The first n (0..8) with 1/n set and 2/n clear: 2/n is set and the exposition screen
//    (uIdExposition00) is asked for page (n = 0..6 -> 1..7, 7 -> 9, 8 -> 6) through FUN_006687F0 (page, 1, 0). One per
//    frame. That screen pauses LP1 (sUnit lines 0..24) until A is pressed. We set 2/n and log the page; Hint
//    2026-11-24: lp1_hints.cpp shows it (our card, LP2's pause) and holds our LP1 scripting meanwhile.
//    s223: the tutorial Akrid's damage reaction (cThinkEmAk09::damageReaction 0x006E5C20, mission 0) sets 13/15 AND
//    1/1 (global[1] 0x40000000) = page 2 "Thermal Energy (T-ENG) and the Harmonizer". Our stand-in for 13/15 is in
//    stage_s223.cpp; here 1/1 follows it.
// 2. s111: uAk40's set-up (slot 52, 0x0079E9D0: "if stage == 0x111: setMissionFlag(0x2000000, 5)") runs when the unit
//    is created, and LP1 creates a group's units when the group wakes (seen in LP1: unit_spawned at the wake, s104 group
//    42 and s111 group 6). So 13/6 comes with group 6's wake (zone s0), and the hive's iris uOm8300 (opens on 13/6,
//    LP1 0x008839A0) opens then, not at the stage load. LP1's closed iris doesn't stop you: in game\LP1j you walk
//    through it from (763, 1220, -30923) into the hall, h2 and s0 fire, the boss wakes, 13/6, the iris opens (rno
//    0x00010001, 0x00020001 1.3 s later). The door table (lp1_doors.py) now says walk=1 and no setonload for it.
// 3. s104 -> s111: uAk00 variant 5's dtor (0x00728F90) sets [5] 0x20000000 (13/2). In LP1 the roof Akrid (s104 group
//    42) only exists after its wake, so its dtor runs at s104's teardown when you leave (Mirror's LP1 run: 13/2 in the
//    frame the s104 units go). Ours: if group 42 woke in s104, 13/2 is set when the next stage of the mission loads.
// 4. s104 group 42's 4 uOm8601 roof pieces: LP1 creates them at the wake (zone s10); LP2 makes every ObjSet record at
//    the load, so they exist from the start. LP2's uOm8601 (setup 0x00D2CB00) hides a piece with userData[2] != 0 until
//    LP2's word [5] bit (0x80000000 >> userData[2]) is set; Audit's s104 code feeds that bit. Here: any of the group's
//    objects still drawn 1 s after the load is hidden (and logged) until the group has woken and the roof broke
//    (13/1, LP1's "pieces appear and drop"), so nothing of group 42 shows early.
#include "../lpc.h"
#include "mission.h"
#include "lp1_hints.h"   // Hint 2026-11-24
#include "lp1_break.h"   // Roar4 2026-12-22: Lp1WalkSlot (s111's dome hull)
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetMain = 0x018D08AC;      // LP2 g_sMain (sPlanetMain)
constexpr DWORD kPlanetUnit = 0x018D0CD0;      // LP2 sPlanetUnit (move lines at +0x20, 0x18 each, first unit +0xC)
constexpr int kEnemySetFlag = 0x14680;         // LP2 sPlanetMain mEnemySetFlag[4]: group woken

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrU(void* p, unsigned v) { __try { *(unsigned*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }

std::recursive_mutex g_lock;
int g_on = -1;
std::string g_stage;
int g_mission = -1;
// 1. hints
int g_hints;                 // pages asked for since the install (log / status)
bool g_akHint;               // s223: 1/1 already set for this load
// 2. s111
bool g_bossWoke;
// Roar4 2026-12-22: s111's dome hull scr\stage1\s111\ataris111_e3 (ScrList slot 5, lp1_doors.py CODE_COLS). LP1's
// cScr111::vfunc_05 0x009C4E20 registers it and switches it OFF at once; uOm8300::updateDoor 0x008839A0 switches it ON
// on s111 when 13/6 is set (uAk40's set-up at group 6's wake), as the iris shuts. So you walk in through the iris and
// the boss climbs the dome. Ours: slot 5 follows 13/6 on every s111 frame (also off at a load with 13/6 clear, whatever
// the ScrList row says: an old row without mPara3 can't block the entrance), switched in the frame of the wake.
int g_hullSync = 1;          // [LP1Test] S111HullOnWake=1 (0 = leave slot 5 as the ScrList registered it)
int g_hullOn = -1;           // state we put slot 5 in during this load (-1 = not yet)
bool g_hullMissing;          // slot 5 has no collision in this load (logged once)
// With the hull on the entrance is shut: AI partners still in the hive corridor (they follow ~3-8 m behind you, inside
// the 40 m catch-up) were stuck outside for the whole fight. LP1 has no partners (Missions 0 / 1); ours go across the
// iris plane next to you, once a second while the hull is on (party.cpp PartyGatherAcross). [LP1Test] S111HullPartners=1
int g_hullPartners = 1;
double g_hullGatherAt;
const float kIrisPos[3] = {525.f, 1191.f, -31531.f};   // s111 Om[1] uOm8300 (the hive's iris)
const float kIrisIn[3] = {-113.f, 0.f, -1110.f};        // into the hall: (763, 1220, -30923) -> (650, 1568, -32033)
// 3. s104 -> next stage
bool g_roofWoke;             // s104 group 42 woke during this load
bool g_roofPending;          // set 13/2 when the next stage of mission 1 loads
// 4. s104 group 42 objects hidden until the wake
struct Hidden { u8* unit; };
std::vector<Hidden> g_hidden;
bool g_scanned;
double g_loadAt;

bool T(int kind, int no) { return Lp1MissionTest(kind, no); }
void S(int kind, int no, const char* who) { if (!T(kind, no)) Lp1MissionFlag(kind, no, 1, who); }

bool GroupWoken(int g) {   // LP2's mEnemySetFlag bit (our runtime's group wake sets it, mission.cpp Spawn)
    u8* pm = nullptr;
    unsigned w = 0;
    return Rd((void*)kPlanetMain, &pm) && pm && Rd(pm + kEnemySetFlag + (g >> 5) * 4, &w) && (w & (0x80000000u >> (g & 31))) != 0;
}

template <class F> void EachUnit(F f) {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            DWORD fl = 0;
            if (Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2)) f(u, line);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
int UnitGroup(u8* u) { u8 g = 0xFF; Rd(u + 0xCD1, &g); return g; }
bool IsObject(u8* u) { DWORD t = 0; return Rd(u + 0x1C, &t) && (t >> 24) == 0x06; }   // explicit type id: category 6 = Om

// 1. cMissionBase::globalHints 0x009CDD80 (+ FUN_009CDD20): bit n of global[1] / global[2] -> exposition page
void GlobalHints() {
    static const int kPage[9] = {1, 2, 3, 4, 5, 6, 7, 9, 6};
    for (int n = 0; n < 9; n++) {
        if (T(1, n) && !T(2, n)) {
            char who[96];
            _snprintf_s(who, _TRUNCATE, "LP1 hint %d (cMissionBase::globalHints 0x009CDD80)", n);
            S(2, n, who);
            g_hints++;
            Lp1MissionLog("final: LP1 tutorial hint 1/%d -> 2/%d: LP1 shows exposition page %d here and pauses until A "
                          "(uIdExposition00; ours: lp1_hints.cpp)", n, n, kPage[n]);
            Lp1HintRequest(kPage[n], n, who);   // Hint 2026-11-24: drawn by our UI, the game held until it is closed
            return;   // one per frame, like LP1
        }
    }
}

// 4. s104 group 42: hide its objects still drawn before the wake
void ScanRoofPieces() {
    int seen = 0, drawn = 0;
    EachUnit([&](u8* u, int) {
        if (UnitGroup(u) != 42 || !IsObject(u)) return;
        seen++;
        DWORD fl = 0;
        if (!Rd(u + 4, &fl) || !(fl & 0x800)) return;   // 0x800 = Draw
        drawn++;
        if (WrU(u + 4, fl & ~0x800u)) g_hidden.push_back({u});
    });
    Lp1MissionLog("final: s104 group 42 (roof pieces): %d object(s) made at the load by LP2, %d drawn -> hidden until the "
                  "group wakes (LP1 makes them at the wake, zone s10)", seen, drawn);
}
void ShowRoofPieces() {
    int n = 0;
    for (auto& h : g_hidden) {
        DWORD fl = 0;
        // Cine9 2026-12-22: IsObject too: a remembered address, so ask that it is still an object before the write
        if (Rd(h.unit + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2) && IsObject(h.unit) && UnitGroup(h.unit) == 42 && WrU(h.unit + 4, fl | 0x800u)) n++;
    }
    if (!g_hidden.empty()) Lp1MissionLog("final: s104 roof broken (13/1 after group 42's wake): %d roof piece(s) drawn again", n);
    g_hidden.clear();
}

void OnLoad(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_stage = stage ? stage : "";
    int mission = Lp1MissionNumber();
    if (g_roofPending && g_stage != "s104" && mission == g_mission) {
        S(13, 2, "LP1 uAk00 v5 dtor 0x00728F90 (s104's roof Akrid, at s104's teardown)");
        Lp1MissionLog("final: s104's roof Akrid (group 42) woke there: its LP1 dtor sets 13/2 as s104 goes (now in %s)", g_stage.c_str());
    }
    g_roofPending = false;
    g_mission = mission;
    g_akHint = false;
    g_bossWoke = false;
    g_hullOn = -1;
    g_hullMissing = false;
    g_hullGatherAt = 0;
    g_roofWoke = false;
    g_hidden.clear();
    g_scanned = false;
    g_loadAt = 0;
}

void OnFrame(const char* stage, double now, float) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (!g_on || g_stage != (stage ? stage : "")) return;
    if (!g_loadAt) g_loadAt = now;
    GlobalHints();
    if (g_stage == "s223" && !g_akHint && T(13, 15)) {
        g_akHint = true;
        S(1, 1, "LP1 cThinkEmAk09::damageReaction 0x006E5C20 (mission 0: 13/15 + global[1] 0x40000000)");
    }
    if (g_stage == "s111" && !g_bossWoke && GroupWoken(6)) {
        g_bossWoke = true;
        if (!T(13, 6)) {
            S(13, 6, "LP1 uAk40 set-up 0x0079E9D0 (s111: its group 6 woke)");
            Lp1MissionLog("final: s111 boss group 6 woke: uAk40's set-up sets 13/6, the hive's iris opens (LP1 0x008839A0)");
        }
    }
    if (g_stage == "s111" && g_hullSync && !g_hullMissing) {
        int want = T(13, 6) ? 1 : 0;
        if (want != g_hullOn) {
            int id = -1;
            if (Lp1WalkSlot(5, want != 0, &id)) {
                g_hullOn = want;
                Lp1MissionLog("final: s111 dome hull ataris111_e3 (slot 5, sCollision id %d) %s (LP1: off at the stage load, on with 13/6 in uOm8300::updateDoor 0x008839A0)",
                              id, want ? "ON: 13/6 is set" : "OFF: 13/6 clear, you can walk in");
            } else {
                g_hullMissing = true;
                Lp1MissionLog("final: s111 has no collision in ScrList slot 5 (no ataris111_e3 row: run lp1_doors.py s111); nothing to switch");
            }
        }
        if (g_hullOn == 1 && g_hullPartners && now - g_hullGatherAt >= 1.0) {
            g_hullGatherAt = now;
            // the hive corridor: up to 30 m behind the iris, 6 m either side of the way in (the hall's own floor
            // north-west of the iris is 8+ m off that axis: partners fighting there stay put)
            int n = PartyGatherAcross(kIrisPos, kIrisIn, 3000.f, 600.f, 250.f, "s111 dome hull on (entrance shut)");
            if (n) Lp1MissionLog("final: s111 dome hull on: %d partner(s) outside the iris moved in next to you", n);
        }
    }
    if (g_stage == "s104") {
        // LP2 makes the units a few frames after our stage load: scan once after 1 s, before any zone could wake 42
        if (!g_scanned && now - g_loadAt >= 1.0) { g_scanned = true; if (!GroupWoken(42)) ScanRoofPieces(); }
        if (!g_roofWoke && GroupWoken(42)) g_roofWoke = true;
        // LP1's pieces (userData[2] 1) appear when the roof breaks: [5] 0x40000000 = 13/1 (uAk00 state10 step 5)
        if (!g_hidden.empty() && g_roofWoke && T(13, 1)) ShowRoofPieces();
    }
}

void OnUnload(const char* stage) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (stage && !strcmp(stage, "s104") && g_roofWoke) g_roofPending = true;
    if (!g_hidden.empty()) g_hidden.clear();   // LP2 deletes the area's units
}

const Lp1StageHook kHook = {"final: audit fixes (hints, s111 boss flag, s104 roof)", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1FinalInstall() {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    g_on = GetPrivateProfileIntW(L"LP1Test", L"FinalFixes", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    g_hullSync = GetPrivateProfileIntW(L"LP1Test", L"S111HullOnWake", 1, (g_gameDir + L"\\LPC.ini").c_str());
    g_hullPartners = GetPrivateProfileIntW(L"LP1Test", L"S111HullPartners", 1, (g_gameDir + L"\\LPC.ini").c_str());
    Lp1MissionAddHook(&kHook);
    Log("lp1 final: audit fixes %s ([LP1Test] FinalFixes): LP1 hint flags, s111 13/6 at the boss wake, s104 13/2 / roof pieces",
        g_on ? "on" : "off");
}
