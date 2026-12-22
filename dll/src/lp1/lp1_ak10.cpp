// LP1's uAk10 (Green Eye) in s223 on LP2's engine (Ak10, 2026-11-03). API: lp1_ak10.h.
// Notes: notes\lp1-missions.md "The real uAk10 (Ak10, 2026-11-03)", notes\engine\lp1.md "uAk10 (Ak10, 2026-11-03)".
//
// LP2 has no uAk10 code (only cThinkNetPuppetAK10), so this is a port of LP1's uAk10 acts + cThinkEmAk10's script,
// running on an LP2 host Akrid body (uAk20, vtable 0x01434CC8) whose model and motion list the s223 redirect table
// swaps for LP1's uAk10 (lpc\ak10\ak10.mod / .lmt: own 85-bone skeleton, LP1 motion numbers = LP2 bank 0).
//   * act modes: LP1 uAk10 slots 59..63 (0x00773B00 / 0x00781760 / 0x00783B40 / 0x007819E0 / 0x00781AC0) =
//     LP2 slots 92..96. We patch uAk20's vtable entries 92..96 (plain RET, thiscall, no args) and, for our three
//     units only, run the port; any other uAk20 runs LP2's own code. Slots 8 / 13 / 26 / 53 (uAk20's own shooting,
//     target and per-frame code) go to uAkrid's base versions for our units.
//   * brain: LP1 cThinkEmAk10 (0x006E7940; command slot 22 0x006EA630, condition slot 21 0x006EA090) runs a
//     cThinkScript (op step 0x006CFBD0) from table 0x00C7C46C by register 0; s223 starts at 5. ACT n = request
//     (mode = n & 0xFF, act = n >> 8) at unit +0xB96/+0xB97 (0x00702340), ACTW also waits (+0xD90 0x1000000,
//     0x00702380). An act that is busy (LP1 unit +0xBEC bit 0x100) finishes first. The host's LP2 brain is paused
//     (controller +0x38 = null, as lp1_squad.cpp does).
//   * LP1 -> LP2 field map: act step +0x17 -> +0x1B, act +0x16 -> +0x1A, mode +0x15 -> +0x19; motion request
//     FUN_005DC390(0, ..) / FUN_00717750 -> vtable +0x38C (motion, blend, start, speed, attr; RET 0x14); speed
//     +0xC08 -> +0xD4C (mBaseMotSpd); layer 0 state +0x328 -> +0x2A8 (bit 0 finished), frame +0x338 -> +0x2B8;
//     frame time *(0x00D47AE4 + 0x68) -> unit +0x14; joints +0x2D4 / remap +0x2D8 -> +0x254 / +0x258 (0x90 each,
//     world translation at +0x80).
// What s223 uses (decoded scripts: lpc\s223\ak10\ak10_s223.json, `python lp1_ak10.py --list`):
//   variant 0 (group 10, record 3): cmd A (x = 14446, facing +z), act (0x18, 1) = motion 0x31 (the lunge out of the
//     snow, 27.8 m forward), 60 frames, cmd 0xE = mission [5] 0x40000 (13/13), then idle until 13/10 (the event script
//     deletes group 10 before that).
//   variant 1 (group 100, record 2): cmd B, BGM 7, scripts 8 -> 9 -> 10 -> 11 -> 12: rears up (4, 1), walks /
//     backs / turns (mode 2), the head-beam acts (0x13 / 0x14 / 0x17, path tables), (0x15 / 0x16) effects at fixed
//     points, until mission 11/5; then (0x18, 1) and the end.
//   variant 2 (group 110, record 1, only woken on a restart at h31): cmd C, BGM 7, script 12.
// Not ported (logged): LP1's uShell attack volumes / beams (FUN_00915BA0 / 0x00914AD0: LP1-only shell classes), the
// foot snow effects (FootEffectControl 0x00774170), part breaking (DmgPartsBreakControl), SE requests 0x0400xxxx.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_ak10.h"
#include "lp1_break.h"   // Crumble2 2026-11-26: Lp1BreakShape (foot shapes vs the NEVEC structures)
#include "lp1_voice.h"
#include "lp1_s223_extra.h"
#include "../dev/cheats.h"  // Ghost 2026-11-06: notarget
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "lp1_teng.h"       // Tough4: HostRule (EnemyHitReactions)
void Lp1AkridKnockVolume(double seconds);   // lp1_akreact.cpp (Foes)
void Lp1AkSoundGreenEyeHit(void* unit, void* hit);   // lp1_aksound.cpp (Sound14)
#include "lp1_greeneye.h"   // GreenEye2 2026-11-29: Lp1ToughGeState (death only at stage 2)
#include "lp1_ak10fx.h"      // Hive4 2026-12-02: stomp / rear / beam / foot effects (s223-EN04 / EN05)
#include "lp1_squad.h"        // Foes3 2026-12-04: the squad uVs04 takes the foot shapes' hits (VsFootHits)
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

bool Lp1TablesLoaded();   // lp1_redirect.cpp
bool Lp1ToughDrawMask(void* u, unsigned* w0, unsigned* w1);   // lp1_tough.cpp (Tough5): LP1's group draw bits

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetUnit = 0x018D0CD0;
constexpr DWORD kHostVt = 0x01434CC8;          // uAk20 vtable
constexpr DWORD kHostClass = 0x03200000;       // uAk20
constexpr int kLineControl = 22, kLineChar = 23;
constexpr float kPi = 3.14159265f;
// uAkrid's own versions of the slots uAk20 overrides (uAkrid vtable 0x01447858)
constexpr DWORD kBase8 = 0x00B19690, kBase13 = 0x008D6FC0, kBase26 = 0x00BD79B0, kBase53 = 0x00B15D40;
// uAk20's entries we expect (sanity check before patching)
constexpr DWORD kExpect[][2] = {{178, 0x00A83C60}, {4, 0x00A7E800}, {8, 0x00A7E940}, {13, 0x00A7F1F0}, {26, 0x00A836C0}, {53, 0x00A836E0},
                                {92, 0x00A83950}, {93, 0x00BD79B0}, {94, 0x00BD79B0}, {95, 0x00A7F2C0}, {96, 0x00A830E0}};

using Slot_t = void(__fastcall*)(u8* self, void* edx);
using PlayMot_t = void(__fastcall*)(u8* self, void* edx, unsigned motion, float blend, float start, float speed, unsigned attr);
Slot_t g_orig[100];

// ---------------------------------------------------------------- settings
bool g_on = true;
bool g_log = true;
bool g_pause = true;
bool g_trace = false;      // Ak10Trace: position lines
bool g_turnBlend = true;   // Hive4 2026-12-02: Ak10TurnBlend (s223-EN07): LP1's joint-0 re-pose + 20-frame blend after a turn

// ---------------------------------------------------------------- safe access
template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
u8* LineFirst(int line) {
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (su) Rd(su + 0x20 + line * 0x18 + 0xC, &u);
    return u;
}
template <class F> void EachOnLine(int line, F f) {
    u8* u = LineFirst(line);
    for (int n = 0; u && n < 8192; n++) {
        if (!f(u)) return;
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}
bool Alive(u8* u) { DWORD fl = 0; return Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2); }
bool Dormant(u8* u) { DWORD d = 0; return !Rd(u + 0xD80, &d) || ((d >> 21) & 1); }
bool SafePlay(u8* u, unsigned mot, float blend, float start, float speed, unsigned attr) {
    Lp2LockSnap lp2snap103;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((PlayMot_t)(*(void***)u)[0x38C / 4])(u, nullptr, mot, blend, start, speed, attr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap103, "lp1_ak10.cpp:103")) { return false; }
}
float YawOf(u8* u) {   // radians, forward (sin, 0, cos)
    float q[4] = {0, 0, 0, 1};
    for (int i = 0; i < 4; i++) Rd(u + 0x40 + i * 4, &q[i]);
    float fx = 2.f * (q[0] * q[2] + q[3] * q[1]), fz = 1.f - 2.f * (q[0] * q[0] + q[1] * q[1]);
    return atan2f(fx, fz);
}
void SetYaw(u8* u, float a) {
    float q[4] = {0.f, sinf(a * 0.5f), 0.f, cosf(a * 0.5f)};
    for (int i = 0; i < 4; i++) Wr(u + 0x40 + i * 4, q[i]);
}
bool JointPos(u8* u, int id, float out[3]) {   // LP1 0x006A1BD0 (by joint id) -> LP2 +0x258 remap, +0x254 joints
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}
// Hive4 2026-12-02 (s223-EN07): LP1 uAk10::actTurn 0x007824D0 step 4 after the root turned by `turn` (radians): joint 0's
// local transform (joint +0x20 quaternion xyzw, +0x40 translation; LP1 0x005C20C0 reads, 0x005C2200 writes them; LP2's
// twins 0x004E8610 / 0x004E8750 use the same fields) times the opposite yaw, all four rows (row vectors: world =
// local x unit; the unit's new matrix = Ry(turn) x old, so local' = local x Ry(-turn) keeps joint 0's world pose).
bool RePoseJoint0(u8* u, float turn) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap, &idx) || idx == 0xFF) return false;
    u8* j = J + idx * 0x90;
    float q[4], t[3];
    for (int i = 0; i < 4; i++) if (!Rd(j + 0x20 + 4 * i, &q[i])) return false;
    for (int i = 0; i < 3; i++) if (!Rd(j + 0x40 + 4 * i, &t[i])) return false;
    // quaternion -> rows (0x005C20C0)
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    float m[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
                     {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                     {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}};
    // x Ry(-turn): row (a, b, c) -> (a cos + c sin', b, -a sin' + c cos) with sin' = sin(-turn)
    const float c = cosf(-turn), s = sinf(-turn);
    auto rot = [&](float* r) { float a = r[0], cc = r[2]; r[0] = a * c + cc * s; r[2] = -a * s + cc * c; };
    for (auto& r : m) rot(r);
    rot(t);
    // rows -> quaternion (0x005C2200)
    float n[4];
    const float tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0.f) {
        float r = sqrtf(tr + 1.f), k = 0.5f / r;
        n[3] = r * 0.5f; n[0] = (m[1][2] - m[2][1]) * k; n[1] = (m[2][0] - m[0][2]) * k; n[2] = (m[0][1] - m[1][0]) * k;
    } else {
        int i = m[1][1] > m[0][0] ? 1 : 0;
        if (m[2][2] > m[i][i]) i = 2;
        int jj = (i + 1) % 3, kk = (jj + 1) % 3;
        float r = sqrtf(m[i][i] - m[jj][jj] - m[kk][kk] + 1.f), k = 0.5f / r;
        n[i] = r * 0.5f;
        n[3] = (m[jj][kk] - m[kk][jj]) * k;
        n[jj] = (m[i][jj] + m[jj][i]) * k;
        n[kk] = (m[i][kk] + m[kk][i]) * k;
    }
    for (int i = 0; i < 4; i++) if (!Wr(j + 0x20 + 4 * i, n[i])) return false;
    for (int i = 0; i < 3; i++) if (!Wr(j + 0x40 + 4 * i, t[i])) return false;
    return true;
}
double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)

// ---------------------------------------------------------------- data (lpc\s223\ak10\ak10_s223.json)
struct Ins { DWORD addr; int op; DWORD a[3]; int n; int end; int open; };   // open: WEND -> its WHILE / UNTIL
struct Func { DWORD addr; std::vector<Ins> ins; };
struct Data {
    bool ok = false;
    std::string why;
    std::map<DWORD, Func> funcs;
    DWORD table[16] = {};
    int start = 5;
    struct Rec { int id, group, variant; float pos[3]; };
    std::vector<Rec> recs;
    std::vector<std::vector<float>> root, box, path13, path14;
    float cmdA[2] = {14446.f, NAN}, cmdB[2] = {14446.f, -57639.5f}, cmdC[2] = {3060.126f, -55131.465f};
    std::map<std::string, float> c;
    std::map<DWORD, std::vector<unsigned char>> shells;   // LP1 attack data blocks (0x40 bytes) by LP1 address
    std::map<DWORD, float> pts;                           // LP1 floats 0x00B7C4B0..0x00B7C50C (acts 0x15 / 0x16)
    // Crumble2 2026-11-26: footEffects (see FootShapes): LP1's attack entries (+0x1128, 0x00CA1E90) and hit shapes
    std::vector<std::vector<DWORD>> entries;              // 10 words each
    struct Foot { int idx = -1, kind = 0, j0 = 0, j1 = 0; float r = 0.f, p0[3] = {}, p1[3] = {}; };
    std::vector<Foot> foot;
    float P(DWORD a) const { auto it = pts.find(a); return it == pts.end() ? 0.f : it->second; }
    float K(const char* k, float d) const { auto it = c.find(k); return it == c.end() ? d : it->second; }
};
Data g_d;
SRWLOCK g_dataLock = SRWLOCK_INIT;

DWORD HexOf(const std::string& s) { return (DWORD)strtoul(s.c_str(), nullptr, 16); }

bool LoadData(const std::string& stage, Data& d) {
    d = Data();
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\ak10\\ak10_s223.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { d.why = "no lpc\\" + stage + "\\ak10\\ak10_s223.json (work\\lp1-port\\lp1_ak10.py)"; return false; }
    std::string text;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { d.why = "ak10_s223.json: bad JSON"; return false; }
    const Json* sc = j.get("scripts");
    const Json* fs = sc ? sc->get("funcs") : nullptr;
    const Json* tb = sc ? sc->get("table") : nullptr;
    if (!fs || fs->type != Json::Obj || !tb) { d.why = "ak10_s223.json: no scripts"; return false; }
    for (auto& kv : tb->o) {
        if (kv.first == "dmg") continue;
        int i = atoi(kv.first.c_str());
        if (i >= 0 && i < 16) d.table[i] = HexOf(kv.second.s);
    }
    d.start = (int)sc->num("start_s223", 5);
    for (auto& kv : fs->o) {
        Func fn;
        fn.addr = HexOf(kv.first);
        for (auto& x : kv.second.a) {
            Ins in = {};
            in.addr = HexOf(x.str("a"));
            in.op = (int)x.num("op");
            in.end = (int)x.num("end", -1);
            in.open = -1;
            const Json* a = x.get("args");
            if (a) for (auto& v : a->a) if (in.n < 3) in.a[in.n++] = (DWORD)(long long)v.n;
            fn.ins.push_back(in);
        }
        // loop closers -> openers (WHILE 5 / UNTIL 6 / REPEAT 0x10 / TIMELOOP 0x23 ... WEND 7 / ENDREP 0x11 / ENDTL 0x24)
        std::vector<int> st;
        for (int i = 0; i < (int)fn.ins.size(); i++) {
            int op = fn.ins[i].op;
            if (op == 1 || op == 2 || op == 5 || op == 6 || op == 0x10 || op == 0x19 || op == 0x23) st.push_back(i);
            else if (op == 4 || op == 7 || op == 0x11 || op == 0x1A || op == 0x24) {
                if (!st.empty()) { if (op == 7 || op == 0x11 || op == 0x24) fn.ins[i].open = st.back(); st.pop_back(); }
            }
        }
        d.funcs[fn.addr] = fn;
    }
    auto rows = [&](const char* name, std::vector<std::vector<float>>& out) {
        const Json* t = j.get("tables");
        const Json* e = t ? t->get(name) : nullptr;
        const Json* r = e ? e->get("rows") : nullptr;
        if (r) for (auto& row : r->a) { std::vector<float> v; for (auto& x : row.a) v.push_back((float)x.n); out.push_back(v); }
    };
    rows("root", d.root); rows("box", d.box); rows("path13", d.path13); rows("path14", d.path14);
    if (const Json* cp = j.get("cmd_pos")) {
        auto two = [&](const char* k, float* o) {
            const Json* v = cp->get(k);
            if (v && v->type == Json::Arr) for (int i = 0; i < 2 && i < (int)v->a.size(); i++) o[i] = v->a[i].type == Json::Num ? (float)v->a[i].n : NAN;
        };
        two("A", d.cmdA); two("B", d.cmdB); two("C", d.cmdC);
    }
    if (const Json* c = j.get("consts")) for (auto& kv : c->o) d.c[kv.first] = (float)kv.second.n;
    if (const Json* sd = j.get("shell_data"))
        for (auto& kv : sd->o) {
            std::vector<unsigned char> b;
            for (size_t i = 0; i + 1 < kv.second.s.size(); i += 2) b.push_back((unsigned char)strtoul(kv.second.s.substr(i, 2).c_str(), nullptr, 16));
            if (b.size() == 0x40) d.shells[HexOf(kv.first)] = b;
        }
    if (const Json* pt = j.get("points")) for (auto& kv : pt->o) d.pts[HexOf(kv.first)] = (float)kv.second.n;
    {   // Crumble2 2026-11-26: attack entries + foot shapes (lpc\<stage>\ak10\ak10_foot.json, lp1_ak10_foot.py)
        Json jf;
        std::wstring fp = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(stage.begin(), stage.end()) + L"\\ak10\\ak10_foot.json";
        std::string ft;
        if (FILE* ff = _wfopen(fp.c_str(), L"rb")) {
            char fb[8192];
            size_t fn;
            while ((fn = fread(fb, 1, sizeof(fb), ff)) > 0) ft.append(fb, fn);
            fclose(ff);
        }
        if (ft.empty() || !Json::parse(ft, jf)) jf = Json::Object();
        auto bytes = [](const std::string& h) {
            std::vector<unsigned char> b;
            for (size_t i = 0; i + 1 < h.size(); i += 2) b.push_back((unsigned char)strtoul(h.substr(i, 2).c_str(), nullptr, 16));
            return b;
        };
        if (const Json* ae = jf.get("attack_entries")) {
            std::vector<unsigned char> b = bytes(ae->str("hex"));
            for (size_t o = 0; o + 0x28 <= b.size(); o += 0x28) {
                std::vector<DWORD> w(10);
                memcpy(w.data(), b.data() + o, 0x28);
                d.entries.push_back(w);
            }
        }
        if (const Json* fs2 = jf.get("foot_shapes"))
            for (auto& x : fs2->a) {
                std::vector<unsigned char> b = bytes(x.str("hex"));
                if (b.size() != 52) continue;
                DWORD w[13];
                memcpy(w, b.data(), 52);
                Data::Foot f;
                f.idx = (int)x.num("index", -1);
                f.kind = (int)(w[1] & 0xFF); f.j0 = (int)((w[1] >> 8) & 0xFF); f.j1 = (int)((w[1] >> 16) & 0xFF);
                memcpy(&f.r, &w[5], 4); memcpy(f.p0, &w[6], 12); memcpy(f.p1, &w[9], 12);
                d.foot.push_back(f);
            }
    }
    if (const Json* r = j.get("records"))
        for (auto& x : r->a) {
            Data::Rec rc = {};
            rc.id = (int)x.num("id"); rc.group = (int)x.num("group"); rc.variant = (int)x.num("variant");
            const Json* p = x.get("pos");
            if (p) for (int i = 0; i < 3 && i < (int)p->a.size(); i++) rc.pos[i] = (float)p->a[i].n;
            d.recs.push_back(rc);
        }
    d.ok = !d.funcs.empty() && d.table[d.start] && !d.recs.empty();
    if (!d.ok) d.why = "ak10_s223.json: incomplete";
    return d.ok;
}

// ---------------------------------------------------------------- game-thread queue (flags, music, shake, log)
struct Deferred { int what; int a, b; std::string text; };   // what: 0 log, 1 flag set, 2 bgm, 3 shake, 4 se, 5 clear
std::mutex g_qLock;
std::deque<Deferred> g_q;
void Defer(int what, int a, int b, const std::string& text) {
    std::lock_guard<std::mutex> l(g_qLock);
    if (g_q.size() < 512) g_q.push_back({what, a, b, text});
}
void DLog(const char* fmt, ...) {
    char b[600];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, ap);
    va_end(ap);
    Defer(0, 0, 0, b);
}
// mission words for the brain's conditions (snapshot on the game thread each mission frame)
std::atomic<unsigned> g_w11{0}, g_w13{0};
std::atomic<float> g_playerPos[3];
std::atomic<bool> g_playerOk{false};
bool Bit(unsigned w, unsigned no) { return (w & (0x80000000u >> (no & 31))) != 0; }

// ---------------------------------------------------------------- per unit
struct Frame { const Func* f; int pc; };
struct Unit {
    u8* unit = nullptr;
    u8* ctrl = nullptr;
    void* think = nullptr;
    int id = -1, group = -1, variant = 0;
    bool inited = false;
    // brain
    int script = -1;
    std::vector<Frame> st;
    float reg[16] = {};
    int waitf = 0;
    bool waitAct = false;
    int ops = 0;
    // act request / state
    bool req = false;
    int reqMode = 0, reqAct = 0;
    int mode = 0, act = 0, step = 0;
    bool busy = false, done = true, started = false;
    float timer = 0.f;
    float stagTimer = -1.f;           // Tough4: LP1 frames until the lunge's stagger ring (< 0 = none pending)
    unsigned evPrev = 0, evNew = 0;   // layer-0 event bits (LP2 unit +0x370): previous update / rising this update
    bool loop = false;                // looping act (idle, walk): asking for it again doesn't restart it
    // path acts (0x13 / 0x14 / 0x17): LP1 +0x2BB0 aim point, +0x2BC0 table, +0x2BC8 speed, +0x2BCC along, +0x2BD0 seg len
    const std::vector<std::vector<float>>* path = nullptr;
    int pathIdx = 0;
    float pathAlong = 0.f, pathSeg = 0.f, pathSpeed = 0.f, aim[3] = {};
    // body contact (BodyContact): LP1 frames since the last arming, root position then
    float contactT = 0.f, contactPos[3] = {}, contactLast[3] = {};
    bool contactInit = false;
    long contactArms = 0;
    // foot shapes (FootShapes, Crumble2 2026-11-26): last attack kind, per shape its attack entry / hit id (-1 = never set)
    int footKind = 0;
    int footEntry[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    unsigned footId[16] = {};
    bool footOn[16] = {};
    long footWindows = 0;
    // armour (LP1 uAk10 slot 146 0x00774390: only hit shapes 0x30..0x3D take damage)
    volatile LONG weakHits = 0, armourHits = 0;
    float lifePrev = -1.f;
    bool dying = false;               // GreenEye2 2026-11-29: life reached 0 -> LP1's death act (4, 0) (Death below)
    float deathT = 0.f;               // seconds since then
    volatile LONG coreHit = 0;        // GreenEye2 test (door `mission ak10 core`): next step = the core's last hit
    long weakTotal = 0, armourTotal = 0;
    float absorbed = 0.f;
    // Hive4 2026-12-02: turn re-pose check (joint 0 world before the switch; updates left to log), beam / foot state
    int turnCheck = 0;
    float turnW0[3] = {};
    int stagNear = 0;                 // Hive4 round 2: updates until the near stagger ring (2 = set with the lunge volume)
    int beamMode = -1;                // LP1 uShellEffectA0 mode of the running beam (4 / 5), -1 = none
    float beamT = 0.f, beamArm = 0.f; // LP1 frames since the beam started / since its hit volume was last armed
    long beamHits = 0;
    // status
    double since = 0;
    bool killed = false;
    std::string last;
    int acts = 0;
};
Unit g_u[4];
SRWLOCK g_uLock = SRWLOCK_INIT;
std::atomic<int> g_count{0};
std::atomic<bool> g_active{false};
std::atomic<long> g_steps{0};
std::string g_stage;
std::vector<std::string> g_lines;   // game thread (door 'mission ak10 log')
std::vector<std::string> g_pendingLog;   // Scan() -> OnFrame (game thread)
bool g_set1313;

Unit* Find(u8* u) {
    if (!u || !g_count.load()) return nullptr;
    for (auto& x : g_u) if (x.unit == u) return &x;
    return nullptr;
}

// ---------------------------------------------------------------- acts (ports of LP1 uAk10's)
float Spd(u8* u) { float s = 1.f; Rd(u + 0xD4C, &s); return s > 0.f && s < 10.f ? s : 1.f; }
bool Finished(u8* u) { u8 s = 0; return Rd(u + 0x2A8, &s) && (s & 1); }
float Frame0(u8* u) { float f = 0.f; Rd(u + 0x2B8, &f); return f; }
unsigned Events0Raw(u8* u) { unsigned e = 0; Rd(u + 0x370, &e); return e; }
void Play(Unit& s, unsigned mot, float blend, float start, unsigned attr) {
    SafePlay(s.unit, mot, blend, start, Spd(s.unit), attr);
    if (g_log) DLog("ak10 #%d: motion 0x%02X (blend %.0f, start %.0f, attr %u) in act (%d, 0x%02X) step %d", s.id, mot, blend, start, attr, s.mode, s.act, s.step);
}
float DistToPlayer(u8* u) {
    if (!g_playerOk.load()) return 1e9f;
    float p[3] = {};
    Rd(u + 0x30, &p[0]); Rd(u + 0x34, &p[1]); Rd(u + 0x38, &p[2]);
    float dx = g_playerPos[0] - p[0], dy = g_playerPos[1] - p[1], dz = g_playerPos[2] - p[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
// LP1 shells: LP1's attack volume uShellEffectA3 (ctor 0x00915BA0, 0x1B0 bytes) is LP2's shell class 0x05A30000
// (vtable 0x01618BD0, ctor 0x00E2BB50, 0x1470 bytes, RET 0x24): same arguments (from, to, owner, owner, attack data,
// kind, p7, p8, radius -1 = the data's), as LP2's uAk15 (LP1 code) spawns it in uAk15::vfunc_469 0x00A6F3F0: allocator
// *(0x0184FBDC) vtable +0x14 (size, align), then +0xCD0 = the owner's control status (0: vtable +0x114(0x80000000, 0),
// else +0xCC0 |= 0x80000000), then sPlanetUnit (0x018D0CD0) 0x004A1900 (line 0x2A, shell) and owner +0x1120 |= 2.
// LP1's 0x40-byte attack data -> LP2's layout: +0x00..+0x1F as is, two new words, LP1 +0x20..+0x27 at +0x28, LP2's
// (1.0, 1.0, 0, 0) at +0x30, LP1 +0x28..+0x3F at +0x40 (checked: LP1 0x00CA4488 vs its LP2 copy 0x01867490).
// The 0x00914AD0 aim shells (acts 0x13 / 0x14 / 0x17) are another class, still logged only.
using Alloc_t = void*(__fastcall*)(void* self, void* edx, unsigned size, unsigned align);
using ShellCtor_t = u8*(__fastcall*)(void* mem, void* edx, const float* from, const float* to, void* owner, void* owner2,
                                     const void* data, int kind, int p7, int p8, float radius);
using AddLine_t = int(__fastcall*)(void* su, void* edx, unsigned line, void* unit);
using Flag114_t = void(__fastcall*)(u8* self, void* edx, DWORD lo, DWORD hi);
bool g_shells = true;   // [LP1Test] Ak10Shells
float g_contactScale = 0.5f, g_volumeScale = 0.5f;   // Tough3: [LP1Test] Ak10ContactScale / Ak10VolumeScale (see g_contact)
__declspec(align(16)) unsigned char g_lp2Data[8][0x60];
DWORD g_lp2DataFor[8];
SRWLOCK g_lp2DataLock = SRWLOCK_INIT;
const void* Lp2AttackData(DWORD lp1) {
    AcquireSRWLockExclusive(&g_lp2DataLock);
    const void* r = nullptr;
    for (int i = 0; i < 8 && !r; i++) if (g_lp2DataFor[i] == lp1) r = g_lp2Data[i];
    auto it = g_d.shells.find(lp1);
    for (int i = 0; i < 8 && !r && it != g_d.shells.end(); i++)
        if (!g_lp2DataFor[i]) {
            unsigned char* o = g_lp2Data[i];
            const unsigned char* b = it->second.data();
            memset(o, 0, 0x60);
            memcpy(o, b, 0x20);
            memcpy(o + 0x28, b + 0x20, 8);
            float one = 1.f;
            memcpy(o + 0x30, &one, 4); memcpy(o + 0x34, &one, 4);
            memcpy(o + 0x40, b + 0x28, 0x18);
            g_lp2DataFor[i] = lp1;   // the shells keep a pointer to it (+0xD54): the buffer is never freed
            r = o;
        }
    ReleaseSRWLockExclusive(&g_lp2DataLock);
    return r;
}
u8* SpawnShellRaw(u8* owner, const float* from, const float* to, const void* data, int kind, int p7, float radius = -1.f) {
    __declspec(align(16)) float a[4] = {from[0], from[1], from[2], 0.f}, b[4] = {to[0], to[1], to[2], 0.f};
    Lp2LockSnap lp2snap370;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        void* al = *(void**)0x0184FBDC;
        if (!al) return nullptr;
        void* mem = ((Alloc_t)(*(void***)al)[0x14 / 4])(al, nullptr, 0x1470, 0x10);
        if (!mem) return nullptr;
        u8* sh = ((ShellCtor_t)0x00E2BB50)(mem, nullptr, a, b, owner, owner, data, kind, p7, 0, radius);
        if (!sh) return nullptr;
        u8 cs = owner[0xCD0];
        sh[0xCD0] = cs;
        if (!cs) ((Flag114_t)(*(void***)sh)[0x114 / 4])(sh, nullptr, 0x80000000u, 0);
        else *(DWORD*)(sh + 0xCC0) |= 0x80000000u;
        ((AddLine_t)0x004A1900)(*(void**)0x018D0CD0, nullptr, 0x2A, sh);
        *(DWORD*)(owner + 0x1120) |= 2;
        return sh;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap370, "lp1_ak10.cpp:370")) { return nullptr; }
}
void Shell(Unit& s, const char* what, const float* at) {
    if (at) DLog("ak10 #%d: LP1 shell %s at (%.0f, %.0f, %.0f), player %.0f m away (not ported)", s.id, what, at[0], at[1], at[2], DistToPlayer(s.unit) / 100.f);
    else DLog("ak10 #%d: LP1 shell %s (not ported)", s.id, what);
}
std::atomic<long> g_attackSeq{0};   // bumped by each spawned attack volume (unit thread); OnFrame watches the player
// an LP1 attack volume from `from` to `to` with LP1's data block `lp1Data`, as LP2's own shell
// radius: -1 = the data's (+0x2C), else this radius in cm (the lunge: LP1's measured reach, see actLunge below)
void Attack(Unit& s, const char* what, DWORD lp1Data, const float* from, const float* to, int kind, int p7, float radius = -1.f) {
    const void* d = Lp2AttackData(lp1Data);
    if (CheatGet("notarget")) {  // Ghost 2026-11-06: notarget = the Green Eye's attack volumes aren't spawned
        DLog("ak10 #%d: attack %s skipped (cheat notarget)", s.id, what);
        return;
    }
    if (radius < 0.f && d && (lp1Data == 0x00CA4248 || lp1Data == 0x00CA42C8)) {   // Tough3: the catwalk hits (lethal) at LP1's reach
        float dr = 0.f;
        memcpy(&dr, (const unsigned char*)d + 0x44, 4);   // LP2's shell takes the data radius from +0x44 (LP1 +0x2C)
        if (dr > 0.f && g_volumeScale > 0.f && g_volumeScale != 1.f) radius = dr * g_volumeScale;
    }
    u8* sh = (g_shells && d) ? SpawnShellRaw(s.unit, from, to, d, kind, p7, radius) : nullptr;
    float r[3] = {};
    Rd(s.unit + 0x30, &r[0]); Rd(s.unit + 0x34, &r[1]); Rd(s.unit + 0x38, &r[2]);
    DLog("ak10 #%d: attack %s (LP1 data 0x%08lX, kind 0x%X, radius %s) (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f), unit at (%.0f, %.0f, %.0f), player %.0f m from the unit: %s %p",
         s.id, what, lp1Data, kind, radius < 0.f ? "data" : std::to_string((int)radius).c_str(), from[0], from[1], from[2], to[0], to[1], to[2],
         r[0], r[1], r[2], DistToPlayer(s.unit) / 100.f, sh ? "LP2 shell 0x05A30000" : (g_shells ? "spawn FAILED" : "off (Ak10Shells=0)"), sh);
    if (sh) g_attackSeq++;
    if (sh && lp1Data == 0x00CA4188) Lp1AkridKnockVolume(1.0);   // Foes 2026-12-02: LP1's Akrid don't react to it (lp1_akreact.cpp)
}
// test volumes (door "mission ak10 strike <kind> <p7> <radius|-1> <dx> <dy> <dz> [data]"): owned by the first
// Green Eye host, centred on you + (dx, dy, dz) cm, LP1 data 0x00CA4288 (lunge) unless given. Game thread (OnFrame).
struct StrikeReq { int kind, p7; float radius, off[3]; DWORD data; };
std::mutex g_strikeLock;
std::deque<StrikeReq> g_strikes;
std::string g_strikeLast;
void DoStrike(const StrikeReq& r);
void AttackAtJoint(Unit& s, const char* what, DWORD lp1Data, int joint, int kind) {
    float p[3] = {};
    JointPos(s.unit, joint, p);
    Attack(s, what, lp1Data, p, p, kind, 0);
}
// The lunge's attack volume (LP1 uAk10::actLunge 0x007785B0: kind 9 sphere, data 0x00CA4288, at joint 9, 8 frames).
// Real LP1 (game\LP1m, Akfix 2026-11-24, work\scratch\akfix\lp1_lunge_*): the volume kills the player up to ~22 m
// from its centre (15 m beside the lunge path: killed; 17.5 / 20 / 30 m: not hit), though its data radius (+0x2C)
// is 45 m; LP2's sphere with the data radius hit (and with Ak10Lethal killed) everyone within 45 m. So the radius is
// LP1's measured reach, [consts] lunge_radius (default 2250 cm). LP1's joint 9 is the body joint straight above the
// root (x / z = the unit's, y +6.2 m), measured at the volume's frame.
// ---- body contact (s223-EN12 / OB10). LP1 uAk10::setup (0x0077D990) sets +0x2BE2 on stage 0x223; then
// uAk10::vfunc_53 (0x0077EB10) re-arms hit shapes 0x3F..0x43 (63..67 of its 68) every 15 LP1 frames (+0x68) with a new
// hit id and the attack data of its parameter block +0x1128 entry 10 (+0x190: damage 1500, flags 0x10000020 = the
// whole life, as Odds' Ak10Lethal applies). Measured in LP1m: it kills what it runs over (the group-100 charge and walk:
// Parity's 2 soldiers, 3 NEVEC structures; you at the lunge's end ~12 m ahead of the root), but not while it stands
// (you 4..40 m in front of the idle group-10 unit: nothing): we arm only while the root moves (>= contact_min_speed).
// Radii x lp1_radius_scale (0.5: LP1's spheres reach half their data radius, measured on the lunge, s223-EN03).
struct BodyShape { int kind, j0, j1; float r, p0[3], p1[3]; };   // LP1 HIT entries 63..67 (collision\ak\ak10\ak10)
const BodyShape kBody[5] = {
    {1, 0, 3, 1200.f, {0.f, 380.f, 0.f}, {0.f, 480.f, 0.f}},
    {0, 8, 8, 2800.f, {0.f, 390.f, 0.f}, {0.f, 480.f, -740.f}},
    {1, 49, 17, 688.f, {327.f, -215.f, -225.f}, {321.f, 0.f, 0.f}},
    {1, 47, 15, 688.f, {-327.f, -215.f, -225.f}, {-321.f, 0.f, 0.f}},
    {0, 52, 52, 565.f, {0.f, -291.f, 205.f}, {0.f, 0.f, 0.f}},
};
// LP1 attack data entry 10 (0x28 bytes, read in game\LP1m at uAk10 [+0x1128]+0x190) as LP2's 0x60 shell data
// (+0x00..+0x1F as is, LP1 +0x20 at +0x28, 1.0 / 1.0 at +0x30, lifetime 8 at +0x40; radius passed per volume)
__declspec(align(16)) unsigned char g_bodyData[0x60];
bool g_contact = true;   // [LP1Test] Ak10Contact
// Tough3 2026-11-25 (s223-EN14, Play's run: kills of soldiers / you on the catwalks 25..70 m away, 9..23 m up; LP1 kills
// only what it runs over on the ground floor): LP1's volumes reach half their radius (the lunge: data 45 m, LP1 kills
// up to ~22 m, lunge_radius 2250), so the body shapes and the catwalk hits use radius x 0.5 too; LP2 used them whole
// (tail sphere joint 8: 28 m, body capsule 12 m). [LP1Test] Ak10ContactScale=0.5, Ak10VolumeScale=0.5 (1 = before);
// door `mission ak10 reach <contact> <volume>`.
void BodyDataInit() {
    const DWORD w[8] = {0x000005DC, 0x27102710, 0, 0, 0, 0, 0x10000020, 0x00020000};
    memset(g_bodyData, 0, sizeof(g_bodyData));
    memcpy(g_bodyData, w, sizeof(w));
    DWORD x = 1; memcpy(g_bodyData + 0x28, &x, 4);
    float one = 1.f, life = 8.f; memcpy(g_bodyData + 0x30, &one, 4); memcpy(g_bodyData + 0x34, &one, 4);
    memcpy(g_bodyData + 0x40, &life, 4);
    float r = 100.f; memcpy(g_bodyData + 0x44, &r, 4);
}
// a point in joint `id`'s space -> world (joint block 0x90: rows +0x50 / +0x60 / +0x70, translation +0x80)
bool JointXform(u8* u, int id, const float* l, float* out) {
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    float m[16];
    for (int i = 0; i < 16; i++) if (!Rd(J + idx * 0x90 + 0x50 + 4 * i, &m[i])) return false;
    for (int c = 0; c < 3; c++) out[c] = m[c] * l[0] + m[4 + c] * l[1] + m[8 + c] * l[2] + m[12 + c];
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
void BodyContact(Unit& s, float dt60) {
    if (!g_contact || !g_shells || CheatGet("notarget")) return;
    float p[3] = {};
    Rd(s.unit + 0x30, &p[0]); Rd(s.unit + 0x34, &p[1]); Rd(s.unit + 0x38, &p[2]);
    if (!s.contactInit) { memcpy(s.contactPos, p, sizeof(p)); memcpy(s.contactLast, p, sizeof(p)); s.contactInit = true; s.contactT = 0.f; return; }
    {   // a jump in one update (the script's cmd A / B / C placements, a warp) is not movement: start the window again
        float jx = p[0] - s.contactLast[0], jz = p[2] - s.contactLast[2];
        memcpy(s.contactLast, p, sizeof(p));
        if (jx * jx + jz * jz > 600.f * 600.f) { memcpy(s.contactPos, p, sizeof(p)); s.contactT = 0.f; return; }
    }
    s.contactT += dt60;
    const float every = g_d.K("contact_every", 15.f);
    if (s.contactT < every) return;
    float dx = p[0] - s.contactPos[0], dz = p[2] - s.contactPos[2];
    float speed = sqrtf(dx * dx + dz * dz) / (s.contactT / (30.f * g_d.K("lp1_frame_scale", 1.f)));   // cm per s over the window (Hive4: frames at 30 / s)
    s.contactT = 0.f;
    memcpy(s.contactPos, p, sizeof(p));
    if (speed < g_d.K("contact_min_speed", 50.f)) return;
    const float k = g_d.K("contact_radius_scale", g_contactScale);
    int n = 0;
    for (const auto& b : kBody) {
        float a[3], c[3];
        if (!JointXform(s.unit, b.j0, b.p0, a)) continue;
        if (b.kind == 1) { if (!JointXform(s.unit, b.j1, b.p1, c)) continue; }
        else memcpy(c, a, sizeof(a));
        // Tough3: the two big shapes (body capsule 1200, tail sphere 2800) at the scale; the head / claws whole (the head
        // kills at the lunge's end as LP1's, s223_ak10_contact; at half it didn't)
        u8* sh = SpawnShellRaw(s.unit, a, c, g_bodyData, b.kind == 1 ? 0xD : 9, 0, b.r * (b.r >= 1000.f ? k : 1.f));
        if (sh) n++;
    }
    s.contactArms++;
    if (g_log && (s.contactArms <= 3 || (s.contactArms % 40) == 0))
        DLog("ak10 #%d: body contact armed (%d volumes, root speed %.0f cm/s, act (%d, 0x%02X)), %ld so far", s.id, n, speed, s.mode, s.act, s.contactArms);
}

// ---- foot shapes (Crumble2 2026-11-26, s223-WC05 / OB10: what the Green Eye does to the NEVEC structures).
// LP1 uAk10::footEffects (0x007813C0), every update: kind = the current motion's event group 0 u16 id 2 (LP1 +0x3E0 ->
// +4; ours: host +0x360 -> +4), window = layer-0 event bit 2 (LP1 +0x3E8, previous +0x3F0; ours +0x370). A kind change
// disarms every shape (0x00778F90); window on: 0x00779060(active, new id at the window's start, kind) arms hit shapes
// 0x27..0x2F / 0x3E with attack entries of uAk10 +0x1128 (LP1 0x00CA1E90) by kind (s223 = +0x2BE2: kind 1 -> 5, the
// joint-9 shapes 0x27 / 0x29 / 0x3E 6; kind 4 -> 7 / 8; 3 -> 5; 2 -> 1; 5 -> 4; 6 -> 0; 7 -> 9); window off: disarm.
// Measured in LP1 (game\LP1o, hitlog, work\scratch\crumble2b\ge_tour1*): a uOm8604 takes damage only from hits whose
// entry target word (+0x20) has bit 31 (entries 1..4, 6, 8, 9): 2500 / 3500 from 0x29 / 0x27 / 0x3E, 0 from every
// other shape (5 / 7: 0x10 only), the body contact (entry 10: target 1 = soldiers), the lunge / stomp / catwalk
// volumes (0x10). Ours: the structures are lp1_break's stand-ins, so the armed shapes are tested against them there
// (Lp1BreakShape, game thread), not spawned as LP2 volumes (their 0x10 hits would reach LP2's own objects).
// Shape geometry: the HIT list + uAk10::setup (0x0077D990) overrides (0x27 radius 1187; 0x2A..0x2D radius / joints / points).
struct FootHit { float a[3], b[3], r; DWORD dmg, mask; unsigned key; int id, shape, kind, entry; };
std::mutex g_footLock;
std::deque<FootHit> g_footQ;
bool g_foot = true;   // [LP1Test] Ak10FootShapes
long g_footTests = 0, g_footQueued = 0;
// Foes3 2026-12-04 (parity s223-SQ23): LP1's foot shapes hit units too. LP1n hitlog, s223 ending tour (Squad12's
// views s223_end.txt, work\scratch\foes3\end_a): at the VS fight's start (13/26) the squad uVs04 (life 6000) takes 3500 from
// the Green Eye itself, attack data 0x0DAC / flags 0x10000020 / target 0x80000010 = foot entry 6 (the joint-9 group,
// kind 1), and in Squad12's tour a second hit killed it ~18 s in; ours left the foot shapes to the structures only, so
// its uVs04 never lost life. LP1's rule (damage.md "Target words"): the hit counts when the entry's target word shares a
// bit with the class mask; uVs00 / uVs04 / uVs05 0x08013A74. LP1 uVs08 took 0 from entry 7 (target 0x10): not ported for it.
// Ours: each armed foot shape is tested against the squad uVs04 (record 7) as LP1's VS capsule (radius 150 cm, root to
// 3 m up), once per LP1 hit id, LP1 damage / 10 (ours' VS lives are LP1 / 10). [LP1Test] Ak10VsFootHits=1.
bool g_vsFoot = true;
DWORD g_vsFootMask = 0x08013A74u;   // LP1 uVs04's class mask (record +0x0C)
long g_vsFootHits = 0;
std::map<unsigned, int> g_vsFootKeys;   // LP1 hit id -> VS record it already hit
float SegSegDist(const float* p1, const float* q1, const float* p2, const float* q2) {
    float d1[3], d2[3], r[3];
    for (int i = 0; i < 3; i++) { d1[i] = q1[i] - p1[i]; d2[i] = q2[i] - p2[i]; r[i] = p1[i] - p2[i]; }
    auto dot = [](const float* a, const float* c) { return a[0] * c[0] + a[1] * c[1] + a[2] * c[2]; };
    float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r), s = 0.f, t = 0.f;
    auto cl = [](float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; };
    if (a <= 1e-6f && e <= 1e-6f) { s = t = 0.f; }
    else if (a <= 1e-6f) { s = 0.f; t = cl(f / e); }
    else {
        float c = dot(d1, r);
        if (e <= 1e-6f) { t = 0.f; s = cl(-c / a); }
        else {
            float bb = dot(d1, d2), den = a * e - bb * bb;
            s = den > 1e-6f ? cl((bb * f - c * e) / den) : 0.f;
            t = (bb * s + f) / e;
            if (t < 0.f) { t = 0.f; s = cl(-c / a); } else if (t > 1.f) { t = 1.f; s = cl((bb - c) / a); }
        }
    }
    float x[3];
    for (int i = 0; i < 3; i++) x[i] = (p1[i] + d1[i] * s) - (p2[i] + d2[i] * t);
    return sqrtf(dot(x, x));
}
bool SafeSetLife(u8* u, float v) {   // uCharacterBase::setLife 0x009B6FA0 (thiscall, float, RET 4)
    Lp2LockSnap snap;
    __try { ((void(__fastcall*)(u8*, void*, float))0x009B6FA0)(u, nullptr, v); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak10.cpp SafeSetLife")) { return false; }
}
void VsFootHits(const FootHit& h) {
    if (!g_vsFoot || !(h.mask & g_vsFootMask)) return;
    for (int i = 0, n = Lp1SquadCount(); i < n; i++) {
        Lp1SquadMember m;
        if (!Lp1SquadGet(i, &m) || !m.vs || m.recordId != 7 || !m.present || !m.alive || !m.unit) continue;
        auto k = g_vsFootKeys.find(h.key);
        if (k != g_vsFootKeys.end() && k->second == m.recordId) continue;
        float a[3] = {m.pos[0], m.pos[1], m.pos[2]}, c[3] = {m.pos[0], m.pos[1] + 300.f, m.pos[2]};
        float d = SegSegDist(h.a, h.b, a, c);
        if (d > h.r + 150.f) continue;
        g_vsFootKeys[h.key] = m.recordId;
        if (g_vsFootKeys.size() > 512) g_vsFootKeys.erase(g_vsFootKeys.begin());
        float life = m.life, dmg = (float)h.dmg / 10.f, left = life - dmg > 0.f ? life - dmg : 0.f;
        if (!SafeSetLife((u8*)m.unit, left)) continue;
        g_vsFootHits++;
        if (left > 0.f) Lp1SquadVsKnock(i, h.a);   // LP1's (3, 3) push away from the hit
        DLog("ak10 #%d: foot shape 0x%02X (entry %d, LP1 %lu) hits the squad uVs04 %.0f cm from its capsule: life %.0f -> %.0f (LP1 / 10)",
             h.id, h.shape, h.entry, h.dmg, d, life, left);
    }
}
std::atomic<unsigned> g_footSeq{1};
int FootEntry(int kind, int shape, bool s223, unsigned motion) {
    const bool b = shape == 0x27 || shape == 0x29 || shape == 0x3E;   // the joint-9 group
    switch (kind) {
    case 1: return (shape == 0x28 || (shape >= 0x2A && shape <= 0x2F) || b) ? (s223 ? (b ? 6 : 5) : 1) : -1;
    case 2: return (shape >= 0x2A && shape <= 0x2F) ? 1 : -1;
    case 3: return (shape == 0x28 || (shape >= 0x2A && shape <= 0x2E) || b) ? (s223 ? 5 : 1) : -1;
    case 4: return (shape == 0x28 || (shape >= 0x2A && shape <= 0x2E) || b) ? (s223 ? (b ? 8 : 7) : 3) : -1;
    case 5: return ((shape >= 0x27 && shape <= 0x2F) || shape == 0x3E) ? 4 : -1;
    case 6:
        if (motion == 0x30) return (shape == 0x2B || shape == 0x2D || shape == 0x2E || shape == 0x2F) ? 0 : -1;
        return (shape == 0x28 || (shape >= 0x2A && shape <= 0x2E) || b) ? 0 : -1;
    case 7: return ((shape >= 0x28 && shape <= 0x2E) || shape == 0x3E) ? 9 : -1;
    default: return -1;
    }
}
Data::Foot FootGeom(const Data::Foot& f) {
    Data::Foot g = f;
    auto set = [&](float r, int j0, int j1, float a0, float a1, float a2, float b0, float b1, float b2) {
        g.r = r; g.j0 = j0; g.j1 = j1; g.p0[0] = a0; g.p0[1] = a1; g.p0[2] = a2; g.p1[0] = b0; g.p1[1] = b1; g.p1[2] = b2;
    };
    switch (f.idx) {   // uAk10::setup 0x0077D990 (+0x74 radius, +0x84 / +0x85 joints, +0x40 / +0x50 points)
    case 0x27: g.r = 1187.f; break;
    case 0x2A: set(675.f, 0x30, 0x10, 525.f, -315.f, -300.f, 110.f, -81.f, 0.f); break;
    case 0x2B: set(604.f, 0x14, 0x24, 109.f, -153.f, 0.f, 0.f, 0.f, 0.f); break;
    case 0x2C: set(675.f, 0x2E, 0x0E, -525.f, -315.f, -300.f, -261.f, -98.f, -307.f); break;
    case 0x2D: set(604.f, 0x12, 0x22, -109.f, -153.f, 0.f, 0.f, 0.f, 0.f); break;
    }
    return g;
}
void FootShapes(Unit& s, unsigned ev, unsigned prev) {
    if (!g_foot || g_d.entries.size() < 10 || g_d.foot.empty()) return;
    // Crumble3 2026-11-28: cheat notarget = no Green Eye attacks at all (as BodyContact / Attack): scenarios that test the
    // structures themselves (s223_structures: break / reset by door) run with it on, and the group-100 Green Eye their
    // walks wake broke door 9 under them (its LP1 break at the wake + 19.5 s)
    if (CheatGet("notarget")) { for (auto& on : s.footOn) on = false; s.footKind = 0; return; }
    u8* rec = nullptr;
    unsigned short kind = 0, motion = 0;
    if (Rd(s.unit + 0x360, &rec) && rec) Rd(rec + 4, &kind);
    Rd(s.unit + 0x2A4, &motion);
    const bool s223 = g_stage == "s223";
    const int nf = (int)g_d.foot.size() < 16 ? (int)g_d.foot.size() : 16;
    if (kind != s.footKind) for (int i = 0; i < nf; i++) s.footOn[i] = false;   // 0x00778F90
    if (!(ev & 4)) {
        for (int i = 0; i < nf; i++) s.footOn[i] = false;
        s.footKind = kind;
        return;
    }
    const bool fresh = !(prev & 4);
    unsigned idA = 0, idB = 0;
    if (fresh) { idA = g_footSeq++; idB = s223 && (kind == 1 || kind == 4) ? g_footSeq++ : idA; s.footWindows++; }
    int armed = 0;
    for (int i = 0; i < nf; i++) {
        const Data::Foot& f = g_d.foot[i];
        int e = FootEntry(kind, f.idx, s223, motion);
        if (e < 0) continue;
        s.footOn[i] = true;
        if (fresh) {
            s.footEntry[i] = e;
            s.footId[i] = (f.idx == 0x27 || f.idx == 0x29 || f.idx == 0x3E) ? idB : idA;
        }
        armed++;
    }
    s.footKind = kind;
    if (fresh && g_log && (s.footWindows <= 12 || (s.footWindows % 25) == 0))
        DLog("ak10 #%d: attack window kind %u (motion 0x%02X, act (%d, 0x%02X)): %d foot shapes armed (LP1 footEffects 0x007813C0)",
             s.id, kind, motion, s.mode, s.act, armed);
    for (int i = 0; i < nf; i++) {
        if (!s.footOn[i] || s.footEntry[i] < 0 || s.footEntry[i] >= (int)g_d.entries.size()) continue;
        const std::vector<DWORD>& en = g_d.entries[s.footEntry[i]];
        if (!(en[8] & (0x80000000u | g_vsFootMask))) continue;   // neither a structure (bit 31) nor the squad uVs04 (Foes3) takes it
        Data::Foot g = FootGeom(g_d.foot[i]);
        FootHit h = {};
        if (!JointXform(s.unit, g.j0, g.p0, h.a)) continue;
        if (g.kind == 1) { if (!JointXform(s.unit, g.j1, g.p1, h.b)) continue; }
        else memcpy(h.b, h.a, sizeof(h.a));
        h.r = g.r; h.dmg = en[0]; h.mask = en[8]; h.key = s.footId[i]; h.id = s.id; h.shape = g.idx; h.kind = kind; h.entry = s.footEntry[i];
        std::lock_guard<std::mutex> l(g_footLock);
        if (g_footQ.size() < 256) { g_footQ.push_back(h); g_footQueued++; }
    }
}

void Lunge(Unit& s) {
    float p[3] = {};
    JointPos(s.unit, 9, p);
    // Hive4 round 2: free-running LP1h (no frame stepping; work\scratch\hive4\reach\free.jsonl): the volume comes 8 motion
    // frames in (root z ~ -58600); 17.5 m beside the path (x 16196): staggered at 0.30 s, dead at 0.38 s; 20 / 22.5 m
    // beside (x 16446 / 16696, 20.2 / 22.7 m from joint 9): staggered at 0.29 s, alive. Akfix's 2250 was fitted on
    // frame-stepped trials (the volume 4 frames early). Lethal reach between 17.8 and 20.2 m: 1900.
    Attack(s, "lunge (joint 9)", 0x00CA4288, p, p, 9, 0, g_d.K("lunge_radius", 1900.f));
}
// Tough4 2026-11-26: LP1's lunge stagger. Real LP1 (LP1h, hitlog, fresh s223, group 10; work\scratch\tough4 files
// lp1_stagger_*.json): beyond the lethal ~22.5 m the same volume (0x00CA4288, data radius 4500) still hits everyone
// up to 45 m from joint 9 with 0 damage: you go to act (3, 0x0B) (stagger, ~1.5-2.4 s), 0.38 s after the act starts
// (23 LP1 frames; the lethal hits come at 8). 30 m beside / 40 m ahead: staggered; 60 m ahead: nothing. Ours spawns
// the lethal part only (radius 2250), so this is a second volume at joint 9 with LP1's stomp data (0x00CA4188: damage
// 0, no lethal mark; ours' reaction = LP2's stagger (3, 0x13)), radius [consts] lunge_stagger_radius (4500), at
// lunge_stagger_frame (11.5 LP1 +0x68 frames = 0.38 s; Hive4: was 23 at the old 60 / s) into the act. Host rule [Rules] EnemyHitReactions: LP1 (default) / LP2 (none).
bool HitReactionsLp1() {
    std::string v = HostRule("EnemyHitReactions");
    return !(v == "LP2" || v == "lp2");
}
long g_staggers;
void LungeStagger(Unit& s, float radius = -1.f) {
    if (!HitReactionsLp1()) { DLog("ak10 #%d: lunge stagger skipped (host rule EnemyHitReactions=LP2)", s.id); return; }
    float p[3] = {};
    JointPos(s.unit, 9, p);
    Attack(s, radius > 0.f ? "lunge stagger near (joint 9)" : "lunge stagger (joint 9)", 0x00CA4188, p, p, 9, 0, radius > 0.f ? radius : g_d.K("lunge_stagger_radius", 4500.f));
    if (radius <= 0.f) g_staggers++;   // the far ring (Tough4's count); the near one is extra
}
// stomp events: LP1 FUN_007740D0(pos, 40 frames, 200, pad 30000 / 10000) = camera shake + pad vibration at the joint
// Squad12 2026-12-02: LP1's stomp data (kind 0x01000131, radius 300 m) hits every thinking human: lp1_squad braces the squad
std::atomic<unsigned> g_stompSeq{0};
float g_stompPos[3];
// Hive4 2026-12-02 (s223-EN05): then the kind-4 effect by id with the unit's forward (0x0067ECE0): 0x04000069 ak1022
// for the stomp at the root, 0x04000103 ak1024 for the rear-up at joint 0 (lp1_ak10fx.cpp)
void Stomp(Unit& s, int joint) {
    float p[3] = {};
    JointPos(s.unit, joint, p);
    Attack(s, "stomp", 0x00CA4188, p, p, 9, 0);
    g_stompPos[0] = p[0]; g_stompPos[1] = p[1]; g_stompPos[2] = p[2]; g_stompSeq++;   // Squad12 2026-12-02: the squad's brace (Lp1Ak10LastStomp)
    Defer(3, 40, 0, "");
    float r[3] = {};
    Rd(s.unit + 0x30, &r[0]); Rd(s.unit + 0x34, &r[1]); Rd(s.unit + 0x38, &r[2]);
    Lp1Ak10FxAt(joint == 3 ? 0 : 1, s.unit, joint == 3 ? r : p, YawOf(s.unit));   // rear: joint 0's position (LP1h: y 361 as it came down)
}

// LP1 SE requests (0x0067ECE0 / 0x0067BE40 with category << 24 | request): uAk10's own bank AK_1000 below 0x100,
// the Akrid common bank AK_COMMON_00 from 0x100 (lp1_ak10.py converts both into lpc\voice). 2D, on the game thread.
// Hive4 2026-12-02: these ids (0x4000069 / 0x4000103 / 0x200004A) are LP1 EFFECT ids (kind 4 / kind 2: ak1022 / ak1024 /
// ak1009, lp1_ak10fx.cpp), not SE requests; LP1 plays no AK_1000 0x69 / 0x4A or AK_COMMON_00 3 at those moments (LP1h
// trace). [LP1Test] Ak10Se=1 = Ak10's old 2D SEs (default 0 now).
bool g_se = false;   // [LP1Test] Ak10Se
bool g_clear = true;   // [LP1Test] Ak10Clear: cThinkEmAk10 cmd 0x10 = requestMissionClear (End0 2026-11-08)
void Se(Unit& s, DWORD id) {
    if (!g_se) return;
    int req = (int)(id & 0xFFFF);
    Defer(4, req >= 0x100 ? req - 0x100 : req, req >= 0x100 ? 1 : 0, "");
    if (g_log) DLog("ak10 #%d: SE 0x%08lX", s.id, id);
}

// Hive4 2026-12-02 (s223-EN04): act 0x17's aim (LP1 uAk10::actBeam 0x00778160). Step 1 (t < 0): the unit's matrix x
// (0, 200, 5000) (0x0074A1B0); step 2 (t = 1 - timer / 180): the unit's position + Ry(-t x 45 deg) x (0, 200, 5000)
// (a quaternion about LP1's up 0x00CD2380 = (0, 1, 0) with half angle -t x pi / 8; the unit's own yaw is not in it).
void Beam17Aim(Unit& s, float t) {
    float p[3] = {};
    Rd(s.unit + 0x30, &p[0]); Rd(s.unit + 0x34, &p[1]); Rd(s.unit + 0x38, &p[2]);
    const float a = t < 0.f ? YawOf(s.unit) : -t * kPi * 0.25f;
    s.aim[0] = p[0] + 5000.f * sinf(a); s.aim[1] = p[1] + 200.f; s.aim[2] = p[2] + 5000.f * cosf(a);
}
// Hive4 2026-12-02 (s223-EN04): the beam's hits. LP1's uShellEffectA0 (vfunc_40 0x00914E40) re-arms 20 hit nodes every
// update along the particles of its type-8 element (0x00508560: their positions and sizes; ak1010's type 8 flies 70 cm
// per tick, +1 per tick, for 120 ticks, path 180 m), with attack entry 0x00CB4E60 + mode x 0x28: mode 4 (0x17) 1000
// (ours / 10 as every LP1 Akrid hit on you), mode 5 (0x13 / 0x14) 1000 with the lethal mark 0x10000000 (+ bit 31:
// structures), target 0x10. Ours: one capsule (LP2 shell kind 0xD) from the beam's origin along its direction over the
// stream's length, re-armed every beam_arm_frames LP1 frames. [consts] beam_radius4 / 5, beam_radius_scale (default
// Ak10VolumeScale: LP1's volumes reach half their radius, Tough3), beam_arm_frames, beam_life. [LP1Test] Ak10BeamHits.
__declspec(align(16)) unsigned char g_beamData[2][0x60];
void BeamDataInit() {
    for (int m = 0; m < 2; m++) {   // 0 = mode 4, 1 = mode 5 (LP1 0x00CB4F00 / 0x00CB4F28, 0x28 bytes each)
        const DWORD w[8] = {m ? 1000u : 100u, 0x27101388, 1, 0x3F800000, 120, 0, m ? 0x90000000u : 0u, 0};
        unsigned char* o = g_beamData[m];
        memset(o, 0, 0x60);
        memcpy(o, w, sizeof(w));
        DWORD target = 0x10; memcpy(o + 0x28, &target, 4);
        float one = 1.f, life = 8.f, r = 100.f;
        memcpy(o + 0x30, &one, 4); memcpy(o + 0x34, &one, 4); memcpy(o + 0x40, &life, 4); memcpy(o + 0x44, &r, 4);
    }
}
bool g_beamHits = true;   // [LP1Test] Ak10BeamHits
void BeamHits(Unit& s) {
    if (!g_beamHits || !g_shells || s.beamMode < 0 || CheatGet("notarget")) return;
    float dt = 1.f;
    Rd(s.unit + 0x14, &dt);
    if (!(dt > 0.f) || dt > 4.f) dt = 1.f;
    const float f60 = dt * g_d.K("beam_frame_scale", 1.f);   // LP1 effect ticks (30 per s, see dtB in StepAct)
    s.beamT += f60;
    s.beamArm += f60;
    if (s.beamArm < g_d.K("beam_arm_frames", 8.f)) return;
    s.beamArm = 0.f;
    float o[3], d[3];
    if (!Lp1Ak10FxBeamRay(s.unit, o, d)) return;
    const float t = s.beamT < g_d.K("beam_life", 120.f) ? s.beamT : g_d.K("beam_life", 120.f);
    float len = 70.f * t + 0.5f * t * t;   // the type-8 stream's head (speed 70, +1 per tick)
    if (len > 18000.f) len = 18000.f;
    // LP1h: mode 5's nodes reach ~150 m (no collision: motion kind 7), mode 4's stop where the stream meets the ground
    // (kind 10), ~37-43 m = about the aim's distance; node radii 280..510 (mode 5) / 276..364 (mode 4) cm
    if (s.beamMode == 4) {
        const float ad = sqrtf((s.aim[0] - o[0]) * (s.aim[0] - o[0]) + (s.aim[1] - o[1]) * (s.aim[1] - o[1]) + (s.aim[2] - o[2]) * (s.aim[2] - o[2]));
        if (len > ad) len = ad;
    }
    const float rad = (s.beamMode == 5 ? g_d.K("beam_radius5", 450.f) : g_d.K("beam_radius4", 330.f)) * g_d.K("beam_radius_scale", g_volumeScale);
    const float e[3] = {o[0] + d[0] * len, o[1] + d[1] * len, o[2] + d[2] * len};
    u8* sh = SpawnShellRaw(s.unit, o, e, g_beamData[s.beamMode == 5 ? 1 : 0], 0xD, 0, rad);
    if (sh) { g_attackSeq++; s.beamHits++; }
    if (g_log && (s.beamHits <= 2 || (s.beamHits % 50) == 0))
        DLog("ak10 #%d: beam mode %d hit volume %ld: (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f), %.0f cm", s.id, s.beamMode, s.beamHits, o[0], o[1], o[2], e[0], e[1], e[2], len);
}
void PathSeg(Unit& s) {
    const auto& t = *s.path;
    float dx = t[s.pathIdx + 1][0] - t[s.pathIdx][0], dy = t[s.pathIdx + 1][1] - t[s.pathIdx][1], dz = t[s.pathIdx + 1][2] - t[s.pathIdx][2];
    s.pathSeg = sqrtf(dx * dx + dy * dy + dz * dz);
}
void PathPoint(Unit& s) {
    const auto& t = *s.path;
    const auto& a = t[s.pathIdx];
    const auto& b = t[s.pathIdx + 1];
    float k = s.pathSeg > 1e-3f ? s.pathAlong / s.pathSeg : 0.f;
    for (int i = 0; i < 3; i++) s.aim[i] = a[i] + (b[i] - a[i]) * k;
    s.aim[1] += g_d.K("path_lift", 50.f);
    // LP1 0x00776430 step 2: speed from the player's distance to the aim point
    float d = 1e9f;
    if (g_playerOk.load()) {
        float dx = g_playerPos[0] - s.aim[0], dy = g_playerPos[1] - s.aim[1], dz = g_playerPos[2] - s.aim[2];
        d = sqrtf(dx * dx + dy * dy + dz * dz);
    }
    float nearD = g_d.K("path_near", 800.f), farD = g_d.K("path_far", 2500.f);
    if (d < nearD) s.pathSpeed = g_d.K("path_speed_near", 5.f);
    else if (d <= farD) s.pathSpeed = (d - nearD) * g_d.K("path_k1", 0.000588f) * g_d.K("path_k2", 95.f) + g_d.K("path_speed_near", 5.f);
    else s.pathSpeed = g_d.K("path_speed_far", 100.f);
}

void StartAct(Unit& s, int mode, int act) {
    s.mode = mode; s.act = act; s.step = 0; s.busy = false; s.done = false; s.started = true; s.timer = 0.f;
    s.loop = mode == 0 || (mode == 2 && act >= 0xE && act <= 0x11);
    s.acts++;
    if (g_log) DLog("ak10 #%d (variant %d): act (%d, 0x%02X)", s.id, s.variant, mode, act);
}
void EndBusy(Unit& s) { s.busy = false; s.done = true; }

// GreenEye2 2026-11-29: the Green Eye's death, LP1 uAk10::actMode4 0x00781AC0:
//   act 0 (0x00781220): step 0: motion 0x6F (blend 20, attr 4), sBgm::fadeBgm(-1, 0, 30, 1), foot shapes 0x27..0x2E
//     off (0x00778F90: +0x87 = 0), busy; step 1: when the motion has ended, 0x00703000 -> act 0xE.
//   act 0xE / 0xF: the common Akrid ice carcass (0x00703250(25, 3500, 450, 2) / 0x007035B0(2)).
// LP2 has the same carcass code on every uCharacterBase: vtable +0x504 (slot 321, 0x009CA1D0: freeze, the T-ENG drop,
// thaw / shatter) and +0x508 (slot 322), called by LP2's Akrid from their mode-4 acts with LP1's very arguments (uAk08::
// vfunc_96 0x00A20B20: acts 0x16 / 0x17). So: act 0 is ported here, then LP2's carcass runs on the host as act 0x16 /
// 0x17 (LP2's own numbering; LP2 steps +0x1B and moves 0x16 -> 0x17 itself, we follow its fields).
using Carcass4_t = void(__fastcall*)(u8* self, void* edx, float a, float b, float c, float d);
using Carcass1_t = void(__fastcall*)(u8* self, void* edx, float a);
bool SafeCarcass(u8* u, int act) {
    Lp2LockSnap snap;
    __try {
        void** vt = *(void***)u;
        if (act == 0x16) ((Carcass4_t)vt[0x504 / 4])(u, nullptr, 25.f, 3500.f, 450.f, 2.f);
        else ((Carcass1_t)vt[0x508 / 4])(u, nullptr, 2.f);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_ak10.cpp SafeCarcass")) { return false; }
}
void FootShapesOff(u8* u) {   // LP1 0x00778F90: shapes 0x27..0x2E +0x87 = 0 -> LP2 hit list node +0x177
    u8* arr = nullptr; DWORD cnt = 0;
    if (!Rd(u + 0x10D4, &arr) || !Rd(u + 0x10E4, &cnt) || !arr || cnt > 256) return;
    for (int sh = 0x27; sh <= 0x2E && (DWORD)sh < cnt; sh++) {
        u8* node = nullptr;
        if (Rd(arr + 4 * sh, &node) && node) Wr<u8>(node + 0x177, 0);
    }
}
void StepDeath(Unit& s, float dt) {
    u8* u = s.unit;
    s.deathT += dt / 30.f;
    if (s.act == 0) {
        if (s.step == 0) {
            Play(s, 0x6F, 20.f, 0.f, 4);
            Defer(6, 30, 0, "ak10: LP1 death: sBgm::fadeBgm(-1, 0, 30, 1)");
            FootShapesOff(u);
            s.busy = true;
            s.step = 1;
        } else if (s.step == 1) {
            FootShapesOff(u);
            if (Finished(u) && s.deathT > 0.2f) { s.act = 0x16; s.step = 0; s.timer = 0.f; DLog("ak10 #%d: death motion 0x6F ended: ice carcass (LP2 slot 321)", s.id); }
        }
        return;
    }
    if (s.act == 0x16 || s.act == 0x17) {
        Wr<u8>(u + 0x19, 4); Wr<u8>(u + 0x1A, (u8)s.act); Wr<u8>(u + 0x1B, (u8)s.step);
        if (!SafeCarcass(u, s.act)) { DLog("ak10 #%d: carcass act 0x%02X faulted (caught)", s.id, s.act); return; }
        u8 m = 4, a = (u8)s.act, st = (u8)s.step;   // LP2 moves its own act / step on
        Rd(u + 0x19, &m); Rd(u + 0x1A, &a); Rd(u + 0x1B, &st);
        s.mode = m; s.act = a; s.step = st;
    }
}

void StepAct(Unit& s, float dt) {
    u8* u = s.unit;
    // (all of them: lunge delay, catwalk wait, path walk + end wait of 0x13 / 0x14, the 0x17 hold; script ops 0x21 / 0x22
    // were too until Flow4 2026-11-26 measured them at 30 fps frames: RunScript, script_frame_scale)
    // LP1's act timers count sPlanetMain +0x68, 60 fps frames (0.5 per update at 120 fps; measured in game\LP1m: the
    // lunge's 8-frame timer ran out after 16 updates, 4 motion frames), LP2's unit dt (+0x14) counts 30 fps frames
    // (0.25 at 120 fps). Timers ported from LP1 therefore run on dt x 2 (Akfix 2026-11-24: the lunge volume came 4
    // motion frames / 10 m late, the catwalk hit twice as late).
    // Hive4 round 2 (2026-12-02): measured in LP1h (120 fps, frida ak10_trace.py), +0x68 counts 30 per second: the
    // lunge's 8-frame delay ran from motion frame 39.2 / 39.5 to 47.5 / 48.2 (0.27-0.30 s), 0x15 / 0x16's 15-frame
    // wait 0.50 s, the 0x17 hold 6.0 s. Akfix's "16 updates" was on a 60-fps LP1 (= 0.27 s too); x2 made them 2x fast.
    // [consts] lp1_frame_scale: 1 now (2 = the old rule).
    const float dt60 = dt * g_d.K("lp1_frame_scale", 1.f);
    const float b20 = g_d.K("blend20", 20.f), b30 = g_d.K("blend30", 30.f), b15 = g_d.K("blend15", 15.f), b25 = g_d.K("blend25", 25.f);
    const float bt = g_d.K("blend_turn", 40.f);
    // Hive4 2026-12-02 (s223-EN04): the beam acts' +0x68 timers measured in real LP1 (LP1h, 120 updates / s, frida
    // work\tools\frida\ak10_trace.py): act 0x17's 180-frame hold 6.02 / 6.06 s, 0x14's 30-frame end wait 1.00 / 1.03 s:
    // 30 per second = LP2's dt, not dt x 2 (ours ran the beams twice as fast). [consts] beam_frame_scale (default 1).
    const float dtB = dt * g_d.K("beam_frame_scale", 1.f);
    switch (s.mode) {
    case 4:   // GreenEye2 2026-11-29: LP1 uAk10::actMode4 0x00781AC0 (death)
        StepDeath(s, dt);
        return;
    case 0:   // LP1 0x00773B00: act 0 = uAkrid's idle (vtable +0x528)
        if (s.step == 0) { Play(s, 0, b20, 0.f, 0); s.step = 1; }
        s.done = true;
        return;
    case 1:
        switch (s.act) {
        case 0:   // 0x00775BA0: motion 0x30 (stomp), each event bit 0: attack shell at joint 3 + shake
            if (s.step == 0) { Play(s, 0x30, b20, 0.f, 4); s.busy = true; s.step = 1; }
            else if (s.step == 1 && Finished(u)) { EndBusy(s); s.step = 2; }
            if (s.evNew & 1) { Stomp(s, 3); Se(s, 0x4000069); }
            return;
        case 1:   // 0x00773B70: motion 0x31 once
            if (s.step == 0) { Play(s, 0x31, b20, 0.f, 4); s.busy = true; s.step = 1; }
            else if (s.step == 1 && Finished(u)) { EndBusy(s); s.step = 2; }
            return;
        case 4:   // 0x00775D40: rear up 0x36, at frame > 59 on to 0x37; event bit 0: shell at joint 0 + shake
            if (s.step == 0) { Play(s, 0x36, b20, 0.f, 4); s.busy = true; s.step = 1; }
            else if (s.step == 1 && Frame0(u) > g_d.K("act4_switch_frame", 59.f)) { Play(s, 0x37, b25, 0.f, 4); s.step = 2; }
            else if (s.step == 2 && Finished(u)) { EndBusy(s); s.step = 3; }
            if (s.evNew & 1) { Stomp(s, 0); Se(s, 0x4000103); }
            return;
        case 0x13: case 0x14:   // 0x00776430: the head follows a path (LP1 aims shell 0x32 / mode 5 along it)
            switch (s.step) {
            case 0:
                Play(s, 0x38, b20, 0.f, 4);
                s.path = s.act == 0x13 ? &g_d.path13 : &g_d.path14;
                s.pathIdx = 0; s.pathAlong = 0.f; s.pathSpeed = g_d.K("blend25", 25.f);
                if (s.path->size() < 2) s.path = nullptr;
                if (s.path) { PathSeg(s); for (int i = 0; i < 3; i++) s.aim[i] = (*s.path)[0][i]; }
                s.busy = true; s.step = 1;
                return;
            case 1:
                if (Finished(u)) {
                    Play(s, 0x39, b30, 0.f, 4);
                    Shell(s, s.act == 0x13 ? "beam 0x32 mode 5 (path 0x00CA6970)" : "beam 0x32 mode 5 (path 0x00CA6A00)", s.aim); Se(s, 0x200004A);
                    Lp1Ak10FxMuzzle(u); Lp1Ak10FxBeam(u, 5, s.aim); s.beamMode = 5; s.beamT = s.beamArm = 0.f;   // Hive4 (s223-EN04): spawnBeam(5)
                    s.step = s.path ? 2 : 5;
                }
                return;
            case 2:
                s.pathAlong += dtB * s.pathSpeed;   // LP1 0x00776430: speed x +0x68 (Hive4: 30 per s, see dtB)
                while (s.pathAlong > s.pathSeg) {
                    s.pathAlong -= s.pathSeg;
                    s.pathIdx++;
                    if (s.pathIdx + 1 >= (int)s.path->size()) { s.step = 3; s.pathIdx = (int)s.path->size() - 2; s.pathAlong = s.pathSeg; break; }
                    PathSeg(s);
                }
                PathPoint(s);
                if (s.beamMode >= 0) { Lp1Ak10FxBeam(u, s.beamMode, s.aim); BeamHits(s); }   // Hive4: the shell follows +0x2BB0
                if (Finished(u)) Play(s, 0x39, 0.f, 0.f, 4);   // LP1 re-requests 0x39 every frame (0x00776100)
                return;
            case 3: s.timer = g_d.K("blend30", 30.f); s.step = 4; // fall through
            case 4:
                s.timer -= dtB;
                if (s.beamMode >= 0) { Lp1Ak10FxBeam(u, s.beamMode, s.aim); BeamHits(s); }   // Hive4
                if (Finished(u)) Play(s, 0x39, 0.f, 0.f, 4);
                if (s.timer <= 0.f) s.step = 5;
                return;
            case 5: Play(s, 0x3A, b15, 0.f, 4); s.step = 6; if (s.beamMode >= 0) { Lp1Ak10FxBeamEnd(u); s.beamMode = -1; } return;   // Hive4: aimHead stops: keep bit 1 off
            case 6: if (Finished(u)) { Play(s, 0, b20, 0.f, 0); EndBusy(s); s.step = 7; } return;
            }
            return;
        case 0x15: case 0x16:   // 0x00780550: idle while LP1's shells / effects hit fixed points (s223 cliff)
            switch (s.step) {
            case 0: Play(s, 0, b20, 0.f, 0); s.busy = true; s.step = 1; s.timer = 0.f; return;
            case 1: s.timer += dt; if (s.timer >= b20) s.step = 2; return;   // LP1 waits for the blend (+0x348) to end
            case 2: {   // two short volumes (0x00CA4248, kind 0xB); the effects 0x4F / 0x49 (0x00776A10) are not ported
                auto P = [&](DWORD x, DWORD y, DWORD z, float* o) { o[0] = g_d.P(x); o[1] = g_d.P(y); o[2] = g_d.P(z); };
                float a[3], b[3];
                if (s.act == 0x15) {
                    P(0x00B7C50C, 0x00B7C508, 0x00B7C504, a); P(0x00B7C50C, 0x00B7C508, 0x00B7C4E0, b); Attack(s, "0x15 a", 0x00CA4248, a, b, 0xB, 0);
                    P(0x00B7C4D4, 0x00B7C4DC, 0x00B7C4D8, a); P(0x00B7C4D4, 0x00B7C4DC, 0x00B7C4D0, b); Attack(s, "0x15 b", 0x00CA4248, a, b, 0xB, 0);
                } else {
                    P(0x00B7C4F8, 0x00B7C4F4, 0x00B7C500, a); P(0x00B7C4FC, 0x00B7C4F4, 0x00B7C500, b); Attack(s, "0x16 a", 0x00CA4248, a, b, 0xB, 0);
                    P(0x00B7C4E8, 0x00B7C4E4, 0x00B7C4F0, a); P(0x00B7C4EC, 0x00B7C4E4, 0x00B7C4F0, b); Attack(s, "0x16 b", 0x00CA4248, a, b, 0xB, 1);
                }
                s.step = 3;
                return;
            }
            case 3: s.step = 4; return;
            case 4: s.timer = b15; s.step = 5; return;
            case 5: s.timer -= dt60; if (s.timer <= 0.f) s.step = 6; return;
            case 6: {   // the walkway hit: one long volume (0x00CA42C8, kind 0xD) along the catwalk you climb
                float a[3], b[3];
                if (s.act == 0x15) { a[0] = b[0] = g_d.P(0x00B7C50C); a[1] = b[1] = g_d.P(0x00B7C508); a[2] = g_d.P(0x00B7C4B4); b[2] = g_d.P(0x00B7C4B0); }
                else { a[0] = g_d.P(0x00B7C4BC); b[0] = g_d.P(0x00B7C4B8); a[1] = b[1] = g_d.P(0x00B7C4F4); a[2] = b[2] = g_d.P(0x00B7C500); }
                Attack(s, s.act == 0x15 ? "0x15 walkway" : "0x16 walkway", 0x00CA42C8, a, b, 0xD, 0);
                EndBusy(s); s.step = 7;
                return;
            }
            }
            return;
        case 0x17:   // 0x00778160: 0x38, then 0x39 aiming 2 m ahead (shell 0x32 mode 4) for 180 frames, then 0x3A
            switch (s.step) {
            case 0: Play(s, 0x38, b30, 0.f, 4); s.busy = true; s.step = 1; return;
            case 1:
                if (Finished(u)) {
                    Play(s, 0x39, b30, 0.f, 4); Shell(s, "beam 0x32 mode 4", nullptr); Se(s, 0x200004A); s.timer = g_d.K("act17_hold", 180.f); s.step = 2;
                    // Hive4 2026-12-02 (s223-EN04): LP1 aims at the unit's matrix x (0, 200, 5000) (0x0074A1B0), then spawnBeam(4)
                    Beam17Aim(s, -1.f);
                    Lp1Ak10FxMuzzle(u); Lp1Ak10FxBeam(u, 4, s.aim); s.beamMode = 4; s.beamT = s.beamArm = 0.f;
                }
                return;
            case 2:
                if (s.timer <= 0.f) {
                    Play(s, 0x3A, b30, 0.f, 4); s.step = 3;
                    if (s.beamMode >= 0) { Lp1Ak10FxBeamEnd(u); s.beamMode = -1; }   // Hive4: aimHead stops
                    return;
                }
                s.timer -= dtB;   // LP1 0x00778160: the 180-frame hold counts +0x68 (Hive4: 30 per s, see dtB)
                if (s.timer < 0.f) s.timer = 0.f;
                Beam17Aim(s, 1.f - s.timer / g_d.K("act17_hold", 180.f));   // Hive4: the sweep (LP1 step 2)
                if (s.beamMode >= 0) { Lp1Ak10FxBeam(u, s.beamMode, s.aim); BeamHits(s); }
                if (Finished(u)) Play(s, 0x39, 0.f, 0.f, 4);
                return;
            case 3: if (Finished(u)) { Play(s, 0, b30, 0.f, 0); EndBusy(s); s.step = 4; } return;
            }
            return;
        case 0x18:   // 0x007785B0: the lunge (0x31 from frame 39, no blend); 8 frames in: attack shell at joint 9
            if (s.step == 0) {
                Play(s, 0x31, 0.f, g_d.K("act18_start", 39.f), 4); s.busy = true; s.timer = g_d.K("attack_delay", 8.f); s.step = 1;
                s.stagTimer = g_d.K("lunge_stagger_frame", 11.5f);   // Tough4: LP1 0.38 s into the act (Hive4: 11.5 frames at 30 / s, was 23 at 60)
            }
            else if (s.step == 1) {
                s.timer -= dt60;
                if (s.timer <= 0.f) { Lunge(s); s.step = 2; s.stagNear = 2; }
            }
            // Hive4 round 2: LP1h free-running staggers you 20 / 22.5 m beside at the volume's frame (0.29 s): a near ring
            // one update after the lethal volume (so the lethal one is never the "same owner's next volume" LP2 ignores)
            if (s.stagNear > 0 && --s.stagNear == 0) LungeStagger(s, g_d.K("lunge_stagger_near_radius", 2800.f));
            if (s.stagTimer >= 0.f && s.step >= 1) {   // Tough4: LP1's stagger ring
                s.stagTimer -= dt60;
                if (s.stagTimer <= 0.f && s.step >= 2) { s.stagTimer = -1.f; LungeStagger(s); }
            }
            if (s.step >= 1 && Finished(u)) { EndBusy(s); s.step = 3; }
            return;
        default:
            if (s.step == 0) { DLog("ak10 #%d: act (1, 0x%02X) not ported: idle", s.id, s.act); Play(s, 0, b20, 0.f, 0); s.step = 1; }
            s.done = true;
            return;
        }
    case 2: {
        auto turn = [&](unsigned mot, int angle) {   // 0x007824D0: a turn motion, then the body turns by angle (0x1000 = 360)
            if (s.step == 0) { Play(s, mot, bt, (mot == 0xB || mot == 0xC) ? 1.f : 0.f, 4); s.busy = true; s.step = 3; }
            else if (s.step == 3 && Finished(u)) s.step = 4;
            else if (s.step == 4) {
                // Hive4 2026-12-02 (s223-EN07): LP1 step 4 turns the root (0x007007D0), re-poses joint 0 by the opposite
                // turn (0x005C20C0 / 0x005C2200 = LP2 0x004E8610 / 0x004E8750: local = local x Ry((0x1000 - angle)
                // x 2pi / 4096), all four rows) so the body stays where the turn motion left it, then idle with a
                // 20-frame blend from that pose. [LP1Test] Ak10TurnBlend=0 = the old switch (no re-pose, blend 0).
                const float before = YawOf(u);
                SetYaw(u, before + (float)angle * (2.f * kPi / 4096.f));
                if (g_turnBlend) {
                    float w0[3] = {}, w1[3] = {};
                    JointPos(u, 0, w0);
                    bool ok = RePoseJoint0(u, (float)angle * (2.f * kPi / 4096.f));
                    Play(s, 0, b20, 0.f, 0);   // LP1 FUN_005DC390(0, 0, 20.0, 0, speed, 0)
                    JointPos(u, 0, w1);
                    s.turnCheck = 2;   // log joint 0's world position after the next two updates (continuity)
                    memcpy(s.turnW0, w0, sizeof(w0));
                    if (g_log) DLog("ak10 #%d: turn 0x%03X done: yaw %.1f -> %.1f, joint 0 re-posed %s, idle blend %.0f; joint 0 world (%.0f, %.0f, %.0f)",
                                    s.id, angle & 0xFFFF, before * 180.f / kPi, YawOf(u) * 180.f / kPi, ok ? "ok" : "FAILED", b20, w0[0], w0[1], w0[2]);
                } else {
                    Play(s, 0, 0.f, 0.f, 0);   // the old switch (Ak10 2026-11-03)
                }
                EndBusy(s); s.step = 5;
            }
        };
        switch (s.act) {
        case 4: turn(0x12, 0x400); return;
        case 5: turn(0x11, 0xC00); return;
        case 0xA: turn(0xC, 0x400); return;
        case 0xB: turn(0xB, 0xC00); return;
        case 0xE: case 0xF:   // 0x00782C20: walk (motion 1, root motion), until the next request
            if (s.step == 0) { Play(s, 1, b20, 0.f, 0); s.step = 1; }
            s.done = true;
            return;
        case 0x10: case 0x11:   // 0x00782B60: back away (motion 3)
            if (s.step == 0) { Play(s, 3, b20, 0.f, 0); s.step = 1; }
            s.done = true;
            return;
        case 0x18:   // 0x00782A60: motion 0xB from frame 1, free after frame 38
            if (s.step == 0) { Play(s, 0xB, bt, 1.f, 4); s.busy = true; s.step = 1; }
            else if (s.step == 1 && Frame0(u) > g_d.K("act18_free_frame", 38.f)) { EndBusy(s); s.step = 2; }
            return;
        default:
            if (s.step == 0) { DLog("ak10 #%d: act (2, 0x%02X) not ported: idle", s.id, s.act); Play(s, 0, b20, 0.f, 0); s.step = 1; }
            s.done = true;
            return;
        }
    }
    default:
        if (s.step == 0) { DLog("ak10 #%d: act (%d, 0x%02X) not ported: idle", s.id, s.mode, s.act); Play(s, 0, b20, 0.f, 0); s.step = 1; }
        s.done = true;
        return;
    }
}

// ---------------------------------------------------------------- brain (cThinkEmAk10 + cThinkScript)
bool Cond(Unit& s, DWORD c, DWORD p, DWORD q) {
    float pos[3] = {};
    Rd(s.unit + 0x30, &pos[0]); Rd(s.unit + 0x34, &pos[1]); Rd(s.unit + 0x38, &pos[2]);
    switch (c) {
    case 6: {   // 0x006E8C40: index of the root circle the unit is in == p
        for (size_t i = 0; i < g_d.root.size(); i++) {
            const auto& r = g_d.root[i];
            if (r.size() < 4) continue;
            float dx = r[0] - pos[0], dy = r[1] - pos[1], dz = r[2] - pos[2];
            if (sqrtf(dx * dx + dy * dy + dz * dz) <= r[3]) return (DWORD)i == p;
        }
        return false;
    }
    case 0x1D: return Bit(g_w13.load(), 10);                 // mission [5] 0x200000 = 13/10
    case 0x1E: return (float)(int)p < pos[2];                // 0x006E7FE0
    case 0x1F: return (float)(int)p < pos[0];                // 0x006E8010
    case 0x2A: return (DWORD)s.variant == (p & 0xFF);        // unit +0xB88 (LP1 type id variant byte)
    case 0x4000000B: return Bit(g_w11.load(), p);            // 0x006FD540(3, p): mission [3] (KIND 11) bit p
    case 0x4000000C: return Bit(g_w13.load(), p);            // mission [5] (KIND 13)
    case 0x70000001: return true;
    case 0x70000000: return false;
    case 0x70000003: case 0x70000004: case 0x70000005: case 0x70000006: case 0x70000007: case 0x70000008: {
        if (p >= 16) return false;
        int v = (int)lroundf(s.reg[p]), w = (int)q;
        switch (c) {   // 0x006CF080.. (0x70000004 = 0x006CF0D0: !=)
        case 0x70000003: return v == w;
        case 0x70000004: return v != w;
        case 0x70000005: return v > w;
        case 0x70000006: return v >= w;
        case 0x70000007: return v < w;
        default: return v <= w;
        }
    }
    }
    DLog("ak10 #%d: condition 0x%X %u not ported: false", s.id, c, p);
    return false;
}
void Request(Unit& s, DWORD code, bool wait) {
    s.req = true; s.reqMode = (int)(code & 0xFF); s.reqAct = (int)((code >> 8) & 0xFF);
    if (wait) s.waitAct = true;
}
void SetScript(Unit& s, int no) {
    s.script = no;
    s.st.clear();
    DWORD a = (no >= 0 && no < 16) ? g_d.table[no] : 0;
    auto it = g_d.funcs.find(a);
    if (it != g_d.funcs.end()) s.st.push_back({&it->second, 0});
    if (g_log) DLog("ak10 #%d: script %d (0x%08X)%s", s.id, no, a, s.st.empty() ? " MISSING" : "");
}
// returns true = yield (the script waits for the next update)
bool Command(Unit& s, DWORD cmd, DWORD arg) {
    u8* u = s.unit;
    switch (cmd) {
    case 0:   // 0x006E80C0: register 0 = arg (the script number), 1..3 = 0, idle request; the next update runs it
        s.reg[0] = (float)arg; s.reg[1] = s.reg[2] = s.reg[3] = 0.f;
        Request(s, 0, false);
        s.st.clear();
        s.script = -2 - (int)arg;   // switch at the next update
        return true;
    case 0xA: case 0xB: case 0xC: {   // 0x006E8260 / 82D0 / 8340: x (and z), rotation (0, 0, 0, 1)
        const float* p = cmd == 0xA ? g_d.cmdA : cmd == 0xB ? g_d.cmdB : g_d.cmdC;
        Wr(u + 0x30, p[0]);
        if (!std::isnan(p[1])) Wr(u + 0x38, p[1]);
        SetYaw(u, 0.f);
        float q[3] = {}; Rd(u + 0x30, &q[0]); Rd(u + 0x34, &q[1]); Rd(u + 0x38, &q[2]);
        DLog("ak10 #%d: cmd 0x%X: placed at (%.0f, %.0f, %.0f), facing +z", s.id, cmd, q[0], q[1], q[2]);
        return false;
    }
    case 0xE: Defer(1, 13, 13, "ak10: uAk10's attack done (LP1 cThinkEmAk10 cmd 0xE 0x006E83B0)"); return false;
    case 0xF: Defer(2, 7, 0, "ak10: LP1 cThinkEmAk10 cmd 0xF (0x006E8400): playBgm(-1, 7)"); return false;
    // End0 2026-11-08: 0x006E8440 is an inlined sPlanetMain::requestMissionClear (+0x2B2 is the clear request counter that
    // cInfoGame::checkMissionClear 0x009A42E0 turns into mission [7] 0x1). It is what ends Mission 0 in LP1: script 12
    // (after 11/5) walks Green Eye up to the hall behind the VS gate (z >= -50810), lunges (ACTW 1802), then cmd 0x10.
    // Real LP1 (game\LP1u): the clear came 37 s after 13/26, then d22x02. [LP1Test] Ak10Clear=0 = only log it (old).
    case 0x10:
        if (g_clear) Defer(5, s.id, 0, "");
        else DLog("ak10 #%d: cmd 0x10 (0x006E8440: requestMissionClear) ignored ([LP1Test] Ak10Clear=0)", s.id);
        return false;
    case 0x6000002B: Defer(1, 13, (int)(arg & 31), "ak10: think cmd 0x6000002B"); return false;
    case 0x6000002A: Defer(1, 11, (int)(arg & 31), "ak10: think cmd 0x6000002A"); return false;
    case 0x6000002C: Defer(1, 14, (int)(arg & 31), "ak10: think cmd 0x6000002C"); return false;
    }
    DLog("ak10 #%d: cmd 0x%X %u not ported (logged)", s.id, cmd, arg);
    return false;
}

void RunScript(Unit& s, float dt) {
    if (s.script < -1) SetScript(s, -2 - s.script);
    if (s.waitAct) {
        if (s.req || s.busy) return;
        s.waitAct = false;
    }
    if (s.waitf > 0) { s.waitf--; return; }
    for (int guard = 0; guard < 256; guard++) {
        if (s.st.empty()) return;
        Frame& fr = s.st.back();
        if (fr.pc < 0 || fr.pc >= (int)fr.f->ins.size()) { s.st.pop_back(); continue; }
        const Ins& in = fr.f->ins[fr.pc];
        s.ops++;
        switch (in.op) {
        case 0: case 0x14:   // END / RESTART: the script runs again from its top (0x006CE940)
            s.st.resize(1); s.st[0].pc = 0;
            return;
        case 1: case 2: {    // IF / IFNOT
            bool c = Cond(s, in.a[0], in.a[1], in.a[2]);
            if (in.op == 2) c = !c;
            fr.pc = c ? fr.pc + 1 : (in.end >= 0 ? in.end + 1 : fr.pc + 1);
            break;
        }
        case 3:              // ELSE reached from the true branch: skip to ENDIF
            fr.pc = in.end >= 0 ? in.end + 1 : fr.pc + 1;
            break;
        case 4: fr.pc++; break;   // ENDIF
        case 5: case 6: {    // WHILE / UNTIL
            bool c = Cond(s, in.a[0], in.a[1], in.a[2]);
            if (in.op == 6) c = !c;
            fr.pc = c ? fr.pc + 1 : (in.end >= 0 ? in.end + 1 : fr.pc + 1);
            break;
        }
        case 7: fr.pc = in.open >= 0 ? in.open : fr.pc + 1; break;   // WEND
        case 8: case 0x13:   // WAITF n
            fr.pc++;
            s.waitf = in.a[0] > 0 ? (int)in.a[0] - 1 : 0;
            return;
        case 9: fr.pc++; Request(s, in.a[0], false); return;    // ACT
        case 0xA: fr.pc++; Request(s, in.a[0], true); return;   // ACTW
        case 0xB: {
            fr.pc++;
            if (Command(s, in.a[0], in.a[1])) return;
            break;
        }
        case 0xD: {          // CALL
            fr.pc++;
            auto it = g_d.funcs.find(in.a[0]);
            if (it == g_d.funcs.end() || s.st.size() >= 10) { DLog("ak10 #%d: CALL 0x%08X missing", s.id, in.a[0]); break; }
            s.st.push_back({&it->second, 0});
            break;
        }
        case 0xE: s.st.pop_back(); break;   // RET
        case 0x15: if (in.a[0] < 16) s.reg[in.a[0]] = (float)(int)in.a[1]; fr.pc++; break;
        case 0x17: if (in.a[0] < 16) s.reg[in.a[0]] += (float)(int)in.a[1]; fr.pc++; break;
        case 0x18: if (in.a[0] < 16) s.reg[in.a[0]] -= (float)(int)in.a[1]; fr.pc++; break;
        // Flow4 2026-11-26: the script's register timers (REG+DT / REG-DT) count 30 fps frames in LP1: variant 0's
        // REG 4 = 60 ran out 1.98 s after the lunge (game\LP1r), not 1.0 s; group 100's 150-frame wait 5 s. Act timers
        // stay on lp1_frame_scale (Akfix's frame-step measurement). json const script_frame_scale (default 1).
        case 0x21: if (in.a[0] < 16) s.reg[in.a[0]] += (float)(int)in.a[1] * dt * g_d.K("script_frame_scale", 1.f); fr.pc++; break;
        case 0x22:
            if (in.a[0] < 16) { s.reg[in.a[0]] -= (float)(int)in.a[1] * dt * g_d.K("script_frame_scale", 1.f); if (s.reg[in.a[0]] < 0.f) s.reg[in.a[0]] = 0.f; }
            fr.pc++;
            break;
        case 0xC: case 0x1D: fr.pc++; break;
        default:
            DLog("ak10 #%d: script op 0x%X at 0x%08X not ported: skipped", s.id, in.op, in.addr);
            fr.pc++;
            break;
        }
    }
}

void Armour(Unit& s);
void Step(Unit& s) {
    u8* u = s.unit;
    // position trace (Ak10Trace=1): every 15 steps
    if (g_trace && (s.ops == 0 || (g_steps % 15) == 0)) {
        float p[3] = {};
        Rd(u + 0x30, &p[0]); Rd(u + 0x34, &p[1]); Rd(u + 0x38, &p[2]);
        unsigned short mot = 0; float fr = 0.f;
        Rd(u + 0x2A4, &mot); Rd(u + 0x2B8, &fr);
        DLog("ak10 #%d trace: pos (%.0f, %.0f, %.0f) yaw %.0f motion 0x%02X frame %.1f act (%d, 0x%02X) step %d", s.id, p[0], p[1], p[2],
             YawOf(u) * 180.f / kPi, mot, fr, s.mode, s.act, s.step);
    }
    float dt = 1.f;
    Rd(u + 0x14, &dt);
    if (!(dt > 0.f) || dt > 4.f) dt = 1.f;
    if (!s.inited) {
        s.inited = true;
        s.since = Now();
        for (auto& r : g_d.recs) if (r.id == s.id) { s.variant = r.variant; s.group = r.group; }
        s.reg[0] = (float)g_d.start;
        SetScript(s, g_d.start);
        StartAct(s, 0, 0);
        s.done = true;
        Lp1Ak10BodyMake(u);   // Break3 2026-12-10: LP1 uAk10::setup's two Havok spheres (lp1_ak10_body.cpp)
    }
    // Flow4 2026-11-26 (s223-TI03): LP1's think runs its script only while the unit's act isn't busy (cThinkEnemy::vfunc_06
    // 0x006FDA30: slot 41 -> cThinkEmAk10::script only when unit +0xBEC bit 0x100 is clear, or think +0x20EC is set by
    // slot 47). So an ACT (no wait) on a busy act holds the script until that act ends: variant 0's lunge (1.34 s), then
    // ACT 0 + the 60-frame wait, then cmd 0xE = 13/13 (LP1 game\LP1r: 3.36 s after the spawn; ours ran on at once: 1.0 s).
    if (!s.dying && (!s.busy || g_d.K("think_runs_busy", 0.f) != 0.f)) RunScript(s, dt);   // GreenEye2: a dead think runs nothing
    if (s.dying) s.req = false;
    if (s.req && (!s.busy)) {
        bool same = s.reqMode == s.mode && s.reqAct == s.act && (s.loop || !s.done);
        if (!same) StartAct(s, s.reqMode, s.reqAct);
        s.req = false;
    }
    // mesh group draw mask (uModel +0x158 / +0x15C, one bit per model group): uAk20's set-up (0x00A826E0) hides groups
    // 7 / 8 / 10 (its own variants: +0x158 &= ~0x780, |= 0x200 for mUserWork_3 0); LP1's uAk10 draws every group
    // (7 = the head's glowing core, 8 = body plates, 10 = a weak point)
    // Tough5 2026-11-26: not every group: LP1's setup keeps 0x0403FFFF / 0xFFFFFC00 (broken sacs, shell-opening
    // frames, inner sacs and core hidden until their weak points break: lp1_tough.cpp Lp1ToughDrawMask)
    { unsigned m0 = 0xFFFFFFFFu, m1 = 0xFFFFFFFFu; Lp1ToughDrawMask(u, &m0, &m1); Wr<DWORD>(u + 0x158, m0); Wr<DWORD>(u + 0x15C, m1); }
    Armour(s);
    unsigned ev = Events0Raw(u);
    const unsigned evWas = s.evPrev;
    s.evNew = ev & ~s.evPrev;
    s.evPrev = ev;
    if (s.turnCheck > 0) {   // Hive4 2026-12-02 (s223-EN07): joint 0's world position after a turn's re-pose
        float w[3] = {};
        if (JointPos(u, 0, w) && g_log)
            DLog("ak10 #%d: after the turn (+%d update): joint 0 world (%.0f, %.0f, %.0f), %.1f cm from before the switch", s.id, 3 - s.turnCheck,
                 w[0], w[1], w[2], sqrtf((w[0] - s.turnW0[0]) * (w[0] - s.turnW0[0]) + (w[1] - s.turnW0[1]) * (w[1] - s.turnW0[1]) + (w[2] - s.turnW0[2]) * (w[2] - s.turnW0[2])));
        s.turnCheck--;
    }
    StepAct(s, dt);
    // Break3 2026-12-10 (s223-WC04): LP1 uAk10::vfunc_21 keyframes the two Havok spheres to this unit's joints every
    // update; the carcass switch (vfunc_327, our act 0x16) removes them
    if (s.dying && s.act >= 0x16) Lp1Ak10BodyDrop(true);
    else Lp1Ak10BodyKey(u);
    if (s.dying) { g_steps++; return; }   // GreenEye2: dead: no body contact / foot attacks; the carcass owns +0x19..+0x1B
    if (g_stage == "s223") BodyContact(s, dt * g_d.K("lp1_frame_scale", 1.f));
    FootShapes(s, ev, evWas);   // Crumble2 2026-11-26
    Wr<u8>(u + 0x19, (u8)s.mode); Wr<u8>(u + 0x1A, (u8)s.act); Wr<u8>(u + 0x1B, (u8)s.step);
    g_steps++;
}

// ---------------------------------------------------------------- patched slots
bool Ours(u8* self, Unit** out) {
    if (!g_active.load()) return false;
    AcquireSRWLockShared(&g_uLock);
    Unit* s = Find(self);
    ReleaseSRWLockShared(&g_uLock);
    if (out) *out = s;
    return s != nullptr;
}
// LP1 uAk10 slot 146 (0x00774390, called by the damage code 0x00717380 with the hit shape number): hit shapes
// 0x30..0x3B are its weak points (damage goes to the part 0..11, capped by the part's life), 0x3C / 0x3D take it too,
// every other shape returns 0 = no damage (armour). LP2's damage asks uAkrid slot 178 (0x00A83C60, thiscall (hit),
// RET 4) for the hit shape (index in the unit's hit list +0x10D0, 0x00F99140). We record it per hit and, in the
// unit's step, give back life lost to armour-only hits. [LP1Test] Ak10Armour=1.
using Slot178_t = int(__fastcall*)(u8* self, void* edx, void* hit);
Slot178_t g_orig178;
bool g_armour = true;
// GreenEye2 2026-11-29: [LP1Test] GreenEyeDeath: 1 (default) = LP1's death on LP1 stages other than s223, where the
// Green Eye is a boss fight; 0 = never; 2 = also on s223 (test). Design (Chris 2026-11-29): the Green Eye is NOT
// killable in Mission 0 (s223): its parts / halos / T-ENG drops stay, the core can be shot, life keeps the floor of 1.
// (LP1 itself could kill it there at stage 2, and nothing else would end Mission 0: its clear is the Green Eye's own
// script cmd 0x10, and no requestMissionClear caller handles a dead uAk10.) Door `mission ak10 death 0|1|2`.
int g_death = 1;
bool DeathHere() { return g_death == 2 || (g_death == 1 && g_stage != "s223"); }
long g_deaths = 0;
float LifeGet(u8* u) {
    __try { return ((float(__thiscall*)(u8*))0x009B6F80)(u); } __except (EXCEPTION_EXECUTE_HANDLER) { return -1.f; }
}
bool LifeSet(u8* u, float life) {   // life is stored XOR-ed: +0x18D8 = bits ^ *(*(0x01852850) + 0x1F58) (0x009B6F80)
    __try {
        DWORD key = *(DWORD*)(*(u8**)0x01852850 + 0x1F58);
        DWORD bits;
        memcpy(&bits, &life, 4);
        *(DWORD*)(u + 0x18D8) = bits ^ key;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int __fastcall hk178(u8* self, void* edx, void* hit) {
    int r = g_orig178(self, edx, hit);
    if (g_active.load() && Find(self)) Lp1AkSoundGreenEyeHit(self, hit);   // Sound14 2026-12-22: LP1's hit SEs
    if (g_active.load() && g_armour) {
        AcquireSRWLockShared(&g_uLock);
        Unit* s = Find(self);
        if (s && r >= 0) {
            if (r >= 0x30 && r <= 0x3D) InterlockedIncrement(&s->weakHits);
            else InterlockedIncrement(&s->armourHits);
        }
        ReleaseSRWLockShared(&g_uLock);
    }
    return r;
}
void Armour(Unit& s) {
    if (!g_armour) return;
    float life = LifeGet(s.unit);
    LONG weak = InterlockedExchange(&s.weakHits, 0), arm = InterlockedExchange(&s.armourHits, 0);
    if (InterlockedExchange(&s.coreHit, 0)) { LifeSet(s.unit, 0.5f); life = 0.5f; weak++; }   // GreenEye2 test: as a weak hit to 0.5
    s.weakTotal += weak; s.armourTotal += arm;
    if (life < 0.f) return;
    if (s.lifePrev >= 0.f && life < s.lifePrev && !weak && life > -1e6f) {
        s.absorbed += s.lifePrev - life;
        LifeSet(s.unit, s.lifePrev);   // armour: LP1 gives this hit no damage
        life = s.lifePrev;
    }
    // s223's scripts have no death for it (the event script deletes group 10; groups 100 / 110 outlive the stage) and
    // LP1 caps weak-point damage by each part's life (parts break, then take nothing): never let it die here
    // GreenEye2 2026-11-29: ... except as LP1 does. uAk10::damageFilter 0x00774390 lets hits on the core shapes 0x3C /
    // 0x3D through whole (they are on only at stage 2, all 12 parts broken); the parts hold 20800 of its 29800 life,
    // so in LP1 the Green Eye dies when the core takes the last 9000 (LP1's uCharacter death -> act mode 4,
    // uAk10::actMode4 0x00781AC0). Then: LP1's death (StepAct mode 4). Before stage 2, or with GreenEyeDeath=0: the
    // old floor of 1.
    if (life < 1.f && life > -1e6f && !s.dying) {
        Lp1GeState ge;
        if (DeathHere() && Lp1ToughGeState(s.unit, &ge) && ge.stage == 2) {
            LifeSet(s.unit, 0.f);
            life = 0.f;
            s.dying = true;
            s.deathT = 0.f;
            s.req = false;
            StartAct(s, 4, 0);
            g_deaths++;
            char t[160];
            _snprintf_s(t, _TRUNCATE, "ak10 #%d (group %d): life 0 at stage 2 (core): LP1's death (motion 0x6F, then the ice carcass)", s.id, s.group);
            Defer(0, 0, 0, t);
        } else {
            LifeSet(s.unit, 1.f);
            life = 1.f;
        }
    }
    if (s.dying && life > 0.f) LifeSet(s.unit, 0.f), life = 0.f;   // nothing heals it back (LP2's own regen, test pokes)
    s.lifePrev = life;
}

bool SafeStep(Unit* s) {
    __try { Step(*s); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void __fastcall hkAct(u8* self, void* edx, int slot) {
    if (g_active.load()) {
        // the unit table stays locked (shared) for the whole step: Scan() rewrites it under the exclusive lock
        AcquireSRWLockShared(&g_uLock);
        Unit* s = Find(self);
        if (s) {
            AcquireSRWLockShared(&g_dataLock);
            bool ok = !g_d.ok || SafeStep(s);
            ReleaseSRWLockShared(&g_dataLock);
            ReleaseSRWLockShared(&g_uLock);
            if (!ok) Defer(0, 0, 0, "ak10: fault in the act step (caught)");
            return;
        }
        ReleaseSRWLockShared(&g_uLock);
    }
    g_orig[slot](self, edx);
}
void __fastcall hk92(u8* self, void* edx) { hkAct(self, edx, 92); }
void __fastcall hk93(u8* self, void* edx) { hkAct(self, edx, 93); }
void __fastcall hk94(u8* self, void* edx) { hkAct(self, edx, 94); }
void __fastcall hk95(u8* self, void* edx) { hkAct(self, edx, 95); }
void __fastcall hk96(u8* self, void* edx) { hkAct(self, edx, 96); }
void __fastcall hk8(u8* self, void* edx) { (Ours(self, nullptr) ? (Slot_t)kBase8 : g_orig[8])(self, edx); }
void __fastcall hk13(u8* self, void* edx) { (Ours(self, nullptr) ? (Slot_t)kBase13 : g_orig[13])(self, edx); }
void __fastcall hk26(u8* self, void* edx) { (Ours(self, nullptr) ? (Slot_t)kBase26 : g_orig[26])(self, edx); }
// slot 53 = the per-frame update: uAk20's own (0x00A836E0) = timers + uAkrid::vfunc_53 + vtable +0xF0 + +0xE4
// (uCharacterBase::vfunc_57, the mode dispatch to slots 92..) + its shooting / target code. Ours: the same minus
// uAk20's own parts.
void __fastcall hk53(u8* self, void* edx) {
    if (!Ours(self, nullptr)) { g_orig[53](self, edx); return; }
    ((Slot_t)kBase53)(self, edx);
    ((Slot_t)(*(void***)self)[0xF0 / 4])(self, edx);
    ((Slot_t)(*(void***)self)[0xE4 / 4])(self, edx);
}

bool g_patched;
bool PatchVtable() {
    DWORD* vt = (DWORD*)kHostVt;
    for (auto& e : kExpect) {
        DWORD v = 0;
        if (!Rd(&vt[e[0]], &v) || v != e[1]) { Log("lp1 ak10: uAk20 vtable slot %lu is %08lX, expected %08lX: not patching (another exe?)", e[0], v, e[1]); return false; }
    }
    struct { int slot; void* fn; } p[] = {{178, (void*)hk178}, {8, (void*)hk8}, {13, (void*)hk13}, {26, (void*)hk26}, {53, (void*)hk53}, {92, (void*)hk92},
                                          {93, (void*)hk93}, {94, (void*)hk94}, {95, (void*)hk95}, {96, (void*)hk96}};
    DWORD old = 0;
    if (!VirtualProtect(&vt[8], (178 - 8 + 1) * 4, PAGE_READWRITE, &old)) { Log("lp1 ak10: VirtualProtect failed (%lu)", GetLastError()); return false; }
    for (auto& x : p) {
        if (x.slot == 178) g_orig178 = (Slot178_t)vt[x.slot];
        else g_orig[x.slot] = (Slot_t)vt[x.slot];
        vt[x.slot] = (DWORD)x.fn;
    }
    DWORD o2;
    VirtualProtect(&vt[8], (178 - 8 + 1) * 4, old, &o2);
    return true;
}

// ---------------------------------------------------------------- mission hook (game thread)
void AddLog(const std::string& s) {
    Lp1MissionLog("%s", s.c_str());
    g_lines.push_back(s);
    if (g_lines.size() > 200) g_lines.erase(g_lines.begin(), g_lines.begin() + 50);
}

bool SafeKill12(u8* u) {
    Lp2LockSnap lp2snap1045;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { ((Slot_t)(*(void***)u)[12])(u, nullptr); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap1045, "lp1_ak10.cpp:1045")) { return false; }
}

void Scan() {
    Unit fresh[4];
    int n = 0;
    EachOnLine(kLineChar, [&](u8* u) {
        DWORD t = 0, link = 0;
        if (!Rd(u + 0x1C, &t) || (t & 0xFFFF0000) != kHostClass || !Rd(u + 0x1170, &link) || (link >> 16) != 2 || !Alive(u)) return true;
        int id = (int)(link & 0xFFFF) - 1000;
        bool known = false;
        for (auto& r : g_d.recs) known |= r.id == id;
        if (known && n < 4) { fresh[n].unit = u; fresh[n].id = id; n++; }
        return true;
    });
    EachOnLine(kLineControl, [&](u8* c) {
        u8* chr = nullptr;
        if (!Rd(c + 0x40, &chr) || !chr) return true;
        for (int i = 0; i < n; i++) if (fresh[i].unit == chr) fresh[i].ctrl = c;
        return true;
    });
    AcquireSRWLockExclusive(&g_uLock);
    // keep the state of units we already run
    for (int i = 0; i < n; i++)
        for (auto& o : g_u)
            if (o.unit == fresh[i].unit && o.id == fresh[i].id) { u8* c = fresh[i].ctrl; fresh[i] = o; if (c) fresh[i].ctrl = c; break; }
    int before = g_count.load();
    for (int i = 0; i < 4; i++) g_u[i] = i < n ? fresh[i] : Unit();
    g_count = n;
    ReleaseSRWLockExclusive(&g_uLock);
    if (n == 0 && before > 0) Lp1Ak10BodyDrop(true);   // Break3: no uAk10 left (LP1: the last one's dtor)
    if (n != before) {
        char b[200];
        _snprintf_s(b, _TRUNCATE, "ak10: %d uAk10 unit(s) on the host uAk20 (records %s%s%s)", n, n > 0 ? std::to_string(g_u[0].id).c_str() : "-",
                    n > 1 ? (" " + std::to_string(g_u[1].id)).c_str() : "", n > 2 ? (" " + std::to_string(g_u[2].id)).c_str() : "");
        AddLog(b);
    }
    // group deleted (LP2 sAreaSet::deleteGroup 0x007D8EA0 -> 0x007D89E0 sets unit +0xCC4 0x800 | 0x2000000; the
    // brain's update (cThink::vfunc_08) would take it from there, and we paused it): remove the unit (vtable slot 12)
    for (int i = 0; i < n; i++) {
        Unit& s = g_u[i];
        DWORD fl = 0;
        if (!s.killed && Rd(s.unit + 0xCC4, &fl) && (fl & 0x800)) {
            s.killed = true;
            bool ok = SafeKill12(s.unit);
            Lp1Ak10BodyDrop(true);   // Break3: LP1's dtor (FUN_007748C0 -> FUN_0067F660) removes the spheres
            char b[160];
            _snprintf_s(b, _TRUNCATE, "ak10 #%d (group %d): deleted by the mission (LP1 kill group): unit removed %s", s.id, s.group, ok ? "(slot 12)" : "FAILED");
            g_pendingLog.push_back(b);
        }
    }
    // pause the host's LP2 brain (it would request uAk20's acts) once the unit is awake: the controller wakes a
    // sleeping unit through its brain when the group's mEnemySetFlag bit comes (a brainless sleeper never wakes)
    if (g_pause)
        for (int i = 0; i < n; i++) {
            Unit& s = g_u[i];
            if (!s.ctrl || Dormant(s.unit)) continue;
            void* t = nullptr;
            Rd(s.ctrl + 0x38, &t);
            if (t) { s.think = t; Wr<void*>(s.ctrl + 0x38, nullptr); }
        }
}

void OnLoad(const char* stage) {
    g_stage = stage ? stage : "";
    g_set1313 = false;
    AcquireSRWLockExclusive(&g_uLock);
    for (auto& u : g_u) u = Unit();
    g_count = 0;
    ReleaseSRWLockExclusive(&g_uLock);
    AcquireSRWLockExclusive(&g_dataLock);
    bool ok = g_on && LoadData(g_stage, g_d);
    std::string why = g_d.why;
    size_t nf = g_d.funcs.size();
    ReleaseSRWLockExclusive(&g_dataLock);
    g_active = ok && g_patched;
    if (g_on) AddLog(ok ? "ak10: " + g_stage + " brain data loaded (" + std::to_string(nf) + " script functions)" + (g_patched ? "" : "; host vtable NOT patched")
                        : "ak10: off for " + g_stage + ": " + why);
}

bool UnitLife(u8* u, float* life);
void DoStrike(const StrikeReq& r) {
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3] = {};
    if (!me || !Rd(me + 0x30, &p[0]) || !Rd(me + 0x34, &p[1]) || !Rd(me + 0x38, &p[2])) { g_strikeLast = "no player"; return; }
    u8* owner = g_count.load() > 0 ? g_u[0].unit : nullptr;
    if (!owner) { g_strikeLast = "no Green Eye host"; return; }
    const void* d = Lp2AttackData(r.data);
    if (!d) { g_strikeLast = "no data block"; return; }
    float at[3] = {p[0] + r.off[0], p[1] + r.off[1], p[2] + r.off[2]};
    float life = 0.f;
    UnitLife(me, &life);
    u8* sh = SpawnShellRaw(owner, at, at, d, r.kind, r.p7, r.radius);
    if (sh) g_attackSeq++;
    if (sh && r.data == 0x00CA4188) Lp1AkridKnockVolume(1.0);   // Foes 2026-12-02: as Attack()
    char b[240];
    _snprintf_s(b, _TRUNCATE, "ak10: test strike kind %d p7 %d radius %.0f data 0x%08lX at you + (%.0f, %.0f, %.0f): shell %p, your life %.0f",
                r.kind, r.p7, r.radius, r.data, r.off[0], r.off[1], r.off[2], sh, life);
    g_strikeLast = b;
    AddLog(b);
}

void WatchPlayer();
void OnFrame(const char*, double, float) {
    if (!g_active.load()) return;
    {
        std::deque<StrikeReq> q;
        { std::lock_guard<std::mutex> l(g_strikeLock); q.swap(g_strikes); }
        for (auto& r : q) DoStrike(r);
    }
    g_w11 = Lp1MissionWord(11);
    g_w13 = Lp1MissionWord(13);
    u8* me = (u8*)Lp1MissionPlayer();
    float p[3];
    if (me && Rd(me + 0x30, &p[0]) && Rd(me + 0x34, &p[1]) && Rd(me + 0x38, &p[2])) {
        for (int i = 0; i < 3; i++) g_playerPos[i] = p[i];
        g_playerOk = true;
    }
    Scan();
    {   // Crumble2 2026-11-26: the armed foot shapes (unit step) against the structures (lp1_break, game thread)
        std::deque<FootHit> q;
        { std::lock_guard<std::mutex> l(g_footLock); q.swap(g_footQ); }
        for (auto& h : q) {
            char w[128];
            _snprintf_s(w, _TRUNCATE, "the Green Eye #%d (LP1 hit shape 0x%02X, attack kind %d, entry %d: %lu)", h.id, h.shape, h.kind, h.entry, h.dmg);
            if (h.mask & 0x80000000u) Lp1BreakShape(h.a, h.b, h.r, (float)h.dmg, h.mask, h.key, w);
            VsFootHits(h);   // Foes3
            g_footTests++;
        }
    }
    for (auto& l : g_pendingLog) AddLog(l);
    g_pendingLog.clear();
    WatchPlayer();
    std::deque<Deferred> q;
    { std::lock_guard<std::mutex> l(g_qLock); q.swap(g_q); }
    for (auto& d : q) {
        switch (d.what) {
        case 0: AddLog(d.text); break;
        case 1:
            if (!Lp1MissionTest(d.a, d.b)) Lp1MissionFlag(d.a, d.b, 1, d.text.c_str());
            if (d.a == 13 && d.b == 13) g_set1313 = true;
            AddLog(d.text + " -> " + std::to_string(d.a) + "/" + std::to_string(d.b));
            break;
        case 2: { bool ok = Lp1MusicBgm(d.a); AddLog(d.text + (ok ? " (started)" : " (not one of this stage's tracks / voices off)")); break; }
        case 6: { bool ok = Lp1MusicFade(d.a / 30.f); AddLog(d.text + (ok ? " (faded)" : " (no LP1 track playing / voices off)")); break; }   // GreenEye2
        case 4: {
            char b[64];
            _snprintf_s(b, _TRUNCATE, "se %s %d", d.b ? "AK_COMMON_00" : "AK_1000", d.a);
            Lp1AudioCue(b);
            break;
        }
        case 5: {   // cThinkEmAk10 cmd 0x10 = LP1's requestMissionClear (End0 2026-11-08)
            char b[160];
            _snprintf_s(b, _TRUNCATE, "uAk10 #%d cmd 0x10 (LP1 0x006E8440, requestMissionClear)", d.a);
            Lp1MissionRequestClear(b);
            AddLog(std::string("ak10: ") + b + ": the mission ends here (LP1's Mission 0 end)");
            break;
        }
        case 3: {
            float amp[3] = {10.f, 24.f, 10.f};   // the s223 quake's own shake size (event op 0x17 "10 24 10")
            Lp1ExtraShake(amp, (unsigned)d.a, 0.9f, 4);
            Lp1ExtraVibration(4, 30000, 10000, (unsigned)d.a, 4);
            break;
        }
        }
    }
}

using GetLife_t = float(__thiscall*)(u8*);   // 0x009B6F80 (life is stored XOR-ed)
bool UnitLife(u8* u, float* life) {
    Lp2LockSnap lp2snap1200;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { *life = ((GetLife_t)0x009B6F80)(u); return true; } __except (Lp2LockFault(GetExceptionCode(), lp2snap1200, "lp1_ak10.cpp:1200")) { return false; }
}
bool PlayerState(float* life, int* mode, int* act) {
    u8* me = (u8*)Lp1MissionPlayer();
    if (!me) return false;
    Lp2LockSnap lp2snap1205;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        *life = ((GetLife_t)0x009B6F80)(me);
        *mode = me[0x19]; *act = me[0x1A];
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap1205, "lp1_ak10.cpp:1205")) { return false; }
}
long g_seenSeq;
double g_watchUntil;
float g_watchLife;
int g_watchMode = -1, g_watchAct = -1;
void WatchPlayer() {
    float life; int mode, act;
    if (!PlayerState(&life, &mode, &act)) return;
    double now = Now();
    long seq = g_attackSeq.load();
    if (seq != g_seenSeq) {
        g_seenSeq = seq;
        g_watchUntil = now + 3.0;
        g_watchLife = life; g_watchMode = mode; g_watchAct = act;
        char b[160];
        _snprintf_s(b, _TRUNCATE, "ak10: attack volume up; you: life %.0f, act (%d, 0x%02X)", life, mode, act);
        AddLog(b);
        return;
    }
    if (now > g_watchUntil) return;
    if (life != g_watchLife || mode != g_watchMode || act != g_watchAct) {
        char b[200];
        _snprintf_s(b, _TRUNCATE, "ak10: you after the attack: life %.0f -> %.0f, act (%d, 0x%02X) -> (%d, 0x%02X)", g_watchLife, life,
                    g_watchMode, g_watchAct, mode, act);
        AddLog(b);
        g_watchLife = life; g_watchMode = mode; g_watchAct = act;
    }
}

void OnUnload(const char*) {
    Lp1Ak10BodyDrop(false);   // Break3: the area's Havok world is gone by now
    g_active = false;
    AcquireSRWLockExclusive(&g_uLock);
    for (auto& u : g_u) u = Unit();
    g_count = 0;
    ReleaseSRWLockExclusive(&g_uLock);
}

const Lp1StageHook kHook = {"uAk10 (Ak10)", "s223", OnLoad, OnFrame, nullptr, OnUnload};

// LiveUnit 2026-11-30: forget the uAk10 units (and their controllers / paused brains) at the area exit, before LP2 frees
// them: OnUnload runs only in the next stage's first mission frame, and the door's strike reads g_u[0] at any time.
void AreaExit() {
    Lp1Ak10BodyDrop(true);   // Break3: before LP2 frees the area's Havok world
    if (!g_count.load()) return;
    OnUnload(nullptr);
}

}  // namespace

// Squad12 2026-12-02: the Green Eye's stomp / landing volume (LP1 data 0x00CA4188) count and where it was (unit thread)
bool Lp1Ak10LastStomp(unsigned* seq, float pos[3]) {
    if (seq) *seq = g_stompSeq.load();
    if (pos) { pos[0] = g_stompPos[0]; pos[1] = g_stompPos[1]; pos[2] = g_stompPos[2]; }
    return g_stompSeq.load() != 0;
}

// Crumble2 2026-11-26: is `data` one of our LP1 Green Eye attack data blocks (an LP2 shell's +0xD54)? Then *mask = its
// LP1 target word (LP1 +0x20 = LP2 +0x28): lp1_break gives a structure damage from it only with bit 31, as LP1.
bool Lp1Ak10DataMask(const void* data, unsigned* mask) {
    const unsigned char* p = (const unsigned char*)data;
    bool ours = p == g_bodyData;
    for (int i = 0; i < 8 && !ours; i++) ours = p == g_lp2Data[i];
    if (!ours) return false;
    if (mask) memcpy(mask, p + 0x28, 4);
    return true;
}

std::string Lp1Ak10Prefix(const std::string& stage, bool squadOn) {
    if (!g_on || stage.empty()) return "";
    for (int pass = 0; pass < 2; pass++) {
        std::string rel = std::string("lpc\\redirect_ak10") + ((squadOn && pass == 0) ? "" : "_nosquad") + "_" + stage + ".txt";
        if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end())).c_str()) != INVALID_FILE_ATTRIBUTES) {
            Log("lp1 ak10: %s goes in front of the %s tables (LP1's uAk10 on a uAk20 body)", rel.c_str(), stage.c_str());
            return rel;
        }
        if (!squadOn) break;
    }
    return "";
}

bool Lp1Ak10Active() { return g_active.load() && g_count.load() > 0; }
int Lp1Ak10Units(void** out, int max) {   // Hive4 2026-12-02
    if (!g_active.load()) return 0;
    int n = 0;
    AcquireSRWLockShared(&g_uLock);
    for (int i = 0; i < g_count.load() && i < 4 && n < max; i++) if (g_u[i].unit && !g_u[i].killed) out[n++] = g_u[i].unit;
    ReleaseSRWLockShared(&g_uLock);
    return n;
}

void Lp1Ak10Install() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Ak10", 1, ini.c_str()) != 0;
    g_log = GetPrivateProfileIntW(L"LP1Test", L"Ak10Log", 1, ini.c_str()) != 0;
    g_pause = GetPrivateProfileIntW(L"LP1Test", L"Ak10Pause", 1, ini.c_str()) != 0;
    g_trace = GetPrivateProfileIntW(L"LP1Test", L"Ak10Trace", 0, ini.c_str()) != 0;
    g_turnBlend = GetPrivateProfileIntW(L"LP1Test", L"Ak10TurnBlend", 1, ini.c_str()) != 0;   // Hive4 (s223-EN07)
    g_shells = GetPrivateProfileIntW(L"LP1Test", L"Ak10Shells", 1, ini.c_str()) != 0;
    g_contact = GetPrivateProfileIntW(L"LP1Test", L"Ak10Contact", 1, ini.c_str()) != 0;
    g_foot = GetPrivateProfileIntW(L"LP1Test", L"Ak10FootShapes", 1, ini.c_str()) != 0;   // Crumble2 2026-11-26
    g_vsFoot = GetPrivateProfileIntW(L"LP1Test", L"Ak10VsFootHits", 1, ini.c_str()) != 0;   // Foes3 2026-12-04
    {   // Tough3 2026-11-25: LP1's reach (half radius) for the body shapes and the catwalk hits
        wchar_t b[32];
        GetPrivateProfileStringW(L"LP1Test", L"Ak10ContactScale", L"0.5", b, 32, ini.c_str()); g_contactScale = (float)_wtof(b);
        GetPrivateProfileStringW(L"LP1Test", L"Ak10VolumeScale", L"0.5", b, 32, ini.c_str()); g_volumeScale = (float)_wtof(b);
    }
    BodyDataInit();
    BeamDataInit();   // Hive4 2026-12-02
    g_beamHits = GetPrivateProfileIntW(L"LP1Test", L"Ak10BeamHits", 1, ini.c_str()) != 0;
    g_armour = GetPrivateProfileIntW(L"LP1Test", L"Ak10Armour", 1, ini.c_str()) != 0;
    g_death = GetPrivateProfileIntW(L"LP1Test", L"GreenEyeDeath", 1, ini.c_str());   // GreenEye2 2026-11-29 (see DeathHere)
    g_se = GetPrivateProfileIntW(L"LP1Test", L"Ak10Se", 0, ini.c_str()) != 0;   // Hive4 2026-12-02: default 0 (effects, not SEs)
    g_clear = GetPrivateProfileIntW(L"LP1Test", L"Ak10Clear", 1, ini.c_str()) != 0;
    Lp1MissionAddHook(&kHook);
    Lp1Ak10FxInstall();   // Hive4 2026-12-02: stomp / rear / beam / foot effects + foot SE (lp1_ak10fx.cpp)
    AreaExitAddHook(&AreaExit, "lp1_ak10");   // LiveUnit 2026-11-30
    if (!g_on) { Log("lp1 ak10: off ([LP1Test] Ak10=0): s223 uses the timed 13/13 stand-in"); return; }
    g_patched = PatchVtable();
    Log("lp1 ak10: on (host uAk20 vtable %s; log %d, brain pause %d)", g_patched ? "patched: slots 8 13 26 53 92-96 178" : "NOT patched", g_log, g_pause);
}

namespace door {
Json Ak10Command(const std::vector<std::string>& args, const std::string&) {
    Json j = Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    j["patched"] = g_patched;
    j["active"] = g_active.load();
    j["stage"] = g_stage;
    j["steps"] = (double)g_steps.load();
    j["set_13_13"] = g_set1313;
    j["foot_tests"] = (double)g_footTests; j["vs_foot_hits"] = (double)g_vsFootHits;   // Foes3
    {   // Break3 2026-12-10: LP1's two Havok spheres (lp1_ak10_body.cpp)
        void* b[2] = {}; long made = 0, keys = 0;
        bool any = Lp1Ak10BodyState(b, &made, &keys);
        char t0[24], t1[24];
        _snprintf_s(t0, _TRUNCATE, "%p", b[0]); _snprintf_s(t1, _TRUNCATE, "%p", b[1]);
        Json sp = Json::Object();
        sp["live"] = any; sp["made"] = (double)made; sp["keys"] = (double)keys; sp["body0"] = std::string(t0); sp["body1"] = std::string(t1);
        for (int i = 0; i < 2; i++) {
            float p[3];
            if (!Lp1Ak10BodyPos(i, p)) continue;
            Json v = Json::Array();
            for (float x : p) v.push(Json((double)x));
            sp[i ? "pos1" : "pos0"] = v;
        }
        j["spheres"] = sp;
    }
    if (args.size() >= 2 && _stricmp(args[1].c_str(), "strike") == 0) {   // test only (see StrikeReq)
        StrikeReq r = {9, 0, -1.f, {0.f, 100.f, 0.f}, 0x00CA4288};
        if (args.size() > 2) r.kind = atoi(args[2].c_str());
        if (args.size() > 3) r.p7 = atoi(args[3].c_str());
        if (args.size() > 4) r.radius = (float)atof(args[4].c_str());
        for (int i = 0; i < 3; i++) if (args.size() > 5 + (size_t)i) r.off[i] = (float)atof(args[5 + i].c_str());
        if (args.size() > 8) r.data = HexOf(args[8]);
        { std::lock_guard<std::mutex> l(g_strikeLock); if (g_strikes.size() < 16) g_strikes.push_back(r); }
        j["queued"] = true;
        j["last"] = g_strikeLast;
        return j;
    }
    if (args.size() >= 2 && _stricmp(args[1].c_str(), "last") == 0) { j["last"] = g_strikeLast; }
    if (args.size() >= 3 && _stricmp(args[1].c_str(), "core") == 0) {   // GreenEye2 test: core <unit> = the core's last hit
        u8* u = (u8*)(uintptr_t)strtoul(args[2].c_str(), nullptr, 0);  // (life to 0.5 as a weak hit would leave it: Armour then
        AcquireSRWLockShared(&g_uLock);                                // runs LP1's death at stage 2, the floor of 1 before)
        Unit* s = Find(u);
        if (s) InterlockedExchange(&s->coreHit, 1);   // applied in the unit's own step (Armour): no race with other life writers
        ReleaseSRWLockShared(&g_uLock);
        j["core_hit"] = s != nullptr;
    }
    if (args.size() >= 2 && _stricmp(args[1].c_str(), "reach") == 0) {   // Tough3: reach <contact scale> <volume scale>
        if (args.size() > 2) g_contactScale = (float)atof(args[2].c_str());
        if (args.size() > 3) g_volumeScale = (float)atof(args[3].c_str());
    }
    j["contact_scale"] = g_contactScale; j["volume_scale"] = g_volumeScale;
    if (args.size() >= 3 && _stricmp(args[1].c_str(), "death") == 0) g_death = atoi(args[2].c_str());   // GreenEye2 test switch
    if (args.size() >= 2 && _stricmp(args[1].c_str(), "fx") == 0) return Ak10FxStatus();   // Hive4 2026-12-02 (lp1_ak10fx.cpp)
    j["deaths"] = (double)g_deaths; j["death_mode"] = (double)g_death; j["death_here"] = DeathHere();   // GreenEye2
    j["lunge_staggers"] = (double)g_staggers; j["hit_reactions"] = HitReactionsLp1() ? "LP1" : "LP2";   // Tough4
    {
        AcquireSRWLockShared(&g_dataLock);
        j["data"] = g_d.ok ? std::string("lpc\\s223\\ak10\\ak10_s223.json") : g_d.why;
        ReleaseSRWLockShared(&g_dataLock);
    }
    Json us = Json::Array();
    AcquireSRWLockShared(&g_uLock);
    for (int i = 0; i < g_count.load(); i++) {
        const Unit& s = g_u[i];
        Json e = Json::Object();
        char b[32];
        _snprintf_s(b, _TRUNCATE, "%p", s.unit); e["unit"] = b;
        e["record"] = s.id; e["group"] = s.group; e["variant"] = s.variant;
        e["awake"] = s.unit && !Dormant(s.unit);
        e["script"] = s.script;
        if (!s.st.empty() && s.st.back().pc < (int)s.st.back().f->ins.size()) {
            _snprintf_s(b, _TRUNCATE, "0x%08lX", s.st.back().f->ins[s.st.back().pc].addr); e["pc"] = b;
        }
        _snprintf_s(b, _TRUNCATE, "(%d, 0x%02X) step %d", s.mode, s.act, s.step); e["act"] = b;
        e["busy"] = s.busy; e["wait_act"] = s.waitAct; e["acts"] = s.acts; e["ops"] = s.ops;
        float p[3] = {};
        if (s.unit) { Rd(s.unit + 0x30, &p[0]); Rd(s.unit + 0x34, &p[1]); Rd(s.unit + 0x38, &p[2]); }
        Json pos = Json::Array(); for (float v : p) pos.push(v); e["pos"] = pos;
        e["yaw"] = s.unit ? YawOf(s.unit) * 180.f / kPi : 0.f;
        unsigned short mot = 0; float fr = 0.f; u8 st = 0;
        if (s.unit) { Rd(s.unit + 0x2A4, &mot); Rd(s.unit + 0x2B8, &fr); Rd(s.unit + 0x2A8, &st); }
        _snprintf_s(b, _TRUNCATE, "0x%02X frame %.1f state %u", mot, fr, st); e["motion"] = b;
        e["think_paused"] = s.think != nullptr;
        if (args.size() > 1 && _stricmp(args[1].c_str(), "joints") == 0 && s.unit) {   // world positions of LP1 joint ids
            Json js = Json::Object();
            for (int id : {0, 1, 3, 8, 9, 15, 17, 47, 49, 51, 52}) {
                float q[3] = {};
                if (JointPos(s.unit, id, q)) { Json v = Json::Array(); for (float x : q) v.push(x); js[std::to_string(id)] = v; }
            }
            e["joints"] = js;
        }
        float life = 0.f; int pm = 0, pa = 0;
        if (s.unit && UnitLife(s.unit, &life)) e["life"] = life;
        e["hits_weak"] = (double)s.weakTotal; e["hits_armour"] = (double)s.armourTotal; e["armour_absorbed"] = s.absorbed;
        e["dying"] = s.dying; e["death_t"] = s.deathT;   // GreenEye2 2026-11-29
        us.push(e);
    }
    ReleaseSRWLockShared(&g_uLock);
    j["units"] = us;
    if (args.size() > 1 && _stricmp(args[1].c_str(), "log") == 0) {
        Json l = Json::Array();
        for (auto& s : g_lines) l.push(s);
        j["log"] = l;
    }
    return j;
}
}  // namespace door
