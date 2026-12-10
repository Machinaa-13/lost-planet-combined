// Knock-downs: the "LP1-style fewer knock-downs" half of the Hybrid movement preset (Hybrid1, 2026-12-08; parity
// m01-PF12, Chris 2026-12-08: "hybrid movement its the default"). Notes: notes\engine\units-and-characters.md
// "Knock-downs: LP1's rule and the Hybrid preset", notes\lp1-rules\units.md hole 1, damage.md row 14.
//
// Both games pick a player's hit reaction the same way (LP1 cThinkPlHm::vfunc_14 0x006D8A00, LP2 cThinkPlHm::vfunc_18
// 0x0093FC60 -> 0x00926E80 -> standing branch 0x009210F0): after the damage core subtracted the hit's gauge values,
// unit mUCharFlag0 (+0xD90 LP1 / +0xD7C LP2) says gauge B emptied (bit 5) -> knock-down, gauge A emptied (bit 4) ->
// flinch B, else the attack flags (+0x20 of the hit record: 0x2000000 knock-down, 0x10000 stagger, ...). LP2 added
// its own knock-down triggers on top (LP2-only data words of the hit record +0x24 / +0x28, carried weapons, ...): in
// those cases LP2 knocks you down where LP1's rule only flinches you or does nothing.
//
// Here (your character, co-op players and AI partners: every unit LP2 runs with cThinkPlHm): when LP2's choice is a
// knock-down, LP1's rule for the same hit (same unit flags, same hit record) decides: LP1's milder reaction, or LP1's
// knock-down (3, 3) with its get-up. LP2's non-knock-down choices stay (the rule only takes knock-downs away). Only
// the standing branch is ruled (LP2's special states, e.g. on the wire, in a VS, carrying, keep LP2's choice: that is
// LP2's mobility), and LP2's grab reactions (0x16 / 0x17 / 0x1F) stay. The swap happens in the standing branch's
// hook, so LP2's after-pass on a flinch (0x00926E80) still runs on LP1's pick, as LP1's own tail does.
//
// Host rule (co-op guests follow the host through HostRule()): [Rules] Knockdowns = Movement (default: follow
// [Rules] Movement: Hybrid (the default) and LP1 -> LP1's rule, LP2 -> LP2's) | LP1 | LP2. Both campaigns. Read live
// (once a second). Door: `mission knock [status|reset|rule lp1|lp2|auto|req <mode> <step>|test <bits> <fl> [f2] [f3]]`.
// Scenario: scenarios\suite\hybrid1_knock_rule.py (tag knock).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "../lp2_locks.h"
#include "mission.h"
#include "lp1_teng.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr uintptr_t kSelect = 0x0093FC60;   // cThinkPlHm::vfunc_18: thiscall think (unit, hit record, p4), RET 0xC
constexpr uintptr_t kStanding = 0x009210F0; // standing branch: (think, unit, hit record), RET 0xC; ECX = think too
using Select_t = short(__fastcall*)(void* think, void* edx, u8* unit, u8* rec, int p4);
using Standing_t = short(__fastcall*)(void* ecx, void* edx, void* think, u8* unit, u8* rec);
Select_t oSelect;
Standing_t oStanding;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// LP2 mode-3 steps that put you on the ground from your feet. Probe (door `mission knock req 3 <n>` on your
// character, LP2h s104, 2026-12-08): 3 down 2.1 s + get-up (0, 0x12) 1.2 s (LP1 step 3); 4 (blown off, motion 0x30E;
// LP2's choice for hit record +0x28 bit 0x40) 3.1 + 1.2 s; 5 (0x322, LP1 step 4) 1.6 + 1.2 s; 0xC becomes (3, 3);
// 0x1E (0x35D / 0x35E, LP2-only, uAk09 bites) 1.8 s down. Not knock-downs: 1 / 7 flinch 0.3 s, 2 / 8 / 0xA flinch B
// 1.2 s, 0x11 stagger 1.5 s, 0x13 brace 1.9 s, 9 / 0xE 3.0 s (no get-up), 6 = hit while already down (LP1 5; LP2
// picks it only while the down timer runs), 0x16 / 0x1F / 0x17 = LP2's grab reactions (+0x11B4's attacker type).
bool IsKnockDown(int step) {
    switch (step) {
    case 3: case 4: case 5: case 0xC: case 0x1E: return true;
    default: return false;
    }
}

// rule in force
int g_on = 1;              // [LP1Test] Knockdowns=1 (the whole module)
volatile LONG g_lp1 = 1;   // 1 = LP1's rule, 0 = LP2's
int g_override = -1;       // door test override: -1 auto, 0 LP2, 1 LP1
double g_ruleAt = -10.0;
char g_source[64] = "Movement=Hybrid";

void ReadRule(double now) {
    if (now - g_ruleAt < 1.0) return;
    g_ruleAt = now;
    bool host = false;
    std::string k = HostRule("Knockdowns", &host);
    std::string m = HostRule("Movement");
    int lp1;
    if (!_stricmp(k.c_str(), "LP1")) { lp1 = 1; _snprintf_s(g_source, _TRUNCATE, "Knockdowns=LP1"); }
    else if (!_stricmp(k.c_str(), "LP2")) { lp1 = 0; _snprintf_s(g_source, _TRUNCATE, "Knockdowns=LP2"); }
    else {   // "", "Movement": the movement preset decides (Hybrid / LP1 -> LP1's rule)
        lp1 = _stricmp(m.c_str(), "LP2") != 0;
        _snprintf_s(g_source, _TRUNCATE, "Movement=%s", m.empty() ? "Hybrid" : m.c_str());
    }
    if (host) strncat_s(g_source, " (host)", _TRUNCATE);
    if (g_override >= 0) { lp1 = g_override; _snprintf_s(g_source, _TRUNCATE, "door override %s", lp1 ? "LP1" : "LP2"); }
    if (InterlockedExchange(&g_lp1, lp1) != lp1) Log("knock: knock-down rule %s (%s)", lp1 ? "LP1" : "LP2", g_source);
}

// LP1's choice for the standing branch (cThinkPlHm::vfunc_14 0x006D8A00, the "+0x1108 normal" part) in LP2's step
// numbers. The two cases ahead of it (down timer -> LP1 5 / LP2 6; mMomentFlag 0x20 + record +0x24 bit 0x20 -> LP1 6 /
// LP2 7) are the same in LP2 and never knock-downs, so they are not needed here.
short Lp1Standing(u8* unit, u8* rec) {
    DWORD f0 = 0, fl = 0;
    u8 mode = 0, step = 0;
    Rd(unit + 0xD7C, &f0);
    Rd(rec + 0x20, &fl);
    Rd(unit + 0x19, &mode);
    Rd(unit + 0x1A, &step);
    bool inM3 = mode == 3;
    if (f0 & 0x20) return 3;                                   // gauge B emptied: knock-down (LP1 3 / 4)
    bool down = inM3 && (IsKnockDown(step) || step == 6);
    if (f0 & 0x10) return down ? -1 : 2;                       // gauge A emptied: flinch B (LP1 2)
    if (!(f0 & 0x08)) return -1;                               // no hit
    if (down || (inM3 && step == 2)) return -1;                // already reacting: no new reaction
    if (fl & 0x2000000) return 3;                              // knock-down flag (LP1 3)
    if (fl & 0x10000) return 0x11;                             // stagger (LP1 0xB)
    if (fl & 0xE0000) return 1;                                // flinch (LP1 1)
    if (fl & 0x100000) return 1;                               // LP1 8 (motion 0x86): LP2 has no twin step, flinch
    if (fl & 0x4000000) return 0x14;                           // LP1 0xE
    if (fl & 0x21000000) return 0x13;                          // brace (LP1 0xD)
    return 1;                                                  // flinch (LP1 1)
}

// statistics (game thread writes; door reads under the lock)
struct Ev {
    double t;
    DWORD unitType, f0, fl, fl2, fl3;
    u8 mode, step, stood, me;
    short lp2, lp1, fin;
    short gaugeA, gaugeB;   // the param block's gauges after the hit (+0x17F0 -> +0x0C / +0x12; refilled when emptied)
    unsigned short attackerId;   // hit record +0x30 (LP2 unit id)
};
SRWLOCK g_lock = SRWLOCK_INIT;
Ev g_ring[32];
LONG g_n;
LONG g_calls, g_stood, g_kdLp2, g_kdLp1, g_kdFinal, g_replaced, g_meCalls, g_meKdLp2, g_meKdFinal;
LONG g_hLp2[0x30], g_hFin[0x30];   // per step + 1 (index 0 = no reaction)
LONG g_logged;

// game thread only (the selector runs there)
int g_depth;
bool g_sawStanding;
short g_stLp2, g_stLp1;   // the standing branch's own pick and LP1's rule for it (this selector call)
bool g_testing;    // door `mission knock test`: a made-up hit record through the real selector, not counted
Ev g_testEv;

// The rule is applied here, inside LP2's selector, so that LP2's own after-pass on a flinch (0x00926E80: no flinch
// while aiming in some weapon states, as LP1's 0x006D8A00 tail does) still runs on LP1's milder pick.
short __fastcall hkStanding(void* ecx, void* edx, void* think, u8* unit, u8* rec) {
    short r = oStanding(ecx, edx, think, unit, rec);
    if (g_depth <= 0) return r;
    g_sawStanding = true;
    g_stLp2 = g_stLp1 = r;
    if (!g_on || !unit || !rec) return r;
    ReadRule(LpcTestNow());
    g_stLp1 = Lp1Standing(unit, rec);
    // LP1's rule decides whenever LP2 would knock you down from the standing branch: LP1's milder reaction, or LP1's
    // own knock-down (3, 3) + get-up instead of LP2's variants (4 blown off, 0x1E bitten down: the Dongo's ram and the
    // s111 boss drop are (3, 3) in LP1, LP1h traces). Where LP2 doesn't knock you down its choice stays (never more).
    if (g_lp1 && IsKnockDown(r)) return g_stLp1;
    return r;
}

short __fastcall hkSelect(void* think, void* edx, u8* unit, u8* rec, int p4) {
    g_depth++;
    bool saved = g_sawStanding;
    g_sawStanding = false;
    g_stLp2 = g_stLp1 = -1;
    short fin = oSelect(think, edx, unit, rec, p4);
    bool stood = g_sawStanding;
    short stLp2 = g_stLp2, stLp1 = g_stLp1;
    g_sawStanding = saved;
    g_depth--;
    if (!g_on || !unit || !rec) return fin;
    u8 valid = 0;
    if (!Rd(rec + 0x55, &valid) || !valid) return fin;   // LP2 itself ignores such a record (-1)
    double now = LpcTestNow();
    // LP2's own result: the selector's, unless the standing hook replaced a knock-down (LP2's after-pass only touches
    // flinches, so the knock-down would have stood)
    bool swapped = stood && g_lp1 && IsKnockDown(stLp2);
    short r2 = swapped ? stLp2 : fin;
    short r1 = stood ? stLp1 : fin;

    Ev e = {};
    e.t = now;
    Rd(unit + 0x1C, &e.unitType);
    Rd(unit + 0xD7C, &e.f0);
    Rd(rec + 0x20, &e.fl);
    Rd(rec + 0x24, &e.fl2);
    Rd(rec + 0x28, &e.fl3);
    Rd(unit + 0x19, &e.mode);
    Rd(unit + 0x1A, &e.step);
    u8* blk = nullptr;
    if (Rd(unit + 0x17F0, &blk) && blk) { Rd(blk + 0x0C, &e.gaugeA); Rd(blk + 0x12, &e.gaugeB); }
    Rd(rec + 0x30, &e.attackerId);
    e.stood = stood;
    e.me = unit == (u8*)Lp1MissionPlayer();
    e.lp2 = r2; e.lp1 = r1; e.fin = fin;
    if (g_testing) { g_testEv = e; return fin; }
    AcquireSRWLockExclusive(&g_lock);
    g_ring[g_n++ & 31] = e;
    g_calls++;
    if (stood) g_stood++;
    if (IsKnockDown(r2)) g_kdLp2++;
    if (IsKnockDown(stood ? r1 : r2)) g_kdLp1++;
    if (IsKnockDown(fin)) g_kdFinal++;
    if (swapped && stLp1 != stLp2) g_replaced++;
    if (e.me) { g_meCalls++; if (IsKnockDown(r2)) g_meKdLp2++; if (IsKnockDown(fin)) g_meKdFinal++; }
    g_hLp2[(r2 + 1) >= 0 && (r2 + 1) < 0x30 ? r2 + 1 : 0x2F]++;
    g_hFin[(fin + 1) >= 0 && (fin + 1) < 0x30 ? fin + 1 : 0x2F]++;
    ReleaseSRWLockExclusive(&g_lock);
    if (swapped && stLp1 != stLp2 && InterlockedIncrement(&g_logged) <= 20)
        Log("knock: %s %08lX hit (flags %08lX / %08lX / %08lX, gauges A%c B%c): LP2 (3, 0x%02X) knock-down -> LP1's (3, 0x%02X) [%s]",
            e.me ? "you" : "player", e.unitType, e.fl, e.fl2, e.fl3, (e.f0 & 0x10) ? '!' : '-', (e.f0 & 0x20) ? '!' : '-',
            r2 & 0xFF, fin & 0xFF, g_source);
    return fin;
}

void OnUnload(const char* stage) {
    Lp1MissionLog("knock: %s: hit reactions %ld (yours %ld), knock-downs LP2 %ld -> %ld (%s), LP1's rule %ld, replaced %ld",
                  stage ? stage : "?", (long)g_calls, (long)g_meCalls, (long)g_kdLp2, (long)g_kdFinal,
                  g_lp1 ? "LP1 rule" : "LP2 rule", (long)g_kdLp1, (long)g_replaced);
}
const Lp1StageHook kHook = {"knock-downs (LP1's rule for Hybrid / LP1 movement)", nullptr, nullptr, nullptr, nullptr, OnUnload};

Json EvJson(const Ev& e) {
    Json j = Json::Object();
    char b[24];
    j["t"] = e.t;
    sprintf_s(b, "0x%08lX", e.unitType); j["unit_type"] = std::string(b);
    j["you"] = e.me != 0;
    sprintf_s(b, "0x%08lX", e.f0); j["uchar_flag0"] = std::string(b);
    j["gauge_a_emptied"] = (e.f0 & 0x10) != 0;
    j["gauge_b_emptied"] = (e.f0 & 0x20) != 0;
    j["life_hit"] = (e.f0 & 0x4) != 0;
    sprintf_s(b, "0x%08lX", e.fl); j["flags"] = std::string(b);
    sprintf_s(b, "0x%08lX", e.fl2); j["flags2"] = std::string(b);
    sprintf_s(b, "0x%08lX", e.fl3); j["flags3"] = std::string(b);
    sprintf_s(b, "(%d, 0x%02X)", e.mode, e.step); j["act_before"] = std::string(b);
    j["gauges_after"] = std::to_string(e.gaugeA) + " / " + std::to_string(e.gaugeB);
    j["attacker_id"] = (double)e.attackerId;
    j["standing"] = e.stood != 0;
    j["lp2"] = (double)e.lp2;
    j["lp1"] = (double)e.lp1;
    j["final"] = (double)e.fin;
    j["lp2_knockdown"] = IsKnockDown(e.lp2);
    j["final_knockdown"] = IsKnockDown(e.fin);
    return j;
}

using ReqAct_t = void(__fastcall*)(u8* self, void* edx, int mode, int step);   // uCharacter::vfunc_58 (+0xE8), RET 8

// the unit's brain: sGameManager CtrlPtr[512] (+0x6814) -> the controller whose character (+0x40) is the unit -> mpThink
// (+0x38) (notes\engine\ai-and-think.md "Who makes the brain")
u8* ThinkOf(u8* unit) {
    u8* gm = nullptr;
    if (!Rd((const void*)0x018520C0, &gm) || !gm) return nullptr;
    for (int i = 0; i < 512; i++) {
        u8* c = nullptr; u8* ch = nullptr; u8* th = nullptr;
        if (Rd(gm + 0x6814 + 4 * i, &c) && c && Rd(c + 0x40, &ch) && ch == unit && Rd(c + 0x38, &th) && th) return th;
    }
    return nullptr;
}

// One made-up hit through the real selector for your character (game thread): unit flag bits (2 life hit, 3 hit, 4 gauge
// A emptied, 5 gauge B emptied) as the damage core leaves them, the record's three flag words. Restores the unit after.
bool TestHit(DWORD bits, DWORD fl, DWORD fl2, DWORD fl3, Ev* out, std::string* why) {
    u8* me = (u8*)Lp1MissionPlayer();
    u8* th = me ? ThinkOf(me) : nullptr;
    if (!me || !th) { *why = me ? "no brain for your character" : "no player"; return false; }
    static u8 rec[0x100];
    memset(rec, 0, sizeof rec);
    *(DWORD*)(rec + 0x20) = fl; *(DWORD*)(rec + 0x24) = fl2; *(DWORD*)(rec + 0x28) = fl3;
    *(unsigned short*)(rec + 0x30) = 0xFFFF;   // no attacker unit
    rec[0x55] = 1;
    DWORD f0 = 0, f2 = 0; float t205c = 0;
    if (!Rd(me + 0xD7C, &f0) || !Rd(me + 0xD84, &f2) || !Rd(me + 0x205C, &t205c)) { *why = "unit read"; return false; }
    *(DWORD*)(me + 0xD7C) = (f0 & ~0x3Cu) | (bits & 0x3C);
    bool ok = true;
    g_testing = true;
    Lp2LockSnap snap;
    __try { hkSelect(th, nullptr, me, rec, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_knock.cpp:test")) { ok = false; *why = "fault"; }
    g_testing = false;
    *(DWORD*)(me + 0xD7C) = f0; *(DWORD*)(me + 0xD84) = f2; *(float*)(me + 0x205C) = t205c;
    *out = g_testEv;
    return ok;
}

}  // namespace

long KnockDownsCount(bool lp2) { return lp2 ? g_kdLp2 : g_kdFinal; }

void Lp1KnockInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Knockdowns", 1, ini.c_str());
    bool a = HookCode((void*)kStanding, (void*)hkStanding, (void**)&oStanding,
                      "0x009210F0 player hit reaction, standing branch (Hybrid1 knock-downs)");
    bool b = a && HookCode((void*)kSelect, (void*)hkSelect, (void**)&oSelect,
                           "cThinkPlHm::vfunc_18 0x0093FC60 player hit reaction (Hybrid1: LP1-style fewer knock-downs)");
    if (b) Lp1MissionAddHook(&kHook);
    Log("knock: player knock-down rule hook %s ([LP1Test] Knockdowns=%d; host rule [Rules] Knockdowns / Movement; door "
        "'mission knock')", g_on && b ? "on" : "off", g_on);
}

namespace door {
Json KnockCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? Lower(args[i]) : std::string(); };
    std::string w = arg(1);
    if (w == "reset") {
        AcquireSRWLockExclusive(&g_lock);
        g_n = 0; g_calls = g_stood = g_kdLp2 = g_kdLp1 = g_kdFinal = g_replaced = g_meCalls = g_meKdLp2 = g_meKdFinal = 0;
        memset(g_hLp2, 0, sizeof g_hLp2); memset(g_hFin, 0, sizeof g_hFin);
        ReleaseSRWLockExclusive(&g_lock);
        g_logged = 0;
    } else if (w == "rule") {
        std::string v = arg(2);
        g_override = v == "lp1" ? 1 : v == "lp2" ? 0 : -1;
        g_ruleAt = -10.0;
        ReadRule(LpcTestNow());
    } else if (w == "req") {   // request (mode, step) on your character (probe of LP2's reaction steps)
        int mode = (int)strtol(arg(2).c_str(), nullptr, 0), step = (int)strtol(arg(3).c_str(), nullptr, 0);
        Job j;
        j.agent = agent; j.area = "player"; j.kind = "mission";
        j.target = "knock req " + arg(2) + " " + arg(3);
        j.apply = [mode, step](Applied& a, std::string* why) -> Step {
            u8* me = (u8*)Lp1MissionPlayer();
            if (!me) { *why = "no player"; return Step::Failed; }
            void** vt = nullptr;
            if (!Rd(me, &vt) || !vt) { *why = "no vtable"; return Step::Failed; }
            ReqAct_t req = (ReqAct_t)vt[0xE8 / 4];
            Lp2LockSnap snap;
            __try { req(me, nullptr, mode, step); }
            __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_knock.cpp:req")) { *why = "fault"; return Step::Failed; }
            char b[48];
            sprintf_s(b, "(%d, 0x%02X) requested", mode, step);
            a.oldv = "-"; a.newv = b; a.watchSeconds = 0;
            return Step::Done;
        };
        return Submit(j);
    } else if (w == "test") {   // test <bits> <flags> [flags2] [flags3]: LP2's and LP1's choice for a made-up hit
        DWORD bits = strtoul(arg(2).c_str(), nullptr, 0), fl = strtoul(arg(3).c_str(), nullptr, 0);
        DWORD fl2 = strtoul(arg(4).c_str(), nullptr, 0), fl3 = strtoul(arg(5).c_str(), nullptr, 0);
        auto res = std::make_shared<Ev>();
        Job j;
        j.agent = agent; j.area = "player"; j.kind = "mission";
        j.target = "knock test " + arg(2) + " " + arg(3) + " " + arg(4) + " " + arg(5);
        j.apply = [=](Applied& a, std::string* why) -> Step {
            ReadRule(LpcTestNow());
            if (!TestHit(bits, fl, fl2, fl3, res.get(), why)) return Step::Failed;
            char b[96];
            sprintf_s(b, "LP2 %d, LP1 rule %d, played %d (%s)", res->lp2, res->lp1, res->fin, g_lp1 ? "LP1" : "LP2");
            a.oldv = "-"; a.newv = b; a.watchSeconds = 0;
            return Step::Done;
        };
        Json r = Submit(j);
        r["result"] = EvJson(*res);
        r["rule"] = std::string(g_lp1 ? "LP1" : "LP2");
        return r;
    }
    ReadRule(LpcTestNow());
    Json r = Json::Object();
    r["ok"] = true;
    r["on"] = g_on != 0;
    r["hooked"] = oSelect != nullptr;
    r["rule"] = std::string(g_lp1 ? "LP1" : "LP2");
    r["source"] = std::string(g_source);
    AcquireSRWLockShared(&g_lock);
    r["calls"] = (double)g_calls;
    r["standing"] = (double)g_stood;
    r["knockdowns_lp2"] = (double)g_kdLp2;     // LP2's own choice, same hits
    r["knockdowns_lp1"] = (double)g_kdLp1;     // LP1's rule (standing branch) / LP2's elsewhere, same hits
    r["knockdowns"] = (double)g_kdFinal;       // what was played
    r["replaced"] = (double)g_replaced;
    r["you_calls"] = (double)g_meCalls;
    r["you_knockdowns_lp2"] = (double)g_meKdLp2;
    r["you_knockdowns"] = (double)g_meKdFinal;
    Json h2 = Json::Object(), hf = Json::Object();
    for (int i = 0; i < 0x30; i++) {
        char b[8];
        sprintf_s(b, "%d", i - 1);
        if (g_hLp2[i]) h2[b] = (double)g_hLp2[i];
        if (g_hFin[i]) hf[b] = (double)g_hFin[i];
    }
    r["steps_lp2"] = h2;
    r["steps"] = hf;
    Json a = Json::Array();
    for (LONG i = g_n > 32 ? g_n - 32 : 0; i < g_n; i++) a.push(EvJson(g_ring[i & 31]));
    ReleaseSRWLockShared(&g_lock);
    r["last"] = a;
    return r;
}
}  // namespace door
