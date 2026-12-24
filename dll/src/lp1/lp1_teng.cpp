// Thermal 2026-11-24: the THERMAL ENERGY host rule (Modifiers > THERMAL ENERGY, LPC.ini [Rules] ThermalEnergy =
// Normal | LP1 drain | Infinite; default Normal = LP2's own rules). Chris 2026-11-24: T-ENG drain is a choice in the
// gameplay modifiers; the host picks it and the host's choice applies to every player.
//
// "LP1 drain" = LP1's own T-ENG rules for your character, in both campaigns (LP1 stages and LP2 chapters alike):
//  - drain: LP1 0x0070E4D0 / 0x0099E400: a timer (+0x13C of the uHm00 param record) loses diff x kind per LP1 frame;
//    at 0 it restarts at 10 and T-ENG loses 1 x dt. Difficulty x (0x009A3320): Easy 0.7, Normal 1, Hard 2.5,
//    Extreme 3; kind x (table 0x00CA0C80 by unit +0xBE4: on foot 0, LP1 VSs 1 -> both 1.0).
//  - empty gauge: LP1 0x00701970 / 0x0099E480: with T-ENG at 0, life loses 3 x dt every 6 ticks; it kills.
//  - heal: LP1 0x00842980 state machine: life < max and T-ENG left -> wait 10 ticks (0x0083D300) -> heal
//    (0x0083D3F0) every LP1 frame: life >= 30 %: +7 life, T-ENG -3.5 each time a 2.0 timer runs out at 3 / tick;
//    below 30 %: +2 life, T-ENG -1 at 1 / tick; until full or T-ENG 0; no cool-down.
//  - pickups (pending T-ENG +0x1228 flowing in at 4.5 / tick) and the 9999 cap are the same in LP2 (0x009C3CA0
//    +0x18E8, mEnergyMax): LP2's own code keeps doing them.
// LP1 runs these per frame with dt in 1/30 s ticks, and real LP1 on PC caps itself at 120 fps (dt 0.25: measured in
// game\LP1n, every running LP1 copy 119.6 fps). The heal's life part and the timers' quantization depend on that frame
// rate, so we replay LP1 at fixed 120 Hz steps from LP2's unit dt (cUnit +0x14, the same 1/30 s ticks; 0 while paused).
// Measured in real LP1 (Normal, s104, game\LP1n; work\scratch\thermal\lp1\run*.jsonl): drain 3.0 / s (Hard 7.5, Easy
// 2.0: the timer steps), heal >= 30 % +840 life / s for 140 T-ENG / s, below 30 % +240 / s for 15 / s, heal starts
// 0.33 s after a hit, empty gauge -3.75 life / s, death at 0 (MISSION FAILED), pickups flow in at 135 / s.
//
// Where it hooks (LP2, your own character only: the unit LP2 itself treats as the local player, 0x01852068 /
// 0x0185206C, the same test as its addEnergy 0x009C3AC0):
//  - 0x009C3CA0 LP2's energy update (per unit per frame; port of LP1 0x0070E4D0): after it, the LP1 drain and the
//    empty-gauge life loss. In a VS LP2's own over-time VS drain is replaced by LP1's ([LP1Test] TengVsDrain).
//    LP1 life amounts scale to your mLifeMax (LP1's Wayne 1000, LP2 characters 100).
//  - LP2's heal state machine (driver 0x00C778C0; port of LP1 0x00842980) keeps running (its glow and sounds), with
//    LP1's numbers: start test 0x00C54E50, delay 0x00C54EE0, start 0x00C76D60, step 0x00C54FC0, end 0x00C55340.
// "Infinite": T-ENG held at its max for your character. "Normal": nothing changes (LP2).
// HUD: LP2's cockpit reads mEnergy itself, so the T-ENG gauge (ours and LP2's) shows the drain. lp1_vsonly.cpp (s223,
// on foot with no T-ENG after the gate = death) reads the same gauge and works with any mode.
// Switches: [Rules] ThermalEnergy (host rule, live: re-read every second); [LP1Test] TengVsDrain=1 (0 = keep LP2's own
// VS drain in LP1 drain mode), TengHitLp1=1 (T-ENG lost to hits as LP1). Notes: notes\engine\units-and-characters.md "T-ENG rules (Thermal)", notes\lp1-missions.md.
#include "../lpc.h"
#include "lp1_teng.h"
#include "../mods.h"   // Mods1 2026-12-23: VS ENERGY
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <atomic>
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: no LP1 drain in Construct's EMPTY profile

#pragma intrinsic(_ReturnAddress)

namespace {

typedef unsigned char u8;
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- LP2 addresses / fields
constexpr uintptr_t kLocal1 = 0x01852068, kLocal2 = 0x0185206C;   // LP2's local player units (0x009C3AC0 tests)
constexpr uintptr_t kInfoManager = 0x01852238;                    // +0x5E0 difficulty: 3 Easy, 0 Normal, 1 Hard, 2 Extreme
constexpr int kCat = 0x1F, kDt = 0x14, kLifeMax = 0x18D4, kEnergyMax = 0x18E0, kEnergy = 0x18E4, kPending = 0x18E8;
constexpr int kCtrl = 0xCD0;                                       // 1 = player-side character (LP1 +0xD86)
constexpr int kHealState = 0x21CC, kHealTimer = 0x21D0, kHealCool = 0x21D4, kHealDelay = 0x21D8;
constexpr int kHealLifeBonus = 0x21DC, kHealEnergyBonus = 0x21E0;
constexpr uintptr_t kHealStartReturn = 0x00C77906;                // the main machine's call of 0x00C54E50 (state 0)

// ---- LP1's numbers (see the top)
constexpr float kStep = 0.25f;           // one LP1 frame at its 120 fps cap, in 1/30 s ticks
constexpr float kDrainEvery = 10.f, kDrainAmount = 1.f;   // param record +0x140 / +0x148 (same in +0x144 / +0x14A)
constexpr float kEmptyEvery = 6.f, kEmptyAmount = 3.f;    // +0x150 / +0x158 (same in +0x154 / +0x15A)
constexpr float kHealWait = 10.f;        // 0x00842980 state 1 timer +0x18E0
constexpr float kHealEvery = 2.f;        // 0x0083D340 / 0x0083D3F0 timer +0x18D8
constexpr float kHealSplit = 0.3f;
constexpr float kLp1LifeMax = 1000.f;   // LP1's Wayne (uHm00 1000 of 1000); life amounts scale to your mLifeMax (LP2: 100)
const float kDiffMul[4] = {0.7f, 1.f, 2.5f, 3.f};  // LP1 level 0..3 (Easy .. Extreme), 0x009A3320
const float kKindMul[2] = {1.f, 1.f};              // 0x00CA0C80[unit +0xBE4]: on foot (0) 1.0, LP1 VSs (1) 1.0

// ---- settings
std::wstring g_ini;
int g_vsDrain = 1;

// ---- host rules (co-op): our xlive.dll carries the host's [Rules] in the session lobby (lobby data "rules").
// The hand-over inside the process is two environment variables (no extra xlive exports / ordinals):
// LPC_HOST_RULES_OUT = our [Rules] (xlive publishes it while we host), LPC_HOST_RULES_IN = "v1" line + the host's
// rules (xlive sets it while we are a client in a session with a lobby; absent otherwise). xlive\src\emu_session.cpp.
std::recursive_mutex g_rulesLock;
DWORD g_rulesPoll;
std::string g_pushed = "-";   // what we last gave xlive to publish ("-" = nothing yet)
std::string g_hostText;          // the host's rules (guest only)
bool g_guest;
// Roar7 2026-12-23: +1 whenever what HostRule() answers can have changed (the host's rules, guest or not, our own
// [Rules]); readers that cache a rule (lp1_loadout.cpp ReadRule) re-read on a new number instead of waiting out their own timer
std::atomic<unsigned> g_rulesGen{1};
std::string g_genMine = "-";
TengMode g_mode = TengMode::Normal;
bool g_modeHost;
TengMode g_logged = (TengMode)-1;
bool g_loggedHost;

std::string Narrow(const wchar_t* w) {
    char b[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof(b), nullptr, nullptr);
    return n > 0 ? std::string(b) : std::string();
}

std::string LocalRule(const char* key) {
    wchar_t wk[64], v[256];
    MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 64);
    GetPrivateProfileStringW(L"Rules", wk, L"", v, 256, g_ini.c_str());
    return Narrow(v);
}

std::string RulesSection() {   // "Key=Value\n..." of LPC.ini [Rules]
    static wchar_t buf[16384];
    DWORD n = GetPrivateProfileSectionW(L"Rules", buf, 16384, g_ini.c_str());
    std::string out;
    for (DWORD i = 0; i < n;) {
        const wchar_t* line = buf + i;
        size_t len = wcslen(line);
        if (!len) break;
        if (line[0] != L';') out += Narrow(line) + "\n";
        i += (DWORD)len + 1;
    }
    return out;
}

void PollRules() {   // at most once a second; game thread or UI thread
    std::lock_guard<std::recursive_mutex> l(g_rulesLock);
    DWORD now = GetTickCount();
    if (g_rulesPoll && now - g_rulesPoll < 1000) return;
    g_rulesPoll = now;
    std::string mine = RulesSection();   // xlive publishes it only while we host a session
    if (mine != g_pushed) { SetEnvironmentVariableA("LPC_HOST_RULES_OUT", mine.c_str()); g_pushed = mine; }
    bool guest = false;
    std::string text;
    static char in[16384];
    DWORD n = GetEnvironmentVariableA("LPC_HOST_RULES_IN", in, sizeof(in));
    if (n >= 3 && n < sizeof(in) && !strncmp(in, "v1\n", 3)) { guest = true; text.assign(in + 3, n - 3); }
    // Roar7 2026-12-23, test only: [LP1Test] GuestRules = the "host's" rules as "Key=Value|Key=Value": this copy reads
    // HostRule() as a co-op guest would (its own [Rules] ignored), for one-copy tests of what a guest gets. Empty = off.
    // A real session's rules (above) win.
    static bool fakeGuest;
    bool fake = false;
    if (!guest) {
        wchar_t fw[4096];
        GetPrivateProfileStringW(L"LP1Test", L"GuestRules", L"", fw, 4096, g_ini.c_str());
        if (fw[0]) {
            guest = fake = true;
            text = Narrow(fw);
            for (char& c : text) if (c == '|') c = '\n';
            text += "\n";
        }
    }
    if (guest != g_guest || fake != fakeGuest)
        Log("teng: host rules %s", fake ? "from [LP1Test] GuestRules (test: read as a co-op guest)"
                                   : guest ? "from the session host (co-op guest)" : "from LPC.ini (offline / host)");
    if (guest != g_guest || text != g_hostText || mine != g_genMine) g_rulesGen++;   // Roar7 2026-12-23
    g_genMine = mine;
    fakeGuest = fake;
    g_guest = guest;
    g_hostText = text;
    // the mode
    bool fromHost = false;
    std::string v = HostRule("ThermalEnergy", &fromHost);
    TengMode m = TengMode::Normal;
    if (!_stricmp(v.c_str(), "LP1 drain") || !_stricmp(v.c_str(), "LP1") || !_stricmp(v.c_str(), "Drain") || v == "1")
        m = TengMode::Lp1Drain;
    else if (!_stricmp(v.c_str(), "Infinite") || v == "2")
        m = TengMode::Infinite;
    g_mode = m;
    g_modeHost = fromHost;
    if (m != g_logged || fromHost != g_loggedHost) {
        g_logged = m;
        g_loggedHost = fromHost;
        Log("teng: THERMAL ENERGY = %s (%s)", TengModeName(m), fromHost ? "the host's rule" : "[Rules] ThermalEnergy");
    }
}

// ---- which units are yours
bool IsLocal(u8* u) {
    u8 *a = nullptr, *b = nullptr;
    Rd((void*)kLocal1, &a);
    Rd((void*)kLocal2, &b);
    return u && (u == a || u == b);
}
int Lp1Level() {   // LP2 difficulty -> LP1 level 0..3 (lp1_marks.cpp Level())
    u8* im = nullptr;
    u8 d = 0;
    if (!Rd((void*)kInfoManager, &im) || !im || !Rd(im + 0x5E0, &d)) return 1;
    switch (d) { case 3: return 0; case 0: return 1; case 1: return 2; case 2: return 3; default: return 1; }
}
float GetLife(u8* u) {   // uCharacterBase::getLife 0x009B6F80 (thiscall; life is stored XOR-ed)
    __try { return ((float(__fastcall*)(u8*, void*))0x009B6F80)(u, nullptr); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1.f; }
}
void SetLife(u8* u, float v) {   // uCharacterBase::setLife 0x009B6FA0 (thiscall, RET 4; through cheats' god hook)
    __try { ((void(__fastcall*)(u8*, void*, float))0x009B6FA0)(u, nullptr, v); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool Dead(u8* u) {   // the check LP2's heal uses (vtable +0x2F0 == 1)
    __try {
        u8* vt = *(u8**)u;
        return ((char(__fastcall*)(u8*, void*)) * (void**)(vt + 0x2F0))(u, nullptr) == 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}

// per-unit LP1 timers (your character and your VS)
struct Track { u8* unit = nullptr; float drainAcc = 0, drainT = kDrainEvery, emptyT = kEmptyEvery, healAcc = 0; DWORD seen = 0; };
Track g_track[4];
Track& T(u8* u) {
    Track* old = &g_track[0];
    for (auto& t : g_track) {
        if (t.unit == u) { t.seen = GetTickCount(); return t; }
        if (t.seen < old->seen) old = &t;
    }
    *old = Track();
    old->unit = u;
    old->seen = GetTickCount();
    return *old;
}

// stats for the door / scenario
struct Stats { double drained = 0, emptyLoss = 0, healLife = 0, healEnergy = 0, hitLoss = 0; int heals = 0, steps = 0, hits = 0; } g_st;

// ---- Flow3 2026-11-25: LP1's start T-ENG after a rebuild of your character (mission start, Retry)
constexpr float kLp1StartEnergy = 1000.f;
std::atomic<ULONGLONG> g_startAt{0};   // 0 = nothing armed
std::string g_startWhy;
int g_startSets = 0;
float g_startWas = -1.f;
bool LifeOf(u8* u, float* out) {   // uCharacterBase mLife getter 0x009B6F80 (stored XORed)
    using GetLife_t = float(__thiscall*)(void*);
    __try { *out = ((GetLife_t)0x009B6F80)(u); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void ApplyStart(u8* u) {
    float e = 0, emax = 0, life = 0;
    u8 cat = 0;
    if (!Rd(u + kCat, &cat) || cat != 1 || !Rd(u + kEnergy, &e) || !Rd(u + kEnergyMax, &emax) || !LifeOf(u, &life) || !(life > 0.f))
        return;   // not your character on foot / not alive yet: try again next update
    g_startAt = 0;
    float v = emax > 0.f && emax < kLp1StartEnergy ? emax : kLp1StartEnergy;
    Wr(u + kEnergy, v);
    g_startWas = e;
    g_startSets++;
    Log("teng: LP1 start value: T-ENG %.0f -> %.0f (%s; LP1 rebuilds your character, cInfoGame::loadContinue 0x009A3940)",
        e, v, g_startWhy.c_str());
}

// ---- 0x009C3CA0 LP2's energy update (thiscall, one stack arg, RET 4)
typedef int(__fastcall* Energy_t)(u8*, void*, int);
Energy_t oEnergy;
int __fastcall hkEnergy(u8* u, void* edx, int a) {
    if (!IsLocal(u)) return oEnergy(u, edx, a);   // every unit comes through here: the cheap test first
    if (ULONGLONG at = g_startAt.load()) {   // Flow3: the start value once, after LP2's own update this frame
        if ((ULONGLONG)(LpcTestNow() * 1000.0) >= at) { int r = oEnergy(u, edx, a); ApplyStart(u); return r; }   // Turbo: test clock
    }
    TengMode m = TengModeNow();
    if (m == TengMode::Normal) return oEnergy(u, edx, a);
    float e0 = 0, p0 = 0;
    Rd(u + kEnergy, &e0);
    Rd(u + kPending, &p0);
    int r = oEnergy(u, edx, a);
    float e = 0, p = 0, emax = 0, dt = 0;
    u8 cat = 0;
    if (!Rd(u + kEnergy, &e) || !Rd(u + kPending, &p) || !Rd(u + kEnergyMax, &emax) || !Rd(u + kDt, &dt) || !Rd(u + kCat, &cat))
        return r;
    if (m == TengMode::Infinite) {
        if (emax > 0.f && e < emax) Wr(u + kEnergy, emax);
        return r;
    }
    if (cat == 2 && g_vsDrain) {   // a VS: take LP2's own over-time drain back (pickups that flowed in stay)
        float flowed = p0 > p ? p0 - p : 0.f;
        float lp2 = e - e0 - flowed;
        if (lp2 < 0.f) e -= lp2;
        if (emax > 0.f && e > emax) e = emax;
    }
    if (!(dt > 0.f) || dt > 10.f) { Wr(u + kEnergy, e); return r; }
    Track& t = T(u);
    float mul = kDiffMul[Lp1Level()] * kKindMul[cat == 2 ? 1 : 0];
    if (cat == 2) mul *= ModsVsEnergy();   // Mods1 2026-12-23: VS ENERGY (1 = Normal)
    float lifeLoss = 0.f, eStart = e;
    t.drainAcc += dt;
    for (int n = 0; t.drainAcc >= kStep && n < 400; n++) {
        t.drainAcc -= kStep;
        g_st.steps++;
        t.drainT -= mul;
        if (t.drainT <= 0.f) {
            t.drainT = kDrainEvery;
            e -= kDrainAmount * kStep;
            if (e < 0.f) e = 0.f;
        }
        if (e <= 0.f && cat == 1) {   // empty gauge: life drains (LP1 0x00701970; on foot only, a VS throws you out)
            t.emptyT -= kStep;
            if (t.emptyT <= 0.f) { t.emptyT = kEmptyEvery; lifeLoss += kEmptyAmount * kStep; }
        }
    }
    g_st.drained += eStart - e;
    Wr(u + kEnergy, e);
    float lmax = 0.f;
    if (lifeLoss > 0.f && Rd(u + kLifeMax, &lmax) && lmax > 0.f) {
        lifeLoss *= lmax / kLp1LifeMax;
        float life = GetLife(u);
        if (life > 0.f) {
            float nl = life - lifeLoss;
            SetLife(u, nl > 0.f ? nl : 0.f);
            g_st.emptyLoss += lifeLoss;
            if (nl <= 0.f) Log("teng: LP1 drain: your T-ENG ran out and so did your life (LP1 0x00701970)");
        }
    }
    return r;
}

bool Lp1Heal(u8* u) { return IsLocal(u) && TengModeNow() == TengMode::Lp1Drain; }

// T-ENG lost to hits (Diff2 2026-12-10, Vs9 2026-12-22). LP1 damageCore 0x00716950 at 0x007172CF: a hit on the unit the
// local player controls (not invincible) costs it damage x 0.01 (0x00C5CE00) T-ENG when it is a VS (category 2, every
// level) or the level is Extreme. LP2 kept the rule at the end of its own damage core (0x009D6635, call of addEnergy
// 0x009C3AC0 at 0x009D667E, x 0.01 = 0x0136B6FC), but its damage is LP1's / 10 (life 100 / 600 instead of 1000 / 6000):
// a tenth of LP1's loss. In LP1 drain mode that one call is scaled to LP1's damage, for you on foot and in your VS.
// (Diff2 first took the on-foot loss itself, on top of LP2's own tenth: 1.1x.) [LP1Test] TengHitLp1=1 (0 = LP2's tenth).
constexpr uintptr_t kHitLossReturn = 0x009D6683;
constexpr float kLp1PerLp2Damage = 10.f;
typedef bool(__fastcall* AddEnergy_t)(u8*, void*, float);
AddEnergy_t oAddEnergy;
int g_hitLp1 = 1;
bool __fastcall hkAddEnergy(u8* u, void* edx, float d) {
    if ((uintptr_t)_ReturnAddress() != kHitLossReturn || !(d < 0.f))
        return oAddEnergy(u, edx, ModsVsSpend(u, (uintptr_t)_ReturnAddress(), d));   // Mods1 2026-12-23: VS ENERGY
    if (g_hitLp1 && IsLocal(u) && TengModeNow() == TengMode::Lp1Drain) d *= kLp1PerLp2Damage;
    float e0 = 0.f, e1 = 0.f;
    Rd(u + kEnergy, &e0);
    bool r = oAddEnergy(u, edx, d);
    if (IsLocal(u) && Rd(u + kEnergy, &e1)) { g_st.hitLoss += e0 - e1; g_st.hits++; }
    return r;
}

// ---- 0x00C54E50 heal start test (thiscall, one stack arg, RET 4)
typedef bool(__fastcall* HealStart_t)(u8*, void*, int);
HealStart_t oHealStart;
bool __fastcall hkHealStart(u8* u, void* edx, int a) {
    if ((uintptr_t)_ReturnAddress() != kHealStartReturn || !Lp1Heal(u)) return oHealStart(u, edx, a);
    u8 ctrl = 0;
    float e = 0, max = 0;
    if (!Rd(u + kCtrl, &ctrl) || ctrl != 1 || !Rd(u + kEnergy, &e) || !(e > 0.f) || !Rd(u + kLifeMax, &max)) return false;
    if (Dead(u)) return false;
    float life = GetLife(u);
    return life > 0.f && life < max;   // LP1 0x0083D280: life below max with T-ENG left
}
// ---- 0x00C54EE0 heal delay (fastcall)
typedef void(__fastcall* HealVoid_t)(u8*);
HealVoid_t oHealDelay, oHealBegin, oHealEnd;
void __fastcall hkHealDelay(u8* u) {
    oHealDelay(u);
    if (Lp1Heal(u)) Wr(u + kHealDelay, kHealWait);   // LP1: 10 ticks
}
void __fastcall hkHealBegin(u8* u) {
    oHealBegin(u);
    { void Lp1UnitSfxHealBegin(void*); Lp1UnitSfxHealBegin(u); }   // Sound11: LP1's heal-start SE (HM_COMMON_00 32, lp1_unitsfx.cpp)
    if (Lp1Heal(u)) { Wr(u + kHealTimer, kHealEvery); T(u).healAcc = 0.f; g_st.heals++; }
}
void __fastcall hkHealEnd(u8* u) {
    oHealEnd(u);
    if (Lp1Heal(u)) Wr(u + kHealCool, 0.f);           // LP1 has no cool-down
}
// ---- 0x00C54FC0 heal step (thiscall, char, RET 4): true = keep healing
typedef bool(__fastcall* HealStep_t)(u8*, void*, char);
HealStep_t oHealStep;
bool __fastcall hkHealStep(u8* u, void* edx, char second) {
    if (second || !Lp1Heal(u)) return oHealStep(u, edx, second);
    u8 ctrl = 0;
    float e = 0, max = 0, dt = 0, timer = 0, lifeBonus = 0, eBonus = 0;
    if (Dead(u) || !Rd(u + kCtrl, &ctrl) || ctrl != 1 || !Rd(u + kEnergy, &e) || !(e > 0.f)) return false;
    if (!Rd(u + kLifeMax, &max) || !(max > 0.f) || !Rd(u + kDt, &dt) || !Rd(u + kHealTimer, &timer)) return false;
    Rd(u + kHealLifeBonus, &lifeBonus);
    Rd(u + kHealEnergyBonus, &eBonus);
    float life = GetLife(u);
    if (!(life > 0.f)) return false;
    float life0 = life, e0 = e;
    Track& t = T(u);
    if (dt > 0.f && dt < 10.f) t.healAcc += dt;
    while (t.healAcc >= kStep) {
        t.healAcc -= kStep;
        if (!(e > 0.f)) break;
        bool hi = life / max >= kHealSplit;
        timer -= (hi ? 3.f : 1.f) * kStep;
        if (timer <= 0.f) {
            e -= (hi ? 3.5f : 1.f) + eBonus;
            eBonus = 0.f;
            if (e < 0.f) e = 0.f;
            timer = kHealEvery;
        }
        life += (hi ? 7.f : 2.f) * (max / kLp1LifeMax) + lifeBonus;
        lifeBonus = 0.f;
        if (life >= max) { life = max; break; }
    }
    Wr(u + kHealTimer, timer);
    Wr(u + kHealLifeBonus, 0.f);
    Wr(u + kHealEnergyBonus, 0.f);
    if (ModsFreeHealing()) e = e0;   // Mods1 2026-12-23: FREE HEALING
    Wr(u + kEnergy, e);
    if (life != life0) SetLife(u, life);
    g_st.healLife += life - life0;
    g_st.healEnergy += e0 - e;
    return life < max && e > 0.f;
}

}  // namespace

// ================================================================ API
const char* TengModeName(TengMode m) {
    switch (m) { case TengMode::Lp1Drain: return "LP1 drain"; case TengMode::Infinite: return "Infinite"; default: return "Normal"; }
}
TengMode TengModeNow() {
    PollRules();
    if (g_mode == TengMode::Lp1Drain && CProfileEmptyNow()) return TengMode::Normal;   // Forge9m 2026-12-22: Construct EMPTY: LP1 drain held
    return g_mode;
}
bool TengModeFromHost() { PollRules(); return g_modeHost; }
unsigned HostRulesGen() { PollRules(); return g_rulesGen; }   // Roar7 2026-12-23

std::string HostRule(const char* key, bool* fromHost) {
    std::lock_guard<std::recursive_mutex> l(g_rulesLock);
    // Roar7 2026-12-23: the channel polled here too (at most once a second), not only by the T-ENG code: a guest's
    // copy of the host's rules was as fresh as the last energy update or door read that happened to poll it
    PollRules();
    if (fromHost) *fromHost = g_guest;
    if (!g_guest) return LocalRule(key);
    size_t kl = strlen(key), pos = 0;   // the host's "Key=Value\n" lines; a key the host lacks = its default ("")
    while (pos < g_hostText.size()) {
        size_t end = g_hostText.find('\n', pos);
        if (end == std::string::npos) end = g_hostText.size();
        std::string line = g_hostText.substr(pos, end - pos);
        if (line.size() > kl && line[kl] == '=' && !_strnicmp(line.c_str(), key, kl)) {
            std::string v = line.substr(kl + 1);
            while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
            return v;
        }
        pos = end + 1;
    }
    return "";
}

// door / scenario read-outs: teng.mode (0 Normal, 1 LP1 drain, 2 Infinite), teng.fromHost, teng.drained ...
bool TengDoorGet(const char* name, double* v) {
    if (!strcmp(name, "teng.mode")) { *v = (double)(int)TengModeNow(); return true; }
    if (!strcmp(name, "teng.fromHost")) { *v = TengModeFromHost() ? 1 : 0; return true; }
    if (!strcmp(name, "teng.level")) { *v = Lp1Level(); return true; }
    if (!strcmp(name, "teng.drained")) { *v = g_st.drained; return true; }
    if (!strcmp(name, "teng.emptyLoss")) { *v = g_st.emptyLoss; return true; }
    if (!strcmp(name, "teng.healLife")) { *v = g_st.healLife; return true; }
    if (!strcmp(name, "teng.healEnergy")) { *v = g_st.healEnergy; return true; }
    if (!strcmp(name, "teng.heals")) { *v = g_st.heals; return true; }
    if (!strcmp(name, "teng.steps")) { *v = g_st.steps; return true; }
    if (!strcmp(name, "teng.hitLoss")) { *v = g_st.hitLoss; return true; }   // Diff2: T-ENG lost to hits (Extreme / VS)
    if (!strcmp(name, "teng.hitDrains")) { *v = g_st.hits; return true; }
    if (!strcmp(name, "teng.startSets")) { *v = g_startSets; return true; }   // Flow3: LP1 start values set
    if (!strcmp(name, "teng.startWas")) { *v = g_startWas; return true; }     // Flow3: T-ENG before the last one
    if (!strcmp(name, "teng.startArmed")) { *v = g_startAt.load() ? 1 : 0; return true; }
    return false;
}

void Lp1TengStartValue(const char* why, double delay) {
    g_startWhy = why ? why : "?";
    g_startAt = (ULONGLONG)(LpcTestNow() * 1000.0) + (ULONGLONG)(delay * 1000.0);   // Turbo 2026-11-29: the test clock (lpc.h)
}

void Lp1TengInstall() {
    static bool done;
    if (done) return;
    done = true;
    g_ini = g_gameDir + L"\\LPC.ini";
    g_vsDrain = GetPrivateProfileIntW(L"LP1Test", L"TengVsDrain", 1, g_ini.c_str());
    g_hitLp1 = GetPrivateProfileIntW(L"LP1Test", L"TengHitLp1", 1, g_ini.c_str());
    HookCode((void*)0x009C3AC0, (void*)hkAddEnergy, (void**)&oAddEnergy, "uCharacterBase::addEnergy 0x009C3AC0 (Vs9: LP1's T-ENG loss on hits)");
    bool ok = HookCode((void*)0x009C3CA0, (void*)hkEnergy, (void**)&oEnergy, "LP2 energy update 0x009C3CA0 (Thermal: LP1 T-ENG drain)");
    ok &= HookCode((void*)0x00C54E50, (void*)hkHealStart, (void**)&oHealStart, "heal start test 0x00C54E50 (Thermal: LP1 heal)");
    ok &= HookCode((void*)0x00C54EE0, (void*)hkHealDelay, (void**)&oHealDelay, "heal delay 0x00C54EE0 (Thermal: LP1 heal)");
    ok &= HookCode((void*)0x00C76D60, (void*)hkHealBegin, (void**)&oHealBegin, "heal begin 0x00C76D60 (Thermal: LP1 heal)");
    ok &= HookCode((void*)0x00C54FC0, (void*)hkHealStep, (void**)&oHealStep, "heal step 0x00C54FC0 (Thermal: LP1 heal)");
    ok &= HookCode((void*)0x00C55340, (void*)hkHealEnd, (void**)&oHealEnd, "heal end 0x00C55340 (Thermal: LP1 heal)");
    if (!ok) Log("ERROR: teng: hooks incomplete: THERMAL ENERGY may only partly work");
    g_rulesPoll = 0;
    PollRules();
    Log("teng: THERMAL ENERGY host rule installed: [Rules] ThermalEnergy = %s ([LP1Test] TengVsDrain=%d TengHitLp1=%d)", TengModeName(g_mode), g_vsDrain, g_hitLp1);
}
