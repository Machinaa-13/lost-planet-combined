// LP1's same-side contact rule for attack volumes on LP1 stages (Roof105, 2026-12-06; parity s104-WC03 / s104-EN08).
// Notes: notes\engine\lp1.md "Same-side contacts: Akrid volumes never touch Akrid (Roof105)", notes\lp1-rules\damage.md.
//
// LP1 (own read): before two hit nodes touch, the pair test 0x009B5490 asks each node's side (0x009B4510: the owner's
// team, uCharacter +0xD86 / uShellEffect +0x130, which the creator copies from its unit) and, when the attacking node's
// flags (node +0x60 = attack data +0x18) lack 0x2 and both sides are equal:
//   side 1 (you, the squad): same root owner -> no contact (0x009B4570);
//   side 3 (the computer: Akrid, pirates, their VS): 0x009B4660 compares the root owners' kind (0x007046E0: category
//     +0xB85, Akrid models 0x12 / 0x20 / 0x21 / 0x30 count as 2 (VS), 0x31 as 6): the same kind, or a human and a VS,
//     -> no contact. So an Akrid volume never reaches another Akrid; hits with flag 0x2 (Akrid bites 0x22, uAk00
//     melee 0x08000006) still do (LP1 hitlogs: uAk09 -> uAk09 3000, uAk00 -> uAk0B 400).
// LP1 hitlogs (31 files under work\scratch, every damageCore call): 255 hits by uShellEffectA3 / A0 volumes of uAk00 /
// uAk09 / uAk10 / uAk40, none on an Akrid. LP2 has no such pair rule: uCharacterBase::vfunc_71 0x009D70A0 (the hit
// receive, thiscall(this; own node, hit info, attacker), RET 0xC) takes any contact and leaves friend / foe to the
// damage core (damage 0 between power groups' friends) and the reaction slots, which still knock.
// Effect in ours (s104, the roof Akrid's landing, LP2 0x00A03B00 step 7: a uShellA3 with the uAk00's data, r 28.6 m):
// the warehouse Sepias (uAk0B) and a uAk0E were hit; 4 Sepias knocked into (3, 3) / (3, 0x90) with AK_0B00 cue 90,
// one walked under a falling uOm8601 roof piece and died (MissionDiff 2026-12-06: 2 uAk0B killed, LP1 never). Probe
// (work\scratch\roof105\probe3.py, tour-timed): off 4-6 Sepias in (3, 0x90), 1 killed; on none, the objects still knocked.
// Ours: on LP1 stages, vfunc_71 returns before LP2 looks at the hit when the attacker is a uShellA3 (0x05A3xxxx, the
// class LP1 calls uShellEffectA3) whose side (+0xCD0, copied from its unit as LP1's +0x130; a volume LP2 left at side 0,
// e.g. uAk00's attack volumes 0x20000111, takes its root owner's, as LP1's follow-ups inherit +0x130) is 3, whose attack data
// (+0xD54) flags (+0x18) lack 0x2, whose root owner (+0xCFC) and the victim are characters, the victim's side is 3 too,
// and both kinds match LP1's rule. Unit attackers (melee) are left to LP2 (LP1 lets their 0x2 hits through anyway).
// [LP1Test] Lp1HitSide=1 (0 = LP2's rule). Door `mission hitside [on|off]` (skips so far, last skipped pairs).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "mission.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr uintptr_t kRecv71 = 0x009D70A0;   // uCharacterBase::vfunc_71, the hit receive
using Recv_t = void(__fastcall*)(u8* self, void* edx, void* node, void* info, u8* att);
Recv_t o71;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_on = 1;
volatile bool g_stage;
volatile LONG g_skips, g_seen;
SRWLOCK g_lock = SRWLOCK_INIT;

// LP1 0x007046E0: a unit's kind for the side-3 rule (LP2 type word +0x1C: category +0x1F, model +0x1E)
int Lp1Kind(u8 cat, u8 model) {
    if (cat != 3) return cat;
    switch (model) {
    case 0x12: case 0x20: case 0x21: case 0x30: return 2;
    case 0x31: return 6;
    default: return 3;
    }
}

// 0 = LP1 would never let these two touch; else why not (for the door's "passed" list): 1 not a uShellA3, 2 a side
// is not 3, 3 no data / flag 0x2, 4 no root owner / its own volume, 5 not two characters, 6 different kinds
struct Seen { u8 why, aside, vside; DWORD flags, shellType, victimType, ownerType; float pos[3]; };
int Check(u8* self, u8* att, Seen* s) {
    if (!Rd(att + 0x1C, &s->shellType) || (s->shellType & 0xFFFF0000u) != 0x05A30000u) return 1;   // uShellA3 only
    u8* data = nullptr;
    u8* root = nullptr;
    Rd(self + 0x1C, &s->victimType);
    Rd(att + 0xCD0, &s->aside);
    Rd(self + 0xCD0, &s->vside);
    bool hasData = Rd(att + 0xD54, &data) && data && Rd(data + 0x18, &s->flags);
    bool hasRoot = Rd(att + 0xCFC, &root) && root && Rd(root + 0x1C, &s->ownerType);
    // LP1's creators copy the unit's team into every Akrid volume (+0x130); LP2's set +0xCD0 only for some (the roof
    // landing: yes; uAk00's attack volumes 0x20000111: no, side 0). A volume without a side takes its root owner's.
    u8 rs = 0, rc0 = (u8)(s->ownerType >> 24);
    if (s->aside == 0 && hasRoot && rc0 >= 1 && rc0 <= 3 && Rd(root + 0xCD0, &rs)) s->aside = rs;
    if (s->aside != 3 || s->vside != 3) return 2;
    if (!hasData || (s->flags & 0x2)) return 3;
    if (!hasRoot || root == self) return 4;   // own volume: LP2's own rules
    u8 rc = (u8)(s->ownerType >> 24), vc = (u8)(s->victimType >> 24);
    if (rc < 1 || rc > 3 || vc < 1 || vc > 3) return 5;
    int a = Lp1Kind(rc, (u8)(s->ownerType >> 16)), v = Lp1Kind(vc, (u8)(s->victimType >> 16));
    return (a == v || (a == 1 && v == 2) || (a == 2 && v == 1)) ? 0 : 6;
}

Seen g_last[16], g_pass[16];   // the last skipped uShellA3 contacts / the last let through (why > 1)
LONG g_lastN, g_passN;

void __fastcall hk71(u8* self, void* edx, void* node, void* info, u8* att) {
    if (g_on && g_stage && self && att) {
        InterlockedIncrement(&g_seen);
        Seen s = {};
        int why = Check(self, att, &s);
        if (why != 1) {
            s.why = (u8)why;
            for (int i = 0; i < 3; i++) Rd(self + 0x30 + 4 * i, &s.pos[i]);
            AcquireSRWLockExclusive(&g_lock);
            if (why == 0) g_last[g_lastN++ & 15] = s; else g_pass[g_passN++ & 15] = s;
            ReleaseSRWLockExclusive(&g_lock);
        }
        if (why == 0) {
            InterlockedIncrement(&g_skips);
            return;   // LP1: the two nodes never touch
        }
    }
    o71(self, edx, node, info, att);
}

void OnLoad(const char*) { g_stage = true; }
void OnUnload(const char* stage) {
    g_stage = false;
    Lp1MissionLog("hitside: %s: %ld same-side volume contacts skipped (LP1's pair rule)", stage ? stage : "?", (long)g_skips);
}
const Lp1StageHook kHook = {"hit side (LP1 same-side contacts)", nullptr, OnLoad, nullptr, nullptr, OnUnload};

}  // namespace

void Lp1HitSideInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1HitSide", 1, ini.c_str());
    bool h = HookCode((void*)kRecv71, (void*)hk71, (void**)&o71,
                      "uCharacterBase::vfunc_71 0x009D70A0 (LP1: same-side Akrid volumes never touch, Roof105)");
    if (h) Lp1MissionAddHook(&kHook);
    Log("lp1 hitside: LP1's same-side contact rule %s ([LP1Test] Lp1HitSide=%d; door 'mission hitside')",
        g_on && h ? "on" : "off", g_on);
}

namespace door {
// mission hitside [on|off]: skipped contacts so far (and receive calls seen on LP1 stages), the last 16 skipped pairs
Json HitSideCommand(const std::vector<std::string>& args, const std::string&) {
    if (args.size() >= 2 && (Lower(args[1]) == "on" || Lower(args[1]) == "off")) g_on = Lower(args[1]) == "on";
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on != 0;
    j["stage"] = (bool)g_stage;
    j["skips"] = (double)g_skips;
    j["seen"] = (double)g_seen;
    auto list = [](const Seen* ring, LONG n) {
        Json a = Json::Array();
        for (LONG i = n > 16 ? n - 16 : 0; i < n; i++) {
            const Seen& s = ring[i & 15];
            Json e = Json::Object();
            char b[16];
            e["why"] = (double)s.why;
            e["sides"] = (double)(s.aside * 10 + s.vside);
            sprintf_s(b, "0x%08lX", s.shellType); e["shell_type"] = std::string(b);
            sprintf_s(b, "0x%08lX", s.victimType); e["victim_type"] = std::string(b);
            sprintf_s(b, "0x%08lX", s.ownerType); e["owner_type"] = std::string(b);
            sprintf_s(b, "0x%08lX", s.flags); e["flags"] = std::string(b);
            Json p = Json::Array();
            for (int k = 0; k < 3; k++) p.push(Json((double)(int)s.pos[k]));
            e["pos"] = p;
            a.push(e);
        }
        return a;
    };
    AcquireSRWLockShared(&g_lock);
    Json a = list(g_last, g_lastN), pass = list(g_pass, g_passN);
    ReleaseSRWLockShared(&g_lock);
    j["passed"] = pass;
    j["last"] = a;
    return j;
}
}  // namespace door
