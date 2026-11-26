// Walk paths for Wayne's squad on LP1 stages (Squad3 2026-11-24). Header: lp1_squadnav.h. Notes: notes\lp1-missions.md
// "Squad fire, real moves, uVs08 (Squad3, 2026-11-24)", notes\engine\ai-and-think.md "Squad paths".
//
// Real LP1 walks its squad with the LP1 act code along LP1's own floors; our driver ran a straight line to the goal and,
// blocked 2.5 s, put the member there (s223: 7 of 7 scripted moves after 14/1 ended that way in LP2w 2026-11-24). This
// plans on the stage's walk mesh (the same one LP2's partners use, Squad2's grapple links in it): A* over the
// triangles along their directed edges (drop joins are one way), grapple-link triangles (attribute 0x800) not crossed,
// then the funnel ("string pulling") through the portals, each portal shrunk 40 cm at both ends so the corners keep
// off the walls.
#include "../lpc.h"
#include "lp1_squadnav.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <queue>
#include <string>

namespace {

struct Tri { int v[3]; unsigned attr; int nb[3]; int ne[3]; int n; float c[3]; };
std::vector<float> g_v;       // x y z per vertex
std::vector<Tri> g_t;
struct Jmp { int to; float take[3], land[3]; };   // a step up (or down) the squad jumps: LP1 act 0x0400
std::vector<std::vector<Jmp>> g_j;                 // per triangle
unsigned g_jumpsUsed;
// walls the mesh doesn't know (LP1's walk mesh joins floors under thin walls / props): a member that got blocked marks
// the triangles just ahead of it; the planner then avoids them (this stage, all members)
std::vector<char> g_avoid;
unsigned g_blocks;
// vertices on the mesh's rim (an edge without a neighbour: a wall, a drop, a cut): only those portal ends keep off by
// 40 cm. Inside a floor that lp1_squadnav.py bisected around walls (60 cm triangles) the portals stay whole, so the
// path doesn't zigzag through every edge's middle (Squad4).
std::vector<char> g_rimV;
std::string g_stage, g_status = "no nav";
std::mutex g_lock;
unsigned g_plans, g_fails;

const float* V(int i) { return &g_v[i * 3]; }
float Area2(const float* a, const float* b, const float* c) {   // xz; Mikko Mononen's triarea2 with z as the 2nd axis
    float ax = b[0] - a[0], ay = b[2] - a[2], bx = c[0] - a[0], by = c[2] - a[2];
    return bx * ay - ax * by;
}
float Dxz(const float* a, const float* b) { float x = a[0] - b[0], z = a[2] - b[2]; return sqrtf(x * x + z * z); }
float D3(const float* a, const float* b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }

// plane height of triangle t at (x, z), and whether (x, z) lies inside it (xz)
bool InTri(const Tri& t, float x, float z, float* y) {
    const float *a = V(t.v[0]), *b = V(t.v[1]), *c = V(t.v[2]);
    float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
    if (fabsf(d) < 1e-6f) return false;
    float l1 = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
    float l2 = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
    float l3 = 1.f - l1 - l2;
    *y = l1 * a[1] + l2 * b[1] + l3 * c[1];
    const float e = -0.02f;
    return l1 >= e && l2 >= e && l3 >= e;
}
// the triangle under p: inside in xz with its floor from 1.5 m below to 2.5 m above p (the nearest such), else the
// nearest centroid within 3 m (xz) and 2.5 m (y)
int Locate(const float p[3]) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < (int)g_t.size(); i++) {
        float y;
        if (!InTri(g_t[i], p[0], p[2], &y)) continue;
        float dy = p[1] - y;
        if (dy < -250.f || dy > 150.f) continue;
        if (fabsf(dy) < bd) { bd = fabsf(dy); best = i; }
    }
    if (best >= 0) return best;
    for (int i = 0; i < (int)g_t.size(); i++) {
        float dxz = Dxz(g_t[i].c, p), dy = fabsf(g_t[i].c[1] - p[1]);
        if (dxz < 300.f && dy < 250.f && dxz + dy < bd) { bd = dxz + dy; best = i; }
    }
    return best;
}

bool LoadFile(const std::wstring& path, std::string* why) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { *why = "no nav.txt (work\\lp1-port\\lp1_squadnav.py)"; return false; }
    char line[512];
    g_v.clear(); g_t.clear(); g_j.clear();
    std::vector<std::pair<int, Jmp>> jl;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == 'J') {   // J lower edge upper edge  takeoff xyz  landing xyz (both ways)
            int a = 0, ea = 0, c = 0, ec = 0;
            Jmp up = {}, down = {};
            if (sscanf(line + 1, "%d %d %d %d %f %f %f %f %f %f", &a, &ea, &c, &ec, &up.take[0], &up.take[1], &up.take[2],
                       &up.land[0], &up.land[1], &up.land[2]) == 10) {
                up.to = c;
                jl.push_back({a, up});
                down.to = a;   // the way down: a hop off the step's rim
                memcpy(down.take, up.land, 12);
                memcpy(down.land, up.take, 12);
                jl.push_back({c, down});
            }
            continue;
        }
        if (line[0] == 'V') { float x, y, z; if (sscanf(line + 1, "%f %f %f", &x, &y, &z) == 3) { g_v.push_back(x); g_v.push_back(y); g_v.push_back(z); } }
        else if (line[0] == 'T') {
            Tri t = {};
            int n = 0, used = 0;
            const char* s = line + 1;
            if (sscanf(s, "%d %d %d %u %d%n", &t.v[0], &t.v[1], &t.v[2], &t.attr, &n, &used) != 5) continue;
            s += used;
            t.n = 0;
            for (int k = 0; k < n; k++) {
                int a = 0, e = 0, u2 = 0;
                if (sscanf(s, "%d %d%n", &a, &e, &u2) != 2) break;
                s += u2;
                if (t.n < 3) { t.nb[t.n] = a; t.ne[t.n] = e; t.n++; }
            }
            g_t.push_back(t);
        }
    }
    fclose(f);
    g_j.assign(g_t.size(), {});
    g_avoid.assign(g_t.size(), 0);
    g_rimV.assign(g_v.size() / 3, 0);
    for (auto& t : g_t)
        for (int e = 0; e < 3; e++) {
            bool has = false;
            for (int k = 0; k < t.n; k++) if (t.ne[k] == e) has = true;
            if (!has) for (int k = 0; k < 2; k++) { int vi = t.v[(e + k) % 3]; if (vi >= 0 && vi < (int)g_rimV.size()) g_rimV[vi] = 1; }
        }
    for (auto& x : jl) if (x.first >= 0 && x.first < (int)g_t.size() && x.second.to >= 0 && x.second.to < (int)g_t.size()) g_j[x.first].push_back(x.second);
    int nv = (int)g_v.size() / 3;
    for (auto& t : g_t) {
        for (int k = 0; k < 3; k++) if (t.v[k] < 0 || t.v[k] >= nv) { *why = "nav.txt: bad vertex index"; g_t.clear(); return false; }
        for (int i = 0; i < 3; i++) t.c[i] = (V(t.v[0])[i] + V(t.v[1])[i] + V(t.v[2])[i]) / 3.f;
    }
    return !g_t.empty();
}

struct Portal { float l[3], r[3]; };
// the simple stupid funnel (Mikko Mononen) over pt (pt[0] = the start, degenerate), on to goal; appends the corners
void Funnel(std::vector<Portal>& pt, const float* goal, const float* from, std::vector<Lp1NavPoint>* out) {
    Portal pe;
    memcpy(pe.l, goal, 12); memcpy(pe.r, goal, 12);
    pt.push_back(pe);
    float apex[3], left[3], right[3];
    memcpy(apex, pt[0].l, 12); memcpy(left, pt[0].l, 12); memcpy(right, pt[0].r, 12);
    int apexI = 0, leftI = 0, rightI = 0;
    auto eq = [](const float* a, const float* b) { return Dxz(a, b) < 1.f; };
    auto emit = [&](const float* p) {
        if (!out->empty() && eq(out->back().p, p)) return;
        if (out->empty() && eq(from, p)) return;
        Lp1NavPoint q; memcpy(q.p, p, 12); out->push_back(q);
    };
    for (int i = 1; i < (int)pt.size() && out->size() < 200; i++) {
        const float *l = pt[i].l, *r = pt[i].r;
        if (Area2(apex, right, r) <= 0.f) {
            if (eq(apex, right) || Area2(apex, left, r) > 0.f) { memcpy(right, r, 12); rightI = i; }
            else {
                emit(left);
                memcpy(apex, left, 12); apexI = leftI;
                memcpy(left, apex, 12); memcpy(right, apex, 12); leftI = rightI = apexI;
                i = apexI;
                continue;
            }
        }
        if (Area2(apex, left, l) >= 0.f) {
            if (eq(apex, left) || Area2(apex, right, l) < 0.f) { memcpy(left, l, 12); leftI = i; }
            else {
                emit(right);
                memcpy(apex, right, 12); apexI = rightI;
                memcpy(left, apex, 12); memcpy(right, apex, 12); leftI = rightI = apexI;
                i = apexI;
                continue;
            }
        }
    }
    emit(goal);
}

}  // namespace

void Lp1SquadNavLoad(const char* stage) {
    std::lock_guard<std::mutex> l(g_lock);
    g_stage = stage ? stage : "";
    g_v.clear(); g_t.clear();
    g_plans = g_fails = g_jumpsUsed = g_blocks = 0;
    if (g_stage.empty()) { g_status = "no stage"; return; }
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\" + std::wstring(g_stage.begin(), g_stage.end()) + L"\\squad\\nav.txt";
    std::string why;
    if (!LoadFile(p, &why)) { g_status = g_stage + ": " + why; Log("lp1 squadnav: %s", g_status.c_str()); return; }
    char b[160];
    unsigned nj = 0;
    for (auto& v : g_j) nj += (unsigned)v.size();
    _snprintf_s(b, _TRUNCATE, "%s: %u triangles, %u vertices, %u jump steps", g_stage.c_str(), (unsigned)g_t.size(), (unsigned)g_v.size() / 3, nj);
    g_status = b;
    Log("lp1 squadnav: %s (lpc\\%s\\squad\\nav.txt)", b, g_stage.c_str());
}

bool Lp1SquadNavReady() { std::lock_guard<std::mutex> l(g_lock); return !g_t.empty(); }

bool Lp1SquadNavPath(const float from[3], const float to[3], std::vector<Lp1NavPoint>* out, bool* needsUp) {
    std::lock_guard<std::mutex> l(g_lock);
    if (needsUp) *needsUp = false;
    if (g_t.empty() || !out) return false;
    out->clear();
    g_plans++;
    int s = Locate(from), g = Locate(to);
    if (s < 0 || g < 0) { g_fails++; return false; }
    if (s == g) { Lp1NavPoint q; memcpy(q.p, to, 12); out->push_back(q); return true; }
    // A*: g cost along the entry points (portal midpoints)
    int n = (int)g_t.size();
    std::vector<float> cost(n, 1e30f);
    std::vector<int> prev(n, -1), prevEdge(n, -1);
    std::vector<std::array<float, 3>> entry(n);
    std::vector<char> closed(n, 0);
    typedef std::pair<float, int> QE;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    cost[s] = 0.f;
    entry[s] = {from[0], from[1], from[2]};
    q.push({Dxz(from, to), s});
    bool found = false;
    while (!q.empty()) {
        int cur = q.top().second;
        q.pop();
        if (closed[cur]) continue;
        closed[cur] = 1;
        if (cur == g) { found = true; break; }
        const Tri& t = g_t[cur];
        for (int k = 0; k < t.n; k++) {
            int nb = t.nb[k], e = t.ne[k];
            if (nb < 0 || nb >= n || closed[nb] || e < 0 || e > 2) continue;
            if ((g_t[nb].attr & 0x800) && nb != g) continue;   // a grapple link: the driver's grapple takes it
            if (nb < (int)g_avoid.size() && g_avoid[nb] && nb != g) continue;   // a wall found by a blocked member
            const float *a = V(t.v[e]), *b = V(t.v[(e + 1) % 3]);
            float mid[3] = {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f};
            float c = cost[cur] + D3(entry[cur].data(), mid);
            if (c < cost[nb]) {
                cost[nb] = c;
                prev[nb] = cur;
                prevEdge[nb] = e;
                entry[nb] = {mid[0], mid[1], mid[2]};
                q.push({c + Dxz(mid, to), nb});
            }
        }
        if (cur < (int)g_j.size())
            for (size_t k = 0; k < g_j[cur].size(); k++) {   // jump steps: 3 m extra cost (LP1 jumps only where it must)
                const Jmp& j = g_j[cur][k];
                int nb = j.to;
                if (closed[nb]) continue;
                float c = cost[cur] + D3(entry[cur].data(), j.take) + 300.f + D3(j.take, j.land);
                if (c < cost[nb]) {
                    cost[nb] = c;
                    prev[nb] = cur;
                    prevEdge[nb] = -2 - (int)k;
                    entry[nb] = {j.land[0], j.land[1], j.land[2]};
                    q.push({c + Dxz(j.land, to), nb});
                }
            }
    }
    if (!found) { g_fails++; if (needsUp) *needsUp = to[1] - from[1] > 250.f; return false; }
    // portals from start to goal, in segments split at the jump steps (each segment funnelled on its own)
    std::vector<int> chain;
    for (int c = g; c != -1; c = prev[c]) chain.push_back(c);
    std::vector<Portal> pt;
    float segStart[3];
    memcpy(segStart, from, 12);
    auto begin = [&](const float* s) { pt.clear(); Portal p0; memcpy(p0.l, s, 12); memcpy(p0.r, s, 12); pt.push_back(p0); };
    begin(segStart);
    for (int i = (int)chain.size() - 1; i > 0; i--) {
        int a = chain[i], bb = chain[i - 1];
        const Tri& t = g_t[a];
        int e = prevEdge[bb];
        if (e <= -2) {   // a jump: walk to its take-off point, jump, go on from its landing
            const Jmp& j = g_j[a][-2 - e];
            Funnel(pt, j.take, from, out);
            if (!out->empty()) out->back().jump = 1;
            g_jumpsUsed++;
            memcpy(segStart, j.land, 12);
            begin(segStart);
            Lp1NavPoint q;
            memcpy(q.p, j.land, 12);
            out->push_back(q);
            continue;
        }
        float pa[3], pb[3];
        memcpy(pa, V(t.v[e]), 12);
        memcpy(pb, V(t.v[(e + 1) % 3]), 12);
        float len = Dxz(pa, pb);
        int va = t.v[e], vb = t.v[(e + 1) % 3];
        bool ra = va < (int)g_rimV.size() && g_rimV[va], rb = vb < (int)g_rimV.size() && g_rimV[vb];
        if (ra && rb && len <= 100.f) {   // a narrow portal between two walls: its middle
            float m[3] = {(pa[0] + pb[0]) * 0.5f, (pa[1] + pb[1]) * 0.5f, (pa[2] + pb[2]) * 0.5f};
            memcpy(pa, m, 12); memcpy(pb, m, 12);
        } else if (len > 1.f && (ra || rb)) {   // keep 40 cm off the portal's ends at the walls (rim vertices only)
            float one = fmaxf(0.f, fminf(40.f, len - 10.f));
            float fa = ra ? (rb ? 40.f : one) / len : 0.f;
            float fb = rb ? (ra ? 40.f : one) / len : 0.f;
            float da[3], db[3];
            for (int k = 0; k < 3; k++) { da[k] = pa[k] + (pb[k] - pa[k]) * fa; db[k] = pb[k] + (pa[k] - pb[k]) * fb; }
            memcpy(pa, da, 12); memcpy(pb, db, 12);
        }
        Portal P;
        if (Area2(t.c, pa, pb) > 0.f) { memcpy(P.l, pa, 12); memcpy(P.r, pb, 12); }   // valid funnel: area2(apex, left, right) > 0
        else { memcpy(P.l, pb, 12); memcpy(P.r, pa, 12); }
        pt.push_back(P);
    }
    Funnel(pt, to, from, out);
    if (out->empty() || Dxz(out->back().p, to) >= 1.f) { Lp1NavPoint q; memcpy(q.p, to, 12); out->push_back(q); }
    return true;
}

void Lp1SquadNavBlocked(const float p[3], const float ahead[3]) {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_t.empty()) return;
    int here = Locate(p);
    float dx = ahead[0] - p[0], dz = ahead[2] - p[2], len = sqrtf(dx * dx + dz * dz);
    if (len < 1.f) return;
    for (float s = 80.f; s <= 200.f; s += 60.f) {   // the triangles 0.8 .. 2 m ahead (not the one it stands on)
        float q[3] = {p[0] + dx / len * s, p[1], p[2] + dz / len * s};
        int t = Locate(q);
        if (t >= 0 && t != here && t < (int)g_avoid.size() && !g_avoid[t]) { g_avoid[t] = 1; g_blocks++; }
        // the mesh is bisected to 60 cm triangles near walls (Squad4): mark the small ones around the point too, or
        // the next plan just steps one triangle aside
        if (t >= 0)
            for (int i = 0; i < (int)g_t.size(); i++)
                if (i != here && !g_avoid[i] && Dxz(g_t[i].c, q) < 60.f && fabsf(g_t[i].c[1] - q[1]) < 150.f) { g_avoid[i] = 1; g_blocks++; }
    }
}

const char* Lp1SquadNavStatus() {
    static char b[256];
    std::lock_guard<std::mutex> l(g_lock);
    _snprintf_s(b, _TRUNCATE, "%s; %u plans, %u without a path, %u jumps planned, %u triangles avoided (walls met)", g_status.c_str(), g_plans, g_fails, g_jumpsUsed, g_blocks);
    return b;
}
