// Rewind 2026-11-30: dev / test tools to go back in game time without reloading the stage (Chris's idea: "rewind
// the game to the moment before instead of reloading the level"). Door commands (notes\door.md "Rewind"):
//
//   state save <name> | load <name> | list | diff <name> | hash | drop <name|all>
//       logical save-states, restored in place (same area instance only; a stage change makes them stale).
//   anim <ref|you> [status] | frame <f> | release | replay [speed] | scrub <from> <to> [speed]
//       any unit's motion layers: hold a frame, play the current motion again, scrub through it.
//   rewind <seconds> | rewind on|off|status
//       rolling history of the last 30 s (every game update: units' transforms, act, base motion + frame, life,
//       LP1 flags / group words); `rewind 5` puts the world back 5 game seconds.
//   snapshot ...  (experimental, [Dev] FullSnapshot=1): rewind_snap.cpp.
//   time freeze|unfreeze|slow <x> are Clock's pause / resume / scale (door\clock.cpp).
//
// What is restored, exactly or approximately: notes\door.md "Rewind" and Rewind.md. In short: per unit that still
// lives at the same address (same vtable, same area instance): position / rotation / scale, velocity (uCharacter
// mSpd), the jump / fall state (cJump), act (mode / act / step + mActNo / mActReqNo), life, T-ENG, the 8 motion
// layers (number, frame, speed, weight; a different motion is played again at the saved frame); your weapons' ammo;
// the camera's sight; LP1 mission flags and the AreaSet group words. Units that appeared after the save (enemies,
// humans, shells) are killed; units that went away are reported (not re-created). AI brains (cThink) are not
// restored: they re-decide from the restored world (their timers / targets stay as they were).
//
// All game memory work runs on the game thread at the door's safe point (door jobs or RewindSafePoint).
#include "door_internal.h"
#include "../lp2_locks.h"
#include "../lp1/mission.h"
#include "../lp1/lp1_demo.h"
#include "../dev/warp.h"
#include "../dev/spawn.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" bool LpcClockField(const char* name, double* v);  // clock.cpp

namespace door {
bool ProbeUnitInfo(const void* u, char* kind, bool* isChar, std::string* cls);  // probe.cpp
uint32_t ProbeSerialOf(const void* u);
bool ProbeUnitAddr(const std::string& ref, uint8_t** addr, std::string* why);
Json ClockCommand(const std::vector<std::string>& args, const std::string& agent, bool unsafe);  // clock.cpp
bool RewindSnapCommand(const std::vector<std::string>& args, const std::string& agent, Json* out);  // rewind_snap.cpp
Json RewindCommand(const std::string& cmd, const std::vector<std::string>& args, const std::string& agent);
typedef unsigned char u8;

namespace {

// ================================================================ constants (notes\engine\units-and-characters.md)
constexpr uintptr_t kPlanetUnit = 0x018D0CD0;   // sPlanetUnit*: move lines at +0x20, 0x18 each, first unit +0xC
constexpr uintptr_t kPlanetMain = 0x018D08AC;   // sPlanetMain*
constexpr uintptr_t kNetRule = 0x01852850;      // sNetRuleMediator*: life XOR key at +0x1F58
constexpr int kLines = 64;
constexpr int kEnemySetFlag = 0x14680, kEnemyDeleteFlag = 0x146A0;   // sPlanetMain, 4 words each (mission.cpp)
// cUnit / uCoord
constexpr int oFlags = 0x04, oDt = 0x14, oRno = 0x18, oXf = 0x30, kXf = 0x30;   // pos, quat, scale
// uCharacter / uCharacterBase
constexpr int oAct = 0xB78, oSpd = 0xC30, oJump = 0x17C0, kJump = 0x30, oLifeMax = 0x18D4, oLife = 0x18D8,
              oEnergy = 0x18E0;
// uModel motion layers
constexpr int oLayers = 0x2A0, kLayer = 0x100, lMot = 0x04, lAttr = 0x0A, lWeight = 0x14, lFrame = 0x18, lSpeed = 0x28;
// uHuman weapons, uWeapon ammo
constexpr int oWp = 0x1688, oBullet = 0x20FC, oReload = 0x210C;
// uCtrlCamera sight block (sight +0xB0, centre old/new +0xC0/+0xD0, ..., pivot +0x100)
constexpr int oCam = 0xB0, kCam = 0x60;

template <class T> bool Rd(const void* p, T* v) {
    __try { memcpy(v, p, sizeof(T)); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdN(const void* p, void* v, size_t n) {
    __try { memcpy(v, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrN(void* p, const void* v, size_t n) {
    __try { memcpy(p, v, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) { return WrN(p, &v, sizeof(T)); }
bool Plausible(const void* p) { return (uintptr_t)p >= 0x10000 && ((uintptr_t)p & 3) == 0; }

bool LifeKey(uint32_t* key) {
    u8* med = nullptr;
    return Rd((void*)kNetRule, &med) && med && Rd(med + 0x1F58, key);
}

// uModel::playMotion 0x004F29B0: thiscall(layer, motion, blend, start, speed, attr), RET 0x18 (lp1_vspilot.cpp)
using PlayMotion_t = int(__fastcall*)(u8* self, void* edx, int layer, unsigned motion, unsigned blend, float start,
                                      float speed, unsigned attr);
bool PlayMotion(u8* u, int layer, unsigned motion, float start, float speed, unsigned attr) {
    Lp2LockSnap snap;
    __try { ((PlayMotion_t)0x004F29B0)(u, nullptr, layer, motion, 0, start, speed, attr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "rewind.cpp:PlayMotion")) { return false; }
}
bool KillUnit(u8* u) {  // vtable slot 12 = kill (state 3; its line deletes it), as mission.cpp HardKill
    Lp2LockSnap snap;
    __try { ((void(__fastcall*)(u8*, void*))(*(void***)u)[12])(u, nullptr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "rewind.cpp:KillUnit")) { return false; }
}

// ================================================================ unit walk + class cache
struct VtInfo { char kind = '-'; bool isChar = false; bool ctrlPlayer = false; std::string cls; };
std::unordered_map<uint32_t, VtInfo> g_vt;   // game thread only
const VtInfo* InfoOf(u8* u, uint32_t vt) {
    auto it = g_vt.find(vt);
    if (it != g_vt.end()) return &it->second;
    VtInfo vi;
    if (!ProbeUnitInfo(u, &vi.kind, &vi.isChar, &vi.cls)) return nullptr;   // LPC.types not loaded yet: don't cache
    vi.ctrlPlayer = vi.cls == "uCtrlPlayer";
    return &g_vt.emplace(vt, vi).first->second;
}
struct Live { u8* u; uint32_t vt; int line; const VtInfo* vi; };
void Walk(std::vector<Live>* out) {
    out->clear();
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < kLines; line++) {
        u8* u = nullptr;
        if (!Rd(su + 0x20 + line * 0x18 + 0xC, &u)) continue;
        for (int n = 0; u && n < 8192; n++) {
            if (!Plausible(u)) break;
            uint32_t vt = 0, fl = 0;
            if (!Rd(u, &vt) || !Rd(u + oFlags, &fl)) break;
            if ((fl & 7) == 2) {   // active (1 init, 3 kill, 4 delete)
                const VtInfo* vi = InfoOf(u, vt);
                if (vi) out->push_back({u, vt, line, vi});
            }
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
// units driven by the party controllers (uCtrlPlayer +0x40): your character and the partners are never killed
void PartySet(const std::vector<Live>& live, std::unordered_set<u8*>* party) {
    party->clear();
    for (auto& l : live)
        if (l.vi->ctrlPlayer) { u8* c = nullptr; if (Rd(l.u + 0x40, &c) && c) party->insert(c); }
    if (u8* me = (u8*)PlayerUnit()) party->insert(me);
}

// ================================================================ unit records
struct Layer { uint32_t mot = 0xFFFF; uint16_t attr = 0; float weight = 0, frame = 0, speed = 0; };
struct UnitRec {
    u8* u = nullptr; uint32_t vt = 0, serial = 0; char kind = '-'; bool isChar = false; std::string cls; int line = -1;
    uint8_t rno[4] = {}; float xf[12] = {};
    uint8_t act[8] = {}; float spd[3] = {}; uint8_t jump[kJump] = {}; float life = 0, lifeMax = 0, energy[2] = {};
    bool lifeOk = false;
    Layer lay[8];
};
bool Capture(u8* u, uint32_t vt, const VtInfo* vi, int line, uint32_t key, bool haveKey, UnitRec* r) {
    r->line = line;
    r->u = u; r->vt = vt; r->kind = vi->kind; r->isChar = vi->isChar; r->cls = vi->cls;
    r->serial = ProbeSerialOf(u);
    if (!RdN(u + oRno, r->rno, 4) || !RdN(u + oXf, r->xf, kXf)) return false;
    if (!vi->isChar) return true;
    RdN(u + oAct, r->act, 8);
    RdN(u + oSpd, r->spd, 12);
    RdN(u + oJump, r->jump, kJump);
    RdN(u + oEnergy, r->energy, 8);
    Rd(u + oLifeMax, &r->lifeMax);
    uint32_t bits = 0;
    if (haveKey && Rd(u + oLife, &bits)) {
        bits ^= key;
        memcpy(&r->life, &bits, 4);
        r->lifeOk = std::isfinite(r->life) && std::fabs(r->life) < 1e7f;
    }
    for (int i = 0; i < 8; i++) {
        u8* L = u + oLayers + i * kLayer;
        Layer& l = r->lay[i];
        Rd(L + lMot, &l.mot);
        Rd(L + lAttr, &l.attr);
        Rd(L + lWeight, &l.weight);
        Rd(L + lFrame, &l.frame);
        Rd(L + lSpeed, &l.speed);
    }
    return true;
}
// restore one unit; what = how far it got ("motion replayed on 2 layers" ...)
struct RestoreStats { int units = 0, motionsPlayed = 0, framesSet = 0, faults = 0; };
void Restore(const UnitRec& r, uint32_t key, bool haveKey, bool layers8, RestoreStats* st) {
    u8* u = r.u;
    st->units++;
    if (!WrN(u + oXf, r.xf, kXf)) { st->faults++; return; }
    if (!r.isChar) return;
    if (r.kind == 'H' || r.kind == 'V' || r.kind == 'A') WrN(u + oRno + 1, r.rno + 1, 3);   // mode / act / step
    WrN(u + oAct, r.act, 8);
    WrN(u + oSpd, r.spd, 12);
    WrN(u + oJump, r.jump, kJump);
    WrN(u + oEnergy, r.energy, 8);
    if (r.lifeOk && haveKey) {
        uint32_t bits;
        memcpy(&bits, &r.life, 4);
        Wr(u + oLife, bits ^ key);
    }
    for (int i = 0; i < (layers8 ? 8 : 1); i++) {
        u8* L = u + oLayers + i * kLayer;
        const Layer& l = r.lay[i];
        uint32_t cur = 0;
        if (!Rd(L + lMot, &cur)) { st->faults++; break; }
        if ((cur & 0xFFFF) != (l.mot & 0xFFFF)) {
            if (!PlayMotion(u, i, l.mot & 0xFFFF, l.frame, l.speed, l.attr & ~0x40u)) { st->faults++; continue; }
            st->motionsPlayed++;
        } else st->framesSet++;
        Wr(L + lFrame, l.frame);
        Wr(L + lSpeed, l.speed);
        Wr(L + lWeight, l.weight);
    }
}
uint64_t Fnv(uint64_t h, const void* p, size_t n) {
    for (size_t i = 0; i < n; i++) { h ^= ((const u8*)p)[i]; h *= 1099511628211ull; }
    return h;
}
uint64_t HashRec(uint64_t h, const UnitRec& r) {   // quantised: 1 cm, 0.001 quat, 0.1 life / frame
    int32_t q[16];
    for (int i = 0; i < 3; i++) q[i] = (int32_t)std::lround(r.xf[i]);
    for (int i = 0; i < 4; i++) q[3 + i] = (int32_t)std::lround(r.xf[4 + i] * 1000.f);
    q[7] = r.isChar ? (int32_t)std::lround(r.life * 10.f) : 0;
    q[8] = r.isChar ? (int32_t)(r.lay[0].mot & 0xFFFF) : 0;
    q[9] = r.isChar ? (int32_t)std::lround(r.lay[0].frame * 10.f) : 0;
    q[10] = (r.kind == 'H' || r.kind == 'V' || r.kind == 'A') ? (r.rno[1] | r.rno[2] << 8 | r.rno[3] << 16) : 0;
    q[11] = r.isChar ? (r.act[0] | r.act[1] << 8) : 0;
    h = Fnv(h, &r.u, sizeof(r.u));
    return Fnv(h, q, 12 * 4);
}

// ================================================================ save-states
struct WeaponRec { u8* w = nullptr; uint32_t vt = 0; uint8_t ammo[4] = {}; uint8_t reload[4] = {}; };
struct Save {
    std::string name, area, stage;
    double wall = 0;
    unsigned exits = 0;
    std::vector<UnitRec> units;
    u8* player = nullptr;
    WeaponRec wp[8];
    u8* cam = nullptr; uint8_t camBlock[kCam] = {}; bool camOk = false;
    bool lp1 = false; unsigned flags[24] = {}; uint8_t groups[32] = {}; bool groupsOk = false;
    std::string demo; float demoFrame = 0;
    uint64_t hash = 0;
};
std::mutex g_sm;
std::map<std::string, std::shared_ptr<Save>> g_saves;
std::vector<Live> g_live;   // game thread scratch

std::shared_ptr<Save> TakeSave(const std::string& name) {
    auto s = std::make_shared<Save>();
    s->name = name;
    s->wall = Now();
    s->exits = AreaExitCount();
    s->area = CurrentArea() ? CurrentArea() : "";
    s->stage = Lp1MissionStage();
    uint32_t key = 0;
    bool haveKey = LifeKey(&key);
    Walk(&g_live);
    s->units.reserve(g_live.size());
    uint64_t h = 1469598103934665603ull;
    for (auto& l : g_live) {
        char k = l.vi->kind;
        if (k != 'H' && k != 'V' && k != 'A' && k != 'O' && k != 'W' && k != 'S') continue;
        UnitRec r;
        if (!Capture(l.u, l.vt, l.vi, l.line, key, haveKey, &r)) continue;
        h = HashRec(h, r);
        s->units.push_back(std::move(r));
    }
    s->player = (u8*)PlayerUnit();
    if (s->player)
        for (int i = 0; i < 8; i++) {
            WeaponRec& w = s->wp[i];
            if (!Rd(s->player + oWp + i * 4, &w.w) || !w.w || !Plausible(w.w)) { w.w = nullptr; continue; }
            Rd(w.w, &w.vt);
            RdN(w.w + oBullet, w.ammo, 4);
            RdN(w.w + oReload, w.reload, 4);
        }
    s->cam = (u8*)CtrlCamera();
    if (s->cam) s->camOk = RdN(s->cam + oCam, s->camBlock, kCam);
    if (!s->stage.empty()) {
        s->lp1 = true;
        for (int k = 0; k < 24; k++) s->flags[k] = Lp1MissionWord(k);
        u8* pm = nullptr;
        if (Rd((void*)kPlanetMain, &pm) && pm)
            s->groupsOk = RdN(pm + kEnemySetFlag, s->groups, 16) && RdN(pm + kEnemyDeleteFlag, s->groups + 16, 16);
    }
    char dn[64] = {};
    float df = 0;
    if (Lp1DemoNow(dn, sizeof dn, &df)) { s->demo = dn; s->demoFrame = df; }
    for (int k = 0; k < 24; k++) h = Fnv(h, &s->flags[k], 4);
    s->hash = h;
    return s;
}
Json SaveSummary(const Save& s) {
    Json j = Json::Object();
    j["name"] = s.name;
    j["area"] = s.area;
    if (!s.stage.empty()) j["stage"] = s.stage;
    j["units"] = (unsigned)s.units.size();
    j["age_s"] = std::floor((Now() - s.wall) * 10) / 10;
    j["stale"] = s.exits != AreaExitCount();
    char b[24];
    _snprintf_s(b, _TRUNCATE, "%016llX", s.hash);
    j["hash"] = b;
    if (!s.demo.empty()) j["demo"] = s.demo;
    return j;
}
std::string Hex64(uint64_t h) { char b[24]; _snprintf_s(b, _TRUNCATE, "%016llX", h); return b; }

// kill what appeared since (enemies, humans, shells; never the party), restore matched units, report the rest
struct LoadResult { RestoreStats st; int killed = 0, gone = 0, newKept = 0, lineChanged = 0, recreated = 0;
                    Json goneList = Json::Array(), keptList = Json::Array(), lineList = Json::Array(); };
float YawDeg(const float* q) {   // heading from uCoord mQuat (units-and-characters.md "Coordinates")
    float fx = 2 * (q[0] * q[2] + q[3] * q[1]), fz = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
    return std::atan2(fx, fz) * 57.29578f;
}
void ApplyUnits(const std::vector<UnitRec>& units, bool layers8, bool recreate, LoadResult* res) {
    uint32_t key = 0;
    bool haveKey = LifeKey(&key);
    Walk(&g_live);
    std::unordered_set<u8*> party;
    PartySet(g_live, &party);
    std::unordered_map<u8*, const Live*> now;
    for (auto& l : g_live) now[l.u] = &l;
    std::unordered_set<std::string> spawnable;
    if (recreate) for (auto& c : SpawnChoices()) if (c.templates > 0) spawnable.insert(c.cls);
    std::unordered_set<u8*> saved;
    for (auto& r : units) {
        saved.insert(r.u);
        auto it = now.find(r.u);
        if (it == now.end() || it->second->vt != r.vt) {
            // gone since: enemies / humans / Akrid of a class the area can spawn come back at their saved place
            // (a new unit: fresh brain, full life, not in its LP1 group any more)
            if (recreate && (r.kind == 'A' || r.kind == 'H') && spawnable.count(r.cls) && !(r.lifeOk && r.life <= 0)) {
                std::string why, what;
                void* nu = nullptr; void* nc = nullptr;
                if (SpawnUnitNow(r.cls.c_str(), r.xf[0], r.xf[1], r.xf[2], YawDeg(r.xf + 4), 0, &why, &nu, &nc, &what)) {
                    res->recreated++;
                    continue;
                }
            }
            res->gone++;
            if (res->goneList.a.size() < 24) {
                Json g = Json::Object();
                g["class"] = r.cls;
                if (r.serial) g["ref"] = "u" + std::to_string(r.serial);
                Json p = Json::Array();
                for (int i = 0; i < 3; i++) p.push(std::floor(r.xf[i] * 10) / 10);
                g["pos"] = p;
                if (r.lifeOk && r.life <= 0) g["was_dead"] = true;
                res->goneList.push(g);
            }
            continue;
        }
        if (r.line >= 0 && it->second->line != r.line) {   // riding / hidden / piloting changed: leave it alone
            res->lineChanged++;
            if (res->lineList.a.size() < 16) {
                Json g = Json::Object();
                g["class"] = r.cls;
                if (r.serial) g["ref"] = "u" + std::to_string(r.serial);
                g["line_saved"] = r.line;
                g["line_now"] = it->second->line;
                res->lineList.push(g);
            }
            continue;
        }
        Restore(r, key, haveKey, layers8, &res->st);
    }
    for (auto& l : g_live) {
        if (saved.count(l.u)) continue;
        char k = l.vi->kind;
        bool killable = (k == 'A' || k == 'H' || k == 'S') && !party.count(l.u);
        if (killable && KillUnit(l.u)) { res->killed++; continue; }
        if (k == 'H' || k == 'V' || k == 'A' || k == 'O' || k == 'W') {
            res->newKept++;
            if (res->keptList.a.size() < 16) {
                Json g = Json::Object();
                g["class"] = l.vi->cls;
                uint32_t s = ProbeSerialOf(l.u);
                if (s) g["ref"] = "u" + std::to_string(s);
                res->keptList.push(g);
            }
        }
    }
}
void ApplyFlags(const unsigned* flags, const uint8_t* groups, bool groupsOk, int* changed) {
    for (int k = 0; k < 24; k++) {
        unsigned cur = Lp1MissionWord(k), want = flags[k];
        if (cur == want) continue;
        for (int b = 0; b < 32; b++) {
            unsigned bit = 0x80000000u >> b;
            if ((cur & bit) != (want & bit)) { Lp1MissionFlag(k, b, (want & bit) ? 1 : 0, "rewind"); (*changed)++; }
        }
    }
    u8* pm = nullptr;
    if (groupsOk && Rd((void*)kPlanetMain, &pm) && pm) {
        WrN(pm + kEnemySetFlag, groups, 16);
        WrN(pm + kEnemyDeleteFlag, groups + 16, 16);
    }
}
Json LoadSave(const Save& s, std::string* why, bool* ok) {
    *ok = false;
    Json j = Json::Object();
    if (s.exits != AreaExitCount()) { *why = "save '" + s.name + "' is from another area instance (a stage change / warp / retry since)"; return j; }
    std::string stage = Lp1MissionStage();
    if (stage != s.stage) { *why = "save '" + s.name + "' is from stage " + s.stage + ", now " + stage; return j; }
    // a cut-scene that started after the save ends; one that was up at the save can't be seeked (reported)
    char dn[64] = {};
    float df = 0;
    bool demoNow = Lp1DemoNow(dn, sizeof dn, &df);
    if (demoNow && s.demo != dn) { Lp1DemoSkip("rewind"); j["demo_skipped"] = std::string(dn); }
    if (!s.demo.empty() && (!demoNow || s.demo != dn)) j["demo_not_restored"] = s.demo + " @" + std::to_string((int)s.demoFrame);
    LoadResult r;
    ApplyUnits(s.units, true, true, &r);
    // your weapons: same weapon in the same slot -> ammo and reload timer back
    int wpOk = 0, wpDiff = 0;
    u8* me = (u8*)PlayerUnit();
    if (me && me == s.player)
        for (int i = 0; i < 8; i++) {
            u8* w = nullptr;
            Rd(me + oWp + i * 4, &w);
            if (w != s.wp[i].w) { wpDiff++; continue; }
            if (!w) continue;
            uint32_t vt = 0;
            if (!Rd(w, &vt) || vt != s.wp[i].vt) { wpDiff++; continue; }
            WrN(w + oBullet, s.wp[i].ammo, 4);
            WrN(w + oReload, s.wp[i].reload, 4);
            wpOk++;
        }
    else if (s.player) wpDiff = -1;
    u8* cam = (u8*)CtrlCamera();
    bool camDone = s.camOk && cam && cam == s.cam && WrN(cam + oCam, s.camBlock, kCam);
    int flagBits = 0;
    if (s.lp1) ApplyFlags(s.flags, s.groups, s.groupsOk, &flagBits);
    j["restored_units"] = r.st.units;
    j["motions_replayed"] = r.st.motionsPlayed;
    j["layers_seeked"] = r.st.framesSet;
    if (r.st.faults) j["faults"] = r.st.faults;
    j["killed_new"] = r.killed;
    if (r.newKept) { j["new_kept"] = r.newKept; j["new_kept_list"] = r.keptList; }
    if (r.gone) { j["gone_not_recreated"] = r.gone; j["gone_list"] = r.goneList; }
    if (r.recreated) j["recreated"] = r.recreated;
    if (r.lineChanged) { j["line_changed_kept"] = r.lineChanged; j["line_changed_list"] = r.lineList; }
    j["weapons_restored"] = wpOk;
    if (wpDiff) j["weapon_slots_changed"] = wpDiff < 0 ? Json("player unit changed") : Json(wpDiff);
    j["camera"] = camDone;
    if (s.lp1) j["flag_bits_changed"] = flagBits;
    *ok = true;
    return j;
}
// diff: live units against a save (after a load it should be empty while the game is frozen)
Json DiffSave(const Save& s, int maxList) {
    uint32_t key = 0;
    bool haveKey = LifeKey(&key);
    Walk(&g_live);
    std::unordered_map<u8*, const Live*> now;
    for (auto& l : g_live) now[l.u] = &l;
    Json list = Json::Array();
    int differ = 0, gone = 0, same = 0, lineChanged = 0;
    uint64_t h = 1469598103934665603ull;
    for (auto& r : s.units) {
        auto it = now.find(r.u);
        if (it == now.end() || it->second->vt != r.vt) { gone++; continue; }
        if (r.line >= 0 && it->second->line != r.line) { lineChanged++; continue; }   // left alone by a load
        UnitRec c;
        Capture(r.u, r.vt, it->second->vi, it->second->line, key, haveKey, &c);
        h = HashRec(h, c);
        std::string what;
        float d = 0;
        for (int i = 0; i < 3; i++) d = (std::max)(d, std::fabs(c.xf[i] - r.xf[i]));
        if (d > 1.f) what += "pos " + std::to_string((int)d) + " cm; ";
        if (r.isChar) {
            if ((r.kind == 'H' || r.kind == 'V' || r.kind == 'A') && memcmp(c.rno + 1, r.rno + 1, 3)) what += "act; ";
            if (r.lifeOk && std::fabs(c.life - r.life) > 0.1f) what += "life; ";
            if ((c.lay[0].mot & 0xFFFF) != (r.lay[0].mot & 0xFFFF)) what += "motion; ";
            else if (std::fabs(c.lay[0].frame - r.lay[0].frame) > 0.1f) what += "frame; ";
        }
        if (what.empty()) { same++; continue; }
        differ++;
        if ((int)list.a.size() < maxList) {
            Json e = Json::Object();
            e["class"] = r.cls;
            if (r.serial) e["ref"] = "u" + std::to_string(r.serial);
            e["what"] = what;
            list.push(e);
        }
    }
    int extra = 0;
    std::unordered_set<u8*> saved;
    for (auto& r : s.units) saved.insert(r.u);
    for (auto& l : g_live) {
        char k = l.vi->kind;
        if (!saved.count(l.u) && (k == 'H' || k == 'V' || k == 'A' || k == 'O' || k == 'W' || k == 'S')) extra++;
    }
    if (s.lp1) for (int k = 0; k < 24; k++) { unsigned w = Lp1MissionWord(k); h = Fnv(h, &w, 4); }
    Json j = Json::Object();
    j["same"] = same;
    j["differ"] = differ;
    j["gone"] = gone;
    if (lineChanged) j["line_changed"] = lineChanged;
    j["new"] = extra;
    j["hash_now"] = Hex64(h);
    j["hash_saved"] = Hex64(s.hash);
    if (s.lp1) {
        int fd = 0;
        for (int k = 0; k < 24; k++) if (Lp1MissionWord(k) != s.flags[k]) fd++;
        j["flag_words_differ"] = fd;
    }
    j["list"] = list;
    return j;
}

// ================================================================ rolling history
struct RingEnt { u8* u; uint32_t vt; float pos[3], quat[4]; uint8_t rno[3]; uint8_t kind; uint16_t act; uint16_t mot; float frame, life; int16_t line; };
struct RingFrame { double gameT = 0; unsigned exits = 0; std::vector<RingEnt> e; unsigned flags[24]; uint8_t groups[32]; bool lp1 = false, groupsOk = false; };
constexpr int kRingFrames = 1860;          // 30 s at <= 60 records per game second; trimmed by game time
constexpr size_t kRingUnits = 384;
constexpr double kRingSeconds = 30.0;
std::mutex g_rm;
std::vector<RingFrame> g_ring;             // circular
int g_ringHead = -1, g_ringCount = 0;
bool g_ringOn = false;
double g_gameT = 0;                        // game seconds recorded (sum of sMain dt / fps)
uint32_t g_lastFrames = 0xFFFFFFFF;
unsigned g_ringExits = 0;
double g_ringCostMs = 0, g_ringCostMax = 0;

void RingClear() { std::lock_guard<std::mutex> l(g_rm); g_ringHead = -1; g_ringCount = 0; }
void RingRecord() {
    double fr = 0;
    if (!LpcClockField("frames", &fr)) return;
    uint32_t f = (uint32_t)fr;
    if (f == g_lastFrames) return;   // no game update since the last record (menus)
    g_lastFrames = f;
    double paused = 0;
    if (LpcClockField("paused", &paused) && paused != 0) return;   // the frame counter runs on while frozen
    if (AreaExitCount() != g_ringExits) { RingClear(); g_ringExits = AreaExitCount(); }
    double t0 = Now();
    u8* m = nullptr;
    float dt = 1.f, fps = 29.97f;
    if (Rd((void*)kPlanetMain, &m) && m) { Rd(m + 0x68, &dt); Rd(m + 0x38, &fps); }
    if (!(fps > 1.f) || !std::isfinite(dt) || dt < 0 || dt > 10) { dt = 1.f; fps = 29.97f; }
    g_gameT += dt / fps;
    if (g_ringCount > 0 && g_gameT - g_ring[g_ringHead].gameT < 1.0 / 61.0 &&
        g_ring[g_ringHead].exits == g_ringExits) return;   // at most ~60 records per game second (120 fps copies)
    uint32_t key = 0;
    bool haveKey = LifeKey(&key);
    Walk(&g_live);
    std::lock_guard<std::mutex> l(g_rm);
    if (g_ring.size() < (size_t)kRingFrames) g_ring.resize(kRingFrames);
    g_ringHead = (g_ringHead + 1) % kRingFrames;
    g_ringCount = (std::min)(g_ringCount + 1, kRingFrames);
    RingFrame& rf = g_ring[g_ringHead];
    rf.gameT = g_gameT;
    rf.exits = g_ringExits;
    rf.e.clear();
    for (auto& lv : g_live) {
        char k = lv.vi->kind;
        if (k != 'H' && k != 'V' && k != 'A' && k != 'O' && k != 'S') continue;
        if (rf.e.size() >= kRingUnits) break;
        RingEnt e = {};
        e.u = lv.u; e.vt = lv.vt; e.kind = (uint8_t)k; e.line = (int16_t)lv.line;
        RdN(lv.u + oXf, e.pos, 12);
        RdN(lv.u + oXf + 0x10, e.quat, 16);
        if (lv.vi->isChar) {
            RdN(lv.u + oRno + 1, e.rno, 3);
            Rd(lv.u + oAct, &e.act);
            uint32_t mot = 0xFFFF;
            Rd(lv.u + oLayers + lMot, &mot);
            e.mot = (uint16_t)mot;
            Rd(lv.u + oLayers + lFrame, &e.frame);
            uint32_t bits = 0;
            if (haveKey && Rd(lv.u + oLife, &bits)) { bits ^= key; memcpy(&e.life, &bits, 4); }
        } else e.mot = 0xFFFF;
        rf.e.push_back(e);
    }
    rf.lp1 = !Lp1MissionStage().empty();
    if (rf.lp1) {
        for (int k = 0; k < 24; k++) rf.flags[k] = Lp1MissionWord(k);
        rf.groupsOk = m && RdN(m + kEnemySetFlag, rf.groups, 16) && RdN(m + kEnemyDeleteFlag, rf.groups + 16, 16);
    }
    // keep 30 s of game time
    while (g_ringCount > 1) {
        int oldest = (g_ringHead - g_ringCount + 1 + kRingFrames) % kRingFrames;
        if (g_gameT - g_ring[oldest].gameT <= kRingSeconds) break;
        g_ringCount--;
    }
    double ms = (Now() - t0) * 1000.0;
    g_ringCostMs = g_ringCostMs * 0.98 + ms * 0.02;
    g_ringCostMax = (std::max)(g_ringCostMax * 0.999, ms);
}
double RingSpan() {   // seconds held
    if (g_ringCount < 1) return 0;
    int oldest = (g_ringHead - g_ringCount + 1 + kRingFrames) % kRingFrames;
    return g_ring[g_ringHead].gameT - g_ring[oldest].gameT;
}
Json RingStatus() {
    std::lock_guard<std::mutex> l(g_rm);
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_ringOn;
    j["frames"] = g_ringCount;
    j["seconds"] = std::floor(RingSpan() * 100) / 100;
    j["units_last"] = g_ringCount ? (unsigned)g_ring[g_ringHead].e.size() : 0u;
    j["cost_ms_avg"] = std::floor(g_ringCostMs * 1000) / 1000;
    j["cost_ms_max"] = std::floor(g_ringCostMax * 1000) / 1000;
    return j;
}
// game thread: put the world back to the record `seconds` ago, drop the newer records
Json RingRewind(double seconds, std::string* why, bool* ok) {
    *ok = false;
    std::vector<UnitRec> recs;
    unsigned flags[24];
    uint8_t groups[32];
    bool lp1 = false, groupsOk = false;
    double got = 0;
    {
        std::lock_guard<std::mutex> l(g_rm);
        if (g_ringCount < 2) { *why = "history is empty (rewind on, then play)"; return Json::Object(); }
        if (g_ring[g_ringHead].exits != AreaExitCount()) { *why = "history is from another area instance"; return Json::Object(); }
        double target = g_ring[g_ringHead].gameT - seconds;
        int idx = g_ringHead, back = 0;
        while (back < g_ringCount - 1 && g_ring[idx].gameT > target) { idx = (idx - 1 + kRingFrames) % kRingFrames; back++; }
        const RingFrame& rf = g_ring[idx];
        got = g_ring[g_ringHead].gameT - rf.gameT;
        for (auto& e : rf.e) {
            UnitRec r;
            r.u = e.u; r.vt = e.vt; r.kind = (char)e.kind; r.line = e.line;
            r.isChar = e.mot != 0xFFFF || e.kind == 'H' || e.kind == 'V' || e.kind == 'A';
            memcpy(r.xf, e.pos, 12);
            memcpy(r.xf + 4, e.quat, 16);
            float scale[4] = {1, 1, 1, 0};
            RdN(e.u + oXf + 0x20, scale, 16);   // scale isn't recorded: keep the current one
            memcpy(r.xf + 8, scale, 16);
            memcpy(r.rno + 1, e.rno, 3);
            RdN(e.u + oRno, r.rno, 1);
            if (r.isChar) {
                RdN(e.u + oAct, r.act, 8);   // keep the request word, set the act number
                memcpy(r.act, &e.act, 2);
                RdN(e.u + oSpd, r.spd, 12);
                r.spd[0] = r.spd[1] = r.spd[2] = 0;   // velocity isn't recorded: stand still
                RdN(e.u + oJump, r.jump, kJump);
                RdN(e.u + oEnergy, r.energy, 8);
                r.life = e.life; r.lifeOk = std::isfinite(e.life);
                for (int i = 0; i < 8; i++) {   // only the base layer is recorded
                    u8* L = e.u + oLayers + i * kLayer;
                    Rd(L + lMot, &r.lay[i].mot); Rd(L + lAttr, &r.lay[i].attr); Rd(L + lWeight, &r.lay[i].weight);
                    Rd(L + lFrame, &r.lay[i].frame); Rd(L + lSpeed, &r.lay[i].speed);
                }
                r.lay[0].mot = e.mot;
                r.lay[0].frame = e.frame;
            }
            r.serial = ProbeSerialOf(e.u);
            recs.push_back(r);
        }
        lp1 = rf.lp1; groupsOk = rf.groupsOk;
        memcpy(flags, rf.flags, sizeof flags);
        memcpy(groups, rf.groups, sizeof groups);
        // history after that record is gone (the world is there again)
        g_ringCount -= back;
        g_ringHead = idx;
        g_gameT = rf.gameT;
    }
    LoadResult r;
    ApplyUnits(recs, false, true, &r);
    int flagBits = 0;
    if (lp1) ApplyFlags(flags, groups, groupsOk, &flagBits);
    g_lastFrames = 0xFFFFFFFF;
    Json j = Json::Object();
    j["rewound_s"] = std::floor(got * 100) / 100;
    j["restored_units"] = r.st.units;
    j["motions_replayed"] = r.st.motionsPlayed;
    j["killed_new"] = r.killed;
    if (r.gone) { j["gone_not_recreated"] = r.gone; j["gone_list"] = r.goneList; }
    if (r.recreated) j["recreated"] = r.recreated;
    if (r.lineChanged) { j["line_changed_kept"] = r.lineChanged; j["line_changed_list"] = r.lineList; }
    if (lp1) j["flag_bits_changed"] = flagBits;
    *ok = true;
    return j;
}

// ================================================================ anim
struct AnimHold { u8* u = nullptr; uint32_t vt = 0; unsigned exits = 0; };
std::string Fmt(const char* f, double v) { char b[32]; _snprintf_s(b, _TRUNCATE, f, v); return b; }
bool ResolveUnit(const std::string& ref, u8** u, std::string* why) {
    std::string r = Lower(ref);
    if (r == "you" || r == "me" || r == "player") {
        *u = (u8*)PlayerUnit();
        if (!*u) { *why = "no player unit (not in gameplay)"; return false; }
        return true;
    }
    return ProbeUnitAddr(ref, u, why);
}
Json LayersJ(u8* u) {
    Json a = Json::Array();
    for (int i = 0; i < 8; i++) {
        u8* L = u + oLayers + i * kLayer;
        uint32_t mot = 0xFFFF; uint16_t attr = 0; float w = 0, f = 0, fmax = 0, sp = 0;
        Rd(L + lMot, &mot); Rd(L + lAttr, &attr); Rd(L + lWeight, &w); Rd(L + lFrame, &f); Rd(L + 0x20, &fmax); Rd(L + lSpeed, &sp);
        if ((mot & 0xFFFF) == 0xFFFF) continue;
        Json j = Json::Object();
        j["layer"] = i;
        char b[16];
        _snprintf_s(b, _TRUNCATE, "0x%X", mot & 0xFFFF);
        j["motion"] = b;
        j["frame"] = std::floor(f * 100) / 100;
        j["frames"] = std::floor(fmax * 100) / 100;
        j["speed"] = std::floor(sp * 1000) / 1000;
        j["weight"] = std::floor(w * 1000) / 1000;
        _snprintf_s(b, _TRUNCATE, "0x%X", attr);
        j["attr"] = b;
        if (attr & 0x10) j["held"] = true;
        a.push(j);
    }
    return a;
}

Json ErrJ(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }
Json OkJ() { Json j = Json::Object(); j["ok"] = true; return j; }

// ---- held layers: re-applied at every safe point (the unit's act plays new motions / clears attr 0x10 every few frames)
struct Hold { u8* u; uint32_t vt; unsigned exits; int layer; uint32_t mot; uint16_t attr; float frame, dt; bool advanced; };
std::vector<Hold> g_holds;   // game thread only (door jobs + RewindSafePoint)
uint32_t g_holdFrames = 0xFFFFFFFF;
Hold* HoldFind(u8* u, int layer) {
    for (auto& h : g_holds) if (h.u == u && h.layer == layer) return &h;
    return nullptr;
}
void HoldApply(const Hold& h) {
    u8* L = h.u + oLayers + h.layer * kLayer;
    uint32_t cur = 0;
    if (!Rd(L + lMot, &cur)) return;
    if ((cur & 0xFFFF) != (h.mot & 0xFFFF)) PlayMotion(h.u, h.layer, h.mot & 0xFFFF, h.frame, 0.f, h.attr | 0x10);
    Wr(L + lFrame, h.frame);
    Wr(L + lAttr, (uint16_t)(h.attr | 0x10));
}
bool HoldSet(u8* u, int layer, float f, std::string* why) {
    u8* L = u + oLayers + layer * kLayer;
    Hold h = {};
    h.u = u; h.layer = layer; h.frame = f; h.exits = AreaExitCount(); h.dt = 1.f;
    if (!Rd(u, &h.vt) || !Rd(L + lMot, &h.mot) || !Rd(L + lAttr, &h.attr)) { *why = "can't read the layer"; return false; }
    if ((h.mot & 0xFFFF) == 0xFFFF) { *why = "no motion on layer " + std::to_string(layer); return false; }
    h.attr &= ~0x10;
    if (Hold* o = HoldFind(u, layer)) { h.mot = o->mot; h.attr = o->attr; *o = h; HoldApply(*o); return true; }
    g_holds.push_back(h);
    HoldApply(h);
    return true;
}
int HoldRelease(u8* u, int layer) {
    int n = 0;
    for (auto it = g_holds.begin(); it != g_holds.end();) {
        if (it->u == u && (layer < 0 || it->layer == layer)) {
            uint32_t vt = 0;
            if (it->exits == AreaExitCount() && Rd(u, &vt) && vt == it->vt)
                Wr(u + oLayers + it->layer * kLayer + lAttr, (uint16_t)(it->attr & ~0x10));
            it = g_holds.erase(it);
            n++;
        } else ++it;
    }
    return n;
}
void HoldsFrame() {
    if (g_holds.empty()) return;
    double fr = 0;
    LpcClockField("frames", &fr);
    double paused = 0;
    LpcClockField("paused", &paused);
    bool upd = (uint32_t)fr != g_holdFrames && paused == 0;
    g_holdFrames = (uint32_t)fr;
    for (auto it = g_holds.begin(); it != g_holds.end();) {
        uint32_t vt = 0, fl = 0;
        if (it->exits != AreaExitCount() || !Rd(it->u, &vt) || vt != it->vt || !Rd(it->u + oFlags, &fl) || (fl & 7) != 2) {
            it = g_holds.erase(it);   // the unit went away: forget it, never write
            continue;
        }
        if (upd) {
            float dt = 1.f;
            if (Rd(it->u + oDt, &dt) && std::isfinite(dt) && dt >= 0.f && dt < 10.f) it->dt = dt;
            it->advanced = true;
        }
        HoldApply(*it);
        ++it;
    }
}

Json AnimCommand(const std::vector<std::string>& args, const std::string& agent) {
    const char* usage = "anim <ref|you> [status] | frame <f> [layer] | release [layer] | replay [speed] | scrub <from> <to> [speed] | compare";
    if (args.size() >= 1 && Lower(args[0]) == "compare")
        return ErrJ("anim compare: not built (the LP1 side needs lp1door motion reads; use compare.py with both doors)");
    if (args.empty()) return ErrJ(usage);
    std::string ref = args[0], sub = args.size() > 1 ? Lower(args[1]) : "status";
    if (sub == "status") {
        Json j = OkJ();
        // read on the game thread: the layers change every update
        Job job;
        job.agent = agent; job.kind = "anim"; job.area = "rewind"; job.target = ref; job.desc = "anim status";
        auto out = std::make_shared<Json>(Json::Array());
        job.apply = [ref, out](Applied& ap, std::string* why) -> Step {
            u8* u = nullptr;
            if (!ResolveUnit(ref, &u, why)) return Step::Failed;
            *out = LayersJ(u);
            ap.extra["layers"] = *out;
            ap.watchSeconds = 0;
            return Step::Done;
        };
        return Submit(job);
    }
    Job job;
    job.agent = agent; job.kind = "anim"; job.area = "rewind"; job.target = ref + " " + sub;
    if (sub == "frame" || sub == "release") {
        int layer = 0;
        float f = 0.f;
        if (sub == "frame") {
            if (args.size() < 3) return ErrJ("anim <ref> frame <f> [layer]");
            f = (float)atof(args[2].c_str());
            layer = args.size() > 3 ? atoi(args[3].c_str()) : 0;
        } else layer = args.size() > 2 ? atoi(args[2].c_str()) : -1;   // release: all layers
        if (layer < -1 || layer > 7) return ErrJ("layer 0..7");
        bool hold = sub == "frame";
        job.apply = [ref, f, layer, hold](Applied& ap, std::string* why) -> Step {
            u8* u = nullptr;
            if (!ResolveUnit(ref, &u, why)) return Step::Failed;
            if (hold) {
                if (!HoldSet(u, layer, f, why)) return Step::Failed;
                ap.newv = Fmt("%.2f held", f);
            } else {
                int n = HoldRelease(u, layer);
                ap.newv = std::to_string(n) + " released";
            }
            ap.watchSeconds = 2;
            ap.extra["layers"] = LayersJ(u);
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "replay") {
        float sp = args.size() > 2 ? (float)atof(args[2].c_str()) : -1.f;
        job.apply = [ref, sp](Applied& ap, std::string* why) -> Step {
            u8* u = nullptr;
            if (!ResolveUnit(ref, &u, why)) return Step::Failed;
            u8* L = u + oLayers;
            uint32_t mot = 0xFFFF; uint16_t attr = 0; float speed = 1;
            Rd(L + lMot, &mot); Rd(L + lAttr, &attr); Rd(L + lSpeed, &speed);
            if ((mot & 0xFFFF) == 0xFFFF) { *why = "no motion on layer 0"; return Step::Failed; }
            if (!PlayMotion(u, 0, mot & 0xFFFF, 0.f, sp > 0 ? sp : speed, attr & ~0x50u)) { *why = "playMotion faulted (caught)"; return Step::Failed; }
            ap.newv = Fmt("motion 0x%X from frame 0", mot & 0xFFFF);
            ap.watchSeconds = 2;
            ap.extra["layers"] = LayersJ(u);
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "scrub") {
        if (args.size() < 4) return ErrJ("anim <ref> scrub <from> <to> [speed: motion frames per 1/30 s game time, default 1]");
        float from = (float)atof(args[2].c_str()), to = (float)atof(args[3].c_str());
        float sp = args.size() > 4 ? (float)atof(args[4].c_str()) : 1.f;
        if (!(sp > 0.f && sp <= 30.f)) return ErrJ("speed 0..30 motion frames per 1/30 s");
        struct Ctx { bool started = false; u8* u = nullptr; double t0 = 0; };
        auto c = std::make_shared<Ctx>();
        job.timeout = 20.0 + std::fabs(to - from) / sp / 10.0;
        job.apply = [ref, from, to, sp, c](Applied& ap, std::string* why) -> Step {
            if (!c->started) {
                if (!ResolveUnit(ref, &c->u, why)) return Step::Failed;
                if (!HoldSet(c->u, 0, from, why)) return Step::Failed;
                c->started = true;
                c->t0 = Now();
                return Step::Again;
            }
            Hold* h = HoldFind(c->u, 0);
            if (!h) { *why = "the unit went away (or anim release)"; return Step::Failed; }
            if (!h->advanced) return Step::Again;   // no game update since the last step (frozen)
            h->advanced = false;
            float step = sp * h->dt;
            h->frame += from <= to ? step : -step;
            bool done = from <= to ? h->frame >= to : h->frame <= to;
            if (done || Now() - c->t0 > 600) {
                h->frame = to;
                HoldApply(*h);
                HoldRelease(c->u, 0);
                ap.newv = Fmt("scrubbed to %.2f", to);
                ap.extra["seconds"] = Now() - c->t0;
                ap.watchSeconds = 2;
                return Step::Done;
            }
            return Step::Again;
        };
        return Submit(job);
    }
    return ErrJ(usage);
}

Json StateCommand(const std::vector<std::string>& args, const std::string& agent) {
    const char* usage = "state save <name> | load <name> | list | diff <name> | hash | drop <name|all>";
    std::string sub = args.size() ? Lower(args[0]) : "list";
    std::string name = args.size() > 1 ? args[1] : "";
    if (sub == "list") {
        Json j = OkJ(), a = Json::Array();
        std::lock_guard<std::mutex> l(g_sm);
        for (auto& p : g_saves) a.push(SaveSummary(*p.second));
        j["saves"] = a;
        return j;
    }
    if (sub == "drop") {
        std::lock_guard<std::mutex> l(g_sm);
        size_t n = 0;
        if (Lower(name) == "all") { n = g_saves.size(); g_saves.clear(); }
        else n = g_saves.erase(name);
        Json j = OkJ();
        j["dropped"] = (unsigned)n;
        return j;
    }
    if ((sub == "save" || sub == "load" || sub == "diff") && name.empty()) return ErrJ(usage);
    Job job;
    job.agent = agent; job.kind = "state"; job.area = "rewind"; job.target = sub + " " + name;
    if (sub == "save") {
        auto tries = std::make_shared<int>(0);
        job.apply = [name, tries](Applied& ap, std::string* why) -> Step {
            WarpState ws = WarpStatus();
            if (ws == WarpState::Menus || ws == WarpState::Loading) { *why = "a warp is running"; return Step::Failed; }
            // the gameplay camera (PlayerUnit) is missing for single frames now and then (120-fps copies, event
            // cameras): wait up to ~1 s of safe points before giving up
            if (!PlayerUnit()) { if (++*tries < 120) return Step::Again; *why = "not in gameplay"; return Step::Failed; }
            auto s = TakeSave(name);
            { std::lock_guard<std::mutex> l(g_sm); g_saves[name] = s; }
            ap.newv = name;
            ap.watchSeconds = 0;
            ap.extra["save"] = SaveSummary(*s);
            Log("rewind: state save '%s': %u units, area %s %s", name.c_str(), (unsigned)s->units.size(), s->area.c_str(), s->stage.c_str());
            return Step::Done;
        };
        return Submit(job);
    }
    if (sub == "load") {
        std::shared_ptr<Save> s;
        { std::lock_guard<std::mutex> l(g_sm); auto it = g_saves.find(name); if (it != g_saves.end()) s = it->second; }
        if (!s) return ErrJ("no save '" + name + "' (state list)");
        auto tries = std::make_shared<int>(0);
        job.apply = [s, tries](Applied& ap, std::string* why) -> Step {
            WarpState ws = WarpStatus();
            if (ws == WarpState::Menus || ws == WarpState::Loading) { *why = "a warp is running"; return Step::Failed; }
            if (!PlayerUnit() && s->player) { if (++*tries < 120) return Step::Again; }   // see save
            auto before = TakeSave("_before_load");   // undo = back to the moment of the load
            bool ok = false;
            Json r = LoadSave(*s, why, &ok);
            if (!ok) return Step::Failed;
            { std::lock_guard<std::mutex> l(g_sm); g_saves["_before_load"] = before; }
            ap.oldv = "_before_load";
            ap.newv = s->name;
            ap.extra["load"] = r;
            ap.watchSeconds = 3;
            ap.undo = [before](std::string* w) { bool ok2 = false; LoadSave(*before, w, &ok2); return ok2; };
            Log("rewind: state load '%s': %s", s->name.c_str(), r.dump().c_str());
            if (g_ringOn) RingClear();   // history after the load would mix two timelines
            return Step::Done;
        };
        job.timeout = 30;
        return Submit(job);
    }
    if (sub == "diff" || sub == "hash") {
        std::shared_ptr<Save> s;
        if (sub == "diff") {
            std::lock_guard<std::mutex> l(g_sm);
            auto it = g_saves.find(name);
            if (it != g_saves.end()) s = it->second;
            if (!s) return ErrJ("no save '" + name + "'");
        }
        int maxList = args.size() > 2 ? atoi(args[2].c_str()) : 20;
        job.apply = [s, maxList](Applied& ap, std::string* why) -> Step {
            if (s) ap.extra["diff"] = DiffSave(*s, maxList);
            else { auto t = TakeSave("_hash"); ap.extra["hash"] = Hex64(t->hash); ap.extra["units"] = (unsigned)t->units.size(); }
            ap.watchSeconds = 0;
            return Step::Done;
        };
        return Submit(job);
    }
    return ErrJ(usage);
}

Json RewindCmd(const std::vector<std::string>& args, const std::string& agent) {
    std::string sub = args.size() ? Lower(args[0]) : "status";
    if (sub == "status") return RingStatus();
    if (sub == "on" || sub == "off") {
        bool on = sub == "on";
        if (!on) RingClear();
        g_ringOn = on;
        Log("rewind: history %s (%s)", on ? "on" : "off", agent.c_str());
        return RingStatus();
    }
    double s = atof(sub.c_str());
    if (!(s > 0 && s <= kRingSeconds)) return ErrJ("rewind <seconds 0..30> | on | off | status");
    if (!g_ringOn) return ErrJ("history is off (rewind on, [Dev] RewindRing=1)");
    Job job;
    job.agent = agent; job.kind = "rewind"; job.area = "rewind"; job.target = sub;
    job.apply = [s](Applied& ap, std::string* why) -> Step {
        bool ok = false;
        Json r = RingRewind(s, why, &ok);
        if (!ok) return Step::Failed;
        ap.newv = Fmt("-%.2f s", s);
        ap.extra["rewind"] = r;
        ap.watchSeconds = 3;
        Log("rewind: %s", r.dump().c_str());
        return Step::Done;
    };
    return Submit(job);
}

}  // namespace

// ================================================================ entry points
Json RewindCommand(const std::string& cmd, const std::vector<std::string>& args, const std::string& agent) {
    if (cmd == "state") return StateCommand(args, agent);
    if (cmd == "anim") return AnimCommand(args, agent);
    if (cmd == "rewind") return RewindCmd(args, agent);
    if (cmd == "snapshot") {
        Json out;
        if (RewindSnapCommand(args, agent, &out)) return out;
        return ErrJ("snapshot: [Dev] FullSnapshot=1 needed (experimental)");
    }
    return ErrJ("unknown");
}

void RewindSafePoint() {   // door.cpp DoorSafePoint (game thread)
    static bool init = false;
    if (!init) {
        init = true;
        g_ringOn = GetPrivateProfileIntW(L"Dev", L"RewindRing", 0, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
        g_ringExits = AreaExitCount();
    }
    if (g_ringOn && PlayerUnit()) RingRecord();
    HoldsFrame();
}

// ---- F11 overlay (Present thread): reads the save list, runs commands on a worker thread (never waits here)
namespace {
std::mutex g_pm;
std::string g_panelLast;
void RunAsync(const std::string& cmd, std::vector<std::string> args) {
    struct Ctx { std::string cmd; std::vector<std::string> args; };
    auto* c = new Ctx{cmd, std::move(args)};
    HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD {
        auto* c = (Ctx*)p;
        Json r = c->cmd == "time" ? ClockCommand(c->args, "overlay", false) : RewindCommand(c->cmd, c->args, "overlay");
        std::string s = r.dump();
        if (s.size() > 300) s = s.substr(0, 300) + "...";
        { std::lock_guard<std::mutex> l(g_pm); g_panelLast = c->cmd + ": " + s; }
        delete c;
        return 0;
    }, c, 0, nullptr);
    if (t) CloseHandle(t); else delete c;
}
}  // namespace

std::vector<std::string> RewindSaveNames() {
    std::vector<std::string> v;
    std::lock_guard<std::mutex> l(g_sm);
    for (auto& p : g_saves) if (p.first[0] != '_') v.push_back(p.first);
    return v;
}
void RewindPanelAction(const char* what, const char* arg) {
    std::string w = what;
    if (w == "save") RunAsync("state", {"save", arg});
    else if (w == "load") RunAsync("state", {"load", arg});
    else if (w == "rewind") RunAsync("rewind", {arg});
    else if (w == "ring") RunAsync("rewind", {arg});
    else if (w == "freeze") RunAsync("time", {"pause"});
    else if (w == "resume") RunAsync("time", {"resume"});
    else if (w == "step") RunAsync("time", {"step", "1"});
    else if (w == "slow") RunAsync("time", {"scale", arg});
    else if (w == "replay") RunAsync("anim", {"you", "replay"});
}
std::string RewindPanelLast() { std::lock_guard<std::mutex> l(g_pm); return g_panelLast; }
bool RewindRingOn() { return g_ringOn; }
double RewindRingSeconds() { std::lock_guard<std::mutex> l(g_rm); return RingSpan(); }

void RewindPanel() {   // overlay.cpp Panel()
    if (!DoorEnabled()) return;
    if (!ImGui::CollapsingHeader("Rewind (save-states, history, time)")) return;
    static char name[32] = "a";
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("##rwname", name, sizeof name);
    ImGui::SameLine();
    if (ImGui::Button("Save")) RewindPanelAction("save", name);
    ImGui::SameLine();
    if (ImGui::Button("Load")) RewindPanelAction("load", name);
    auto names = RewindSaveNames();
    if (!names.empty()) {
        ImGui::TextDisabled("saves:");
        for (auto& n : names) {
            ImGui::SameLine();
            if (ImGui::SmallButton(n.c_str())) RewindPanelAction("load", n.c_str());
        }
    }
    bool on = RewindRingOn();
    if (ImGui::Checkbox("History (30 s)", &on)) RewindPanelAction("ring", on ? "on" : "off");
    if (on) {
        ImGui::SameLine();
        ImGui::Text("%.1f s held", RewindRingSeconds());
        if (ImGui::Button("Back 2 s")) RewindPanelAction("rewind", "2");
        ImGui::SameLine();
        if (ImGui::Button("Back 5 s")) RewindPanelAction("rewind", "5");
        ImGui::SameLine();
        if (ImGui::Button("Back 10 s")) RewindPanelAction("rewind", "10");
    }
    if (ImGui::Button("Freeze")) RewindPanelAction("freeze", "");
    ImGui::SameLine();
    if (ImGui::Button("Step")) RewindPanelAction("step", "");
    ImGui::SameLine();
    if (ImGui::Button("Resume")) RewindPanelAction("resume", "");
    ImGui::SameLine();
    if (ImGui::Button("x0.25")) RewindPanelAction("slow", "0.25");
    ImGui::SameLine();
    if (ImGui::Button("x1")) RewindPanelAction("slow", "1");
    ImGui::SameLine();
    if (ImGui::Button("Replay my motion")) RewindPanelAction("replay", "");
    std::string last = RewindPanelLast();
    if (!last.empty()) ImGui::TextWrapped("%s", last.c_str());
}

}  // namespace door
void RewindPanelHost() { door::RewindPanel(); }   // overlay.cpp (global name, no door header there)
