// LP1 ledge rappel: the wire catches on the rim (Ledge, 2026-11-24). Header: lp1_ledge.h. Notes: notes\engine\units-and-characters.md
// "Ledge rappel (Ledge, 2026-11-24)", notes\lp1-missions.md "Ledge rappel and Walker's stuck spots (Ledge)".
//
// LP1's rule (LostPlanetDX10.exe) and LP2's copy of it are the same: walk off an edge, the player brain sees "airborne, no
// floor within 1 m" (LP1 uCharacter::vfunc_90 0x00700D80 / LP2 unit vfunc +0x204), requests (0, 0x0A) and opens a
// 15-frame window (LP1 FUN_006D8E50 / LP2 cThink::onFootStep 0x00928DE0). Inside it, if the drop below is deeper than
// 8 m (LP1 cThinkPlayer::vfunc_62 0x006D5B30 / LP2 vfunc_49 0x0093E8E0) and one of 4 horizontal 5 m rays (behind, right,
// left, ahead of the body) hits bullet collision (list 2, LP1 mask 0x43800 / LP2 0x40800), the hit is the ledge point
// (LP1 unit +0xD50 / LP2 human +0x1630) and the brain requests (0, 0x45): fire the anchor while falling (motion LP1 0xA9
// / LP2 0x54), (0, 0x46) the anchor flies to the ledge point, (0, 0x47) hang (wire length = |joint 0x13 - anchor|),
// then (0, 0x42) hang idle, 0x43 / 0x44 reel up / out with W / S, 0x49 climb over, anchor key = let go.
// Measured side by side at s223's h22 shaft (game\LP1h vs game\LP2e, 2026-11-24): same trigger frame, same acts and
// timing, same reel speeds (out ~590 cm/s, up ~300 cm/s), same top (y 1207).
//
// The one difference: where the anchor ends up. LP1's anchor flight (uWp00 act 2, 0x0084BEE0) tests the WIRE every
// frame, the line from the hand to the anchor head (list 2, mask 0x43800); when the wire dips below the rim of the drop
// it hits the rim and the anchor sticks there (0x0084A600, 21 cm back toward the hand). LP2's anchor (0x00C89AB0) only
// tests the head (cHit node), so it flies over the rim to the ledge point on the floor beyond and sticks there. At h22
// that put the pivot 1.2 m too far in: ours swung +-2.7 m under the deck where LP1 hangs at the rim (+-0.8 m).
// Fix (LP1 stages, the player): the frame the ledge hang (0, 0x47) starts with the anchor stuck, the line from the
// player (waist height) to the anchor is tested like LP1's wire; if it hits geometry before the anchor, the rim corner
// is found (the highest such line that still hits) and the anchor moves there, 21 cm toward the player, and the wire
// length is measured again (as LP1's act 0x47 does). [LP1Test] LedgeRim=1 (0 = LP2's own result).
#include "../lpc.h"
#include "mission.h"
#include "lp1_ledge.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetCollision = 0x018DE7E4;   // g_sPlanetCollision (sPlanetCollision*)
constexpr DWORD kLineTest = 0x0083F980;          // thiscall (line[8], hit[4], plane, 0, list, mask, -1, -1, 0, 1, 0), RET 0x2C
constexpr int kList = 2;                         // bullet collision (as LP2's ledge rays / LP1's wire test)
constexpr unsigned kMask = 0x40800;              // LP2's ledge-ray mask (LP1 0x43800)
constexpr int kAnchorPos = 0x30;                 // uWp00 position = the wire's end (FUN_009C1B40 reads it)
constexpr int kAnchorHitPos = 0x2210;            // uWp00 mHitPos
constexpr int kAnchorLength = 0x1800;            // uCharacterBase mAnchorLength
constexpr int kStatus = 0xCC0;                   // uCharacter mStatus (anchor: 0x800000 = stuck)
constexpr int kRope = 0x2294;                    // uWp00 wire (rope): +4 node array (0x70 each), node 15 = the anchor end

using LineTest_t = int(__fastcall*)(void* col, void* edx, const float* line, float* hit, float* plane, int p4, int list,
                                    unsigned mask, int p7, int p8, unsigned* p9, int p10, int p11);

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <class T> bool Wr(void* p, T v) {
    __try { *(T*)p = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::mutex g_lock;
bool g_on = true;
bool g_done = false;          // this ledge sequence handled
unsigned g_seqs, g_moved, g_kept, g_failed;
std::string g_last = "none yet";
bool g_hasCorner = false;     // the rim corner the wire bends over (this hang), for lp1_move.cpp
float g_corner[3], g_cornerAnchor[3];

bool Line(const float a[3], const float b[3], float hit[3]) {
    void* col = nullptr;
    if (!Rd((const void*)kPlanetCollision, &col) || !col) return false;
    float line[8] = {a[0], a[1], a[2], 0, b[0], b[1], b[2], 0};
    float h[4] = {0, 0, 0, 0}, pl[8] = {0};
    int r = 0;
    Lp2LockSnap lp2snap70;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try { r = ((LineTest_t)kLineTest)(col, nullptr, line, h, pl, 0, kList, kMask, -1, -1, nullptr, 1, 0); }
    __except (Lp2LockFault(GetExceptionCode(), lp2snap70, "lp1_ledge.cpp:70")) { return false; }
    if (!r) return false;
    hit[0] = h[0]; hit[1] = h[1]; hit[2] = h[2];
    return true;
}

float Dist(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

u8* Anchor(u8* h) {   // LP2 FUN_009B6060: the hand slot whose weapon data starts with 0x10 (uWp00)
    for (int i = 0; i < 8; i++) {
        u8* w = nullptr;
        DWORD fl = 0;
        u8* data = nullptr;
        u8 kind = 0;
        if (!Rd(h + 0x1688 + i * 4, &w) || !w || !Rd(w + 4, &fl) || ((fl & 7) != 1 && (fl & 7) != 2)) continue;
        if (Rd(w + 0x2184, &data) && data && Rd(data, &kind) && kind == 0x10) return w;
    }
    return nullptr;
}

bool JointPos(u8* u, int id, float out[3]) {   // +0x258 id -> index remap, +0x254 joints (0x90 each, translation +0x80)
    u8* remap = nullptr; u8* J = nullptr; u8 idx = 0xFF;
    if (!Rd(u + 0x258, &remap) || !Rd(u + 0x254, &J) || !remap || !J || !Rd(remap + (id & 0xFF), &idx) || idx == 0xFF) return false;
    return Rd(J + idx * 0x90 + 0x80, &out[0]) && Rd(J + idx * 0x90 + 0x84, &out[1]) && Rd(J + idx * 0x90 + 0x88, &out[2]);
}

void Rim(u8* me, u8* anchor) {
    float A[3], P[3];
    for (int i = 0; i < 3; i++) Rd(anchor + kAnchorPos + i * 4, &A[i]);
    for (int i = 0; i < 3; i++) Rd(me + 0x30 + i * 4, &P[i]);
    char b[320];
    float B[3] = {P[0], P[1] + 100.f, P[2]}, hit[3];
    if (!Line(B, A, hit) || Dist(hit, A) < 30.f) {
        g_kept++;
        _snprintf_s(b, _TRUNCATE, "kept anchor (%.0f %.0f %.0f): nothing between it and you at (%.0f %.0f %.0f)", A[0], A[1], A[2], P[0], P[1], P[2]);
        g_last = b;
        Lp1MissionLog("ledge: %s", b);
        return;
    }
    // the rim corner: the highest start (between your waist and 50 cm above the anchor) whose line still hits short of it
    float lo = B[1], hi = A[1] + 50.f, best[3] = {hit[0], hit[1], hit[2]};
    for (int k = 0; k < 10; k++) {
        float mid = 0.5f * (lo + hi), S[3] = {P[0], mid, P[2]}, h2[3];
        if (Line(S, A, h2) && Dist(h2, A) >= 30.f) { lo = mid; best[0] = h2[0]; best[1] = h2[1]; best[2] = h2[2]; }
        else hi = mid;
    }
    float dx = P[0] - best[0], dz = P[2] - best[2], d = sqrtf(dx * dx + dz * dz);
    float N[3] = {best[0], best[1], best[2]};
    if (d > 1.f) { N[0] += dx / d * 21.f; N[2] += dz / d * 21.f; }   // LP1 0x0084A600: 21 cm back toward the hand
    bool ok = true;
    for (int i = 0; i < 3; i++) ok &= Wr(anchor + kAnchorPos + i * 4, N[i]) && Wr(anchor + kAnchorHitPos + i * 4, N[i]);
    // the stuck anchor reads its position back from its wire's last node every frame (uWp00::vfunc_53 0x00C8BF70:
    // pos = FUN_00A861A0(rope +0x2294, node 15)): move that node too, as FUN_00A86140 (node * 0x70 + 0x10 / 0x20 / 0x30)
    u8* nodes = nullptr;
    if (ok && Rd(anchor + kRope + 4, &nodes) && nodes) {
        for (int v = 0; v < 3; v++)
            for (int i = 0; i < 4; i++) ok &= Wr(nodes + 15 * 0x70 + 0x10 + v * 0x10 + i * 4, i < 3 ? N[i] : 0.f);
    } else ok = false;
    float J[3], len = 0;
    if (ok && JointPos(me, 0x13, J)) { len = Dist(J, N); Wr(me + kAnchorLength, len); }   // LP1 / LP2 act 0x47 init
    if (!ok) { g_failed++; g_last = "anchor write failed"; return; }
    g_moved++;
    for (int i = 0; i < 3; i++) { g_corner[i] = best[i]; g_cornerAnchor[i] = N[i]; }
    g_hasCorner = true;
    _snprintf_s(b, _TRUNCATE, "wire caught the rim: anchor (%.0f %.0f %.0f) -> (%.0f %.0f %.0f), wire %.0f cm (you at %.0f %.0f %.0f)",
                A[0], A[1], A[2], N[0], N[1], N[2], len, P[0], P[1], P[2]);
    g_last = b;
    Lp1MissionLog("ledge: %s (LP1 uWp00 act 2 wire test)", b);
}

void OnFrame(const char*, double, float) {
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_on) return;
    u8* me = (u8*)Lp1MissionPlayer();
    DWORD rno = 0;
    if (!me || !Rd(me + 0x18, &rno)) return;
    int mode = (rno >> 8) & 0xFF, act = (rno >> 16) & 0xFF;
    if (mode != 0 || (act != 0x45 && act != 0x46 && act != 0x47)) {
        g_done = false;
        if (act < 0x41 || act > 0x49) g_hasCorner = false;   // off the wire: the bend is gone
        return;
    }
    if (g_done || act != 0x47) return;
    u8* a = Anchor(me);
    DWORD st = 0;
    if (!a || !Rd(a + kStatus, &st) || !(st & 0x800000)) return;
    g_done = true;
    g_seqs++;
    Rim(me, a);
}

const Lp1StageHook kHook = {"ledge: LP1 wire catches the rim", nullptr, nullptr, OnFrame, nullptr, nullptr};

}  // namespace

bool Lp1LedgeRimCorner(const float anchor[3], float corner[3]) {
    std::lock_guard<std::mutex> l(g_lock);
    if (!g_hasCorner) return false;
    float dx = anchor[0] - g_cornerAnchor[0], dy = anchor[1] - g_cornerAnchor[1], dz = anchor[2] - g_cornerAnchor[2];
    if (dx * dx + dy * dy + dz * dz > 60.f * 60.f) return false;   // another anchor shot since (the stuck anchor drifts a few cm)
    for (int i = 0; i < 3; i++) corner[i] = g_corner[i];
    return true;
}

std::string Lp1LedgeStatus() {
    std::lock_guard<std::mutex> l(g_lock);
    char b[512];
    _snprintf_s(b, _TRUNCATE, "ledge rim %s: %u ledge hangs, %u anchors moved to the rim, %u kept, %u failed; last: %s",
                g_on ? "on" : "off", g_seqs, g_moved, g_kept, g_failed, g_last.c_str());
    return b;
}

void Lp1LedgeInstall() {
    g_on = GetPrivateProfileIntW(L"LP1Test", L"LedgeRim", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    Lp1MissionAddHook(&kHook);
    Log("lp1 ledge: wire catches the rim %s ([LP1Test] LedgeRim)", g_on ? "on" : "off");
}
