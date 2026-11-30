// LP1 object damage vs LP2's on LP1 stages: a hit log for objects (Crumble6, 2026-11-29). Notes: notes\engine\lp1.md "Object damage: LP1's
// target word (Crumble6)", notes\lp1-missions.md "s104 over-breaking, the s111 black slab (Crumble6)".
//
// LP1 (damage core 0x00716950): an attack hurts an object only when the attack entry's target word (attack data
// +0x50) shares a bit with the object's category word (uOm +0x1774, uOm::vfunc_196 0x00862830). The s104 LP1 hitlog
// (Crumble2's run, game\LP1o): every Akrid attack volume (uShellEffectA3 of uAk00 / uAk09, target 0x10) did 0 to the
// drums uOm860e, roof pieces uOm8601, cars uOm8613 and the door panels uOm8653 (it only knocks them: rno 0x00010301);
// a uAk09 bite (target 0x800, the Akrid itself as attacker) did 500 to a drum; the drum's blast (target 0x4) 0 to a
// uAk09. LP1's attack data: +0x30 damage (bite 500, drum blast 700, falling roof piece 1000, knock volumes 0).
//
// LP2 pieces (LP2DX11): damage core 0x009D6970 calls the victim's vfunc_153 (vtable +0x264, thiscall (hit index,
// float* damage, hit record + 0x20, 0), RET 0x10; returns false = no damage) right before the life drop; uOm860e's own
// (0x00D3E450) zeroes the damage when attack data +0x58 has 0x100, others are uCharacterBase's (0x00BD2060: true).
// Hit node: cHit (unit +0x10D0) 0x00F99100(index & 0xFF); node +0x184 == 1 -> node +0x180 = attack data. Attacker:
// the unit's hit record (+0x10DC) +0x30 u16 handle -> sGameManager (0x018520C0) +0x6814[h & 0x7FFF] -> +0x40; a
// shell (type category 5) -> its owner +0xCFC.
//
// Ours (a measuring tool, Crumble6): LP2's object damage keeps LP1's numbers (Akrid attack volumes carry damage 0, a
// bite 0x22 / target 0x800, a drum blast 0x23 / target 0x4; LP2 attack data: +0x30 damage, +0x48 kind, +0x58 target).
// With `[LP1Test] ObjDmgLog=1` or door `mission objdmg on`, every LP2 object (type category 6) on an LP1 stage gets
// its vtable's slot 153 wrapped (once per vtable) and each hit is logged: victim, attacker (a shell's owner), damage,
// attack data +0x30..+0x5C. Nothing is changed. Door `mission objdmg [on|off]` (log of the last 200 object hits).
// What it showed in s104 (LP2y): the drums by the warehouse panels die from a uAk09-class bite (0x22, 75) and blow up
// (0x23, 70 to the next drum); the uAk09s are there because LP2's Akrid brains never give you up (notes).
#include "../lpc.h"
#include "../door/door_internal.h"
#include "../door/json.h"
#include "../ui/enemy_names.h"
#include "mission.h"
#include "lp1_objdmg.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

typedef unsigned char u8;
constexpr uintptr_t kPlanetUnit = 0x018D0CD0, kGameManager = 0x018520C0, kGetNode = 0x00F99100;
constexpr uintptr_t kBase153 = 0x00BD2060, kOm860e153 = 0x00D3E450;
using V153_t = char(__fastcall*)(u8* self, void* edx, unsigned idx, float* dmg, void* rec, int p5);
using GetNode_t = u8*(__thiscall*)(void* hit, unsigned idx);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(uintptr_t a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
bool Alive(u8* u) { unsigned f = 0; return u && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2); }
unsigned TypeId(u8* u) { unsigned t = 0; Rd(u + 0x1C, &t); return t; }
std::string Cls(u8* u) { const char* n = u ? EnemyClassName(u) : nullptr; return n && *n ? n : "?"; }

std::recursive_mutex g_lock;
bool g_on;                 // [LP1Test] ObjDmgLog=1 / door mission objdmg on: wrap + log
bool g_stage;              // an LP1 stage is loaded
std::map<uintptr_t, V153_t> g_orig;   // vtable -> slot 153's previous value
unsigned g_hitsSeen;

struct Rec { double t; std::string victim, attacker, owner; float pos[3]; float dmg; unsigned data[12]; };
std::vector<Rec> g_log;
unsigned g_frames;
double g_now;

// The unit that dealt this hit (from the victim's hit record) and, for a shell, the shell itself in *shell.
u8* Attacker(u8* victim, u8** shell) {
    *shell = nullptr;
    u8* rec = nullptr;
    if (!Rd(victim + 0x10DC, &rec) || !rec) return nullptr;
    unsigned short h = 0;
    if (!Rd(rec + 0x30, &h) || h == 0 || h == 0xFFFF || (h & 0x7FFF) >= 0x200) return nullptr;
    u8* gm = Ptr(kGameManager);
    u8* e = nullptr;
    if (!gm || !Rd(gm + 0x6814 + (h & 0x7FFF) * 4, &e) || !e) return nullptr;
    u8* a = nullptr;
    if (!Rd(e + 0x40, &a) || !a) return nullptr;
    if ((TypeId(a) & 0xFF000000) == 0x05000000) {
        *shell = a;
        u8* own = nullptr;
        if (Rd(a + 0xCFC, &own) && own) return own;
    }
    return a;
}

u8* AttackData(u8* victim, unsigned idx) {
    u8* node = nullptr;
    __try { node = ((GetNode_t)kGetNode)(victim + 0x10D0, idx & 0xFF); } __except (EXCEPTION_EXECUTE_HANDLER) { node = nullptr; }
    int kind = 0;
    u8* data = nullptr;
    if (!node || !Rd(node + 0x184, &kind) || kind != 1 || !Rd(node + 0x180, &data)) return nullptr;
    return data;
}

char __fastcall hk153(u8* self, void* edx, unsigned idx, float* dmg, void* rec, int p5) {
    uintptr_t vt = 0;
    V153_t orig = nullptr;
    {
        std::lock_guard<std::recursive_mutex> l(g_lock);
        if (Rd(self, &vt)) { auto it = g_orig.find(vt); if (it != g_orig.end()) orig = it->second; }
    }
    if (!orig) orig = (V153_t)kBase153;   // never reached: only wrapped vtables call us
    float in = 0.f;
    if (g_on && g_stage && dmg && Rd(dmg, &in)) {
        u8* shell = nullptr;
        u8* att = Attacker(self, &shell);
        std::lock_guard<std::recursive_mutex> l(g_lock);
        g_hitsSeen++;
        Rec r{};
        r.t = g_now;
        r.victim = Cls(self);
        r.attacker = shell ? Cls(shell) : Cls(att);
        r.owner = shell ? Cls(att) : "";
        r.dmg = in;
        Rd(self + 0x30, &r.pos[0]); Rd(self + 0x34, &r.pos[1]); Rd(self + 0x38, &r.pos[2]);
        u8* data = AttackData(self, idx);
        for (int i = 0; i < 12; i++) if (data) Rd(data + 0x30 + i * 4, &r.data[i]);
        g_log.push_back(r);
        if (g_log.size() > 200) g_log.erase(g_log.begin());
        if (in > 0.f)
            Log("lp1 objdmg: %s at %.0f %.0f %.0f hit by %s%s%s: %.0f (data damage %u, kind 0x%X, target 0x%X)", r.victim.c_str(),
                r.pos[0], r.pos[1], r.pos[2], r.attacker.c_str(), r.owner.empty() ? "" : " of ", r.owner.c_str(), in,
                r.data[0], r.data[6], r.data[10]);
    }
    return orig(self, edx, idx, dmg, rec, p5);
}

void Wrap(u8* u) {   // game thread
    uintptr_t vt = 0, cur = 0;
    if (!Rd(u, &vt) || vt < 0x01300000 || vt > 0x01900000) return;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_orig.count(vt)) return;
    uintptr_t* slot = (uintptr_t*)(vt + 0x264);
    if (!Rd(slot, &cur) || (cur != kBase153 && cur != kOm860e153)) { g_orig[vt] = nullptr; return; }   // unknown: leave
    DWORD old = 0, o2 = 0;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) { g_orig[vt] = nullptr; return; }
    g_orig[vt] = (V153_t)cur;
    *slot = (uintptr_t)hk153;
    VirtualProtect(slot, 4, old, &o2);
    Log("lp1 objdmg: %s vtable %08X slot 153 wrapped (was %08X)", Cls(u).c_str(), (unsigned)vt, (unsigned)cur);
}

void Scan() {
    u8* su = Ptr(kPlanetUnit);
    if (!su) return;
    for (int line = 0; line < 64; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int guard = 0; u && guard < 4000; guard++) {
            u8* next = nullptr;
            Rd(u + 0xC, &next);
            if (Alive(u) && (TypeId(u) & 0xFF000000) == 0x06000000) Wrap(u);
            u = next;
        }
    }
}

void OnLoad(const char*) { g_stage = true; g_frames = 0; }
void OnFrame(const char*, double now, float) {
    g_now = now;
    if (g_on && (g_frames++ % 30) == 0) Scan();   // new objects appear with groups / pickups: a scan every ~0.25 s is enough
}
void OnUnload(const char*) { g_stage = false; }
const Lp1StageHook kHook = {"objdmg", nullptr, OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

void Lp1ObjDmgInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"ObjDmgLog", 0, ini.c_str()) != 0;
    Lp1MissionAddHook(&kHook);
    Log("lp1 objdmg: object hit log %s ([LP1Test] ObjDmgLog=%d; door 'mission objdmg [on|off]')", g_on ? "on" : "off", g_on ? 1 : 0);
}

namespace door {
// mission objdmg [on|off]: the last 200 hits on objects (victim, attacker / owner, damage, attack data +0x30..+0x5C)
Json ObjDmgCommand(const std::vector<std::string>& args, const std::string&) {
    if (args.size() >= 2 && (Lower(args[1]) == "on" || Lower(args[1]) == "off")) g_on = Lower(args[1]) == "on";
    Json j = Json::Object();
    j["ok"] = true;
    std::lock_guard<std::recursive_mutex> l(g_lock);
    j["on"] = g_on;
    j["stage"] = g_stage;
    j["vtables"] = (double)g_orig.size();
    j["hits"] = (double)g_hitsSeen;
    Json a = Json::Array();
    for (auto& r : g_log) {
        Json e = Json::Object();
        e["t"] = r.t;
        e["victim"] = r.victim;
        e["attacker"] = r.attacker;
        if (!r.owner.empty()) e["owner"] = r.owner;
        e["dmg"] = (double)r.dmg;
        Json p = Json::Array();
        for (int i = 0; i < 3; i++) p.push(Json(floorf(r.pos[i])));
        e["pos"] = p;
        std::string w;
        char h[12];
        for (int i = 0; i < 12; i++) { _snprintf_s(h, _TRUNCATE, i ? " %08X" : "%08X", r.data[i]); w += h; }
        e["data30"] = w;   // +0x30 damage, +0x40, +0x48 kind, +0x50, +0x58 target
        e["damage_data"] = (double)r.data[0];
        e["target"] = (double)r.data[10];
        a.push(e);
    }
    j["log"] = a;
    return j;
}
}  // namespace door
