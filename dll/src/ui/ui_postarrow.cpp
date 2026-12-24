// LP1's HUD arrow to the next data post (PostArrow 2026-12-23; rules notes\lp1-rules\ui-hud.md "Arrow to the next data
// post"). LP1 (uIdCockpit00 update 0x0094C860 -> 0x0094C740): take the highest-numbered data post that the players
// have taken within 100 m of you (getLastTakenPost 0x009A3FA0) and point at the post numbered one higher
// (getDataPostPos 0x009A4090, any distance, taken or not); a yellow double chevron on the radar ring that turns with
// the camera and fades in / out by 8 of 255 per frame up to 0xE0. Not in mission 0, not in s401 / s402, offline only.
// Ours: the same rule on LP1 stages, drawn on our compass strip (ui_hud.cpp DrawCompass), co-op too (each PC for its
// own player: nothing is shared, so nothing can disagree). The fade is by time (8 / 255 at 60 frames a second).
// Data: lpc\lp1_postarrow.json + lpc\ui\lp1\cockpit\post_arrow.png from work\lp1-port\lp1_postarrow.py (LP1's own
// post numbers: our converted ObjSets renumber the posts 0..n-1, LP2 indexes its respawn table with them).
// Runtime posts: sGameManager +0x52A0 mpDatapost[16] / +0x52E0 count (unit +0xD0 position, +0x20AC owning group: -1
// neutral, >= 0 the squad in campaign; +0x207C level now, +0x2084 level it is heading to), matched to LP1's by x / z.
#include "ui_internal.h"
#include "../lpc.h"
#include "../lp1/mission.h"
#include "../door/json.h"
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ui {
namespace {

struct LpPost { int n; float pos[3]; };
struct StageData { bool arrow = false; std::vector<LpPost> posts; };
std::map<std::string, StageData> g_stages;
bool g_loaded, g_have;
float g_radius = 100.f, g_alphaMax = 224.f / 255.f, g_fadePerS = 8.f * 60.f / 255.f;

void Load() {
    g_loaded = true;
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\lpc\\lp1_postarrow.json").c_str(), L"rb");
    if (!f) { Log("post arrow: no lpc\\lp1_postarrow.json (run work\\lp1-port\\lp1_postarrow.py): LP1's arrow to the next data post not drawn"); return; }
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    door::Json j;
    if (!door::Json::parse(text, j)) { Log("post arrow: lpc\\lp1_postarrow.json: bad JSON"); return; }
    if (const door::Json* v = j.get("radius_m")) g_radius = (float)v->n;
    if (const door::Json* v = j.get("alpha_max")) g_alphaMax = (float)v->n;
    if (const door::Json* v = j.get("fade_per_s")) g_fadePerS = (float)v->n;
    const door::Json* st = j.get("stages");
    if (!st || st->type != door::Json::Obj) return;
    for (auto& kv : st->o) {
        StageData d;
        if (const door::Json* a = kv.second.get("arrow")) d.arrow = a->b;
        if (const door::Json* ps = kv.second.get("posts"); ps && ps->type == door::Json::Arr)
            for (auto& p : ps->a) {
                const door::Json* num = p.get("n");
                const door::Json* pos = p.get("pos");
                if (!num || !pos || pos->type != door::Json::Arr || pos->a.size() < 3) continue;
                LpPost lp{(int)num->n, {(float)pos->a[0].n, (float)pos->a[1].n, (float)pos->a[2].n}};
                d.posts.push_back(lp);
            }
        g_stages[kv.first] = d;
    }
    g_have = true;
    Log("post arrow: %d LP1 stages from lpc\\lp1_postarrow.json (radius %.0f m, fade %.2f / s, max %.2f)",
        (int)g_stages.size(), g_radius, g_fadePerS, g_alphaMax);
}

struct RtPost { float pos[3]; bool taken; };
int ReadRuntimePosts(RtPost* out, int max) {   // plain C under __try
    int n = 0;
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm || gm[0x256] != 0) return 0;      // campaign only (mGameMode 0)
        int cnt = *(int*)(gm + 0x52E0);
        for (int i = 0; i < cnt && i < 16 && n < max; i++) {
            BYTE* u = ((BYTE**)(gm + 0x52A0))[i];
            if (!u || u[0x1F] != 6) continue;
            float* q = (float*)(u + 0xD0);
            int group = *(int*)(u + 0x20AC), now = *(int*)(u + 0x207C), dest = *(int*)(u + 0x2084);
            out[n].pos[0] = q[0]; out[n].pos[1] = q[1]; out[n].pos[2] = q[2];
            // LP1: mExecFlag (capture finished) and mNowOccupiesPlayer == the players; ours: owned by the squad and
            // not being worked any more
            out[n].taken = group >= 0 && now >= dest;
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// state for the door (hud.postArrow*)
float g_alpha;            // 0..alpha_max, what is drawn now
int g_lastN = -1, g_nextN = -1;
float g_targetDist;
ULONGLONG g_lastTick;
std::string g_stage;

}  // namespace

// once per HUD frame: me = your character's position (cm). Returns true with the target's world yaw (atan2(x, z),
// the compass's convention) and the alpha to draw at (0..1) while the arrow is visible (fading counts).
bool PostArrowUpdate(const float me[3], bool on, float* targetYaw, float* alpha) {
    if (!g_loaded) Load();
    ULONGLONG t = GetTickCount64();
    float dt = g_lastTick ? (float)(t - g_lastTick) / 1000.f : 0.f;
    if (dt > 0.25f) dt = 0.25f;   // a hitch / a menu: no jump
    g_lastTick = t;
    static float s_target[3];
    bool active = false;
    g_lastN = g_nextN = -1;
    if (on && g_have) {
        std::string st = Lp1MissionStage();
        if (st != g_stage) { g_stage = st; g_alpha = 0.f; }
        auto it = g_stages.find(st);
        if (it != g_stages.end() && it->second.arrow) {
            RtPost rt[16];
            int nrt = ReadRuntimePosts(rt, 16);
            float r2 = g_radius * 100.f * g_radius * 100.f;
            int best = -1;
            for (int i = 0; i < nrt; i++) {
                if (!rt[i].taken) continue;
                float dx = rt[i].pos[0] - me[0], dy = rt[i].pos[1] - me[1], dz = rt[i].pos[2] - me[2];
                if (dx * dx + dy * dy + dz * dz >= r2) continue;
                // which LP1 post this is: the nearest by x / z (our lift may move it up or down), within 3 m
                const LpPost* m = nullptr;
                float md = 300.f * 300.f;
                for (auto& p : it->second.posts) {
                    float ex = p.pos[0] - rt[i].pos[0], ez = p.pos[2] - rt[i].pos[2];
                    if (ex * ex + ez * ez < md) { md = ex * ex + ez * ez; m = &p; }
                }
                if (m && m->n > best) best = m->n;
            }
            if (best >= 0) {
                g_lastN = best;
                for (auto& p : it->second.posts)
                    if (p.n == best + 1) {
                        g_nextN = p.n;
                        s_target[0] = p.pos[0]; s_target[1] = p.pos[1]; s_target[2] = p.pos[2];
                        active = true;
                        break;
                    }
            }
        }
    } else if (!on) g_alpha = 0.f;
    g_alpha += (active ? 1.f : -1.f) * g_fadePerS * dt;
    if (g_alpha > g_alphaMax) g_alpha = g_alphaMax;
    if (g_alpha < 0.f) g_alpha = 0.f;
    float dx = s_target[0] - me[0], dz = s_target[2] - me[2];
    g_targetDist = sqrtf(dx * dx + dz * dz) / 100.f;
    *targetYaw = atan2f(dx, dz);
    *alpha = g_alpha;
    return g_alpha > 8.f / 255.f;   // LP1 hides the element below 9 / 255
}

const char* PostArrowPicture() { return "lp1\\cockpit\\post_arrow.png"; }

}  // namespace ui

// door hud.postArrow* (fields.cpp)
double UiPostArrow(int what) {
    using namespace ui;
    switch (what) {
        case 0: return g_alpha;
        case 1: return g_lastN;
        case 2: return g_nextN;
        case 3: return g_targetDist;
        case 4: return g_have ? 1 : 0;
        default: return 0;
    }
}
