// Flow5 2026-11-29: LP1's continue re-arm table (lp1_rearm.h). LP1 keeps it as code (0x0065B050: a switch on the
// stage code with one point and up to two groups per case, then 0x0065AF80: distance < 500 cm -> clear the group's
// enemy-set bit 0x80000000 >> (g & 31) in word g >> 5; group 0 / -1 = none), not as data, so this is our own table
// of those numbers. s412's case is written inline in LP1 (word 2 bit 0x2000000 = group 70, same 500 cm test).
#include "lp1_rearm.h"
#include <cmath>
#include <cstring>

namespace {
struct Row { const char* stage; float p[3]; int g[2]; };
const Row kRows[] = {
    {"s105", {4858.f, -17158.f, -427.f}, {11, 16}},      // h7 (Mission 2)
    {"s111", {420.f, 1552.f, -31761.f}, {6, -1}},        // h2: the boss uAk40 (Mission 1)
    {"s112", {7254.f, 6495.f, 4425.f}, {2, -1}},
    {"s113", {20884.f, -775.f, 1076.f}, {10, -1}},
    {"s123", {-16506.f, -10826.f, 94088.f}, {20, -1}},   // h0 (start): the uVs30 boss group (Mission 2)
    {"s124", {-16240.f, -12247.f, 78470.f}, {1, 40}},    // h5 (Mission 2)
    {"s131", {-32171.f, -14553.f, 169145.f}, {99, -1}},
    {"s141", {-54646.f, -14998.f, 144251.f}, {2, -1}},
    {"s204", {-11754.f, 1023.f, -16464.f}, {6, 40}},
    {"s205", {-31798.f, 17046.f, -16002.f}, {10, 50}},
    {"s224", {6881.f, 89.f, -41003.f}, {90, -1}},
    {"s401", {-11096.f, -781.f, -10813.f}, {5, -1}},
    {"s412", {-1766.f, -17903.f, -30082.f}, {70, -1}},
    {"s502", {-47255.f, -12864.f, -84977.f}, {61, -1}},
    {"s502", {-85538.f, -13273.f, -79396.f}, {60, 63}},
    {"s602", {10464.f, -2542.f, -6532.f}, {11, 19}},
    {"s612", {17016.f, -13651.f, 30796.f}, {10, -1}},
};
constexpr float kRadius = 500.f;   // LP1 0x0065AF80: SQRT(dx^2 + dy^2 + dz^2) < 500.0

float Dist(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
}  // namespace

bool Lp1ContinueRearmPoint(const char* stage, const float pos[3], float point[3], float* dist) {
    const Row* best = nullptr;
    float bd = 0;
    for (const Row& r : kRows) {
        if (!stage || _stricmp(stage, r.stage) != 0) continue;
        float d = Dist(pos, r.p);
        if (!best || d < bd) { best = &r; bd = d; }
    }
    if (!best) return false;
    if (point) memcpy(point, best->p, 12);
    if (dist) *dist = bd;
    return true;
}

int Lp1ContinueRearm(const char* stage, const float pos[3], int out[4], float* dist) {
    int n = 0;
    for (const Row& r : kRows) {
        if (!stage || _stricmp(stage, r.stage) != 0) continue;
        float d = Dist(pos, r.p);
        if (!(d < kRadius)) continue;
        if (dist) *dist = d;
        for (int g : r.g) if (g > 0 && n < 4) out[n++] = g;
    }
    return n;
}
