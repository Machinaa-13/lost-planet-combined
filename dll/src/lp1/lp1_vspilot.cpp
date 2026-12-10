// Board2 2026-11-26: the pilot during the VS entry and LP1's parked VS pose, LP1 stages only (parity m01-PF20 / PF22).
// Real LP1 (game\LP1u, s223 bay uVs00, frame-stepped, work\scratch\board2\lp1_fr.json):
//   - E: human act 0x0D02 for one update, then human AND VS act 0x0E02 (LP1 uHuman mode 2 step 0x0E 0x00838CE0): the
//     human plays motion 0x872 (bank 8 = motion\hm\hmE0\hmE0, slot 0x72, 55 frames) picked by the VS (uVs00 slot 432
//     0x007CE980; uVs04 / uVs05 0x007ECAA0: 0x80D / 0x80E by side, 0x813), the VS its motion 0x74 at the same frame;
//     every update the human stands at the VS's origin with the VS's facing (the motion's hip track carries the climb:
//     (-79, 90, 175) -> (0, 239, 34) cm, up the front into the open cockpit), the hood closes over him (1.05 -> 1.58 s).
//   - 1.83 s: the switch (cThinkPlayer::rideVs 0x006ACFD0): human act 5 on line 14 at (0, 0, 0) = gone; VS 0x0105
//     (motion 0x75).
//   - parked: the VS shows its motion 0x74 at frame 0: gun arms held forward, the body leaning forward.
// Ours before: LP2 does the same steps (uHuman::vfunc_600 0x00C75100 = (0x22, 1), uVs00::vfunc_428 0x00B40640 picks
// 0x472 = Capcom's LP2 copy of LP1's 0x872 for LP2's skeleton and seat), but for uVs00 it never moves the human to the
// VS: he played the climb from where he stood (behind the VS), inside its body, so you never saw him. And LP2's vs00
// motions pose the VS LP2's way (bones 0 / 4 / 8 / 9 / 10 / 14: upright body, arms hanging at the sides).
// Here ([LP1Test] VsPilotLp1=1 / VsParkPoseLp1=1; data lp1-port\lp1_vsboard.py -> lpc\motion\lp1_vsride_hm.lmt /
// lp1_vspark_vs.lmt):
//   - LP1's motion lists go into motion bank 0xD (uModel +0xAD4[13]: humans use 0-9, A / B in some areas, Leader's
//     lp1_leadermot.cpp E on the squad leader; free on VSs; setter 0x00522370; only into an empty slot) of your
//     character and of each LP1 stage uVs00;
//   - uModel::playMotion 0x004F29B0 (thiscall(layer, motion, blend, start, speed, attr), RET 0x18): a human in act
//     mode 0x22 asking for a bank-4 ride motion we have (0x40D / 0x40E / 0x413 / 0x472 / 0x474) gets LP1's (0xD..), an
//     LP1 stage uVs00 asking for 0x074 / 0x075 gets LP1's 0xD74 / 0xD75 (frame, speed, attr unchanged);
//   - uHuman::vfunc_600 (RET): after LP2's step, a human playing our ride motion stands at its VS's origin with its yaw,
//     as LP1's 0x00838CE0 does; LP2's own switch hides him at the end (finishRideIn, (5, 0), line 15) as LP1 does.
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <cstdio>

bool Lp1UnitSfxPlayerSe(int slot, int req, const float* pos);   // lp1_unitsfx.cpp (Board3)

namespace {
typedef unsigned char u8;
typedef unsigned short u16;
constexpr uintptr_t kPlanetResource = 0x018D0CCC, kGetResource = 0x0049FE10, kSetMotionList = 0x00522370;
u8* const kDtiMotionList = (u8*)0x018E2F00;
constexpr int kBank = 0xD;
constexpr unsigned kVs00Type = 0x02000000;
const char* const kHmList = "lpc\\motion\\lp1_vsride_hm";
const char* const kVsList = "lpc\\motion\\lp1_vspark_vs";

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, const T& v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool RdN(const void* p, void* out, size_t n) {
    __try { memcpy(out, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WrN(void* p, const void* in, size_t n) {
    __try { memcpy(p, in, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int g_pilot = 1, g_park = 1, g_exit = 1;   // g_exit: Board3's get-off ([LP1Test] VsExitLp1)
std::atomic<void*> g_hmRes{nullptr}, g_vsRes{nullptr};   // our own references (getResource), kept for the session
bool g_triedLoad = false;
int g_swapsHm = 0, g_swapsVs = 0, g_placed = 0, g_installs = 0;

// slots of LP1's lists we carry (same slot numbers as LP2's bank 4 / bank 0)
bool HmSlot(unsigned i) { return i == 0x0D || i == 0x0E || i == 0x13 || i == 0x72 || i == 0x74; }
bool VsSlot(unsigned i) { return i == 0x74 || i == 0x75; }
// Board3: LP2's get-off motions (bank 0, uHuman::vfunc_602) -> LP1's (hm00_motion, in our bank 0xD)
int ExitSlot(unsigned i) { return i == 0x04 ? 0x10 : i == 0x05 ? 0x17 : i == 0x09 ? 0x15 : i == 0x0C ? 0x18 : -1; }
int g_swapsExit = 0;
float g_exitLift = 43.f;   // VsDetail: [LP1Test] VsExitLift (cm added to the pilot's height at the get-off jump)
int g_exitLifted = 0;
unsigned g_exitBlend = 0;

bool IsHuman(const u8* u) { u8 c = 0; return Rd(u + 0x1F, &c) && c == 1; }
bool IsLp1Vs00(const u8* u) {
    u8 c = 0; unsigned t = 0;
    return Rd(u + 0x1F, &c) && c == 2 && Rd(u + 0x1C, &t) && (t & 0xFFFF0000) == kVs00Type;
}
bool HasBank(const u8* model, void* res) {
    void* cur = nullptr;
    return res && Rd(model + 0xAD4 + 4 * kBank, &cur) && cur == res;
}

// VSs seen asking for 0x74 / 0x75 before their bank was in (stage set-up): fixed up on the game thread
std::atomic<u8*> g_pending[16];
void AddPending(u8* u) {
    for (auto& p : g_pending) if (p.load() == u) return;
    for (auto& p : g_pending) { u8* e = nullptr; if (p.compare_exchange_strong(e, u)) return; }
}

using PlayMotion_t = int(__fastcall*)(u8* self, void* edx, int layer, unsigned motion, unsigned blend, float start, float speed, unsigned attr);
PlayMotion_t oPlayMotion = nullptr;
int __fastcall hkPlayMotion(u8* self, void* edx, int layer, unsigned motion, unsigned blend, float start, float speed, unsigned attr) {
    if (layer == 0 && motion != 0xFFFF && self && Lp1TablesLoaded()) {
        unsigned bank = (motion >> 8) & 0xF, idx = motion & 0xFF;
        int ex = (g_exit && g_pilot && bank == 0) ? ExitSlot(idx) : -1;
        if (ex >= 0 && IsHuman(self)) {
            u8 mode = 0, step = 0;
            if (Rd(self + 0x19, &mode) && mode == 0x22 && Rd(self + 0x1A, &step) && step == 3 && HasBank(self, g_hmRes.load())) {
                motion = (unsigned)((kBank << 8) | ex);
                if (ex == 0x10) {
                    start = 6.f;   // LP1 0x008394A0 plays the jump from frame 6 (blend 5)
                    // VsDetail 2026-12-09 (parity m01-PF24): LP2's get-off joint (VS vtable +0x6C8, LP2's kneel pose)
                    // puts the pilot 199 cm above the VS root, LP1 242 (s104 uVs05: work\scratch\vsdetail\exit_ours_a.json
                    // vs board3\lp1_exit_s104b.json): lifted by the difference ([LP1Test] VsExitLift, cm)
                    float y = 0;
                    if (g_exitLift != 0.f && Rd(self + 0x34, &y)) { y += g_exitLift; Wr(self + 0x34, y); g_exitLifted++; }
                }
                g_swapsExit++;
                g_exitBlend = blend;
            }
        } else if (g_pilot && bank == 4 && HmSlot(idx) && IsHuman(self)) {
            u8 mode = 0;
            if (Rd(self + 0x19, &mode) && mode == 0x22) {
                if (HasBank(self, g_hmRes.load())) {
                    motion = (motion & ~0xF00u) | (kBank << 8);
                    g_swapsHm++;
                } else if (g_hmRes.load()) {
                    AddPending(self);   // an AI partner (or a human set up after us): bank + LP1's motion next frame
                }
            }
        } else if (g_park && bank == 0 && VsSlot(idx) && IsLp1Vs00(self)) {
            if (HasBank(self, g_vsRes.load())) {
                motion = (motion & ~0xF00u) | (kBank << 8);
                g_swapsVs++;
            } else {
                AddPending(self);
            }
        }
    }
    return oPlayMotion(self, edx, layer, motion, blend, start, speed, attr);
}

// LP1 0x00838CE0: every update of the climb the human stands at the VS's origin, facing as the VS does
using Step_t = void(__fastcall*)(u8* self, void* edx);
Step_t oStep600 = nullptr;
void __fastcall hkStep600(u8* self, void* edx) {
    oStep600(self, edx);
    if (!g_pilot || !self || !Lp1TablesLoaded()) return;
    u8 mode = 0, step = 0;
    u16 mot = 0;
    u8* vs = nullptr;
    if (!Rd(self + 0x19, &mode) || mode != 0x22 || !Rd(self + 0x1A, &step) || step != 1) return;
    if (!Rd(self + 0x2A4, &mot) || ((mot >> 8) & 0xF) != kBank) return;
    if (!Rd(self + 0x1790, &vs) || !vs) return;
    // LP2 already parents the human to the VS (uCoord mpParent +0x24 = VS, mParentNo +0x28 = 0xFF root) but leaves his
    // world position as the local one: he was drawn at twice the VS's coordinates, far outside the map.
    u8* parent = nullptr;
    if (Rd(self + 0x24, &parent) && parent == vs) {
        const float zero[3] = {0.f, 0.f, 0.f}, ident[4] = {0.f, 0.f, 0.f, 1.f};
        WrN(self + 0x30, zero, sizeof zero);
        WrN(self + 0x40, ident, sizeof ident);
        g_placed++;
        return;
    }
    float p[3], q[4];
    if (!RdN(vs + 0x30, p, sizeof p) || !RdN(vs + 0x40, q, sizeof q)) return;
    float n = q[1] * q[1] + q[3] * q[3];
    float yq[4] = {0.f, q[1], 0.f, q[3]};
    if (n > 1e-6f) { float s = 1.f / sqrtf(n); yq[1] *= s; yq[3] *= s; }
    WrN(self + 0x30, p, sizeof p);
    WrN(self + 0x40, yq, sizeof yq);
    g_placed++;   // logged from OnFrame (this step may run on a worker thread)
}

bool FileThere(const char* path) {
    std::wstring w = g_gameDir + L"\\nativePC\\" + std::wstring(path, path + strlen(path)) + L".lmt";
    return GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES;
}
void* LoadList(const char* path) {
    u8* mgr = nullptr;
    if (!Rd((void*)kPlanetResource, &mgr) || !mgr) return nullptr;
    if (!FileThere(path)) return nullptr;   // not converted into this copy
    using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
    Lp2LockSnap snap;
    __try { return ((GetResource_t)kGetResource)(mgr, nullptr, kDtiMotionList, path, 1); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_vspilot.cpp:LoadList")) { return nullptr; }
}
bool InstallBank(u8* model, void* res) {
    if (!res || HasBank(model, res)) return res != nullptr;
    void* cur = nullptr;
    if (!Rd(model + 0xAD4 + 4 * kBank, &cur) || cur) return false;   // someone else's list there: leave it (and LP2's motion)
    using Set_t = void(__fastcall*)(u8* self, void* edx, void* res, int bank);
    Lp2LockSnap snap;
    __try { ((Set_t)kSetMotionList)(model, nullptr, res, kBank); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_vspilot.cpp:InstallBank")) { return false; }
    g_installs++;
    return HasBank(model, res);
}

// ---- getting out (Board3 2026-11-28, [LP1Test] VsExitLp1=1, LP1 stages)
// LP2's get-off: cThinkPlVs (FUN_00942760: think button 4 + FUN_00F75140 "may ride off") -> FUN_009027F0: VS act
// (0x22, 5) (kneels, 0.9 s) and pilot (0x22, 4); cThinkPlayer::vfunc_63 0x00939A30 (thiscall, RET; "the ride-off may
// finish") then lets the think put the pilot at the VS's get-off joint (vtable +0x6C8) with its facing and request
// (0x22, 3) (uHuman::vfunc_602 0x00C4DB90: jump motion 4, in the air 5 with mSpd = facing x 5, land 0x0C / 9).
//   - LP1's FUN_009A4320 (the same check as LP2's 0x00F75140) refuses the get-off on s222 / s224, and on s223 when your
//     VS is a uVs00 (type 0) or type 0x50: Mission 0's bay VS can't be left (real LP1: no key gets you out; Board2).
//     Ours let you jump out and walk back into the bay. Hooked: same answers on LP1 stages for your own VS.
//   - vfunc_63 for a VS with +0x2398 (uVs04 / uVs05 / uVsf0, LP2's co-op ride wait) answers yes only when a co-op
//     partner holds a button (think mActObjFlag bit 13 + cPlayer +0x3C0 bit 0). Offline that never comes: s104's uVs05
//     stayed kneeling in (0x22, 5) with you hidden in (0x22, 4) for good (seen on LP2f). LP1 has no such wait: on LP1
//     stages we answer as LP2 does for a VS without the wait (VS act (1, 0x22, 5)).
constexpr int kGameModeOff = 0x256;   // sGameManager mGameMode (1 = online session)
int g_exitRefused = 0, g_exitWaitSkips = 0;
using MayRideOff_t = unsigned char(__stdcall*)(u8* vs);
MayRideOff_t oMayRideOff = nullptr;
bool Lp1RefusesRideOff(u8* vs) {   // LP1 FUN_009A4320 for your own VS
    std::string st = Lp1MissionStage();
    if (st == "s222" || st == "s224") return true;
    if (st != "s223") return false;
    u8 cat = 0, type = 0;
    if (!Rd(vs + 0x1F, &cat) || cat != 2 || !Rd(vs + 0x1E, &type)) return false;
    return type == 0x00 || type == 0x50;
}
unsigned char __stdcall hkMayRideOff(u8* vs) {
    unsigned char r = oMayRideOff(vs);
    if (!r || !g_exit || !vs || !Lp1MissionOn() || vs != (u8*)Lp1MissionPlayer()) return r;
    if (!Lp1RefusesRideOff(vs)) return r;
    g_exitRefused++;
    return 0;
}
using Think63_t = unsigned(__fastcall*)(void* think, void* edx);
Think63_t oThink63 = nullptr;
unsigned __fastcall hkThink63(void* think, void* edx) {
    unsigned r = oThink63(think, edx);
    if ((r & 0xFF) || !g_exit || !think || !Lp1MissionOn()) return r;
    u8* vs = nullptr;
    unsigned kind = 0, cc0 = 0;
    u8 wait = 0, rno = 0, mode = 0, step = 0, gm = 0;
    if (!Rd((u8*)think + 0xBC, &vs) || !vs || !Rd(vs + 4, &kind) || ((kind & 7) != 1 && (kind & 7) != 2)) return r;
    if (!Rd(vs + 0x2398, &wait) || !wait || !Rd(vs + 0xCC0, &cc0) || !Rd(vs + 0x18, &rno) || !Rd(vs + 0x19, &mode) ||
        !Rd(vs + 0x1A, &step))
        return r;
    u8* gman = nullptr;
    if (Rd((void*)0x018520C0, &gman) && gman && Rd(gman + kGameModeOff, &gm) && gm == 1) return r;   // online: LP2's own wait
    if ((cc0 & 0x100) && !(rno == 1 && mode == 0x22 && step == 4)) return r;
    if (!(rno == 1 && mode == 0x22 && step == 5)) return r;
    g_exitWaitSkips++;
    return (r & ~0xFFu) | 1;
}

void LogRefused() {   // (std::string: outside OnFrame's __try)
    Lp1MissionLog("vs exit: get-off refused as in LP1 (FUN_009A4320: %s, your VS can't be left), %d so far", Lp1MissionStage().c_str(), g_exitRefused);
}

// ---- LP1's motion SEs of the climb and the get-off (Board3 2026-11-28): our bank-0xD motions carry LP2's motion events
// (LP2's SE table has no entry for them); LP1 plays HM_0000 requests by frame (LP1 playMotionSe 0x0068DDF0, event group 1
// bits 16..31 -> table 0x00C6B8C8). lp1_vsboard.py lists them (lpc\motion\lp1_vsride_se.txt); played for every human
// whose layer 0 runs one of them, through lp1_unitsfx.cpp's player bank (the stage's HM_0000).
struct RideSe { int slot, frame, seSlot, req; };
std::vector<RideSe> g_rideSe;
struct SeTrack { u8* unit; unsigned short mot; float frame; unsigned seen; };
SeTrack g_seTrack[8];
unsigned g_seTick = 0;
int g_sePlayed = 0, g_sePlayedLogged = 0;
void LoadRideSe() {
    g_rideSe.clear();
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\motion\\lp1_vsride_se.txt").c_str(), L"rb");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        RideSe r{};
        int joint = 0, atpos = 0;
        if (sscanf_s(line, "se %d %d %d %d %d %d", &r.slot, &r.frame, &r.seSlot, &r.req, &joint, &atpos) == 6) g_rideSe.push_back(r);
    }
    fclose(f);
}
bool SePos(u8* u, float* p) {
    u8* par = nullptr;
    const u8* at = Rd(u + 0x24, &par) && par ? par : u;   // the climbing pilot sits at (0, 0, 0) under his VS
    return RdN(at + 0x30, p, 3 * sizeof(float));
}
void RideSeFor(u8* u) {
    unsigned short mot = 0xFFFF;
    float fr = 0.f;
    if (!Rd(u + 0x2A4, &mot) || !Rd(u + 0x2B8, &fr)) return;
    bool ours = ((mot >> 8) & 0xF) == kBank;
    SeTrack* t = nullptr;
    for (auto& x : g_seTrack) if (x.unit == u) { t = &x; break; }
    if (!t && !ours) return;
    if (!t) for (auto& x : g_seTrack) if (!x.unit || g_seTick - x.seen > 30) { x = SeTrack{u, 0xFFFF, 0.f, 0}; t = &x; break; }
    if (!t) return;
    float p[3];
    // a motion of ours that ended between two looks (LP1's jump 0x10 runs frames 6..8, its SEs are at 7): the events it
    // passed after the last look still play, as LP1's per-update check would have
    if (t->mot != mot && t->mot != 0xFFFF && g_seTick - t->seen <= 2 && SePos(u, p))
        for (const RideSe& r : g_rideSe)
            if (r.slot == (t->mot & 0xFF) && r.frame > t->frame && Lp1UnitSfxPlayerSe(r.seSlot, r.req, p)) g_sePlayed++;
    if (!ours) { t->mot = 0xFFFF; t->seen = g_seTick; return; }
    float from = t->mot == mot && g_seTick - t->seen <= 2 ? t->frame : -1.f;
    t->mot = mot; t->frame = fr; t->seen = g_seTick;
    if (!SePos(u, p)) return;
    for (const RideSe& r : g_rideSe)
        if (r.slot == (mot & 0xFF) && r.frame > from && r.frame <= fr + 0.001f && Lp1UnitSfxPlayerSe(r.seSlot, r.req, p)) g_sePlayed++;
}

int g_placedLogged = 0, g_swapsHmLogged = 0, g_swapsVsLogged = 0, g_swapsExitLogged = 0;
double g_lastScan = -1;
constexpr DWORD kPlanetUnit = 0x018D0CD0;      // sPlanetUnit (move lines), as mission.cpp's EachUnit
template <class F> void EachUnit(F f) {
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    for (int line = 0; line < 48; line++) {
        u8* u = nullptr;
        Rd(su + 0x20 + line * 0x18 + 0xC, &u);
        for (int n = 0; u && n < 8192; n++) {
            DWORD fl = 0;
            if (Rd(u + 4, &fl) && ((fl & 7) == 1 || (fl & 7) == 2)) f(u);
            u8* next = nullptr;
            if (!Rd(u + 0xC, &next)) break;
            u = next;
        }
    }
}
void OnLoad(const char*) {
    for (auto& p : g_pending) p.store(nullptr);
    g_lastScan = -1;
}
void OnFrame(const char*, double now, float) {
    if (!g_triedLoad) {
        g_triedLoad = true;
        if (g_pilot) g_hmRes = LoadList(kHmList);
        if (g_park) g_vsRes = LoadList(kVsList);
        if (g_exit || g_pilot) LoadRideSe();
        Lp1MissionLog("vs pilot: LP1's VS entry motions %s, parked VS motions %s (lp1_vsboard.py)",
                      g_hmRes.load() ? "loaded" : (g_pilot ? "MISSING" : "off"), g_vsRes.load() ? "loaded" : (g_park ? "MISSING" : "off"));
    }
    if (g_placed && !g_placedLogged) { g_placedLogged = 1; Lp1MissionLog("vs pilot: the pilot climbs in at his VS's origin with LP1's motion (as LP1 0x00838CE0)"); }
    if (g_swapsHm != g_swapsHmLogged || g_swapsVs != g_swapsVsLogged) {
        Lp1MissionLog("vs pilot: LP1 motions played: %d entry (human), %d parked / entry (VS)", g_swapsHm, g_swapsVs);
        g_swapsHmLogged = g_swapsHm; g_swapsVsLogged = g_swapsVs;
    }
    if (!g_placed) g_placedLogged = 0;
    if (!g_rideSe.empty()) {
        g_seTick++;
        EachUnit([](u8* u) { if (IsHuman(u)) RideSeFor(u); });
        if (g_sePlayed != g_sePlayedLogged) {
            g_sePlayedLogged = g_sePlayed;
            Lp1MissionLog("vs pilot: LP1's climb / get-off motion SEs played: %d (lp1_vsride_se.txt, HM_0000)", g_sePlayed);
        }
    }
    if (g_swapsExit != g_swapsExitLogged) {
        g_swapsExitLogged = g_swapsExit;
        Lp1MissionLog("vs exit: LP1's get-off motions played: %d (hm00 0x10 / 0x17 / 0x15 / 0x18; LP2 blend 0x%08X), pilot lifted %.0f cm %d x", g_swapsExit, g_exitBlend, g_exitLift, g_exitLifted);
    }
    static int refusedLogged, waitLogged;
    static double refusedAt = -10;
    if (g_exitRefused != refusedLogged && now - refusedAt > 2.0) {
        refusedAt = now;
        LogRefused();
        refusedLogged = g_exitRefused;
    }
    if (g_exitWaitSkips != waitLogged) {
        waitLogged = g_exitWaitSkips;
        Lp1MissionLog("vs exit: VS with LP2's co-op ride wait (+0x2398) lets you out as in LP1 (no partner button needed; %d)", g_exitWaitSkips);
    }
    // your character (on foot) carries LP1's climb motions before you press the action key
    u8* me = (u8*)Lp1MissionPlayer();
    if (g_pilot && me && IsHuman(me) && g_hmRes.load()) InstallBank(me, g_hmRes.load());
    // LP1 stage uVs00s that set their parked / entry motion before their bank was in (the stage's set-up): a scan every
    // half second, plus the ones the hook saw asking
    if (g_park && g_vsRes.load() && now - g_lastScan > 0.5) {
        g_lastScan = now;
        EachUnit([](u8* u) {
            u16 mot = 0;
            if (IsLp1Vs00(u) && Rd(u + 0x2A4, &mot) && ((mot >> 8) & 0xF) == 0 && VsSlot(mot & 0xFF)) AddPending(u);
        });
    }
    for (auto& slot : g_pending) {
        u8* u = slot.exchange(nullptr);
        if (!u) continue;
        bool vs = IsLp1Vs00(u), hm = !vs && IsHuman(u);
        u8 mode = 0;
        if (hm && (!Rd(u + 0x19, &mode) || mode != 0x22)) continue;
        if (!(vs || hm) || !InstallBank(u, vs ? g_vsRes.load() : g_hmRes.load())) continue;
        u16 mot = 0, attr = 0;
        float frame = 0, speed = 1;
        u8* L = u + 0x2A0;
        if (!Rd(L + 4, &mot) || !Rd(L + 0xA, &attr) || !Rd(L + 0x18, &frame) || !Rd(L + 0x28, &speed)) continue;
        if (vs ? (((mot >> 8) & 0xF) != 0 || !VsSlot(mot & 0xFF)) : (((mot >> 8) & 0xF) != 4 || !HmSlot(mot & 0xFF))) continue;
        Lp2LockSnap snap;
        __try { oPlayMotion(u, nullptr, 0, (kBank << 8) | (mot & 0xFF), 0, frame, speed, attr); }
        __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_vspilot.cpp:pending")) { continue; }
        Lp1MissionLog("vs pilot: %s %p plays LP1's motion 0x%X (frame %.1f) instead of LP2's 0x%X", vs ? "VS" : "human", u,
                      (kBank << 8) | (mot & 0xFF), frame, mot);
    }
}
const Lp1StageHook kHook = {"vs pilot: the pilot climbing in, LP1's parked VS pose (Board2)", nullptr, OnLoad, OnFrame, nullptr, nullptr};
// LiveUnit 2026-11-30: at the area exit (before LP2 frees the old area's units) the motion-SE tracks and the pending
// motion swaps (an LP2 playMotion call on each next frame) are dropped, as OnLoad does for the pending ones.
void AreaExit() {
    for (auto& p : g_pending) p.store(nullptr);
    for (auto& t : g_seTrack) t = SeTrack{};
}
}  // namespace

void Lp1VsPilotInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_pilot = GetPrivateProfileIntW(L"LP1Test", L"VsPilotLp1", 1, ini.c_str());
    g_park = GetPrivateProfileIntW(L"LP1Test", L"VsParkPoseLp1", 1, ini.c_str());
    if (g_pilot || g_park)
        HookCode((void*)0x004F29B0, (void*)hkPlayMotion, (void**)&oPlayMotion, "uModel::playMotion 0x004F29B0 (LP1 VS entry / parked motions, Board2)");
    if (g_pilot)
        HookCode((void*)0x00C75100, (void*)hkStep600, (void**)&oStep600, "uHuman::vfunc_600 0x00C75100 (the pilot at the VS's origin, Board2)");
    g_exit = GetPrivateProfileIntW(L"LP1Test", L"VsExitLp1", 1, ini.c_str());
    g_exitLift = (float)GetPrivateProfileIntW(L"LP1Test", L"VsExitLift", 43, ini.c_str());   // VsDetail 2026-12-09
    if (g_exit) {
        HookCode((void*)0x00F75140, (void*)hkMayRideOff, (void**)&oMayRideOff, "may-ride-off 0x00F75140 (LP1 s223 bay VS: no get-off, Board3)");
        HookCode((void*)0x00939A30, (void*)hkThink63, (void**)&oThink63, "cThinkPlayer::vfunc_63 0x00939A30 (ride-off without a co-op wait, Board3)");
    }
    Lp1MissionAddHook(&kHook);
    AreaExitAddHook(&AreaExit, "lp1_vspilot");   // LiveUnit 2026-11-30
    Log("lp1 vs pilot: pilot %s ([LP1Test] VsPilotLp1=%d), parked pose %s ([LP1Test] VsParkPoseLp1=%d)", g_pilot ? "on" : "off", g_pilot,
        g_park ? "on" : "off", g_park);
    Log("lp1 vs exit: %s ([LP1Test] VsExitLp1=%d)", g_exit ? "on" : "off", g_exit);
}
