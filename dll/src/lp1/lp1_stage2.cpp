// Mission 2 pieces (Stage2, 2026-11-07). Header: lp1_stage2.h. Notes: notes\lp1-missions.md "Mission 2 objects,
// radio, events (Stage2, 2026-11-07)", notes\engine\lp1.md "Real-time events and NPC scripts".
//
// LP1 real-time event op 0x18 = uRealEventCtrl::opEffect 0x006A8F30 (LostPlanetDX10.exe): entry n of the table at
// 0x00CBA100 (0x30 bytes: from xyz, to xyz, type) -> sCollision ray from -> to (FUN_00661930), LP1's shot-hit effect at
// the hit (FUN_0067ECE0, ids 0x040000CD/CF, type 3: 0x040000E0/DF) and SE "WP_COMMON\WP_COMMON_00\WP_COMMON_00" there
// (request 0, type 3: 26). Mission 2 runs it in s105 (events 1:6 = h8, 1:10 = h9) and s124 (1:1..1:4 = h7..h10): bursts
// of fire that walk towards / land around the player, with the event's own pad rumble and camera shake.
// Ours: the SE (Chime's converted LP1 bank, 2D, through Lp1AudioCue "se") and a log line with LP1's aim point. The
// hit effect itself is not drawn yet: LP1's ids go through LP1's weapon effect provider, which is not converted
// (LP2's wp_common provider has other ids). Open item in the notes.
#include "../lpc.h"
#include "../door/json.h"
#include "mission.h"
#include "lp1_stage2.h"
#include "lp1_voice.h"
bool Lp1FxSpawnHit(const char* efl, const float pos[3], const float from[3]);   // Flake4 2026-11-08: lp1_fx.cpp
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

using door::Json;

namespace {

struct Hit { std::string stage, efl; float pos[3] = {}; };   // Flake4 2026-11-08: LP1's hit point per stage (offline ray)
struct Fx { float from[3] = {}, to[3] = {}; unsigned type = 0; std::string bank; int request = 0; std::vector<Hit> hits; };   // Flake4 2026-11-08: + hits
std::recursive_mutex g_lock;
std::vector<Fx> g_fx;
int g_loaded = 0;          // 0 not tried, 1 ok, -1 failed
int g_on = -1;
int g_played, g_failed;

void ReadIni() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"LP1Test", L"EventEffects", 1, ini.c_str()) != 0;
}

bool Load() {
    if (g_loaded) return g_loaded > 0;
    g_loaded = -1;
    std::wstring path = g_gameDir + L"\\nativePC\\lpc\\lp1_event_fx.json";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { Lp1MissionLog("event effects: no lpc\\lp1_event_fx.json (work\\lp1-port\\lp1_event_fx.py)"); return false; }
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    Json j;
    if (!Json::parse(text, j)) { Lp1MissionLog("event effects: lp1_event_fx.json: bad JSON"); return false; }
    if (const Json* e = j.get("effects"))
        for (auto& r : e->a) {
            Fx x;
            const Json* a = r.get("start");
            const Json* b = r.get("end");
            for (int i = 0; i < 3; i++) {
                if (a && a->a.size() == 3) x.from[i] = (float)a->a[i].n;
                if (b && b->a.size() == 3) x.to[i] = (float)b->a[i].n;
            }
            x.type = (unsigned)r.num("type");
            if (const Json* s = r.get("se")) { x.bank = s->str("bank"); x.request = (int)s->num("request"); }
            if (const Json* h = r.get("hits"))   // Flake4 2026-11-08: {stage: {pos: [x, y, z], efl}} (lp1_event_fx.py)
                for (auto& kv : h->o) {
                    Hit t; t.stage = kv.first; t.efl = kv.second.str("efl");
                    if (const Json* q = kv.second.get("pos")) for (int i = 0; i < 3 && i < (int)q->a.size(); i++) t.pos[i] = (float)q->a[i].n;
                    x.hits.push_back(t);
                }
            g_fx.push_back(x);
        }
    g_loaded = g_fx.empty() ? -1 : 1;
    Log("lp1 stage2: %zu LP1 event effect entries (lpc\\lp1_event_fx.json)", g_fx.size());
    return g_loaded > 0;
}

}  // namespace

bool Lp1EventEffect(unsigned n, const char* who) {
    std::lock_guard<std::recursive_mutex> l(g_lock);
    if (g_on < 0) ReadIni();
    if (!g_on) return false;
    if (!Load() || n >= g_fx.size()) return false;
    const Fx& x = g_fx[n];
    bool ok = false;
    if (!x.bank.empty()) {
        char cue[64];
        _snprintf_s(cue, _TRUNCATE, "se %s %d", x.bank.c_str(), x.request);
        ok = Lp1AudioCue(cue);   // Chime's LP1 SE bank (lpc\voice\WP_COMMON_00); 2D
    }
    if (ok) g_played++; else g_failed++;
    const Hit* hit = nullptr;   // Flake4 2026-11-08: LP1's shot-hit effect at LP1's hit point (lp1_fx.cpp)
    { std::string st = Lp1MissionStage(); for (const Hit& h : x.hits) if (h.stage == st) hit = &h; }
    bool fx = hit && Lp1FxSpawnHit(hit->efl.c_str(), hit->pos, x.from);
    Lp1MissionLog("%s: effect %u: LP1 shot hit (type %u) from %.0f %.0f %.0f to %.0f %.0f %.0f, SE %s request %d %s, hit effect %s",
                  who ? who : "event", n, x.type, x.from[0], x.from[1], x.from[2], x.to[0], x.to[1], x.to[2],
                  x.bank.c_str(), x.request, ok ? "played" : "not played (bank missing?)",
                  fx ? hit->efl.c_str() : hit ? "failed" : "none here (no hit on this stage)");   // Flake4 2026-11-08
    return true;
}
