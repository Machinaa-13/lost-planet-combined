// Our in-game HUD (Vista, 2026-11-02). Replaces LP2's Flash HUD movies with our own draw list, in the UI style
// (Lost Planet colours, Bahnschrift). Design spec: notes\hud.md. Engine side: notes\engine\hud-flash.md "The cockpit".
// LPC.ini [UI] NewHud=1 turns it on (default 0 until Chris approves); needs [UI] NewMenus=1 (the UI layer).
//
// Where the data comes from (all read on the Present thread under __try; nothing is written into the game):
//   uIdCockpitGFx (LP2's HUD controller, one per local player). We learn its address from its update
//     (vfunc_06 0x00EE09D0, __thiscall, no args, plain RET) and read the values it already computed for its movies:
//       +0x2C player record (+0x480 uCtrlPlayer: +0x40 the controlled unit (human or VS), +0x4C the second unit)
//       +0x38.. +0x68 its Flash movies (uPlanetFlash): Life, Weapon, Target, Scope, Scope2, Rader, Other, Campaign,
//                Online, Area3_1, TrainScope, TrainRader, Goal
//       +0x80 gauge is human (else VS)   +0x84 life shown   +0x88 T-ENG shown (int)   +0x8C T-ENG state 0/1 low/2 gain
//       right weapon slots 1-3: +0x97 colour state, +0x9A icon id, +0xA0 count (s32 each, -1 = none)
//       left slots 1-3:         +0xAC colour state, +0xAF icon id, +0xB4 count
//       reticle: +0xE8/+0xEC sight position (Flash units), +0x100 magazine shown, +0x104 magazine type, +0x10C
//                magazine % (0..100), +0x114 magazine colour; +0x1C5A low-health warning on
//   The movies' own Invoke calls (uPlanetFlash 0x00F4A390, __thiscall(0, path, GFx::Value* args, n), RET 0x10):
//     every value LP2 pushes into a cockpit movie lands in a small table (boss gauges, target type, co-op flags...).
//   The damage-direction unit (uIdCockpitDamage, a 3D model): its "add hit" 0x00EC79A0 (__thiscall(?, float*
//     attacker pos, attacker id, flag), RET 0x10) gives the attacker position of each hit on you.
//   Characters: mLife getter 0x009B6F80, mLifeMax +0x18D4, mEnergy +0x18E4, mEnergyMax +0x18E0 (dev\cheats.cpp);
//     weapons uHuman mpWp[] +0x1688 (0 hand, 1 left, 5 T-ENG, 7 stowed), weapon model byte +0x1E, ammo +0x20FE (s16).
//   Partners: sPlanetUnit move line 13 PL_CHAR (party.cpp), no 4-player limit.
// Which elements show: an element is drawn only while LP2 itself would draw the movie it replaces (our Flash draw
// hook notes each draw), so cutscenes, events, pause and result screens hide it exactly like LP2's HUD.
// LP2's movies stay running (input, state machines); we only skip their draw ([UI] HudKeep lists the ones kept).
#include "ui_internal.h"
#include "ui_keys.h"     // Keys 2026-11-02: key icon frame names (KeyFor)
#include "ui_setpages.h" // Keys 2026-11-02: HudReloadSettings
#include "../lp1/lp1_radio_ui.h"  // HudArt 2026-12-24: Lp1RadioTop
#include "ui_hud_lp1.h"  // HudArt 2026-12-24: LP1's classic HUD (drawing)
#include "../rebuild/rebuild.h"
#include "../feel/feel.h"
#include "../lp1/mission.h"  // Lp1MissionBosses (LP1 boss bars)
#include "enemy_names.h"     // Cine2 2026-11-06: EnemyDisplayName (the boss bar's name, Obit's table)
#include "ui_obit.h"         // Obit 2026-11-06: who killed you (killer names in LP2's kill notices)
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include "../liveunit.h"
#include "../lp1/lp1_bandero.h"   // Bandero 2026-12-10: Bandero's pistol name
bool Lp1PlasmaIs(const void* w);     // EnemyGuns 2026-12-24, lp1_match.cpp: LP1's plasma gun on an LP1 stage
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <share.h>

bool DoorClockPaused();   // door\clock.cpp (HudScale2)
namespace ui {
int HudDrawnClasses(char* out, int n, unsigned long long within);   // below (HudFeel 2026-12-02: data post log)
// HudScale2 2026-12-24: the groups' LPC.ini keys ([UI], percent)
const wchar_t* HudGroupKey(int g) {
    static const wchar_t* k[HgCount] = {L"HudSizeVitals", L"HudSizeWeapon", L"HudSizeRadar", L"HudSizeReticle",
                                        L"HudSizeRadio", L"HudSizeNames"};
    return g >= 0 && g < HgCount ? k[g] : L"";
}

namespace {

// ---------------------------------------------------------------- settings
struct HudSettings {
    bool on = false;          // [UI] NewHud (HudScale2 2026-12-24: from HudStyle, live: Combined / LP1 = on, LP2 = off)
    int style = 0;            // HudScale2 2026-12-24: [UI] HudStyle 0 Combined (ours), 1 LP1 classic, 2 LP2 classic (LP2's own Flash HUD)
    float scale = 1.f;        // HudScale
    float size[HgCount] = {1.f, 1.f, 1.f, 1.f, 1.f, 1.f};   // HudScale2 2026-12-24: [UI] HudSize<Group> (percent / 100)
    float pos[6][2] = {};     // HudScale2 2026-12-24: [UI] HudPos<Piece>=dx,dy: a piece moved from its own spot, 1/1000 of the screen height
    bool testBlack = false;   // HudTestBlack (tests only): black under our HUD, for pixel comparisons between builds
    bool edge = false;        // HudLayout=Edge (else Center: the middle 16:9)
    bool contrast = false;    // HudContrast: dark outlines behind everything
    int reticle = 0;          // HudReticle: 0 Cross, 1 Dot, 2 Circle, 3 Off (LP2's own reticle kept)
    int reticleLp1 = 4;       // HudReticleLp1: the same in LP1's classic look, 4 = LP1's own (HudArt 2026-12-24)
    bool calm = false;        // HudReduceFlashing: no pulsing / blinking
    bool always = false;      // HudAlways: every element at full strength (no context fading)
    bool damage = true;       // HudDamage: hit direction arcs
    bool vignette = true;     // HudVignette: red screen edges at low health
    bool colorBlind = false;
    bool dmgNums = false;     // DamageNumbers: numbers popping on enemies you (and your squad) hit
    bool postNotice = true;   // Brief 2026-11-08: [UI] ObjectiveNotice: "DATA POST SECURED" under the compass (2 s)
    bool postArrow = true;    // PostArrow 2026-12-23: [UI] PostArrow: LP1's arrow to the next data post on LP1 stages (ui_postarrow.cpp)
    bool compass = true;      // HudCompass: compass strip top centre instead of LP2's radar box  // HudColorBlind: Okabe-Ito reticle colours (orange enemy, sky-blue friend, yellow grapple)
    float idle = 0.6f;        // HudIdlePercent: strength of an element that has nothing new to say
    float opacity = 0.95f;    // HudOpacity 0.5..1: everything the HUD draws
    unsigned keep = 0;        // HudKeep: LP2 movies still drawn (bit per Movie)
    bool debug = false;       // HudDebug: hud-tap.log of every Invoke into the cockpit movies
    bool dropNotices = true;  // HudNotices=0: LP2's notice banners ("Equipped ...") are dropped
    bool prompts = true;      // HudPrompts: our world-anchored action prompts + data posts (LP2's "other" movie hidden)
    bool subs = true;         // HudSubtitles: our dialog / cutscene subtitle lines (LP2's call window hidden)
    float subSize = 1.f;      // HudSubtitleSize
    int plates = 2;           // Nameplates 2026-11-28: [UI] PartnerNames 0 Off / 1 Aimed / 2 Always (names over partners)
    std::string hide;         // HudHide: other Flash movie classes our HUD replaces (",uBattleMessage,..." form)
    bool lp1Boss = false;     // HudFeel 2026-12-02: [UI] Lp1BossBar: LP1 stages draw LP1's boss gauge (bottom centre, yellow); off by default (Chris 2026-12-06: our own boss bar on LP1 stages too)
    bool lp1BossName = true;  // [UI] Lp1BossName: the boss's name over it (LP1 shows none; Chris 2026-11-06 / 2026-12-02: keep it)
    bool lp1NoMessage2 = true;  // HudFeel 2026-12-02: [UI] Lp1HideMessage2: LP2's uMessage2 numbers ("+500" at a data post) not drawn on LP1 stages
} S;

enum Movie { MLife, MWeapon, MTarget, MScope, MScope2, MRader, MOther, MCampaign, MOnline, MArea3_1, MTrainScope,
             MTrainRader, MGoal, MRaderTex, MCount };
const char* kMovieName[MCount] = {"life", "weapon", "target", "scope", "scope2", "radar", "other", "campaign",
                                  "online", "area3_1", "trainscope", "trainradar", "goal", "radartex"};
const int kMovieOff[MCount] = {0x38, 0x3C, 0x40, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x58, 0x5C, 0x60, 0x64, 0x68, 0x70};
// replaced by us in v1: life, weapon, target (reticle), campaign (co-op panel + boss / ship gauges)
// +0x70 mpRaderTexture: the radar's area-map layer (it fades in after a data-post capture: "the old UI map")
const unsigned kReplaced = (1u << MLife) | (1u << MWeapon) | (1u << MTarget) | (1u << MCampaign) | (1u << MRader) | (1u << MRaderTex);

// ---------------------------------------------------------------- game side: hooks
std::atomic<BYTE*> g_cockpit;
std::atomic<ULONGLONG> g_noticeTick;  // a dropped LP2 notice (the weapon panel lights up instead)
char g_noticeName[32];               // its weapon name line (learned as that weapon's display name)
char g_noticeText[512];              // the whole notice (shown as a short line when it isn't a weapon change; Callsign 2026-11-05: 128 -> 512)
ULONGLONG g_noticeClaimed;           // the notice tick a weapon change took
float g_bossBottom;        // Obit 2026-11-06: where the boss bars end this frame (0 = none), for DrawToast
ULONGLONG g_bossTick;
std::string PlainText(const char* s);
std::atomic<ULONGLONG> g_cockpitTick;
ULONGLONG g_drawTick[MCount];  // last time LP2 drew (or asked to draw) each cockpit movie

ULONGLONG Now() { return GetTickCount64(); }
// HudScale2 2026-12-24: LP2's cockpit update ran within ms (or the door's time pause holds the frame: tests shoot paused)
bool CockpitFresh(ULONGLONG ms) { return DoorClockPaused() || Now() - g_cockpitTick < ms; }
// HudScale2 2026-12-24: the gameplay camera for the HUD. The door's time pause stops the camera's updates, and after
// 0.5 s rb::CameraIfFresh no longer counts it: the compass and the partners' nameplates vanished from paused-frame
// shots (the 32:9 "missing compass"). While paused the last fresh camera is kept (readers are under __try). A player
// never sees a door pause; LP2's own pause hides the HUD.
// HudArt 2026-12-24: a LiveUnit (crash_warploop's sweep found the raw pointer after the free): null once the camera is gone
void* HudCam() {
    static LiveUnit last;
    void* c = rb::CameraIfFresh();
    if (c) last.set(c);
    else if (DoorClockPaused()) c = last.get();
    return c;
}
bool g_sample;   // HudScale2 2026-12-24: the preview draws with sample values (HudPreview): no game reads
float g_previewText = 1.f;   // HudScale2: preview height / screen height while the preview draws (fonts are built for the screen)
float g_subsLift[2];   // HudScale2: the radio line's lift over big bottom corners, [0] HUD [1] preview (FitResolve)

using Update_t = void(__fastcall*)(BYTE* self, void* edx);
Update_t oCockpitUpdate;
void __fastcall hkCockpitUpdate(BYTE* self, void* edx) {
    g_cockpit = self;
    g_cockpitTick = Now();
    oCockpitUpdate(self, edx);
}

int MovieIndex(void* movie) {
    BYTE* c = g_cockpit;
    if (!c || !movie || !CockpitFresh(1000)) return -1;
    __try {
        for (int i = 0; i < MCount; i++)
            if (*(void**)(c + kMovieOff[i]) == movie) return i;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return -1;
}

// GFx::Value as LP2 builds it on the stack: +4 type (2 bool, 3 number, 4 string), +8 value
struct GVal { uint32_t pad; uint32_t type; union { float f; const char* s; uint8_t b; }; };

struct Tap {
    float num[8] = {};
    // Callsign 2026-11-05: 96 -> 512. LP2's notices carry Flash markup ("<FONT COLOR='#ffffff'><FONT COLOR='#ff4040'>Enemy
    // Akrid</FONT> killed\r\n<FONT COLOR='#7f7fff'>Mr baykal</FONT></FONT>" = 113 bytes): at 96 the dead player's name was
    // cut to "Mr " (Chris: "it cuts out the majority of the name"). Radio lines / subtitles with markup were at risk too.
    char str[512] = "";
    char str2[512] = "";      // a second string argument (setActText: label, then the button tags)
    int n = 0;
    ULONGLONG tick = 0;
    int movie = -1;
};
SRWLOCK g_tapLock = SRWLOCK_INIT;
std::map<std::string, Tap> g_tap;
FILE* g_tapLog;

std::string TapKey(const char* path, const GVal* a, int n) {
    if (!strncmp(path, "_level0.", 8)) path += 8;
    else if (!strncmp(path, "_root.", 6)) path += 6;
    std::string k(path);
    // methods whose first argument is a slot index: one entry per slot
    static const char* kIndexed[] = {"mc_Coop.setPl", "mc_Coop.visiblePl", "mc_Data.setPost", "mc_Data.visiblePost",
                                     "mc_actText.", "setLockOn", "mc_Target.setTargetType", "mc_Target.setMagazine"};
    if (n >= 2 && a[0].type == 3)
        for (auto* p : kIndexed)
            if (k.find(p) != std::string::npos) {
                char b[16];
                sprintf_s(b, "#%d", (int)a[0].f);
                k += b;
                break;
            }
    return k;
}

// copy what the game passes (plain C under __try: the arguments live on the caller's stack)
bool TapCopy(const char* path, const GVal* args, int n, Tap* t, char* key, GVal* first) {
    __try {
        strncpy_s(key, 128, path, _TRUNCATE);
        t->n = n > 8 ? 8 : n < 0 ? 0 : n;
        for (int i = 0; i < t->n && args; i++) {
            if (i < 2) first[i] = args[i];
            if (args[i].type == 3) t->num[i] = args[i].f;
            else if (args[i].type == 2) t->num[i] = args[i].b ? 1.f : 0.f;
            else if (args[i].type == 4 && args[i].s) {
                if (!t->str[0]) strncpy_s(t->str, args[i].s, _TRUNCATE);
                else strncpy_s(t->str2, args[i].s, _TRUNCATE);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// class name of any Flash movie (getDTI = vtable slot 4; MtDTI name at +4), cached per pointer
// LiveUnit 2026-11-30: p is a LiveUnit: LP2 draws the closing UI (uIdGameClose, uMessage2 ...) AFTER the area exit, so the
// exit's clear alone left entries for movies freed a moment later; is() = same address, area instance and vtable.
struct SeenMovie { LiveUnit p; char cls[40]; ULONGLONG drawTick; };
SeenMovie g_seen[96];
SRWLOCK g_seenLock = SRWLOCK_INIT;
bool DtiName(void* obj, char* out, int n) {
    Lp2LockSnap lp2snap171;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = BYTE*(__fastcall*)(void*, void*);
        BYTE* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        const char* s = dti ? *(const char**)(dti + 4) : nullptr;
        if (!s) return false;
        strncpy_s(out, n, s, _TRUNCATE);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap171, "ui_hud.cpp:171")) { return false; }
}
SeenMovie* Seen(void* movie, bool draw) {  // the entry for a movie (added on first sight)
    AcquireSRWLockExclusive(&g_seenLock);
    SeenMovie* e = nullptr;
    for (auto& s : g_seen) if (s.p.is(movie)) { e = &s; break; }
    if (!e) {
        SeenMovie* old = &g_seen[0];
        for (auto& s : g_seen) if (s.drawTick < old->drawTick) old = &s;  // reuse the least recently drawn slot
        e = old;
        e->p.set(movie);
        e->drawTick = 0;
        if (!DtiName(movie, e->cls, sizeof(e->cls))) strcpy_s(e->cls, "?");
        if (g_tapLog) fprintf(g_tapLog, "%llu MOVIE %s %p\n", Now(), e->cls, movie);
    }
    if (draw) e->drawTick = Now();
    ReleaseSRWLockExclusive(&g_seenLock);
    return e;
}

void TapRecord(int mi, const char* path, const GVal* first, Tap& t, const char* cls = nullptr) {
    std::string k = TapKey(path, first, t.n);
    if (cls) k = std::string(cls) + ":" + k;  // a movie outside the cockpit: "uIdCall:mc_xxx.method"
    t.movie = mi;
    t.tick = Now();
    AcquireSRWLockExclusive(&g_tapLock);
    Tap& old = g_tap[k];
    bool changed = old.n != t.n || memcmp(old.num, t.num, sizeof(t.num)) || strcmp(old.str, t.str) || strcmp(old.str2, t.str2);
    old = t;
    ReleaseSRWLockExclusive(&g_tapLock);
    if (g_tapLog && changed) {
        fprintf(g_tapLog, "%llu %-9s %s", t.tick, mi >= 0 ? kMovieName[mi] : "-", k.c_str());
        for (int i = 0; i < t.n; i++) fprintf(g_tapLog, " %g", t.num[i]);
        if (t.str[0]) fprintf(g_tapLog, " \"%s\"", t.str);
        if (t.str2[0]) fprintf(g_tapLog, " \"%s\"", t.str2);
        fputc('\n', g_tapLog);
    }
}

// LP2's notice banner text (uMessage2 createMessage style 259) -> the toast line and, for "Equipped\r\nRifle", the
// weapon name "RIFLE" (DrawWeapons stores it by model). Callsign 2026-11-05: moved here from hkInvoke unchanged.
void TakeNotice(const char* html) {
    g_noticeTick = Now();
    std::string pt = PlainText(html);
    std::string flat = pt;
    for (auto& ch : flat) if (ch == '\n') ch = ' ';
    strncpy_s(g_noticeText, flat.c_str(), _TRUNCATE);
    size_t nl = pt.find('\n');
    std::string nm = nl == std::string::npos ? std::string() : pt.substr(nl + 1);
    for (auto& ch : nm) ch = (char)toupper((unsigned char)ch);
    strncpy_s(g_noticeName, nm.c_str(), _TRUNCATE);
}

// Obit 2026-11-06: the call's arguments with the first string replaced (plain C under __try: they live on LP2's stack)
bool ObitSwapString(const GVal* args, int n, GVal* out, const char* str) {
    __try {
        bool done = false;
        for (int i = 0; i < n; i++) {
            out[i] = args[i];
            if (!done && args[i].type == 4) { out[i].s = str; done = true; }
        }
        return done;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

using Invoke_t = char(__fastcall*)(BYTE* movie, void* edx, int zero, const char* path, const GVal* args, int n);
Invoke_t oInvoke;
char __fastcall hkInvoke(BYTE* movie, void* edx, int zero, const char* path, const GVal* args, int n) {
    if (path) {
        int mi = MovieIndex(movie);
        Tap t;
        char key[128];
        GVal first[2] = {};
        if (mi >= 0) { if (TapCopy(path, args, n, &t, key, first)) TapRecord(mi, key, first, t); }
        else if (g_cockpit && TapCopy(path, args, n, &t, key, first)) {
            const char* cls = Seen(movie, false)->cls;
            bool notice259 = !strcmp(cls, "uMessage2") && !strcmp(key, "createMessage") && t.n >= 6 &&
                             first[0].type == 3 && (int)t.num[5] == 259;
            // Obit 2026-11-06: a kill notice gets the real killer ("Enemy Akrid killed CK" -> "Dongo killed CK"; a
            // fall / own grenade gets its own line), in our toast and in LP2's own banner (HudNotices=1)
            static char obitHtml[512];
            GVal obitArgs[16];
            if (notice259 && ObitRewriteNotice(t.str, obitHtml, sizeof(obitHtml))) {
                strncpy_s(t.str, obitHtml, _TRUNCATE);
                if (n > 0 && n <= 16 && ObitSwapString(args, n, obitArgs, obitHtml)) args = obitArgs;
            }
            // LP2's notice banners ("Equipped / Rifle", item obtained ...): uMessage2 createMessage with style 259
            // (world name tags and arrows use 771). Dropped with the new HUD: the weapon panel shows the change.
            if (S.on && S.dropNotices && notice259) {
                TakeNotice(t.str);   // Callsign 2026-11-05: moved into TakeNotice (also fed by the HudDebug test hook)
                if (g_tapLog) fprintf(g_tapLog, "%llu DROPPED notice \"%s\"\n", Now(), t.str);
                return 1;
            }
            TapRecord(-1, key, first, t, cls);
        }
    }
    return oInvoke(movie, edx, zero, path, args, n);
}

// uPlanetFlash SetVariable 0x00F4A550 (__thiscall(path, GFx::Value*), RET 8): texts and _visible flags
using SetVar_t = char(__fastcall*)(BYTE* movie, void* edx, const char* path, const GVal* v);
SetVar_t oSetVar;
char __fastcall hkSetVar(BYTE* movie, void* edx, const char* path, const GVal* v) {
    if (path && g_cockpit) {
        int mi = MovieIndex(movie);
        Tap t;
        char key[128];
        GVal first[2] = {};
        if (TapCopy(path, v, 1, &t, key, first)) TapRecord(mi, key, first, t, mi >= 0 ? nullptr : Seen(movie, false)->cls);
    }
    return oSetVar(movie, edx, path, v);
}

bool TapGet(const char* key, Tap* out, ULONGLONG maxAge = 0) {
    AcquireSRWLockShared(&g_tapLock);
    auto it = g_tap.find(key);
    bool ok = it != g_tap.end() && (!maxAge || Now() - it->second.tick <= maxAge);
    if (ok) *out = it->second;
    ReleaseSRWLockShared(&g_tapLock);
    return ok;
}
float TapNum(const char* key, int i, float def) {
    Tap t;
    return TapGet(key, &t) && i < t.n ? t.num[i] : def;
}

// hits on you: attacker positions (uIdCockpitDamage "add hit" 0x00EC79A0)
struct Hit { float pos[3]; ULONGLONG tick; };
Hit g_hits[8];
std::atomic<int> g_hitHead;
using AddHit_t = void(__fastcall*)(BYTE* self, void* edx, int a, float* pos, int id, char flag);
AddHit_t oAddHit;
void __fastcall hkAddHit(BYTE* self, void* edx, int a, float* pos, int id, char flag) {
    __try {
        BYTE* c = g_cockpit;
        // the damage unit belongs to a player record (+0x1458); only hits on the player this HUD shows
        if (pos && c && *(BYTE**)(self + 0x1458) == *(BYTE**)(c + 0x2C)) {
            int i = g_hitHead.fetch_add(1) & 7;
            g_hits[i].pos[0] = pos[0]; g_hits[i].pos[1] = pos[1]; g_hits[i].pos[2] = pos[2];
            g_hits[i].tick = Now();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oAddHit(self, edx, a, pos, id, flag);
}

// LP2's radar icons (partner circles, your arrow + view cone, post / objective markers, the frame strip) are not a
// Flash movie: the cockpit's own draw (vfunc_09 0x00EDFF90) calls 0x00EDF130 (__thiscall(int), RET 4), which draws
// them whenever the radar movie's mIsFlashDraw (+0x75) is set: our Flash-draw skip doesn't clear that flag (Chris:
// "radar still active", LP1 s104). Skipped while the compass replaces the radar.
using RadarIcons_t = void(__fastcall*)(BYTE* self, void* edx, int arg);
RadarIcons_t oRadarIcons;
void __fastcall hkRadarIcons(BYTE* self, void* edx, int arg) {
    if (S.on && S.compass && !(S.keep & (1u << MRader))) return;
    oRadarIcons(self, edx, arg);
}

// LP2's own hit-direction model (uIdCockpitDamage::vfunc_09, draw, __thiscall 1 arg, RET 4): hidden while ours shows
using Draw_t = void(__fastcall*)(BYTE* self, void* edx, int arg);
Draw_t oDamageDraw;
void __fastcall hkDamageDraw(BYTE* self, void* edx, int arg) {
    if (S.on && S.damage) return;
    oDamageDraw(self, edx, arg);
}

// ---------------------------------------------------------------- reading the game
using GetLife_t = float(__thiscall*)(BYTE*);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;

bool IsUnit(BYTE* u) { return u && ((*(uint32_t*)(u + 4) & 7) == 1 || (*(uint32_t*)(u + 4) & 7) == 2); }

// display names LP2 itself used: learned from its "Equipped / <name>" notices (model byte -> name)
int g_handPlasma;              // door hud.handPlasma: the HUD names the gun in your hand PLASMA GUN
char g_learned[256][16][32];   // [model][variant]: uWp32 is the rifle, its variant 2 the plasma gun (EnemyGuns 2026-12-24)
const char* WeaponName(BYTE* w) {
    if (!w) return "";
    if (w[0x1E] == 0x0C && Lp1BanderoIs(w)) return "BANDERO'S PISTOL";   // before the learned name (LP2 calls it Handgun)
    if (Lp1PlasmaIs(w)) return "PLASMA GUN";   // the same: LP2's notice goes by your loadout and says Rifle
    if (g_learned[w[0x1E]][w[0x1C] & 15][0]) return g_learned[w[0x1E]][w[0x1C] & 15];
    switch (w[0x1E]) {
        case 0x41: return "VS GATLING GUN";
        case 0x10: case 0x30: case 0x01: return "MACHINE GUN";
        case 0x11: case 0x31: return "SHOTGUN";
        case 0x12: case 0x32: return w[0x1C] == 2 ? "PLASMA GUN" : "RIFLE";
        case 0x13: case 0x33: return "ROCKET LAUNCHER";
        case 0x34: if (w[0x1C] == 0) return "SHIELD";   // then as uWp14
        case 0x14: return "PLASMA GUN";
        case 0x03: return "ENERGY GUN";   // Wp03 2026-12-02: LP1's energy gun (LP2's uWp03 on LP1 stages)
        case 0x0A: return "T-ENG";
        default: break;
    }
    if (w[0x1E] >= 0x15 && w[0x1E] <= 0x23) return "GRENADE";
    return "WEAPON";
}

struct Slot { bool has = false; int count = -1; int color = 0; int icon = 0; char name[32] = ""; BYTE* unit = nullptr; };

struct State {
    bool valid = false;
    BYTE* ch = nullptr;       // the unit you control (human or VS)
    bool vs = false;          // category 02
    float life = 0, lifeMax = 1;
    float energy = 0, energyMax = 9999;
    int energyState = 0;      // 0 normal, 1 low, 2 gaining
    bool lowWarn = false;     // LP2's own low-health warning (+0x1C5A)
    Slot right[3], left[3];
    bool magShown = false;
    int magPct = 100, magColor = 0;
    int sightX = 0, sightY = 0;
    float act[3] = {};        // the interaction target the game picked (uFighter button-action pointers), world pos
    bool hasAct = false;
    float actWep[3] = {};     // the weapon target alone (mpBtnActWep +0x1FA8: Y-action rows, "Remove" / "Pick up")
    bool hasWep = false;
    float actB[3] = {};       // the first other target (ride / post / sign ...: B-action rows, "Enter" / "Read")
    bool hasB = false;
    const char* actKind = ""; // which pointer it came from
    int aim = 1;              // LP2's reticle state (+0xF4, = setTargetStateHM): 1 neutral, 2 enemy in range,
                              // 3 grapple point / usable object in range, 4 friendly, 5 T-ENG in hand
    int aimType = 1;          // +0xF8 weapon reticle type (= setTargetTypeHM; 0 none)
    bool teamShown = false;   // Battle Gauge (team pool): LP2 shows it (+0x94)
    int team = 0;             // its value (+0x90; from sInfoManager mGame +0xCA0)
    float teamPct = 0.f;      // value x 0x016F7C08 (LP2's own scale), 0..100
    float pos[3] = {};
    bool drawn[MCount] = {};  // LP2 would draw this movie now
};

State Read() {
    State s;
    BYTE* c = g_cockpit;
    if (!c || !CockpitFresh(500)) return s;
    __try {
        BYTE* rec = *(BYTE**)(c + 0x2C);
        BYTE* ctrl = rec ? *(BYTE**)(rec + 0x480) : nullptr;
        if (!IsUnit(ctrl)) return s;
        BYTE* ch = *(BYTE**)(ctrl + 0x40);
        if (!IsUnit(ch)) return s;
        s.ch = ch;
        s.vs = ch[0x1F] == 2;
        s.lifeMax = *(float*)(ch + 0x18D4);
        if (s.lifeMax <= 0.f) s.lifeMax = 1.f;
        s.life = GetLife(ch);
        s.energy = (float)*(int*)(c + 0x88);
        s.energyState = c[0x8C];
        s.lowWarn = c[0x1C5A] != 0;
        for (int i = 0; i < 3; i++) {
            Slot& r = s.right[i];
            r.color = c[0x97 + i];
            r.icon = c[0x9A + i];
            r.count = *(int*)(c + 0xA0 + 4 * i);
            Slot& l = s.left[i];
            l.color = c[0xAC + i];
            l.icon = c[0xAF + i];
            l.count = *(int*)(c + 0xB4 + 4 * i);
        }
        // the units behind the slots (the same picks as LP2's weapon panel 0x00ED51D0)
        BYTE* hand = *(BYTE**)(ch + 0x1688);
        BYTE* stow = *(BYTE**)(ch + 0x16A4);
        BYTE* l1 = *(BYTE**)(ch + 0x168C);
        BYTE* teng = *(BYTE**)(ch + 0x169C);
        // slot 3 on each side = what LP2's panel shows as "you could take this" (+0x17B4 right, +0x17B0 left)
        BYTE* r3 = *(BYTE**)(ch + 0x17B4);
        BYTE* l3 = *(BYTE**)(ch + 0x17B0);
        if (r3 && (!IsUnit(r3) || r3[0x1F] != 4 || r3 == hand || r3 == stow)) r3 = nullptr;
        if (l3 && (!IsUnit(l3) || l3[0x1F] != 4)) l3 = nullptr;
        BYTE* units[2][3] = {{hand, stow, r3}, {l1, teng, l3}};
        for (int i = 0; i < 3; i++) {
            Slot* sl[2] = {&s.right[i], &s.left[i]};
            for (int k = 0; k < 2; k++) {
                BYTE* w = units[k][i];
                if (w && !IsUnit(w)) w = nullptr;
                sl[k]->unit = w;
                sl[k]->has = w != nullptr || (sl[k]->count >= 0 && sl[k]->icon != 0);
                strncpy_s(sl[k]->name, WeaponName(w), _TRUNCATE);
                if (i == 0 && k == 0) g_handPlasma = !strcmp(sl[k]->name, "PLASMA GUN");
                if (i == 2 && w && Lp1PlasmaIs(w)) sl[k]->count = -1;   // it fires on T-ENG: no "200" rounds in the pickup prompt
            }
        }
        s.magShown = *(int*)(c + 0x100) != 0;
        s.magPct = *(int*)(c + 0x10C);
        s.magColor = *(int*)(c + 0x114);
        // the object a button press would act on: uFighter mpBtnAct* (+0x1FA8 ..), in LP2's own priority order
        static const struct { int off; const char* kind; } kAct[] = {
            {0x1FA8, "weapon"}, {0x1FAC, "ride"}, {0x1FC0, "post"}, {0x1FB4, "repair"}, {0x1FB8, "mount"},
            {0x1FBC, "dismount"}, {0x1FD4, "sign"}, {0x1FC8, "ladder"}, {0x1FCC, "dock"}, {0x1FD0, "catapult"},
            {0x1FC4, "dig"}, {0x1FDC, "gps"}, {0x1FD8, "event"}, {0x1FB0, "cantride"}};
        if (ch[0x1F] == 1 || ch[0x1F] == 2)
            for (auto& k : kAct) {
                BYTE* u = *(BYTE**)(ch + k.off);
                if (!u || !IsUnit(u)) continue;
                if (!s.hasAct) { memcpy(s.act, u + 0xD0, sizeof(s.act)); s.hasAct = true; s.actKind = k.kind; }
                if (k.off == 0x1FA8) { memcpy(s.actWep, u + 0xD0, 12); s.hasWep = true; }
                else if (!s.hasB) { memcpy(s.actB, u + 0xD0, 12); s.hasB = true; }
            }
        s.aim = *(int*)(c + 0xF4);
        s.aimType = *(int*)(c + 0xF8);
        s.sightX = *(int*)(c + 0xE8);
        s.sightY = *(int*)(c + 0xEC);
        memcpy(s.pos, ch + 0xD0, sizeof(s.pos));  // world matrix translation (see ReadPartners)
        s.teamShown = c[0x94] != 0;
        s.team = *(int*)(c + 0x90);
        s.teamPct = s.team * *(float*)0x016F7C08;
        s.teamPct = s.teamPct < 0 ? 0 : s.teamPct > 100 ? 100 : s.teamPct;
        ULONGLONG now = Now();
        for (int i = 0; i < MCount; i++) s.drawn[i] = now - g_drawTick[i] < 150;
        s.valid = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { s.valid = false; }
    return s;
}

struct Partner { char name[32]; float life, lifeMax; bool vs, help; float dist; float yaw; bool hasPos;
                 BYTE* unit; int rec, idx; float wpos[3]; };  // Nameplates 2026-11-28: + unit, record / player index, world pos

// Partners = the other player records (sGameManager's 16 at 0x01852080; +10 player index, +0x480 uCtrlPlayer,
// whose +0x40 is the unit that player controls: the human, or the VS they drive). No 4-player limit.
// Names: sNetRuleMediator (g 0x01852850) member records, 0x7C each from +0x148, name at +0x2C (= +0x174 + i*0x7C):
// gamertags online, LP2's generated names for AI partners ("Death Summer"); read the same way LP2's score list does.
int ReadPartners(const State& st, Partner* out, int max) {
    int n = 0;
    if (g_sample) {   // HudScale2: one partner for the preview
        if (max < 1) return 0;
        Partner& p = out[0];
        memset(&p, 0, sizeof(p));
        strcpy_s(p.name, "LUKA");
        p.life = 700.f; p.lifeMax = 1000.f; p.dist = 12.f; p.yaw = -0.45f; p.hasPos = true; p.idx = 1; p.rec = 1;
        return 1;
    }
    __try {
        BYTE* mine = g_cockpit ? *(BYTE**)(g_cockpit.load() + 0x2C) : nullptr;
        BYTE* nr = *(BYTE**)0x01852850;
        for (int r = 0; r < 16 && n < max; r++) {
            BYTE* rec = ((BYTE**)0x01852080)[r];
            if (!rec || rec == mine) continue;
            BYTE* ctrl = *(BYTE**)(rec + 0x480);
            if (!IsUnit(ctrl)) continue;
            BYTE* body = *(BYTE**)(ctrl + 0x40);
            if (!IsUnit(body) || body == st.ch || (body[0x1F] != 1 && body[0x1F] != 2)) continue;
            Partner& p = out[n];
            int idx = (signed char)rec[10];
            const char* nm = nr && idx >= 0 && idx < 16 ? (const char*)(nr + 0x174 + idx * 0x7C) : nullptr;
            if (nm && nm[0]) strncpy_s(p.name, nm, _TRUNCATE);
            else sprintf_s(p.name, "P%d", idx + 1);
            p.unit = body;
            p.rec = r;
            p.idx = idx;
            p.vs = body[0x1F] == 2;
            p.lifeMax = *(float*)(body + 0x18D4);
            if (p.lifeMax <= 0.f) p.lifeMax = 1.f;
            p.life = GetLife(body);
            // world position = the translation of the unit's world matrix (+0xD0; mPos +0x30 is local to the parent
            // for riders: LP2's own reticle code reads +0xD0 too)
            float* q = (float*)(body + 0xD0);
            memcpy(p.wpos, q, 12);
            float dx = q[0] - st.pos[0], dy = q[1] - st.pos[1], dz = q[2] - st.pos[2];
            p.dist = sqrtf(dx * dx + dy * dy + dz * dz) / 100.f;
            p.yaw = atan2f(dx, dz);
            p.hasPos = true;
            // "needs help" (LP2's co-op panel test 0x00EDC0F0): damage mode 3 with steps 0x0B..0x0D (held), 0x0E, 0x1F
            uint8_t mode = body[0x19], step = body[0x1A];
            bool held = ((*(uint32_t*)(body + 0xD84) >> 21) & 1) && body[0x18] == 1 && mode == 3 && step >= 0x0B && step <= 0x0D;
            p.help = held || (mode == 3 && (step == 0x0E || step == 0x1F)) || p.life <= 0.f;
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// ---------------------------------------------------------------- drawing helpers
constexpr ImU32 kRed = IM_COL32(255, 74, 58, 255);
constexpr ImU32 kShadow = IM_COL32(0, 0, 0, 200);
// bar background: dark, so the filled part reads over bright snow and the track still shows in dark caves
constexpr ImU32 kTrack = IM_COL32(8, 12, 18, 150);

struct Frame { ImDrawList* dl; float W, H, s, x0, x1, y0, y1, m, t; } F;

float Px(float v) { return floorf(v * F.s + 0.5f); }

float HTextW(const char* txt) { return TextWidth(Font::Small, txt, Px(1.f)); }
// HudScale2 2026-12-24: the text runs drawn since the current piece began (vertex ranges), so a piece moved to the
// other half can flip its layout and keep its letters readable (MovePiece)
struct TextRun { int v0, v1; };
TextRun g_runs[256];
int g_runN;
void HText(Font f, ImVec2 p, ImU32 c, const char* txt, float tracking = 0.f, float align = 0.f) {
    int rv0 = F.dl ? F.dl->VtxBuffer.Size : 0;
    struct RunEnd { int v0; ~RunEnd() { if (F.dl && g_runN < 256) g_runs[g_runN++] = {v0, F.dl->VtxBuffer.Size}; } } runEnd{rv0};
    float w = TextWidth(f, txt, tracking);
    p.x -= w * align;
    {  // a dark 1 px outline on every side + a drop shadow: readable over bright snow and in dark caves alike
       // (HudContrast: 2 px)
        ImU32 sh = Alpha(kShadow, ((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.f);
        float o = S.contrast ? 2.f : 1.f;
        Text(F.dl, f, ImVec2(p.x - o, p.y), sh, txt, tracking);
        Text(F.dl, f, ImVec2(p.x + o, p.y), sh, txt, tracking);
        Text(F.dl, f, ImVec2(p.x, p.y - o), sh, txt, tracking);
        Text(F.dl, f, ImVec2(p.x, p.y + o), sh, txt, tracking);
        Text(F.dl, f, ImVec2(p.x + o + 1.f, p.y + o + 1.f), sh, txt, tracking);
    }
    Text(F.dl, f, p, c, txt, tracking);
}

// a bar of n segments, filled to frac (0..1), with an optional "just lost" ghost part up to ghost
void Bar(ImVec2 a, float w, float h, float frac, float ghost, ImU32 fill, ImU32 ghostCol, float alpha, int segs) {
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    ghost = ghost < frac ? frac : ghost > 1 ? 1 : ghost;
    float gap = segs > 1 ? fmaxf(1.f, Px(2.f)) : 0.f;
    float sw = (w - gap * (segs - 1)) / segs;
    if (S.contrast) F.dl->AddRectFilled(ImVec2(a.x - 2, a.y - 2), ImVec2(a.x + w + 2, a.y + h + 2), Alpha(kShadow, alpha));
    for (int i = 0; i < segs; i++) {
        float x = a.x + i * (sw + gap);
        float s0 = (float)i / segs, s1 = (float)(i + 1) / segs;
        F.dl->AddRectFilled(ImVec2(x, a.y), ImVec2(x + sw, a.y + h), Alpha(kTrack, alpha));
        auto part = [&](float upto, ImU32 col) {
            if (upto <= s0) return;
            float f = upto >= s1 ? 1.f : (upto - s0) / (s1 - s0);
            F.dl->AddRectFilled(ImVec2(x, a.y), ImVec2(x + sw * f, a.y + h), Alpha(col, alpha));
        };
        part(ghost, ghostCol);
        part(frac, fill);
    }
}

// context fade: 1 for `hold` seconds after the element had news, then down to the idle strength
struct Fade {
    float since = 99.f, a = 0.f;
    void Poke() { since = 0.f; }
    float Step(float dt, float idle, float hold = 4.f) {
        since += dt;
        float target = S.always || since < hold ? 1.f : idle;
        a = Approach(a, target, since < hold ? 14.f : 2.5f, dt);
        return a;
    }
};

float Pulse(float hz) { return S.calm ? 1.f : 0.65f + 0.35f * sinf(F.t * 6.2831853f * hz); }

// ---------------------------------------------------------------- elements
struct Memory {  // what the last frames showed (for change detection and the health "ghost")
    float life = -1, lifeGhost = 1, ghostHold = 0;
    float energy = -1;
    int handCount = -1, handIcon = -1, magPct = -1, leftCount = -1;
    BYTE* hand = nullptr;
    bool vs = false;
    Fade vit, eng, wpn, ret, party;
    float swapT = 99.f;
    ULONGLONG handChange = 0;  // when the gun in the main spot last changed
    ULONGLONG equipChange = 0; // when the current equipment (left slot 1) changed or equipment was drawn / put away
    BYTE* equip = nullptr;
    bool equipInHandSeen = false;
    bool equipInHand = false;
} M;

void DrawVitals(const State& s, float dt) {
    float frac = s.life / s.lifeMax;
    if (M.life < 0) M.life = frac, M.lifeGhost = frac;
    if (fabsf(frac - M.life) > 0.001f) M.vit.Poke();
    if (frac < M.life) M.ghostHold = 0.6f;  // the lost part stays visible a moment, then drains
    M.ghostHold -= dt;
    if (M.ghostHold <= 0.f) M.lifeGhost = Approach(M.lifeGhost, frac, 3.f, dt);
    if (M.lifeGhost < frac) M.lifeGhost = frac;
    M.life = frac;
    if (fabsf(s.energy - M.energy) > 0.5f) M.eng.Poke();
    M.energy = s.energy;
    if (s.vs != M.vs) { M.vit.Poke(); M.eng.Poke(); M.vs = s.vs; }

    bool low = s.lowWarn || frac < 0.3f;
    float idleV = frac >= 0.999f ? 0.f : S.idle;
    if (low) M.vit.Poke();
    float av = M.vit.Step(dt, idleV);
    if (s.energyState == 1) M.eng.Poke();
    float ae = M.eng.Step(dt, S.idle);
    if (av < ae * 0.6f) av = ae * 0.6f;  // keep the pair readable together

    float w = Px(360), hh = Px(s.vs ? 14 : 10), he = Px(s.vs ? 10 : 6);  // in a VS the suit runs on T-ENG: thicker
    if (s.vs) ae = fmaxf(ae, 0.9f);
    ImVec2 base(F.x0 + F.m, F.y1 - F.m);
    // T-ENG: bar + number, at the bottom
    float eFrac = s.energyMax > 0 ? s.energy / s.energyMax : 0.f;
    ImU32 ec = s.energyState == 1 ? kRed : colHud::Orange;
    float ep = s.energyState == 1 ? Pulse(1.2f) : 1.f;
    Bar(ImVec2(base.x, base.y - he), w, he, eFrac, eFrac, ec, ec, ae * ep, 1);
    char et[48];
    sprintf_s(et, "%d", (int)s.energy);
    float ny = base.y - he - FontSize(Font::Item) - Px(6);
    HText(Font::Small, ImVec2(base.x, ny + FontSize(Font::Item) - FontSize(Font::Small) - Px(2)),
          Alpha(s.energyState == 1 ? kRed : colHud::OrangeText, ae), s.energyState == 1 ? "T-ENG LOW" : "T-ENG", Px(1.5f));
    HText(Font::Item, ImVec2(base.x + w, ny), Alpha(s.energyState == 2 ? colHud::Ice : colHud::OrangeText, ae), et, 0, 1.f);
    // health
    float hy = ny - Px(10) - hh;
    ImU32 hc = low ? kRed : colHud::Ice;
    Bar(ImVec2(base.x, hy), w, hh, frac, M.lifeGhost, hc, colHud::Orange, av * (low ? Pulse(1.5f) : 1.f), s.vs ? 12 : 10);
    HText(Font::Small, ImVec2(base.x, hy - FontSize(Font::Small) - Px(4)), Alpha(low ? kRed : colHud::Ice, av),
          s.vs ? "VITAL SUIT" : "HEALTH", Px(1.5f));
}

void LearnName(BYTE* unit) {  // plain C under __try
    if (Lp1PlasmaIs(unit)) return;
    __try { strncpy_s(g_learned[unit[0x1E]][unit[0x1C] & 15], g_noticeName, _TRUNCATE); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void ArmAmmo(BYTE* w, int* count, bool* inf) {  // plain C under __try
    __try {
        *count = *(short*)(w + 0x20FE);
        BYTE* prm = *(BYTE**)(w + 0x2184);
        *inf = (prm && *(short*)(prm + 0x34) == -1) || *count < 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { *count = 0; *inf = false; }
}

bool IsEquipment(const Slot& sl) {  // grenades (models 0x15..0x23) and the T-ENG Supplier (0x0A / icon 0x2C)
    if (sl.icon == 0x2C) return true;
    if (!sl.unit) return false;
    BYTE m = sl.unit[0x1E];
    return m == 0x0A || (m >= 0x15 && m <= 0x23);
}

// Weapon panel: only real guns, in a fixed place; equipment has its own fixed list (Chris: "equipment takes over the
// main weapon spot"). With equipment in your hand the gun you'll go back to stays in the main spot.
Slot g_lastGun;  // the gun shown last (kept while equipment is in hand); LiveUnit 2026-11-30: file scope (HudAreaExit)
void DrawWeapons(const State& s, float dt) {
    Slot& lastGun = g_lastGun;
    bool equipInHand = IsEquipment(s.right[0]) || s.aim == 5;
    const Slot* gunP = nullptr;
    const Slot* stowP = nullptr;
    // the gun in the main spot: the hand weapon, or with equipment drawn the last gun you held (never the stowed one:
    // that swap made the panel's gun change and LP2's "Equipped / T-ENG Supplier" notice got learned as its name)
    if (!equipInHand) { gunP = &s.right[0]; if (s.right[1].has && !IsEquipment(s.right[1])) stowP = &s.right[1]; }
    if (gunP && gunP->has) lastGun = *gunP;
    const Slot& h = gunP && gunP->has ? *gunP : lastGun;
    if (equipInHand && s.right[1].has && !IsEquipment(s.right[1]) && s.right[1].unit != lastGun.unit) stowP = &s.right[1];
    if (h.count != M.handCount || h.icon != M.handIcon || h.unit != M.hand) {
        if (h.unit != M.hand && !g_sample) { M.swapT = 0.f; M.handChange = Now(); }   // (the preview: no swap slide)
        M.wpn.Poke();
    }
    bool magOk = !equipInHand && s.magShown;  // LP2's magazine follows the item in hand
    if (magOk && s.magPct != M.magPct) M.wpn.Poke();
    if (s.left[0].count != M.leftCount) M.wpn.Poke();
    if (equipInHand != M.equipInHand) { M.wpn.Poke(); M.equipInHand = equipInHand; }
    M.handCount = h.count; M.handIcon = h.icon; M.hand = h.unit; M.magPct = s.magPct; M.leftCount = s.left[0].count;
    M.swapT += dt;
    // LP2's dropped notice: a real weapon change ("Equipped / Rifle") lights the panel and teaches us the gun's name;
    // anything else (data post, respawn ...) is shown as a short line by DrawToast, never as a weapon name
    ULONGLONG nt = g_noticeTick;
    if (s.left[0].unit != M.equip || equipInHand != M.equipInHandSeen) { M.equipChange = Now(); M.equip = s.left[0].unit; M.equipInHandSeen = equipInHand; }
    auto closeTo = [&](ULONGLONG t) { return t && nt && (t > nt ? t - nt : nt - t) < 1500; };
    // a weapon notice = the real hand gun changed around it and no equipment switch / draw happened around it
    bool equipNotice = closeTo(M.handChange) && !closeTo(M.equipChange) && !equipInHand && gunP == &s.right[0];
    if (equipNotice && Now() - nt < 300) { M.wpn.Poke(); M.swapT = 0.f; }
    if (!g_sample && g_noticeName[0] && equipNotice && h.unit && !IsEquipment(h)) {
        LearnName(h.unit);
        g_noticeName[0] = 0;
        g_noticeClaimed = nt;
    }
    bool lowAmmo = h.color == 2 || (magOk && s.magColor >= 2);
    if (lowAmmo) M.wpn.Poke();
    float a = M.wpn.Step(dt, S.idle);
    if (a <= 0.01f) return;

    float rx = F.x1 - F.m, by = F.y1 - F.m;
    char num[16];
    if (s.vs) {
        // Vital Suit: both arms, read from each arm weapon itself (the VS's own slots: right +0x1688, left +0x168C):
        // ammo +0x20FE live, unlimited when its parameter block (+0x2184) has -1 at +0x34 (LP2's own test,
        // 0x00C7A820) -> "∞"; the arm gauge (heat / charge / magazine, 0..100) and its colour are what LP2 sends to
        // its VS reticle (mc_Target.setMagazineValueVSL/VSR, setMagazineColorVSL/VSR). The suit's T-ENG is the big
        // bar on the left (DrawVitals makes it prominent in a VS).
        const Slot* arms[2] = {&s.left[0], &s.right[0]};
        const char* side[2] = {"L", "R"};
        const char* gaugeKey[2] = {"mc_Target.setMagazineValueVSL", "mc_Target.setMagazineValueVSR"};
        const char* colorKey[2] = {"mc_Target.setMagazineColorVSL", "mc_Target.setMagazineColorVSR"};
        float colW = Px(190);
        for (int i = 0; i < 2; i++) {
            float x = rx - (1 - i) * colW;
            const Slot& sl = *arms[i];
            if (!sl.unit) continue;
            int count = 0;
            bool inf = false;
            ArmAmmo(sl.unit, &count, &inf);
            // LP2's own 'unlimited' state for this slot (colour 6): e.g. 1-08 / 1-14 make the machine gun (0x30) and the
            // VS gatling (0x41) unlimited, the 400 rounds at +0x20FE then never drop (Chris saw a frozen "400")
            // (AmmoHud 2026-11-28: on LP1 stages lp1_pickups.cpp turns that off for the MG, whose rounds count again)
            if (sl.color == 6) inf = true;
            float ty2 = by - FontSize(Font::Title);
            if (inf) {
                float r = FontSize(Font::Title) * 0.22f, cy = ty2 + FontSize(Font::Title) * 0.55f, th = fmaxf(1.f, Px(3));
                for (int k = 0; k < 2; k++) {
                    ImVec2 c2(x - r - k * 2 * r, cy);
                    F.dl->AddCircle(ImVec2(c2.x + 1, c2.y + 1), r, Alpha(kShadow, a), 24, th);
                    F.dl->AddCircle(c2, r, Alpha(colHud::Ice, a), 24, th);
                }
            } else {
                sprintf_s(num, "%d", count);
                HText(Font::Title, ImVec2(x, ty2), Alpha(count == 0 ? kRed : colHud::Ice, a), num, 0, 1.f);
            }
            char lab[48];
            sprintf_s(lab, "%s  %s", side[i], sl.name);
            float ny = ty2 - FontSize(Font::Small) - Px(10);
            HText(Font::Small, ImVec2(x, ny), Alpha(colHud::Ice, a), lab, Px(1.f), 1.f);
            Tap g, gc;
            if (TapGet(gaugeKey[i], &g) && g.n) {
                float fr = g.num[0] / 100.f;
                bool hot = TapGet(colorKey[i], &gc) && gc.n && (((int)gc.num[0] >> 16) & 0xFF) > 200 && (((int)gc.num[0] >> 8) & 0xFF) < 120;
                float bw = Px(150);
                ImU32 bc = hot ? kRed : colHud::Orange;
                Bar(ImVec2(x - bw, ny + FontSize(Font::Small) + Px(2)), bw, Px(4), fr, fr, bc, bc, a, 1);
            }
        }
        return;
    }
    float ga = equipInHand ? a * 0.75f : a;  // the gun waits while you hold equipment    // hand weapon: big count, name above, magazine bar under the name
    float ty = by - FontSize(Font::Title);
    if (h.has) {
        float a = ga;
        if (h.count < 0) strcpy_s(num, "--"); else sprintf_s(num, "%d", h.count);
        ImU32 cc = h.count == 0 ? kRed : lowAmmo ? Alpha(kRed, Pulse(1.2f)) : colHud::Ice;
        if (h.color == 6) {  // LP2's "unlimited" state (e.g. the 1-08 machine gun): an infinity sign
            float r = FontSize(Font::Title) * 0.22f, cy = ty + FontSize(Font::Title) * 0.55f, th = fmaxf(1.f, Px(3));
            for (int k = 0; k < 2; k++) {
                ImVec2 cc2(rx - r - k * 2 * r, cy);
                F.dl->AddCircle(ImVec2(cc2.x + 1, cc2.y + 1), r, Alpha(kShadow, a), 24, th);
                F.dl->AddCircle(cc2, r, Alpha(colHud::Ice, a), 24, th);
            }
        } else
        HText(Font::Title, ImVec2(rx, ty), Alpha(cc, a), num, 0, 1.f);
        float sw = M.swapT < 0.35f ? M.swapT / 0.35f : 1.f;  // name slides in after a swap
        float ny = ty - FontSize(Font::Item) - Px(8);
        HText(Font::Item, ImVec2(rx + (1.f - sw) * Px(30), ny), Alpha(colHud::Ice, a * sw), h.name, Px(1.f), 1.f);
        if (magOk) {
            float bw = Px(180), bh = Px(4);
            float frac = s.magPct / 100.f;
            ImU32 mc = s.magColor >= 2 ? kRed : colHud::Orange;
            Bar(ImVec2(rx - bw, ny + FontSize(Font::Item) + Px(1)), bw, bh, frac, frac, mc, mc, a, 1);
        }
    }
    // stowed weapon and grenades: one small line under the count
    float ly = by + Px(6);
    char line[96] = "";
    if (stowP && stowP->unit) {
        const Slot& st = *stowP;
        if (st.count >= 0) sprintf_s(line, "%s  %d", st.name, st.count); else sprintf_s(line, "%s", st.name);
        HText(Font::Small, ImVec2(rx, ly), Alpha(colHud::Ice, a * 0.9f), line, Px(1.f), 1.f);
        ly += FontSize(Font::Small) + Px(2);
    }
    // equipment (LP2's left slots: 1 = the one in use, then the others): grenades, the T-ENG Supplier (shown as
    // "ENERGY SUPPLIER", Chris's name; icon 0x2C / weapon model 0x0A), ... Every item you hold, the current one
    // highlighted, stacked upwards left of the ammo count.
    float ey = by - FontSize(Font::Small);
    Slot list[4];
    int nl = 0;
    bool handListed = false;
    for (int i = 0; i < 3; i++) {  // equipment only (a gun never shows in this list)
        if (!s.left[i].has || !IsEquipment(s.left[i])) continue;
        list[nl++] = s.left[i];
        if (equipInHand && s.left[i].unit == s.right[0].unit) handListed = true;
    }
    if (equipInHand && !handListed && s.right[0].unit && IsEquipment(s.right[0])) {  // drawn item not in a slot: on top
        for (int k = nl; k > 0; k--) list[k] = list[k - 1];
        list[0] = s.right[0];
        nl++;
    }
    for (int i = 0; i < nl; i++) {
        const Slot& g = list[i];
        bool supplier = g.icon == 0x2C || (g.unit && g.unit[0x1E] == 0x0A);
        const char* nm = supplier ? "ENERGY SUPPLIER" : g.unit && strcmp(g.name, "WEAPON") ? g.name : "GRENADE";
        if (g.count > 0 || (!supplier && g.count == 0)) sprintf_s(line, "%s  x%d", nm, g.count);
        else sprintf_s(line, "%s", nm);
        bool cur = equipInHand ? (g.unit && g.unit == s.right[0].unit) || (s.aim == 5 && g.icon == 0x2C) : g.unit == s.left[0].unit;
        ImU32 c = !supplier && g.count == 0 ? kRed : cur ? colHud::OrangeText : colHud::IceDim;
        HText(Font::Small, ImVec2(rx - Px(230), ey), Alpha(c, a * (cur ? 1.f : 0.9f)), line, Px(1.f), 1.f);
        if (cur) F.dl->AddRectFilled(ImVec2(rx - Px(226), ey + Px(3)), ImVec2(rx - Px(223), ey + FontSize(Font::Small) - Px(2)), Alpha(colHud::Orange, a));
        ey -= FontSize(Font::Small) + Px(3);
    }
}

void DrawReticle(const State& s, float dt) {
    if (S.reticle >= 3) return;
    // Pixel-exact (Chris: "the reticle is not straight"): the centre is one real pixel (cx, cy) = the true screen
    // centre (floor(W/2), floor(H/2)) with the locked reticle, or LP2's sight position (+0xE8/+0xEC, back-buffer
    // pixels, 800,450 at 1600x900) with Reticle=Free. Everything is axis-aligned filled rectangles on whole pixels
    // (no lines, no anti-aliasing), thickness odd, arms the same length on all four sides.
    int cx = (int)(F.W * 0.5f), cy = (int)(F.H * 0.5f);
    if (!feel::g_set.lockedReticle && s.sightX > 0 && s.sightY > 0 && s.sightX < F.W && s.sightY < F.H) {
        cx = s.sightX;
        cy = s.sightY;
    }
    // colour AND shape by what LP2 says the sight is on (never colour alone)
    static const ImU32 kAimCol[2][6] = {
        {colHud::Ice, colHud::Ice, kRed, IM_COL32(60, 224, 208, 255), IM_COL32(74, 168, 255, 255), colHud::Orange},
        {colHud::Ice, colHud::Ice, IM_COL32(230, 159, 0, 255), IM_COL32(240, 228, 66, 255), IM_COL32(86, 180, 233, 255), colHud::Orange}};
    int aim = s.aim >= 1 && s.aim <= 5 ? s.aim : 1;
    ImU32 c = kAimCol[S.colorBlind ? 1 : 0][aim];
    float a = 0.95f;
    int t = (int)lroundf(1.6f * F.s);                 // arm thickness, odd: 1 px at 1080p and below, 3 px at 4K
    if (t < 1) t = 1;
    if (!(t & 1)) t += 1;
    int ht = (t - 1) / 2;                             // pixels on each side of the centre row / column
    int gap = (int)lroundf(7.f * F.s), len = (int)lroundf(8.f * F.s);
    if (gap < 3) gap = 3;
    if (len < 4) len = 4;
    // a rectangle of whole pixels [x0, x1) x [y0, y1)
    auto box = [&](int x0, int y0, int x1, int y1, ImU32 col) {
        F.dl->AddRectFilled(ImVec2((float)x0, (float)y0), ImVec2((float)x1, (float)y1), col);
    };
    auto shape = [&](int grow, ImU32 col) {  // grow = outline width (high contrast), drawn first in the dark colour
        if (S.reticle == 0) {
            box(cx - gap - len - grow, cy - ht - grow, cx - gap + grow, cy + ht + 1 + grow, col);            // left
            box(cx + 1 + gap - grow, cy - ht - grow, cx + 1 + gap + len + grow, cy + ht + 1 + grow, col);    // right
            box(cx - ht - grow, cy - gap - len - grow, cx + ht + 1 + grow, cy - gap + grow, col);            // top
            box(cx - ht - grow, cy + 1 + gap - grow, cx + ht + 1 + grow, cy + 1 + gap + len + grow, col);    // bottom
            box(cx - ht - grow, cy - ht - grow, cx + ht + 1 + grow, cy + ht + 1 + grow, col);                // centre
        } else if (S.reticle == 1) {
            int d = ht + 1;  // a 3x3 (5x5 ...) square dot
            box(cx - d - grow, cy - d - grow, cx + d + 1 + grow, cy + d + 1 + grow, col);
        } else {
            // circle: drawn without anti-aliasing so it stays crisp and symmetric about the centre pixel
            ImDrawListFlags fl = F.dl->Flags;
            F.dl->Flags &= ~(ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex | ImDrawListFlags_AntiAliasedFill);
            float R = (float)(gap + len / 2);
            F.dl->AddCircle(ImVec2(cx + 0.5f, cy + 0.5f), R, col, 64, (float)(t + 2 * grow));
            F.dl->Flags = fl;
            box(cx - ht - grow, cy - ht - grow, cx + ht + 1 + grow, cy + ht + 1 + grow, col);
        }
    };
    // the extra mark per state: enemy = four corner brackets, friendly = a "hold fire" bar under the sight,
    // grapple / use = a small hook under-right, T-ENG = a dot ring
    auto mark = [&](int grow, ImU32 col) {
        int o = gap + len + 3, k = len / 2 + 1;
        if (aim == 2) {
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sy = -1; sy <= 1; sy += 2) {
                    int x = sx < 0 ? cx - o : cx + 1 + o - t, y = sy < 0 ? cy - o : cy + 1 + o - t;
                    int hx0 = sx < 0 ? x : x + t - k, vy0 = sy < 0 ? y : y + t - k;
                    box(hx0 - grow, y - grow, hx0 + k + grow, y + t + grow, col);
                    box(x - grow, vy0 - grow, x + t + grow, vy0 + k + grow, col);
                }
        } else if (aim == 4) {
            int y = cy + 1 + gap + len + 4;
            box(cx - len - grow, y - grow, cx + 1 + len + grow, y + t + grow, col);
        } else if (aim == 3 && S.colorBlind) {  // grapple: colour alone, the hook mark only for colour-blind play
            int x = cx + gap + 3, y = cy + gap + 3, hl = len + 2;
            box(x - grow, y - grow, x + t + grow, y + hl + grow, col);                 // shank
            box(x - k - grow, y + hl - t - grow, x + t + grow, y + hl + grow, col);    // hook foot
            box(x - k - grow, y + hl - k - grow, x - k + t + grow, y + hl + grow, col); // barb
        }
    };
    if (S.contrast) { shape(1, Alpha(kShadow, a)); mark(1, Alpha(kShadow, a)); }
    shape(0, Alpha(c, a));
    mark(0, Alpha(c, a));
    // magazine arc: the clip, on the right of the sight, while it matters
    if (s.magShown && !s.vs) {
        static Fade arc;
        static int last = -1;
        if (s.magPct != last) arc.Poke();
        last = s.magPct;
        float aa = arc.Step(dt, 0.f, 1.5f) * 0.85f;
        if (s.magColor >= 2 || s.magPct <= 25) aa = 0.85f;
        if (aa > 0.01f) {
            float R = Px(30), a0 = -1.0f, a1 = 1.0f;  // radians, centred on the right
            F.dl->PathArcTo(ImVec2(cx + 0.5f, cy + 0.5f), R, a0, a1, 24);
            F.dl->PathStroke(Alpha(kTrack, aa), 0, fmaxf(1.f, Px(3)));
            float fr = s.magPct / 100.f;
            F.dl->PathArcTo(ImVec2(cx + 0.5f, cy + 0.5f), R, a1 - (a1 - a0) * fr, a1, 24);
            F.dl->PathStroke(Alpha(s.magColor >= 2 ? kRed : colHud::Orange, aa), 0, fmaxf(1.f, Px(3)));
        }
    }
}

void DrawDamage(const State& s) {
    if (!S.damage) return;
    void* cc = HudCam();
    if (!cc) return;
    float fwd[2];
    __try {
        BYTE* cam = *(BYTE**)((BYTE*)cc + 0x50);
        if (!cam) return;
        float* p = (float*)(cam + 0x40);
        float* t = (float*)(cam + 0x60);
        fwd[0] = t[0] - p[0]; fwd[1] = t[2] - p[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    float camYaw = atan2f(fwd[0], fwd[1]);
    ULONGLONG now = Now();
    float cx = F.W * 0.5f, cy = F.H * 0.5f, R = Px(170);
    for (auto& h : g_hits) {
        if (!h.tick || now - h.tick > 1600) continue;
        float age = (now - h.tick) / 1600.f;
        float dx = h.pos[0] - s.pos[0], dz = h.pos[2] - s.pos[2];
        float yaw = camYaw - atan2f(dx, dz);  // 0 = straight ahead (top of the screen), + = to the right (atan2(x,z) grows leftwards)
        float ang = yaw - 1.5707963f;         // ImGui angles: 0 = right, + = clockwise (y down)
        float a = (1.f - age) * (S.calm ? 0.8f : 1.f);
        float half = 0.32f;
        if (S.contrast) {
            F.dl->PathArcTo(ImVec2(cx, cy), R, ang - half, ang + half, 20);
            F.dl->PathStroke(Alpha(kShadow, a), 0, Px(10));
        }
        F.dl->PathArcTo(ImVec2(cx, cy), R, ang - half, ang + half, 20);
        F.dl->PathStroke(Alpha(kRed, a * 0.9f), 0, Px(6));
        F.dl->PathArcTo(ImVec2(cx, cy), R - Px(8), ang - half * 0.5f, ang + half * 0.5f, 12);
        F.dl->PathStroke(Alpha(kRed, a * 0.5f), 0, Px(3));
    }
}

void DrawVignette(const State& s) {
    if (!S.vignette) return;
    float frac = s.life / s.lifeMax;
    if (!(s.lowWarn || frac < 0.3f) || s.life <= 0.f) return;
    float a = (S.calm ? 0.5f : 0.35f + 0.25f * Pulse(0.9f)) * (frac < 0.15f ? 1.f : 0.7f);
    float e = F.H * 0.22f;
    ImU32 r = Alpha(IM_COL32(170, 20, 10, 255), a), z = IM_COL32(170, 20, 10, 0);
    F.dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(F.W, e), r, r, z, z);
    F.dl->AddRectFilledMultiColor(ImVec2(0, F.H - e), ImVec2(F.W, F.H), z, z, r, r);
    F.dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(e, F.H), r, z, z, r);
    F.dl->AddRectFilledMultiColor(ImVec2(F.W - e, 0), ImVec2(F.W, F.H), z, r, r, z);
}

// Battle Gauge (Chris 2026-11-02: a lobby modifier, [Rules] BattleGauge=0/1, default off in LP1 stages, on in LP2):
// the team's shared pool. Shown only while the rule is on and LP2 itself has the gauge up; flashes when it drops,
// turns red when low. Returns the height used (the partner rows go under it).
bool BattleGaugeRule() {
    static ULONGLONG next;
    static bool on = true;
    if (Now() >= next) {  // the host can change it mid-game: re-read once a second
        next = Now() + 1000;
        std::string v = IniStr(L"Rules", L"BattleGauge", "");
        on = v.empty() ? Lp1CurrentTable().empty() : atoi(v.c_str()) != 0;
    }
    return on;
}

float DrawBattleGauge(const State& s, float dt) {
    static float dropT = 99.f, lastPct = -1.f;
    if (!s.teamShown || !BattleGaugeRule()) { lastPct = -1.f; return 0.f; }
    if (lastPct >= 0.f && s.teamPct < lastPct - 0.01f) dropT = 0.f;
    lastPct = s.teamPct;
    dropT += dt;
    bool low = s.teamPct <= 25.f;
    float x = F.x0 + F.m, y = F.y0 + F.m;
    float w = Px(260), h = Px(8);
    float flash = dropT < 1.2f ? (S.calm ? 1.f : 0.5f + 0.5f * cosf(dropT * 6.2831853f * 2.5f)) : 0.f;
    ImU32 c = low ? kRed : colHud::Orange;
    HText(Font::Small, ImVec2(x, y), low ? kRed : colHud::OrangeText, low ? "BATTLE GAUGE LOW" : "BATTLE GAUGE", Px(1.5f));
    char v[16];
    sprintf_s(v, "%d", s.team);
    HText(Font::Small, ImVec2(x + w, y), colHud::Ice, v, 0, 1.f);
    float by = y + FontSize(Font::Small) + Px(4);
    Bar(ImVec2(x, by), w, h, s.teamPct / 100.f, s.teamPct / 100.f, c, c, low ? Pulse(1.f) : 1.f, 1);
    if (flash > 0.f) F.dl->AddRect(ImVec2(x - Px(3), by - Px(3)), ImVec2(x + w + Px(3), by + h + Px(3)), Alpha(colHud::Ice, flash), 0, 0, Px(2));
    return FontSize(Font::Small) + h + Px(22);
}

ImU32 SlotColor(int idx);                              // Nameplates 2026-11-28 (below)
void SlotMark(ImVec2 c, float r, ImU32 col, float a);
void DrawPartners(const State& s, float dt, float top) {
    Partner p[16];
    int n = ReadPartners(s, p, 16);
    if (!n) return;
    static float alpha[16];
    float x = F.x0 + F.m, y = F.y0 + F.m + top;
    float bw = Px(220), bh = Px(5), row = FontSize(Font::Small) + bh + Px(12);
    for (int i = 0; i < n; i++) {
        float frac = p[i].life / p[i].lifeMax;
        bool news = p[i].help || frac < 0.6f || (p[i].dist > 30.f && p[i].dist < 2000.f);
        float target = S.always || news ? 1.f : 0.f;
        if (!g_sample) alpha[i] = Approach(alpha[i], target, news ? 10.f : 2.f, dt);
        float a = g_sample ? 1.f : alpha[i];   // HudScale2: the preview shows its partner at once, the HUD's fades stay
        if (a < 0.01f) continue;
        char d[32];
        if (p[i].dist < 2000.f) sprintf_s(d, "%.0f m", p[i].dist);
        else strcpy_s(d, "--");  // parked off the map (e.g. riding a scripted transport)
        HText(Font::Small, ImVec2(x, y), Alpha(colHud::Ice, a), p[i].name, Px(1.f));
        SlotMark(ImVec2(x - Px(10), y + FontSize(Font::Small) * 0.55f), Px(4), SlotColor(p[i].idx), a);  // Nameplates 2026-11-28: same mark as the nameplate
        HText(Font::Small, ImVec2(x + bw, y), Alpha(colHud::Ice, a), d, 0, 1.f);
        if (p[i].help) {
            float pa = Pulse(1.5f);
            HText(Font::Small, ImVec2(x + bw + Px(12), y), Alpha(colHud::Orange, a * pa), p[i].life <= 0 ? "DOWN" : "HELP", Px(1.5f));
        }
        ImU32 c = frac < 0.3f ? kRed : p[i].vs ? colHud::OrangeText : colHud::Ice;
        Bar(ImVec2(x, y + FontSize(Font::Small) + Px(3)), bw, bh, frac, frac, c, c, a, 5);
        y += row;
    }
}

std::string PlainText(const char* s);
// world (cm) -> screen pixels with the live gameplay camera (uCamera pos +0x40, target +0x60, vertical FOV +0x30 deg)
bool Project(const float w[3], float* sx, float* sy) {
    void* cc = HudCam();
    if (!cc) return false;
    float p[3], t[3], fov;
    __try {
        BYTE* cam = *(BYTE**)((BYTE*)cc + 0x50);
        if (!cam) return false;
        memcpy(p, cam + 0x40, 12);
        memcpy(t, cam + 0x60, 12);
        fov = *(float*)(cam + 0x30);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    float f[3] = {t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 1e-3f || fov <= 1.f || fov >= 170.f) return false;
    for (float& v : f) v /= fl;
    // screen right = forward x up (checked live: the player 1 m up lands on the drawn character, left of centre
    // with the shoulder camera)
    float r[3] = {-f[2], 0.f, f[0]};
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-4f) return false;
    r[0] /= rl; r[2] /= rl;
    // Nameplates 2026-11-28: up = right x forward (was forward x right = DOWN: everything projected was mirrored about
    // the screen's middle line; with a level camera at chest height it went unseen for prompts at 1.2 m. Checked with
    // nameplates: 2 m up drew at the partners' hips, now above their heads)
    float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    float d[3] = {w[0] - p[0], w[1] - p[1], w[2] - p[2]};
    float z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
    if (z < 10.f) return false;  // behind the camera
    float x = d[0] * r[0] + d[1] * r[1] + d[2] * r[2];
    float y = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
    float th = tanf(fov * 0.5f * 3.14159265f / 180.f);
    float aspect = F.W / F.H;
    *sx = F.W * 0.5f * (1.f + x / (z * th * aspect));
    *sy = F.H * 0.5f * (1.f - y / (z * th));
    return true;
}

// ---------------------------------------------------------------- partner nameplates (Nameplates 2026-11-28)
// LP2's own name tags ("3: Death Summer", cyan Flash text): uBattleMessage::vfunc_09 (draw, 0x008B5410) calls
// 0x008B27F0 (__thiscall(viewport, char player), RET 8) for each of the 16 players; it builds "<index+1>: <name>" and
// queues it as a uMessage2 message of style 0x303 (rebuilt every frame; one not re-queued is destroyed). Campaign
// rule (mGameMode 0): every player but you gets one, EXCEPT in area 1-08 (and 1-14 past a point, sGameManager
// +0x5070C), where only players whose index has your parity get one (0x008B2A16: the chapter's two teams 1+3 / 2+4).
// LP1 stages run in the borrowed area 1-08: you are index 0, so only partner index 2 ("3: Death Summer") showed.
// New HUD on: LP2's tags are skipped and ours drawn (DrawNameplates). New HUD off: on LP1 stages the 1-08 rule is
// turned off (the compare's 0x108 becomes 0x7F08, one byte at 0x008B2A18), so every partner gets LP2's tag.
std::atomic<unsigned> g_lp2TagsSkipped, g_lp2TagsShown;
std::atomic<int> g_platesDrawn, g_platesBehind, g_parityPatched;
using NameTag_t = void(__fastcall*)(BYTE* self, void* edx, int viewport, int player);
NameTag_t oNameTag;
void SetParityRule(bool lp2Rule) {  // byte 0x01 (LP2's own 0x108 = area 1-08) or 0x7F (no area matches)
    BYTE want = lp2Rule ? 0x01 : 0x7F;
    BYTE* at = (BYTE*)0x008B2A18;
    if (*at == want) return;
    if (*at != 0x01 && *at != 0x7F) return;  // not the code we know: leave it alone
    DWORD old;
    if (VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old)) {
        *at = want;  // one byte of an immediate: either value is a whole, valid instruction
        VirtualProtect(at, 1, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 1);
        g_parityPatched = lp2Rule ? 0 : 1;
        Log("hud: LP2 name tags: area 1-08 team rule %s", lp2Rule ? "back on (LP2 chapter)" : "off (LP1 stage: every partner gets a tag)");
    }
}
void __fastcall hkNameTag(BYTE* self, void* edx, int viewport, int player) {
    if (S.on) { g_lp2TagsSkipped++; return; }  // ours draw (or PartnerNames=Off: none)
    SetParityRule(!Lp1TablesLoaded());
    g_lp2TagsShown++;
    oNameTag(self, edx, viewport, player);
}

// line of sight camera -> partner, on the game thread (UiHudGameThread): LP2's own sight ray, the one its AI uses in
// cCharParam::inViewRange (0x00F5A420): 0x0083F7A0 __thiscall(sPlanetCollision g 0x018DE7E4; float seg[8] = from xyz,
// 0, to xyz, 0; ignore unit 0; 1; mask 0x187400; -1; -1; char 1; 0), RET 0x20; true = blocked.
struct Los { BYTE* unit; int vis; ULONGLONG tick; };
Los g_los[16];  // by player record index; written on the game thread, read on the Present thread (plain values)
float PlateLift(bool vs) { return vs ? 400.f : 190.f; }  // cm above the unit's origin where its plate sits
bool SightRay(void* coll, float* seg, bool* blocked) {
    using Ray_t = char(__thiscall*)(void*, float*, void*, int, unsigned, int, int, char, int);
    Lp2LockSnap lp2snap;
    __try {
        *blocked = ((Ray_t)0x0083F7A0)(coll, seg, nullptr, 1, 0x187400u, -1, -1, 1, 0) != 0;
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap, "ui_hud.cpp:SightRay")) { return false; }
}
// door hud.rayTest (write 1): one sight ray from 1 m above your character to 4 m below it (through the floor) on the
// next game-thread frame; read = 1 blocked, 0 clear, -1 failed, -9 not run. Checks the ray on any stage.
std::atomic<int> g_rayTestReq{0}, g_rayTest{-9};
void RayTestFrame() {
    if (!g_rayTestReq.exchange(0)) return;
    BYTE* c = g_cockpit;
    float seg[8] = {};
    void* coll = nullptr;
    __try {
        BYTE* rec = c ? *(BYTE**)(c + 0x2C) : nullptr;
        BYTE* ctrl = rec ? *(BYTE**)(rec + 0x480) : nullptr;
        BYTE* body = IsUnit(ctrl) ? *(BYTE**)(ctrl + 0x40) : nullptr;
        coll = *(void**)0x018DE7E4;
        if (!IsUnit(body) || !coll) { g_rayTest = -1; return; }
        float* q = (float*)(body + 0xD0);
        seg[0] = seg[4] = q[0]; seg[2] = seg[6] = q[2];
        seg[1] = q[1] + 100.f; seg[5] = q[1] - 400.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_rayTest = -1; return; }
    bool blocked = false;
    g_rayTest = SightRay(coll, seg, &blocked) ? (blocked ? 1 : 0) : -1;
    Log("hud: sight ray test (you +1 m -> -4 m): %d", g_rayTest.load());
}
void PlatesGameThread() {
    RayTestFrame();
    if (!S.on || S.plates == 0 || !g_cockpit || !CockpitFresh(500)) return;
    static unsigned frame;
    if (++frame % 3) return;  // all partners every third frame (at most 15 short rays)
    void* cc = HudCam();
    if (!cc) return;
    float eye[3];
    BYTE* mine;
    void* coll;
    struct Job { int r; BYTE* unit; float to[3]; } jobs[16];
    int n = 0;
    __try {
        BYTE* cam = *(BYTE**)((BYTE*)cc + 0x50);
        if (!cam) return;
        memcpy(eye, cam + 0x40, 12);
        coll = *(void**)0x018DE7E4;
        if (!coll) return;
        mine = *(BYTE**)(g_cockpit.load() + 0x2C);
        for (int r = 0; r < 16; r++) {
            BYTE* rec = ((BYTE**)0x01852080)[r];
            if (!rec || rec == mine) continue;
            BYTE* ctrl = *(BYTE**)(rec + 0x480);
            if (!IsUnit(ctrl)) continue;
            BYTE* body = *(BYTE**)(ctrl + 0x40);
            if (!IsUnit(body) || (body[0x1F] != 1 && body[0x1F] != 2)) continue;
            Job& j = jobs[n++];
            j.r = r;
            j.unit = body;
            memcpy(j.to, body + 0xD0, 12);
            j.to[1] += PlateLift(body[0x1F] == 2) - 45.f;  // the head (VS: the cockpit), just under the plate
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    for (int i = 0; i < n; i++) {
        Job& j = jobs[i];
        float seg[8] = {eye[0], eye[1], eye[2], 0.f, j.to[0], j.to[1], j.to[2], 0.f};
        bool blocked = false;
        if (!SightRay(coll, seg, &blocked)) continue;
        g_los[j.r].unit = j.unit;
        g_los[j.r].vis = blocked ? 0 : 1;
        g_los[j.r].tick = Now();
    }
}

// slot colours: Okabe-Ito (apart for every kind of colour blindness), by LP2's player index (the number LP2 put in
// front of the name: index + 1)
ImU32 SlotColor(int idx) {
    static const ImU32 k[8] = {IM_COL32(230, 159, 0, 255),   IM_COL32(86, 180, 233, 255), IM_COL32(0, 158, 115, 255),
                               IM_COL32(240, 228, 66, 255),  IM_COL32(204, 121, 167, 255), IM_COL32(0, 114, 178, 255),
                               IM_COL32(213, 94, 0, 255),    IM_COL32(200, 200, 200, 255)};
    return k[(idx < 0 ? 0 : idx) & 7];
}
void SlotMark(ImVec2 c, float r, ImU32 col, float a) {  // a small diamond with a dark rim
    float o = r + fmaxf(1.f, Px(1.5f));
    F.dl->AddQuadFilled(ImVec2(c.x, c.y - o), ImVec2(c.x + o, c.y), ImVec2(c.x, c.y + o), ImVec2(c.x - o, c.y), Alpha(kShadow, a));
    F.dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y), Alpha(col, a));
}

// Our nameplates, Halo style: [diamond in the slot colour] Name, ice white with a dark outline; a thin life bar under
// it only while that partner is hurt; orange HELP / DOWN when they need you. Constant size (reads the same at 16:9 and
// 32:9; no clamping to the screen edge: the compass shows partners off screen). Full within 25 m, 40 % at 90 m, gone
// at 200 m; behind a wall (LP2's sight ray) 40 % and name only. PartnerNames=Aimed: only while the reticle is on (or
// near) the partner, held 1 s, and always while they need help.
struct PlateMem { BYTE* unit = nullptr; float a = 0.f, occ = 0.f, aim = 0.f; };
PlateMem g_plateMem[16];
void DrawNameplates(const State& s, float dt) {
    int drawn = 0, behind = 0;
    struct Plate { const Partner* p; float x, y, w, h, a, occ; } pl[16];
    int np = 0;
    Partner p[16];
    int n = S.plates ? ReadPartners(s, p, 16) : 0;
    bool seen[16] = {};
    float fs = FontSize(Font::Small);
    for (int i = 0; i < n; i++) {
        const Partner& q = p[i];
        if (q.rec < 0 || q.rec >= 16) continue;
        PlateMem& m = g_plateMem[q.rec];
        seen[q.rec] = true;
        if (m.unit != q.unit) m = PlateMem{}, m.unit = q.unit;
        float target = 0.f, x = 0.f, y = 0.f;
        float w[3] = {q.wpos[0], q.wpos[1] + PlateLift(q.vs), q.wpos[2]};
        bool onScreen = q.hasPos && q.dist < 200.f && Project(w, &x, &y) && x > -Px(100) && x < F.W + Px(100) && y > 0.f && y < F.H;
        if (onScreen) {
            float k = (q.dist - 25.f) / 65.f;
            k = k < 0.f ? 0.f : k > 1.f ? 1.f : k;
            target = 1.f - 0.6f * k;
            if (q.dist > 150.f) target *= (200.f - q.dist) / 50.f;
            if (S.plates == 1) {  // Aimed: the reticle (screen centre) near the partner's chest
                float cw[3] = {q.wpos[0], q.wpos[1] + (q.vs ? 200.f : 110.f), q.wpos[2]}, cx, cy;
                float rad = fmaxf(Px(70), F.H * 0.07f);
                bool aimed = Project(cw, &cx, &cy) && fabsf(cx - F.W * 0.5f) < rad && fabsf(cy - F.H * 0.5f) < rad * 1.4f;
                m.aim = aimed || q.help ? 1.f : m.aim - dt;
                if (m.aim <= 0.f) target = 0.f;
            }
        }
        const Los& l = g_los[q.rec];
        bool fresh = l.unit == q.unit && Now() - l.tick < 1000;
        m.occ = Approach(m.occ, fresh && !l.vis ? 1.f : 0.f, 6.f, dt);
        m.a = Approach(m.a, target, target > m.a ? 10.f : 5.f, dt);
        float a = m.a * (1.f - 0.6f * m.occ);
        if (a < 0.02f || !onScreen) continue;
        float nameW = TextWidth(Font::Small, q.name, Px(0.5f));
        float mark = Px(5), gap = Px(7);
        Plate& t = pl[np++];
        t.p = &q;
        t.w = mark * 2.f + gap + nameW;
        t.h = fs + Px(6);
        t.x = floorf(x - t.w * 0.5f);
        t.y = floorf(y - t.h);
        t.a = a;
        t.occ = m.occ;
    }
    for (int r = 0; r < 16; r++) if (!seen[r]) g_plateMem[r] = PlateMem{};
    // nearest first keep their place; farther plates that would overlap move up a row (bunched-up squads)
    for (int i = 0; i < np; i++)
        for (int j = i + 1; j < np; j++)
            if (pl[j].p->dist < pl[i].p->dist) std::swap(pl[i], pl[j]);
    for (int i = 1; i < np; i++)
        for (int tries = 0; tries < 4; tries++) {
            bool hit = false;
            for (int j = 0; j < i; j++)
                if (pl[i].x < pl[j].x + pl[j].w + Px(6) && pl[j].x < pl[i].x + pl[i].w + Px(6) &&
                    pl[i].y < pl[j].y + pl[j].h && pl[j].y < pl[i].y + pl[i].h) { pl[i].y = pl[j].y - pl[i].h; hit = true; }
            if (!hit) break;
        }
    for (int i = np - 1; i >= 0; i--) {  // far ones first, the nearest on top
        const Plate& t = pl[i];
        const Partner& q = *t.p;
        float mark = Px(5), gap = Px(7);
        SlotMark(ImVec2(t.x + mark, t.y + fs * 0.55f), mark, SlotColor(q.idx), t.a);
        HText(Font::Small, ImVec2(t.x + mark * 2.f + gap, t.y), Alpha(colHud::Ice, t.a), q.name, Px(0.5f));
        float frac = q.life / q.lifeMax;
        float under = 1.f - t.occ;  // the bar and the help tag only with a clear view
        if (q.help && under > 0.05f) {
            float pa = Pulse(1.5f);
            HText(Font::Small, ImVec2(t.x + t.w + Px(10), t.y), Alpha(colHud::Orange, t.a * under * pa), q.life <= 0.f ? "DOWN" : "HELP", Px(1.5f));
        }
        if ((frac < 0.995f || q.help) && under > 0.05f) {
            float bw = fmaxf(t.w, Px(60)), bx = t.x + (t.w - bw) * 0.5f;
            ImU32 c = frac < 0.3f ? kRed : colHud::Ice;
            Bar(ImVec2(bx, t.y + fs + Px(3)), bw, fmaxf(2.f, Px(3)), frac, frac, c, c, t.a * under, 1);
        }
        drawn++;
        if (t.occ > 0.5f) behind++;
    }
    g_platesDrawn = drawn;
    g_platesBehind = behind;
}

// the key / button for an LP2 action tag ("<ACT_YACT>"): LP2's own input icon table (sPlanetFlash +0x4A0, +0x24 ->
// entries: +4 tag name, +0xC keyboard icon frame: 67.. = A..Z, 132.. = mouse); controller: the pad button names
int IconFrame(const char* tag, bool* pc) {  // plain C under __try
    int frame = -1;
    *pc = true;
    __try {
        BYTE* spf = *(BYTE**)0x018E0860;  // g_sPlanetFlash
        *pc = spf && *(int*)(spf + 0x484) == 1;
        BYTE** tbl = spf ? *(BYTE***)(spf + 0x4A0 + 0x24) : nullptr;
        for (int i = 0; tbl && i < 48; i++) {
            BYTE* e = tbl[i];
            if (!e) continue;
            const char* nm = *(const char**)(e + 4);
            if (nm && !strcmp(nm, tag)) { frame = *(int*)(e + 0xC); break; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return frame;
}
std::string KeyFor(const std::string& tag, bool* isPad) {
    bool pc = true;
    int frame = IconFrame(tag.c_str(), &pc);
    *isPad = !pc;
    if (!pc) {
        static const struct { const char* t; const char* b; } pad[] = {
            {"<ACT_YACT>", "Y"}, {"<ACT_BACT>", "B"}, {"<ACT_XACT>", "X"}, {"<ACT_JUMP>", "A"}, {"<ACT_SHOT>", "RT"},
            {"<ACT_GRENADE>", "LT"}, {"<ACT_CHWP_R>", "RB"}, {"<ACT_CHWP_L>", "LB"}, {"<ACT_ANCHOR>", "LB"},
            {"<ACT_RELOAD>", "X"}, {"<ACT_EVCAM>", "BACK"}, {"<ACT_PDA>", "BACK"}};
        for (auto& p : pad) if (tag == p.t) return p.b;
        return "";
    }
    // Keys 2026-11-02: LP2's keyboard icon frame = 36 + the key's index in LP2's VK table 0x01372D78 (Backspace, Tab,
    // Enter, L/R Shift, L/R Ctrl, L/R Alt, Esc, Space, PgUp .. Del, 0-9, A-Z, numpad, F1-F12, OEM keys), mouse
    // 132..136 = left, right, middle, wheel up, wheel down (0x00848110). It follows rebinds (LP2's 0x0085F200 redoes
    // the icons), so the prompts show the player's own keys.
    return KeysIconFrameName(frame);
}

struct PromptText { std::string label, key, tag; bool hold = false, pad = false; };
PromptText ParsePrompt(const char* a, const char* b) {
    PromptText p;
    std::string all = std::string(a) + " " + b;
    std::string label;
    for (size_t i = 0; i < all.size();) {
        if (all[i] == '<') {
            size_t e = all.find('>', i);
            std::string tag = all.substr(i, e == std::string::npos ? std::string::npos : e - i + 1);
            if (e == std::string::npos) tag += ">";  // LP2 leaves "<ACT_YACT" unterminated at the end
            if (tag == "<ACT_HOLD>") p.hold = true;
            else if (!tag.compare(0, 5, "<ACT_") && p.key.empty()) { p.key = KeyFor(tag, &p.pad); p.tag = tag; }
            i = e == std::string::npos ? all.size() : e + 1;
            continue;
        }
        label += all[i++];
    }
    p.label = PlainText(label.c_str());
    return p;
}

// One prompt card on the object: every action LP2 offers right now (its mc_actText slots 0..2: e.g. a VS gives
// "Enter" and the arm weapons to take), stacked, each with its own key / button glyph and a hold ring; the first
// (LP2's primary slot) is marked as the selected one. Anchored on the object, clamped on screen, out of the
// subtitle band.
void DrawCard(float x, float y, const std::vector<PromptText>& rows, float a, float hold, const Slot* gets = nullptr) {
    if (rows.empty()) return;
    std::string head;
    if (gets && gets->has && gets->unit) {
        char b[64];
        if (gets->color == 6 || gets->count < 0) sprintf_s(b, "%s", gets->name);  // unlimited: the sign is drawn
        else sprintf_s(b, "%s  %d", gets->name, gets->count);
        head = b;
    }
    float kh = FontSize(Font::Small) + Px(8), rowH = kh + Px(6);
    std::vector<std::string> keys, verbs;
    float kwMax = kh, vwMax = 0;
    for (auto& p : rows) {
        std::string key = p.key.empty() ? "?" : p.key, verb = p.label;
        for (auto& ch : verb) ch = (char)toupper((unsigned char)ch);
        if (p.hold) verb = "HOLD  " + verb;
        kwMax = fmaxf(kwMax, TextWidth(Font::Small, key.c_str()) + Px(12));
        vwMax = fmaxf(vwMax, TextWidth(Font::Small, verb.c_str(), Px(1.f)));
        keys.push_back(key);
        verbs.push_back(verb);
    }
    float headH = head.empty() ? 0.f : FontSize(Font::Small) + Px(10);
    float headW = head.empty() ? 0.f : TextWidth(Font::Small, head.c_str(), Px(1.f)) + (gets->color == 6 ? Px(34) : 0.f);
    float pad = Px(8), w = pad + fmaxf(kwMax + Px(10) + vwMax, headW) + pad, h = pad + headH + rowH * rows.size() - Px(6) + pad;
    float x0 = x + Px(70), y0 = y - h * 0.5f;  // beside the anchor, so the object's centre stays visible
    if (x0 + w > F.x1 - F.m) x0 = x - Px(70) - w;  // no room on the right: the left side
    x0 = fmaxf(F.x0 + F.m, fminf(x0, F.x1 - F.m - w));
    y0 = fmaxf(F.y0 + F.m, fminf(y0, F.y1 - F.H * 0.30f - h));  // never into the subtitle band
    x0 = floorf(x0); y0 = floorf(y0);
    F.dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), Alpha(IM_COL32(6, 10, 16, 150), a), Px(3));
    if (!head.empty()) {  // the weapon this object gives you
        float tw = HTextW(head.c_str());
        HText(Font::Small, ImVec2(x0 + pad, y0 + pad), Alpha(colHud::OrangeText, a), head.c_str(), Px(1.f));
        if (gets->color == 6) {  // infinity sign after the name
            float r = FontSize(Font::Small) * 0.22f, cy = y0 + pad + FontSize(Font::Small) * 0.55f;
            for (int k = 0; k < 2; k++)
                F.dl->AddCircle(ImVec2(x0 + pad + tw + Px(12) + r + k * 2 * r, cy), r, Alpha(colHud::OrangeText, a), 20, fmaxf(1.f, Px(1.5f)));
        }
        F.dl->AddRectFilled(ImVec2(x0 + pad, y0 + pad + FontSize(Font::Small) + Px(4)), ImVec2(x0 + w - pad, y0 + pad + FontSize(Font::Small) + Px(5)),
                            Alpha(colHud::SteelEdge, a));
    }
    for (size_t i = 0; i < rows.size(); i++) {
        float ry = y0 + pad + headH + rowH * i;
        if (i == 0 && rows.size() > 1)  // the selected action
            F.dl->AddRectFilled(ImVec2(x0, ry - Px(2)), ImVec2(x0 + Px(3), ry + kh + Px(2)), Alpha(colHud::Orange, a));
        ImVec2 k0(floorf(x0 + pad), floorf(ry)), k1(floorf(x0 + pad + kwMax), floorf(ry + kh));
        ImVec2 cc((k0.x + k1.x) * 0.5f, (k0.y + k1.y) * 0.5f);
        ImU32 kc = Alpha(i == 0 ? colHud::Ice : colHud::IceDim, a);
        if (rows[i].pad) F.dl->AddCircle(cc, kh * 0.5f, kc, 24, fmaxf(1.f, Px(1.5f)));
        else F.dl->AddRect(k0, k1, kc, Px(2), 0, fmaxf(1.f, Px(1.5f)));
        HText(Font::Small, ImVec2(cc.x, k0.y + (kh - FontSize(Font::Small)) * 0.5f), kc, keys[i].c_str(), 0, 0.5f);
        if (rows[i].hold && i == 0 && hold > 0.001f) {  // only while the button is actually being held
            // progress as a bar along the key box's bottom edge (inside the card; no floating ring)
            float fr = fminf(hold, 1.f);
            F.dl->AddRectFilled(ImVec2(k0.x, k1.y + Px(1)), ImVec2(k1.x, k1.y + Px(3)), Alpha(kTrack, a));
            F.dl->AddRectFilled(ImVec2(k0.x, k1.y + Px(1)), ImVec2(k0.x + (k1.x - k0.x) * fr, k1.y + Px(3)), Alpha(colHud::Orange, a));
        }
        HText(Font::Small, ImVec2(k1.x + Px(10), k0.y + (kh - FontSize(Font::Small)) * 0.5f),
              Alpha(i == 0 ? (rows[i].hold ? colHud::OrangeText : colHud::Ice) : colHud::IceDim, a), verbs[i].c_str(), Px(1.f));
    }
}

// LP2's action prompts (the "other" movie: mc_actText slots 0..2 + mc_actEVENT), drawn on the object instead
void DrawPrompts(const State& s, float dt) {
    static float alpha;
    static std::vector<PromptText> last;
    Tap all, t;
    bool any = TapGet("mc_actText.visibleActTextAll", &all) && all.n && all.num[0] > 0.5f;
    std::vector<PromptText> rows;
    for (int i = 0; any && i < 3; i++) {
        char k[48];
        sprintf_s(k, "mc_actText.visibleActText#%d", i);
        Tap v;
        if (!TapGet(k, &v) || v.n < 2 || v.num[1] < 0.5f) continue;
        sprintf_s(k, "mc_actText.setActText#%d", i);
        if (!TapGet(k, &t)) continue;
        PromptText p = ParsePrompt(t.str, t.str2);
        if (!p.label.empty() || !p.key.empty()) rows.push_back(p);
    }
    bool have = !rows.empty();
    alpha = Approach(alpha, have ? 1.f : 0.f, have ? 14.f : 8.f, dt);
    if (have) last = rows;
    if (alpha < 0.01f) return;
    float hold = 0.f;
    if (TapNum("mc_actEVENT.visibleActRepairGauge", 0, 0.f) > 0.5f) hold = TapNum("mc_actEVENT.setActRepairGauge", 0, 0.f) / 100.f;
    // one card per object: Y-action rows belong to the weapon target, the rest to the ride / post / sign target
    std::vector<PromptText> wepRows, bRows;
    for (auto& p : last) (p.tag == "<ACT_YACT>" && s.hasWep ? wepRows : bRows).push_back(p);
    auto place = [&](const float* at, bool has, const std::vector<PromptText>& rows, const Slot* gets, float fy) {
        if (rows.empty()) return;
        float x, y;
        if (has) {
            float w[3] = {at[0], at[1] + 120.f, at[2]};  // a little above the object's origin
            if (Project(w, &x, &y)) {
                // fade with distance from you (full within 3 m, faint by 15 m)
                float dx = at[0] - s.pos[0], dy = at[1] - s.pos[1], dz = at[2] - s.pos[2];
                float dist = sqrtf(dx * dx + dy * dy + dz * dz) / 100.f;
                float fa = dist < 3.f ? 1.f : dist > 15.f ? 0.35f : 1.f - (dist - 3.f) / 12.f * 0.65f;
                DrawCard(x, y, rows, alpha * fa, hold, gets);
                return;
            }
        }
        // fallback: small, beside the reticle (never over the subtitles)
        DrawCard(F.W * 0.5f + Px(70), F.H * 0.5f + fy, rows, alpha, hold, gets);
    };
    place(s.actWep, s.hasWep, wepRows, &s.right[2], Px(110));
    place(s.hasB ? s.actB : s.act, s.hasB || s.hasAct, bRows, nullptr, Px(190));
}
// data posts (mc_Data, "other" movie): one row of small squares top centre while LP2 shows them; state 1 = yours,
// 2 = enemy / neutral pending (LP2's colours: 1 blue, 2 red, else grey)
void DrawDataPosts() {
    if (TapNum("mc_Data.visiblePostAll", 0, 0.f) < 0.5f) return;
    int ids[16], st[16], n = 0;
    for (int i = 0; i < 16; i++) {
        char k[48];
        sprintf_s(k, "mc_Data.visiblePost#%d", i);
        Tap v;
        if (!TapGet(k, &v) || v.n < 2 || v.num[1] < 0.5f) continue;
        sprintf_s(k, "mc_Data.setPostState#%d", i);
        st[n] = (int)TapNum(k, 1, 0.f);
        sprintf_s(k, "mc_Data.setPostNo#%d", i);
        ids[n] = (int)TapNum(k, 1, (float)(i + 1));
        n++;
    }
    if (!n) return;
    float sz = Px(22), gap = Px(8), w = n * sz + (n - 1) * gap;
    float x = (F.x0 + F.x1) * 0.5f - w * 0.5f, y = F.y0 + F.m;
    for (int i = 0; i < n; i++) {
        ImU32 c = st[i] == 1 ? IM_COL32(74, 168, 255, 255) : st[i] == 2 ? kRed : colHud::IceDim;
        ImVec2 a(floorf(x + i * (sz + gap)), floorf(y)), b(a.x + sz, a.y + sz);
        F.dl->AddRectFilled(a, b, Alpha(IM_COL32(6, 10, 16, 150), 1.f));
        F.dl->AddRect(a, b, c, 0, 0, fmaxf(1.f, Px(2)));
        char t[8];
        sprintf_s(t, "%d", ids[i]);
        HText(Font::Small, ImVec2((a.x + b.x) * 0.5f, a.y + (sz - FontSize(Font::Small)) * 0.5f), c, t, 0, 0.5f);
    }
}

bool ClassDrawn(const char* cls, ULONGLONG within = 250) {  // LP2 drew (or asked to draw) a movie of this class
    bool on = false;
    ULONGLONG now = Now();
    AcquireSRWLockShared(&g_seenLock);
    for (auto& s : g_seen)
        if (s.p.raw() && now - s.drawTick < within && !strcmp(s.cls, cls)) { on = true; break; }
    ReleaseSRWLockShared(&g_seenLock);
    return on;
}

std::string PlainText(const char* s) {  // Flash HTML -> plain text (tags dropped, entities decoded)
    std::string o;
    for (const char* p = s; *p; p++) {
        if (*p == '<') { while (*p && *p != '>') p++; if (!*p) break; continue; }
        if (*p == '&') {
            static const struct { const char* e; char c; } ents[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
            bool done = false;
            for (auto& e : ents) if (!strncmp(p, e.e, strlen(e.e))) { o += e.c; p += strlen(e.e) - 1; done = true; break; }
            if (done) continue;
        }
        o += *p == '\r' ? '\n' : *p;
    }
    while (!o.empty() && (o.back() == ' ' || o.back() == '\n')) o.pop_back();
    while (!o.empty() && (o[0] == ' ' || o[0] == '\n')) o.erase(0, 1);
    return o;
}

// Dialog (radio calls: uIdCall "start" text + "mc_main.npcName.htmlText" speaker) and cutscene subtitles
// (uIdCinesco "set_subtitle"): one or two clean lines low centre, speaker in orange, dark backing, fade in/out.
void DrawSubtitles(float dt) {
    static std::string shown, speaker;
    static float a;
    std::string text, who;
    Tap t;
    if (S.subs && ClassDrawn("uIdCall")) {
        // start(.., "RECEIVING...", line): the first string is the call header, the second the spoken line
        if (TapGet("uIdCall:start", &t)) text = PlainText(t.str2[0] ? t.str2 : t.str);
        if (TapGet("uIdCall:mc_main.npcName.htmlText", &t)) who = PlainText(t.str);
    } else if (S.subs && ClassDrawn("uIdCinesco")) {
        if (TapGet("uIdCinesco:set_subtitle", &t)) text = PlainText(t.str);
    }
    if (!text.empty()) { shown = text; speaker = who; }
    a = Approach(a, text.empty() ? 0.f : 1.f, text.empty() ? 6.f : 12.f, dt);
    // HudScale2 2026-12-24: the preview shows a sample radio line at full strength (the live line's state is kept)
    std::string keepShown = shown, keepSpeaker = speaker;
    float keepA = a;
    struct Back { std::string& s1; std::string& s2; float& a1; std::string v1, v2; float va; bool on;
                  ~Back() { if (on) { s1 = v1; s2 = v2; a1 = va; } } } back{shown, speaker, a, keepShown, keepSpeaker, keepA, g_sample};
    if (g_sample) { shown = "Data post ahead. Activate it to see the area."; speaker = "CENTRAL COMMAND"; a = 1.f; }
    if (a < 0.01f || shown.empty()) return;
    ImFont* font = GetFont(Font::Body);
    float size = FontSize(Font::Body) * S.subSize;
    float maxW = fminf(F.x1 - F.x0 - 2 * F.m, F.H * 1.25f);
    // word wrap into centred lines
    std::vector<std::string> lines;
    std::string cur, word;
    auto width = [&](const std::string& s) { return font->CalcTextSizeA(size, FLT_MAX, 0.f, s.c_str()).x; };
    auto flushWord = [&]() {
        if (word.empty()) return;
        std::string tryLine = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && width(tryLine) > maxW) { lines.push_back(cur); cur = word; }
        else cur = tryLine;
        word.clear();
    };
    for (char ch : shown) {
        if (ch == ' ') flushWord();
        else if (ch == '\n') { flushWord(); if (!cur.empty()) lines.push_back(cur); cur.clear(); }
        else word += ch;
    }
    flushWord();
    if (!cur.empty()) lines.push_back(cur);
    float lh = size * 1.2f;
    float blockW = 0;
    for (auto& l : lines) blockW = fmaxf(blockW, width(l));
    float sh = speaker.empty() ? 0.f : FontSize(Font::Small) + Px(4);
    float blockH = sh + lh * lines.size();
    float cx = (F.x0 + F.x1) * 0.5f;
    float y = F.y1 - F.H * 0.17f - blockH - g_subsLift[g_sample ? 1 : 0];  // above the prompt line and the bottom HUD corners (HudScale2: and above big ones)
    float pad = Px(14);
    F.dl->AddRectFilled(ImVec2(cx - blockW * 0.5f - pad, y - pad * 0.6f), ImVec2(cx + blockW * 0.5f + pad, y + blockH + pad * 0.6f),
                        Alpha(IM_COL32(6, 10, 16, 150), a), Px(3));
    if (!speaker.empty()) {
        HText(Font::Small, ImVec2(cx, y), Alpha(colHud::Orange, a), speaker.c_str(), Px(1.5f), 0.5f);
        y += sh;
    }
    for (auto& l : lines) {
        float w = width(l);
        ImVec2 p(floorf(cx - w * 0.5f), floorf(y));
        F.dl->AddText(font, size, ImVec2(p.x + 1, p.y + 1), Alpha(kShadow, a), l.c_str());
        F.dl->AddText(font, size, p, Alpha(colHud::Ice, a), l.c_str());
        y += lh;
    }
}

ULONGLONG g_postCaptureTick;     // Brief 2026-11-08: the last data post capture by your side (compass glow, notice; LP2's own toast skipped)
// LP2's notices that are not a weapon change (data post activated, respawn ...): one short line top centre, 3 s
void DrawToast() {
    ULONGLONG nt = g_noticeTick;
    if (!nt || g_noticeClaimed == nt || !g_noticeText[0]) return;
    ULONGLONG age = Now() - nt;
    if (age < 600 || age > 3600) return;  // wait: a weapon change may still claim it
    if (S.compass && g_postCaptureTick && (nt > g_postCaptureTick ? nt - g_postCaptureTick : g_postCaptureTick - nt) < 3000)
        return;  // Brief 2026-11-08: LP2's "Activated Data Post" line: the compass glow (+ notice) says it
    float a = age > 3000 ? (3600 - age) / 600.f : 1.f;
    float y = F.y0 + F.m + Px(40);
    if (g_bossBottom > 0.f && Now() - g_bossTick < 200) y = fmaxf(y, g_bossBottom + Px(10));  // Obit 2026-11-06: below the boss bars
    float cx = (F.x0 + F.x1) * 0.5f;
    // Callsign 2026-11-05: the whole notice, never cut: word-wrapped into centred lines when it is wider than the
    // centre of the 16:9 frame (long gamertags / "<killer> killed <name>")
    float maxW = (F.x1 - F.x0) * 0.6f;
    std::vector<std::string> lines;
    std::string cur, word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string tryLine = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && TextWidth(Font::Small, tryLine.c_str(), Px(1.f)) > maxW) { lines.push_back(cur); cur = word; }
        else cur = tryLine;
        word.clear();
    };
    for (const char* p = g_noticeText; *p; p++) { if (*p == ' ') flush(); else word += *p; }
    flush();
    if (!cur.empty()) lines.push_back(cur);
    if (lines.empty()) return;
    float w = 0.f, lh = FontSize(Font::Small) + Px(4);
    for (auto& l : lines) w = fmaxf(w, TextWidth(Font::Small, l.c_str(), Px(1.f)));
    F.dl->AddRectFilled(ImVec2(cx - w * 0.5f - Px(10), y - Px(4)), ImVec2(cx + w * 0.5f + Px(10), y + lh * lines.size()),
                        Alpha(IM_COL32(6, 10, 16, 150), a), Px(3));
    for (auto& l : lines) { HText(Font::Small, ImVec2(cx, y), Alpha(colHud::Ice, a), l.c_str(), Px(1.f), 0.5f); y += lh; }
}

// ---------------------------------------------------------------- compass (replaces LP2's radar box)
// North = LP2's own: its radar compass gets the heading as a frame (mcRader.mc_NWSE.gotoAndStop f); facing heading
// H = 361 - f degrees (checked: camera yaw -80 -> frame 320 = NE, yaw 152 -> frame 196 = 169), so north's world yaw
// = H + camera yaw (yaw = atan2(x, z); it grows to the LEFT). Markers: partners (ice, distance when 30 m+), enemies
// within 80 m (red pips; Akrid / VS bigger), from the move lines. Objectives and data posts: open (notes\hud.md).
float g_northYaw = 321.f * 3.14159265f / 180.f;  // radians; refined from LP2's frame whenever it arrives
bool CamYaw(float* yaw) {  // plain C under __try
    void* cc = HudCam();
    if (!cc) return false;
    __try {
        BYTE* cam = *(BYTE**)((BYTE*)cc + 0x50);
        if (!cam) return false;
        float* p = (float*)(cam + 0x40);
        float* t = (float*)(cam + 0x60);
        *yaw = atan2f(t[0] - p[0], t[2] - p[2]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
struct Pip { float yaw; float dist; int kind; };  // kind 0 partner, 1 enemy, 2 big enemy
int ScanEnemies(const State& s, Pip* out, int max) {  // CHARACTER line 23: Akrid, enemy humans, VS
    int n = 0;
    if (g_sample) { if (max < 2) return 0; out[0] = {0.35f, 25.f, 1}; out[1] = {0.6f, 45.f, 2}; return 2; }   // HudScale2: preview
    __try {
        BYTE* su = *(BYTE**)0x018D0CD0;
        BYTE* u = su ? *(BYTE**)(su + 0x20 + 23 * 0x18 + 0xC) : nullptr;
        for (int guard = 0; u && n < max && guard < 512; guard++, u = *(BYTE**)(u + 0xC)) {
            uint8_t cat = u[0x1F];
            // Akrid and enemy humans (VS left out: an empty parked suit is not a threat; telling a manned one apart
            // needs its pilot pointer: open)
            if (cat != 1 && cat != 3) continue;
            float* q = (float*)(u + 0xD0);
            if (fabsf(q[2]) > 900000.f || fabsf(q[0]) > 900000.f) continue;  // parked off the map
            float dx = q[0] - s.pos[0], dz = q[2] - s.pos[2];
            float d = sqrtf(dx * dx + dz * dz) / 100.f;
            if (d > 80.f) continue;
            if (GetLife(u) <= 0.f) continue;
            out[n].yaw = atan2f(dx, dz);
            out[n].dist = d;
            out[n].kind = cat == 1 ? 1 : 2;
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}
// data posts (Atrium's Tab map: sGameManager +0x52A0 mpDatapost[16], +0x52E0 count; uOm7100 +0x207C capture level
// now, +0x2084 level it's heading to, +0x20AC owning group: -1 neutral, 1 = the players' side in campaign)
struct Post { float yaw, dist; int group; float now, dest; const void* unit; };  // Brief 2026-11-08: + unit (capture glow)
bool GameModeCampaign() {  // sGameManager +0x256 mGameMode: 0 = campaign
    __try { BYTE* gm = *(BYTE**)0x018520C0; return !gm || gm[0x256] == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}
int ReadPosts(const State& s, Post* out, int max) {
    int n = 0;
    if (g_sample) { if (max < 1) return 0; out[0] = {-0.2f, 60.f, -1, 0.f, 0.f, nullptr}; return 1; }   // HudScale2: preview
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm) return 0;
        int cnt = *(int*)(gm + 0x52E0);
        for (int i = 0; i < cnt && i < 16 && n < max; i++) {
            BYTE* u = ((BYTE**)(gm + 0x52A0))[i];
            if (!u || u[0x1F] != 6) continue;  // a data post object (category 06; its unit kind bits are 0, not 1/2)
            if (Lp1PostAsleep(u)) continue;     // Doors 2026-11-25: LP1 hasn't made it (s223's group-70 restart post)
            float* q = (float*)(u + 0xD0);
            float dx = q[0] - s.pos[0], dz = q[2] - s.pos[2];
            out[n].yaw = atan2f(dx, dz);
            out[n].dist = sqrtf(dx * dx + dz * dz) / 100.f;
            out[n].group = *(int*)(u + 0x20AC);
            out[n].now = (float)*(int*)(u + 0x207C);
            out[n].dest = (float)*(int*)(u + 0x2084);
            out[n].unit = u;  // Brief 2026-11-08
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

// Brief 2026-11-08 (Chris: "the compass suggesting a new post has been taken on your side, maybe a sudden glow and drop
// to friendly colour"): a post that turns ours (owner -1 / enemy -> the squad) flashes white-orange with an expanding
// ring, then fades into the friendly blue over ~1.4 s; [UI] ObjectiveNotice adds a small "DATA POST SECURED" under the
// compass for 2 s. LP2 chapters and our LP1 stages (both use LP2's data post objects, sGameManager +0x52A0).
struct PostSeen { const void* unit; bool ours; ULONGLONG capturedAt; };
PostSeen g_postSeen[16];
int g_postSeenN;
float PostGlow(const void* unit, bool ours) {   // 0..1 glow left for this post (1 = just captured)
    ULONGLONG now = Now();
    PostSeen* e = nullptr;
    for (int i = 0; i < g_postSeenN; i++) if (g_postSeen[i].unit == unit) e = &g_postSeen[i];
    if (!e) {
        if (g_postSeenN >= 16) g_postSeenN = 0;
        e = &g_postSeen[g_postSeenN++];
        *e = {unit, ours, 0};   // first sight: no glow for posts already ours
    } else if (ours && !e->ours) {
        e->capturedAt = now;
        g_postCaptureTick = now;
        Log("hud: data post %p taken by your side: compass glow", unit);
    }
    e->ours = ours;
    if (!e->capturedAt) return 0.f;
    float t = (now - e->capturedAt) / 1000.f;
    return t < 1.6f ? 1.f - t / 1.6f : 0.f;
}
ImU32 MixCol(ImU32 a, ImU32 b, float k) {
    auto ch = [&](int sh) { float x = ((a >> sh) & 255) * (1.f - k) + ((b >> sh) & 255) * k; return (ImU32)(x + 0.5f) << sh; };
    return ch(0) | ch(8) | ch(16) | ch(24);
}

void DrawPostNotice(float cx, float y) {   // HudArt 2026-12-24: out of DrawCompass, LP1's classic look uses it too
    if (!S.postNotice || !g_postCaptureTick || Now() - g_postCaptureTick >= 2000 || EnemyNamesLp1Context()) return;
    float t = (Now() - g_postCaptureTick) / 1000.f;
    float na = t < 0.2f ? t / 0.2f : t > 1.5f ? (2.f - t) / 0.5f : 1.f;
    HText(Font::Small, ImVec2(cx, y), Alpha(IM_COL32(150, 205, 255, 255), na * 0.9f), "DATA POST SECURED", Px(1.f), 0.5f);
}
float DrawCompass(const State& s) {
    float camYaw = 0.f;
    if (!g_sample && !CamYaw(&camYaw)) return 0.f;   // HudScale2: the preview faces north-west-ish (g_northYaw set by it)
    Tap t;
    if (!g_sample && TapGet("mcRader.mc_NWSE.gotoAndStop", &t) && t.n) {
        float H = fmodf(361.f - t.num[0] + 720.f, 360.f) * 3.14159265f / 180.f;
        static float lastFrame = -1.f;
        if (t.num[0] != lastFrame) { g_northYaw = H + camYaw; lastFrame = t.num[0]; }  // only fresh frames
    }
    const float span = 3.14159265f * 0.5f;  // ±90 degrees across the strip
    float w = fminf(Px(620), (F.x1 - F.x0) * 0.5f), cx = (F.x0 + F.x1) * 0.5f, y = F.y0 + Px(22);
    float x0 = cx - w * 0.5f, x1 = cx + w * 0.5f;
    auto rel = [&](float worldYaw) {  // + = to your right
        float r = camYaw - worldYaw;
        while (r > 3.14159265f) r -= 6.2831853f;
        while (r < -3.14159265f) r += 6.2831853f;
        return r;
    };
    auto xOf = [&](float r) { return cx + r / span * w * 0.5f; };
    // base line + fade at the ends
    F.dl->AddRectFilledMultiColor(ImVec2(x0, y + Px(14)), ImVec2(cx, y + Px(15)), Alpha(colHud::Ice, 0.f), Alpha(colHud::Ice, 0.5f), Alpha(colHud::Ice, 0.5f), Alpha(colHud::Ice, 0.f));
    F.dl->AddRectFilledMultiColor(ImVec2(cx, y + Px(14)), ImVec2(x1, y + Px(15)), Alpha(colHud::Ice, 0.5f), Alpha(colHud::Ice, 0.f), Alpha(colHud::Ice, 0.f), Alpha(colHud::Ice, 0.5f));
    static const char* kCard[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    for (int i = 0; i < 24; i++) {  // ticks every 15 degrees, letters every 45
        float heading = i * 15.f * 3.14159265f / 180.f;
        float r = rel(g_northYaw - heading);  // heading grows clockwise = to the right
        if (fabsf(r) > span) continue;
        float x = floorf(xOf(r));
        float edge = 1.f - fabsf(r) / span;
        float a = edge < 0.25f ? edge / 0.25f : 1.f;
        if (i % 3 == 0) {
            const char* lab = kCard[i / 3];
            HText(i % 6 == 0 ? Font::Small : Font::Small, ImVec2(x, y - Px(4)), Alpha(i == 0 ? colHud::Orange : colHud::Ice, a), lab, 0, 0.5f);
        } else F.dl->AddRectFilled(ImVec2(x, y + Px(8)), ImVec2(x + fmaxf(1.f, Px(1.5f)), y + Px(14)), Alpha(colHud::Ice, a * 0.8f));
    }
    // centre mark
    F.dl->AddTriangleFilled(ImVec2(cx - Px(5), y + Px(22)), ImVec2(cx + Px(5), y + Px(22)), ImVec2(cx, y + Px(16)), colHud::Orange);
    // partners
    Partner p[16];
    int np = ReadPartners(s, p, 16);
    for (int i = 0; i < np; i++) {
        if (p[i].dist >= 2000.f || !p[i].hasPos) continue;
        float r = rel(p[i].yaw);
        if (fabsf(r) > span) r = r > 0 ? span : -span;  // off the strip: pinned to its end
        float x = xOf(r);
        F.dl->AddCircleFilled(ImVec2(x, y + Px(26)), Px(4), p[i].help ? colHud::Orange : IM_COL32(74, 168, 255, 255));
        if (p[i].dist > 30.f) {
            char d[16];
            sprintf_s(d, "%.0f", p[i].dist);
            HText(Font::Small, ImVec2(x, y + Px(32)), colHud::Ice, d, 0, 0.5f);
        }
    }
    // data posts: a square (grey neutral, blue ours, red enemy-held), its distance, a ring while it is being taken
    Post posts[16];
    int npo = ReadPosts(s, posts, 16);
    bool campaign = GameModeCampaign();
    for (int i = 0; i < npo; i++) {
        float r = rel(posts[i].yaw);
        bool pinned = fabsf(r) > span;
        if (pinned) r = r > 0 ? span : -span;
        float x = floorf(xOf(r)), sz = Px(5), yy = y + Px(26);
        // campaign: any owner is the squad (1-01 uses group 0, 1-08 group 1); versus: group 1 = ours (open: real team)
        bool ours = posts[i].group >= 0 && (campaign || posts[i].group == 1);
        ImU32 c = posts[i].group < 0 ? colHud::Ice : ours ? IM_COL32(74, 168, 255, 255) : kRed;
        // Brief 2026-11-08: capture glow: white-orange flash, expanding ring, then settles into the friendly blue
        {
            float gl = PostGlow(posts[i].unit, ours);
            if (gl > 0.f) {
                float k = gl * gl;   // fast at first, then a slow settle
                c = MixCol(IM_COL32(74, 168, 255, 255), MixCol(colHud::Orange, IM_COL32(255, 244, 228, 255), gl), k);
                float ring = sz + Px(3) + (1.f - gl) * Px(14);
                F.dl->AddCircleFilled(ImVec2(x, yy), sz + Px(6), Alpha(colHud::Orange, 0.35f * k), 20);
                F.dl->AddCircle(ImVec2(x, yy), ring, Alpha(IM_COL32(255, 230, 200, 255), 0.9f * gl), 24, fmaxf(1.f, Px(2)));
            }
        }
        F.dl->AddRectFilled(ImVec2(x - sz - 1, yy - sz - 1), ImVec2(x + sz + 1, yy + sz + 1), Alpha(kShadow, 0.8f));
        F.dl->AddRect(ImVec2(x - sz, yy - sz), ImVec2(x + sz, yy + sz), Alpha(c, pinned ? 0.6f : 1.f), 0, 0, fmaxf(1.f, Px(2)));
        if (posts[i].group >= 0) F.dl->AddRectFilled(ImVec2(x - sz + Px(2), yy - sz + Px(2)), ImVec2(x + sz - Px(2), yy + sz - Px(2)), Alpha(c, 0.8f));
        if (posts[i].dest > posts[i].now + 0.5f || (posts[i].now > 0.f && posts[i].now < posts[i].dest)) {  // being taken
            float fr = posts[i].dest > 0.f ? posts[i].now / posts[i].dest : 0.f;
            F.dl->PathArcTo(ImVec2(x, yy), sz + Px(4), -1.5707963f, -1.5707963f + 6.2831853f * fr, 20);
            F.dl->PathStroke(colHud::Orange, 0, fmaxf(1.f, Px(2)));
        }
        if (posts[i].dist >= 10.f) {
            char d[16];
            sprintf_s(d, "%.0f", posts[i].dist);
            float tw = TextWidth(Font::Small, d);
            bool free = true;
            for (int k = 0; k < i; k++) {  // skip a label that would overlap an earlier post's
                float r2 = rel(posts[k].yaw);
                if (fabsf(r2) > span) r2 = r2 > 0 ? span : -span;
                if (posts[k].dist >= 10.f && fabsf(floorf(xOf(r2)) - x) < tw + Px(6)) { free = false; break; }
            }
            if (free) HText(Font::Small, ImVec2(x, yy + sz + Px(3)), Alpha(colHud::Ice, pinned ? 0.6f : 1.f), d, 0, 0.5f);
        }
    }
    // PostArrow 2026-12-23: LP1's arrow to the next data post (rule: ui_postarrow.cpp). LP1 turns a chevron around its
    // radar ring; ours sits under the strip at that post's bearing pointing up at it, pinned to the strip's end and
    // pointing sideways while the post is behind you (more than 90 degrees off). Lost Planet theme: LP1's own picture
    // (lpc\ui\lp1\cockpit\post_arrow.png, the player's files) in LP1's yellow at LP1's size (16 px of 720); other
    // themes: the same chevron drawn in the HUD's orange.
    {
        float ty, pa;
        if (!g_sample && PostArrowUpdate(s.pos, S.postArrow, &ty, &pa)) {
            float r = rel(ty);
            bool pinned = fabsf(r) > span;
            float x = floorf(xOf(pinned ? (r > 0 ? span : -span) : r));
            float h = Px(24.f), cyA = y + Px(62);                    // 16 of 720 px = 24 of 1080
            float ang = pinned ? (r > 0 ? 1.5707963f : -1.5707963f) : 0.f;   // clockwise on screen, 0 = up
            float ca = cosf(ang), sa = sinf(ang);
            auto P = [&](float px, float py) { return ImVec2(x + px * ca - py * sa, cyA + px * sa + py * ca); };
            ID3D11ShaderResourceView* pic = ThemeLp() ? UiPicture(PostArrowPicture()) : nullptr;
            if (pic) {
                // the chevron = rows 6..16 of LP1's 16 x 104 sprite (the rest is the transparent stem to the radar
                // centre): rows 4..20 drawn as a square; LP1's colour 224, 220, 48 multiplies the white picture
                const float v0 = 4.f / 104.f, v1 = 20.f / 104.f;
                F.dl->AddImageQuad((ImTextureID)pic, P(-h * 0.5f, -h * 0.5f), P(h * 0.5f, -h * 0.5f), P(h * 0.5f, h * 0.5f),
                                   P(-h * 0.5f, h * 0.5f), ImVec2(0, v0), ImVec2(1, v0), ImVec2(1, v1), ImVec2(0, v1),
                                   Alpha(IM_COL32(224, 220, 48, 255), pa));
            } else {
                ImU32 c = Alpha(colHud::Orange, fminf(1.f, pa / 0.878f)), sh = Alpha(kShadow, 0.7f * pa);
                float w = h * 0.42f, t = fmaxf(1.f, Px(2.5f));
                for (int k = 0; k < 2; k++) {   // two stacked chevrons, like LP1's
                    float oy = -h * 0.30f + k * h * 0.36f;
                    ImVec2 pts[3] = {P(-w, oy + w * 0.8f), P(0, oy), P(w, oy + w * 0.8f)};
                    F.dl->AddPolyline(pts, 3, sh, 0, t + Px(2));
                    F.dl->AddPolyline(pts, 3, c, 0, t);
                }
            }
        }
    }
    // Brief 2026-11-08: "DATA POST SECURED", small, under the compass, 2 s ([UI] ObjectiveNotice)
    // HudFeel 2026-12-02 (m01-HU11): not on LP1 stages: LP1 shows no capture text (measured in LP1h, s104's first post:
    // the T-ENG number counts up, Luka's radio line comes, nothing else; work\scratch\hudfeel\lp1_post_after_sheet.png)
    static ULONGLONG s_postLogged;   // which Flash movies LP2 draws 0.4 s after a capture (diagnostics, once per capture)
    if (g_postCaptureTick && g_postCaptureTick != s_postLogged && Now() - g_postCaptureTick > 400) {
        s_postLogged = g_postCaptureTick;
        char cls[400];
        HudDrawnClasses(cls, sizeof(cls), 300);
        Log("hud: data post captured: Flash drawn now: %s", cls[0] ? cls : "(none)");
    }
    DrawPostNotice(cx, y + Px(50));
    Pip en[48];
    int ne = ScanEnemies(s, en, 48);
    for (int i = 0; i < ne; i++) {
        float r = rel(en[i].yaw);
        if (fabsf(r) > span) continue;
        float x = xOf(r), sz = en[i].kind == 2 ? Px(4.5f) : Px(3);
        float a = en[i].dist < 40.f ? 1.f : 1.f - (en[i].dist - 40.f) / 40.f * 0.6f;
        F.dl->AddTriangleFilled(ImVec2(x - sz, y + Px(16) - sz * 2), ImVec2(x + sz, y + Px(16) - sz * 2), ImVec2(x, y + Px(16)), Alpha(kRed, a));
    }
    return Px(48);
}

// ---------------------------------------------------------------- boss / ship bars
// LP2's boss: the cockpit's mpBoss (+0x1CC8); LP2's own gauge reads its vfuncs +0x650 / +0x64C (life now / max) and
// shows mc_BOSS while +0x1C94 is set. Without a boss unit LP2 shows an area gauge (sInfoManager mGame +0x8098 = max).
// LP1 bosses come from Forge's mission runtime (Lp1MissionBosses). Name, thin bar, the number, a lingering chunk.
using GetF_t = float(__thiscall*)(void*);
bool BossLife(BYTE* u, float* cur, float* max) {  // plain C under __try
    Lp2LockSnap lp2snap1605;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        if (!IsUnit(u)) return false;
        void** vt = *(void***)u;
        float a = ((GetF_t)vt[0x650 / 4])(u), b = ((GetF_t)vt[0x64C / 4])(u);
        if (!(b > 0.f) || a > b * 1.01f) { a = GetLife(u); b = *(float*)(u + 0x18D4); }  // fall back to mLife / mLifeMax
        if (!(b > 0.f)) return false;
        *cur = a < 0.f ? 0.f : a; *max = b;
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap1605, "ui_hud.cpp:1605")) { return false; }
}
// Cine2 2026-11-06 (Chris: "the boss doesn't have a name"): the name LP1 / LP2 show for that enemy, in the game's
// language, from Obit's table (enemy_names.cpp: s111 uAk40 "Giant Dongo", s223's uAk20 host "Green Eye"); plain C under
// __try (draw thread)
const char* SafeEnemyName(BYTE* u, const char* cls) {
    __try {
        if (u && IsUnit(u)) return EnemyDisplayName(u);
        if (cls && cls[0]) return EnemyDisplayNameById(0, cls);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return "";
}
std::string BossName(BYTE* u, const char* lp1cls) {
    if (const char* n = SafeEnemyName(u, lp1cls)) {   // Cine2 2026-11-06
        if (n[0]) {
            std::string up = n;
            for (auto& c : up) if (c >= 'a' && c <= 'z') c = (char)(c - 32);   // the bar's labels are capitals (ASCII only)
            return up;
        }
    }
    char cls[40] = "";
    if (lp1cls && lp1cls[0]) strncpy_s(cls, lp1cls, _TRUNCATE);
    else if (!DtiName(u, cls, sizeof(cls))) return "BOSS";
    // no display-name table yet (open): Akrid bosses show as "AKRID", VS as "VITAL SUIT", the class for the rest
    if (!strncmp(cls, "uAk", 3)) return "AKRID";
    if (!strncmp(cls, "uVs", 3)) return "VITAL SUIT";
    return "BOSS";
}
void Thousands(char* out, size_t n, int v) {
    char t[24];
    sprintf_s(t, "%d", v);
    int len = (int)strlen(t), o = 0;
    for (int i = 0; i < len && o + 2 < (int)n; i++) {
        out[o++] = t[i];
        int left = len - 1 - i;
        if (left > 0 && left % 3 == 0) out[o++] = ',';
    }
    out[o] = 0;
}
float DrawOneBossBar(float y, const char* label, float cur, float max, bool number, float& ghost, float& hold, float dt) {
    float frac = max > 0.f ? cur / max : 0.f;
    if (frac < 0.f) frac = 0.f;
    if (ghost < frac) ghost = frac;
    if (frac < ghost - 0.0005f && hold <= 0.f) hold = 0.6f;
    hold -= dt;
    if (hold <= 0.f) ghost = Approach(ghost, frac, 2.5f, dt);
    float w = fminf(Px(640), (F.x1 - F.x0) * 0.6f), h = Px(8);
    float x = (F.x0 + F.x1) * 0.5f - w * 0.5f;
    HText(Font::Small, ImVec2(x, y), colHud::Ice, label, Px(2.f));
    if (number) {
        char a[24], b[24], t[64];
        Thousands(a, sizeof(a), (int)ceilf(cur));
        Thousands(b, sizeof(b), (int)ceilf(max));
        sprintf_s(t, "%s / %s", a, b);
        HText(Font::Small, ImVec2(x + w, y), colHud::Ice, t, 0, 1.f);
    } else {
        char t[16];
        sprintf_s(t, "%d%%", (int)ceilf(frac * 100.f));
        HText(Font::Small, ImVec2(x + w, y), colHud::Ice, t, 0, 1.f);
    }
    Bar(ImVec2(x, y + FontSize(Font::Small) + Px(4)), w, h, frac, ghost, frac < 0.25f ? kRed : colHud::Orange, colHud::Ice, 1.f, 1);
    return FontSize(Font::Small) + h + Px(14);
}
// HudFeel 2026-12-02 (m01-HU07): LP1's boss gauge. LP1 (uIdCockpit00, layout parts 122_bosslife_waku /
// 123_bosslife / 128_boss_life_damage, set up at 0x009547F0, drawn by 0x00950CE0): every frame a uCharacter whose
// vtable +0x4C0 says "boss" (1) and +0x2C0 "not dead" registers itself (0x007039F0 from uCharacter::vfunc_43): uAk40
// always (0x006A8C50 returns 1), uAk10 / Green Eye only on s224 once +0x2BF4 > 10 (uAk10::vfunc_304 0x007744B0), so
// Mission 0 has none. The bar = life / max (+0x1218 / +0x1214), a damage trail that drains 1 px per 1/30 s, and a
// shake of +-4 px for 20 frames (1/30 s) after a hit over 50 (0x00951280). Measured from LP1 shots at 1280x720
// (game\LP1k\shots\boss_uAk40_lp1.png, LP1s play_s111_bossend_092.png): bottom centre, bar x 344..937 (46.4 % of
// the width), y 655..671, yellow (247,194,35) at the top to (127,102,16) at the bottom, 2 px white end caps at
// 342 / 938, on a dark plate 322..958 x 649..680; no name, no number; shown from the boss's creation (hive entry).
// Trail colour not seen in any LP1 shot (GUESS: dim red).
struct Lp1Gauge { float ghost = 1.f, shake = 0.f, last = -1.f; unsigned seed = 1; };
float DrawLp1BossGauge(const char* name, float cur, float max, Lp1Gauge& g, float dt) {
    float frac = max > 0.f ? cur / max : 0.f;
    frac = frac < 0.f ? 0.f : frac > 1.f ? 1.f : frac;
    if (g.last >= 0.f && g.last - cur > 50.f) g.shake = 20.f / 30.f;   // LP1: a hit over 50 shakes it for 20 frames
    g.last = cur;
    if (g.ghost < frac) g.ghost = frac;
    float k = (F.x1 - F.x0) / 1280.f;   // LP1's 1280-wide layout over the middle 16:9
    float y720 = F.H / 720.f;
    float barW = 594.f * k, x = (F.x0 + F.x1) * 0.5f - barW * 0.5f;
    g.ghost -= dt * 30.f / 594.f;      // 1 LP1 pixel per 1/30 s
    if (g.ghost < frac) g.ghost = frac;
    float sx = 0.f, sy = 0.f;
    if (g.shake > 0.f && !S.calm) {
        g.shake -= dt;
        g.seed = g.seed * 1103515245u + 12345u; sx = (float)((int)((g.seed >> 16) & 7) - 4) * k;
        g.seed = g.seed * 1103515245u + 12345u; sy = (float)((int)((g.seed >> 16) & 7) - 4) * y720;
    }
    float y0 = 655.f * y720 + sy, h = 16.f * y720;
    x += sx;
    ImDrawList* dl = F.dl;
    // the plate (chamfered like LP1's weapon panels)
    float px0 = x - 22.f * k, px1 = x + barW + 21.f * k, py0 = y0 - 6.f * y720, py1 = y0 + h + 9.f * y720, ch = 8.f * k;
    ImVec2 plate[6] = {ImVec2(px0 + ch, py0), ImVec2(px1, py0), ImVec2(px1, py1 - ch), ImVec2(px1 - ch, py1), ImVec2(px0, py1),
                       ImVec2(px0, py0 + ch)};
    dl->AddConvexPolyFilled(plate, 6, IM_COL32(10, 8, 6, 120));
    float fw = barW * frac, gw = barW * g.ghost;
    if (gw > fw) dl->AddRectFilled(ImVec2(x + fw, y0), ImVec2(x + gw, y0 + h), IM_COL32(170, 52, 24, 220));
    if (fw > 0.f)
        dl->AddRectFilledMultiColor(ImVec2(x, y0), ImVec2(x + fw, y0 + h), IM_COL32(247, 194, 35, 255), IM_COL32(247, 194, 35, 255),
                                    IM_COL32(127, 102, 16, 255), IM_COL32(127, 102, 16, 255));
    float cap = fmaxf(1.f, floorf(2.f * k + 0.5f));
    dl->AddRectFilled(ImVec2(x - cap, y0 - 1.f * y720), ImVec2(x, y0 + h + 1.f * y720), IM_COL32(252, 252, 252, 255));
    dl->AddRectFilled(ImVec2(x + barW, y0 - 1.f * y720), ImVec2(x + barW + cap, y0 + h + 1.f * y720), IM_COL32(252, 252, 252, 255));
    if (name && name[0] && S.lp1BossName) HText(Font::Small, ImVec2(x, py0 - FontSize(Font::Small) - Px(4)), col::Ice, name, Px(2.f));
    return py0;
}
unsigned g_msg2Skipped;   // door hud.lp1Message2Skipped: uMessage2 draws left out on LP1 stages
bool g_lp1BossShown;      // door hud.lp1Boss: LP1's gauge drawn last frame
bool g_lp2BossSkipped;    // door hud.lp2BossSkipped: LP2's own boss / area gauge left out on an LP1 stage

BYTE* g_testBoss;  // HudDebug: a unit shown as the boss (LPC.hudtest "<unit> -1")
BYTE* CockpitBoss() {  // plain C under __try
    __try { return g_cockpit ? *(BYTE**)(g_cockpit.load() + 0x1CC8) : nullptr; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// HudScale2 2026-12-24 (NamesB6's find): LP2 leaves its gauge flags on when the stage changes under them (warp from
// the s111 boss to LP2 1-3: an empty "TARGET 0%" bar stayed). A percent bar at 0 whose value LP2 last set more than
// 2.5 s ago is left out; the short moment at 0 right after a boss dies stays.
int g_bossBars, g_staleGauges;   // door hud.bossBars / hud.staleGauges: bars drawn, stale gauges left out (last frame)
bool GaugeGone(const char* key) {
    Tap t;
    if (!TapGet(key, &t) || !t.n) return false;   // never set: as before (LP2's default 100 %)
    bool gone = t.num[0] <= 0.f && Now() - t.tick > 2500;
    if (gone && TapNum(key, 0, 1.f) <= 0.f) g_staleGauges++;
    return gone;
}
void DrawBoss(const State& s, float dt, float top) {
    static float ghost[6], hold[6];
    g_staleGauges = 0;
    g_bossBars = 0;
    float y = F.y0 + F.m + top;
    int slot = 0;
    // LP2's boss (only while LP2 shows its gauge)
    BYTE* boss = nullptr;
    boss = CockpitBoss();
    bool lp2Gauge = TapNum("mc_BOSS.visibleBossGauge", 0, 0.f) > 0.5f;
    if (g_testBoss) { boss = g_testBoss; lp2Gauge = true; }  // HudDebug test hook
    float cur, max;
    // HudFeel 2026-12-02 (m01-HU07): on an LP1 stage only LP1's bosses get a gauge (the mission runtime's list, LP1's
    // rule: s111 uAk40; no Green Eye bar in Mission 0); LP2's own boss / area / ship gauges stay out
    const bool lp1Stage = S.lp1Boss && !g_testBoss && EnemyNamesLp1Context();
    g_lp2BossSkipped = lp1Stage && (lp2Gauge || TapNum("mc_LastBoss.visibleLastBossGauge", 0, 0.f) > 0.5f ||
                                    TapNum("mc_SHIP.visibleShipGauge", 0, 0.f) > 0.5f);
    g_lp1BossShown = false;
    if (lp1Stage) {
        static Lp1Gauge gauge;
        static void* gaugeUnit;
        void* units[3];
        const char* names[3];
        int n = Lp1MissionBosses(units, names, 3);
        for (int i = 0; i < n && i < 1; i++)   // LP1's cockpit has one boss gauge
            if (BossLife((BYTE*)units[i], &cur, &max) && cur > 0.f) {
                if (gaugeUnit != units[i]) { gauge = Lp1Gauge(); gaugeUnit = units[i]; }
                DrawLp1BossGauge(BossName((BYTE*)units[i], names[i]).c_str(), cur, max, gauge, dt);
                g_lp1BossShown = true;
            }
        g_bossBottom = 0.f;   // the toasts stay at the top
        g_bossTick = Now();
        return;
    }
    if (lp2Gauge && boss && BossLife(boss, &cur, &max)) {
        y += DrawOneBossBar(y, BossName(boss, nullptr).c_str(), cur, max, true, ghost[slot], hold[slot], dt); slot++;
    } else if (lp2Gauge && !GaugeGone("mc_BOSS.setBossGauge")) {  // area gauge (no unit): LP2's percent
        float v = TapNum("mc_BOSS.setBossGauge", 0, 100.f);
        y += DrawOneBossBar(y, "TARGET", v, 100.f, false, ghost[slot], hold[slot], dt); slot++;
    }
    if (TapNum("mc_LastBoss.visibleLastBossGauge", 0, 0.f) > 0.5f && !GaugeGone("mc_LastBoss.setLastBossGauge")) {
        float v = TapNum("mc_LastBoss.setLastBossGauge", 0, 100.f);
        y += DrawOneBossBar(y, "TARGET", v, 100.f, false, ghost[slot], hold[slot], dt); slot++;
    }
    if (TapNum("mc_SHIP.visibleShipGauge", 0, 0.f) > 0.5f && !GaugeGone("mc_SHIP.setShipGauge")) {
        float v = TapNum("mc_SHIP.setShipGauge", 0, 100.f);
        y += DrawOneBossBar(y, "SHIP", v, 100.f, false, ghost[slot], hold[slot], dt); slot++;
    }
    // LP1 stages: the mission runtime's bosses
    void* units[3];
    const char* names[3];
    int n = Lp1MissionBosses(units, names, 3);
    for (int i = 0; i < n && slot < 6; i++)
        if ((BYTE*)units[i] == boss && lp2Gauge) continue;  // lead 2026-11-03: LP2's own gauge already shows it (real uAk40: two bars)
        else if (BossLife((BYTE*)units[i], &cur, &max) && cur > 0.f)
            { y += DrawOneBossBar(y, BossName((BYTE*)units[i], names[i]).c_str(), cur, max, true, ghost[slot], hold[slot], dt); slot++; }
    g_bossBottom = slot ? y : 0.f;   // Obit 2026-11-06: the toast goes below the boss bars
    g_bossBars = slot;
    g_bossTick = Now();
}

// ---------------------------------------------------------------- damage numbers
// From the mLife setter (dev\cheats.cpp hook, game thread): life drops of enemies (Akrid, enemy humans and VS: not
// you, not your partners). Hits on one unit within 250 ms add up. "Big" = one hit of 15 % of its max life or more
// (orange, larger: Akrid thermal weak spots land there); a kill shows "KILL".
// Squad7 2026-12-24: unit is a LiveRef: hits land in the old area's last frames after HudAreaExit and on enemies freed
// mid-stage (the sweep found raw pointers here); only compared (merge hits within 250 ms), never read through
struct DmgNum { LiveRef unit; float pos[3]; float amount; bool big, kill; ULONGLONG tick; };
DmgNum g_dmg[48];
SRWLOCK g_dmgLock = SRWLOCK_INIT;
bool IsPlayerUnit(BYTE* u) {  // plain C under __try
    __try {
        for (int r = 0; r < 16; r++) {
            BYTE* rec = ((BYTE**)0x01852080)[r];
            if (!rec) continue;
            BYTE* ctrl = *(BYTE**)(rec + 0x480);
            if (!ctrl) continue;
            if (*(BYTE**)(ctrl + 0x40) == u || *(BYTE**)(ctrl + 0x4C) == u) return true;
        }
        return u[0x1F] == 1 && (u[0x1E] == 0x22 || u[0x1E] == 0x27);  // uHm22 you, uHm27 partners
    } __except (EXCEPTION_EXECUTE_HANDLER) { return true; }
}
bool UnitInfo(BYTE* u, float* pos, float* max, float* height) {
    __try {
        uint8_t cat = u[0x1F];
        if (cat != 1 && cat != 2 && cat != 3) return false;
        memcpy(pos, u + 0xD0, 12);
        *max = *(float*)(u + 0x18D4);
        *height = cat == 1 ? 190.f : 300.f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void DrawDamageNumbers() {
    ULONGLONG now = Now();
    DmgNum copy[48];
    AcquireSRWLockShared(&g_dmgLock);
    memcpy(copy, g_dmg, sizeof(copy));
    ReleaseSRWLockShared(&g_dmgLock);
    for (auto& d : copy) {
        if (!d.tick || now - d.tick > 1300) continue;
        float age = (now - d.tick) / 1300.f;
        float x, y;
        if (!Project(d.pos, &x, &y)) continue;
        y -= age * Px(60);
        float a = age < 0.7f ? 1.f : (1.f - age) / 0.3f;
        char t[24];
        sprintf_s(t, "%d", (int)ceilf(d.amount));
        Font f = d.big ? Font::Item : Font::Small;
        ImU32 c = d.big ? colHud::Orange : colHud::Ice;
        HText(f, ImVec2(x, y - FontSize(f)), Alpha(c, a), t, 0, 0.5f);
        if (d.kill) HText(Font::Small, ImVec2(x, y + Px(2)), Alpha(kRed, a), "KILL", Px(2.f), 0.5f);
    }
}

// LiveUnit 2026-11-30: the HUD's tables are keyed by unit / movie pointers (only compared, apart from the cockpit and the
// last gun, which are read). At the area exit (game thread = the Present thread, before LP2 frees the old area's units
// and UI movies) they are emptied: a new stage's unit or movie at an old address would inherit the old class name (the
// HudHide list), post state, damage number, nameplate fade or "same gun" check. The cockpit comes back with its first
// update in the new area.
void HudAreaExit() {
    g_cockpit = nullptr;
    AcquireSRWLockExclusive(&g_seenLock);
    for (auto& e : g_seen) e = SeenMovie{};
    ReleaseSRWLockExclusive(&g_seenLock);
    for (auto& e : g_postSeen) e = PostSeen{};
    g_postSeenN = 0;
    AcquireSRWLockExclusive(&g_dmgLock);
    for (auto& d : g_dmg) d = DmgNum{};
    ReleaseSRWLockExclusive(&g_dmgLock);
    for (auto& l : g_los) l = Los{};
    for (auto& m : g_plateMem) m = PlateMem{};
    g_lastGun = Slot{};
    M.hand = nullptr;
    M.equip = nullptr;
}
}  // namespace

// AmmoHud 2026-11-28: door hud.handColor / hud.handCount: what LP2's weapon panel feed gives the hand slot (cockpit
// +0x97 colour: 6 = "unlimited", drawn as the infinity sign; +0xA0 rounds), the values both HUDs show
bool HudAmmoDoorGet(const char* name, double* v) {
    BYTE* c = g_cockpit;
    if (!c || !CockpitFresh(1000)) return false;
    __try {
        if (!strcmp(name, "handColor")) { *v = c[0x97]; return true; }
        if (!strcmp(name, "handCount")) { *v = *(int*)(c + 0xA0); return true; }
        if (!strcmp(name, "leftCount")) { *v = *(int*)(c + 0xB4); return true; }   // Nades 2026-12-23: the grenades' number
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

// Cine2 2026-11-08: for ui_cutscene.cpp (HUD hidden in cut-scenes, subtitles kept)
int g_hudSubsEnd = -1;   // HudFrame: vertex index where the subtitle lines end this frame (-1 = no HUD frame)
const char* HudMovieClass(void* movie) {   // a non-cockpit Flash movie's class (noted by HudFlashDraw), or ""
    static thread_local char cls[40];
    cls[0] = 0;
    AcquireSRWLockShared(&g_seenLock);
    for (auto& e : g_seen) if (e.p.is(movie)) { strcpy_s(cls, e.cls); break; }
    ReleaseSRWLockShared(&g_seenLock);
    return cls;
}
int HudDrawnClasses(char* out, int n, unsigned long long within) {   // "cls cls ..." drawn in the last `within` ms
    out[0] = 0;
    int k = 0;
    ULONGLONG now = Now();
    std::string s;
    AcquireSRWLockShared(&g_seenLock);
    for (auto& e : g_seen)
        if (e.p.raw() && now - e.drawTick < within && s.find(std::string(e.cls) + " ") == std::string::npos) { s += e.cls; s += " "; k++; }
    ReleaseSRWLockShared(&g_seenLock);
    strncpy_s(out, n, s.c_str(), _TRUNCATE);
    return k;
}

// ---------------------------------------------------------------- entry points
// Keys 2026-11-02: the [UI] Hud* options, also re-read live by the settings pages (HUD page); NewHud / HudDebug
// stay start-up switches (HudInstall)
std::atomic<bool> g_lp1Look;   // HudArt 2026-12-24: LP1's classic look draws now (Lp1HudWanted)
// HudScale2 2026-12-24 (Chris: "switch them right to lp2, lp1 or my hud"): [UI] HudStyle = Combined / LP1 / LP2. An old
// LPC.ini without it keeps its NewHud: 0 = LP2 classic, 1 = ours. NewHud is written along (start-up readers).
int ReadHudStyle() {
    std::string v = IniStr(L"UI", L"HudStyle", "");
    if (!_stricmp(v.c_str(), "LP1")) return 1;
    if (!_stricmp(v.c_str(), "LP2")) return 2;
    if (!_stricmp(v.c_str(), "Combined")) return 0;
    return IniInt(L"UI", L"NewHud", 0) ? 0 : 2;
}
void HudReloadSettings() {
    S.style = ReadHudStyle();
    S.on = S.style != 2;   // live: every hook asks S.on per call, LP2's movies draw again at once when it is off
    S.scale = (float)atof(IniStr(L"UI", L"HudScale", "1.0").c_str());
    if (S.scale < 0.5f || S.scale > 2.5f) S.scale = 1.f;
    for (int g = 0; g < HgCount; g++) {   // HudScale2 2026-12-24: size per group, percent (50..200, 100 = as the rest)
        int v = IniInt(L"UI", HudGroupKey(g), 100);
        S.size[g] = (v < 50 ? 50 : v > 200 ? 200 : v) / 100.f;
    }
    for (int p = 0; p < HudPieceCount(); p++) {   // HudScale2 2026-12-24: positions ("dx,dy", 1/1000 of the screen height)
        float x = 0.f, y = 0.f;
        sscanf_s(IniStr(L"UI", HudPieceKey(p), "0,0").c_str(), "%f,%f", &x, &y);
        S.pos[p][0] = fmaxf(-1000.f, fminf(1000.f, x)); S.pos[p][1] = fmaxf(-1000.f, fminf(1000.f, y));
    }
    S.edge = !_stricmp(IniStr(L"UI", L"HudLayout", "Center").c_str(), "Edge");
    S.contrast = IniInt(L"UI", L"HudContrast", 0) != 0;
    S.testBlack = IniInt(L"UI", L"HudTestBlack", 0) != 0;
    S.lp1Boss = IniInt(L"UI", L"Lp1BossBar", 0) != 0;       // HudFeel 2026-12-02; default 0 (Chris 2026-12-06)
    S.lp1BossName = IniInt(L"UI", L"Lp1BossName", 1) != 0;
    S.lp1NoMessage2 = IniInt(L"UI", L"Lp1HideMessage2", 1) != 0;
    auto reticle = [](const std::string& r, int def) {
        return !_stricmp(r.c_str(), "Cross") ? 0 : !_stricmp(r.c_str(), "Dot") ? 1 : !_stricmp(r.c_str(), "Circle") ? 2 : !_stricmp(r.c_str(), "Off") ? 3 : def;
    };
    S.reticle = reticle(IniStr(L"UI", L"HudReticle", "Cross"), 0);
    S.reticleLp1 = reticle(IniStr(L"UI", L"HudReticleLp1", "LP1"), 4);   // LP1's classic look has its own key: LP1's reticle unless one is picked there
    S.calm = IniInt(L"UI", L"HudReduceFlashing", 0) != 0;
    S.always = IniInt(L"UI", L"HudAlways", 0) != 0;
    S.damage = IniInt(L"UI", L"HudDamage", 1) != 0;
    S.vignette = IniInt(L"UI", L"HudVignette", 1) != 0;
    S.colorBlind = IniInt(L"UI", L"HudColorBlind", 0) != 0;
    S.dmgNums = IniInt(L"UI", L"DamageNumbers", 0) != 0;  // the life hook is installed by dev\cheats.cpp
    S.idle = IniInt(L"UI", L"HudIdlePercent", 60) / 100.f;
    S.opacity = (float)atof(IniStr(L"UI", L"HudOpacity", "0.95").c_str());
    if (S.opacity < 0.5f || S.opacity > 1.f) S.opacity = S.opacity < 0.5f ? 0.5f : 1.f;
    S.prompts = IniInt(L"UI", L"HudPrompts", 1) != 0;
    S.compass = IniInt(L"UI", L"HudCompass", 1) != 0;
    S.postArrow = IniInt(L"UI", L"PostArrow", 1) != 0;   // PostArrow 2026-12-23
    S.postNotice = IniInt(L"UI", L"ObjectiveNotice", 1) != 0;  // Brief 2026-11-08
    std::string defKeep = std::string(S.compass ? "" : "radar,") + (S.prompts ? "" : "other,") + "online,area3_1,scope,scope2,trainscope,trainradar";  // Brief 2026-11-08: no "goal" (LP2's objective banner): objectives only in Tab / Start menu (HudKeep=...,goal brings it back)
    std::string keep = IniStr(L"UI", L"HudKeep", defKeep.c_str());
    for (auto& c : keep) c = (char)tolower((unsigned char)c);
    S.keep = 0;
    for (int i = 0; i < MCount; i++) {
        size_t p = keep.find(kMovieName[i]);
        while (p != std::string::npos) {
            size_t e = p + strlen(kMovieName[i]);
            bool startOk = p == 0 || keep[p - 1] == ',' || keep[p - 1] == ' ';
            bool endOk = e == keep.size() || keep[e] == ',' || keep[e] == ' ';
            if (startOk && endOk) { S.keep |= 1u << i; break; }
            p = keep.find(kMovieName[i], p + 1);
        }
    }
    if ((g_lp1Look ? S.reticleLp1 : S.reticle) == 3) S.keep |= 1u << MTarget;  // no reticle of ours: keep LP2's
    if (S.keep & (1u << MRader)) S.keep |= 1u << MRaderTex;  // LP2's radar kept: with its map layer
    S.dropNotices = IniInt(L"UI", L"HudNotices", 0) == 0;
    S.subs = IniInt(L"UI", L"HudSubtitles", 1) != 0;
    S.subSize = (float)atof(IniStr(L"UI", L"HudSubtitleSize", "1.0").c_str());
    if (S.subSize < 0.6f || S.subSize > 2.f) S.subSize = 1.f;
    std::string hide = "," + IniStr(L"UI", L"HudHide", S.subs ? "uIdCall,uIdCinesco" : "") + ",";
    for (size_t p; (p = hide.find(' ')) != std::string::npos;) hide.erase(p, 1);
    if (hide != S.hide) S.hide = hide;
    // Nameplates 2026-11-28: names over partners (ours; LP2's own name tags are skipped with the new HUD)
    std::string pn = IniStr(L"UI", L"PartnerNames", "Always");
    S.plates = !_stricmp(pn.c_str(), "Off") || pn == "0" ? 0 : !_stricmp(pn.c_str(), "Aimed") ? 1 : 2;
}

void HudInstall() {
    AreaExitAddHook(&HudAreaExit, "ui_hud");   // LiveUnit 2026-11-30
    S.debug = IniInt(L"UI", L"HudDebug", 0) != 0;
    if (IniStr(L"UI", L"NewHud", "").empty()) IniWrite(L"UI", L"NewHud", "0");  // make the switch visible in LPC.ini
    HudReloadSettings();
    Log("ui: new HUD %s ([UI] NewHud), scale %.2f, %s, reticle %d, keep LP2 movies 0x%X%s", S.on ? "on" : "off", S.scale,
        S.edge ? "edge" : "center", S.reticle, S.keep, S.debug ? ", tap log on" : "");
    ObitInstall();  // Obit 2026-11-06: death records (killer names); the notice rewrite needs the Flash tap below
    // Nameplates 2026-11-28: LP2's name tags: skipped with the new HUD (ours draw), else every partner gets one on LP1 stages
    HookCode((void*)0x008B27F0, (void*)hkNameTag, (void**)&oNameTag, "uBattleMessage player name tag 0x008B27F0 (hud)");
    // HudScale2 2026-12-24: the hooks go in whatever the style (HUD STYLE switches live; each one passes through while
    // LP2 CLASSIC is on)
    if (S.debug) {
        g_tapLog = _wfsopen((g_gameDir + L"\\hud-tap.log").c_str(), L"w", _SH_DENYNO);  // readable while the game runs
        if (g_tapLog) setvbuf(g_tapLog, nullptr, _IOLBF, 4096);
    }
    HookCode((void*)0x00EE09D0, (void*)hkCockpitUpdate, (void**)&oCockpitUpdate, "uIdCockpitGFx::vfunc_06 0x00EE09D0 (hud)");
    HookCode((void*)0x00F4A390, (void*)hkInvoke, (void**)&oInvoke, "uPlanetFlash invoke 0x00F4A390 (hud)");
    HookCode((void*)0x00F4A550, (void*)hkSetVar, (void**)&oSetVar, "uPlanetFlash set variable 0x00F4A550 (hud)");
    HookCode((void*)0x00EC79A0, (void*)hkAddHit, (void**)&oAddHit, "uIdCockpitDamage add hit 0x00EC79A0 (hud)");
    HookCode((void*)0x00EDF130, (void*)hkRadarIcons, (void**)&oRadarIcons, "uIdCockpitGFx radar icons 0x00EDF130 (hud)");
    HookCode((void*)0x00EC6EA0, (void*)hkDamageDraw, (void**)&oDamageDraw, "uIdCockpitDamage::vfunc_09 0x00EC6EA0 (hud)");
}

void HudLifeChanged(BYTE* u, float before, float after) {
    if (!S.on || !S.dmgNums || !g_cockpit || IsPlayerUnit(u)) return;
    float pos[3], max, height;
    if (!UnitInfo(u, pos, &max, &height)) return;
    pos[1] += height;
    float amount = before - (after < 0.f ? 0.f : after);
    if (amount <= 0.f) return;
    ULONGLONG now = Now();
    AcquireSRWLockExclusive(&g_dmgLock);
    DmgNum* slot = nullptr;
    for (auto& d : g_dmg) if ((BYTE*)d.unit == u && now - d.tick < 250 && !d.kill) { slot = &d; break; }
    if (slot) { slot->amount += amount; memcpy(slot->pos, pos, 12); }
    else {
        slot = &g_dmg[0];
        for (auto& d : g_dmg) if (d.tick < slot->tick) slot = &d;
        slot->unit = u; memcpy(slot->pos, pos, 12); slot->amount = amount; slot->big = false; slot->kill = false;
    }
    slot->tick = now;
    if (max > 0.f && amount >= 0.15f * max) slot->big = true;
    if (after <= 0.f) slot->kill = true;
    ReleaseSRWLockExclusive(&g_dmgLock);
}

bool HudFlashDraw(void* movie) {  // ui_game.cpp's Flash draw hook: true = skip this movie's draw
    int i = MovieIndex(movie);
    if (i < 0) {  // another movie: note it (class, last draw); hide the ones our HUD replaces ([UI] HudHide)
        SeenMovie* e = Seen(movie, true);
        // HudFeel 2026-12-02 (m01-HU11): the white "+500" over you at a data post capture is LP2's uMessage2 (gone with
        // HudHide=uMessage2, still there with uBattleMessage / uIdCutIn hidden; work\scratch\hudfeel\plus500_cmp.png);
        // LP1 shows no number (T-ENG just counts up), so on LP1 stages it isn't drawn
        if (S.on && S.lp1NoMessage2 && !strcmp(e->cls, "uMessage2") && EnemyNamesLp1Context()) { g_msg2Skipped++; return true; }
        if (!S.on || S.hide.empty()) return false;
        char name[44];
        sprintf_s(name, ",%s,", e->cls);
        return S.hide.find(name) != std::string::npos;
    }
    g_drawTick[i] = Now();
    unsigned replaced = kReplaced | (S.prompts ? 1u << MOther : 0u);
    if (S.on && g_lp1Look && (i == MScope || i == MScope2)) return true;   // HudArt 2026-12-24: LP1's own scope is drawn instead (before HudKeep, which lists scope by default)
    return S.on && (replaced & (1u << i)) && !(S.keep & (1u << i));
}

bool HudWantsFrame() {
    g_hudSubsEnd = -1;   // Cine2 2026-11-08 (HudFrame sets it when it draws)
    return S.on && ((g_cockpit && CockpitFresh(500)) || (S.subs && (ClassDrawn("uIdCall") || ClassDrawn("uIdCinesco"))));
}

// HudScale2 2026-12-24: the group the HUD draws now. Its size goes to Px (F.s) and the text scale; the preview also
// keeps the box of what each group drew (screen pixels, before it is shrunk into the preview)
struct GroupTrack { int cur = -1, v0 = 0; bool keep = false; ImVec2 lo[HgCount], hi[HgCount]; bool has[HgCount] = {}; } g_track;
// HudScale2 2026-12-24: big sizes never draw one piece over another. Each piece keeps the box it drew last frame; a
// piece that would run into another one grows less (shrunk about the corner / edge it hangs from), the one with the
// bigger size yields (same size: the later one in kPiece). The radio line moves up over the bottom corners instead.
// Never below 100 % (so at 1.0 nothing changes), and nothing at all while no size is above 100 %.
enum Piece { PcVitals, PcWeapon, PcGauge, PcPartners, PcCompass, PcSubs, PcCount };
enum Anchor { AnTL, AnTR, AnBL, AnBR, AnT, AnB };
const struct { int group, anchor; } kPiece[PcCount] = {
    {HgVitals, AnBL}, {HgWeapon, AnBR}, {HgVitals, AnTL}, {HgNames, AnTL}, {HgRadar, AnT}, {HgRadio, AnB}};
struct Fit {
    ImVec2 lo[PcCount], hi[PcCount];
    bool has[PcCount] = {};
    float limit[PcCount] = {1.f, 1.f, 1.f, 1.f, 1.f, 1.f};
    float lift = 0.f;   // the radio line, pixels up
} g_fit[2];             // [0] the HUD, [1] the preview (its own boxes)
int g_piece = -1, g_pieceV0 = 0;
Fit& CurFit() { return g_fit[g_sample ? 1 : 0]; }
float PieceLimit(int p) { return p >= 0 && p < PcCount ? CurFit().limit[p] : 1.f; }

// HudScale2 2026-12-24: positions. A piece moves by its [UI] HudPos offset (1/1000 of the screen height, so the same
// spot at any resolution and in the preview), and never leaves the screen: the move is cut where its box would reach
// the edge (a piece already past an edge at its own spot is not pushed further)
// A piece that hangs from one side (life / gauge / squad left, weapon right) and is moved past the middle flips: its
// parts mirror about the piece's centre (right-aligned text becomes left-aligned, the count goes to the outer side),
// each text run then mirrored back about its own centre so the letters read normally
void MovePiece(int p) {
    if (p < 0 || p >= PcCount || (S.pos[p][0] == 0.f && S.pos[p][1] == 0.f)) return;
    ImVec2 lo(1e9f, 1e9f), hi(-1e9f, -1e9f);
    for (int i = g_pieceV0; i < F.dl->VtxBuffer.Size; i++) {
        const ImDrawVert& v = F.dl->VtxBuffer[i];
        if (!(v.col & IM_COL32_A_MASK)) continue;
        lo.x = fminf(lo.x, v.pos.x); lo.y = fminf(lo.y, v.pos.y); hi.x = fmaxf(hi.x, v.pos.x); hi.y = fmaxf(hi.y, v.pos.y);
    }
    if (lo.x > hi.x) return;
    float m = F.H * 0.004f;
    float dx = floorf(S.pos[p][0] * F.H / 1000.f + 0.5f), dy = floorf(S.pos[p][1] * F.H / 1000.f + 0.5f);
    dx = fmaxf(fminf(0.f, m - lo.x), fminf(fmaxf(0.f, F.W - m - hi.x), dx));
    dy = fmaxf(fminf(0.f, m - lo.y), fminf(fmaxf(0.f, F.H - m - hi.y), dy));
    int an = kPiece[p].anchor;
    bool leftSide = an == AnTL || an == AnBL, rightSide = an == AnTR || an == AnBR;
    float c = (lo.x + hi.x) * 0.5f, mid = (F.x0 + F.x1) * 0.5f;
    bool flip = (leftSide && c + dx > mid) || (rightSide && c + dx < mid);
    if (flip) {
        for (int i = g_pieceV0; i < F.dl->VtxBuffer.Size; i++) F.dl->VtxBuffer[i].pos.x = 2.f * c - F.dl->VtxBuffer[i].pos.x;
        for (int r = 0; r < g_runN; r++) {
            int a = g_runs[r].v0 > g_pieceV0 ? g_runs[r].v0 : g_pieceV0, b = g_runs[r].v1;
            if (b <= a) continue;
            float rl = 1e9f, rh = -1e9f;
            for (int i = a; i < b; i++) { rl = fminf(rl, F.dl->VtxBuffer[i].pos.x); rh = fmaxf(rh, F.dl->VtxBuffer[i].pos.x); }
            for (int i = a; i < b; i++) F.dl->VtxBuffer[i].pos.x = rl + rh - F.dl->VtxBuffer[i].pos.x;
        }
    }
    for (int i = g_pieceV0; i < F.dl->VtxBuffer.Size; i++) { F.dl->VtxBuffer[i].pos.x += dx; F.dl->VtxBuffer[i].pos.y += dy; }
}
ImVec2 g_pieceLo[2][PcCount], g_pieceHi[2][PcCount];   // last frame's boxes (layout screen: picking, frames)
bool g_pieceHas[2][PcCount];
void PieceClose() {
    int p = g_piece;
    g_piece = -1;
    if (p < 0 || !F.dl) return;
    MovePiece(p);
    Fit& f = CurFit();
    for (int i = g_pieceV0; i < F.dl->VtxBuffer.Size; i++) {
        const ImDrawVert& v = F.dl->VtxBuffer[i];
        if (!(v.col & IM_COL32_A_MASK)) continue;
        if (!f.has[p]) { f.lo[p] = f.hi[p] = v.pos; f.has[p] = true; continue; }
        f.lo[p].x = fminf(f.lo[p].x, v.pos.x); f.lo[p].y = fminf(f.lo[p].y, v.pos.y);
        f.hi[p].x = fmaxf(f.hi[p].x, v.pos.x); f.hi[p].y = fmaxf(f.hi[p].y, v.pos.y);
    }
}
ImVec2 AnchorOf(int an, ImVec2 lo, ImVec2 hi) {
    float x = an == AnTL || an == AnBL ? lo.x : an == AnTR || an == AnBR ? hi.x : (lo.x + hi.x) * 0.5f;
    float y = an == AnTL || an == AnTR || an == AnT ? lo.y : hi.y;
    return ImVec2(x, y);
}
// how far (0..1) the box lo..hi, shrunk about its anchor A, has to shrink to keep gap away from olo..ohi
float FitK(int an, ImVec2 A, ImVec2 lo, ImVec2 hi, ImVec2 olo, ImVec2 ohi, float gap) {
    if (hi.x + gap <= olo.x || ohi.x + gap <= lo.x || hi.y + gap <= olo.y || ohi.y + gap <= lo.y) return 1.f;
    float kx = 0.f, ky = 0.f;
    bool left = an == AnTL || an == AnBL, right = an == AnTR || an == AnBR, top = an == AnTL || an == AnTR || an == AnT;
    if (left) { if (olo.x - gap > A.x && hi.x - A.x > 0.5f) kx = (olo.x - gap - A.x) / (hi.x - A.x); }
    else if (right) { if (ohi.x + gap < A.x && A.x - lo.x > 0.5f) kx = (A.x - ohi.x - gap) / (A.x - lo.x); }
    else {
        float w = (hi.x - lo.x) * 0.5f;
        if (w > 0.5f) kx = olo.x - gap > A.x ? (olo.x - gap - A.x) / w : ohi.x + gap < A.x ? (A.x - ohi.x - gap) / w : 0.f;
    }
    if (top) { if (olo.y - gap > A.y && hi.y - A.y > 0.5f) ky = (olo.y - gap - A.y) / (hi.y - A.y); }
    else if (ohi.y + gap < A.y && A.y - lo.y > 0.5f) ky = (A.y - ohi.y - gap) / (A.y - lo.y);
    float k = fmaxf(kx, ky);
    return k < 0.f ? 0.f : k > 1.f ? 1.f : k;
}
void FitResolve() {
    Fit& f = CurFit();
    bool big = false;
    for (int g = 0; g < HgCount; g++) big |= HudGroupScale(g) > 1.0001f;
    float lim[PcCount], lift = 0.f;
    for (int p = 0; p < PcCount; p++) lim[p] = 1.f;
    if (big) {
        ImVec2 ulo[PcCount], uhi[PcCount];   // each box at its full size (last frame's limit and lift undone)
        for (int p = 0; p < PcCount; p++) {
            if (!f.has[p]) continue;
            ImVec2 lo = f.lo[p], hi = f.hi[p];
            if (p == PcSubs) lo.y += f.lift, hi.y += f.lift;
            ImVec2 A = AnchorOf(kPiece[p].anchor, lo, hi);
            float l = f.limit[p] > 0.05f ? f.limit[p] : 1.f;
            ulo[p] = ImVec2(A.x + (lo.x - A.x) / l, A.y + (lo.y - A.y) / l);
            uhi[p] = ImVec2(A.x + (hi.x - A.x) / l, A.y + (hi.y - A.y) / l);
        }
        float gap = F.H * 0.012f;
        auto size = [](int p) { return HudGroupScale(kPiece[p].group); };
        for (int p = 0; p < PcCount; p++) {
            if (!f.has[p] || p == PcSubs) continue;
            for (int q = 0; q < PcCount; q++) {
                if (q == p || !f.has[q] || q == PcSubs) continue;
                if ((p == PcGauge && q == PcPartners) || (p == PcPartners && q == PcGauge)) continue;  // stacked on purpose
                bool yields = size(p) > size(q) + 0.0001f || (fabsf(size(p) - size(q)) <= 0.0001f && p > q);
                if (!yields) continue;
                ImVec2 A = AnchorOf(kPiece[p].anchor, ulo[p], uhi[p]);
                lim[p] = fminf(lim[p], FitK(kPiece[p].anchor, A, ulo[p], uhi[p], f.lo[q], f.hi[q], gap));
            }
            float floorK = 1.f / size(p);   // never smaller than at 100 %
            if (lim[p] < floorK) lim[p] = floorK;
            if (lim[p] > 1.f) lim[p] = 1.f;
        }
        if (f.has[PcSubs]) {   // the radio line: up over the bottom corners it would cover
            for (int q : {PcVitals, PcWeapon}) {
                if (!f.has[q] || uhi[PcSubs].x + gap <= f.lo[q].x || f.hi[q].x + gap <= ulo[PcSubs].x) continue;
                lift = fmaxf(lift, uhi[PcSubs].y - (f.lo[q].y - gap));
            }
            float maxLift = ulo[PcSubs].y - F.H * 0.30f;   // its top stays below 30 % of the screen
            if (lift > maxLift) lift = maxLift > 0.f ? maxLift : 0.f;
        }
    }
    for (int p = 0; p < PcCount; p++) {
        if (fabsf(lim[p] - f.limit[p]) >= 0.01f || lim[p] == 1.f) f.limit[p] = lim[p];   // small steps: no shimmer
        int k = g_sample ? 1 : 0;
        g_pieceHas[k][p] = f.has[p]; g_pieceLo[k][p] = f.lo[p]; g_pieceHi[k][p] = f.hi[p];
        f.has[p] = false;
    }
    f.lift = fabsf(lift - f.lift) >= 1.f || lift == 0.f ? lift : f.lift; g_subsLift[g_sample ? 1 : 0] = f.lift;
}
void GroupClose() {
    int g = g_track.cur;
    if (!g_track.keep || g < 0 || !F.dl) return;
    for (int i = g_track.v0; i < F.dl->VtxBuffer.Size; i++) {
        const ImDrawVert& v = F.dl->VtxBuffer[i];
        if (!(v.col & IM_COL32_A_MASK)) continue;
        if (!g_track.has[g]) { g_track.lo[g] = g_track.hi[g] = v.pos; g_track.has[g] = true; continue; }
        g_track.lo[g].x = fminf(g_track.lo[g].x, v.pos.x); g_track.lo[g].y = fminf(g_track.lo[g].y, v.pos.y);
        g_track.hi[g].x = fmaxf(g_track.hi[g].x, v.pos.x); g_track.hi[g].y = fmaxf(g_track.hi[g].y, v.pos.y);
    }
}
void Group(int g, bool track = true, int piece = -1) {
    PieceClose();   // first: the group's box then holds the moved piece
    GroupClose();
    float k = HudGroupScale(g) * PieceLimit(piece);
    F.s = k * F.H / 1080.f;
    SetTextScale(k * (g_sample ? g_previewText : 1.f));   // the preview draws at its own size: text follows its height
    g_track.cur = track ? g : -1;
    g_track.v0 = F.dl ? F.dl->VtxBuffer.Size : 0;
    g_piece = piece;
    g_pieceV0 = g_track.v0;
    g_runN = 0;   // text runs of this piece (MovePiece)
}

// HudScale2 2026-12-24: the player HUD below the subtitles, one group after the other (HudFrame and HudPreview)
void DrawBody(const State& s, float dt) {
    bool life = s.drawn[MLife], weapon = s.drawn[MWeapon], target = s.drawn[MTarget], camp = s.drawn[MCampaign];
    bool scope = s.drawn[MScope] || s.drawn[MScope2] || s.drawn[MTrainScope];
    Group(HgVitals, false);   // the vignette covers the screen's edges: not part of the group's box
    if (life && !g_sample) DrawVignette(s);
    Group(HgNames);
    if (life && !g_sample) DrawNameplates(s, dt); else g_platesDrawn = 0, g_platesBehind = 0;  // Nameplates 2026-11-28: under the rest
    Group(HgReticle);
    if (target && !scope && !(S.keep & (1u << MTarget))) DrawReticle(s, dt);
    if (life && s.life > 0.f && !g_sample) DrawDamage(s);
    Group(HgVitals, true, PcVitals);
    if (life) DrawVitals(s, dt);
    Group(HgWeapon, true, PcWeapon);
    if (weapon) DrawWeapons(s, dt);
    Group(HgVitals, true, PcGauge);
    float top = life ? DrawBattleGauge(s, dt) : 0.f;
    Group(HgNames, true, PcPartners);
    if (camp || life) DrawPartners(s, dt, top);
    Group(HgRadar, true, PcCompass);
    float compassH = (S.compass && life && !(S.keep & (1u << MRader))) ? DrawCompass(s) : 0.f;
    Group(HgRadar);
    if ((camp || life) && !g_sample) DrawBoss(s, dt, compassH);
    Group(HgNames);
    if (S.dmgNums && life && !g_sample) DrawDamageNumbers();
    // Obit 2026-11-06: also while you are down (LP2 hides the life movie at your death, so "Killed by ..." was never seen)
    Group(HgRadio);
    if ((life || s.life <= 0.f) && !g_sample) DrawToast();
    Group(HgNames);
    if (!g_sample && S.prompts && s.drawn[MOther] && !(S.keep & (1u << MOther))) { DrawDataPosts(); DrawPrompts(s, dt); }
    PieceClose();
    GroupClose();
    g_track.cur = -1;
    FitResolve();
}

// HudScale2 2026-12-24: sample values for the preview (life 80 %, T-ENG, two guns and grenades, a partner, a radio line)
State SampleState() {
    State s;
    s.valid = true;
    s.life = 800.f; s.lifeMax = 1000.f;
    s.energy = 6500.f; s.energyMax = 9999.f;
    static BYTE fake[3][0x40];   // stand-in weapon units: only their model byte (+0x1E) is read (IsEquipment)
    fake[0][0x1E] = 0x30; fake[1][0x1E] = 0x31; fake[2][0x1E] = 0x15;   // machine gun, shotgun, hand grenade
    Slot& gun = s.right[0];
    gun.unit = fake[0]; s.right[1].unit = fake[1]; s.left[0].unit = fake[2];
    gun.has = true; gun.count = 247; gun.icon = 1; strcpy_s(gun.name, "MACHINE GUN");
    Slot& stow = s.right[1];
    stow.has = true; stow.count = 8; stow.icon = 8; strcpy_s(stow.name, "SHOTGUN");   // LP2's real icon numbers (the LP1 look picks its picture by them; HudArt 12-24)
    Slot& gren = s.left[0];
    gren.has = true; gren.count = 3; gren.icon = 1; strcpy_s(gren.name, "HAND GRENADE");
    s.magShown = true; s.magPct = 60;
    s.aim = 1; s.aimType = 1;
    for (int i : {MLife, MWeapon, MTarget, MCampaign}) s.drawn[i] = true;
    return s;
}

// The preview (settings page, layout screen): the same drawing as in play with SampleState, at the screen's own size
// (W x H, so 16:9 / 32:9 / Center / Edge come out as in play), shrunk into a..b. hl = a group to frame (-1 none).
void Lp1Body(const State& s, float dt);
ULONGLONG g_lp1LookTick;   // HudScale2 2026-12-24: the LP1 look last drew in play (door hud.lp1Look)
void HudPreview(ImDrawList* dl, ImVec2 a, ImVec2 b, float W, float H, float dt, int hl) {
    if (W < 16.f || H < 16.f || b.x - a.x < 8.f || b.y - a.y < 8.f) return;
    if (S.style == 2) {   // HudScale2: LP2 CLASSIC is LP2's own Flash HUD: we can't draw it here, one line says so
        const char* t = "LP2 CLASSIC: Lost Planet 2's own HUD, shown in play";
        float tw = TextWidth(Font::Small, t), fs = FontSize(Font::Small);
        ImVec2 p(floorf((a.x + b.x - tw) * 0.5f), floorf((a.y + b.y - fs) * 0.5f));
        if (tw > b.x - a.x) { t = "LP2's own HUD"; p.x = floorf((a.x + b.x - TextWidth(Font::Small, t)) * 0.5f); }
        Text(dl, Font::Small, p, colHud::IceDim, t);
        return;
    }
    Frame keepF = F;
    Memory keepM = M;
    Slot keepGun = g_lastGun;
    float keepNorth = g_northYaw;
    int keepSubsEnd = g_hudSubsEnd;
    M = Memory();
    for (Fade* f : {&M.vit, &M.eng, &M.wpn, &M.ret, &M.party}) { f->a = 1.f; f->since = 0.f; }
    M.swapT = 99.f;
    g_lastGun = Slot();
    g_northYaw = 0.6f;
    g_sample = true;
    for (int g = 0; g < HgCount; g++) g_track.has[g] = false;
    g_track.keep = true;
    // drawn at the preview's own size (text from the small fonts, crisp), then moved to a; at full size (a..b = the
    // screen) it is the real HUD's picture
    float pw = b.x - a.x, ph = b.y - a.y;
    g_previewText = ph / H;
    F.dl = dl;
    F.W = pw; F.H = ph;
    F.s = S.scale * ph / 1080.f;
    float center = ph * 16.f / 9.f;
    bool wide = pw > center + 2.f;
    F.x0 = !S.edge && wide ? (pw - center) * 0.5f : 0.f;
    F.x1 = !S.edge && wide ? F.x0 + center : pw;
    F.y0 = 0.f; F.y1 = ph;
    F.m = Px(44);
    SetHudText(true);
    int v0 = dl->VtxBuffer.Size;
    dl->PushClipRect(ImVec2(0, 0), ImVec2(pw, ph), false);   // while drawing at the origin: ImGui drops text outside the clip
    dl->AddDrawCmd();   // a command of our own: PushClipRect can merge back into the menu's last one (its rows got our clip)
    int c0 = dl->CmdBuffer.Size - 1;
    Group(HgRadio, true, PcSubs);
    DrawSubtitles(0.f);
    State s = SampleState();
    // HudScale2 2026-12-24: LP1 CLASSIC previews LP1's look (with lpc\ui\hud1 missing ours draws, as in play)
    if (S.style == 1 && Lp1HudReady()) Lp1Body(s, 0.f); else DrawBody(s, 0.f);
    SetTextScale(1.f);
    SetHudText(false);
    g_previewText = 1.f;
    // move to a..b; the commands drawn here clip to a..b; HUD opacity as in play
    const float kx = 1.f, ky = 1.f;
    for (int i = v0; i < dl->VtxBuffer.Size; i++) {
        ImDrawVert& v = dl->VtxBuffer[i];
        v.pos.x = a.x + v.pos.x;
        v.pos.y = a.y + v.pos.y;
        if (S.opacity < 0.999f) {
            ImU32 al = (ImU32)(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * S.opacity);
            v.col = (v.col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
        }
    }
    for (int i = c0 < 0 ? 0 : c0; i < dl->CmdBuffer.Size; i++) dl->CmdBuffer[i].ClipRect = ImVec4(a.x, a.y, b.x, b.y);
    dl->PopClipRect();
    if (hl >= 0 && hl < HgCount && g_track.has[hl]) {   // the selected row's group: an orange frame around what it drew
        float pad = 4.f;
        ImVec2 p0(floorf(a.x + g_track.lo[hl].x * kx) - pad, floorf(a.y + g_track.lo[hl].y * ky) - pad);
        ImVec2 p1(ceilf(a.x + g_track.hi[hl].x * kx) + pad, ceilf(a.y + g_track.hi[hl].y * ky) + pad);
        p0.x = fmaxf(p0.x, a.x); p0.y = fmaxf(p0.y, a.y); p1.x = fminf(p1.x, b.x); p1.y = fminf(p1.y, b.y);
        dl->AddRect(p0, p1, colHud::Orange, 0.f, 0, 2.f);
    }
    g_track.keep = false;
    g_sample = false;
    F = keepF;
    M = keepM;
    g_lastGun = keepGun;
    g_northYaw = keepNorth;
    g_hudSubsEnd = keepSubsEnd;
}

bool Lp1HudWanted();
void HudFrame(ImDrawList* dl, float W, float H, float dt) {
    if (!HudWantsFrame()) return;
    F.dl = dl;
    F.W = W; F.H = H;
    F.s = S.scale * H / 1080.f;
    // HudScale2 2026-12-24: each group draws at HudScale x its own size (Px, and its text through the text scale); the
    // margins stay at HudScale, so a bigger group grows inward from its corner
    struct HudTextScope { ~HudTextScope() { SetTextScale(1.f); SetHudText(false); PieceClose(); } } hudText;
    SetHudText(true);
    float center = H * 16.f / 9.f;
    bool wide = W > center + 2.f;
    F.x0 = !S.edge && wide ? (W - center) * 0.5f : 0.f;
    F.x1 = !S.edge && wide ? F.x0 + center : W;
    F.y0 = 0.f; F.y1 = H;
    F.m = Px(44);
    F.t += dt;
    if (S.testBlack) dl->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(W, H), IM_COL32(0, 0, 0, 255));
    int vtx0 = dl->VtxBuffer.Size;  // HudOpacity: scales the alpha of everything drawn below (see the end)
    struct OpacityScope {
        ImDrawList* dl; int from;
        ~OpacityScope() {
            if (S.opacity >= 0.999f) return;
            for (int i = from; i < dl->VtxBuffer.Size; i++) {
                if (i >= g_lp1Solid[0] && i < g_lp1Solid[1]) continue;   // LP1's scope stays opaque (HudArt 2026-12-24)
                ImU32& col = dl->VtxBuffer[i].col;
                ImU32 a = (ImU32)(((col >> IM_COL32_A_SHIFT) & 0xFF) * S.opacity);
                col = (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
            }
        }
    } opacityScope{dl, vtx0};
    Group(HgRadio, true, PcSubs);
    DrawSubtitles(dt);  // also in cutscenes, where the player HUD is off
    g_hudSubsEnd = dl->VtxBuffer.Size;   // Cine2 2026-11-08: everything after this fades in cut-scenes (ui_main.cpp)
    if (S.debug) {  // HudDebug test hook: LPC.hudtest "<unit hex> <damage> [kill]" feeds one damage number
        static ULONGLONG nextCheck;
        if (Now() >= nextCheck) {
            nextCheck = Now() + 200;
            std::wstring p = g_gameDir + L"\\LPC.hudtest";
            if (FILE* fp = _wfopen(p.c_str(), L"rb")) {
                unsigned addr = 0; float dmg = 0; int kill = 0;
                // Callsign 2026-11-05: "notice <LP2 notice HTML>" (rest of the file, \r\n kept) goes through the same
                // Tap copy + TakeNotice as a real uMessage2 notice: tests long names in the toast
                char head[8] = {};
                size_t hn = fread(head, 1, 7, fp);
                if (hn == 7 && !memcmp(head, "notice ", 7)) {
                    std::string html;
                    char b[512];
                    size_t k;
                    while ((k = fread(b, 1, sizeof(b), fp)) > 0) html.append(b, k);
                    fclose(fp);
                    DeleteFileW(p.c_str());
                    Tap t;
                    strncpy_s(t.str, html.c_str(), _TRUNCATE);
                    TakeNotice(t.str);
                    if (g_tapLog) fprintf(g_tapLog, "%llu TEST notice \"%s\"\n", Now(), t.str);
                    fp = nullptr;
                }
                int got = 0;
                if (fp) {
                    rewind(fp);
                    got = fscanf_s(fp, "%x %f %d", &addr, &dmg, &kill);
                    fclose(fp);
                    DeleteFileW(p.c_str());
                }
                if (got >= 2 && addr == 0xFFFFFFFF) {  // "ffffffff <n>": a fake LP2 notice "Equipped / TEST <n>"
                    sprintf_s(g_noticeName, "TEST %d", (int)dmg);
                    sprintf_s(g_noticeText, "Equipped TEST %d", (int)dmg);
                    g_noticeTick = Now();
                } else if (got >= 2 && addr && dmg < 0) g_testBoss = (BYTE*)(uintptr_t)addr;  // "<unit> -1": show it as the boss
                else if (got >= 2 && addr) HudLifeChanged((BYTE*)(uintptr_t)addr, 1000.f, kill ? 0.f : 1000.f - dmg);
            }
        }
    }
    // Obit 2026-11-06: player heights (fall detection) + our own line for a death LP2 posted no notice for
    if (const char* ours = ObitFrame()) {
        if (S.dropNotices) { Tap t; strncpy_s(t.str, ours, _TRUNCATE); TakeNotice(t.str); }
        if (g_tapLog) fprintf(g_tapLog, "%llu OBIT notice \"%s\"\n", Now(), ours);
    }
    State s = Read();
    if (!s.valid) return;
    static ULONGLONG nextDump;
    if (g_tapLog && Now() >= nextDump) {  // HudDebug: what we read, every 2 s
        nextDump = Now() + 2000;
        fprintf(g_tapLog, "%llu STATE ch %p cat %d model %02X life %.0f/%.0f T-ENG %.0f st %d low %d team %d (%d, %.0f%%) "
                "R %d/%d/%d icon %d/%d/%d col %d/%d/%d  L %d/%d/%d icon %d/%d/%d col %d/%d/%d  mag %d %d%% c%d sight %d,%d "
                "drawn %d%d%d%d%d%d%d%d%d%d%d%d%d\n", Now(), s.ch, s.ch ? s.ch[0x1F] : 0, s.ch ? s.ch[0x1E] : 0, s.life,
                s.lifeMax, s.energy, s.energyState, s.lowWarn, s.team, s.teamShown, s.teamPct, s.right[0].count,
                s.right[1].count, s.right[2].count, s.right[0].icon, s.right[1].icon, s.right[2].icon, s.right[0].color,
                s.right[1].color, s.right[2].color, s.left[0].count, s.left[1].count, s.left[2].count, s.left[0].icon,
                s.left[1].icon, s.left[2].icon, s.left[0].color, s.left[1].color, s.left[2].color, s.magShown, s.magPct,
                s.magColor, s.sightX, s.sightY, s.drawn[0], s.drawn[1], s.drawn[2], s.drawn[3], s.drawn[4], s.drawn[5],
                s.drawn[6], s.drawn[7], s.drawn[8], s.drawn[9], s.drawn[10], s.drawn[11], s.drawn[12]);
        float w[3] = {s.pos[0], s.pos[1] + 100.f, s.pos[2]}, px = -1, py = -1;
        bool ok = Project(w, &px, &py);
        fprintf(g_tapLog, "%llu PROJ you (1 m up) -> %d %.0f,%.0f  act %d %s\n", Now(), ok, px, py, s.hasAct, s.actKind);
    }
    g_lp1Solid[0] = g_lp1Solid[1] = 0;
    if (Lp1HudWanted()) { Lp1Body(s, dt); g_lp1LookTick = Now(); } else DrawBody(s, dt);   // HudArt 2026-12-24: LP1's classic look (end of this file); HudScale2: + door hud.lp1Look
}

float HudGroupScale(int g) { return S.scale * (g >= 0 && g < HgCount ? S.size[g] : 1.f); }   // HudScale2 2026-12-24
// HudScale2 2026-12-24: positions per piece (the layout screen, ui_hudlayout.cpp)
int HudStyle() { return S.style; }
void HudSetStyle(int st) {
    static const char* k[3] = {"Combined", "LP1", "LP2"};
    st = st < 0 ? 0 : st > 2 ? 2 : st;
    IniWrite(L"UI", L"HudStyle", k[st]);
    IniWrite(L"UI", L"NewHud", st == 2 ? "0" : "1");
    HudReloadSettings();
    Log("ui: HUD style %s (live)", k[st]);
}
// the size a group really draws at (HUD SCALE x its size x the growth limit), from the preview's last frame (the
// settings page draws it every frame); 0 = not drawn yet
float HudSizeReached(int g) {
    float k = 0.f;
    for (int p = 0; p < PcCount; p++)
        if (kPiece[p].group == g && g_pieceHas[1][p]) { float v = HudGroupScale(g) * g_fit[1].limit[p]; k = k == 0.f ? v : fminf(k, v); }
    return k;
}
int HudPieceCount() { return PcCount; }
const char* HudPieceName(int p) {
    static const char* k[PcCount] = {"LIFE AND T-ENG", "WEAPON", "BATTLE GAUGE", "SQUAD LIST", "COMPASS", "RADIO AND SUBTITLES"};
    return p >= 0 && p < PcCount ? k[p] : "";
}
const wchar_t* HudPieceKey(int p) {
    static const wchar_t* k[PcCount] = {L"HudPosVitals", L"HudPosWeapon", L"HudPosGauge", L"HudPosSquad", L"HudPosCompass", L"HudPosRadio"};
    return p >= 0 && p < PcCount ? k[p] : L"";
}
int HudPieceGroup(int p) { return p >= 0 && p < PcCount ? kPiece[p].group : -1; }
void HudPiecePos(int p, float* dx, float* dy) { *dx = p >= 0 && p < PcCount ? S.pos[p][0] : 0.f; *dy = p >= 0 && p < PcCount ? S.pos[p][1] : 0.f; }
void HudSetPiecePos(int p, float dx, float dy) {
    if (p < 0 || p >= PcCount) return;
    S.pos[p][0] = fmaxf(-1000.f, fminf(1000.f, dx)); S.pos[p][1] = fmaxf(-1000.f, fminf(1000.f, dy));
}
void HudSetGroupSize(int g, float k) { if (g >= 0 && g < HgCount) S.size[g] = fmaxf(0.5f, fminf(2.f, k)); }
float HudGroupSize(int g) { return g >= 0 && g < HgCount ? S.size[g] : 1.f; }
bool HudPieceBox(int p, bool preview, ImVec2* lo, ImVec2* hi) {
    int k = preview ? 1 : 0;
    if (p < 0 || p >= PcCount || !g_pieceHas[k][p]) return false;
    *lo = g_pieceLo[k][p]; *hi = g_pieceHi[k][p];
    return true;
}
void HudPieceSetBox(int p, bool preview, ImVec2 lo, ImVec2 hi) {   // another look (LP1 classic) tells where a piece drew
    if (p < 0 || p >= PcCount) return;
    int k = preview ? 1 : 0;
    g_pieceLo[k][p] = lo; g_pieceHi[k][p] = hi; g_pieceHas[k][p] = true;
}

// ---------------------------------------------------------------- LP1's classic look (HudArt 2026-12-24)
// The seam (notes\hud-lp1-classic.md 2.5): this block turns State and the readers above into Lp1HudValues; the drawing
// is ui_hud_lp1.cpp, which reads nothing of the game. On with HUD STYLE = LP1 CLASSIC ([UI] HudStyle=LP1).
bool Lp1HudWanted() {
    static bool want;
    if (S.style == 1 && !want) Lp1HudReset();   // switched on: missing files are looked for again
    want = S.style == 1;
    static bool was;
    bool on = want && Lp1HudReady();
    if (was && !on) Lp1HudReset();
    g_lp1Look = on;
    if (was != on) HudReloadSettings();        // the reticle of the look that draws decides whether LP2's own one is kept
    was = on;
    return on;
}

void Lp1Body(const State& s, float dt) {
    const bool life = s.drawn[MLife], weapon = s.drawn[MWeapon], camp = s.drawn[MCampaign];
    const bool scope = s.drawn[MScope] || s.drawn[MScope2] || s.drawn[MTrainScope];
    Group(HgVitals, false);
    if (life && !g_sample) DrawVignette(s);    // LOW HEALTH VIGNETTE: the same in both looks
    // LP2's "Equipped / Rifle" at a weapon change: as in DrawWeapons it only teaches us the gun's name; LP1 shows no line
    if (weapon && !g_sample) {
        static LiveRef hand, left;   // null once their stage ended
        static ULONGLONG handTick, leftTick;
        if (s.right[0].unit != (BYTE*)hand) { hand = s.right[0].unit; handTick = Now(); }
        if (s.left[0].unit != (BYTE*)left) { left = s.left[0].unit; leftTick = Now(); }
        ULONGLONG nt = g_noticeTick;
        auto closeTo = [&](ULONGLONG t) { return t && nt && (t > nt ? t - nt : nt - t) < 1500; };
        if (g_noticeName[0] && (closeTo(handTick) || closeTo(leftTick))) {
            if (!closeTo(leftTick) && hand && s.aim != 5 && !IsEquipment(s.right[0])) LearnName(hand);
            g_noticeName[0] = 0;
            g_noticeClaimed = nt;
        }
    }
    // what LP1 has no piece for keeps our look: names over partners, damage numbers, notices
    Group(HgNames);
    if (life && !g_sample) DrawNameplates(s, dt); else g_platesDrawn = 0, g_platesBehind = 0;
    if (S.dmgNums && life && !g_sample) DrawDamageNumbers();
    Group(HgRadio);
    static float postsBottom;                  // last frame's post row: the messages go below it
    if ((life || s.life <= 0.f) && !g_sample) {
        float keepB = g_bossBottom; ULONGLONG keepT = g_bossTick;
        if (postsBottom > 0.f) { g_bossBottom = postsBottom; g_bossTick = Now(); }
        DrawToast();
        g_bossBottom = keepB; g_bossTick = keepT;
        DrawPostNotice((F.x0 + F.x1) * 0.5f, fmaxf(F.y0 + F.m + Px(40), postsBottom + Px(10)));
    }
    // RETICLE STYLE: a picked cross, dot or circle is our own one; LP1's reload arc stays under it
    const bool sight = s.drawn[MTarget] && !scope && !(S.keep & (1u << MTarget)) && s.life > 0.f;
    if (sight && S.reticleLp1 < 3) {
        Group(HgReticle);
        State r = s;
        r.magShown = false;
        const int normal = S.reticle;
        S.reticle = S.reticleLp1;
        DrawReticle(r, dt);
        S.reticle = normal;
    }
    PieceClose();
    GroupClose();
    g_track.cur = -1;

    float gs[HgCount];
    for (int g = 0; g < HgCount; g++) gs[g] = HudGroupScale(g);
    Lp1HudPlace place[LgCount];
    Lp1HudDefaultPlaces(F.W, F.H, gs, S.scale, S.edge, place);
    auto move = [&](int g, int piece, float mirror) { place[g].dx = mirror * S.pos[piece][0] * F.H / 1000.f; place[g].dy = S.pos[piece][1] * F.H / 1000.f; };
    move(LgVitals, PcVitals, 1.f);             // the player's positions; life carries the gauge and the partner rows
    move(LgRadar, PcCompass, 1.f);
    move(LgRight, PcWeapon, 1.f);
    move(LgLeft, PcWeapon, -1.f);              // the grenade panel mirrors the weapons

    Lp1HudValues v;
    v.sample = g_sample; v.calm = S.calm; v.colorBlind = S.colorBlind; v.contrast = S.contrast; v.ownSight = S.reticleLp1 == 4;
    // HUD OPACITY thins everything drawn (HudFrame): at its default 95 % the plates are LP1's exact 50 %, at 100 % 75 %
    v.plate = S.opacity >= 0.999f ? 1.5f : 1.f / 0.95f;
    v.showVitals = life; v.showWeapons = weapon;
    v.showReticle = sight;
    v.scope = (s.drawn[MScope] || s.drawn[MScope2]) && !s.drawn[MTrainScope];   // the training scope stays LP2's own
    v.showRadar = (life || camp) && !(S.keep & (1u << MRader));
    v.showPrompts = S.prompts && s.drawn[MOther] && !(S.keep & (1u << MOther)) && !g_sample;
    v.unit = s.ch; v.vs = s.vs;
    v.life = s.life / s.lifeMax; v.energy = s.energy; v.energyState = s.energyState;

    auto gun = [&](const Slot& sl) {
        Lp1Gun g;
        g.has = sl.has; g.id = sl.unit ? (const void*)sl.unit : (const void*)(size_t)(sl.icon + 1);
        g.icon = sl.icon; g.cls = sl.unit ? sl.unit[0x1E] : 0;
        if (sl.unit && *(const DWORD*)(sl.unit + 0x1C) == 0x04320002) g.icon = 17;   // plasma gun: LP2 goes by the loadout and may hand out the rifle's icon (Guns 2026-12-24)
        g.count = sl.count; g.inf = sl.color == 6 || sl.count < 0; g.full = sl.color == 1;
        g.noCount = sl.icon == 0x2C || g.cls == 0x0A;   // the T-ENG Supplier
        strncpy_s(g.name, sl.name, _TRUNCATE);
        return g;
    };
    v.right = gun(s.right[0]); v.left = gun(s.left[0]);
    v.offerRight = gun(s.right[2]); v.offerLeft = gun(s.left[2]);
    if (s.vs) {
        const Slot* arms[2] = {&s.left[0], &s.right[0]};
        Lp1Gun* out[2] = {&v.left, &v.right};
        const char* const gaugeKey[2] = {"mc_Target.setMagazineValueVSL", "mc_Target.setMagazineValueVSR"};
        const char* const colorKey[2] = {"mc_Target.setMagazineColorVSL", "mc_Target.setMagazineColorVSR"};
        for (int i = 0; i < 2; i++) {
            if (!arms[i]->unit) { out[i]->has = false; continue; }
            bool inf = false;
            ArmAmmo(arms[i]->unit, &out[i]->count, &inf);
            out[i]->inf = inf || arms[i]->color == 6;
            Lp1Arm& a = v.arm[i];
            Tap g, c;
            a.shown = true;
            a.mag = TapGet(gaugeKey[i], &g) && g.n ? g.num[0] / 100.f : 1.f;
            a.hot = TapGet(colorKey[i], &c) && c.n && (((int)c.num[0] >> 16) & 0xFF) > 200 && (((int)c.num[0] >> 8) & 0xFF) < 120;
            a.empty = !out[i]->inf && out[i]->count == 0;
        }
    } else {
        v.stowed = gun(s.right[1]); v.left2 = gun(s.left[1]);
        Lp1Arm& a = v.arm[1];
        a.shown = s.right[0].has && s.aim != 5 && (s.magShown || v.right.count == 0);
        a.mag = s.magPct / 100.f;
        a.reloading = !g_sample && feel::g_set.rcState != 0;
        a.empty = v.right.has && !v.right.inf && v.right.count == 0;
        if (a.empty) a.mag = 0.f;
    }

    v.aim = s.aim;
    if (!feel::g_set.lockedReticle && s.sightX > 0 && s.sightY > 0 && s.sightX < F.W && s.sightY < F.H) {
        v.aimX = (s.sightX - place[LgMiddle].ox) / place[LgMiddle].k;
        v.aimY = (s.sightY - place[LgMiddle].oy) / place[LgMiddle].k;
    }

    // radar: bearings are camera yaw - world yaw, + = to your right
    float cam = 0.f;
    if (!g_sample && !CamYaw(&cam)) v.showRadar = false;
    Tap t;
    if (!g_sample && TapGet("mcRader.mc_NWSE.gotoAndStop", &t) && t.n) {   // as in DrawCompass
        static float lastFrame = -1.f;
        if (t.num[0] != lastFrame) { g_northYaw = fmodf(361.f - t.num[0] + 720.f, 360.f) * 3.14159265f / 180.f + cam; lastFrame = t.num[0]; }
    }
    v.north = cam - g_northYaw;
    Lp1Mark marks[128];
    int nm = 0;
    auto mark = [&](float yaw, float dist, Lp1Mark::Kind k, float up) {
        if (nm >= 128) return;
        marks[nm].kind = k; marks[nm].right = dist * sinf(cam - yaw); marks[nm].ahead = dist * cosf(cam - yaw); marks[nm].up = up;
        nm++;
    };
    if (v.showRadar) {
        Post posts[16];
        const bool campaign = GameModeCampaign();
        for (int i = 0, n = ReadPosts(s, posts, 16); i < n; i++) {
            mark(posts[i].yaw, posts[i].dist, Lp1Mark::Post, 0.f);
            if (!g_sample) PostGlow(posts[i].unit, posts[i].group >= 0 && (campaign || posts[i].group == 1));   // notes a capture (DATA POST NOTICE), as DrawCompass does
        }
        Pip pips[64];
        for (int i = 0, n = ScanEnemies(s, pips, 64); i < n; i++) mark(pips[i].yaw, pips[i].dist, Lp1Mark::Enemy, 0.f);
    }
    Partner ps[15];
    Lp1Partner rows[15];
    int np = life || camp ? ReadPartners(s, ps, 15) : 0;
    for (int i = 0; i < np; i++) {
        strncpy_s(rows[i].name, ps[i].name, _TRUNCATE);
        rows[i].life = ps[i].lifeMax > 0.f ? ps[i].life / ps[i].lifeMax : 0.f;
        rows[i].vs = ps[i].vs; rows[i].help = ps[i].help;
        if (ps[i].hasPos) mark(ps[i].yaw, ps[i].dist, ps[i].help ? Lp1Mark::FriendHelp : ps[i].vs ? Lp1Mark::FriendVs : Lp1Mark::Friend, 0.f);
    }
    v.partners = rows; v.partnerCount = np;
    v.marks = marks; v.markCount = nm;
    Lp1HudValues::Hit hits[8];
    int nh = 0;
    if (S.damage && !g_sample)
        for (auto& h : g_hits) {
            if (!h.tick || Now() - h.tick > 1500) continue;
            hits[nh].angle = cam - atan2f(h.pos[0] - s.pos[0], h.pos[2] - s.pos[2]);
            hits[nh++].age = (Now() - h.tick) / 1000.f;
        }
    v.hits = hits; v.hitCount = nh;
    float ty = 0.f, pa = 0.f;
    if (v.showRadar && !g_sample && PostArrowUpdate(s.pos, S.postArrow, &ty, &pa)) { v.arrowAngle = cam - ty; v.arrowAlpha = pa; }

    v.teamShown = s.teamShown; v.team = s.teamPct / 100.f; v.teamValue = s.team;
    Lp1Post posts[16];
    int npo = 0;
    if (v.showPrompts && TapNum("mc_Data.visiblePostAll", 0, 0.f) >= 0.5f)
        for (int i = 0; i < 16; i++) {
            char k[48];
            Tap q;
            sprintf_s(k, "mc_Data.visiblePost#%d", i);
            if (!TapGet(k, &q) || q.n < 2 || q.num[1] < 0.5f) continue;
            sprintf_s(k, "mc_Data.setPostState#%d", i);
            posts[npo].state = (int)TapNum(k, 1, 0.f);
            sprintf_s(k, "mc_Data.setPostNo#%d", i);
            posts[npo++].no = (int)TapNum(k, 1, (float)(i + 1));
        }
    v.posts = posts; v.postCount = npo;
    Lp1Prompt prompts[3];
    int npr = 0;
    if (v.showPrompts && TapGet("mc_actText.visibleActTextAll", &t) && t.n && t.num[0] > 0.5f)
        for (int i = 0; i < 3; i++) {
            char k[48];
            Tap q;
            sprintf_s(k, "mc_actText.visibleActText#%d", i);
            if (!TapGet(k, &q) || q.n < 2 || q.num[1] < 0.5f) continue;
            sprintf_s(k, "mc_actText.setActText#%d", i);
            if (!TapGet(k, &q)) continue;
            PromptText p = ParsePrompt(q.str, q.str2);
            if (p.label.empty() && p.key.empty()) continue;
            strncpy_s(prompts[npr].key, p.key.c_str(), _TRUNCATE);
            strncpy_s(prompts[npr].label, p.label.c_str(), _TRUNCATE);
            prompts[npr].pad = p.pad; prompts[npr++].hold = p.hold;
        }
    v.prompts = prompts; v.promptCount = npr;
    if (TapNum("mc_actEVENT.visibleActRepairGauge", 0, 0.f) > 0.5f) { v.mash = v.showPrompts; v.hold = TapNum("mc_actEVENT.setActRepairGauge", 0, 0.f) / 100.f; }
    float radioTop = Lp1RadioTop() * F.H;       // a radio line stands where the prompts are: they go above it
    if (CurFit().has[PcSubs]) radioTop = fminf(radioTop, CurFit().lo[PcSubs].y);
    if (radioTop < F.H - 1.f) v.promptLift = fmaxf(0.f, 588.f - (radioTop - place[LgCentre].oy) / place[LgCentre].k);
    v.enterNoTeng = (!strcmp(s.actKind, "cantride") || !strcmp(s.actKind, "ride")) && s.energy <= 0.f;   // LP2 then says "Unable to enter"

    // boss gauges: the same picks as DrawBoss, all as LP1's bar
    Lp1Boss bosses[6];
    int nb = 0;
    auto boss = [&](float cur, float max, const std::string& name, bool wide = false) {
        if (nb < 6 && max > 0.f && cur > 0.f) {   // 0 = over; LP2's gauge flag also stays on when a boss stage is left by a warp
             strncpy_s(bosses[nb].name, S.lp1BossName ? name.c_str() : "", _TRUNCATE); bosses[nb].wide = wide; bosses[nb++].life = cur / max; }
    };
    float cur = 0.f, max = 0.f;
    if ((camp || life) && !g_sample) {
        BYTE* b = CockpitBoss();
        bool lp2Gauge = TapNum("mc_BOSS.visibleBossGauge", 0, 0.f) > 0.5f, lp1Stage = EnemyNamesLp1Context();
        if (!lp1Stage) {
            if (lp2Gauge && b && BossLife(b, &cur, &max)) boss(cur, max, BossName(b, nullptr));
            else if (lp2Gauge) boss(TapNum("mc_BOSS.setBossGauge", 0, 100.f), 100.f, "TARGET");
            if (TapNum("mc_LastBoss.visibleLastBossGauge", 0, 0.f) > 0.5f) boss(TapNum("mc_LastBoss.setLastBossGauge", 0, 100.f), 100.f, "TARGET", true);
            if (TapNum("mc_SHIP.visibleShipGauge", 0, 0.f) > 0.5f) boss(TapNum("mc_SHIP.setShipGauge", 0, 100.f), 100.f, "SHIP");
        }
        void* units[3];
        const char* names[3];
        int n = Lp1MissionBosses(units, names, 3);
        for (int i = 0; i < n; i++)
            if (!(!lp1Stage && lp2Gauge && units[i] == b) && BossLife((BYTE*)units[i], &cur, &max) && cur > 0.f) boss(cur, max, BossName((BYTE*)units[i], names[i]));
        g_bossBottom = 0.f;                    // LP1's bar is at the bottom: the toasts stay at the top
    }
    v.bosses = bosses; v.bossCount = nb;
    Lp1HudBox box[LgCount];
    Lp1HudDraw(F.dl, F.W, F.H, dt, v, place, box);
    if (!g_sample) postsBottom = box[LgPosts].has ? box[LgPosts].hi.y : 0.f;
    if (g_track.keep)                          // the preview's frame around the selected group
        for (int i = 0; i < LgCount; i++) {
            int g = place[i].group;
            if (!box[i].has || g < 0 || g >= HgCount) continue;
            if (!g_track.has[g]) { g_track.lo[g] = box[i].lo; g_track.hi[g] = box[i].hi; g_track.has[g] = true; continue; }
            g_track.lo[g].x = fminf(g_track.lo[g].x, box[i].lo.x); g_track.lo[g].y = fminf(g_track.lo[g].y, box[i].lo.y);
            g_track.hi[g].x = fmaxf(g_track.hi[g].x, box[i].hi.x); g_track.hi[g].y = fmaxf(g_track.hi[g].y, box[i].hi.y);
        }
    FitResolve();                              // the radio line's own piece
    static const int of[3][2] = {{PcVitals, LgVitals}, {PcCompass, LgRadar}, {PcWeapon, LgRight}};   // for the layout screen
    for (auto& o : of)
        if (box[o[1]].has) HudPieceSetBox(o[0], g_sample, box[o[1]].lo, box[o[1]].hi);
}

}  // namespace ui

// Vista 2026-11-02: dev\cheats.cpp's mLife setter hook (game thread) -> damage numbers
void UiHudLifeChanged(void* unit, float before, float after) {
    using namespace ui;
    ui::HudLifeChanged((BYTE*)unit, before, after);
}

// Nameplates 2026-11-28: dev\warp.cpp hkAreaMove (game thread): the partners' line of sight for our nameplates
void UiHudGameThread() { ui::PlatesGameThread(); }
void UiHudRayTest() { ui::g_rayTestReq = 1; ui::g_rayTest = -9; }  // door hud.rayTest
// door hud.* fields: 0 our plates drawn last frame, 1 of them behind a wall, 2 LP2 name tags skipped (count),
// 3 LP2 name tags passed to LP2 (count), 4 the area 1-08 team rule is off (LP1 stage), 5 PartnerNames 0/1/2,
// 6 the last hud.rayTest result
int UiHudPlates(int what) {
    using namespace ui;
    switch (what) {
        case 0: return g_platesDrawn;
        case 1: return g_platesBehind;
        case 2: return (int)g_lp2TagsSkipped.load();
        case 3: return (int)g_lp2TagsShown.load();
        case 4: return g_parityPatched;
        case 5: return S.plates;
        case 6: return g_rayTest;
        case 7: return g_lp1BossShown && Now() - g_bossTick < 300;     // HudFeel 2026-12-02: LP1's boss gauge on screen
        case 8: return g_lp2BossSkipped && Now() - g_bossTick < 300;   // HudFeel: LP2's own gauge left out on an LP1 stage
        case 9: return (int)g_msg2Skipped;                              // HudFeel: uMessage2 draws skipped on LP1 stages
        case 10: return g_handPlasma;                                   // EnemyGuns 2026-12-24
        case 11: return Now() - g_bossTick < 300 ? g_bossBars : 0;       // HudScale2: boss bars drawn last frame
        case 12: return Now() - g_bossTick < 300 ? g_staleGauges : 0;    // HudScale2: stale 0 % gauges left out
        case 13: return g_lp1LookTick && Now() - g_lp1LookTick < 300;     // HudScale2: LP1's classic look drawn in play
        case 14: return Lp1HudReady();                                    // HudScale2: lpc\ui\hud1 there (LP1 CLASSIC can draw)
        default: return 0;
    }
}
