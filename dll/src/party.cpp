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
#include "lpc.h"
#include <cmath>

static bool g_catchUp;
static float g_catchUpDist = 4000.f;
static BYTE* g_me;                           // your character, from the last camera update

struct Crumb { float p[3]; double t; };
static Crumb g_trail[64];
static int g_trailHead, g_trailCount;
static double g_lastSample;
static float g_lastSampleY;

struct Moved { BYTE* unit; double t; float to[3]; bool retried; };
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
