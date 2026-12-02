// Who killed you (Obit, 2026-11-06). API: ui_obit.h. Names: enemy_names.h. Notes: notes\engine\hud-flash.md
// "Who killed you (Obit, 2026-11-06)".
//
// LP2's path (read in LP2's code, ask.py lp2):
//   cThinkPlayer::vfunc_14 0x0093C4E0: life <= 0 -> 0x00916BC0(char) -> 0x009136C0(think, char, hit) where hit = the
//   character's last hit record (char +0x10DC, valid when its +0x55 is set; else none) -> 0x00912590 = the death
//   record, __thiscall(think, char, hit), RET 8:
//     hit +0x30 u16 attacker handle -> sGameManager (0x018520C0) +0x6814[handle & 0x7FFF] -> +0x40 the unit
//     (0x00900A80); a shell / weapon (type category 5) -> its owner +0xCFC; a unit with a parent +0x24 counts as the
//     parent unless it is a VS (category 2) or a human in act group 0x20 (0x008DD120);
//     hit +0x53 s8 weapon slot -> sGameManager +0x7814[slot] (0x00900A50) -> weapon unit (+0x1C its type id)
//     think +0x111 killer player (0xFF none), +0x14C killer type id, +0x14A killer serial, +0x150 weapon type id
//     (char +0x167D set: +0x167C names the credited player, or 0x10..0x13 = soldier / VS / Akrid / object)
//   uControl::vfunc_06 0x008DBF90 then posts the kill (0x00859500 -> uBattleMessage queue 0x008B5890 -> 0x008B4050):
//   only the killer's CATEGORY survives into the text (0x008B0300: MsgBattle 189 "Enemy Akrid", 190 "Enemy VS",
//   191 "Enemy Soldier"; LP2's 0x009AAD10 counts some big Akrid as VS). uBattleMessage::vfunc_06 0x008B5A10 ->
//   0x008B5460 builds the line and shows it as a uMessage2 notice (style 259), which ui_hud.cpp's Flash tap sees.
// If the attacker handle doesn't resolve, 0x00912590 returns before writing the think fields (they keep the previous
// death's values), so we resolve the attacker ourselves before calling it and never trust stale fields.
#include "ui_obit.h"
#include "enemy_names.h"
#include "ui_internal.h"
#include "../lpc.h"
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace {

enum Kind { kEnemy, kPlayer, kSelf, kFall, kEnv };
const char* kKindName[] = {"enemy", "player", "self", "fall", "environment"};

struct Obit {
    ULONGLONG tick = 0;
    int victimPl = -1;
    char victim[40] = "";
    int kind = kEnv;
    uint32_t killerType = 0xFFFFFFFF;
    char killerClass[40] = "";
    char killer[64] = "";       // what the notice says
    int killerPl = -1;
    uint32_t weaponType = 0xFFFFFFFF;
    bool local = false;         // the victim is this PC's player (LP2's own line may leave the name out: "Killed by ...")
    bool noticed = false;       // LP2 posted a notice we matched (or we posted ours)
};
std::mutex g_lock;
Obit g_obit[8];
int g_head;
bool g_on = true;

// player heights for fall detection (Present thread writes, game thread reads under g_lock)
struct HSample { ULONGLONG t; float y; };
HSample g_h[16][48];
int g_hHead[16];

ULONGLONG Now() { return GetTickCount64(); }

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

BYTE* PlayerUnit(int r) {  // the unit player record r controls (human or VS), sGameManager's records 0x01852080[16]
    BYTE* rec = nullptr, *ctrl = nullptr, *u = nullptr;
    if (!Rd(&((BYTE**)0x01852080)[r], &rec) || !rec) return nullptr;
    if (!Rd(rec + 0x480, &ctrl) || !ctrl) return nullptr;
    if (!Rd(ctrl + 0x40, &u)) return nullptr;
    return u;
}
int PlayerIndex(int r) {
    BYTE* rec = nullptr;
    signed char idx = -1;
    if (!Rd(&((BYTE**)0x01852080)[r], &rec) || !rec || !Rd(rec + 10, &idx)) return -1;
    return idx;
}
int PlayerOfUnit(const BYTE* u) {  // player index whose controlled unit is u (or rides it), -1 none
    if (!u) return -1;
    for (int r = 0; r < 16; r++) {
        BYTE* pu = PlayerUnit(r);
        if (!pu) continue;
        BYTE* parent = nullptr;
        uint8_t cat = 0;
        if (pu == u || (Rd(pu + 0x24, &parent) && parent == u && Rd(u + 0x1F, &cat) && cat == 2)) return PlayerIndex(r);
    }
    return -1;
}
void PlayerName(int idx, char* out, size_t cap) {  // sNetRuleMediator member names (ui_hud.cpp ReadPartners)
    out[0] = 0;
    BYTE* nr = nullptr;
    if (idx < 0 || idx >= 16 || !Rd((void*)0x01852850, &nr) || !nr) { if (idx >= 0) sprintf_s(out, cap, "P%d", idx + 1); return; }
    __try { strncpy_s(out, cap, (const char*)(nr + 0x174 + idx * 0x7C), _TRUNCATE); } __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
    if (!out[0]) sprintf_s(out, cap, "P%d", idx + 1);
}

// the attacker of a hit record, resolved as 0x00912590 does (plain C under __try)
BYTE* Attacker(BYTE* hit, uint32_t* weaponType) {
    *weaponType = 0xFFFFFFFF;
    if (!hit) return nullptr;
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm) return nullptr;
        signed char slot = (signed char)hit[0x53];
        if (slot >= 0) {
            BYTE* w = *(BYTE**)(gm + 0x7814 + slot * 4);
            if (w) *weaponType = *(uint32_t*)(w + 0x1C);
        }
        uint16_t h = *(uint16_t*)(hit + 0x30);
        if (h == 0 || h == 0xFFFF || (h & 0x7FFF) >= 0x200) return nullptr;
        BYTE* e = *(BYTE**)(gm + 0x6814 + (h & 0x7FFF) * 4);
        BYTE* a = e ? *(BYTE**)(e + 0x40) : nullptr;
        if (!a) return nullptr;
        if ((*(uint32_t*)(a + 0x1C) & 0xFF000000) == 0x05000000) a = *(BYTE**)(a + 0xCFC);   // shell -> owner
        if (!a) return nullptr;
        BYTE* parent = *(BYTE**)(a + 0x24);
        if (parent) {
            uint8_t cat = a[0x1F];
            bool self = cat == 2 || (cat == 1 && a[0x18] == 1 && a[0x19] == 0x20);
            if (!self) a = parent;
        }
        return a;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool IsGrenade(uint32_t wt) {  // weapon type ids: uWp15..uWp23 are LP2's grenades (ui_hud.cpp WeaponName)
    if (wt == 0xFFFFFFFF || (wt >> 24) != 5) return false;
    int m = (wt >> 16) & 0xFF;
    return m >= 0x15 && m <= 0x23;
}

float FallDrop(int pl, float yNow) {  // how far (cm) the player came down in the last 4 s
    if (pl < 0 || pl >= 16) return 0.f;
    float top = yNow;
    ULONGLONG now = Now();
    for (auto& s : g_h[pl]) if (s.t && now - s.t < 4000 && s.y > top) top = s.y;
    return top - yNow;
}

using DeathRec_t = void(__fastcall*)(BYTE* think, void* edx, BYTE* ch, BYTE* hit);
DeathRec_t oDeathRec;
void __fastcall hkDeathRec(BYTE* think, void* edx, BYTE* ch, BYTE* hit) {
    uint32_t wt = 0xFFFFFFFF;
    BYTE* atk = g_on ? Attacker(hit, &wt) : nullptr;
    oDeathRec(think, edx, ch, hit);
    if (!g_on || !ch) return;
    int victimPl = PlayerOfUnit(ch);
    if (victimPl < 0) return;  // only player characters (you, partners, remote players)
    Obit o;
    o.tick = Now();
    o.victimPl = victimPl;
    PlayerName(victimPl, o.victim, sizeof(o.victim));
    for (int r = 0; r < 16; r++) {
        BYTE* rec = nullptr, *mine = nullptr;
        if (Rd(&((BYTE**)0x01852080)[r], &rec) && rec && Rd((void*)0x01852078, &mine) && rec == mine && PlayerIndex(r) == victimPl) o.local = true;
    }
    o.weaponType = wt;
    // credited kills (char +0x167D): LP2's own result in the think fields
    uint8_t credit = 0, creditWho = 0xFF;
    Rd(ch + 0x167D, &credit);
    Rd(ch + 0x167C, &creditWho);
    if (credit && creditWho < 16) {
        for (int r = 0; r < 16; r++) if (PlayerIndex(r) == creditWho && PlayerUnit(r)) atk = PlayerUnit(r);
    }
    if (atk) {
        o.killerPl = PlayerOfUnit(atk);
        Rd(atk + 0x1C, &o.killerType);
        strncpy_s(o.killerClass, EnemyClassName(atk), _TRUNCATE);
        if (o.killerPl == victimPl) {
            o.kind = kSelf;
            strcpy_s(o.killer, IsGrenade(wt) ? "Own grenade" : "Own fire");
        } else if (o.killerPl >= 0) {
            o.kind = kPlayer;
            PlayerName(o.killerPl, o.killer, sizeof(o.killer));
        } else {
            o.kind = kEnemy;
            strncpy_s(o.killer, EnemyDisplayName(atk), _TRUNCATE);
        }
    } else {
        float y = 0.f;
        Rd(ch + 0xD4, &y);  // world matrix translation y (+0xD0)
        std::lock_guard<std::mutex> l(g_lock);
        float drop = FallDrop(victimPl, y);
        o.kind = drop > 800.f ? kFall : kEnv;
        strcpy_s(o.killer, o.kind == kFall ? "A fall" : "The environment");
    }
    uint16_t h = 0xFFFF;
    signed char slot = -1;
    if (hit) { Rd(hit + 0x30, &h); Rd(hit + 0x53, &slot); }
    Log("obit: %s (player %d) killed by %s [%s, %s, type %08X, killer player %d, weapon %08X, hit %p handle %04X slot %d]",
        o.victim, victimPl, o.killer, kKindName[o.kind], o.killerClass[0] ? o.killerClass : "-", o.killerType, o.killerPl,
        o.weaponType, hit, h, slot);
    std::lock_guard<std::mutex> l(g_lock);
    g_obit[g_head++ & 7] = o;
}

void HtmlEscape(const char* s, std::string& out) {
    for (; *s; s++) {
        if (*s == '<') out += "&lt;";
        else if (*s == '>') out += "&gt;";
        else if (*s == '&') out += "&amp;";
        else out += *s;
    }
}
// LP2's look for a kill line. Your own death: LP2's local form "Killed by" / <red>X</red> plus the rest of LP2's own
// line (e.g. "Battle Gauge: -500"); someone else's: <red>X</red> "killed" / <blue>name</blue> (as LP2's "Enemy Akrid
// killed / Mr baykal"). lp2Html = LP2's notice for this death, or nullptr.
std::string OurNotice(const Obit& o, const char* lp2Html) {
    std::string h = "<FONT COLOR='#ffffff'>";
    if (o.local) {
        std::string k(o.killer);   // "A fall" -> "a fall", "Own grenade" -> "your own grenade"
        if (o.kind == kSelf) k = "your own" + k.substr(k.size() > 3 ? 3 : k.size());
        else if (!k.empty() && o.kind != kEnemy) k[0] = (char)tolower((unsigned char)k[0]);
        h += "Killed by\r\n<FONT COLOR='#ff4040'>";
        HtmlEscape(k.c_str(), h);
        h += "</FONT>";
        const char* nl = lp2Html ? strchr(lp2Html, '\n') : nullptr;
        h += nl ? std::string(nl) : std::string("</FONT>");   // LP2's other lines + its closing tag
        return h;
    }
    h += "<FONT COLOR='#ff4040'>";
    HtmlEscape(o.killer, h);
    h += "</FONT> killed\r\n<FONT COLOR='#7f7fff'>";
    HtmlEscape(o.victim, h);
    h += "</FONT></FONT>";
    return h;
}

}  // namespace

void ObitInstall() {
    g_on = ui::IniInt(L"UI", L"KillerNames", 1) != 0;
    if (ui::IniStr(L"UI", L"KillerNames", "").empty()) ui::IniWrite(L"UI", L"KillerNames", "1");
    if (!g_on) { Log("obit: off ([UI] KillerNames=0): LP2's kill notices unchanged"); return; }
    HookCode((void*)0x00912590, (void*)hkDeathRec, (void**)&oDeathRec, "cThink death record 0x00912590 (obit)");
}

bool ObitRewriteNotice(const char* html, char* out, size_t cap) {
    if (!g_on || !html || !out || cap < 16) return false;
    std::lock_guard<std::mutex> l(g_lock);
    ULONGLONG now = Now();
    for (int k = 1; k <= 8; k++) {
        Obit& o = g_obit[(g_head - k) & 7];
        if (!o.tick || o.noticed || now - o.tick > 4000) continue;
        if (o.victim[0] && !strstr(html, o.victim) && !o.local) continue;
        o.noticed = true;       // LP2 posted a line for this death: no notice of ours later
        std::string s(html);
        if (o.kind == kEnemy) {
            // LP2's label for this killer's category ("Enemy Akrid") -> the real name
            const char* labels[3] = {EnemyGenericLabel(3), EnemyGenericLabel(2), EnemyGenericLabel(1)};
            size_t at = std::string::npos;
            const char* lab = nullptr;
            for (const char* g : labels)
                if (g && g[0] && (at = s.find(g)) != std::string::npos) { lab = g; break; }
            if (!lab) {
                // Fix2 2026-11-30: LP2 found no attacker it can label (an object: s111's falling rock fragments uOm8634,
                // category 6) and posted its "You committed suicide" line, which we left as it was. Its death line has
                // a second line ("Battle Gauge: -500"); a one-line notice (Respawn in ...) is not this death's: leave it
                // and let ObitFrame post ours if LP2 posts nothing else.
                if (!strchr(html, '\n')) { o.noticed = false; return false; }
                s = OurNotice(o, html);
            } else {
                std::string esc;
                HtmlEscape(o.killer, esc);
                s.replace(at, strlen(lab), esc);
            }
        } else if (o.kind == kPlayer) {
            return false;       // LP2 already names the player
        } else {
            s = OurNotice(o, html);   // own grenade / fall / environment: LP2's line doesn't say it
        }
        strncpy_s(out, cap, s.c_str(), _TRUNCATE);
        Log("obit: notice \"%s\" -> \"%s\"", html, out);
        return true;
    }
    return false;
}

const char* ObitFrame() {
    if (!g_on) return nullptr;
    static ULONGLONG nextSample;
    static std::string ours;
    ULONGLONG now = Now();
    std::lock_guard<std::mutex> l(g_lock);
    if (now >= nextSample) {
        nextSample = now + 100;
        for (int r = 0; r < 16; r++) {
            BYTE* u = PlayerUnit(r);
            int pl = u ? PlayerIndex(r) : -1;
            float y;
            if (pl < 0 || pl >= 16 || !Rd(u + 0xD4, &y)) continue;
            g_h[pl][g_hHead[pl]++ % 48] = {now, y};
        }
    }
    for (auto& o : g_obit) {
        if (!o.tick || o.noticed || now - o.tick < 1000) continue;
        o.noticed = true;
        if (now - o.tick > 5000 || o.kind == kPlayer) continue;   // LP2 names players itself
        ours = OurNotice(o, nullptr);
        Log("obit: LP2 posted no notice for %s's death: ours \"%s killed %s\"", o.victim, o.killer, o.victim);
        return ours.c_str();
    }
    return nullptr;
}

int ObitRecent(char* out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = 0;
    std::string s;
    int n = 0;
    std::lock_guard<std::mutex> l(g_lock);
    for (int k = 1; k <= 8; k++) {
        const Obit& o = g_obit[(g_head - k) & 7];
        if (!o.tick) continue;
        char b[256];
        sprintf_s(b, "%s|%s|%s|%s|0x%08X|%.1f s ago\n", o.victim, o.killer, kKindName[o.kind], o.killerClass,
                  o.killerType, (Now() - o.tick) / 1000.0);
        s += b;
        n++;
    }
    strncpy_s(out, cap, s.c_str(), _TRUNCATE);
    return n;
}
