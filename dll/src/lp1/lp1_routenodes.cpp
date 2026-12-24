// LP1's marked route nodes (Squad7, 2026-12-23, job "routemarks"; NamesI's finding, findings.md section 4).
// LP1's soldiers (and the s223 squad leader) run to route nodes with a mark: rRouteNode's attribute word. LP1:
//   condition 0x60000001 = cThink::condRouteNodeExists 0x006C4080 (was named condEnemyInRange: wrong): some node of
//     the unit's route (+0x1170) has (attr & mask) == mask (sPathFind::nearestNodeMask 0x00678C50 -> 0x009D75B0,
//     filter 0x009D6E90); no distance limit. The NPC scripts' condition 6 (register b) is the same call.
//   command 0x60000019 = cThink::pointNearestNodeMask 0x006C59A0: path goal +0x1160 := the nearest such node (3D,
//     node point +0x10); 0x6000001A = the same with mask 0x1000000 (0x006C5A00).
// LP2 has no case for any of them (cThink::vfunc_30 0x00913C10 / vfunc_31 0x00916290 default) and our stage build
// never converted rRouteNode, so LP2's copies of the soldier scripts skip every run to a marked node. Here: the marked
// nodes of every LP1 stage (lp1-port\lp1_routenodes.py -> lpc\route\route_nodes.bin), looked up for the loaded stage;
// lp1_akai.cpp answers the condition and the commands, lp1_events.cpp / lp1_s223_extra.cpp the NPC condition 6.
// [LP1Test] Lp1RouteMarks=1 (0 = off). LP1 stages only.
#include "../lpc.h"
#include "lp1_routenodes.h"
#include "mission.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {
struct Node { unsigned attr; float p[3]; };
std::mutex g_l;
std::map<unsigned, std::vector<Node>> g_stages;
bool g_loaded = false;
int g_on = -1;
const std::vector<Node>* g_cur = nullptr;
volatile LONG g_cnt[5];

void Load() {
    if (g_loaded) return;
    g_loaded = true;
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\route\\route_nodes.bin";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { Lp1MissionLog("route marks: lpc\\route\\route_nodes.bin missing (python lp1-port\\lp1_routenodes.py)"); return; }
    std::vector<unsigned char> b;
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) b.insert(b.end(), buf, buf + n);
    fclose(f);
    auto u32 = [&](size_t o) { unsigned v = 0; if (o + 4 <= b.size()) memcpy(&v, &b[o], 4); return v; };
    if (b.size() < 12 || memcmp(b.data(), "LPRN", 4) != 0 || u32(4) != 1) { Lp1MissionLog("route marks: route_nodes.bin: bad header"); return; }
    size_t o = 12;
    unsigned stages = u32(8), total = 0;
    for (unsigned s = 0; s < stages && o + 8 <= b.size(); s++) {
        unsigned no = u32(o), cnt = u32(o + 4);
        o += 8;
        std::vector<Node>& v = g_stages[no];
        for (unsigned i = 0; i < cnt && o + 16 <= b.size(); i++, o += 16) {
            Node nd;
            nd.attr = u32(o);
            memcpy(nd.p, &b[o + 4], 12);
            v.push_back(nd);
        }
        total += (unsigned)v.size();
    }
    Lp1MissionLog("route marks: %u marked route nodes for %u LP1 stages", total, (unsigned)g_stages.size());
}
}  // namespace

void Lp1RouteStage(const char* stage) {
    std::lock_guard<std::mutex> l(g_l);
    if (g_on < 0) g_on = GetPrivateProfileIntW(L"LP1Test", L"Lp1RouteMarks", 1, (g_gameDir + L"\\LPC.ini").c_str());
    g_cur = nullptr;
    if (!g_on || !stage || (stage[0] != 's' && stage[0] != 'S')) return;
    Load();
    unsigned no = (unsigned)strtoul(stage + 1, nullptr, 16);
    auto it = g_stages.find(no);
    if (it != g_stages.end()) g_cur = &it->second;
    std::map<unsigned, int> marks;
    if (g_cur) for (const Node& n : *g_cur) marks[n.attr]++;
    std::string s;
    for (auto& m : marks) { char t[32]; sprintf_s(t, " 0x%X x%d", m.first, m.second); s += t; }
    Lp1MissionLog("route marks: %s: %u marked nodes%s (LP1 conditions 0x60000001 / NPC 6, commands 0x60000019 / 1A)", stage,
                  g_cur ? (unsigned)g_cur->size() : 0u, s.c_str());
}

bool Lp1RouteOn() { std::lock_guard<std::mutex> l(g_l); return g_on > 0 && g_cur != nullptr; }

bool Lp1RouteNodeExists(unsigned mask) {
    std::lock_guard<std::mutex> l(g_l);
    if (!g_cur) return false;
    for (const Node& n : *g_cur) if ((n.attr & mask) == mask) return true;
    return false;
}

bool Lp1RouteNodeNearest(unsigned mask, const float pos[3], float out[3]) {
    std::lock_guard<std::mutex> l(g_l);
    if (!g_cur || !pos) return false;
    const Node* best = nullptr;
    float bd = 0.f;
    for (const Node& n : *g_cur) {
        if ((n.attr & mask) != mask) continue;
        float dx = n.p[0] - pos[0], dy = n.p[1] - pos[1], dz = n.p[2] - pos[2], d = dx * dx + dy * dy + dz * dz;
        if (!best || d < bd) { best = &n; bd = d; }
    }
    if (!best) return false;
    memcpy(out, best->p, 12);
    return true;
}

void Lp1RouteCount(int what) { if (what >= 0 && what < 5) InterlockedIncrement(&g_cnt[what]); }
void Lp1RouteCounters(unsigned* conds, unsigned* condsYes, unsigned* points, unsigned* pointsMissed, unsigned* toPlayer) {
    if (conds) *conds = (unsigned)g_cnt[0];
    if (condsYes) *condsYes = (unsigned)g_cnt[1];
    if (points) *points = (unsigned)g_cnt[2];
    if (pointsMissed) *pointsMissed = (unsigned)g_cnt[3];
    if (toPlayer) *toPlayer = (unsigned)g_cnt[4];
}
