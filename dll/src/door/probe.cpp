// Probe 2026-11-06: the dev door made cheaper for agents (notes\door.md "Reads by field name", "units filters",
// "Events"). Three parts:
//  1. Reads / writes by struct field name, from LPC.types (work\dll\tools\gen_types.py: names, offsets and types from
//     our recovered structures; no game code). `read player.mLife`, `read unit:u17.mPos`, `read @g_sCamera.mPause`,
//     `read @0x01234567:uCoord.mPos.y`, pointers followed with `->` (or `.`); `fields-of <class> [filter]`.
//     The class of an object comes from its vtable (LPC.types maps vtable -> class), so a pointer lands on the real
//     subclass. Writes: same paths, `--unsafe` (no type / range knowledge, like raw writes), logged and undoable.
//  2. `units [--kind HVAOW|all] [--near M] [--class uEm*|uHuman] [--fields a,b] [--limit N] [--line N] [--dead]`:
//     every unit with a stable ref `u<serial>` (the serial is given when the unit first shows up on a move line; a ref
//     to a unit that has gone answers an error, never another unit's memory). `units` with no arguments stays Lens's
//     per-line class count.
//  3. An event ring (`events [since <seq>] [--kind k1,k2*] [--match k=v] [--limit N]`): area / scene / warp, player
//     died / respawned, units spawned / killed / removed, LP1 stage / flags / clear / radio / mission log lines, door
//     changes (applied, refused, undone, rolled back), LPC.log ERROR lines, time paused / resumed.
//     `door.py wait event <kind> [--match k=v]` waits on it.
// Game thread work (unit scan, polls) runs at the door's safe point (DoorSafePoint), only with the door on.
#include "door_internal.h"
#include "../dev/warp.h"
#include "../lp1/mission.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <unordered_map>

extern "C" bool LpcClockField(const char* name, double* v);  // clock.cpp (time.* fields)

namespace door {

namespace {

// ================================================================ memory helpers (guarded)
bool Rd(const void* p, void* out, size_t n) {
    __try { memcpy(out, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Wr(void* p, const void* in, size_t n) {
    __try { memcpy(p, in, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool RdT(const void* p, T* v) { return Rd(p, v, sizeof(T)); }
bool Plausible(uintptr_t a) { return a >= 0x10000 && (a & 3) == 0; }

std::string Hex(uint32_t v) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%08X", v); return b; }
std::string HexS(uint32_t v) { char b[16]; _snprintf_s(b, _TRUNCATE, "0x%X", v); return b; }
double R1(double v) { return std::floor(v * 10.0 + 0.5) / 10.0; }

bool Glob(const char* p, const char* s) {  // '*' and '?', case-insensitive
    if (!*p) return !*s;
    if (*p == '*') return Glob(p + 1, s) || (*s && Glob(p, s + 1));
    if (!*s) return false;
    if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) return Glob(p + 1, s + 1);
    return false;
}

// ================================================================ LPC.types
enum TK : uint8_t { tBool, tU8, tS8, tU16, tS16, tU32, tS32, tU64, tS64, tF32, tPtr, tCstr, tVec2, tF3, tVec3, tVec4,
                    tQuat, tColor, tMatrix, tAabb, tSize, tPoint, tBytes, tXorLife, tStruct };
const char* kTkName[] = {"bool", "u8", "s8", "u16", "s16", "u32", "s32", "u64", "s64", "f32", "ptr", "cstr", "vec2",
                         "f3", "vec3", "vec4", "quat", "color", "matrix", "aabb", "size", "point", "bytes", "xorlife",
                         "struct"};

struct FieldInfo {
    uint32_t off = 0, n = 1, bytes = 0;  // bytes: tBytes length
    std::string name;
    TK t = tU32;
    int cls = -1;                         // tStruct: the embedded class; tPtr: target class hint (P:)
};
struct ClassInfo {
    std::string name, parentName;
    int parent = -1;
    uint32_t size = 0, vt = 0, typeId = 0;
    std::vector<FieldInfo> f;
};
struct Global { uint32_t addr; std::string name; int cls; };

struct Types {
    bool tried = false, ok = false;
    std::string why, file;
    std::vector<ClassInfo> c;
    std::unordered_map<std::string, int> byName;  // lower case
    std::unordered_map<uint32_t, int> byVt;
    std::vector<Global> g;
    size_t fields = 0;
    int idCharBase = -1;  // uCharacterBase
};
Types g_t;
std::mutex g_tm;

uint32_t ElemSize(const FieldInfo& f) {
    switch (f.t) {
    case tBool: case tU8: case tS8: return 1;
    case tU16: case tS16: return 2;
    case tU32: case tS32: case tF32: case tPtr: case tCstr: case tColor: case tXorLife: return 4;
    case tU64: case tS64: case tVec2: case tSize: case tPoint: return 8;
    case tF3: return 12;
    case tVec3: case tVec4: case tQuat: return 16;
    case tMatrix: return 64;
    case tAabb: return 32;
    case tBytes: return f.bytes;
    case tStruct: return f.cls >= 0 ? g_t.c[f.cls].size : 0;
    }
    return 4;
}

bool ParseTk(const std::string& s, FieldInfo* f, std::vector<std::pair<FieldInfo*, std::string>>* later) {
    for (int i = 0; i <= (int)tXorLife; i++)
        if (s == kTkName[i]) { f->t = (TK)i; return true; }
    if (s.rfind("bytes:", 0) == 0) { f->t = tBytes; f->bytes = (uint32_t)atoi(s.c_str() + 6); return f->bytes > 0; }
    if (s.rfind("S:", 0) == 0) { f->t = tStruct; later->push_back({f, s.substr(2)}); return true; }
    if (s.rfind("P:", 0) == 0) { f->t = tPtr; later->push_back({f, s.substr(2)}); return true; }
    return false;
}

void LoadTypesLocked() {
    if (g_t.tried) return;
    g_t.tried = true;
    std::wstring path = g_gameDir + L"\\LPC.types";
    char a[MAX_PATH * 2];
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, a, sizeof(a), nullptr, nullptr);
    g_t.file = a;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { g_t.why = "LPC.types not found next to the game (build.bat / install_build.ps1 put it there)"; return; }
    DWORD size = GetFileSize(h, nullptr), got = 0;
    std::string text(size, '\0');
    ReadFile(h, &text[0], size, &got, nullptr);
    CloseHandle(h);
    if (text.compare(0, 8, "LPCTYPES") != 0) { g_t.why = "LPC.types: not an LPC.types file"; return; }
    std::vector<std::pair<FieldInfo*, std::string>> later;
    g_t.c.reserve(3600);
    size_t pos = 0;
    std::vector<std::string> w;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos);
        pos = e + 1;
        if (line.empty()) continue;
        w.clear();
        size_t s = 0;
        for (;;) {
            size_t t = line.find('\t', s);
            w.push_back(line.substr(s, t == std::string::npos ? std::string::npos : t - s));
            if (t == std::string::npos) break;
            s = t + 1;
        }
        if (w[0] == "C" && w.size() >= 5) {
            ClassInfo c;
            c.name = w[1];
            c.parentName = w[2] == "-" ? "" : w[2];
            c.size = strtoul(w[3].c_str(), nullptr, 16);
            c.vt = w[4] == "-" ? 0 : strtoul(w[4].c_str(), nullptr, 16);
            c.typeId = (w.size() > 5 && w[5] != "-") ? strtoul(w[5].c_str(), nullptr, 16) : 0;
            g_t.c.push_back(c);
        } else if (w[0] == "F" && w.size() >= 5 && !g_t.c.empty()) {
            FieldInfo f;
            f.off = strtoul(w[1].c_str(), nullptr, 16);
            f.name = w[2];
            f.n = (uint32_t)(std::max)(1, atoi(w[4].c_str()));
            g_t.c.back().f.push_back(f);
        } else if (w[0] == "G" && w.size() >= 4) {
            g_t.g.push_back({(uint32_t)strtoul(w[1].c_str(), nullptr, 16), w[2], -1});  // class resolved below
        }
    }
    // second pass: field types (needs every class first) - re-read the F lines' type column
    {
        size_t ci = (size_t)-1, fi = 0;
        pos = 0;
        later.clear();
        std::vector<std::string> gcls;
        while (pos < text.size()) {
            size_t e = text.find('\n', pos);
            if (e == std::string::npos) e = text.size();
            const char* l = text.c_str() + pos;
            size_t len = e - pos;
            pos = e + 1;
            if (len < 2) continue;
            if (l[0] == 'C' && l[1] == '\t') { ci++; fi = 0; continue; }
            if ((l[0] == 'F' || l[0] == 'G') && l[1] == '\t') {
                std::string line(l, len);
                size_t t1 = line.find('\t', 2), t2 = line.find('\t', t1 + 1), t3 = line.find('\t', t2 + 1);
                std::string col3 = line.substr(t2 + 1, t3 == std::string::npos ? std::string::npos : t3 - t2 - 1);
                if (l[0] == 'G') { gcls.push_back(col3); continue; }
                if (ci < g_t.c.size() && fi < g_t.c[ci].f.size()) {
                    FieldInfo* f = &g_t.c[ci].f[fi];
                    if (!ParseTk(col3, f, &later)) f->t = tBytes, f->bytes = 4;
                }
                fi++;
            }
        }
        for (size_t i = 0; i < g_t.c.size(); i++) {
            std::string k = Lower(g_t.c[i].name);
            g_t.byName[k] = (int)i;
            if (g_t.c[i].vt) g_t.byVt[g_t.c[i].vt] = (int)i;
            g_t.fields += g_t.c[i].f.size();
        }
        for (auto& c : g_t.c) {
            auto it = g_t.byName.find(Lower(c.parentName));
            c.parent = c.parentName.empty() || it == g_t.byName.end() ? -1 : it->second;
        }
        for (auto& p : later) {
            auto it = g_t.byName.find(Lower(p.second));
            if (p.first) p.first->cls = it == g_t.byName.end() ? -1 : it->second;
            if (p.first && p.first->t == tStruct && p.first->cls < 0) { p.first->t = tBytes; p.first->bytes = 4; }
        }
        for (size_t i = 0; i < g_t.g.size() && i < gcls.size(); i++) {
            auto it = g_t.byName.find(Lower(gcls[i]));
            g_t.g[i].cls = it == g_t.byName.end() ? -1 : it->second;
        }
    }
    auto cb = g_t.byName.find("ucharacterbase");
    g_t.idCharBase = cb == g_t.byName.end() ? -1 : cb->second;
    g_t.ok = !g_t.c.empty();
    if (!g_t.ok) g_t.why = "LPC.types: no classes";
    Log("door probe: LPC.types %s: %u classes, %u fields, %u globals", g_t.ok ? "loaded" : "FAILED",
        (unsigned)g_t.c.size(), (unsigned)g_t.fields, (unsigned)g_t.g.size());
}

bool TypesReady(std::string* why) {
    std::lock_guard<std::mutex> l(g_tm);
    LoadTypesLocked();
    if (!g_t.ok && why) *why = g_t.why;
    return g_t.ok;
}

int ClassByName(const std::string& n) {
    auto it = g_t.byName.find(Lower(n));
    return it == g_t.byName.end() ? -1 : it->second;
}
bool IsA(int cls, int base) {
    for (int k = 0; cls >= 0 && k < 64; k++, cls = g_t.c[cls].parent) if (cls == base) return true;
    return false;
}
int ClassOfObject(const uint8_t* obj) {  // vtable -> class (no game code called)
    uint32_t vt = 0;
    if (!obj || !RdT(obj, &vt)) return -1;
    auto it = g_t.byVt.find(vt);
    return it == g_t.byVt.end() ? -1 : it->second;
}
char KindOf(int cls) {
    if (cls < 0) return '-';
    switch (g_t.c[cls].typeId >> 24) {
    case 0x01: case 0x08: return 'H';
    case 0x02: return 'V';
    case 0x03: return 'A';
    case 0x04: return 'W';
    case 0x05: return 'S';
    case 0x06: return 'O';
    case 0x07: return 'E';
    case 0x10: return 'C';
    }
    return '-';
}

// field by name in the class chain: exact, case-insensitive, then with an "m" / "mp" prefix ("pos" -> mPos)
const FieldInfo* FindField(int cls, const std::string& name, int* owner) {
    const std::string cands[4] = {name, name, "m" + name, "mp" + name};
    for (int pass = 0; pass < 4; pass++)
        for (int c = cls, k = 0; c >= 0 && k < 64; c = g_t.c[c].parent, k++)
            for (auto& f : g_t.c[c].f)
                if (pass == 0 ? f.name == name : !_stricmp(f.name.c_str(), cands[pass].c_str())) { *owner = c; return &f; }
    return nullptr;
}
std::string Suggest(int cls, const std::string& name) {
    std::string l = Lower(name), out;
    int n = 0;
    for (int c = cls, k = 0; c >= 0 && k < 64 && n < 8; c = g_t.c[c].parent, k++)
        for (auto& f : g_t.c[c].f)
            if (Lower(f.name).find(l.size() > 1 && l[0] == 'm' ? l.substr(1) : l) != std::string::npos && n++ < 8)
                out += (out.empty() ? "" : ", ") + f.name;
    return out;
}

// ================================================================ unit table (game thread scan)
struct UEnt {
    uint8_t* addr = nullptr;
    uint32_t vt = 0, serial = 0;
    int cls = -1, line = 0;
    char kind = '-';
    bool isChar = false, lifeOk = false, dead = false;
    float life = 0, pos[3] = {};
    unsigned long long seen = 0, born = 0;
    uint32_t rno = 0;          // objects: cUnit +0x18 (LP1's door logs its changes as unit_state; Crumble2 2026-11-26)
    bool rnoOk = false;
    double rnoT = 0;
};
struct Grave { int cls; char kind; double t; float pos[3]; bool killed; };
std::mutex g_um;
std::unordered_map<uint8_t*, UEnt> g_units;
std::unordered_map<uint32_t, uint8_t*> g_bySerial;
std::map<uint32_t, Grave> g_grave;
uint32_t g_serial;
unsigned long long g_scan;
double g_scanMs, g_scanMaxMs, g_lastScanT;
uint32_t g_playerSerial;
bool g_playerDead;

bool LifeOf(uint8_t* u, float* life) {  // uCharacterBase mLife: +0x18D8 XOR *(g_sNetRuleMediator + 0x1F58)
    uint32_t med = 0, key = 0, bits = 0;
    if (!RdT((void*)0x01852850, &med) || !med || !RdT((uint8_t*)(uintptr_t)med + 0x1F58, &key) || !RdT(u + 0x18D8, &bits))
        return false;
    bits ^= key;
    float f;
    memcpy(&f, &bits, 4);
    if (!std::isfinite(f) || std::fabs(f) > 1e7f) return false;
    *life = f;
    return true;
}
bool LifeKey(uint32_t* key) {
    uint32_t med = 0;
    return RdT((void*)0x01852850, &med) && med && RdT((uint8_t*)(uintptr_t)med + 0x1F58, key);
}
bool Tracked(char k) { return k == 'H' || k == 'V' || k == 'A' || k == 'O' || k == 'W'; }

// ================================================================ events
std::mutex g_em;
std::deque<Json> g_ev;
unsigned long long g_evSeq = 1;
double g_t0;
double g_gt0;   // Turbo 2026-11-29: time.gameSeconds when the door opened (events' gt counts from there)
const size_t kEvMax = 16384;   // Sound 2026-11-24: was 4096 (a 7-min s223 tour with cue events dropped its first teleports)

void Ev(const char* kind, Json data = Json::Object()) {
    if (!DoorEnabled()) return;
    double f = 0;
    LpcClockField("frames", &f);
    double gt = 0;
    LpcClockField("gameSeconds", &gt);   // Turbo 2026-11-29: game seconds (compare / timeline at `time speed` x)
    std::lock_guard<std::mutex> l(g_em);
    Json e = Json::Object();
    e["seq"] = g_evSeq++;
    e["t"] = R1((Now() - g_t0) * 100.0) / 100.0;
    e["f"] = f;
    e["gt"] = R1((gt - g_gt0) * 100.0) / 100.0;
    e["kind"] = kind;
    for (auto& p : data.o) e.o.push_back(p);
    g_ev.push_back(e);
    while (g_ev.size() > kEvMax) g_ev.pop_front();
}
Json Vec3J(const float* p) {
    Json a = Json::Array();
    for (int i = 0; i < 3; i++) a.push(Json(R1(p[i])));
    return a;
}
std::string RefOf(uint32_t serial) { return "u" + std::to_string(serial); }
Json UnitJ(const UEnt& e) {
    Json j = Json::Object();
    j["ref"] = RefOf(e.serial);
    j["class"] = e.cls >= 0 ? g_t.c[e.cls].name : "?";
    j["k"] = std::string(1, e.kind);
    j["pos"] = Vec3J(e.pos);
    return j;
}

void Scan() {
    if (!g_t.ok) return;
    double t0 = Now();
    struct Seen { uint8_t* a; uint32_t vt; int cls; int line; };
    static std::vector<Seen> seen;
    seen.clear();
    uint8_t* su = nullptr;
    if (!RdT((void*)0x018D0CD0, &su) || !su) return;
    for (int line = 0; line < 64; line++) {
        uint8_t* u = nullptr;
        if (!RdT(su + 0x20 + line * 0x18 + 0xC, &u)) continue;
        for (int n = 0; u && n < 8192; n++) {
            if (!Plausible((uintptr_t)u)) break;
            uint32_t vt = 0;
            if (!RdT(u, &vt)) break;
            auto it = g_t.byVt.find(vt);
            if (it != g_t.byVt.end()) seen.push_back({u, vt, it->second, line});
            uint8_t* next = nullptr;
            if (!RdT(u + 0xC, &next)) break;
            u = next;
        }
    }
    uint8_t* me = (uint8_t*)PlayerUnit();
    uint32_t key = 0;
    bool haveKey = LifeKey(&key);
    std::vector<Json> spawned, killed, removed, states;
    std::map<char, int> spawnedKinds, removedKinds;
    {
        std::lock_guard<std::mutex> l(g_um);
        unsigned long long sc = ++g_scan;
        for (auto& s : seen) {
            auto it = g_units.find(s.a);
            if (it != g_units.end() && it->second.vt != s.vt) {  // the address now holds another object
                UEnt& o = it->second;
                g_grave[o.serial] = {o.cls, o.kind, Now(), {o.pos[0], o.pos[1], o.pos[2]}, o.dead};
                g_bySerial.erase(o.serial);
                g_units.erase(it);
                it = g_units.end();
            }
            if (it == g_units.end()) {
                UEnt e;
                e.addr = s.a; e.vt = s.vt; e.cls = s.cls; e.serial = ++g_serial; e.born = sc;
                e.kind = KindOf(s.cls);
                // objects too (Crumble2 2026-11-26): LP2's uOm are uCharacters with a life, and LP1's door logs their
                // kills (a breakable whose life runs out), so a tour compares object breaks on both sides
                // (type id 0x06xxxxxx = the uOm family; LPC.types doesn't chain them to uCharacterBase)
                e.isChar = e.kind == 'O' || (g_t.idCharBase >= 0 && IsA(s.cls, g_t.idCharBase) &&
                                             (e.kind == 'H' || e.kind == 'V' || e.kind == 'A'));
                it = g_units.emplace(s.a, e).first;
                g_bySerial[e.serial] = s.a;
                if (Tracked(e.kind)) {
                    Rd(s.a + 0x30, it->second.pos, 12);
                    spawnedKinds[e.kind]++;
                    spawned.push_back(UnitJ(it->second));
                }
            }
            UEnt& e = it->second;
            e.seen = sc;
            e.line = s.line;
            if (Tracked(e.kind)) Rd(s.a + 0x30, e.pos, 12);
            if (e.isChar && haveKey) {
                uint32_t bits = 0;
                if (RdT(s.a + 0x18D8, &bits)) {
                    bits ^= key;
                    float f;
                    memcpy(&f, &bits, 4);
                    if (std::isfinite(f)) {
                        bool was = e.lifeOk && e.life > 0;
                        e.life = f;
                        e.lifeOk = true;
                        float mx = 1.f;   // an object without a life (LP1: lifeMax 0) is never "killed" (LP1's door rule)
                        if (e.kind == 'O' && !RdT(s.a + 0x18D4, &mx)) mx = 0.f;
                        // Squad10 2026-11-29: a unit leaving by its group's delete request (uCharacterBase
                        // mIsDeleteUnitReq +0x1938, LP1's silent group delete) reads life 0 while it fades: LP1's door
                        // sees those units go (units_cleared), not die; ours logged 24-25 "kills" at s223's 13/10
                        uint8_t leaving = 0;
                        if (e.kind != 'O' && RdT(s.a + 0x1938, &leaving) && leaving) mx = 0.f;
                        if (was && f <= 0 && !e.dead && mx > 0.f) {
                            e.dead = true;
                            Json j = UnitJ(e);
                            if (s.a == me) j["player"] = true;
                            killed.push_back(j);
                        } else if (f > 0) e.dead = false;
                    }
                }
            }
            if (e.kind == 'O') {   // Crumble2 2026-11-26: as LP1's door: rno changes of objects, 0.25 s apart
                uint32_t r = 0;
                if (RdT(s.a + 0x18, &r)) {
                    double nowT = Now();
                    if (e.rnoOk && r != e.rno && nowT - e.rnoT > 0.25) {
                        Json j = UnitJ(e);
                        j["rno"] = Hex(r);
                        j["was"] = Hex(e.rno);
                        states.push_back(j);
                        e.rnoT = nowT;
                    }
                    e.rno = r;
                    e.rnoOk = true;
                }
            }
        }
        for (auto it = g_units.begin(); it != g_units.end();) {
            if (it->second.seen == sc) { ++it; continue; }
            UEnt& o = it->second;
            g_grave[o.serial] = {o.cls, o.kind, Now(), {o.pos[0], o.pos[1], o.pos[2]}, o.dead};
            if (Tracked(o.kind)) {
                removedKinds[o.kind]++;
                Json j = UnitJ(o);
                if (o.dead) j["was_killed"] = true;
                removed.push_back(j);
            }
            g_bySerial.erase(o.serial);
            it = g_units.erase(it);
        }
        while (g_grave.size() > 8192) g_grave.erase(g_grave.begin());
        // the player
        auto pit = me ? g_units.find(me) : g_units.end();
        if (pit != g_units.end()) {
            UEnt& p = pit->second;
            if (p.serial != g_playerSerial) {
                if (g_playerSerial) { Json j = UnitJ(p); Ev("player_unit", j); }
                g_playerSerial = p.serial;
            }
            if (p.lifeOk) {
                if (p.life <= 0 && !g_playerDead) { g_playerDead = true; Json j = UnitJ(p); Ev("player_died", j); }
                else if (p.life > 0 && g_playerDead) {
                    g_playerDead = false;
                    Json j = UnitJ(p);
                    j["life"] = R1(p.life);
                    Ev("player_respawned", j);
                }
            }
        }
    }
    // a whole area appearing / going away is one event, not hundreds
    auto many = [](const char* kind, std::vector<Json>& v, std::map<char, int>& k) {
        if (v.size() > 24) {
            Json j = Json::Object(), kk = Json::Object();
            j["count"] = (unsigned)v.size();
            for (auto& p : k) kk[std::string(1, p.first)] = p.second;
            j["kinds"] = kk;
            Ev(kind, j);
            return true;
        }
        return false;
    };
    if (!many("units_appeared", spawned, spawnedKinds)) for (auto& j : spawned) Ev("unit_spawned", j);
    for (auto& j : killed) Ev("unit_killed", j);
    for (auto& j : states) Ev("unit_state", j);
    if (!many("units_cleared", removed, removedKinds)) for (auto& j : removed) Ev("unit_removed", j);
    g_scanMs = (Now() - t0) * 1000.0;
    g_scanMaxMs = (std::max)(g_scanMaxMs * 0.999, g_scanMs);
}

// unit ref "u17" / "17" / "0x1A2B3C40" -> live unit; false + why (stale / unknown)
bool UnitByRef(const std::string& ref, uint8_t** addr, int* cls, uint32_t* serial, std::string* why) {
    std::string r = ref;
    std::lock_guard<std::mutex> l(g_um);
    if (r.size() > 2 && r[0] == '0' && (r[1] == 'x' || r[1] == 'X')) {
        uint8_t* a = (uint8_t*)(uintptr_t)strtoul(r.c_str(), nullptr, 16);
        auto it = g_units.find(a);
        if (it == g_units.end() || it->second.seen != g_scan) { *why = "no live unit at " + r + " (door units lists them)"; return false; }
        *addr = a; *cls = it->second.cls; *serial = it->second.serial;
        return true;
    }
    if (!r.empty() && (r[0] == 'u' || r[0] == 'U')) r = r.substr(1);
    uint32_t s = strtoul(r.c_str(), nullptr, 10);
    auto it = g_bySerial.find(s);
    if (it == g_bySerial.end()) {
        auto g = g_grave.find(s);
        if (g != g_grave.end()) {
            char b[160];
            _snprintf_s(b, _TRUNCATE, "unit ref u%u is stale: %s (%c) %s %.1f s ago", s,
                        g->second.cls >= 0 ? g_t.c[g->second.cls].name.c_str() : "?", g->second.kind,
                        g->second.killed ? "was killed and removed" : "was removed", Now() - g->second.t);
            *why = b;
        } else *why = "no unit ref u" + std::to_string(s) + " (door units lists them)";
        return false;
    }
    auto u = g_units.find(it->second);
    if (u == g_units.end() || u->second.serial != s) { *why = "unit ref u" + std::to_string(s) + " is stale"; return false; }
    *addr = u->first; *cls = u->second.cls; *serial = s;
    return true;
}

// ================================================================ paths
struct Seg { std::string name; int idx = -1; };
struct Loc {
    uint8_t* obj = nullptr;     // the object the last field belongs to
    int objCls = -1;
    uint8_t* addr = nullptr;    // the value
    const FieldInfo* f = nullptr;
    int owner = -1;             // class that declares f
    TK t = tStruct;
    uint32_t n = 1;             // elements to read
    int comp = -1;              // vector component
    int structCls = -1;         // value is an embedded / pointed-to object
    std::string base;
};

bool SplitSegs(const std::string& s, std::vector<Seg>* out, std::string* why) {
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '.') { i++; continue; }
        if (s.compare(i, 2, "->") == 0) { i += 2; continue; }
        if (s[i] == '[') {
            size_t e = s.find(']', i);
            if (e == std::string::npos || out->empty()) { *why = "bad index in path"; return false; }
            out->back().idx = atoi(s.substr(i + 1, e - i - 1).c_str());
            i = e + 1;
            continue;
        }
        size_t e = i;
        while (e < s.size() && s[e] != '.' && s[e] != '[' && s.compare(e, 2, "->") != 0) e++;
        Seg g;
        g.name = s.substr(i, e - i);
        out->push_back(g);
        i = e;
    }
    return true;
}

bool IsVec(TK t) { return t == tVec2 || t == tF3 || t == tVec3 || t == tVec4 || t == tQuat || t == tSize || t == tPoint; }
int CompIndex(const std::string& s) {
    if (s.size() != 1) return -1;
    switch (tolower((unsigned char)s[0])) {
    case 'x': case '0': return 0;
    case 'y': case '1': return 1;
    case 'z': case '2': return 2;
    case 'w': case '3': return 3;
    }
    return -1;
}

// walk the segments from an object
bool Walk(uint8_t* obj, int cls, const std::vector<Seg>& segs, size_t from, Loc* L, std::string* why) {
    L->obj = obj; L->objCls = cls; L->addr = obj; L->t = tStruct; L->structCls = cls; L->f = nullptr;
    std::string so = L->base;
    for (size_t i = from; i < segs.size(); i++) {
        const Seg& sg = segs[i];
        if (L->f && L->comp < 0 && IsVec(L->t)) {  // .x / .y / .z / .w of a vector value
            int c = CompIndex(sg.name);
            if (c < 0 || (uint32_t)c * 4 >= ElemSize(*L->f)) { *why = so + " is a " + kTkName[L->t] + ": use .x .y .z (.w)"; return false; }
            L->addr += c * 4; L->comp = c; L->t = tF32; L->n = 1;
            so += "." + sg.name;
            continue;
        }
        if (L->f && L->t == tPtr) {  // follow the pointer
            uint32_t p = 0;
            if (!RdT(L->addr, &p)) { *why = so + ": not readable"; return false; }
            if (!p) { *why = so + " is null"; return false; }
            if (!Plausible(p)) { *why = so + " = " + Hex(p) + ": not a pointer"; return false; }
            int c = ClassOfObject((uint8_t*)(uintptr_t)p);
            if (c < 0) c = L->f->cls;
            if (c < 0) { *why = so + " -> " + Hex(p) + ": no known class there (no MT vtable); read it as @" + Hex(p) + ":<Class>.<field>"; return false; }
            obj = (uint8_t*)(uintptr_t)p; cls = c;
            L->obj = obj; L->objCls = c; L->addr = obj; L->t = tStruct; L->structCls = c; L->f = nullptr;
        } else if (L->f && L->t == tStruct) {
            obj = L->addr; cls = L->structCls;
            L->obj = obj; L->objCls = cls; L->f = nullptr;
        } else if (L->f) {
            *why = so + " is a " + std::string(kTkName[L->t]) + " (no fields inside)";
            return false;
        }
        int owner = -1;
        const FieldInfo* f = FindField(cls, sg.name, &owner);
        if (!f) {
            std::string s = Suggest(cls, sg.name);
            *why = "no field '" + sg.name + "' in " + g_t.c[cls].name + " or its parents" + (s.empty() ? "" : " (similar: " + s + ")") +
                   "; door fields-of " + g_t.c[cls].name + " lists them";
            return false;
        }
        L->f = f; L->owner = owner; L->t = f->t; L->n = f->n; L->comp = -1;
        L->addr = obj + f->off;
        L->structCls = f->t == tStruct ? f->cls : -1;
        if (sg.idx >= 0) {
            if ((uint32_t)sg.idx >= f->n) { *why = sg.name + "[" + std::to_string(sg.idx) + "]: only " + std::to_string(f->n) + " elements"; return false; }
            L->addr += sg.idx * ElemSize(*f);
            L->n = 1;
        } else if (f->n > 1 && (f->t == tPtr || f->t == tStruct) && i + 1 < segs.size()) {
            *why = sg.name + " is an array of " + std::to_string(f->n) + ": give an index, " + sg.name + "[0]";
            return false;
        }
        so += "." + f->name + (sg.idx >= 0 ? "[" + std::to_string(sg.idx) + "]" : "");
    }
    return true;
}

const Global* FindGlobal(const std::string& n) {
    for (auto& g : g_t.g) if (!_stricmp(g.name.c_str(), n.c_str())) return &g;
    return nullptr;
}

// base + segments; works on any thread (reads guarded)
bool Resolve(const std::string& path, Loc* L, std::string* why) {
    if (!TypesReady(why)) return false;
    std::string rest;
    uint8_t* obj = nullptr;
    int cls = -1;
    auto dyn = [&](uint8_t* o, int fallback) {
        int c = ClassOfObject(o);
        if (c < 0) return fallback;
        if (fallback >= 0 && !IsA(c, fallback)) return fallback;
        return c;
    };
    size_t cut;
    if (path.rfind("unit:", 0) == 0) {
        cut = path.find_first_of(".-[", 5);
        std::string ref = path.substr(5, cut == std::string::npos ? std::string::npos : cut - 5);
        uint32_t serial;
        if (!UnitByRef(ref, &obj, &cls, &serial, why)) return false;
        L->base = "unit:" + RefOf(serial);
        rest = cut == std::string::npos ? "" : path.substr(cut);
    } else if (path[0] == '@') {
        std::string s = path.substr(1);
        cut = s.find_first_of(".-[:");
        std::string head = s.substr(0, cut);
        std::string after = cut == std::string::npos ? "" : s.substr(cut);
        if (head.rfind("g_", 0) == 0) {
            const Global* g = FindGlobal(head);
            if (!g) { *why = "no global " + head + " (the 55 singletons: work\\structure\\singletons.csv)"; return false; }
            uint32_t p = 0;
            if (!RdT((void*)(uintptr_t)g->addr, &p) || !p) { *why = head + " is null now"; return false; }
            obj = (uint8_t*)(uintptr_t)p;
            cls = dyn(obj, g->cls);
            L->base = "@" + g->name;
        } else if (!head.empty() && isdigit((unsigned char)head[0])) {
            obj = (uint8_t*)(uintptr_t)strtoul(head.c_str(), nullptr, 0);
            L->base = "@" + Hex((uint32_t)(uintptr_t)obj);
            if (!after.empty() && after[0] == ':') {
                size_t e = after.find_first_of(".-[", 1);
                std::string cn = after.substr(1, e == std::string::npos ? std::string::npos : e - 1);
                int c = ClassByName(cn);
                if (c < 0) { *why = "no class " + cn + " in LPC.types"; return false; }
                cls = dyn(obj, c);
                L->base += ":" + g_t.c[c].name;
                after = e == std::string::npos ? "" : after.substr(e);
            } else cls = dyn(obj, -1);
            if (cls < 0) { *why = "no MT vtable at " + Hex((uint32_t)(uintptr_t)obj) + ": name the class, @0xADDR:<Class>.<field>"; return false; }
        } else if (head == "player" || head == "ctrlcam" || head == "ucam") {
            return Resolve(head + after, L, why);
        } else { *why = "base @" + head + ": @g_<global>, @0xADDR[:Class], unit:<ref>, player, ctrlcam, ucam"; return false; }
        rest = after;
    } else {
        cut = path.find_first_of(".-[");
        std::string head = path.substr(0, cut);
        if (head == "player") obj = (uint8_t*)PlayerUnit();
        else if (head == "ctrlcam") obj = (uint8_t*)CtrlCamera();
        else if (head == "ucam") { uint8_t* c = (uint8_t*)CtrlCamera(); uint32_t p = 0; if (c && RdT(c + 0x50, &p)) obj = (uint8_t*)(uintptr_t)p; }
        else { *why = "unknown base " + head; return false; }
        if (!obj) { *why = head + " not available now (only in gameplay)"; return false; }
        cls = dyn(obj, -1);
        if (cls < 0) { *why = head + ": no known class for its vtable"; return false; }
        L->base = head;
        rest = cut == std::string::npos ? "" : path.substr(cut);
    }
    if (!obj) { *why = "null object"; return false; }
    std::vector<Seg> segs;
    if (!SplitSegs(rest, &segs, why)) return false;
    return Walk(obj, cls, segs, 0, L, why);
}

Json ValueAt(const uint8_t* p, TK t, uint32_t bytes, int structCls, bool* ok);

Json Elem(const uint8_t* p, TK t, uint32_t bytes, int structCls, bool* ok) {
    uint8_t b[64] = {};
    uint32_t sz = 0;
    switch (t) {
    case tStruct: {
        Json j = Json::Object();
        j["struct"] = structCls >= 0 ? g_t.c[structCls].name : "?";
        j["at"] = Hex((uint32_t)(uintptr_t)p);
        j["note"] = "embedded object: add .<field> (door fields-of <class>)";
        return j;
    }
    case tCstr: {
        uint32_t s = 0;
        if (!RdT(p, &s)) { *ok = false; return Json(); }
        if (!s) return Json();
        std::string out;
        for (int i = 0; i < 160; i++) { char c; if (!RdT((const char*)(uintptr_t)s + i, &c) || !c) break; out += c; }
        return Json(out);
    }
    case tBytes: {
        std::string h;
        uint32_t n = (std::min<uint32_t>)(bytes, 64);
        for (uint32_t i = 0; i < n; i++) { uint8_t c; if (!RdT(p + i, &c)) { *ok = false; break; } char x[4]; _snprintf_s(x, _TRUNCATE, "%02X", c); h += x; }
        if (bytes > 64) h += "...";
        return Json(h);
    }
    default: break;
    }
    FieldInfo tmp; tmp.t = t; tmp.bytes = bytes;
    sz = ElemSize(tmp);
    if (sz > sizeof(b) || !Rd(p, b, sz)) { *ok = false; return Json(); }
    switch (t) {
    case tBool: return Json(b[0] != 0);
    case tU8: return Json((unsigned)b[0]);
    case tS8: return Json((int)(int8_t)b[0]);
    case tU16: return Json((unsigned)*(uint16_t*)b);
    case tS16: return Json((int)*(int16_t*)b);
    case tU32: return Json((unsigned long)*(uint32_t*)b);
    case tS32: return Json((long)*(int32_t*)b);
    case tU64: return Json((unsigned long long)*(uint64_t*)b);
    case tS64: return Json((long long)*(int64_t*)b);
    case tF32: return Json((double)*(float*)b);
    case tColor: return Json(Hex(*(uint32_t*)b));
    case tPtr: {
        uint32_t v = *(uint32_t*)b;
        if (!v) return Json();
        int c = Plausible(v) ? ClassOfObject((uint8_t*)(uintptr_t)v) : -1;
        return Json(Hex(v) + (c >= 0 ? " " + g_t.c[c].name : ""));
    }
    case tXorLife: {
        float f;
        if (!LifeOf((uint8_t*)p - 0x18D8, &f)) { *ok = false; return Json(); }
        return Json((double)f);
    }
    default: {  // float vectors / matrices
        Json a = Json::Array();
        uint32_t nf = sz / 4;
        if (t == tVec3) nf = 3;  // MtVector3 is 16 bytes, w unused
        if (t == tSize || t == tPoint) { for (int i = 0; i < 2; i++) a.push(Json((long)((int32_t*)b)[i])); return a; }
        for (uint32_t i = 0; i < nf; i++) a.push(Json((double)((float*)b)[i]));
        return a;
    }
    }
}

Json ValueOf(const Loc& L, bool* ok) {
    *ok = true;
    if (!L.f) {  // the path named an object, not a field
        Json j = Json::Object();
        j["object"] = L.objCls >= 0 ? g_t.c[L.objCls].name : "?";
        j["at"] = Hex((uint32_t)(uintptr_t)L.obj);
        return j;
    }
    uint32_t es = L.comp >= 0 ? 4 : ElemSize(*L.f);
    if (L.n <= 1) return Elem(L.addr, L.t, L.f->bytes, L.structCls, ok);
    Json a = Json::Array();
    uint32_t n = (std::min<uint32_t>)(L.n, 32);
    for (uint32_t i = 0; i < n; i++) a.push(Elem(L.addr + i * es, L.t, L.f->bytes, L.structCls, ok));
    return a;
}

Json AnswerOf(const std::string& name, const Loc& L) {
    bool ok;
    Json v = ValueOf(L, &ok);
    Json j = Json::Object();
    if (!ok) { j["ok"] = false; j["error"] = name + ": not readable at " + Hex((uint32_t)(uintptr_t)L.addr); return j; }
    j["ok"] = true;
    j["name"] = name;
    j["value"] = v;
    if (L.f) {
        j["type"] = std::string(L.comp >= 0 ? "f32" : kTkName[L.t]) + (L.n > 1 ? "[" + std::to_string(L.n) + "]" : "");
        j["field"] = (L.owner >= 0 ? g_t.c[L.owner].name + "::" : "") + L.f->name;
        j["offset"] = HexS((uint32_t)(L.addr - L.obj));
        if (L.n > 32) j["note"] = "first 32 of " + std::to_string(L.n);
        if (L.t == tXorLife) j["note"] = "stored XORed (key at g_sNetRuleMediator +0x1F58); value decoded";
    }
    j["object"] = L.objCls >= 0 ? g_t.c[L.objCls].name : "?";
    j["addr"] = Hex((uint32_t)(uintptr_t)L.addr);
    return j;
}

// text -> bytes for a write
bool ParseFor(const Loc& L, const std::string& text, std::vector<uint8_t>* out, std::string* why) {
    TK t = L.comp >= 0 ? tF32 : L.t;
    auto num = [&](const std::string& s, double* v) {
        std::string l = Lower(s);
        if (l == "true" || l == "on") { *v = 1; return true; }
        if (l == "false" || l == "off") { *v = 0; return true; }
        if (l == "nan") { *v = NAN; return true; }
        char* e = nullptr;
        *v = (l.size() > 2 && l[0] == '0' && l[1] == 'x') ? (double)strtoull(l.c_str(), &e, 16) : strtod(l.c_str(), &e);
        return e && *e == 0 && !l.empty();
    };
    if (L.n > 1) { *why = "an array: write one element, name[i]"; return false; }
    if (t == tStruct || t == tCstr || t == tBytes || t == tMatrix || t == tAabb) { *why = std::string("can't write a ") + kTkName[t] + " (write its fields)"; return false; }
    if (IsVec(t)) {
        std::string s = text;
        for (auto& c : s) if (c == ',' || c == ';') c = ' ';
        std::vector<std::string> p = Split(s);
        FieldInfo tmp; tmp.t = t;
        uint32_t nf = t == tVec3 ? 3 : ElemSize(tmp) / 4;
        if (p.size() != nf) { *why = std::string(kTkName[t]) + " needs " + std::to_string(nf) + " numbers: a,b,c"; return false; }
        out->resize(nf * 4);
        for (uint32_t i = 0; i < nf; i++) {
            double v;
            if (!num(p[i], &v)) { *why = "not a number: " + p[i]; return false; }
            if (t == tSize || t == tPoint) { int32_t x = (int32_t)v; memcpy(&(*out)[i * 4], &x, 4); }
            else { float x = (float)v; memcpy(&(*out)[i * 4], &x, 4); }
        }
        return true;
    }
    double v;
    if (!num(text, &v)) { *why = "not a number: " + text; return false; }
    union { uint8_t b[8]; uint64_t u64; int64_t s64; float f; uint32_t u32; } u = {};
    size_t n = 4;
    switch (t) {
    case tBool: u.b[0] = v != 0; n = 1; break;
    case tU8: case tS8: u.b[0] = (uint8_t)(int)v; n = 1; break;
    case tU16: case tS16: { uint16_t x = (uint16_t)(int)v; memcpy(u.b, &x, 2); n = 2; break; }
    case tU32: case tPtr: case tColor: u.u32 = (uint32_t)(int64_t)v; break;
    case tS32: { int32_t x = (int32_t)v; memcpy(u.b, &x, 4); break; }
    case tU64: case tS64: u.s64 = (int64_t)v; n = 8; break;
    case tF32: u.f = (float)v; break;
    case tXorLife: {
        uint32_t key;
        if (!LifeKey(&key)) { *why = "no life key now (g_sNetRuleMediator)"; return false; }
        u.f = (float)v;
        u.u32 ^= key;
        break;
    }
    default: *why = "can't write this type"; return false;
    }
    out->assign(u.b, u.b + n);
    return true;
}

// ---------------------------------------------------------------- per-frame polls (game thread)
std::string g_area, g_scene;
int g_warpState = -1;
bool g_paused;
double g_lastChangePoll, g_lastLp1Status;
std::map<int, std::string> g_changeSeen;  // id -> status already reported
unsigned g_lp1Words[24];
bool g_lp1Have;
std::string g_lp1Sub;
std::vector<std::string> g_lp1Log;

void PollState() {
    const char* a = CurrentArea();
    const char* sc = CurrentScene();
    std::string area = a ? a : "", scene = sc ? sc : "";
    if (area != g_area) {
        if (!g_area.empty()) { Json j = Json::Object(); j["area"] = g_area; Ev("area_unloaded", j); }
        if (!area.empty()) { Json j = Json::Object(); j["area"] = area; j["scene"] = scene; Ev("area_loaded", j); }
        g_area = area;
    }
    if (scene != g_scene) {
        Json j = Json::Object(); j["scene"] = scene; j["from"] = g_scene;
        if (!g_scene.empty()) Ev("scene", j);
        g_scene = scene;
    }
    std::string wt;
    int ws = (int)WarpStatus(&wt);
    if (ws != g_warpState) {
        if (g_warpState >= 0 && (ws == (int)WarpState::Done || ws == (int)WarpState::Failed)) {
            Json j = Json::Object(); j["text"] = wt; j["area"] = area;
            Ev(ws == (int)WarpState::Done ? "warp_done" : "warp_failed", j);
        }
        g_warpState = ws;
    }
    double p = 0;
    if (LpcClockField("paused", &p) && (p != 0) != g_paused) {
        g_paused = p != 0;
        Ev(g_paused ? "time_paused" : "time_resumed");
    }
    double now = Now();
    if (now - g_lastChangePoll >= 0.1) {
        g_lastChangePoll = now;
        Json t = LogTail(40, "");
        if (const Json* ch = t.get("changes"))
            for (auto& c : ch->a) {
                int id = (int)c.num("id");
                std::string st = c.str("status");
                auto it = g_changeSeen.find(id);
                if (it != g_changeSeen.end() && it->second == st) continue;
                g_changeSeen[id] = st;
                Json j = Json::Object();
                j["id"] = id; j["status"] = st; j["agent"] = c.str("agent"); j["ckind"] = c.str("kind");
                j["target"] = c.str("target"); j["new"] = c.str("new");
                if (c.get("note")) j["note"] = c.str("note");
                Ev("change", j);
            }
        while (g_changeSeen.size() > 400) g_changeSeen.erase(g_changeSeen.begin());
    }
    // LP1 mission (flags every frame; subtitle / mission log 4 times a second)
    std::string st = Lp1MissionStage();
    if (st.empty()) { g_lp1Have = false; return; }
    unsigned w[24];
    for (int k = 0; k < 24; k++) w[k] = Lp1MissionWord(k);
    if (g_lp1Have) {
        std::vector<Json> ch;
        for (int k = 0; k < 24; k++) {
            unsigned d = w[k] ^ g_lp1Words[k];
            for (int no = 0; d && no < 32; no++) {
                unsigned bit = 0x80000000u >> no;
                if (!(d & bit)) continue;
                Json j = Json::Object();
                j["fkind"] = k; j["no"] = no; j["value"] = (w[k] & bit) ? 1 : 0; j["stage"] = st;
                ch.push_back(j);
                if (k == 15 && no == 31 && (w[k] & bit)) { Json c = Json::Object(); c["stage"] = st; Ev("lp1_clear", c); }
            }
        }
        if (ch.size() > 16) { Json j = Json::Object(); j["count"] = (unsigned)ch.size(); j["stage"] = st; Ev("lp1_flags_changed", j); }
        else for (auto& j : ch) Ev("lp1_flag", j);
    }
    memcpy(g_lp1Words, w, sizeof(w));
    g_lp1Have = true;
    if (now - g_lastLp1Status >= 0.25) {
        g_lastLp1Status = now;
        Json s = Lp1MissionJson("status");
        std::string sub = s.str("subtitle");
        if (sub != g_lp1Sub) {
            if (!sub.empty()) { Json j = Json::Object(); j["text"] = sub; j["key"] = s.str("subtitle_key"); Ev("lp1_radio", j); }
            g_lp1Sub = sub;
        }
        // Doors 2026-11-25 (parity s223-FL18): numbered lines, none lost in a burst (was: the last 30 per poll)
        static unsigned s_seen = ~0u;
        std::vector<std::string> lg;
        unsigned n = Lp1MissionEventsSince(s_seen == ~0u ? ~0u : s_seen, s_seen == ~0u ? nullptr : &lg);
        s_seen = n;
        for (auto& t : lg) { Json j = Json::Object(); j["text"] = t; Ev("lp1_log", j); }
    }
}

// ---------------------------------------------------------------- command options
struct Opts {
    std::vector<std::string> pos;
    std::map<std::string, std::string> kv;
    std::string get(const std::string& k, const std::string& d = "") const { auto it = kv.find(k); return it == kv.end() ? d : it->second; }
    bool has(const std::string& k) const { return kv.count(k) != 0; }
};
Opts ParseOpts(const std::vector<std::string>& args, const Json& req, size_t from) {
    static const char* flags[] = {"all", "dead", "raw"};
    Opts o;
    for (size_t i = from; i < args.size(); i++) {
        const std::string& a = args[i];
        if (a.rfind("--", 0) == 0 && a.size() > 2) {
            std::string k = a.substr(2), v;
            size_t eq = k.find('=');
            if (eq != std::string::npos) { v = k.substr(eq + 1); k = k.substr(0, eq); }
            else {
                bool isFlag = false;
                for (auto f : flags) if (k == f) isFlag = true;
                if (!isFlag && i + 1 < args.size()) v = args[++i];
                else v = "1";
            }
            o.kv[k] = v;
        } else o.pos.push_back(a);
    }
    for (const char* k : {"kind", "near", "class", "fields", "limit", "line", "since", "match", "all", "dead"})
        if (const Json* v = req.get(k)) o.kv[k] = v->type == Json::Str ? v->s : v->dump();
    return o;
}

Json ErrJ(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }

// ---------------------------------------------------------------- units
Json UnitsCommand(const Opts& o) {
    std::string why;
    if (!TypesReady(&why)) return ErrJ(why);
    std::string kinds = o.get("kind", "HVAOW");
    bool allKinds = Lower(kinds) == "all";
    for (auto& c : kinds) c = (char)toupper((unsigned char)c);
    double nearM = atof(o.get("near", "0").c_str());
    std::string clsPat = o.get("class");
    bool clsGlob = clsPat.find_first_of("*?") != std::string::npos;
    int clsBase = (!clsPat.empty() && !clsGlob) ? ClassByName(clsPat) : -1;
    if (!clsPat.empty() && !clsGlob && clsBase < 0) return ErrJ("no class " + clsPat + " (use a pattern like uEm* or an LPC.types class)");
    int limit = atoi(o.get("limit", "50").c_str());
    int lineOnly = o.has("line") ? atoi(o.get("line").c_str()) : -1;
    bool withDead = o.has("dead");
    std::vector<std::vector<Seg>> fieldSegs;
    std::vector<std::string> fieldNames;
    {
        std::string fl = o.get("fields");
        size_t p = 0;
        while (!fl.empty() && p <= fl.size()) {
            size_t c = fl.find(',', p);
            std::string f = fl.substr(p, c == std::string::npos ? std::string::npos : c - p);
            if (!f.empty()) {
                std::vector<Seg> s;
                if (!SplitSegs(f, &s, &why)) return ErrJ(why);
                fieldSegs.push_back(s);
                fieldNames.push_back(f);
            }
            if (c == std::string::npos) break;
            p = c + 1;
        }
    }
    float me[3] = {};
    uint8_t* pu = (uint8_t*)PlayerUnit();
    bool haveMe = pu && Rd(pu + 0x30, me, 12);
    if (nearM > 0 && !haveMe) return ErrJ("--near needs your character (gameplay)");
    std::vector<UEnt> list;
    {
        std::lock_guard<std::mutex> l(g_um);
        for (auto& p : g_units) {
            const UEnt& e = p.second;
            if (e.seen != g_scan) continue;
            if (!allKinds && kinds.find(e.kind) == std::string::npos) continue;
            if (lineOnly >= 0 && e.line != lineOnly) continue;
            if (e.dead && !withDead) continue;
            if (clsBase >= 0 && !IsA(e.cls, clsBase)) continue;
            if (clsGlob && !Glob(clsPat.c_str(), g_t.c[e.cls].name.c_str())) continue;
            list.push_back(e);
        }
    }
    struct Row { UEnt e; float pos[3]; double dist; };
    std::vector<Row> rows;
    for (auto& e : list) {
        Row r{e, {}, 0};
        if (!Rd(e.addr + 0x30, r.pos, 12)) continue;
        r.dist = haveMe ? std::sqrt((r.pos[0] - me[0]) * (r.pos[0] - me[0]) + (r.pos[1] - me[1]) * (r.pos[1] - me[1]) +
                                    (r.pos[2] - me[2]) * (r.pos[2] - me[2])) / 100.0 : 0;
        if (nearM > 0 && r.dist > nearM) continue;
        rows.push_back(r);
    }
    if (haveMe) std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.dist < b.dist; });
    else std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.e.serial < b.e.serial; });
    Json j = Json::Object(), arr = Json::Array();
    j["ok"] = true;
    j["count"] = (unsigned)rows.size();
    int shown = 0;
    for (auto& r : rows) {
        if (limit > 0 && shown >= limit) break;
        shown++;
        Json u = Json::Object();
        u["ref"] = RefOf(r.e.serial);
        u["class"] = g_t.c[r.e.cls].name;
        u["k"] = std::string(1, r.e.kind);
        u["line"] = r.e.line;
        u["pos"] = Vec3J(r.pos);
        if (haveMe) u["dist"] = R1(r.dist);
        if (r.e.addr == pu) u["you"] = true;
        if (r.e.isChar) {
            float lf;
            if (LifeOf(r.e.addr, &lf)) u["life"] = R1(lf);
            float mx;
            if (RdT(r.e.addr + 0x18D4, &mx)) u["lifeMax"] = R1(mx);
        }
        if (o.has("raw")) u["addr"] = Hex((uint32_t)(uintptr_t)r.e.addr);
        if (!fieldSegs.empty()) {
            Json fj = Json::Object();
            for (size_t i = 0; i < fieldSegs.size(); i++) {
                Loc L;
                std::string w;
                bool ok = true;
                if (Walk(r.e.addr, r.e.cls, fieldSegs[i], 0, &L, &w)) fj[fieldNames[i]] = ValueOf(L, &ok);
                else fj[fieldNames[i]] = Json();
            }
            u["fields"] = fj;
        }
        arr.push(u);
    }
    j["shown"] = shown;
    j["units"] = arr;
    if (shown < (int)rows.size()) j["note"] = "more: --limit N (0 = all)";
    return j;
}

// ---------------------------------------------------------------- fields-of
Json FieldsOf(const Opts& o) {
    std::string why;
    if (!TypesReady(&why)) return ErrJ(why);
    if (o.pos.empty()) return ErrJ("fields-of <class> [filter] [--all]");
    std::string cn = o.pos[0];
    int cls = -1;
    if (cn == "player" || cn.rfind("unit:", 0) == 0 || cn[0] == '@') {  // the class of a live object
        Loc L;
        if (!Resolve(cn, &L, &why)) return ErrJ(why);
        cls = L.f && L.structCls >= 0 ? L.structCls : L.objCls;
    } else cls = ClassByName(cn);
    if (cls < 0) {
        std::string s;
        int n = 0;
        for (auto& c : g_t.c) if (Lower(c.name).find(Lower(cn)) != std::string::npos && n++ < 10) s += (s.empty() ? "" : ", ") + c.name;
        return ErrJ("no class " + cn + (s.empty() ? "" : " (similar: " + s + ")"));
    }
    std::string filt = o.pos.size() > 1 ? Lower(o.pos[1]) : "";
    bool all = o.has("all");
    Json j = Json::Object(), chain = Json::Array(), fl = Json::Array();
    j["ok"] = true;
    j["class"] = g_t.c[cls].name;
    j["size"] = HexS(g_t.c[cls].size);
    int total = 0, shown = 0;
    for (int c = cls, k = 0; c >= 0 && k < 64; c = g_t.c[c].parent, k++) {
        chain.push(Json(g_t.c[c].name));
        for (auto& f : g_t.c[c].f) {
            if (!filt.empty() && Lower(f.name).find(filt) == std::string::npos) continue;
            total++;
            if (!all && filt.empty() && shown >= 150) continue;
            shown++;
            char b[200];
            std::string t = f.t == tStruct ? "S:" + (f.cls >= 0 ? g_t.c[f.cls].name : std::string("?"))
                          : f.t == tBytes ? "bytes:" + std::to_string(f.bytes) : kTkName[f.t];
            _snprintf_s(b, _TRUNCATE, "0x%04X %s %s%s%s", f.off, f.name.c_str(), t.c_str(),
                        f.n > 1 ? ("[" + std::to_string(f.n) + "]").c_str() : "", c == cls ? "" : (" (" + g_t.c[c].name + ")").c_str());
            fl.push(Json(b));
        }
    }
    j["chain"] = chain;
    j["count"] = total;
    j["fields"] = fl;
    if (shown < total) j["note"] = "first 150: add a filter or --all";
    return j;
}

// ---------------------------------------------------------------- events
Json EventsCommand(const Opts& o) {
    std::string sub = o.pos.empty() ? "" : Lower(o.pos[0]);
    std::lock_guard<std::mutex> l(g_em);
    Json j = Json::Object();
    j["ok"] = true;
    j["next"] = g_evSeq;
    j["first"] = g_ev.empty() ? g_evSeq : (unsigned long long)g_ev.front().num("seq");
    if (sub == "seq") return j;
    unsigned long long since = 0;
    bool haveSince = false;
    if (sub == "since" && o.pos.size() > 1) { since = _strtoui64(o.pos[1].c_str(), nullptr, 10); haveSince = true; }
    if (o.has("since")) { since = _strtoui64(o.get("since").c_str(), nullptr, 10); haveSince = true; }
    int limit = atoi(o.get("limit", haveSince ? "200" : "20").c_str());
    std::vector<std::string> kinds;
    {
        std::string k = o.get("kind");
        size_t p = 0;
        while (!k.empty()) {
            size_t c = k.find(',', p);
            kinds.push_back(k.substr(p, c == std::string::npos ? std::string::npos : c - p));
            if (c == std::string::npos) break;
            p = c + 1;
        }
    }
    std::string mk, mv;
    if (o.has("match")) { std::string m = o.get("match"); size_t eq = m.find('='); if (eq != std::string::npos) { mk = m.substr(0, eq); mv = m.substr(eq + 1); } }
    std::vector<const Json*> pick;
    for (auto it = g_ev.rbegin(); it != g_ev.rend(); ++it) {
        const Json& e = *it;
        if (haveSince && (unsigned long long)e.num("seq") < since) break;
        if (!kinds.empty()) {
            bool hit = false;
            for (auto& k : kinds) if (Glob(k.c_str(), e.str("kind").c_str())) hit = true;
            if (!hit) continue;
        }
        if (!mk.empty() && !Glob(mv.c_str(), e.str(mk).c_str())) continue;
        pick.push_back(&e);
        if (!haveSince && limit > 0 && (int)pick.size() >= limit) break;
    }
    Json a = Json::Array();
    int n = 0;
    for (auto it = pick.rbegin(); it != pick.rend(); ++it) {
        if (haveSince && limit > 0 && n >= limit) { j["more"] = true; j["next"] = (unsigned long long)(*it)->num("seq"); break; }
        a.push(**it);
        n++;
    }
    j["events"] = a;
    if (haveSince && since < (unsigned long long)j.num("first")) j["lost"] = "events before seq " + j.str("first") + " fell out of the ring";
    return j;
}

Json StatusJ() {
    std::string why;
    bool ok = TypesReady(&why);
    Json j = Json::Object();
    j["ok"] = true;
    j["types"] = ok ? "loaded" : why;
    j["types_file"] = g_t.file;
    j["classes"] = (unsigned)g_t.c.size();
    j["fields"] = (unsigned)g_t.fields;
    j["globals"] = (unsigned)g_t.g.size();
    {
        std::lock_guard<std::mutex> l(g_um);
        j["units_tracked"] = (unsigned)g_units.size();
        j["serial"] = (unsigned long)g_serial;
        j["scans"] = g_scan;
        j["scan_ms"] = std::floor(g_scanMs * 1000 + 0.5) / 1000;
        j["scan_ms_max"] = std::floor(g_scanMaxMs * 1000 + 0.5) / 1000;
    }
    std::lock_guard<std::mutex> l(g_em);
    j["events_next"] = g_evSeq;
    j["events_kept"] = (unsigned)g_ev.size();
    return j;
}

}  // namespace

// ================================================================ door-facing API (door.cpp / fields.cpp, marked lines)
// Tracer 2026-11-29: a unit ref / address -> the live unit and its class (door `who u123`, `quarantine sweep plant`)
bool ProbeUnitRef(const std::string& ref, uint8_t** addr, std::string* cls, std::string* why) {
    int c = -1;
    uint32_t serial = 0;
    if (!TypesReady(why) || !UnitByRef(ref, addr, &c, &serial, why)) return false;
    if (cls) *cls = c >= 0 ? g_t.c[c].name : "?";
    return true;
}
std::string ProbeClassName(const void* obj) {   // Tracer 2026-11-29: class of an object by its vtable ("" = unknown)
    std::string why;
    if (!obj || !TypesReady(&why)) return "";
    int c = ClassOfObject((const uint8_t*)obj);
    return c >= 0 ? g_t.c[c].name : "";
}
bool ProbeIsPath(const std::string& name) {
    if (name.empty()) return false;
    if (name.rfind("unit:", 0) == 0) return true;
    if (name[0] == '@') {
        std::string s = name.substr(1);
        if (s.rfind("g_", 0) == 0) return true;
        size_t cut = s.find_first_of(".:+[");
        std::string head = s.substr(0, cut);
        if (cut == std::string::npos) return false;
        if (s[cut] == '+') return false;  // @base+0xOFF:type (raw)
        if (s[cut] == '.' || s[cut] == '[') return isdigit((unsigned char)head[0]) || head == "player" || head == "ctrlcam" || head == "ucam";
        // @0xADDR:type (raw) or @0xADDR:Class.field
        std::string t = Lower(s.substr(cut + 1));
        static const char* raw[] = {"f32", "float", "i32", "int", "u32", "hex", "u8", "byte", "bool", "b8", "vec3"};
        for (auto r : raw) if (t == r) return false;
        return true;
    }
    if (name.rfind("player.", 0) == 0 || name.rfind("ctrlcam.", 0) == 0 || name.rfind("ucam.", 0) == 0 ||
        name.rfind("player->", 0) == 0 || name.rfind("player[", 0) == 0)
        return FieldArea(name).empty();  // the door's own named fields (player.pos ...) keep their meaning
    return false;
}

bool ProbePathValue(const std::string& name, Json& out, std::string* why) {
    Loc L;
    if (!Resolve(name, &L, why)) return false;
    bool ok;
    out = ValueOf(L, &ok);
    if (!ok) *why = "not readable at " + Hex((uint32_t)(uintptr_t)L.addr);
    return ok;
}

Json ProbeReadAnswer(const std::string& name) {
    Loc L;
    std::string why;
    if (!Resolve(name, &L, &why)) return ErrJ(why);
    return AnswerOf(name, L);
}

bool ProbeWriteJob(const std::string& name, const std::string& value, bool unsafe, Job& job, std::string* why) {
    if (!unsafe) { *why = "writes by field path need --unsafe (no range is known; the type comes from LPC.types)"; return false; }
    Loc L;
    if (!Resolve(name, &L, why)) return false;
    if (!L.f) { *why = name + " is an object, not a field"; return false; }
    std::vector<uint8_t> bytes;
    if (!ParseFor(L, value, &bytes, why)) return false;
    uint8_t* at = L.addr;
    std::string typeName = L.comp >= 0 ? "f32" : kTkName[L.t];
    job.kind = "write";
    job.target = name;
    job.area = "memory";
    job.apply = [name, bytes, at, typeName](Applied& a, std::string* why) -> Step {
        Loc L2;
        if (!Resolve(name, &L2, why)) return Step::Failed;
        if (L2.addr != at) { *why = name + " now resolves to " + Hex((uint32_t)(uintptr_t)L2.addr) + " (was " + Hex((uint32_t)(uintptr_t)at) + "): not written"; return Step::Failed; }
        bool ok;
        Json oldJ = ValueOf(L2, &ok);
        std::vector<uint8_t> old(bytes.size());
        if (!Rd(at, old.data(), old.size())) { *why = "not readable"; return Step::Failed; }
        if (!Wr(at, bytes.data(), bytes.size())) { *why = "not writable"; return Step::Failed; }
        a.oldv = oldJ.dump();
        a.newv = ValueOf(L2, &ok).dump();
        a.extra["addr"] = Hex((uint32_t)(uintptr_t)at);
        a.extra["type"] = typeName;
        a.undo = [name, at, old](std::string* why) -> bool {
            Loc L3;
            if (!Resolve(name, &L3, why)) return false;
            if (L3.addr != at) { *why = "the object changed since (" + name + " resolves elsewhere): not restored"; return false; }
            if (!Wr(at, old.data(), old.size())) { *why = "not writable"; return false; }
            return true;
        };
        return Step::Done;
    };
    return true;
}

bool ProbeWants(const std::string& cmd, const std::vector<std::string>& args, const Json& req) {
    if (cmd == "events" || cmd == "fields-of" || cmd == "probe") return true;
    if (cmd != "units") return false;
    if (!args.empty()) return true;  // `units` alone = Lens's per-line class counts
    for (const char* k : {"kind", "near", "class", "fields", "limit", "line", "dead", "all"}) if (req.get(k)) return true;
    return false;
}

Json ProbeCommand(const std::string& cmd, const std::vector<std::string>& args, const Json& req, const std::string&) {
    if (cmd == "units") {
        Opts o = ParseOpts(args, req, (!args.empty() && Lower(args[0]) == "list") ? 1 : 0);
        return UnitsCommand(o);
    }
    if (cmd == "fields-of") return FieldsOf(ParseOpts(args, req, 0));
    if (cmd == "events") return EventsCommand(ParseOpts(args, req, 0));
    std::string sub = args.empty() ? "status" : Lower(args[0]);
    if (sub == "status") return StatusJ();
    return ErrJ("probe status (LPC.types is read once at start: a regenerated file needs a restart)");
}

void ProbeSafePoint() {
    static bool first = true;
    if (first) { first = false; g_t0 = Now(); LpcClockField("gameSeconds", &g_gt0); std::string w; TypesReady(&w); Ev("door_open"); }
    double now = Now();
    if (now - g_lastScanT >= 1.0 / 60.0) {  // at most 60 scans a second
        g_lastScanT = now;
        try { Scan(); } catch (...) {}  // /EHa: a fault in the scan never reaches the game
    }
    try { PollState(); } catch (...) {}
}

void ProbeNoteLog(const char* line) {
    Json j = Json::Object();
    std::string s = line;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.size() > 300) s = s.substr(0, 300) + "...";
    j["line"] = s;
    Ev("log_error", j);
}
// Sound 2026-11-24: other modules' door events (lp1\lp1_cuelog.cpp: cue_se / cue_stream ...; lp1_voice.cpp: lp1_audio)
void ProbeEvent(const char* kind, const Json& data) { Ev(kind, data); }
// Report 2026-11-29: the bug report's events.jsonl (src\dev\bugreport.cpp): the last `seconds` of the ring, one JSON line
// each, oldest first, at most maxN (the newest kept); *n = how many
std::string ProbeEventsRecent(double seconds, int maxN, int* n) {
    std::lock_guard<std::mutex> l(g_em);
    double from = (Now() - g_t0) - seconds;
    std::vector<const Json*> pick;
    for (auto it = g_ev.rbegin(); it != g_ev.rend() && (int)pick.size() < maxN; ++it) {
        if (it->num("t") < from) break;
        pick.push_back(&*it);
    }
    std::string out;
    for (auto it = pick.rbegin(); it != pick.rend(); ++it) { out += (*it)->dump(); out += "\n"; }
    if (n) *n = (int)pick.size();
    return out;
}

// Rewind 2026-11-30 (src\door\rewind.cpp): what a unit is (vtable -> LPC.types; no game code) and its door ref.
// kind: H V A W S O E C or '-'; isChar: has uCharacterBase's life (+0x18D8) / motion layers.
bool ProbeUnitInfo(const void* u, char* kind, bool* isChar, std::string* cls) {
    std::string why;
    if (!TypesReady(&why)) return false;
    int c = ClassOfObject((const uint8_t*)u);
    if (c < 0) return false;
    char k = KindOf(c);
    if (kind) *kind = k;
    if (isChar) *isChar = k == 'O' || (g_t.idCharBase >= 0 && IsA(c, g_t.idCharBase) && (k == 'H' || k == 'V' || k == 'A'));
    if (cls) *cls = g_t.c[c].name;
    return true;
}
uint32_t ProbeSerialOf(const void* u) {  // 0 = not seen by the unit scan yet
    std::lock_guard<std::mutex> l(g_um);
    auto it = g_units.find((uint8_t*)u);
    return it == g_units.end() ? 0 : it->second.serial;
}
bool ProbeUnitAddr(const std::string& ref, uint8_t** addr, std::string* why) {
    int cls = -1;
    uint32_t serial = 0;
    return UnitByRef(ref, addr, &cls, &serial, why);
}

}  // namespace door

// ================================================================ LP1 mission hook (registered from Lp1MissionInstall)
namespace {
void ProbeLp1Load(const char* stage) {
    door::Json j = door::Json::Object();
    j["stage"] = stage;
    j["mission"] = Lp1MissionNumber();
    door::Ev("lp1_stage_loaded", j);
}
void ProbeLp1Unload(const char* stage) {
    door::Json j = door::Json::Object();
    j["stage"] = stage;
    door::Ev("lp1_stage_unloaded", j);
}
bool ProbeLp1Event(int no, const char* who) {  // only events no other hook ran reach us (we are registered last)
    door::Json j = door::Json::Object();
    char b[16];
    _snprintf_s(b, _TRUNCATE, "0x%04X", no);
    j["event"] = b;
    j["who"] = who ? who : "";
    door::Ev("lp1_event_unhandled", j);
    return false;
}
const Lp1StageHook kProbeHook = {"probe (door events)", nullptr, ProbeLp1Load, nullptr, ProbeLp1Event, ProbeLp1Unload};
}  // namespace

void ProbeLp1Install() { Lp1MissionAddHook(&kProbeHook); }
