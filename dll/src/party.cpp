// The player party (you and the AI partners) and partner catch-up.
//
// Characters: sPlanetUnit (g 0x018D0CD0) keeps its move lines at +0x20, 0x18 bytes each, first unit at +0xC.
// Line 13 "PL_CHAR" holds the party's characters (uHm22, uHm27, ...), line 23 "CHARACTER" everyone else.
// cUnit: next unit at +0xC, previous at +0x10; uCoord::mPos at +0x30 (centimetres).
// You are the character the camera follows (uCtrlCamera::mpModel +0x200); every other PL_CHAR is a partner.
// Each is driven by a uCtrlPlayer on line 12 "PL_CTRL" (character at +0x40). Found 2026-10-31 by reading memory.
//
// Catch-up (LPC.ini [Coop] PartnerCatchUp=1, CatchUpDistance=40 m): a partner further away than that, outside
// your view and not moved in the last 5 s goes to a spot you stood on a few seconds ago (a trail of positions
// sampled while you were on the ground, so it is walkable). Offline only: in an online session the AI belongs to
// the host and we don't know yet which characters are remote humans.
//
// Engage range (LPC.ini [Coop] PartnerEngageRange=1.6, Squad 2026-11-02): partners notice enemies further away.
// A brain's target search (cThink::vfunc_34 0x009098A0 -> per-kind searches 0x009B2CA0 Akrid / 0x009B2930 human /
// 0x009B31B0 VS / 0x009AF120 player) keeps a candidate only if 0x009C4790 "can see" passes, and that reads the
// searcher's own cCharParam (uCharacterBase::mpCharParam +0x17F0; embedded in uHuman at +0x2280): mViewRange +0x170
// (with a line-of-sight ray, inside mViewAngle +0x174) or mDetectionRange +0x178 (all round, no ray), both cm.
// We scale those two on each partner's own cCharParam (never enemies': they have their own copies), keeping the
// game's value so 1.0 restores it. Following is untouched: the HumanBotCp plan (rThinkPlanAI) still weighs the
// distance to you. Notes: notes\party.md "Engage range".
#include "lpc.h"
#include "liveunit.h"
#include "unitclass.h"   // Cine9: UnitHas
#include <cmath>

static bool g_catchUp;
static float g_catchUpDist = 4000.f;
// LiveUnit 2026-11-30: g_me and the per-slot units below are LiveRefs (liveunit.h): null once their area instance ended,
// so a new stage's partner that got an old one's address starts fresh (engage base, catch-up retry) instead of
// inheriting the old slot's state
static LiveRef g_me;
static float g_engage = 1.6f;              // [Coop] PartnerEngageRange
static float g_iniEngage = 1.6f;           // the value LPC.ini had when we last read it
static void EngageFrame(double t);                           // your character, from the last camera update

struct Crumb { float p[3]; double t; };
static Crumb g_trail[64];
static int g_trailHead, g_trailCount;
static double g_lastSample;
static float g_lastSampleY;

struct Moved { LiveRef unit; double t; float to[3]; bool retried; };
static Moved g_moved[16];

static double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / double(f.QuadPart);
}

static BYTE* LineFirst(int line) {
    BYTE* su = *(BYTE**)0x018D0CD0;
    return su ? *(BYTE**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
}

static const char* ClassName(BYTE* u) {  // getDTI = vtable slot 4; MtDTI name at +4
    using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
    BYTE* dti = ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
    return dti ? *(const char**)(dti + 4) : "?";
}

int PartyRead(PartyMember* out, int max) {
    int n = 0;
    __try {
        for (BYTE* u = LineFirst(13); u && n < max; u = *(BYTE**)(u + 0xC)) {
            PartyMember& m = out[n++];
            strncpy_s(m.name, ClassName(u), _TRUNCATE);
            float* p = (float*)(u + 0x30);
            m.pos[0] = p[0]; m.pos[1] = p[1]; m.pos[2] = p[2];
            m.you = (u == g_me);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

void PartyInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_catchUp = GetPrivateProfileIntW(L"Coop", L"PartnerCatchUp", 1, ini.c_str()) != 0;
    g_catchUpDist = 100.f * GetPrivateProfileIntW(L"Coop", L"CatchUpDistance", 40, ini.c_str());
    Log("party: partner catch-up %s (%.0f m)", g_catchUp ? "on" : "off", g_catchUpDist / 100.f);
    wchar_t buf[32];
    GetPrivateProfileStringW(L"Coop", L"PartnerEngageRange", L"1.6", buf, 32, ini.c_str());
    PartyEngageSet((float)_wtof(buf));
    g_iniEngage = g_engage;
    Log("party: partner engage range x%.2f", g_engage);
}

static bool Online() {
    BYTE* net = *(BYTE**)0x01852144;  // same test as the local member slot getter 0x008029C0
    return net && (*(DWORD*)(net + 0x20) & 2);
}

static int g_steady;

static void Sample(const float* p, double t) {
    if (t - g_lastSample < 0.25) return;
    g_steady = fabsf(p[1] - g_lastSampleY) < 10.f ? g_steady + 1 : 0;  // not jumping or falling
    g_lastSample = t; g_lastSampleY = p[1];
    if (g_steady < 2) return;
    Crumb& c = g_trail[g_trailHead];
    c.p[0] = p[0]; c.p[1] = p[1]; c.p[2] = p[2]; c.t = t;
    g_trailHead = (g_trailHead + 1) % 64;
    if (g_trailCount < 64) g_trailCount++;
}

// The skip-th newest spot 3-25 m from you and at least 1 s old, so partners moved together get different spots.
// If you've been standing still, the newest one under your feet (the caller nudges partners off it).
static const Crumb* PickCrumb(const float* me, double t, int skip) {
    const Crumb* close = nullptr;
    for (int i = 1; i <= g_trailCount; i++) {
        const Crumb& c = g_trail[(g_trailHead - i + 64) % 64];
        if (t - c.t < 1.0) continue;
        float dx = c.p[0] - me[0], dy = c.p[1] - me[1], dz = c.p[2] - me[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= 300.f * 300.f && d2 <= 2500.f * 2500.f && skip-- <= 0) return &c;
        if (d2 < 300.f * 300.f && !close) close = &c;
    }
    return close;
}

static bool InView(BYTE* view, const float* p) {  // within ~55 degrees of the camera direction
    if (!view) return false;
    float* cp = (float*)(view + 0x40);
    float* tp = (float*)(view + 0x60);
    float f[3] = {tp[0] - cp[0], tp[1] - cp[1], tp[2] - cp[2]};
    float d[3] = {p[0] - cp[0], p[1] - cp[1], p[2] - cp[2]};
    float lf = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), ld = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (lf < 1e-3f || ld < 1e-3f) return true;
    return (f[0] * d[0] + f[1] * d[1] + f[2] * d[2]) / (lf * ld) > 0.57f;
}

void PartyFrame(void* ctrlCamera) {  // camera update (rebuild.cpp), main thread
    __try {
        BYTE* cam = (BYTE*)ctrlCamera;
        g_me = cam ? *(BYTE**)(cam + 0x200) : nullptr;
        if (g_me) EngageFrame(Now());
        if (!g_catchUp || !g_me || DevFly()) return;
        float* me = (float*)(g_me + 0x30);
        if (me[0] == 0.f && me[1] == 0.f && me[2] == 0.f) return;  // cutscene
        double t = Now();
        Sample(me, t);
        if (Online()) return;
        BYTE* view = *(BYTE**)(cam + 0x50);
        int slot = 0, movedNow = 0;
        for (BYTE* u = LineFirst(13); u; u = *(BYTE**)(u + 0xC), slot++) {
            if (u == g_me || slot >= 16) continue;
            if (!(*(DWORD*)(u + 4) & 0x400)) continue;  // Lab 2026-11-03: frozen (door 'party off', dev\devroom.cpp): leave it parked
            float* p = (float*)(u + 0x30);
            Moved& m = g_moved[slot];
            if (m.unit == u && t - m.t < 3.0 && !m.retried && p[1] < m.to[1] - 800.f) {
                // fell through right after a move (landed inside something): put it back exactly on the trail spot
                p[0] = m.to[0]; p[1] = m.to[1]; p[2] = m.to[2];
                m.retried = true;
                Log("party: catch-up %s fell after the move, placed again at (%.0f, %.0f, %.0f)", ClassName(u), p[0], p[1], p[2]);
                continue;
            }
            float dx = p[0] - me[0], dy = p[1] - me[1], dz = p[2] - me[2];
            float dist = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dist < g_catchUpDist || InView(view, p)) continue;
            if (m.unit == u && t - m.t < 5.0) continue;
            const Crumb* c = PickCrumb(me, t, movedNow);
            if (!c) continue;
            float nudge = 0.f;  // only when landing on your own spot: 0.6 m steps apart from you and each other
            float cx = c->p[0] - me[0], cz = c->p[2] - me[2];
            if (cx * cx + cz * cz < 300.f * 300.f) nudge = 60.f * float(movedNow + 1);
            float before[3] = {p[0], p[1], p[2]};
            p[0] = c->p[0] + nudge; p[1] = c->p[1] + 20.f; p[2] = c->p[2];
            m.unit = u; m.t = t; m.retried = false;
            m.to[0] = c->p[0]; m.to[1] = c->p[1] + 20.f; m.to[2] = c->p[2];
            movedNow++;
            Log("party: catch-up %s %.0f m away, (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f)", ClassName(u), dist / 100.f,
                before[0], before[1], before[2], p[0], p[1], p[2]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Roar4 2026-12-22: walls that switch on during play (s111's dome hull at the boss wake, lp1_final.cpp) can leave a
// partner on the wrong side, closer than the 40 m catch-up: it stays stuck there. Called by the wall's owner.
int PartyGatherAcross(const float o[3], const float n[3], float back, float halfWidth, float ahead, const char* why) {
    int moved = 0;
    __try {
        BYTE* me = g_me;
        if (!me || Online() || DevFly()) return 0;
        const float* mp = (const float*)(me + 0x30);
        if (mp[0] == 0.f && mp[1] == 0.f && mp[2] == 0.f) return 0;
        float l = sqrtf(n[0] * n[0] + n[2] * n[2]);
        if (l < 1e-3f) return 0;
        float nx = n[0] / l, nz = n[2] / l;
        int slot = 0;
        for (BYTE* u = LineFirst(13); u; u = *(BYTE**)(u + 0xC), slot++) {
            if (u == me || slot >= 16) continue;
            if (!(*(DWORD*)(u + 4) & 0x400)) continue;   // frozen (door 'party off'): leave it parked
            float* p = (float*)(u + 0x30);
            float along = (p[0] - o[0]) * nx + (p[2] - o[2]) * nz;          // < 0: behind o (outside)
            float lateral = fabsf((p[0] - o[0]) * nz - (p[2] - o[2]) * nx);  // off the axis
            if (along >= 0.f || along < -back || lateral > halfWidth) continue;   // your side, or not in the corridor
            float before[3] = {p[0], p[1], p[2]};
            float side = 60.f * float(moved + 1);
            p[0] = mp[0] + nx * ahead - nz * side;
            p[1] = mp[1] + 20.f;
            p[2] = mp[2] + nz * ahead + nx * side;
            Moved& m = g_moved[slot];
            m.unit = u; m.t = Now(); m.retried = false;   // the catch-up's fall check covers it too
            m.to[0] = p[0]; m.to[1] = p[1]; m.to[2] = p[2];
            moved++;
            Log("party: %s: %s in the corridor (%.0f, %.0f, %.0f; %.1f m behind, %.1f m off the axis) -> (%.0f, %.0f, %.0f)",
                why, ClassName(u), before[0], before[1], before[2], -along / 100.f, lateral / 100.f, p[0], p[1], p[2]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return moved;
}

// ---------------------------------------------------------------- engage range
// Each partner's cCharParam keeps the game's own values (base) and what we last wrote (applied). If the game
// rewrites a value (a new unit at the same address, a respawn, an FSM "Char Param Set"), the new one becomes the base.
struct EngageSlot { LiveRef unit; LiveRef cp; int base[2]; int applied[2]; };
static EngageSlot g_eng[16];
static const int kEngOff[2] = {0x170, 0x178};   // mViewRange, mDetectionRange (s32, cm)
static FILETIME g_iniTime;
static double g_iniCheck;

float PartyEngageGet() { return g_engage; }
bool PartyEngageSet(float m) {
    if (!(m >= 0.25f && m <= 5.f)) return false;
    g_engage = m;
    return true;
}

static void EngageIniPoll(double t) {  // `write ini:Coop.PartnerEngageRange` (door / menu) applies within ~1 s
    if (t - g_iniCheck < 1.0) return;
    g_iniCheck = t;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(ini.c_str(), GetFileExInfoStandard, &fa)) return;
    if (!CompareFileTime(&fa.ftLastWriteTime, &g_iniTime)) return;
    bool first = !g_iniTime.dwLowDateTime && !g_iniTime.dwHighDateTime;
    g_iniTime = fa.ftLastWriteTime;
    if (first) return;  // PartyInstall already read it
    wchar_t buf[32];
    GetPrivateProfileStringW(L"Coop", L"PartnerEngageRange", L"1.6", buf, 32, ini.c_str());
    float m = (float)_wtof(buf);
    // only a changed ini value counts (the game and our menus rewrite LPC.ini for other keys; a door write of
    // coop.engage must survive that)
    if (m == g_iniEngage) return;
    g_iniEngage = m;
    if (PartyEngageSet(m)) Log("party: engage range x%.2f (LPC.ini)", g_engage);
}

static void EngageFrame(double t) {
    EngageIniPoll(t);
    int slot = 0;
    for (BYTE* u = LineFirst(13); u && slot < 16; u = *(BYTE**)(u + 0xC), slot++) {
        EngageSlot& e = g_eng[slot];
        if (u == g_me) { e.unit = nullptr; continue; }   // never you (your own brain uses the same search)
        if (!UnitHas(u, 0x17F4)) { e.unit = nullptr; continue; }   // Cine9 2026-12-22: a class with uCharacterBase's think data (we write through +0x17F0)
        BYTE* cp = *(BYTE**)(u + 0x17F0);
        if (!cp) continue;
        bool fresh = e.unit != u || e.cp != cp;
        for (int i = 0; i < 2; i++) {
            int* v = (int*)(cp + kEngOff[i]);
            if (fresh || *v != e.applied[i]) e.base[i] = *v;   // the game's value (first sight or rewritten)
            // negative = "no limit" in LP2's checks; keep it as it is
            int want = e.base[i] < 0 ? e.base[i] : (int)lroundf((float)e.base[i] * g_engage);
            if (*v != want) *v = want;
            e.applied[i] = want;
        }
        if (fresh) {
            e.unit = u; e.cp = cp;
            Log("party: engage %s %p: view %d cm (angle 0x%X), detect %d cm, territory %d -> view %d, detect %d (x%.2f)",
                ClassName(u), u, e.base[0], *(unsigned short*)(cp + 0x174), e.base[1], *(int*)(cp + 0x18C),
                e.applied[0], e.applied[1], g_engage);
        }
    }
}
