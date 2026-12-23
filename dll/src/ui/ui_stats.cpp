// Stats, scoreboard and challenges for the in-game menu (Atrium, 2026-11-02). Notes: notes\ingame-menu.md.
//
// Kills and deaths are our own counters, made by watching units (game thread, every frame, IngameGameThread):
//   sPlanetUnit (g 0x018D0CD0) move lines at +0x20, 0x18 bytes each, first unit +0xC, next unit +0xC;
//   line 13 PL_CHAR = you and the AI partners, line 23 CHARACTER = everyone else.
//   cUnit +0x1C type id, top byte = category (1 human, 2 Vital Suit, 3 Akrid).
//   uCharacterBase mLife: getter 0x009B6F80 (__thiscall, returns float; the stored value is XORed, always use it).
//   uCharacterBase +0x18D0 mpHitInfoChar (classref): the character that hit this one last = who gets the kill.
//   A unit whose life goes from > 0 to <= 0 died. You = the local player character *(0x01852078) (its PDA is at
//   +0x6C0) or the unit the camera follows (a Vital Suit you drive).
// LP2's own chapter numbers (shown next to ours): cInfoGame mSingleWork in sInfoManager (g 0x01852238) +0x3E0:
//   mGetEnergy +0x304, mGjPoint +0x2E4, mKillEmAk_S +0x33C, mKillEmAk_M +0x340, mKillEmHm +0x344, mKillEmVs +0x348,
//   mMissionTimer +0x34C (f32, frames at 30/s), mRetryNum +0x350 (s16). (class_fields.csv; old-menus.md G)
// Data posts: sGameManager +0x52AB8 mNickNamePlayStatArea.mNN_CounterPostStartNum (posts you started in this area).
// Everything is stored in our own file game\<copy>\LPCStats.ini, per player; never in Capcom's save.
// Challenges are data: LPCChallenges.ini (written with the default set on first use).
#include "ui_ingame.h"
#include "../lpc.h"
#include "../rebuild/rebuild.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct never writes stats / challenges
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace {

typedef unsigned char u8;
std::mutex g_lock;
StatLine g_ch, g_life;
bool g_lifeLoaded, g_dirty;
std::string g_key, g_player;

struct Slot { int kills = 0, deaths = 0; float damage = 0.f; bool present = false; };
u8* g_slotUnit[16];          // unit each slot controls now (0 = you: your character or the VS the camera follows)
u8* g_slotCam;
Slot g_slots[16];          // 0 = you, 1.. = partners in PL_CHAR order (this chapter); 15 = the AI partners' Vital Suits
std::string g_slotName[16];  // LP2's names for the partners ("Death Summer"), from sNetRuleMediator
bool g_vsRow;              // slot 15 has been used this chapter (a VS that isn't yours got a kill; pilot not resolved)

struct Seen { DWORD type; bool alive; unsigned gen; };
std::unordered_map<u8*, Seen> g_units;
unsigned g_gen;
int g_logged;              // first deaths are logged with their classes (attribution check)

u8* g_energyUnit;
float g_lastEnergy = -1.f;
DWORD g_lastPosts = 0xFFFFFFFF;

std::vector<Challenge> g_chal;
bool g_chalLoaded;

std::wstring StatsIni() { return g_gameDir + L"\\LPCStats.ini"; }
std::wstring ChalIni() { return g_gameDir + L"\\LPCChallenges.ini"; }

// ---------------------------------------------------------------- guarded reads (no C++ objects in these)
using GetLife_t = float(__thiscall*)(u8*);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;

bool LifeOf(u8* u, float* out) {
    __try { *out = GetLife(u); return std::isfinite(*out); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
const char* ClassOf(u8* u) {  // getDTI = vtable slot 4; MtDTI name at +4
    Lp2LockSnap lp2snap66;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = u8*(__fastcall*)(void*, void*);
        u8* dti = ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap66, "ui_stats.cpp:66")) { return "?"; }
}

struct UnitRec { u8* u; DWORD type; float life; u8* hitBy; };
int ReadLine(int line, UnitRec* out, int max) {  // units of category 1..3 on one move line
    int n = 0;
    __try {
        u8* su = *(u8**)0x018D0CD0;
        if (!su) return 0;
        u8* u = *(u8**)(su + 0x20 + line * 0x18 + 0xC);
        for (int guard = 0; u && n < max && guard < 4096; guard++, u = *(u8**)(u + 0xC)) {
            DWORD t = *(DWORD*)(u + 0x1C);
            u8 cat = (u8)(t >> 24);
            if (cat < 1 || cat > 3) continue;
            float life;
            if (!LifeOf(u, &life)) continue;
            out[n].u = u; out[n].type = t; out[n].life = life; out[n].hitBy = *(u8**)(u + 0x18D0);
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// player records: sGameManager's 16 at 0x01852080 (the local one also at 0x01852078): +10 player index (s8),
// +0x480 uCtrlPlayer whose +0x40 is the unit that player controls (the human, or the VS they drive).
// Names: sNetRuleMediator (0x01852850) +0x174 + index * 0x7C (LP2's AI names, gamertags online). (Vista, notes\hud.md)
struct RecInfo { u8* unit; int idx; bool local; char name[32]; };
int ReadRecords(RecInfo* out) {
    int n = 0;
    __try {
        u8* local = *(u8**)0x01852078;
        u8* nr = *(u8**)0x01852850;
        for (int r = 0; r < 16; r++) {
            u8* rec = ((u8**)0x01852080)[r];
            if (!rec) continue;
            u8* ctrl = *(u8**)(rec + 0x480);
            if (!ctrl) continue;
            RecInfo& i = out[n];
            i.unit = *(u8**)(ctrl + 0x40);
            i.idx = (signed char)rec[10];
            i.local = rec == local;
            i.name[0] = 0;
            if (nr && i.idx >= 0 && i.idx < 16) {
                const char* s = (const char*)(nr + 0x174 + i.idx * 0x7C);
                int k = 0;
                for (; k < 31 && s[k]; k++) i.name[k] = s[k];
                i.name[k] = 0;
            }
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
u8* Me() {
    RecInfo r[16];
    int n = ReadRecords(r);
    for (int i = 0; i < n; i++) if (r[i].local) return r[i].unit;
    return nullptr;
}
u8* CamModel() {
    u8* c = (u8*)rb::CameraIfFresh();
    u8* m = nullptr;
    if (c) Rd(c + 0x200, &m);
    return m;
}
u8 Cat(u8* u) { DWORD t = 0; return u && Rd(u + 0x1C, &t) ? (u8)(t >> 24) : 0; }

// ---------------------------------------------------------------- chapter key
const char* const kCutsceneOnly[] = {"aArea_2_18", "aArea_4_06", "aArea_6_22", "aArea_6_24", "aArea_6_25",
                                     "aArea_6_26", "aArea_6_23", "aArea_6_06", "aArea_6_27", "aArea_6_28"};
std::string ChapterKey() {
    u8* gm = nullptr;
    if (!Rd((void*)0x018520C0, &gm) || !gm) return "";
    u8 ep = 0, area = 0;
    Rd(gm + 0x257, &ep); Rd(gm + 0x25A, &area);
    if (ep == 1 && area == 8 && Lp1TablesLoaded()) {  // an LP1 stage (every one borrows aArea_1_08)
        std::string t = Lp1CurrentTable();
        size_t p = t.find("_s");
        std::string st = p != std::string::npos ? t.substr(p + 1, 4) : t;
        return "lp1 " + st;
    }
    for (unsigned i = 0; i < 0xC2; i++) {
        const u8* b = (const u8*)(0x017465F8 + i * 16);
        if (b[1] == ep && b[3] == area) { char k[32]; sprintf_s(k, "lp2 %d-%d", ep, b[2]); return k; }
    }
    char k[32];
    sprintf_s(k, "lp2 %d-%02d", ep, area);
    return k;
}

void Add(StatLine& d, const StatLine& s) {
    d.kills += s.kills; d.killsHm += s.killsHm; d.killsAk += s.killsAk; d.killsVs += s.killsVs;
    d.killsInVs += s.killsInVs; d.deaths += s.deaths; d.posts += s.posts;
    d.vsSeconds += s.vsSeconds; d.seconds += s.seconds; d.tengCollected += s.tengCollected;
}

// ---------------------------------------------------------------- lifetime file
int IniI(const std::wstring& sec, const wchar_t* k, const std::wstring& file) {
    return (int)GetPrivateProfileIntW(sec.c_str(), k, 0, file.c_str());
}
float IniF(const std::wstring& sec, const wchar_t* k, const std::wstring& file) {
    wchar_t b[64];
    GetPrivateProfileStringW(sec.c_str(), k, L"0", b, 64, file.c_str());
    return (float)_wtof(b);
}
void IniW(const std::wstring& sec, const wchar_t* k, double v, const std::wstring& file) {
    wchar_t b[64];
    swprintf_s(b, (v == floor(v)) ? L"%.0f" : L"%.1f", v);
    WritePrivateProfileStringW(sec.c_str(), k, b, file.c_str());
}
std::wstring W(const std::string& s) {
    wchar_t w[256];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 256);
    return w;
}

void LoadLifetime() {
    if (g_lifeLoaded) return;
    g_lifeLoaded = true;
    std::wstring sec = L"Lifetime." + W(g_player), f = StatsIni();
    g_life.kills = IniI(sec, L"Kills", f); g_life.killsHm = IniI(sec, L"KillsHuman", f);
    g_life.killsAk = IniI(sec, L"KillsAkrid", f); g_life.killsVs = IniI(sec, L"KillsVitalSuit", f);
    g_life.killsInVs = IniI(sec, L"KillsInVitalSuit", f); g_life.deaths = IniI(sec, L"Deaths", f);
    g_life.posts = IniI(sec, L"DataPosts", f); g_life.vsSeconds = IniF(sec, L"VitalSuitSeconds", f);
    g_life.seconds = IniF(sec, L"Seconds", f); g_life.tengCollected = IniF(sec, L"TEngCollected", f);
    g_life.damage = IniF(sec, L"Damage", f);
}

// ---------------------------------------------------------------- challenges (data: LPCChallenges.ini)
const char* kDefaultChallenges =
    "; Lost Planet Combined challenges (our file, not Capcom's). One section per challenge.\r\n"
    "; Type: nodeaths (finish a chapter without dying), time (finish a chapter in Value minutes),\r\n"
    ";       kills / hmkills / akkills / vskills (Value kills in one chapter: all / humans / Akrid / from a Vital Suit),\r\n"
    ";       posts (start Value data posts in one chapter). Results: LPCStats.ini [Challenges.<player>].\r\n"
    "[untouchable]\r\nName=Untouchable\r\nText=Finish a chapter without dying.\r\nType=nodeaths\r\nValue=0\r\n"
    "[speedrun]\r\nName=Against the Clock\r\nText=Finish a chapter in under 15 minutes.\r\nType=time\r\nValue=15\r\n"
    "[ironclad]\r\nName=Ironclad\r\nText=Get 10 kills from a Vital Suit in one chapter.\r\nType=vskills\r\nValue=10\r\n"
    "[exterminator]\r\nName=Exterminator\r\nText=Kill 25 Akrid in one chapter.\r\nType=akkills\r\nValue=25\r\n"
    "[warpath]\r\nName=Warpath\r\nText=Get 50 kills in one chapter.\r\nType=kills\r\nValue=50\r\n"
    "[signal]\r\nName=Signal Boost\r\nText=Start 3 data posts in one chapter.\r\nType=posts\r\nValue=3\r\n";

std::string IniStrA(const wchar_t* sec, const wchar_t* key, const std::wstring& file) {
    wchar_t w[512];
    GetPrivateProfileStringW(sec, key, L"", w, 512, file.c_str());
    char a[1024];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    return a;
}

void LoadChallenges() {
    if (g_chalLoaded) return;
    g_chalLoaded = true;
    std::wstring f = ChalIni();
    if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (FILE* fp = _wfopen(f.c_str(), L"wb")) { fputs(kDefaultChallenges, fp); fclose(fp); }
        Log("stats: wrote the default challenge set to LPCChallenges.ini");
    }
    wchar_t names[4096];
    DWORD n = GetPrivateProfileSectionNamesW(names, 4096, f.c_str());
    std::wstring res = L"Challenges." + W(g_player);
    for (wchar_t* p = names; p < names + n && *p; p += wcslen(p) + 1) {
        Challenge c;
        char id[128];
        WideCharToMultiByte(CP_UTF8, 0, p, -1, id, sizeof(id), nullptr, nullptr);
        c.id = id;
        c.name = IniStrA(p, L"Name", f);
        c.text = IniStrA(p, L"Text", f);
        c.type = IniStrA(p, L"Type", f);
        c.value = (int)GetPrivateProfileIntW(p, L"Value", 0, f.c_str());
        if (c.name.empty()) c.name = c.id;
        c.timesDone = (int)GetPrivateProfileIntW(res.c_str(), p, 0, StatsIni().c_str());
        g_chal.push_back(c);
    }
    Log("stats: %zu challenges from LPCChallenges.ini", g_chal.size());
}

void RecordChallenge(Challenge& c) {  // caller holds g_lock
    c.doneNow = true;
    c.timesDone++;
    if (CProfileNoProgress()) { CProfileRefused("stats challenge"); return; }   // Forge9m 2026-12-22
    IniW(L"Challenges." + W(g_player), W(c.id).c_str(), c.timesDone, StatsIni());
    Log("stats: challenge '%s' done (%d times now)", c.name.c_str(), c.timesDone);
}

void UpdateChallenges() {  // caller holds g_lock
    for (auto& c : g_chal) {
        int prog = 0, target = c.value;
        if (c.type == "kills") prog = g_ch.kills;
        else if (c.type == "hmkills") prog = g_ch.killsHm;
        else if (c.type == "akkills") prog = g_ch.killsAk;
        else if (c.type == "vskills") prog = g_ch.killsInVs;
        else if (c.type == "posts") prog = g_ch.posts;
        else if (c.type == "nodeaths") { prog = g_ch.deaths; target = 0; c.failed = g_ch.deaths > 0; }
        else if (c.type == "time") { prog = (int)(g_ch.seconds / 60.f); c.failed = g_ch.seconds > c.value * 60.f; }
        c.progress = prog;
        c.target = target;
        bool instant = c.type != "nodeaths" && c.type != "time";
        if (instant && !c.doneNow && target > 0 && prog >= target) RecordChallenge(c);
    }
}

void NewChapter(const std::string& key, const char* why) {  // caller holds g_lock
    if (!g_key.empty() && (g_ch.kills || g_ch.deaths || g_ch.seconds > 5.f))
        Log("stats: chapter %s ended (%s): %.0f s, %d kills (%d hm, %d ak, %d vs, %d from a VS), %d deaths, %d posts",
            g_key.c_str(), why, g_ch.seconds, g_ch.kills, g_ch.killsHm, g_ch.killsAk, g_ch.killsVs, g_ch.killsInVs,
            g_ch.deaths, g_ch.posts);
    g_key = key;
    g_ch = StatLine();
    for (auto& s : g_slots) s = Slot();
    g_vsRow = false;
    for (auto& c : g_chal) { c.doneNow = false; c.failed = false; }
    g_lastPosts = 0xFFFFFFFF;
    g_lastEnergy = -1.f;
    Log("stats: chapter %s (%s)", key.c_str(), why);
}

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / double(f.QuadPart);
}

}  // namespace

std::string StatsPlayer() {
    if (!g_player.empty()) return g_player;
    wchar_t w[128];
    GetPrivateProfileStringW(L"UI", L"PlayerName", L"", w, 128, (g_gameDir + L"\\LPC.ini").c_str());
    char a[256];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    std::string n = a;
    if (n.empty()) { char b[64]; DWORD sz = sizeof(b); n = GetUserNameA(b, &sz) ? b : "Player"; }
    return n;
}

// LiveUnit 2026-11-30: forget the slot units, the T-ENG unit and the unit table at the area exit (game thread, before LP2
// frees the old area's units): a new stage's unit at an old address was taken for a squad unit (damage not counted), the
// new character at the old one's address counted a "T-ENG rise" between the two, and a table entry could miss a death.
static void StatsAreaExit() {
    std::lock_guard<std::mutex> l(g_lock);
    for (auto& u : g_slotUnit) u = nullptr;
    g_slotCam = nullptr;
    g_energyUnit = nullptr;
    g_units.clear();
}

void StatsTick(bool paused) {
    static bool hooked = (AreaExitAddHook(&StatsAreaExit, "ui_stats"), true);
    (void)hooked;
    static double last;
    double t = Now();
    float dt = last > 0 ? (float)(t - last) : 0.f;
    last = t;
    if (dt > 0.25f) dt = 0.25f;
    if (g_player.empty()) g_player = StatsPlayer();
    const char* scene = CurrentScene();
    bool gameplay = scene && !strncmp(scene, "aArea_", 6) && rb::CameraIfFresh();
    std::lock_guard<std::mutex> l(g_lock);
    {   // Forge9m 2026-12-22: after a Construct session (no progress written) the lifetime totals and challenges are read
        // from LPCStats.ini again, so nothing counted in Construct is saved later
        static bool wasBlocked;
        const bool blocked = CProfileNoProgress();
        if (wasBlocked && !blocked) {
            g_lifeLoaded = false;
            g_chal.clear();
            g_chalLoaded = false;
            g_dirty = false;
            Log("stats: Construct session over: lifetime totals and challenges read again (nothing from it is kept)");
        }
        wasBlocked = blocked;
    }
    LoadLifetime();
    LoadChallenges();
    static ULONGLONG lastGameplay;
    if (gameplay) lastGameplay = GetTickCount64();
    if (scene && !strcmp(scene, "aCampaignResult")) {  // LP2 chapter end (results flow)
        static std::string endedKey;
        // only straight out of gameplay (Warp / menu paths that pass a results scene don't count)
        if (!g_key.empty() && endedKey != g_key && GetTickCount64() - lastGameplay < 15000) {
            Log("stats: chapter %s finished (results screen, %.0f s, %d deaths)", g_key.c_str(), g_ch.seconds, g_ch.deaths);
            endedKey = g_key;
            for (auto& c : g_chal) {
                if (c.doneNow) continue;
                if (c.type == "nodeaths" && g_ch.deaths == 0 && g_ch.seconds > 30.f) RecordChallenge(c);
                if (c.type == "time" && g_ch.seconds > 30.f && g_ch.seconds <= c.value * 60.f) RecordChallenge(c);
            }
            g_dirty = true;
        }
    }
    if (!gameplay) return;
    std::string key = ChapterKey();
    if (!key.empty() && key != g_key) NewChapter(key, "entered");
    if (paused) return;
    g_ch.seconds += dt; g_life.seconds += dt;

    u8* me = Me();
    u8* cam = CamModel();
    bool inVs = Cat(cam) == 2;
    if (inVs) { g_ch.vsSeconds += dt; g_life.vsSeconds += dt; }

    // T-ENG collected: rises of your character's mEnergy (+0x18E4)
    float e = -1.f;
    if (me && Rd(me + 0x18E4, &e) && std::isfinite(e)) {
        if (me == g_energyUnit && g_lastEnergy >= 0.f && e > g_lastEnergy && e - g_lastEnergy < 5000.f) {
            g_ch.tengCollected += e - g_lastEnergy; g_life.tengCollected += e - g_lastEnergy;
        }
        g_energyUnit = me; g_lastEnergy = e;
    }
    // data posts started (this area's counter; resets with the area)
    u8* gm = nullptr;
    DWORD posts = 0;
    if (Rd((void*)0x018520C0, &gm) && gm && Rd(gm + 0x52AB8, &posts)) {
        if (g_lastPosts != 0xFFFFFFFF && posts > g_lastPosts && posts - g_lastPosts < 4) {
            g_ch.posts += posts - g_lastPosts; g_life.posts += posts - g_lastPosts; g_dirty = true;
            Log("stats: data post started (%u in this area)", posts);
        }
        g_lastPosts = posts;
    }

    // units: party (PL_CHAR 13) and everyone else (CHARACTER 23)
    static UnitRec party[16], others[768];
    int np = ReadLine(13, party, 16), no = ReadLine(23, others, 768);
    g_gen++;
    // slots: 0 = you (the local player record), 1.. = the other player records in order (AI partners, later
    // co-op players); a record's unit is the human or the VS it drives, so a partner's VS kill is that partner's
    static RecInfo recs[16];
    int nrec = ReadRecords(recs);
    auto slotOf = [&](u8* u) -> int {
        if (!u) return -1;
        if (u == me || u == cam) return 0;
        for (int i = 0, k = 1; i < nrec; i++) {
            if (recs[i].local) continue;
            if (recs[i].unit == u) return k < 15 ? k : -1;
            k++;
        }
        return -1;
    };
    for (auto& s : g_slots) s.present = false;
    g_slots[0].present = true;
    for (auto& u : g_slotUnit) u = nullptr;
    g_slotUnit[0] = me;
    g_slotCam = cam;
    for (int i = 0, k = 1; i < nrec; i++) if (!recs[i].local && k < 15) g_slotUnit[k++] = recs[i].unit;
    for (int i = 0, k = 1; i < nrec; i++) {
        if (recs[i].local || k >= 15) continue;
        g_slots[k].present = true;
        if (recs[i].name[0]) g_slotName[k] = recs[i].name;
        k++;
    }
    g_slots[15].present = g_vsRow;

    auto visit = [&](UnitRec& r, bool isParty) {
        bool alive = r.life > 0.f;
        auto it = g_units.find(r.u);
        if (it == g_units.end() || it->second.type != r.type) { g_units[r.u] = {r.type, alive, g_gen}; return; }
        bool died = it->second.alive && !alive;
        it->second.alive = alive;
        it->second.gen = g_gen;
        if (!died) return;
        u8 cat = (u8)(r.type >> 24);
        if (isParty) {
            int s = slotOf(r.u);
            if (s >= 0) g_slots[s].deaths++;
            if (s == 0) { g_ch.deaths++; g_life.deaths++; }
        } else {
            int s = slotOf(r.hitBy);
            if (s < 0 && r.hitBy && Cat(r.hitBy) == 2) {  // a Vital Suit: yours when the camera follows it,
                if (r.hitBy == cam) s = 0;                // else (seen in 1-08) an AI partner's: the squad's VS row
                else { s = 15; g_vsRow = true; }
            }
            if (s >= 0) g_slots[s].kills++;
            if (s == 0) {
                g_ch.kills++; g_life.kills++;
                int& byCat = cat == 1 ? g_ch.killsHm : cat == 2 ? g_ch.killsVs : g_ch.killsAk;
                int& byCatL = cat == 1 ? g_life.killsHm : cat == 2 ? g_life.killsVs : g_life.killsAk;
                byCat++; byCatL++;
                if (inVs) { g_ch.killsInVs++; g_life.killsInVs++; }
            }
        }
        g_dirty = true;
        if (g_logged < 40) {
            g_logged++;
            Log("stats: %s %s died (type %08X), hit last by %s %p -> %s", isParty ? "party" : "enemy", ClassOf(r.u),
                r.type, r.hitBy ? ClassOf(r.hitBy) : "-", r.hitBy,
                isParty ? (slotOf(r.u) == 0 ? "your death" : "partner death")
                        : (slotOf(r.hitBy) == 0 || (r.hitBy && r.hitBy == cam)) ? "your kill"
                        : slotOf(r.hitBy) > 0 ? "partner kill" : "nobody's");
        }
    };
    for (int i = 0; i < np; i++) visit(party[i], true);
    for (int i = 0; i < no; i++) visit(others[i], false);
    // LiveUnit 2026-11-30: the line copies are this tick's scratch: don't leave unit pointers in them for the next stage
    memset(party, 0, np * sizeof(UnitRec));
    memset(others, 0, no * sizeof(UnitRec));
    memset(recs, 0, nrec * sizeof(RecInfo));
    if (g_gen % 120 == 0)  // forget units that are gone
        for (auto it = g_units.begin(); it != g_units.end();) it = it->second.gen + 2 < g_gen ? g_units.erase(it) : std::next(it);
    UpdateChallenges();
}

void StatsChapterReset(const char* why) {
    std::lock_guard<std::mutex> l(g_lock);
    NewChapter(g_key, why);
}

void StatsSave() {
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_dirty || !g_lifeLoaded || g_player.empty()) return;
    if (CProfileNoProgress()) { CProfileRefused("stats"); return; }   // Forge9m 2026-12-22: Construct writes no stats
    g_dirty = false;
    std::wstring sec = L"Lifetime." + W(g_player), f = StatsIni();
    IniW(sec, L"Kills", g_life.kills, f); IniW(sec, L"KillsHuman", g_life.killsHm, f);
    IniW(sec, L"KillsAkrid", g_life.killsAk, f); IniW(sec, L"KillsVitalSuit", g_life.killsVs, f);
    IniW(sec, L"KillsInVitalSuit", g_life.killsInVs, f); IniW(sec, L"Deaths", g_life.deaths, f);
    IniW(sec, L"DataPosts", g_life.posts, f); IniW(sec, L"VitalSuitSeconds", g_life.vsSeconds, f);
    IniW(sec, L"Seconds", g_life.seconds, f); IniW(sec, L"TEngCollected", g_life.tengCollected, f);
    IniW(sec, L"Damage", (double)(long long)g_life.damage, f);
}

StatsSnapshot StatsNow() {
    StatsSnapshot s;
    {
        std::lock_guard<std::mutex> l(g_lock);
        s.chapter = g_ch;
        s.lifetime = g_life;
        s.chapterKey = g_key;
        s.player = g_player;
        int partner = 0;
        for (int i = 0; i < 16; i++) {
            if (!g_slots[i].present && !g_slots[i].kills && !g_slots[i].deaths) continue;
            PartyRow r;
            r.you = i == 0;
            r.present = g_slots[i].present;
            char n[64];
            if (r.you) r.name = g_player.empty() ? "You" : g_player;
            else if (i == 15) r.name = "AI Vital Suits";
            else if (!g_slotName[i].empty()) { r.name = g_slotName[i]; ++partner; }
            else { sprintf_s(n, "AI partner %d", ++partner); r.name = n; }
            r.kills = g_slots[i].kills;
            r.deaths = g_slots[i].deaths;
            r.damage = (int)g_slots[i].damage;
            r.score = r.kills * 100 + r.damage / 10 - r.deaths * 50 + (r.you ? g_ch.posts * 300 : 0);
            if (r.score < 0) r.score = 0;
            s.party.push_back(r);
        }
    }
    u8* im = nullptr;
    if (Rd((void*)0x01852238, &im) && im) {
        u8* g = im + 0x3E0;
        short retry = 0;
        s.lp2.ok = Rd(g + 0x34C, &s.lp2.missionTimer) && Rd(g + 0x304, &s.lp2.getEnergy) && Rd(g + 0x2E4, &s.lp2.gjPoint) &&
                   Rd(g + 0x33C, &s.lp2.killAkS) && Rd(g + 0x340, &s.lp2.killAkM) && Rd(g + 0x344, &s.lp2.killHm) &&
                   Rd(g + 0x348, &s.lp2.killVs) && Rd(g + 0x350, &retry);
        s.lp2.retry = retry;
    }
    return s;
}

std::vector<Challenge> ChallengesNow() {
    std::lock_guard<std::mutex> l(g_lock);
    return g_chal;
}

void ChallengesChapterEnd(const char* how) {
    std::lock_guard<std::mutex> l(g_lock);
    for (auto& c : g_chal) {
        if (c.doneNow) continue;
        if (c.type == "nodeaths" && g_ch.deaths == 0 && g_ch.seconds > 30.f) RecordChallenge(c);
        if (c.type == "time" && g_ch.seconds > 30.f && g_ch.seconds <= c.value * 60.f) RecordChallenge(c);
    }
    g_dirty = true;
    Log("stats: chapter end (%s)", how);
}


// Damage dealt (Chris: per player on the scoreboard): every life drop of an enemy (category 1..3, not in the squad),
// from LP2's life setter 0x009B6FA0 (dev\cheats.cpp hkSetLife calls us with the life before and after), credited to
// the unit's last hitter (uCharacterBase +0x18D0) like the kills. Overkill is cut at 0. Any thread.
void StatsLifeChanged(void* unit, float before, float after) {
    u8* u = (u8*)unit;
    if (!u || !(before > 0.f) || !(after < before)) return;
    u8 cat = 0;
    u8* by = nullptr;
    if (!Rd(u + 0x1F, &cat) || cat < 1 || cat > 3 || !Rd(u + 0x18D0, &by) || !by) return;
    float dmg = before - (after < 0.f ? 0.f : after);
    if (!(dmg > 0.f) || dmg > 1e7f) return;
    std::lock_guard<std::mutex> l(g_lock);
    for (int i = 0; i < 16; i++) if (g_slotUnit[i] == u || (i == 0 && u == g_slotCam)) return;  // the squad's own units
    int s = -1;
    if (by == g_slotUnit[0] || by == g_slotCam) s = 0;
    else for (int i = 1; i < 15; i++) if (g_slotUnit[i] && g_slotUnit[i] == by) { s = i; break; }
    if (s < 0) return;
    g_slots[s].damage += dmg;
    if (s == 0) { g_ch.damage += dmg; g_life.damage += dmg; g_dirty = true; }
}
