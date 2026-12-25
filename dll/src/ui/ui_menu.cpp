// Screens of the phase 1 front end (approved layout, notes\menu-direction.md):
//   Main      logo top left with the orange accent line, list Campaign / Versus / Settings / Quit, the
//             "Continue: <stage> - <difficulty>" line, party roster top right (placeholder), key hints bottom left
//   Campaign  our first lobby: game switch < LOST PLANET >, stage, difficulty, Start (+ stage list); Start runs a
//             Halo 3 style "STARTING IN 5" countdown (tap Esc / B cancels), then the loading panel with its steps
//             (Relay 2026-11-02). Every text line is wrapped or cut to its panel at any aspect (16:9 .. 32:9).
//   Settings  what LPC.ini already owns (FOV, mouse, reticle, motion blur, swap while moving, partner catch-up)
//   Quit      confirm, then a normal window close
// On a screen wider than 16:9 everything docks to the side bands, so the middle 16:9 stays clear.
// Keyboard, mouse and controller all drive the same selection (ui_input.cpp).
#include "ui_internal.h"
#include "ui_custom.h"  // Tailor 2026-11-02: LOADOUT & CUSTOMIZATION screen
#include "ui_setpages.h"  // Keys 2026-11-02: settings pages + keybinds
#include "ui_map.h"  // Atlas3 2026-11-06: mission map (Campaign MAP view, ranks in the list)
#include "../dev/warp.h"  // Kit 2026-12-04: Lp1StagesBuilding (CONVERTING... tag)
#include "../dev/devroom.h"
#include <map>  // Forge9: the dev room in CONSTRUCT's map list
#include "../feel/feel.h"
#include "../lp1/lp1_teng.h"  // Menus 2026-11-28: HostRule (the pause menu's MODIFIERS page, guests read the host's)
#include <cmath>
#include <cstdio>
#include <vector>

namespace ui {

namespace {

enum class Screen { Main, Campaign, Settings, Construct };   // Forge9: + CONSTRUCT's map screen
Screen g_screen = Screen::Main;
float g_screenT;        // 0 -> 1 after a screen switch (slide + fade)
float g_appear;         // whole UI fade-in
int g_mainSel, g_campSel = 5, g_setSel;  // Relay: START is row 5; Tailor 2026-11-02: + LOADOUT, - CHARACTER (now a modifier)
float g_barY = -1.f;
bool g_quitAsk;
int g_quitSel = 1;
float g_quitT;
std::string g_toast;
float g_toastT;

// campaign
std::vector<StageEntry> g_lp1, g_lp2;
bool g_listsBuilt;
int g_game = 2, g_stage[3], g_diff = 1;
bool g_listOpen;
int g_listSel;
float g_listTop;
std::string g_campMsg;
const char* kDiff[] = {"Easy", "Normal", "Hard", "Extreme"};

// countdown before a start (Relay 2026-11-02)
float g_countdown = -1.f;  // seconds left; < 0 = none
StageEntry g_cdStage;
int g_cdDiff;
std::string g_runLine;     // "Lost Planet - <stage> - <difficulty>" of the start in progress

// modifiers (host rules, LPC.ini [Rules]; Relay 2026-11-02, Chris: "the campaign menu needs a modifier menu")
struct RuleDef {
    const wchar_t* key;
    const char* label;
    const char* opts[4];
    int n;
    bool live;          // has an effect now (else greyed "coming later")
    const char* help;
    const char* ini[4]; // what LPC.ini gets (nullptr = the option's text); BattleGauge: Forge reads 0 / 1
    const wchar_t* feelKey = nullptr;  // Stride2 2026-11-05: older personal [Feel] key read when the rule isn't set
};
// Stride2 2026-11-05: a section heading row in the list (not selectable)
#define RULE_HEADER(t) {nullptr, t, {""}, 0, false, ""}
const RuleDef kRules[] = {
    // Menus 2026-11-28 (Chris: host modifiers are set in the lobby only - "maybe we can have that as a modifier too"):
    // On gives the host's pause menu a MODIFIERS page with these same rows (guests see the host's, read-only)
    {L"MidGameRules", "CHANGE RULES MID-GAME", {"Off", "On"}, 2, true,
     "Off: the host rules are set here in the lobby only. On: the host's pause menu also has a MODIFIERS page with "
     "these same rules, to change them during the game (each rule applies as its own description says). Guests see the "
     "host's rules there, read-only.",
     {"Off", "On"}},
    {L"BattleGauge","BATTLE GAUGE", {"Default", "On", "Off"}, 3, true,
     "Lost Planet missions: LP2's battle gauge, a team pool that every death drains (empty: mission failed). Default "
     "and Off: no gauge, as in LP1. On: LP2's rule. Lost Planet 2 chapters always have it. Takes effect the next time "
     "the game starts.",
     {"Default", "1", "0"}},
    {L"FriendlyFire", "FRIENDLY FIRE", {"Blowback", "Lethal", "Off"}, 3, true,
     "LP2's own rule. Blowback (LP2's default): hits push allies but do no damage. Lethal: allies take damage."},
    {L"Arsenal", "ARSENAL", {"Full", "LP1 only", "LP2 only"}, 3, false, "Which game's weapons appear: both, LP1's or LP2's."},
    // Tailor 2026-11-02 (Chris): who you play as; ui_game.cpp's start options read it (was [UI] Character)
    {L"Characters", "CHARACTERS", {"Own soldiers", "Story characters"}, 2, true,
     "Own soldiers: every player plays their own customized soldier (Loadout > PARTS). Story characters: the "
     "chapter's own squad, as in LP2 (LP1 missions: you are Wayne). In LP1 missions the AI partners are LP1's squad "
     "either way.",  // lead 2026-11-02: Kin's LP1 characters follow this rule (src\lp1\lp1_chars.cpp)
     {"Own", "Story"}},
    // Flow 2026-11-24 (Chris: AI partners on LP1 stages are an option, default off: Wayne alone as in LP1); read at
    // every stage load by lp1\lp1_flow.cpp
    {L"Lp1Partners", "LP1 AI PARTNERS", {"Off", "On"}, 2, true,
     "Lost Planet missions: Off (as in LP1): you play Wayne alone, plus Mission 0's own scripted squad; co-op friends "
     "still join as players. On: LP2's AI partners (as LP1 squad soldiers) fill the free places. Lost Planet 2 chapters "
     "always have their partners. Takes effect at the next stage start or checkpoint restart.",
     {"Off", "On"}},
    // Drops 2026-11-26 (Chris: a modifier, default On): read live by lp1\lp1_squaddrop.cpp (a guest gets the host's)
    {L"SquadDrops", "SQUAD WEAPON DROPS", {"On", "LP1"}, 2, true,
     "Lost Planet missions: On: a fallen squad soldier drops his machine gun and grenades as pickups by his body. "
     "LP1: LP1's own rule: his weapons vanish with the body 2.3 s after he falls, nothing to pick up. In both the "
     "body goes after 2.3 s, as in LP1. The host's choice applies to every player.",
     {"On", "LP1"}},
    // Supplier 2026-11-26 (Chris: be able to remove the T-ENG Supplier): read live by teng_supplier.cpp (a guest gets
    // the host's)
    {L"TEngSupplier", "T-ENG SUPPLIER", {"On", "Off"}, 2, true,
     "Both campaigns: LP2's T-ENG Supplier (the Energy Supplier in your equipment). On: every player carries it, as in "
     "LP2. Off: players spawn and respawn without it and the equipment switch skips it; AI partners keep theirs. "
     "Changed mid-game it is taken away or given back at once (if it is in your hand, when you put it away). The "
     "host's choice applies to every player.",
     {"On", "Off"}},
    // Tailor 2026-11-02 (Chris): spawn with your loadout; read at every spawn by ui\ui_loadout.cpp
    {L"Loadouts", "LOADOUTS", {"Found", "All", "Off"}, 3, true,
     "Every spawn and respawn starts with your loadout (Loadout > WEAPONS: primary, secondary, grenades). Found: only "
     "weapons you have picked up somewhere (each player brings their own). All: every weapon. Off: the level's own "
     "spawn weapons, as in LP2 / LP1."},
    // Loadout1 2026-12-08 (Chris: LP1 missions start with what LP1 gives; a loadout modifier may change it later): read
    // at every LP1 stage load by lp1\lp1_loadout.cpp (through HostRule: a guest gets the host's)
    {L"Loadout", "MISSION LOADOUT", {"Game", "Custom"}, 2, true,
     "Lost Planet missions. Game: every mission starts with what LP1 gives (Mission 1: machine gun with 300 rounds and "
     "10 hand grenades; Mission 0: no grenades), a Retry starts you with that set again, and the next stage of a mission "
     "keeps what you carry, as in LP1. Custom: LP2's spawn weapons and your LOADOUTS picks instead. Lost Planet 2 "
     "chapters are not changed."},
    // Roar6 2026-12-22 (Chris: "Modifier", to keeping your guns into the next mission): lp1\lp1_loadout.cpp reads it at
    // every LP1 mission start / Retry through HostRule (a guest gets the host's; each player keeps their own guns)
    {L"KeepWeapons", "KEEP WEAPONS", {"Off", "On"}, 2, true,
     "Lost Planet missions: weapons you pick up stay with you into the next mission, with their rounds and your "
     "grenades. A Retry or a restart of that mission gives you what you came in with again. Off (as in LP1): every "
     "mission starts with LP1's set. MISSION LOADOUT Custom wins over this. Lost Planet 2 chapters keep their own rule.",
     {"Off", "On"}},
    // Hybrid1 2026-12-08: live now (lp1_knock.cpp knock-downs, lp1_move.cpp slopes / wire, lp1_vsmove.cpp VS)
    {L"Movement", "MOVEMENT", {"Hybrid", "LP2", "LP1"}, 3, true,
     "Hybrid: LP2 mobility with LP1-style fewer knockdowns. LP2 or LP1: that game's feel."},
    // VsMove2 2026-11-26 (Chris: "for the VS, if LP2 movement is better keep it, and camera"): lp1\lp1_vsmove.cpp
    {L"VsMovement", "VS MOVEMENT", {"Same as Movement", "Hybrid", "LP2", "LP1"}, 4, true,
     "Vital Suits on Lost Planet missions. Hybrid: LP1's turn speed, stick, stop, landing and collision with LP2's "
     "snappier walk start and jumps that keep your momentum. LP2 or LP1: that game's VS handling. The VS camera is LP2's.",
     {"Movement", "Hybrid", "LP2", "LP1"}},
    // Hybrid1 2026-12-08 (Chris 2026-12-02 item 7: LP1's fewer knock-downs as a modifier option; 12-08: part of the
    // Hybrid default): src\lp1\lp1_knock.cpp reads it live through HostRule() (a guest gets the host's)
    {L"Knockdowns", "KNOCK-DOWNS", {"Same as Movement", "LP1", "LP2"}, 3, true,
     "Both campaigns: which hits knock you down. LP1: Lost Planet's rule, fewer knock-downs (Lost Planet 2's extra "
     "ones become a flinch or a stagger). LP2: Lost Planet 2's own. Same as Movement: Hybrid and LP1 use LP1's rule.",
     {"Movement", "LP1", "LP2"}},
    {L"EnemyScaling", "ENEMY SCALING", {"Auto", "Off"}, 2, false, "Co-op: more enemies for more players."},
    // Akfix 2026-11-24 (Chris, notes\coop-scaling.md): co-op enemy HEALTH on Lost Planet missions only, per unit
    // (src\lp1\lp1_tough.cpp reads them live through HostRule(): a guest gets the host's values)
    {L"CoopHealthPerPlayer", "CO-OP ENEMY HEALTH", {"+50% per player", "+25% per player", "+100% per player", "Off"}, 4, true,
     "Lost Planet missions: enemy health grows with every extra player (2 players = 1.5x at +50%). Enemies keep their "
     "share of health when someone joins or leaves. Lost Planet 2 chapters keep Capcom's own tuning.",
     {"0.5", "0.25", "1", "0"}},
    {L"CoopBotWeight", "AI PARTNERS COUNT AS", {"Half a player", "No player", "A quarter player", "A full player"}, 4, true,
     "How much each AI partner adds to the co-op enemy health above (Lost Planet missions only).",
     {"0.5", "0", "0.25", "1"}},
    // Tough4 2026-11-26 (Chris: enemy hit reactions are a host rule, default LP1): src\lp1\lp1_ak10.cpp reads it live
    // through HostRule() at each Green Eye lunge (LP1: its 45 m stagger ring as in LP1; LP2: LP2's own reactions only)
    {L"EnemyHitReactions", "ENEMY HIT REACTIONS", {"LP1", "LP2"}, 2, true,
     "Lost Planet missions: how you and your squad react to enemy attacks. LP1 (as in LP1): the Green Eye's lunge "
     "staggers everyone within 45 m, beyond the part that kills. LP2: only Lost Planet 2's own reactions.",
     {"LP1", "LP2"}},
    // Thermal 2026-11-24 (Chris: T-ENG drain is a modifier choice; the host's applies to everyone): src\lp1\lp1_teng.cpp
    {L"ThermalEnergy", "THERMAL ENERGY", {"Normal", "LP1 drain", "Infinite"}, 3, true,
     "Normal: LP2's rules. LP1 drain: LP1's rules in both campaigns: T-ENG runs down all the time (3 a second on "
     "Normal, faster on Hard), heals you quickly, and with an empty gauge your life drains away. Infinite: never "
     "runs out. The host's choice applies to every player."},
    // Stride2 2026-11-05 (Chris: "every movement feature switchable in Modifiers, all on by default"): the movement
    // mechanics as host rules. feel\rules.h reads them (with the older [Feel] keys as fallback) at start and again
    // live when LPC.ini changes (sprint.cpp RulesLive). CameraFree stays personal (Settings > CAMERA > AUTO-CENTER).
    // Stride 2026-11-02 (Chris: sprint, on by default, host rule can turn it off); read live by feel\sprint.cpp
    {L"Sprint", "SPRINT", {"On", "Off"}, 2, true,
     "Hold Left Shift (or click the left stick) while moving forward to sprint like the AI soldiers. "
     "Aiming, firing, reloading or swapping ends it. Off: LP2's own short dash only."},
    {L"SprintOmni", "SPRINT ANY DIRECTION", {"On", "Off"}, 2, true,
     "Sprint with any movement key or stick direction, not only forward.", {}, L"SprintOmni"},
    {L"SprintSwap", "SWAP WHILE SPRINTING", {"On", "Off"}, 2, true,
     "Weapon and T-ENG swaps during a sprint play on the upper body; the sprint goes on at full speed.", {}, L"SprintSwap"},
    {L"SprintTeng", "SPRINT T-ENG COST", {"Free", "10 / s", "20 / s", "40 / s"}, 4, true,   // Free first = default (Chris 11-06: revert the sprint cost)
     "Thermal energy a sprint uses per second. With an empty gauge the sprint key just runs.", {"0", "10", "20", "40"}},
    {L"LP2Dash", "LP2'S OWN DASH", {"Off", "On"}, 2, true,
     "LP2's short 5-second on-foot dash on its own key. Off: the sprint replaces it. The Vital Suit dash stays.",
     {"Off", "On"}},
    {L"SwapWhileMoving", "SWAP WHILE MOVING", {"On", "Off"}, 2, true,
     "Weapon and T-ENG swaps on the upper body while you run, jump or hang, without stopping.", {}, L"SwapWhileMoving"},
    {L"ReloadCancel", "RELOAD CANCEL", {"On", "Off"}, 2, true,
     "A swap, T-ENG, melee, roll or grapple cancels a reload at once (past 60% of it you keep the new magazine).",
     {}, L"ReloadCancel"},
    {L"ReloadThroughJump", "JUMP WHILE RELOADING", {"On", "Off"}, 2, true,
     "You can jump during a reload and the reload keeps going in the air.", {}, L"ReloadThroughJump"},
    {L"DoubleRoll", "DOUBLE ROLL", {"On", "Off"}, 2, true,
     "Press roll again near the end of a roll to roll straight away again, in any direction."},
    {L"GrappleRange", "GRAPPLE RANGE", {"19 m", "22 m", "16.5 m", "11 m (LP2)"}, 4, true,
     "How far the grapple reaches; the reticle shows grapple points as far as it really reaches.",
     {"1.75", "2", "1.5", "1"}, L"GrappleRange"},
    {L"GrappleInAir", "GRAPPLE IN THE AIR", {"On", "Off"}, 2, true,
     "Fire the grapple during a jump or a fall.", {}, L"GrappleInAir"},
    {L"GrappleChain", "GRAPPLE CHAIN", {"On", "Off"}, 2, true,
     "Fire the grapple again as you hop off the top of a grapple pull.", {}, L"GrappleChain"},
    {L"GrappleAfterFlip", "GRAPPLE AFTER A FLIP", {"On", "Off"}, 2, true,
     "Fire the grapple again during and right after the backflip off a tank or overhang you grappled onto."},
    {L"GrappleShoot", "SHOOT WHILE GRAPPLING", {"Off", "On"}, 2, true,
     "Aim and fire on the wire: the torso and gun follow the mouse while reeled in, hopping off or hanging.",
     {"Off", "On"}, L"GrappleShoot"},
    // Snap 2026-11-02 (Chris: on by default); read at every reload start by feel/reloadcancel.cpp
    {L"ActiveReload", "ACTIVE RELOAD", {"On", "Off"}, 2, true,
     "Gears-style: press reload again halfway through the reload. Sweet spot: quick reload, 15% more damage for "
     "that magazine (6 s) and a little T-ENG. Wider zone: a bit faster. Miss: the normal reload. Not for charging "
     "energy guns or VS weapons.",
     {"1", "0"}},
    // Mods1 2026-12-23 (Chris: "for certain functions if you think it would be nice for gameplay add it to modifiers"):
    // src\mods.cpp, all through HostRule (a guest gets the host's), live, both campaigns, Normal = LP2 untouched
    {L"EnemySenses", "ENEMY SENSES", {"Normal", "Dull", "Sharp"}, 3, true,
     "How well enemies see and hear. Dull: they notice you at half the distance, good for sneaking up. Sharp: at twice "
     "the distance. Both campaigns; can be changed during the game."},
    {L"EnemySpeed", "ENEMY SPEED", {"Normal", "Slow", "Fast"}, 3, true,
     "Akrid, enemy soldiers and enemy Vital Suits move and attack slower (75%) or faster (130%). Cut-scenes keep their "
     "own speed. Both campaigns; can be changed during the game."},
    {L"EnemyDamage", "ENEMY DAMAGE", {"Normal", "Half", "Double"}, 3, true,
     "How much enemy hits hurt you, your squad and your Vital Suits. Comes on top of the difficulty. Both campaigns; "
     "can be changed during the game."},
    {L"AkridSize", "AKRID SIZE", {"Normal", "Small", "Big"}, 3, true,
     "Small (70%) or big (150%) Akrid; their hit areas grow and shrink with them. Giant bosses and nests keep their size. Both "
     "campaigns; can be changed during the game."},
    {L"WeakSpots", "WEAK SPOTS", {"Normal", "Double", "Triple"}, 3, true,
     "Your hits on an Akrid's glowing spots, a Vital Suit's weak spots and a soldier's head do two or three times "
     "their usual damage. Both campaigns; can be changed during the game."},
    {L"Ammo", "AMMO", {"Normal", "Bottomless"}, 2, true,
     "Bottomless: firing uses up no rounds, so you never reload. Grenades and Vital Suit weapons too. Both campaigns; can "
     "be changed during the game."},
    {L"FireRate", "FIRE RATE", {"Normal", "Fast", "Slow"}, 3, true,
     "The guns of every player fire faster (150%) or slower (65%), Vital Suit weapons too. Both campaigns; can be "
     "changed during the game."},
    {L"BlastSize", "BLAST SIZE", {"Normal", "Big", "Huge"}, 3, true,
     "Explosions of your grenades, rockets and barrels reach 1.5 or 2.5 times as far (the fireball looks the same). They "
     "can catch you too. Both campaigns; can be changed during the game."},
    {L"VsArmor", "VS ARMOR", {"Normal", "Sturdy", "Fragile"}, 3, true,
     "The Vital Suit you ride takes half (Sturdy) or double (Fragile) damage. Both campaigns; can be changed during the "
     "game."},
    {L"Gravity", "GRAVITY", {"Normal", "Low", "Moon"}, 3, true,
     "Players and Vital Suits they ride jump higher and fall slower. Enemies keep their own weight. Both campaigns; can "
     "be changed during the game."},
    {L"LifeSteal", "LIFE STEAL", {"Off", "On"}, 2, true,
     "Damage you do to enemies gives a little of it (5%) back to you as health, or to the Vital Suit you ride. Both "
     "campaigns; can be changed during the game."},
    {L"RespawnTime", "RESPAWN TIME", {"Normal", "Fast", "Slow"}, 3, true,
     "How long you wait after a death before you can press fire to come back: 3 seconds, 1 (Fast) or 10 (Slow). Only where a death "
     "brings you back (Battle Gauge, co-op), not on the Mission Failed screen."},
    {L"EnemyAggression", "ENEMY AGGRESSION", {"Normal", "Calm", "Very calm"}, 3, true,
     "How often enemies start an attack. Calm: one every 2.5 seconds at most, Very calm: one every 6 seconds, however many "
     "there are. Their damage stays the same. Both campaigns; can be changed during the game."},
    {L"VsEnergy", "VS ENERGY", {"Normal", "Half", "Free"}, 3, true,
     "How much thermal energy the Vital Suit you ride uses up for running, hovering and its weapons. Hits you take still "
     "cost energy. Both campaigns; can be changed during the game."},
    {L"HoverTime", "HOVER TIME", {"Normal", "Long", "Very long"}, 3, true,
     "Vital Suits that can hover stay in the air 2 or 4 times as long. Can be changed during the game."},
    {L"EnemyAim", "ENEMY AIM", {"Normal", "Poor", "Stormtrooper"}, 3, true,
     "How well enemy soldiers shoot. Poor: fewer of their shots hit you. Stormtrooper: fewer still. Akrid are not "
     "affected. Both campaigns; can be changed during the game."},
    {L"FreeHealing", "FREE HEALING", {"Off", "On"}, 2, true,
     "Healing yourself uses up no thermal energy; you still need a little to start. Both campaigns; can be changed during the "
     "game."},
};
constexpr int kRuleN = sizeof(kRules) / sizeof(kRules[0]);
int g_rule[kRuleN];
bool g_rulesRead, g_modOpen;
int g_modSel;
void ReadRules() {
    if (g_rulesRead) return;
    g_rulesRead = true;
    for (int i = 0; i < kRuleN; i++) {
        g_rule[i] = 0;
        if (!kRules[i].key) continue;  // Stride2 2026-11-05: section heading
        std::string v = IniStr(L"Rules", kRules[i].key, "");
        if (v.empty() && kRules[i].feelKey) v = IniStr(L"Feel", kRules[i].feelKey, "");  // Stride2: older personal key
        if (v == "1" && kRules[i].n == 2 && !strcmp(kRules[i].opts[0], "On")) v = "On";
        if (v == "0" && kRules[i].n == 2 && !strcmp(kRules[i].opts[1], "Off")) v = "Off";
        if (v == "1" && kRules[i].n == 2 && !strcmp(kRules[i].opts[1], "On")) v = "On";
        if (v == "0" && kRules[i].n == 2 && !strcmp(kRules[i].opts[0], "Off")) v = "Off";
        if (v.empty()) v = kRules[i].opts[0];
        for (int k = 0; k < kRules[i].n; k++)
            if (v == kRules[i].opts[k] || (kRules[i].ini[k] && v == kRules[i].ini[k])) g_rule[i] = k;
    }
}
int RulesChanged() { int c = 0; for (int i = 0; i < kRuleN; i++) c += g_rule[i] != 0; return c; }
const char* kChar[] = {"As saved", "Story", "Own"};
const char* kCharIni[] = {"Save", "Story", "Own"};
int g_char = -1;

// layout, recomputed every frame
struct Layout {
    float W, H, lx, band, panelW, rowH, rx, rw;
} L;

void ComputeLayout(float W, float H) {
    L.W = W; L.H = H;
    float center = H * 16.f / 9.f;
    L.band = W > center + 2.f ? (W - center) * 0.5f : 0.f;   // width of each side band (0 on 16:9 and narrower)
    L.lx = H * 0.09f;
    L.panelW = H * 0.62f;
    if (L.band > 0.f) L.panelW = fminf(L.panelW, fmaxf(L.band - L.lx - H * 0.03f, H * 0.5f));
    L.rowH = H * 0.075f;
    L.rw = H * 0.56f;
    L.rx = W - L.rw - H * 0.07f;
}

std::vector<StageEntry>& List(int game) { return game == 1 ? g_lp1 : g_lp2; }
StageEntry* CurStage() {
    auto& l = List(g_game);
    if (l.empty()) return nullptr;
    int& i = g_stage[g_game];
    if (i < 0 || i >= (int)l.size()) i = 0;
    return &l[i];
}

void Toast(const std::string& s) { g_toast = s; g_toastT = 4.f; }

// ---------------------------------------------------------------- corner notifications (UiNotify, ui.h)
SRWLOCK g_noteLock = SRWLOCK_INIT;
std::string g_note;
UiNotifyKind g_noteKind;
float g_noteT = 0.f;       // seconds left (Busy: up to 30 s)
float g_noteAge = 0.f;
bool g_noteNew;

// Relay 2026-11-02 (Chris: "in menus for 32:9 it clips out of the menu text"): every one-line text is cut to its
// panel with "..."; longer texts wrap (AddText with a wrap width).
std::string Fit(Font f, std::string s, float maxW, float tracking = 0.f) {
    if (maxW <= 0.f || TextWidth(f, s.c_str(), tracking) <= maxW) return s;
    while (s.size() > 1 && TextWidth(f, (s + "...").c_str(), tracking) > maxW) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}
float Wrapped(ImDrawList* dl, Font f, ImVec2 pos, ImU32 c, const char* s, float wrap) {  // returns the height used
    dl->AddText(GetFont(f), FontSize(f), pos, c, s, nullptr, wrap);
    return GetFont(f)->CalcTextSizeA(FontSize(f), FLT_MAX, wrap, s).y;
}

bool Inside(const InputFrame& in, ImVec2 a, ImVec2 b) {
    return in.showCursor && in.mouseX >= a.x && in.mouseX < b.x && in.mouseY >= a.y && in.mouseY < b.y;
}

void Open(Screen s) {
    g_screen = s;
    g_screenT = 0.f;
    g_barY = -1.f;
    g_listOpen = false;
    g_campMsg.clear();
    InputReset();
}

// ---------------------------------------------------------------- pieces
void LeftShade(ImDrawList* dl, float a) {
    float w = L.band > 0.f ? L.band : L.W * 0.45f;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(w, L.H), WithA(col::Shade, (int)(175 * a)),
                                WithA(col::Shade, 0), WithA(col::Shade, 0), WithA(col::Shade, (int)(175 * a)));
}

void Logo(ImDrawList* dl, float a) {
    float y = L.H * 0.075f;
    float tr = FontSize(Font::Title) * 0.06f;
    Text(dl, Font::Title, ImVec2(L.lx, y), Alpha(col::Ice, a), "LOST PLANET", tr);
    float w = TextWidth(Font::Title, "LOST PLANET ", tr);
    Text(dl, Font::Title, ImVec2(L.lx + w, y), Alpha(col::OrangeText, a), "COMBINED", tr);
    AccentLine(dl, ImVec2(L.lx, y + FontSize(Font::Title) * 1.32f), L.H * 0.22f, a);
}

// one entry of a big list; returns true when clicked
bool ListItem(ImDrawList* dl, const InputFrame& in, float x, float y, float w, const char* text, bool sel, float a,
              bool* hovered, bool enabled = true) {
    ImVec2 p0(x - L.H * 0.014f, y - L.H * 0.008f), p1(x + w, y + L.H * 0.05f);
    bool hov = Inside(in, p0, p1);
    if (hovered) *hovered = hov;
    ImU32 c = !enabled ? Alpha(col::Muted, a) : sel ? Alpha(col::SelText, a) : Alpha(col::Ice, a * 0.92f);
    float tw = Text(dl, Font::Item, ImVec2(x, y), c, text, FontSize(Font::Item) * 0.04f);
    if (!enabled) SkinStrike(dl, ImVec2(x, y), tw, Font::Item, a);
    return hov && in.click;
}

void SelectionBar(ImDrawList* dl, float x, float y, float w, float a, float dt) {
    if (g_barY < 0.f) g_barY = y;
    g_barY = Approach(g_barY, y, TN(NumBarSpeed), dt);
    float y0 = g_barY - L.H * 0.008f, h = L.H * 0.05f;
    SkinListBar(dl, x, y0, w, h, L.H, a);
}

std::string PlayerName() {
    std::string n = IniStr(L"UI", L"PlayerName", "");
    if (!n.empty()) return n;
    char buf[64];
    DWORD sz = sizeof(buf);
    return GetUserNameA(buf, &sz) ? std::string(buf) : std::string("You");
}

void Roster(ImDrawList* dl, const InputFrame& in, float a) {
    static std::string name = PlayerName();
    float x = L.rx, y = L.H * 0.08f, h = L.H * 0.30f;
    Panel(dl, ImVec2(x - L.H * 0.02f, y), ImVec2(x + L.rw, y + h), a);
    Text(dl, Font::Body, ImVec2(x, y + L.H * 0.022f), Alpha(col::Ice, a), "PARTY  1 / 4", FontSize(Font::Body) * 0.06f);
    AccentLine(dl, ImVec2(x, y + L.H * 0.06f), L.H * 0.12f, a);
    float ry = y + L.H * 0.085f;
    dl->AddCircleFilled(ImVec2(x + L.H * 0.008f, ry + FontSize(Font::Body) * 0.55f), L.H * 0.006f, Alpha(col::Orange, a));
    Text(dl, Font::Body, ImVec2(x + L.H * 0.025f, ry), Alpha(col::Ice, a), (name + "   -   Host").c_str());
    ry += L.H * 0.06f;
    bool hov = Inside(in, ImVec2(x, ry), ImVec2(x + L.rw, ry + L.H * 0.04f));
    Text(dl, Font::Body, ImVec2(x + L.H * 0.025f, ry), Alpha(hov ? col::IceDim : col::Muted, a), "Invite a friend...");
    if (hov && in.click) Toast("Steam invites come with co-op (the Steam lobby is being built).");
    Text(dl, Font::Small, ImVec2(x, y + h - L.H * 0.05f), Alpha(col::Muted, a), "Steam lobby: coming with co-op");
}

struct Hint { const char* key; const char* label; unsigned nav; };

// key hints bottom left; clicking one acts like the key
unsigned KeyHints(ImDrawList* dl, const InputFrame& in, const Hint* hints, int n, float a) {
    float x = L.lx, y = L.H * 0.915f;
    float pad = L.H * 0.006f, fs = FontSize(Font::Small);
    unsigned nav = 0;
    for (int i = 0; i < n; i++) {
        const char* key = hints[i].key;
        float kw = TextWidth(Font::Small, key) + pad * 2.f;
        ImVec2 k0(x, y - pad * 0.5f), k1(x + kw, y + fs + pad * 0.5f);
        float lw = TextWidth(Font::Small, hints[i].label);
        bool hov = hints[i].nav && Inside(in, k0, ImVec2(k1.x + pad * 2.f + lw, k1.y));
        SkinKeycap(dl, k0, k1, hov, a, L.H);
        Text(dl, Font::Small, ImVec2(x + pad, y), Alpha(col::Ice, a), key);
        Text(dl, Font::Small, ImVec2(k1.x + pad * 1.5f, y), Alpha(hov ? col::OrangeText : col::IceDim, a), hints[i].label);
        if (hov && in.click) nav |= hints[i].nav;
        x = k1.x + pad * 1.5f + lw + L.H * 0.035f;
    }
    return nav;
}

bool g_mapView = true;  // Atlas3 2026-11-06: Campaign shows the mission map ([UI] CampaignMap, Tab / pad Back toggles)
int g_campEdit = -1;    // Menus 2026-11-28: the lobby row being edited (-1 none)
bool g_mapViewRead;     // Atlas3 2026-11-06: [UI] CampaignMap read (once)
bool g_mapCompactTest;  // Atlas3 2026-11-06: dev, [UI] DebugScreen=CampaignMapCompact: the Action Report size of the map
bool ConListShowing();   // Forge9 (CONSTRUCT, below): the map list / layouts list is up (rows only select there)
unsigned StandardHints(ImDrawList* dl, const InputFrame& in, float a, bool back) {
    Hint kb[] = {{"ENTER", "Select", NavAccept}, {"ESC", "Back", NavBack}, {"ARROWS", "Move", 0}, {"TAB", "Map", NavTab}};
    Hint pad[] = {{"A", "Select", NavAccept}, {"B", "Back", NavBack}, {"D-PAD", "Move", 0}, {"BACK", "Map", NavTab}};
    Hint* h = in.pad ? pad : kb;
    if (!back) { h[1] = h[2]; return KeyHints(dl, in, h, 2, a); }
    if (ConListShowing()) return KeyHints(dl, in, h, 3, a);   // Forge9: ENTER Select, ESC Back, ARROWS Move
    // Menus 2026-11-28: the value-row screens (lobby, MODIFIERS, settings): Left / Right change the highlighted value;
    // with the mouse, a click edits a row (then the wheel changes it). While a row is being edited: how to finish.
    if (ValueEditingNow()) {
        Hint ed[] = {{"ENTER", "Done", 0}, {"ESC", "Done", 0}, {"WHEEL", "Change", 0}, {"< >", "Change", 0}};  // (not clickable: a click already ends editing)
        Hint edPad[] = {{"A", "Done", 0}, {"B", "Done", 0}, {"D-PAD", "Change", 0}};
        return in.pad ? KeyHints(dl, in, edPad, 3, a) : KeyHints(dl, in, ed, 4, a);
    }
    h[2].label = "Move / Change";
    if (g_screen == Screen::Campaign && !g_modOpen) {  // Atlas3 2026-11-06: the map / picture switch
        h[3].label = g_mapView ? "Picture" : "Map";
        if (in.pad) return KeyHints(dl, in, h, 4, a);
        Hint c[] = {h[0], h[1], h[2], {"CLICK", "Edit value", 0}, h[3]};
        return KeyHints(dl, in, c, 5, a);
    }
    if (g_screen == Screen::Settings && SettingsPagesOnHud()) {   // HudScale2: the full-screen preview (a held key: not clickable)
        if (in.pad) { Hint c[] = {h[0], h[1], h[2], {"Y", "Hold: full-screen HUD", 0}}; return KeyHints(dl, in, c, 4, a); }
        Hint c[] = {h[0], h[1], h[2], {"CLICK", "Edit value", 0}, {"F", "Hold: full-screen HUD", 0}};
        return KeyHints(dl, in, c, 5, a);
    }
    if (in.pad) return KeyHints(dl, in, h, 3, a);
    Hint c[] = {h[0], h[1], h[2], {"CLICK", "Edit value", 0}};
    return KeyHints(dl, in, c, 4, a);
}

void BuildLists();
// Menus 2026-11-28: [UI] LastStage written before the LP1 names changed still finds its stage by the "(sNNN)" id
bool SameStage(const StageEntry& e, const std::string& last) {
    if (e.label == last) return true;
    return !e.stageId.empty() && last.size() > e.stageId.size() + 2 &&
           last.compare(last.size() - e.stageId.size() - 2, std::string::npos, "(" + e.stageId + ")") == 0;
}
std::string ContinueLine() {
    std::string stage = IniStr(L"UI", L"LastStage", "");
    int game = IniInt(L"UI", L"LastGame", 0), diff = IniInt(L"UI", L"LastDifficulty", 1);
    if (diff < 0 || diff > 3) diff = 1;
    if (!stage.empty()) {  // Relay 2026-11-02 (lead): the game comes from the stage itself, not from LastGame
        BuildLists();
        for (auto& e : g_lp2) if (e.label == stage) game = 2;
        for (auto& e : g_lp1) if (SameStage(e, stage)) { game = 1; stage = e.label; }  // Menus 2026-11-28: renamed labels
    }
    if (stage.empty()) {
        unsigned p = CampaignProgress();
        if (p >= 78 && p < 0xC2) {
            const char* nm = *(const char**)(0x017465F8 + p * 16 + 12);
            const BYTE* b = (const BYTE*)(0x017465F8 + p * 16);
            char buf[96];
            if (b[2] == 0) sprintf_s(buf, "Episode %d  -  Prologue", b[1]);
            else sprintf_s(buf, "Episode %d  -  Chapter %d", b[1], b[2]);
            (void)nm;
            stage = buf;
            game = 2;
        }
    }
    if (stage.empty() && !LoadedLp1Table().empty()) {  // the LP1 stage this launch has loaded
        BuildLists();
        for (auto& e : g_lp1) if (e.lp1Table == LoadedLp1Table()) { stage = e.label; game = 1; }
    }
    if (stage.empty()) return "";
    return std::string("Continue:  ") + (game == 1 ? "Lost Planet  -  " : "Lost Planet 2  -  ") + stage + "  -  " + kDiff[diff];
}

// ---------------------------------------------------------------- campaign screen
void BuildLists() {
    if (g_listsBuilt) return;
    BuildStageLists(&g_lp1, &g_lp2);
    g_listsBuilt = true;
    // defaults: the last stage started from this menu, the LP1 stage this launch has loaded, the furthest LP2 chapter
    std::string last = IniStr(L"UI", L"LastStage", "");
    int lastGame = IniInt(L"UI", L"LastGame", 0);
    g_diff = IniInt(L"UI", L"LastDifficulty", 1);
    if (g_diff < 0 || g_diff > 3) g_diff = 1;
    unsigned prog = CampaignProgress();
    for (int i = 0; i < (int)g_lp2.size(); i++) {
        if (g_lp2[i].tableIndex <= (int)prog) g_stage[2] = i;
        if (lastGame == 2 && g_lp2[i].label == last) { g_stage[2] = i; break; }
    }
    for (int i = 0; i < (int)g_lp1.size(); i++)
        if (g_lp1[i].lp1Table == LoadedLp1Table()) g_stage[1] = i;
    for (int i = 0; i < (int)g_lp1.size(); i++)  // Relay 2026-11-02: the last LP1 stage started from here wins
        if (lastGame == 1 && SameStage(g_lp1[i], last)) { g_stage[1] = i; break; }
    g_game = lastGame == 1 || (lastGame == 0 && !LoadedLp1Table().empty()) ? 1 : 2;
    if (g_lp1.empty()) g_game = 2;
    Log("ui: %zu LP1 stages, %zu LP2 chapters (progress %u, LP1 table loaded: %s)", g_lp1.size(), g_lp2.size(), prog,
        LoadedLp1Table().empty() ? "none" : LoadedLp1Table().c_str());
}

const char* StageState(const StageEntry& e) {
    if (e.locked) return "LOCKED";
    if (!Lp1EntryReady(e)) return Lp1StagesBuilding() ? "CONVERTING..." : "NOT BUILT";  // Kit 2026-12-04
    return "";
}

// Right side, Halo-style: a big 16:9 picture of the stage, then its name and description underneath.
void DetailPanel(ImDrawList* dl, float a, StageEntry* st) {
    float x = L.rx, y = L.H * 0.40f, w = L.rw;
    float ih = fminf(w * 9.f / 16.f, L.H * 0.30f), iw = ih * 16.f / 9.f;
    float h = ih + L.H * 0.255f;  // Atlas3 2026-11-06: + the best-rank line (was 0.22)
    Panel(dl, ImVec2(x - L.H * 0.02f, y), ImVec2(x + w, y + h), a);
    ImVec2 i0(x - L.H * 0.02f + (w + L.H * 0.02f - iw) * 0.5f, y), i1(i0.x + iw, y + ih);
    if (ID3D11ShaderResourceView* pic = st ? ChapterPicture(*st) : nullptr) {
        // crossfade when the stage changes
        static const StageEntry* shown;
        static float fade = 1.f;
        if (shown != st) { shown = st; fade = 0.f; }
        fade = fminf(1.f, fade + ImGui::GetIO().DeltaTime * 5.f);
        float pa = PictureAspect(pic), ba = (i1.x - i0.x) / (i1.y - i0.y);
        if (fabsf(pa - ba) < 0.05f) {
            dl->AddImage((ImTextureID)pic, i0, i1, ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32_WHITE, a * fade));
        } else {  // another shape (LP2's round menu pictures): a dimmed cover-crop behind, the whole picture centred
            float v = 0.5f * (1.f - pa / ba);  // crop top/bottom so the copy fills the frame's width
            dl->AddImage((ImTextureID)pic, i0, i1, ImVec2(0.f, v), ImVec2(1.f, 1.f - v), Alpha(IM_COL32(70, 80, 90, 255), a * fade));
            float fw = (i1.y - i0.y) * pa, cx = (i0.x + i1.x) * 0.5f;
            dl->AddImage((ImTextureID)pic, ImVec2(cx - fw * 0.5f, i0.y), ImVec2(cx + fw * 0.5f, i1.y), ImVec2(0, 0), ImVec2(1, 1),
                         Alpha(IM_COL32_WHITE, a * fade));
        }
    } else {
        dl->AddRectFilled(i0, i1, Alpha(col::SteelEdge, a * 0.5f));
        const char* t = "NO PICTURE YET";
        Text(dl, Font::Small, ImVec2((i0.x + i1.x - TextWidth(Font::Small, t)) * 0.5f, (i0.y + i1.y) * 0.5f - FontSize(Font::Small) * 0.5f),
             Alpha(col::Muted, a), t, FontSize(Font::Small) * 0.1f);
    }
    dl->AddRectFilled(ImVec2(i0.x, i1.y - L.H * 0.003f), ImVec2(i1.x, i1.y), Alpha(col::Orange, a));  // orange rule
    float ty = y + ih + L.H * 0.018f;
    Text(dl, Font::Small, ImVec2(x, ty), Alpha(col::IceDim, a), g_game == 1 ? "LOST PLANET" : "LOST PLANET 2",
         FontSize(Font::Small) * 0.1f);
    ty += L.H * 0.04f;
    if (!st) {
        Text(dl, Font::Body, ImVec2(x, ty), Alpha(col::Muted, a), "No stages found.");
        return;
    }
    float wrap = w - L.H * 0.03f;
    dl->AddText(GetFont(Font::Body), FontSize(Font::Body), ImVec2(x, ty), Alpha(col::Ice, a), st->label.c_str(), nullptr, wrap);
    ty += GetFont(Font::Body)->CalcTextSizeA(FontSize(Font::Body), FLT_MAX, wrap, st->label.c_str()).y + L.H * 0.015f;
    {  // Atlas3 2026-11-06: best rank (LP2's save; LP1: our LPCStats.ini record) and the difficulties it was cleared on
        int r = StageBestRank(*st), mask = st->game == 2 ? MapClearedMask(st->episode, StagePart(*st)) : 0;
        float fs = FontSize(Font::Small), tx = x;
        tx += Text(dl, Font::Small, ImVec2(tx, ty), Alpha(col::Muted, a), "BEST RANK  ", fs * 0.06f);
        tx += Text(dl, Font::Small, ImVec2(tx, ty), Alpha(r ? col::Orange : col::Muted, a), r ? MapRankLetter(r) : "-", fs * 0.06f);
        if (st->game == 2 && StagePart(*st) > 0) {
            static const char* kD[] = {"E", "N", "H", "X"};
            tx += Text(dl, Font::Small, ImVec2(tx, ty), Alpha(col::Muted, a), "      CLEARED  ", fs * 0.06f);
            for (int i = 0; i < 4; i++)
                tx += Text(dl, Font::Small, ImVec2(tx, ty), Alpha((mask >> i) & 1 ? col::Orange : col::SteelEdge, a), kD[i], fs * 0.06f) + fs * 0.6f;
        }
        ty += L.H * 0.035f;
    }
    dl->AddText(GetFont(Font::Small), FontSize(Font::Small), ImVec2(x, ty), Alpha(col::IceDim, a), st->detail.c_str(), nullptr, wrap);
    ty += GetFont(Font::Small)->CalcTextSizeA(FontSize(Font::Small), FLT_MAX, wrap, st->detail.c_str()).y + L.H * 0.015f;
    const char* note = st->locked ? "Not reached yet in your campaign."
                     : st->game == 1 ? "Loads in LP2's prologue area for now (LP1's own enemies and missions come later)."
                     : "Ready.";
    dl->AddText(GetFont(Font::Small), FontSize(Font::Small), ImVec2(x, ty), Alpha(col::Muted, a), note, nullptr, wrap);
    ty += L.H * 0.05f;
    if (!g_campMsg.empty())
        dl->AddText(GetFont(Font::Small), FontSize(Font::Small), ImVec2(x, ty), Alpha(col::OrangeText, a), g_campMsg.c_str(), nullptr, wrap);
}

void StageList(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt, float px) {
    auto& l = List(g_game);
    float x = px, y0 = L.H * 0.30f;
    Text(dl, Font::Body, ImVec2(x, L.H * 0.235f), Alpha(col::IceDim, a), g_game == 1 ? "SELECT STAGE  -  LOST PLANET" : "SELECT CHAPTER  -  LOST PLANET 2",
         FontSize(Font::Body) * 0.05f);
    if (l.empty()) { g_listOpen = false; return; }
    float rowH = L.H * 0.048f;
    int visible = (int)((L.H * 0.86f - y0) / rowH);
    int n = (int)l.size();
    if (nav & NavUp) g_listSel = (g_listSel + n - 1) % n;
    if (nav & NavDown) g_listSel = (g_listSel + 1) % n;
    if (in.wheel != 0.f) g_listSel = (std::max)(0, (std::min)(n - 1, g_listSel - (int)in.wheel * 3));
    int top = (int)g_listTop;
    if (g_listSel < top) top = g_listSel;
    if (g_listSel >= top + visible) top = g_listSel - visible + 1;
    g_listTop = (float)top;
    float w = L.panelW;
    bool choose = (nav & NavAccept) != 0;
    for (int i = top; i < n && i < top + visible; i++) {
        float y = y0 + (i - top) * rowH;
        ImVec2 p0(x - L.H * 0.014f, y - L.H * 0.006f), p1(x + w, y + rowH - L.H * 0.008f);
        bool hov = Inside(in, p0, p1);
        if (hov && in.mouseMoved) g_listSel = i;
        if (hov && in.click) { g_listSel = i; choose = true; }
        bool sel = i == g_listSel;
        if (sel) {
            SkinRowSel(dl, p0, p1, p0.x - L.H * 0.006f, p0.x, WithA(col::Orange, 60), a);
        }
        const char* tag = StageState(l[i]);
        char rk[8] = "";  // Atlas3 2026-11-06: the chapter's best rank as the row's tag
        if (!*tag) { int r = StageBestRank(l[i]); if (r) { sprintf_s(rk, "%s", MapRankLetter(r)); tag = rk; } }
        float tagW = *tag ? TextWidth(Font::Small, tag) + L.H * 0.02f : 0.f;
        // fit the label: cut with "..." if it runs into the tag
        std::string s = l[i].label;
        float maxW = w - tagW - L.H * 0.02f;
        if (TextWidth(Font::Body, s.c_str()) > maxW) {
            while (s.size() > 4 && TextWidth(Font::Body, (s + "...").c_str()) > maxW) s.pop_back();
            s += "...";
        }
        ImU32 c = l[i].locked || !Lp1EntryReady(l[i]) ? col::Muted : sel ? col::SelText : col::Ice;  // Kit 2026-12-04: converting = greyed
        Text(dl, Font::Body, ImVec2(x, y), Alpha(c, a), s.c_str());
        if (*tag) Text(dl, Font::Small, ImVec2(x + w - tagW, y + L.H * 0.004f), Alpha(!strcmp(tag, "LOADED") || tag == rk ? col::Orange : col::Muted, a), tag);  // Atlas3 2026-11-06: rank tag orange
    }
    if (n > visible) {  // scroll bar
        float bx = x + w + L.H * 0.012f, h = visible * rowH;
        dl->AddRectFilled(ImVec2(bx, y0), ImVec2(bx + L.H * 0.003f, y0 + h), Alpha(col::SteelEdge, a));
        float t0 = y0 + h * top / n, t1 = y0 + h * (top + visible) / n;
        dl->AddRectFilled(ImVec2(bx - L.H * 0.001f, t0), ImVec2(bx + L.H * 0.004f, t1), Alpha(col::Orange, a));
    }
    (void)dt;
    if (choose) { g_stage[g_game] = g_listSel; g_listOpen = false; g_campMsg.clear(); InputReset(); }
    if (nav & NavBack) { g_listOpen = false; InputReset(); }
}

// Halo-style modifiers: one row per rule with < value >, the selected rule's description below; rules without an
// effect yet are greyed with "coming later" (the whole plan shows, nothing pretends). Saved to [Rules] at once.
// Menus 2026-11-28: click-to-edit (ui_internal.h): the wheel moves the highlight; a click on a rule edits it (lit value
// box), then the wheel / Left / Right change it; a click on < or > steps once; keyboard / pad Left / Right as before.
// The same list is the pause menu's MODIFIERS page when the host has CHANGE RULES MID-GAME on (HostRulesFrame).
// Roar6 2026-12-22 (Chris: "Also categorize all the modifiers"): the categories come first (name + how many of its
// rules differ from the default), Enter / A / a click opens one; inside, a tab strip as SETTINGS has (Q / E, LB / RB,
// or a click) switches category and Back returns to the categories. Each category (and the whole list) has a RESET
// row behind a YES / NO box. Only order and grouping changed: the [Rules] keys, values, defaults and what a guest gets
// are the same; g_rule / g_modSel / HitRow(HitModifiers, i) still use the kRules index.
int g_modEdit = -1;   // the rule being edited (-1 none)
int g_modTop;         // first row shown
int g_modCat = -1;    // the open category (-1: the category list)
int g_catSel;         // the category list's highlighted row: 0..kCatN-1, kCatN = RESET ALL, kCatN + 1 = BACK (lobby)
int g_resetAsk = -1;  // the YES / NO box: -1 none, 0..kCatN-1 that category, kCatN everything
int g_resetSel = 1;
float g_resetT;
constexpr int kModBack = kRuleN, kModReset = kRuleN + 1;   // g_modSel codes of the BACK / RESET rows in a category

struct RuleCat { const char* name; const wchar_t* keys[14]; };
constexpr RuleCat kCats[] = {
    {"GENERAL", {L"MidGameRules", L"FriendlyFire", L"BattleGauge", L"RespawnTime"}},
    {"SQUAD", {L"Characters", L"Lp1Partners", L"SquadDrops"}},
    {"WEAPONS", {L"Arsenal", L"Loadouts", L"Loadout", L"KeepWeapons", L"ActiveReload", L"ReloadCancel", L"ReloadThroughJump",
                 L"SwapWhileMoving", L"WeakSpots", L"Ammo", L"FireRate", L"BlastSize"}},   // Mods1 2026-12-23
    {"THERMAL ENERGY", {L"ThermalEnergy", L"TEngSupplier", L"LifeSteal", L"FreeHealing"}},
    {"ENEMIES", {L"EnemyScaling", L"CoopHealthPerPlayer", L"CoopBotWeight", L"EnemyHitReactions", L"EnemySenses", L"EnemySpeed",
                 L"EnemyDamage", L"AkridSize", L"EnemyAggression", L"EnemyAim"}},
    {"MOVEMENT", {L"Movement", L"Knockdowns", L"DoubleRoll", L"Gravity"}},
    {"VITAL SUITS", {L"VsMovement", L"VsArmor", L"VsEnergy", L"HoverTime"}},   // Mods1 2026-12-23
    {"SPRINT", {L"Sprint", L"SprintOmni", L"SprintSwap", L"SprintTeng", L"LP2Dash"}},
    {"GRAPPLE", {L"GrappleRange", L"GrappleInAir", L"GrappleChain", L"GrappleAfterFlip", L"GrappleShoot"}},
};
constexpr int kCatN = sizeof(kCats) / sizeof(kCats[0]);
constexpr int CatKeys() {   // every key named by a category (the static half of the check; BuildCats does the rest)
    int n = 0;
    for (const auto& c : kCats)
        for (const wchar_t* k : c.keys) n += k ? 1 : 0;
    return n;
}
static_assert(CatKeys() == kRuleN, "modifiers: every rule in kRules must be in exactly one category of kCats");
int g_catRule[kCatN][14];   // kRules index per category row
int g_catLen[kCatN];
int g_ruleCat[kRuleN];
int g_catErrors = -1;       // door menu.catErrors: keys missing / twice / unknown (0 = each rule in exactly one category)
void BuildCats() {
    if (g_catErrors >= 0) return;
    g_catErrors = 0;
    for (int i = 0; i < kRuleN; i++) g_ruleCat[i] = -1;
    for (int c = 0; c < kCatN; c++) {
        g_catLen[c] = 0;
        for (const wchar_t* k : kCats[c].keys) {
            if (!k) continue;
            int f = -1;
            for (int i = 0; i < kRuleN; i++) if (kRules[i].key && !wcscmp(kRules[i].key, k)) f = i;
            if (f < 0) { g_catErrors++; Log("ui: modifiers: category %s names %ls, which is no rule", kCats[c].name, k); continue; }
            if (g_ruleCat[f] >= 0) { g_catErrors++; Log("ui: modifiers: rule %ls is in %s and %s", k, kCats[g_ruleCat[f]].name, kCats[c].name); continue; }
            g_ruleCat[f] = c;
            g_catRule[c][g_catLen[c]++] = f;
        }
    }
    for (int i = 0; i < kRuleN; i++)
        if (kRules[i].key && g_ruleCat[i] < 0) { g_catErrors++; Log("ui: modifiers: rule %ls is in no category", kRules[i].key); }
    Log("ui: modifiers: %d rules in %d categories%s", kRuleN, kCatN, g_catErrors ? " (ERRORS above)" : "");
}
int RuleIndexOf(int i, std::string v) {   // an LPC.ini / host value -> the option index (ReadRules' rules)
    const RuleDef& r = kRules[i];
    if (v == "1" && r.n == 2 && !strcmp(r.opts[0], "On")) v = "On";
    if (v == "0" && r.n == 2 && !strcmp(r.opts[1], "Off")) v = "Off";
    if (v == "1" && r.n == 2 && !strcmp(r.opts[1], "On")) v = "On";
    if (v == "0" && r.n == 2 && !strcmp(r.opts[0], "Off")) v = "Off";
    int k0 = 0;
    for (int k = 0; k < r.n; k++)
        if (v == r.opts[k] || (r.ini[k] && v == r.ini[k])) k0 = k;
    return k0;
}
// cat < 0 or kCatN: every rule; option 0 is each rule's default (ReadRules). keepMidGame (the pause menu's page): CHANGE
// RULES MID-GAME stays as it is (its default, Off, would close the page the reset was made on)
void ResetRules(int cat, bool keepMidGame) {
    int n = 0;
    for (int i = 0; i < kRuleN; i++) {
        if (!kRules[i].key || (cat >= 0 && cat < kCatN && g_ruleCat[i] != cat)) continue;
        if (keepMidGame && !wcscmp(kRules[i].key, L"MidGameRules")) continue;
        const RuleDef& r = kRules[i];
        if (g_rule[i] != 0) n++;
        g_rule[i] = 0;
        IniWrite(L"Rules", r.key, r.ini[0] ? r.ini[0] : r.opts[0]);
    }
    Log("ui: rules reset to default: %s (%d changed back)", cat >= 0 && cat < kCatN ? kCats[cat].name : "all", n);
    ValueChanged();
}
void OpenCat(int c) {
    g_modCat = c;
    g_modEdit = -1;
    g_modTop = 0;
    if (c >= 0) {
        if (g_modSel >= kRuleN || g_ruleCat[g_modSel] != c) g_modSel = g_catLen[c] ? g_catRule[c][0] : kModBack;
        g_catSel = c;
    }
}
// The rule list inside x .. x + w, y .. bottom (help under it). lobby: the lobby look (sliding bar, BACK row, Back
// closes the panel); else the pause menu page (Back is the caller's; while editing it only ends editing).
// readOnly: a guest's view of the host's rules. Returns true when the mouse used the list.
bool RulesList(ImDrawList* dl, const InputFrame& in, unsigned* navp, float a, float dt, float x, float y0, float w,
               float bottom, float H, bool lobby, bool readOnly, bool active) {
    ReadRules();
    BuildCats();
    unsigned nav = active ? *navp : 0;
    int value[kRuleN];
    for (int i = 0; i < kRuleN; i++)
        value[i] = readOnly && kRules[i].key ? RuleIndexOf(i, [&] { char k[64]; WideCharToMultiByte(CP_UTF8, 0, kRules[i].key, -1, k, 64, nullptr, nullptr);
                                                                  std::string v = HostRule(k); return v.empty() ? std::string(kRules[i].opts[0]) : v; }())
                                              : g_rule[i];
    auto changedIn = [&](int c) { int n = 0; for (int k = 0; k < g_catLen[c]; k++) n += value[g_catRule[c][k]] != 0; return n; };
    if (readOnly && g_resetAsk >= 0) g_resetAsk = -1;
    if (g_modCat >= kCatN) g_modCat = -1;
    // ---- the YES / NO box of a RESET row: takes all input while it is up
    if (g_resetAsk >= 0) {
        g_resetT += dt;
        ImVec2 ds = ImGui::GetIO().DisplaySize;
        char q[200];
        bool keep = !lobby && (g_resetAsk >= kCatN || g_resetAsk == g_ruleCat[0]);   // kRules[0] = CHANGE RULES MID-GAME
        if (g_resetAsk >= kCatN) sprintf_s(q, "Set every modifier back to its default?%s", keep ? " CHANGE RULES MID-GAME stays on." : "");
        else sprintf_s(q, "Set the %s modifiers back to their defaults?%s", kCats[g_resetAsk].name, keep ? " CHANGE RULES MID-GAME stays on." : "");
        int ans = ConfirmBox(dl, ds.x, ds.y, fminf(1.f, g_resetT * 5.f), g_resetT, q, 1, &g_resetSel, in, active ? *navp : 0);
        if (active) *navp = 0;
        if (ans == 1) ResetRules(g_resetAsk, keep);
        if (ans) { Log("ui: reset %s: %s", g_resetAsk >= kCatN ? "all" : kCats[g_resetAsk].name, ans == 1 ? "yes" : "no"); g_resetAsk = -1; InputReset(); }
        return true;
    }
    int& top = g_modTop;
    bool used = false, clickUsed = false;
    bool showSel = active || lobby;
    Font rf = lobby ? Font::Body : Font::Small;
    float fh = FontSize(rf);
    float rowH = H * 0.045f, helpH = lobby ? 0.f : H * 0.16f;
    bool accept = (nav & NavAccept) != 0, back = (nav & NavBack) != 0;
    if (active) *navp &= ~(NavUp | NavDown | NavLeft | NavRight | NavAccept | NavPrev | NavNext);
    int ws = WheelSteps(in.wheel);
    auto selBar = [&](float y) {
        if (lobby) SelectionBar(dl, x, y, w, a, dt);
        else {
            float sy = y - H * 0.004f;
            SkinRowSel(dl, ImVec2(x - H * 0.012f, sy), ImVec2(x + w, sy + rowH), x - H * 0.017f, x - H * 0.012f, WithA(col::Orange, 55), a);
        }
    };
    auto scroll = [&](int pos, int n, int vis, bool follow) {
        if (follow) { if (pos < top) top = pos; if (pos >= top + vis) top = pos - vis + 1; }
        if (top > n - vis) top = n - vis;
        if (top < 0) top = 0;
    };
    auto arrows = [&](int n, int vis, float ly, float up = 0.03f) {   // up: how far above the list the "^" sits
        if (top > 0) Text(dl, Font::Small, ImVec2(x + w - H * 0.03f, ly - H * up), Alpha(col::Orange, a), "^");
        if (top + vis < n) Text(dl, Font::Small, ImVec2(x + w - H * 0.03f, ly + vis * rowH - H * 0.005f), Alpha(col::Orange, a), "v");
    };

    if (g_modCat < 0) {
        // ================================================================ the categories
        g_modEdit = -1;
        std::vector<int> rows;   // 0..kCatN-1 categories, kCatN RESET ALL, kCatN + 1 BACK
        for (int c = 0; c < kCatN; c++) rows.push_back(c);
        if (!readOnly) rows.push_back(kCatN);
        if (lobby) rows.push_back(kCatN + 1);
        const int n = (int)rows.size();
        int pos = 0;
        for (int k = 0; k < n; k++) if (rows[k] == g_catSel) pos = k;
        int vis = (int)((bottom - helpH - y0) / rowH);
        if (vis < 4) vis = 4;
        bool follow = false;
        if (nav & NavUp) { pos = (pos + n - 1) % n; follow = true; }
        if (nav & NavDown) { pos = (pos + 1) % n; follow = true; }
        bool overList = Inside(in, ImVec2(x - H * 0.014f, y0), ImVec2(x + w, y0 + vis * rowH));
        if (ws && overList) { for (int k = 0; k < abs(ws); k++) pos = (pos + n + (ws > 0 ? -1 : 1)) % n; follow = true; used = true; }
        g_catSel = rows[pos];
        scroll(pos, n, vis, follow);
        auto rowY = [&](int k) { return y0 + (k - top) * rowH; };
        if (showSel && pos >= top && pos < top + vis) selBar(rowY(pos));
        arrows(n, vis, y0);
        int clicked = -1;
        for (int k = top; k < n && k < top + vis; k++) {
            int r = rows[k];
            float y = rowY(k);
            bool sel = showSel && k == pos;
            ImVec2 p0(x - H * 0.014f, y - H * 0.004f), p1(x + w, y + rowH - H * 0.004f);
            bool hov = Inside(in, p0, p1);
            if (hov && in.mouseMoved) { g_catSel = r; used = true; }
            if (hov && !sel) SkinRowHover(dl, p0, p1, a);
            float ty = y + (rowH - H * 0.008f - fh) * 0.5f;
            HitRow(HitModCats, r == kCatN + 1 ? 99 : r == kCatN ? 100 : r, p0.x, p0.y, p1.x, p1.y, 0, 0, -1, -1);
            if (hov && in.click) { clicked = r; clickUsed = true; }
            const char* label = r < kCatN ? kCats[r].name : r == kCatN ? "RESET ALL TO DEFAULT" : "BACK";
            ImU32 lc = sel ? col::SelText : r == kCatN ? col::IceDim : col::Ice;
            Text(dl, rf, ImVec2(x, ty), Alpha(lc, a), label, fh * 0.05f);
            if (r < kCatN) {
                int ch = changedIn(r);
                char b[48];
                if (ch) sprintf_s(b, "%d changed", ch); else sprintf_s(b, "default");
                float vw = TextWidth(rf, b);
                Text(dl, rf, ImVec2(x + w - H * 0.03f - vw, ty), Alpha(ch ? col::OrangeText : sel ? col::Ice : col::Muted, a), b);
            }
        }
        if (clicked >= 0) { g_catSel = clicked; accept = true; used = true; }
        // description under the list
        float hy = y0 + vis * rowH + H * 0.02f;
        if (showSel) {
            std::string d;
            if (g_catSel < kCatN) {
                for (int k = 0; k < g_catLen[g_catSel]; k++) {
                    std::string l = kRules[g_catRule[g_catSel][k]].label;
                    for (size_t j = 1; j < l.size(); j++) l[j] = (char)tolower((unsigned char)l[j]);
                    d += (k ? ", " : "") + l;
                }
                d += ".";
            } else if (g_catSel == kCatN) d = "Sets every modifier back to its default (asks first).";
            if (!d.empty()) hy += Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::IceDim, a), d.c_str(), w) + H * 0.008f;
        }
        if (readOnly) Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::OrangeText, a), "The host's rules (read-only: only the host changes them).", w);
        if (accept) {
            if (g_catSel < kCatN) { OpenCat(g_catSel); Log("ui: modifiers: %s opened", kCats[g_catSel].name); InputReset(); }
            else if (g_catSel == kCatN && !readOnly) { g_resetAsk = kCatN; g_resetSel = 1; g_resetT = 0.f; InputReset(); }
            else if (g_catSel == kCatN + 1 && lobby) { g_modOpen = false; InputReset(); }
        } else if (lobby && back) { g_modOpen = false; InputReset(); }
        if (clickUsed && !lobby) used = true;
        return used;
    }

    // ================================================================ one category: the tab strip, then its rules
    const int cat = g_modCat;
    {
        const char* capL = in.pad ? "LB" : "Q";
        const char* capR = in.pad ? "RB" : "E";
        float pad = H * 0.006f;
        float capW = fmaxf(TextWidth(Font::Small, capL), TextWidth(Font::Small, capR)) + pad * 2.f;
        Font tf = Font::Small;
        float tr = FontSize(tf) * 0.05f, gap = H * 0.018f, th = FontSize(tf), ty = y0;
        int go = -2;
        if (nav & NavPrev) go = (cat + kCatN - 1) % kCatN;
        if (nav & NavNext) go = (cat + 1) % kCatN;
        auto capBox = [&](float cx, const char* t, int to) {
            ImVec2 c0(cx, ty - pad * 0.5f), c1(cx + capW, ty + th + pad * 0.5f);
            bool hov = Inside(in, c0, c1);
            dl->AddRect(c0, c1, Alpha(hov ? col::Orange : col::IceDim, a * 0.8f), H * 0.003f);
            Text(dl, Font::Small, ImVec2(cx + (capW - TextWidth(Font::Small, t)) * 0.5f, ty), Alpha(col::Ice, a), t);
            if (hov && in.click) { go = to; clickUsed = true; }
        };
        capBox(x, capL, (cat + kCatN - 1) % kCatN);
        capBox(x + w - capW, capR, (cat + 1) % kCatN);
        float s0 = x + capW + H * 0.015f, s1 = x + w - capW - H * 0.015f, total = 0.f, before = 0.f, off = 0.f;
        for (int c = 0; c < kCatN; c++) { float tw = TextWidth(tf, kCats[c].name, tr); if (c < cat) before += tw + gap; total += tw + gap; }
        total -= gap;
        if (total > s1 - s0) off = fminf(fmaxf(before + TextWidth(tf, kCats[cat].name, tr) * 0.5f - (s1 - s0) * 0.5f, 0.f), total - (s1 - s0));
        dl->PushClipRect(ImVec2(s0 - pad, ty - pad), ImVec2(s1 + pad, ty + th * 1.6f), true);
        float tx = s0 - off;
        for (int c = 0; c < kCatN; c++) {
            float tw = TextWidth(tf, kCats[c].name, tr);
            ImVec2 p0(fmaxf(tx - pad, s0), ty - pad), p1(fminf(tx + tw + pad, s1), ty + th * 1.25f);
            bool hov = p1.x > p0.x && Inside(in, p0, p1), sel = c == cat;
            float vf = tw > 0.f ? fmaxf(0.f, fminf(tx + tw, s1) - fmaxf(tx, s0)) / tw : 1.f;   // cut at an end: fainter
            float ta = a * (vf >= 0.999f ? 1.f : 0.35f * vf);
            Text(dl, tf, ImVec2(tx, ty), Alpha(sel ? col::SelText : hov ? col::Ice : col::IceDim, ta), kCats[c].name, tr);
            if (sel) dl->AddRectFilled(ImVec2(tx, ty + th * 1.25f), ImVec2(tx + tw, ty + th * 1.25f + H * 0.003f), Alpha(col::Orange, a));
            if (p1.x > p0.x) HitRow(HitModCats, 200 + c, p0.x, p0.y, p1.x, p1.y, 0, 0, -1, -1);
            if (hov && in.click && !sel) { go = c; clickUsed = true; }
            tx += tw + gap;
        }
        dl->PopClipRect();
        float sb = ty + th * 1.6f;
        dl->AddRectFilled(ImVec2(x, sb), ImVec2(x + w, sb + H * 0.0015f), Alpha(col::SteelEdge, a));
        if (go >= 0 && go != cat) {
            OpenCat(go);
            Log("ui: modifiers: %s opened (tab)", kCats[go].name);
            used = true;
            if (clickUsed && !lobby) used = true;
            return used;   // the new category draws next frame
        }
        y0 = sb + H * 0.02f;
    }
    std::vector<int> rows;   // kRules indexes, then kModReset (not for guests), then kModBack (lobby)
    for (int k = 0; k < g_catLen[cat]; k++) rows.push_back(g_catRule[cat][k]);
    if (!readOnly) rows.push_back(kModReset);
    if (lobby) rows.push_back(kModBack);
    const int n = (int)rows.size();
    auto editable = [&](int i) { return !readOnly && i < kRuleN && kRules[i].key && kRules[i].live && kRules[i].n > 1; };
    int pos = 0;
    for (int k = 0; k < n; k++) if (rows[k] == g_modSel) pos = k;
    int vis = (int)((bottom - helpH - y0) / rowH);
    if (vis < 4) vis = 4;
    bool follow = false;
    if (nav & NavUp) { pos = (pos + n - 1) % n; follow = true; }
    if (nav & NavDown) { pos = (pos + 1) % n; follow = true; }
    g_modSel = rows[pos];
    int delta = readOnly ? 0 : (nav & NavLeft) ? -1 : (nav & NavRight) ? 1 : 0;
    if (g_modEdit >= 0 && (g_modEdit != g_modSel || !active && !lobby)) g_modEdit = -1;   // moved to another row
    if (g_modEdit >= 0 && (accept || back)) {   // Enter / A, Esc / B / right click: done editing (Back stays here)
        Log("ui: editing done (%s)", accept ? "enter" : "back");
        g_modEdit = -1;
        accept = back = false;
        *navp &= ~NavBack;
    }
    bool overList = Inside(in, ImVec2(x - H * 0.014f, y0), ImVec2(x + w, y0 + vis * rowH));
    if (ws && g_modEdit >= 0) delta = ws > 0 ? 1 : -1;            // editing: the wheel changes the value
    else if (ws && overList) { for (int k = 0; k < abs(ws); k++) pos = (pos + n + (ws > 0 ? -1 : 1)) % n; g_modSel = rows[pos]; follow = true; used = true; }
    scroll(pos, n, vis, follow);
    auto rowY = [&](int k) { return y0 + (k - top) * rowH; };
    if (showSel && pos >= top && pos < top + vis) selBar(rowY(pos));
    arrows(n, vis, y0, 0.019f);   // (under the tab strip's line)
    for (int k = top; k < n && k < top + vis; k++) {
        int i = rows[k];
        float y = rowY(k);
        bool sel = showSel && i == g_modSel;
        ImVec2 p0(x - H * 0.014f, y - H * 0.004f), p1(x + w, y + rowH - H * 0.004f);
        bool hov = Inside(in, p0, p1);
        if (hov && in.mouseMoved && g_modEdit < 0) { g_modSel = i; used = true; }   // hover highlights (not while editing)
        if (hov && !sel) SkinRowHover(dl, p0, p1, a);   // hover glow
        float ty = y + (rowH - H * 0.008f - fh) * 0.5f;
        if (i >= kRuleN) {  // RESET (this category) / BACK (lobby)
            char b[64];
            if (i == kModReset) sprintf_s(b, "RESET %s TO DEFAULT", kCats[cat].name);
            Text(dl, rf, ImVec2(x, ty), Alpha(sel ? col::SelText : i == kModReset ? col::IceDim : col::Ice, a),
                 Fit(rf, i == kModReset ? b : "BACK", w - H * 0.04f, fh * 0.05f).c_str(), fh * 0.05f);
            HitRow(i == kModReset ? HitModCats : HitModifiers, i == kModReset ? 101 : i, p0.x, p0.y, p1.x, p1.y, 0, 0, -1, -1);
            if (hov && in.click) { g_modSel = i; g_modEdit = -1; accept = true; clickUsed = true; }
            continue;
        }
        const RuleDef& r = kRules[i];
        bool editing = g_modEdit == i;
        ImU32 lc = !r.live ? col::Muted : sel ? col::SelText : col::Ice;
        float right = x + w - H * 0.03f, aw = TextWidth(rf, ">");
        std::string v = r.live ? r.opts[value[i]] : std::string(r.opts[value[i]]) + "  (coming later)";
        v = Fit(rf, v, w * 0.45f);
        float vw = TextWidth(rf, v.c_str()), vx = right - aw * 2.f - vw;
        float lw = Text(dl, rf, ImVec2(x, ty), Alpha(lc, a), Fit(rf, r.label, vx - x - H * 0.04f, fh * 0.05f).c_str(), fh * 0.05f);
        if (!r.live) SkinStrike(dl, ImVec2(x, ty), lw, rf, a);  // MenuTheme2: LATER rows
        ImU32 ac = Alpha(col::Orange, a);
        if (sel && editable(i))
            ac = ValueBox(dl, ImVec2(vx - aw * 2.6f, y + H * 0.001f), ImVec2(right + aw * 1.6f, y + rowH - H * 0.007f), a, editing, H);
        ImU32 vc = !r.live ? col::Muted : value[i] != 0 ? col::OrangeText : sel ? col::Ice : col::IceDim;   // changed: orange
        Text(dl, rf, ImVec2(vx, ty), Alpha(vc, a), v.c_str());
        ImVec2 l0(vx - aw * 2.f, ty), r0(right - aw, ty);
        HitRow(HitModifiers, i, p0.x, p0.y, p1.x, p1.y, vx, vx + vw, editable(i) ? l0.x + aw * 0.5f : -1, editable(i) ? r0.x + aw * 0.5f : -1);
        if (sel && editable(i)) {
            Text(dl, rf, l0, ac, "<");
            Text(dl, rf, r0, ac, ">");
            if (in.click && Inside(in, ImVec2(l0.x - aw, l0.y), ImVec2(l0.x + aw * 2.f, l0.y + fh))) { delta = -1; hov = false; clickUsed = true; }
            if (in.click && Inside(in, ImVec2(r0.x - aw, r0.y), ImVec2(r0.x + aw * 2.f, r0.y + fh))) { delta = 1; hov = false; clickUsed = true; }
        }
        if (hov && in.click) {   // a click on the row: start (or end) editing it; nothing changes yet
            clickUsed = true;
            used = true;
            g_modSel = i;
            g_modEdit = editing || !editable(i) ? -1 : i;
            Log("ui: rule %ls %s", r.key, g_modEdit >= 0 ? "editing" : "editing done (click)");
        }
    }
    if (clickUsed && !lobby) used = true;
    if (in.click && !clickUsed && g_modEdit >= 0) { g_modEdit = -1; Log("ui: editing done (click elsewhere)"); }
    if (g_modEdit >= 0) ValueEditMark();
    if (!readOnly && g_modSel < kRuleN && kRules[g_modSel].key && (delta || accept)) {
        const RuleDef& r = kRules[g_modSel];
        if (r.live && r.n > 1) {
            g_rule[g_modSel] = (g_rule[g_modSel] + (delta ? delta : 1) + r.n) % r.n;
            IniWrite(L"Rules", r.key, r.ini[g_rule[g_modSel]] ? r.ini[g_rule[g_modSel]] : r.opts[g_rule[g_modSel]]);
            Log("ui: rule %ls = %s%s", r.key, r.opts[g_rule[g_modSel]], lobby ? "" : " (mid-game)");
            ValueChanged();
        }
    }
    // description under the list
    float hy = y0 + vis * rowH + H * 0.02f;
    if (g_modSel < kRuleN && kRules[g_modSel].key && showSel) {
        const RuleDef& r = kRules[g_modSel];
        hy += Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::IceDim, a), r.help, w) + H * 0.008f;
        if (!r.live) hy += Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::Muted, a), "Coming later: shown so the plan is visible; it has no effect yet.", w) + H * 0.008f;
    } else if (g_modSel == kModReset && showSel) {
        char b[96];
        sprintf_s(b, "Sets the %s modifiers back to their defaults (asks first).", kCats[cat].name);
        hy += Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::IceDim, a), b, w) + H * 0.008f;
    }
    if (readOnly) Wrapped(dl, Font::Small, ImVec2(x, hy), Alpha(col::OrangeText, a), "The host's rules (read-only: only the host changes them).", w);
    if (accept && g_modSel == kModReset && !readOnly) { g_resetAsk = cat; g_resetSel = 1; g_resetT = 0.f; InputReset(); }
    else if ((accept && g_modSel == kModBack) || back) {   // BACK / Esc / B: back to the categories (also in the pause menu)
        g_modCat = -1;
        g_catSel = cat;
        g_modEdit = -1;
        g_modTop = 0;
        *navp &= ~NavBack;
        InputReset();
    }
    return used;
}
void ModifiersPanel(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt, float px) {
    float w = L.panelW;
    // Roar6 2026-12-22: the same dark steel panel as the right side's, so the values read over a bright backdrop
    Panel(dl, ImVec2(px - L.H * 0.03f, L.H * 0.205f), ImVec2(px + w + L.H * 0.02f, L.H * 0.895f), a);
    Text(dl, Font::Body, ImVec2(px, L.H * 0.225f), Alpha(col::IceDim, a), Fit(Font::Body, "MODIFIERS  -  HOST RULES", w, FontSize(Font::Body) * 0.05f).c_str(),
         FontSize(Font::Body) * 0.05f);
    // Stride2 2026-11-05: fixed row height, the list scrolls (selection kept in view)
    float y0 = L.H * 0.27f, rowH = L.H * 0.045f;
    int vis = (int)((L.H * 0.78f - y0) / rowH);   // Roar6: 11 rows: a category's tab strip + 10 rows (WEAPONS: 8 + RESET + BACK)
    RulesList(dl, in, &nav, a, dt, px, y0, w, y0 + vis * rowH + rowH * 0.5f, L.H, true, false, true);
}

// Atlas3 2026-11-06: the right side of Campaign: the stage picture panel, or the mission map (ui_map.h; Tab / pad Back
// switches, [UI] CampaignMap remembers). Wide screens (the list fits its left side band, 32:9): the map takes the middle
// 16:9 and the picture panel stays docked right. Narrower (16:9): the map takes the picture panel's place, from the
// list's right edge to the screen's right edge, with the chapter picture in its card. Clicking an episode's marker
// selects that episode (the same chapter number if it has one, else its first chapter).
void CampaignRight(ImDrawList* dl, const InputFrame& in, float a, StageEntry* st) {
    if (!g_mapView) { DetailPanel(dl, a, st); return; }
    bool wide = L.band > 0.f && L.lx + L.panelW + L.H * 0.02f <= L.band && L.rx - L.H * 0.02f >= L.W - L.band;
    ImVec2 p0, p1;
    if (wide) { p0 = ImVec2(L.band + L.H * 0.03f, L.H * 0.14f); p1 = ImVec2(L.W - L.band - L.H * 0.03f, L.H * 0.86f); }
    else { p0 = ImVec2(L.lx + L.panelW + L.H * 0.05f, L.H * 0.40f); p1 = ImVec2(L.rx + L.rw, L.H * 0.875f); }  // under the roster
    MapFocus f;
    f.game = g_game;
    if (st && st->game == 2) { f.episode = st->episode; f.part = StagePart(*st); f.title = st->label.c_str(); }
    if (!wide && st) f.picture = ChapterPicture(*st);
    if (g_mapCompactTest) {  // Atlas3 2026-11-06 (dev shot): the compact map at a report-panel size
        float h = L.H * 0.26f;
        DrawMissionMap(dl, p0, ImVec2(fminf(p1.x, p0.x + h * 2.2f), p0.y + h), f, a, nullptr, true);
        if (wide) DetailPanel(dl, a, st);
        return;
    }
    MapResult r = DrawMissionMap(dl, p0, p1, f, a, &in, false);
    if (wide) DetailPanel(dl, a, st);
    if (r.clickedEpisode && g_game == 2 && (!st || st->episode != r.clickedEpisode)) {
        int pick = -1, part = st ? StagePart(*st) : 1;
        for (int i = 0; i < (int)g_lp2.size(); i++) {
            if (g_lp2[i].episode != r.clickedEpisode) continue;
            if (pick < 0 || StagePart(g_lp2[i]) == part) pick = i;
            if (StagePart(g_lp2[i]) == part) break;
        }
        if (pick >= 0) {
            if (g_listOpen) g_listSel = pick; else { g_stage[2] = pick; g_campMsg.clear(); }
            Log("ui: map click: episode %d -> %s", r.clickedEpisode, g_lp2[pick].label.c_str());
        }
    }
}

void CampaignScreen(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt) {
    BuildLists();
    {  // Atlas3 2026-11-06: map / picture switch
        if (!g_mapViewRead) { g_mapViewRead = true; g_mapView = IniInt(L"UI", L"CampaignMap", 1) != 0; }
        if ((nav & NavTab) && !g_modOpen) { g_mapView = !g_mapView; IniWrite(L"UI", L"CampaignMap", g_mapView ? "1" : "0"); }
    }
    float px = L.lx - (1.f - g_screenT) * L.H * 0.04f;
    Text(dl, Font::Title, ImVec2(px, L.H * 0.145f), Alpha(col::Ice, a), "CAMPAIGN", FontSize(Font::Title) * 0.08f);
    if (g_listOpen) {
        StageList(dl, in, nav, a, dt, px);
        auto& l = List(g_game);  // the picture follows the highlighted row while you browse
        CampaignRight(dl, in, a, g_listSel >= 0 && g_listSel < (int)l.size() ? &l[g_listSel] : CurStage());  // Atlas3 2026-11-06: map or picture
        return;
    }
    if (g_modOpen) { DetailPanel(dl, a, CurStage()); ModifiersPanel(dl, in, nav, a, dt, px); return; }   // (Roar6: the list's RESET box over both)
    ReadRules();
    if (g_char < 0) {
        std::string c = IniStr(L"UI", L"Character", "Save");
        g_char = c == "Own" ? 2 : c == "Story" ? 1 : 0;
    }
    StageEntry* st = CurStage();
    const int rows = 6, kStart = 5;  // Relay 2026-11-02: + MODIFIERS; Tailor 2026-11-02: + LOADOUT, CHARACTER moved into MODIFIERS
    // Menus 2026-11-28: GAME / STAGE / DIFFICULTY are value rows (click-to-edit, ui_internal.h; STAGE's click opens its
    // list, the list is its editor); MODIFIERS and LOADOUT are plain entries that open their pages (Chris: "modifiers and
    // loadout shouldn't display anything, it just makes it look messy"); START starts.
    auto isValue = [&](int i) { return i <= 2; };
    auto move = [&](int d) { g_campSel = (g_campSel + rows + d) % rows; };
    if (nav & NavUp) move(-1);
    if (nav & NavDown) move(1);
    int delta = (nav & NavLeft) ? -1 : (nav & NavRight) ? 1 : 0;
    if (!isValue(g_campSel)) delta = 0;
    bool accept = (nav & NavAccept) != 0;
    bool back = (nav & NavBack) != 0;
    if (g_campEdit >= 0 && g_campEdit != g_campSel) g_campEdit = -1;
    if (g_campEdit >= 0 && (accept || back)) { Log("ui: editing done (%s)", accept ? "enter" : "back"); g_campEdit = -1; accept = back = false; }
    float y0 = L.H * 0.30f, w = L.panelW;
    float rowY[rows];
    for (int i = 0; i < rows; i++) rowY[i] = y0 + i * L.rowH + (i == kStart ? L.rowH * 0.4f : 0.f);
    {  // the wheel: changes the edited row's value, else moves the highlight
        int ws = WheelSteps(in.wheel);
        if (ws && g_campEdit >= 0) delta = ws > 0 ? 1 : -1;
        else if (ws && Inside(in, ImVec2(px - L.H * 0.014f, y0 - L.H * 0.01f), ImVec2(px + w, rowY[rows - 1] + L.rowH)))
            for (int k = 0; k < abs(ws); k++) move(ws > 0 ? -1 : 1);
    }
    char val[3][160];
    sprintf_s(val[0], "%s", g_game == 1 ? "LOST PLANET" : "LOST PLANET 2");
    sprintf_s(val[1], "%s", st ? (st->shortName.empty() ? st->label : st->shortName).c_str() : "(none)");
    sprintf_s(val[2], "%s", kDiff[g_diff]);
    const char* labels[] = {"GAME", "STAGE", "DIFFICULTY", "MODIFIERS", "LOADOUT", "START"};
    std::string cannot;
    bool can = CanStart(&cannot) && st && !st->locked;  // Start is gated on Warp (title screen or gameplay only)
    if (st && st->locked && cannot.empty()) cannot = "Not unlocked yet: reach this chapter in the campaign first.";
    SelectionBar(dl, px, rowY[g_campSel], w, a, dt);
    bool clickUsed = false;
    for (int i = 0; i < rows; i++) {
        bool hov = false;
        bool sel = i == g_campSel;
        if (!sel && Inside(in, ImVec2(px - L.H * 0.014f, rowY[i] - L.H * 0.008f), ImVec2(px + w, rowY[i] + L.H * 0.05f)))
            SkinRowHover(dl, ImVec2(px - L.H * 0.014f, rowY[i] - L.H * 0.008f), ImVec2(px + w, rowY[i] + L.H * 0.05f), a);  // hover glow
        bool click = ListItem(dl, in, px, rowY[i], w, labels[i], sel, a, &hov, i != kStart || can);
        if (hov && in.mouseMoved && g_campEdit < 0) g_campSel = i;
        float lx1 = px + TextWidth(Font::Item, labels[i], FontSize(Font::Item) * 0.04f);
        if (isValue(i)) {
            // value, right-aligned in the row, with < > arrows on the selected row (clickable); the stage name is fitted
            // to the room between the label and the arrows (shorter forms first, "..." only as the last resort)
            float aw = TextWidth(Font::Body, ">");
            float right = px + w - L.H * 0.03f;
            float maxW = right - aw * 2.f - (lx1 + L.H * 0.035f);
            std::string s = val[i];
            if (i == 1 && TextWidth(Font::Body, s.c_str()) > maxW && s.rfind("Mission ", 0) == 0) s = "M" + s.substr(8);
            if (i == 1 && TextWidth(Font::Body, s.c_str()) > maxW) { size_t p = s.find(" - part "); if (p != std::string::npos) s = s.substr(0, p) + " (" + s.substr(p + 8) + ")"; }
            s = Fit(Font::Body, s, maxW);
            float vw = TextWidth(Font::Body, s.c_str());
            float vx = right - vw - aw * 2.f;
            float vy = rowY[i] + (FontSize(Font::Item) - FontSize(Font::Body)) * 0.6f;
            bool editing = g_campEdit == i;
            ImVec2 l0(vx - aw * 2.f, vy), r0(right - aw, vy);
            ImU32 ac = Alpha(col::Orange, a);
            if (sel) ac = ValueBox(dl, ImVec2(l0.x - aw * 0.6f, rowY[i] - L.H * 0.004f), ImVec2(right + aw * 1.6f, rowY[i] + L.H * 0.046f), a, editing, L.H);
            Text(dl, Font::Body, ImVec2(vx, vy), Alpha(sel ? col::Ice : col::IceDim, a), s.c_str());
            HitRow(HitCampaign, i, px, rowY[i] - L.H * 0.008f, px + w, rowY[i] + L.H * 0.05f, vx, vx + vw, l0.x + aw * 0.5f, r0.x + aw * 0.5f);
            if (sel) {
                Text(dl, Font::Body, l0, ac, "<");
                Text(dl, Font::Body, r0, ac, ">");
                float fh = FontSize(Font::Body);
                if (in.click && Inside(in, ImVec2(l0.x - aw, l0.y), ImVec2(l0.x + aw * 2.f, l0.y + fh))) { delta = -1; click = false; clickUsed = true; }
                if (in.click && Inside(in, ImVec2(r0.x - aw, r0.y), ImVec2(r0.x + aw * 2.f, r0.y + fh))) { delta = 1; click = false; clickUsed = true; }
            }
            if (click) {  // a click on GAME / DIFFICULTY starts (or ends) editing it; on STAGE it opens the list
                clickUsed = true;
                g_campSel = i;
                if (i == 1) { accept = true; g_campEdit = -1; }
                else { g_campEdit = editing ? -1 : i; Log("ui: campaign row %d %s", i, g_campEdit >= 0 ? "editing" : "editing done (click)"); }
                click = false;
            }
        } else {
            HitRow(HitCampaign, i, px, rowY[i] - L.H * 0.008f, px + w, rowY[i] + L.H * 0.05f, 0, 0, -1, -1);
        }
        if (click) { g_campSel = i; accept = true; clickUsed = true; }
    }
    if (in.click && !clickUsed && g_campEdit >= 0) { g_campEdit = -1; Log("ui: editing done (click elsewhere)"); }
    if (g_campEdit >= 0) ValueEditMark();
    if (g_campSel >= rows) g_campSel = kStart;
    if (delta || (accept && g_campSel != kStart)) {
        g_campMsg.clear();
        if (g_campSel == 0) {
            if (!g_lp1.empty()) { g_game = g_game == 1 ? 2 : 1; ValueChanged(); Log("ui: campaign game = %d", g_game); }
        } else if (g_campSel == 1) {
            auto& l = List(g_game);
            if (accept && !delta) { g_listOpen = true; g_listSel = g_stage[g_game]; g_listTop = 0; InputReset(); }
            else if (!l.empty()) { g_stage[g_game] = (g_stage[g_game] + delta + (int)l.size()) % (int)l.size(); ValueChanged(); Log("ui: campaign stage = %s", l[g_stage[g_game]].label.c_str()); }
        } else if (g_campSel == 2) {
            g_diff = (g_diff + (delta ? delta : 1) + 4) % 4;
            ValueChanged();
            Log("ui: campaign difficulty = %s", kDiff[g_diff]);
        } else if (g_campSel == 3 && accept) {
            g_modOpen = true;
            g_modSel = 0;
            g_modEdit = -1;
            g_modCat = -1;   // Roar6 2026-12-22: the categories first (and LPC.ini read again)
            g_rulesRead = false;
            g_catSel = 0;
            g_modTop = 0;
            InputReset();
        } else if (g_campSel == 4 && accept) {  // Tailor 2026-11-02: our loadout screen; Back returns here
            if (IniInt(L"UI", L"NewCustom", 1)) { CustomOpen(); return; }
            Toast("Loadout & customization is coming soon.");
        }
    } else if (accept && g_campSel == kStart) {
        std::string why;
        if (!st) g_campMsg = "No stage selected.";
        else if (!can) g_campMsg = cannot;
        else {  // Relay 2026-11-02: Halo 3 style countdown first; the start itself begins at 0
            g_cdStage = *st;
            g_cdDiff = g_diff;
            g_countdown = IniInt(L"UI", L"Countdown", 5) > 0 ? (float)IniInt(L"UI", L"Countdown", 5) : 0.01f;
            g_campMsg.clear();
            InputReset();
            Log("ui: countdown for %s (%s)", st->label.c_str(), kDiff[g_diff]);
        }
    }
    float fy = rowY[kStart] + L.rowH * 0.85f;
    if (!can && !cannot.empty()) fy += Wrapped(dl, Font::Small, ImVec2(px, fy), Alpha(col::OrangeText, a), cannot.c_str(), w) + L.H * 0.01f;
    else fy += L.rowH * 0.75f;
    const char* foot = g_campSel == 3 ? "Host rules: who you play as (CHARACTERS), loadouts, friendly fire and more."
                     : g_campSel == 4 ? "Your soldier, weapons and emotes."
                     : "Solo for now. Starts straight from here, no LP2 menus.";
    Wrapped(dl, Font::Small, ImVec2(px, fy), Alpha(col::Muted, a), foot, w);
    CampaignRight(dl, in, a, st);  // Atlas3 2026-11-06: map or picture
    if (back) Open(Screen::Main);
}


// ---------------------------------------------------------------- CONSTRUCT (Forge9 2026-12-22)
// Construct is its own mode: pick a map (the dev room, every converted LP1 stage, every LP2 chapter), then CONTINUE
// (the layout edited last), LAYOUTS (each map keeps several, each with its own name: open, rename, copy, delete) or
// NEW LAYOUT (asks for a name, "Layout N" already in it), and land in the editor (dev\construct.cpp ConstructModeStart).
// MISSION OFF = the map empty (no mission, enemies, radio, cut-scenes); ON = every play-test restarts the level's own
// mission from its beginning with your layout in it. Same rows / value boxes / picture panel as CAMPAIGN
// (notes\menu-direction.md); names through the name box (ui_namebox.cpp); delete asks with the shared confirm box.
struct ConMap { ConstructMapChoice c; StageEntry st; };
std::vector<ConMap> g_conMaps[3];   // 0 dev room, 1 LP1, 2 LP2
bool g_conBuilt, g_conDevNames;
int g_conGroup = 1, g_conIdx[3], g_conSel = 5, g_conEdit = -1, g_conMission = -1;
bool g_conListOpen;                 // the map list
int g_conListSel;
float g_conListTop;
bool g_conLay;                      // the layouts list
int g_conLaySel, g_conAct = -1;     // its row; the action panel's row (-1 closed)
float g_conLayTop;
bool g_conDelAsk;                   // "Delete the layout?"
int g_conDelSel;
float g_conDelT;
int g_conNameOp;                    // the name box is for: 1 a new layout, 2 rename, 3 copy
std::string g_conNameStem;
std::string g_conMsg;
std::map<std::string, std::vector<ConstructLayout>> g_conLays;   // per map key, read when shown (files change only here)
const char* kConGroup[3] = {"DEV ROOM", "LOST PLANET", "LOST PLANET 2"};
const char* kConAct[4] = {"OPEN", "RENAME", "COPY", "DELETE"};

std::string Lp1Key(const std::string& table) {   // "..._s104..." -> "s104" (construct.cpp MapKey's rule)
    for (size_t p = table.find("_s"); p != std::string::npos; p = table.find("_s", p + 1))
        if (p + 5 <= table.size() && isdigit((unsigned char)table[p + 2]) && isdigit((unsigned char)table[p + 3]) &&
            isdigit((unsigned char)table[p + 4]) && (p + 5 == table.size() || !isdigit((unsigned char)table[p + 5])))
            return "s" + table.substr(p + 2, 3);
    return "";
}
std::string ConShow(const std::string& label) {   // a player's menu shows no stage code: "... (s223)" unless [Dev]
    if (g_conDevNames) return label;
    size_t p = label.rfind(" (s");
    if (p != std::string::npos && label.size() == p + 7 && label.back() == ')') return label.substr(0, p);
    return label;
}
bool ConListShowing() { return g_conListOpen || g_conLay; }
void ConReset() { g_conBuilt = false; g_conMsg.clear(); g_conMission = -1; g_conLays.clear(); g_conLay = false; g_conAct = -1; g_conListOpen = false; }
void ConBuild() {
    if (g_conBuilt) return;
    BuildLists();
    g_conBuilt = true;
    g_conDevNames = IniInt(L"Dev", L"Enabled", 0) != 0;
    g_conLays.clear();
    for (auto& l : g_conMaps) l.clear();
    if (DevRoomExists()) {
        ConMap m;
        m.c.key = "dev"; m.c.label = "Dev room"; m.c.game = 0;
        m.st.game = 1; m.st.label = "Dev room"; m.st.lp1Table = "redirect_dev.txt";
        m.st.detail = "Our own test level: a big flat floor with walls, ramps and range marks. Nothing else on it.";
        g_conMaps[0].push_back(m);
    }
    for (auto& e : g_lp1) {
        if (!Lp1EntryReady(e)) continue;   // only maps that load
        ConMap m;
        m.c.key = Lp1Key(e.lp1Table);
        if (m.c.key.empty()) continue;
        m.c.label = e.label; m.c.game = 1; m.c.lp1Table = e.lp1Table;
        m.st = e;
        m.st.locked = false;
        g_conMaps[1].push_back(m);
    }
    for (auto& e : g_lp2) {
        ConMap m;
        char k[32];
        sprintf_s(k, "aArea_%d_%02d", e.episode, e.area);
        m.c.key = k; m.c.label = e.label; m.c.game = 2; m.c.episode = e.episode; m.c.chapter = e.area;
        m.st = e;
        m.st.locked = false;   // Construct loads any chapter (progress isn't touched)
        g_conMaps[2].push_back(m);
    }
    if (g_conMaps[g_conGroup].empty()) g_conGroup = g_conMaps[1].empty() ? 2 : 1;
    for (int g = 0; g < 3; g++) if (g_conIdx[g] >= (int)g_conMaps[g].size()) g_conIdx[g] = 0;
    Log("ui: construct maps: %zu dev, %zu LP1, %zu LP2", g_conMaps[0].size(), g_conMaps[1].size(), g_conMaps[2].size());
    {   // Forge10: the maps still without a picture (work\ui-assets\map_pictures.py <copy> takes them from this line)
        PicturesForgetMissing();
        std::string miss;
        int n = 0;
        for (auto& l : g_conMaps) for (auto& m : l) if (!ChapterPicture(m.st)) { n++; miss += " " + PictureKey(m.st); }
        Log("ui: construct maps without a picture: %d%s", n, miss.c_str());
    }
}
ConMap* ConCur() {
    auto& l = g_conMaps[g_conGroup];
    if (l.empty()) return nullptr;
    int& i = g_conIdx[g_conGroup];
    if (i < 0 || i >= (int)l.size()) i = 0;
    return &l[i];
}
const std::vector<ConstructLayout>& Lays(const std::string& key) {
    auto it = g_conLays.find(key);
    if (it == g_conLays.end()) it = g_conLays.emplace(key, ConstructLayoutsOf(key)).first;
    return it->second;
}
int ConNextGroup(int g, int d) {   // the next group with maps in it
    for (int k = 0; k < 3; k++) { g = (g + d + 3) % 3; if (!g_conMaps[g].empty()) return g; }
    return g;
}
std::string ItemsText(const ConstructLayout& l) {
    char b[64];
    int n = l.autoNewer ? l.autoItems : l.items;
    if (n == -2) return "can't be read";
    sprintf_s(b, "%d item%s", n, n == 1 ? "" : "s");
    return b;
}
void ConShade(ImDrawList* dl, float a) {   // our text over the title video: a dark side and a bottom strip (as the pause menu)
    // Forge9 12-23: solid behind the rows and their values, then the fade (readable over the brightest video frame, both themes)
    float solid = L.lx + L.panelW + L.H * 0.04f, sw = solid + L.H * 0.22f;
    ImU32 dk = WithA(col::Shade, (int)(200 * a)), cl = WithA(col::Shade, 0);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(solid, L.H), dk);
    dl->AddRectFilledMultiColor(ImVec2(solid, 0), ImVec2(sw, L.H), dk, cl, cl, dk);
    dl->AddRectFilledMultiColor(ImVec2(0, L.H * 0.84f), ImVec2(L.W, L.H), cl, cl, WithA(col::Shade, (int)(215 * a)), WithA(col::Shade, (int)(215 * a)));
}
// the right panel: picture, map, and the layout in focus (or the map's layouts)
void ConDetail(ImDrawList* dl, float a, ConMap* m, const ConstructLayout* lay, const char* what) {
    float x = L.rx, y = L.H * 0.145f, w = L.rw, bottom = L.H * 0.885f;   // no party panel above it (Construct is offline)
    float ih = fminf(w * 9.f / 16.f, L.H * 0.30f), iw = ih * 16.f / 9.f;
    dl->AddRectFilled(ImVec2(x - L.H * 0.02f, y), ImVec2(x + w, bottom), WithA(col::Shade, (int)(185 * a)));   // the panel's text over bright video
    Panel(dl, ImVec2(x - L.H * 0.02f, y), ImVec2(x + w, bottom), a);
    ImVec2 i0(x - L.H * 0.02f + (w + L.H * 0.02f - iw) * 0.5f, y), i1(i0.x + iw, y + ih);
    ID3D11ShaderResourceView* pic = m ? ChapterPicture(m->st) : nullptr;
    if (pic) {
        float pa = PictureAspect(pic), ba = (i1.x - i0.x) / (i1.y - i0.y);
        if (fabsf(pa - ba) < 0.05f) dl->AddImage((ImTextureID)pic, i0, i1, ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32_WHITE, a));
        else {
            float v = 0.5f * (1.f - pa / ba);
            dl->AddImage((ImTextureID)pic, i0, i1, ImVec2(0.f, v), ImVec2(1.f, 1.f - v), Alpha(IM_COL32(70, 80, 90, 255), a));
            float fw = (i1.y - i0.y) * pa, cx = (i0.x + i1.x) * 0.5f;
            dl->AddImage((ImTextureID)pic, ImVec2(cx - fw * 0.5f, i0.y), ImVec2(cx + fw * 0.5f, i1.y), ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32_WHITE, a));
        }
    } else {
        dl->AddRectFilled(i0, i1, Alpha(col::SteelEdge, a * 0.5f));
        const char* t = "NO PICTURE YET";
        Text(dl, Font::Small, ImVec2((i0.x + i1.x - TextWidth(Font::Small, t)) * 0.5f, (i0.y + i1.y) * 0.5f - FontSize(Font::Small) * 0.5f),
             Alpha(col::Muted, a), t, FontSize(Font::Small) * 0.1f);
    }
    dl->AddRectFilled(ImVec2(i0.x, i1.y - L.H * 0.003f), ImVec2(i1.x, i1.y), Alpha(col::Orange, a));
    float ty = y + ih + L.H * 0.016f, wrap = w - L.H * 0.03f, fs = FontSize(Font::Small);
    Text(dl, Font::Small, ImVec2(x, ty), Alpha(col::IceDim, a), kConGroup[m ? m->c.game : g_conGroup], fs * 0.1f);
    ty += L.H * 0.034f;
    if (!m) { Text(dl, Font::Body, ImVec2(x, ty), Alpha(col::Muted, a), "No maps found."); return; }
    ty += Wrapped(dl, Font::Body, ImVec2(x, ty), Alpha(col::Ice, a), ConShow(m->c.label).c_str(), wrap) + L.H * 0.014f;
    auto row = [&](const char* k, const std::string& v, bool lit) {
        Text(dl, Font::Small, ImVec2(x, ty), Alpha(col::Muted, a), k, fs * 0.06f);
        Text(dl, Font::Small, ImVec2(x + w * 0.30f, ty), Alpha(lit ? col::Ice : col::Muted, a), Fit(Font::Small, v, w * 0.68f).c_str());
        ty += L.H * 0.031f;
    };
    const auto& ls = Lays(m->c.key);
    if (lay) {
        row("LAYOUT", lay->name, true);
        row("ITEMS", ItemsText(*lay) + (lay->autoNewer ? (lay->items >= 0 ? "   (auto-save, newer than the saved one)" : "   (auto-save, never saved)") : ""), true);
        row("CHANGED", lay->when, true);
        row("MISSION", lay->mission ? "on: the level's mission in play-tests" : "off: the empty map", true);
    } else {
        char n[32];
        sprintf_s(n, "%d", (int)ls.size());
        row("LAYOUTS", ls.empty() ? "none yet" : n, !ls.empty());
        if (!ls.empty()) row("LAST EDITED", ls[0].name + "   " + ls[0].when, true);
    }
    ty += L.H * 0.008f;
    if (what && *what) ty += Wrapped(dl, Font::Small, ImVec2(x, ty), Alpha(col::IceDim, a), what, wrap) + L.H * 0.01f;
    if (ty < bottom - L.H * 0.06f)
        Wrapped(dl, Font::Small, ImVec2(x, bottom - L.H * 0.055f), Alpha(col::Muted, a), "Construct never touches your campaign: progress, unlocks, stats and the Continue line stay as they are.", wrap);
}
void ConMapList(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float px) {
    auto& l = g_conMaps[g_conGroup];
    float x = px, y0 = L.H * 0.30f, w = L.panelW;
    std::string head = std::string("SELECT MAP  -  ") + kConGroup[g_conGroup];
    Text(dl, Font::Body, ImVec2(x, L.H * 0.235f), Alpha(col::IceDim, a), head.c_str(), FontSize(Font::Body) * 0.05f);
    if (l.empty()) { g_conListOpen = false; return; }
    float rowH = L.H * 0.048f;
    int visible = (int)((L.H * 0.86f - y0) / rowH), n = (int)l.size();
    if (nav & NavUp) g_conListSel = (g_conListSel + n - 1) % n;
    if (nav & NavDown) g_conListSel = (g_conListSel + 1) % n;
    if (in.wheel != 0.f) g_conListSel = (std::max)(0, (std::min)(n - 1, g_conListSel - (int)in.wheel * 3));
    int top = (int)g_conListTop;
    if (g_conListSel < top) top = g_conListSel;
    if (g_conListSel >= top + visible) top = g_conListSel - visible + 1;
    g_conListTop = (float)top;
    bool choose = (nav & NavAccept) != 0;
    for (int i = top; i < n && i < top + visible; i++) {
        float y = y0 + (i - top) * rowH;
        ImVec2 p0(x - L.H * 0.014f, y - L.H * 0.006f), p1(x + w, y + rowH - L.H * 0.008f);
        bool hov = Inside(in, p0, p1);
        if (hov && in.mouseMoved) g_conListSel = i;
        if (hov && in.click) { g_conListSel = i; choose = true; }
        bool sel = i == g_conListSel;
        if (sel) SkinRowSel(dl, p0, p1, p0.x - L.H * 0.006f, p0.x, WithA(col::Orange, 60), a);
        size_t nl = Lays(l[i].c.key).size();
        char tag[24] = "";
        if (nl) sprintf_s(tag, "%zu LAYOUT%s", nl, nl == 1 ? "" : "S");
        float tagW = *tag ? TextWidth(Font::Small, tag) + L.H * 0.02f : 0.f;
        Text(dl, Font::Body, ImVec2(x, y), Alpha(sel ? col::SelText : col::Ice, a), Fit(Font::Body, ConShow(l[i].c.label), w - tagW - L.H * 0.02f).c_str());
        if (*tag) Text(dl, Font::Small, ImVec2(x + w - tagW, y + L.H * 0.004f), Alpha(col::Orange, a), tag);
    }
    if (n > visible) {
        float bx = x + w + L.H * 0.012f, hh = visible * rowH;
        dl->AddRectFilled(ImVec2(bx, y0), ImVec2(bx + L.H * 0.003f, y0 + hh), Alpha(col::SteelEdge, a));
        float t0 = y0 + hh * top / n, t1 = y0 + hh * (top + visible) / n;
        dl->AddRectFilled(ImVec2(bx - L.H * 0.001f, t0), ImVec2(bx + L.H * 0.004f, t1), Alpha(col::Orange, a));
    }
    if (choose) { g_conIdx[g_conGroup] = g_conListSel; g_conListOpen = false; g_conMsg.clear(); g_conMission = -1; InputReset(); }
    if (nav & NavBack) { g_conListOpen = false; InputReset(); }
}
std::vector<std::string> TakenNames(const std::string& key, const std::string& exceptStem) {
    std::vector<std::string> t;
    for (auto& l : Lays(key)) if (l.stem != exceptStem) t.push_back(l.name);
    return t;
}
void ConStart(ConMap* m, const std::string& stem, const std::string& name, bool cont, int mission, bool pad) {
    std::string cannot, why;
    if (!CanStart(&cannot)) { g_conMsg = cannot; return; }
    if (StartConstruct(m->c, stem, name, cont, mission, pad, &why)) {
        g_runLine = "Construct  -  " + ConShow(m->c.label) + "  -  " + (name.empty() ? std::string("new layout") : name);
        g_conMsg.clear();
        InputReset();
    } else g_conMsg = why;
}
// the layouts list: name, items, when, MISSION; ENTER / A on one: OPEN, RENAME, COPY, DELETE
void ConLayList(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float px, ConMap* m) {
    const auto& ls = Lays(m->c.key);
    float x = px, y0 = L.H * 0.30f, w = L.panelW;
    std::string head = "LAYOUTS  -  " + ConShow(m->c.label);
    Text(dl, Font::Body, ImVec2(x, L.H * 0.235f), Alpha(col::IceDim, a), Fit(Font::Body, head, w).c_str(), FontSize(Font::Body) * 0.05f);
    if (ls.empty()) { g_conLay = false; g_conAct = -1; return; }
    int n = (int)ls.size();
    if (g_conLaySel >= n) g_conLaySel = n - 1;
    float rowH = L.H * 0.062f;
    int visible = (int)((L.H * 0.80f - y0) / rowH);
    bool actOpen = g_conAct >= 0;
    if (!actOpen) {
        if (nav & NavUp) g_conLaySel = (g_conLaySel + n - 1) % n;
        if (nav & NavDown) g_conLaySel = (g_conLaySel + 1) % n;
        if (in.wheel != 0.f) g_conLaySel = (std::max)(0, (std::min)(n - 1, g_conLaySel - (int)in.wheel));
    }
    int top = (int)g_conLayTop;
    if (g_conLaySel < top) top = g_conLaySel;
    if (g_conLaySel >= top + visible) top = g_conLaySel - visible + 1;
    g_conLayTop = (float)top;
    bool choose = !actOpen && (nav & NavAccept);
    float selY = y0;
    for (int i = top; i < n && i < top + visible; i++) {
        float y = y0 + (i - top) * rowH;
        ImVec2 p0(x - L.H * 0.014f, y - L.H * 0.006f), p1(x + w, y + rowH - L.H * 0.008f);
        bool hov = !actOpen && Inside(in, p0, p1);
        if (hov && in.mouseMoved) g_conLaySel = i;
        if (hov && in.click) { g_conLaySel = i; choose = true; }
        bool sel = i == g_conLaySel;
        if (sel) { SkinRowSel(dl, p0, p1, p0.x - L.H * 0.006f, p0.x, WithA(col::Orange, actOpen ? 30 : 60), a, !actOpen); selY = y; }
        const auto& l = ls[i];
        Text(dl, Font::Body, ImVec2(x, y), Alpha(sel ? col::SelText : col::Ice, a), Fit(Font::Body, l.name, w * 0.98f).c_str());
        std::string sub = ItemsText(l) + "     " + l.when + "     MISSION " + (l.mission ? "ON" : "OFF") + (l.autoNewer ? "     auto-save" : "");
        Text(dl, Font::Small, ImVec2(x, y + FontSize(Font::Body) * 1.1f), Alpha(sel ? col::IceDim : col::Muted, a), Fit(Font::Small, sub, w).c_str());
    }
    if (n > visible) {
        float bx = x + w + L.H * 0.012f, hh = visible * rowH;
        dl->AddRectFilled(ImVec2(bx, y0), ImVec2(bx + L.H * 0.003f, y0 + hh), Alpha(col::SteelEdge, a));
        float t0 = y0 + hh * top / n, t1 = y0 + hh * (top + visible) / n;
        dl->AddRectFilled(ImVec2(bx - L.H * 0.001f, t0), ImVec2(bx + L.H * 0.004f, t1), Alpha(col::Orange, a));
    }
    if (choose) { g_conAct = 0; InputReset(); return; }
    if (!actOpen) {
        if (nav & NavBack) { g_conLay = false; InputReset(); }
        return;
    }
    // the action panel beside the layout
    const auto& l = ls[g_conLaySel];
    float ax = x + w + L.H * 0.035f, aw = L.H * 0.24f, ah = L.H * 0.05f, ay = selY - L.H * 0.01f;
    if (ay + 4 * ah + L.H * 0.03f > L.H * 0.86f) ay = L.H * 0.86f - 4 * ah - L.H * 0.03f;
    PanelFocus(dl, ImVec2(ax - L.H * 0.012f, ay - L.H * 0.012f), ImVec2(ax + aw + L.H * 0.012f, ay + 4 * ah + L.H * 0.012f), a, true);
    if (nav & NavUp) g_conAct = (g_conAct + 3) % 4;
    if (nav & NavDown) g_conAct = (g_conAct + 1) % 4;
    bool go = (nav & NavAccept) != 0;
    for (int k = 0; k < 4; k++) {
        ImVec2 b0(ax, ay + k * ah), b1(ax + aw, ay + (k + 1) * ah - L.H * 0.006f);
        bool hov = Inside(in, b0, b1);
        if (hov && in.mouseMoved) g_conAct = k;
        if (hov && in.click) { g_conAct = k; go = true; }
        bool on = g_conAct == k;
        SkinButton(dl, b0, b1, on ? WithA(col::Orange, 70) : WithA(col::RowFillDark, 210), on ? col::Orange : col::SteelEdge, a, on, L.H * 0.005f);
        Text(dl, Font::Body, ImVec2(b0.x + L.H * 0.02f, b0.y + (b1.y - b0.y - FontSize(Font::Body)) * 0.5f), Alpha(on ? col::SelText : col::Ice, a), kConAct[k],
             FontSize(Font::Body) * 0.06f);
    }
    if (nav & NavBack) { g_conAct = -1; InputReset(); return; }
    if (!go) return;
    int act = g_conAct;
    g_conAct = -1;
    g_conMsg.clear();
    InputReset();
    if (act == 0) ConStart(m, l.stem, l.name, true, -1, in.pad);
    else if (act == 1) { g_conNameOp = 2; g_conNameStem = l.stem; NameBoxOpen("RENAME LAYOUT", l.name, {}, TakenNames(m->c.key, l.stem)); }
    else if (act == 2) { g_conNameOp = 3; g_conNameStem = l.stem; NameBoxOpen("COPY LAYOUT  -  THE COPY'S NAME", l.name + " copy", {}, TakenNames(m->c.key, "")); }
    else { g_conDelAsk = true; g_conDelSel = 1; g_conDelT = 0.f; g_conNameStem = l.stem; }
}
void ConstructScreen(ImDrawList* dl, const InputFrame& inReal, unsigned navReal, float a, float dt) {
    ConBuild();
    ConShade(dl, a);
    bool modal = NameBoxIsOpen() || g_conDelAsk;
    InputFrame in = inReal;
    unsigned nav = navReal;
    if (modal) { in.click = in.rclick = in.mouseMoved = false; in.wheel = 0.f; nav = 0; }
    float px = L.lx - (1.f - g_screenT) * L.H * 0.04f;
    Text(dl, Font::Title, ImVec2(px, L.H * 0.145f), Alpha(col::Ice, a), "CONSTRUCT", FontSize(Font::Title) * 0.08f);
    ConMap* m = ConCur();
    if (g_conListOpen) {
        ConMapList(dl, in, nav, a, px);
        auto& l = g_conMaps[g_conGroup];
        ConDetail(dl, a, g_conListSel >= 0 && g_conListSel < (int)l.size() ? &l[g_conListSel] : m, nullptr, nullptr);
    } else if (g_conLay && m) {
        ConLayList(dl, in, nav, a, px, m);
        const auto& ls = Lays(m->c.key);
        ConDetail(dl, a, m, g_conLaySel >= 0 && g_conLaySel < (int)ls.size() ? &ls[g_conLaySel] : nullptr,
                  g_conAct == 0 ? "OPEN: the editor on this layout (its newest file: the saved one or its auto-save)."
                  : g_conAct == 1 ? "RENAME: a new name; the file stays the same."
                  : g_conAct == 2 ? "COPY: a new layout with the same items, under a new name."
                  : g_conAct == 3 ? "DELETE: asks first. The files move to lpc\\construct\\backup."
                  : "ENTER / A: open, rename, copy or delete.");
    } else {
        const auto& ls = m ? Lays(m->c.key) : std::vector<ConstructLayout>();
        bool any = !ls.empty();
        if (g_conMission < 0) g_conMission = any ? ls[0].mission : 0;   // a map just chosen: its last layout's MISSION (else off)
        const int rows = 6, kMission = 2, kCont = 3, kLays = 4, kNew = 5;
        auto isValue = [&](int i) { return i <= kMission; };
        auto enabled = [&](int i) { return (i != kCont && i != kLays) || any; };
        auto move = [&](int d) { do g_conSel = (g_conSel + rows + d) % rows; while (!enabled(g_conSel)); };
        if (!enabled(g_conSel)) g_conSel = kNew;
        if (nav & NavUp) move(-1);
        if (nav & NavDown) move(1);
        int delta = (nav & NavLeft) ? -1 : (nav & NavRight) ? 1 : 0;
        if (!isValue(g_conSel)) delta = 0;
        bool accept = (nav & NavAccept) != 0, back = (nav & NavBack) != 0;
        if (g_conEdit >= 0 && g_conEdit != g_conSel) g_conEdit = -1;
        if (g_conEdit >= 0 && (accept || back)) { g_conEdit = -1; accept = back = false; }
        float y0 = L.H * 0.30f, w = L.panelW;
        float rowY[rows];
        for (int i = 0; i < rows; i++) rowY[i] = y0 + i * L.rowH + (i >= kCont ? L.rowH * 0.4f : 0.f);
        {
            int ws = WheelSteps(in.wheel);
            if (ws && g_conEdit >= 0) delta = ws > 0 ? 1 : -1;
            else if (ws && Inside(in, ImVec2(px - L.H * 0.014f, y0 - L.H * 0.01f), ImVec2(px + w, rowY[rows - 1] + L.rowH)))
                for (int k = 0; k < abs(ws); k++) move(ws > 0 ? -1 : 1);
        }
        char nl[32];
        sprintf_s(nl, "%d", (int)ls.size());
        std::string val[5] = {kConGroup[g_conGroup], m ? ConShow(m->c.label) : "(none)", g_conMission ? "ON" : "OFF", any ? ls[0].name : "", any ? nl : ""};
        const char* labels[rows] = {"MAPS", "MAP", "MISSION", "CONTINUE", "LAYOUTS", "NEW LAYOUT"};
        SelectionBar(dl, px, rowY[g_conSel], w, a, dt);
        bool clickUsed = false;
        for (int i = 0; i < rows; i++) {
            bool hov = false, sel = i == g_conSel;
            if (!sel && enabled(i) && Inside(in, ImVec2(px - L.H * 0.014f, rowY[i] - L.H * 0.008f), ImVec2(px + w, rowY[i] + L.H * 0.05f)))
                SkinRowHover(dl, ImVec2(px - L.H * 0.014f, rowY[i] - L.H * 0.008f), ImVec2(px + w, rowY[i] + L.H * 0.05f), a);
            bool click = ListItem(dl, in, px, rowY[i], w, labels[i], sel, a, &hov, enabled(i) && m);
            if (!enabled(i)) click = false;
            if (hov && in.mouseMoved && g_conEdit < 0 && enabled(i)) g_conSel = i;
            float lx1 = px + TextWidth(Font::Item, labels[i], FontSize(Font::Item) * 0.04f);
            float aw = TextWidth(Font::Body, ">"), right = px + w - L.H * 0.03f;
            float vy = rowY[i] + (FontSize(Font::Item) - FontSize(Font::Body)) * 0.6f;
            if (isValue(i)) {
                float maxW = right - aw * 2.f - (lx1 + L.H * 0.035f);
                std::string s = val[i];
                if (i == 1 && TextWidth(Font::Body, s.c_str()) > maxW && s.rfind("Mission ", 0) == 0) s = "M" + s.substr(8);
                s = Fit(Font::Body, s, maxW);
                float vw = TextWidth(Font::Body, s.c_str()), vx = right - vw - aw * 2.f;
                bool editing = g_conEdit == i;
                ImVec2 l0(vx - aw * 2.f, vy), r0(right - aw, vy);
                ImU32 ac = Alpha(col::Orange, a);
                if (sel) ac = ValueBox(dl, ImVec2(l0.x - aw * 0.6f, rowY[i] - L.H * 0.004f), ImVec2(right + aw * 1.6f, rowY[i] + L.H * 0.046f), a, editing, L.H);
                Text(dl, Font::Body, ImVec2(vx, vy), Alpha(sel ? col::Ice : col::IceDim, a), s.c_str());
                if (sel) {
                    Text(dl, Font::Body, l0, ac, "<");
                    Text(dl, Font::Body, r0, ac, ">");
                    float fh = FontSize(Font::Body);
                    if (in.click && Inside(in, ImVec2(l0.x - aw, l0.y), ImVec2(l0.x + aw * 2.f, l0.y + fh))) { delta = -1; click = false; clickUsed = true; }
                    if (in.click && Inside(in, ImVec2(r0.x - aw, r0.y), ImVec2(r0.x + aw * 2.f, r0.y + fh))) { delta = 1; click = false; clickUsed = true; }
                }
                if (click) {
                    clickUsed = true;
                    g_conSel = i;
                    if (i == 1) { accept = true; g_conEdit = -1; }
                    else g_conEdit = editing ? -1 : i;
                    click = false;
                }
            } else if ((i == kCont || i == kLays) && enabled(i)) {   // the last layout's name / how many
                std::string s = Fit(Font::Body, val[i], right - (lx1 + L.H * 0.035f));
                float vw = TextWidth(Font::Body, s.c_str());
                Text(dl, Font::Body, ImVec2(right + aw * 1.6f - vw, vy), Alpha(sel ? col::Ice : col::IceDim, a), s.c_str());
            }
            if (click) { g_conSel = i; accept = true; clickUsed = true; }
        }
        if (in.click && !clickUsed && g_conEdit >= 0) g_conEdit = -1;
        if (g_conEdit >= 0) ValueEditMark();
        if (delta || (accept && isValue(g_conSel))) {
            g_conMsg.clear();
            if (g_conSel == 0) { g_conGroup = ConNextGroup(g_conGroup, delta ? delta : 1); g_conMission = -1; ValueChanged(); }
            else if (g_conSel == 1) {
                auto& l = g_conMaps[g_conGroup];
                if (accept && !delta) { g_conListOpen = true; g_conListSel = g_conIdx[g_conGroup]; g_conListTop = 0; InputReset(); }
                else if (!l.empty()) { g_conIdx[g_conGroup] = (g_conIdx[g_conGroup] + delta + (int)l.size()) % (int)l.size(); g_conMission = -1; ValueChanged(); }
            } else if (g_conSel == kMission) { g_conMission = g_conMission ? 0 : 1; ValueChanged(); }
        } else if (accept && m) {
            g_conMsg.clear();
            if (g_conSel == kCont && any) ConStart(m, ls[0].stem, ls[0].name, true, g_conMission, in.pad);
            else if (g_conSel == kLays && any) { g_conLay = true; g_conLaySel = 0; g_conLayTop = 0; g_conAct = -1; InputReset(); }
            else if (g_conSel == kNew) {
                std::string sug = ConstructLayoutSuggest(m->c.key);
                std::vector<std::string> more = {sug, "Arena", "Obstacle course", "Test"};
                g_conNameOp = 1;
                NameBoxOpen("NEW LAYOUT ON " + ConShow(m->c.label), sug, more, TakenNames(m->c.key, ""));
            }
        }
        float fy = rowY[rows - 1] + L.rowH * 0.85f;
        const char* foot = g_conSel == 0 ? "Where the maps come from: the dev room, Lost Planet's stages or Lost Planet 2's chapters."
                         : g_conSel == 1 ? "ENTER / A shows every map of this game."
                         : g_conSel == kMission ? (g_conMission ? "ON: every play-test restarts this level's mission from its beginning, with your layout in it."
                                                               : "OFF: the empty map. Changeable later in the editor's map settings (M).")
                         : g_conSel == kCont ? "Opens the layout you edited last on this map."
                         : g_conSel == kLays ? "This map's layouts: open, rename, copy or delete."
                         : "Starts an empty layout under a new name.";
        fy += Wrapped(dl, Font::Small, ImVec2(px, fy), Alpha(col::IceDim, a), foot, w) + L.H * 0.01f;
        if (!g_conMsg.empty()) Wrapped(dl, Font::Small, ImVec2(px, fy), Alpha(col::OrangeText, a), g_conMsg.c_str(), w);
        ConDetail(dl, a, m, g_conSel == kCont && any ? &ls[0] : nullptr,
                  g_conSel == kMission ? (g_conMission ? "MISSION ON: you edit on the empty map; each play-test restarts the level's own mission from its start with your layout in it (enemies, triggers, radio, cut-scenes, boss). Its end brings you back to the editor."
                                                       : "MISSION OFF: the map is empty: no mission, enemies, radio or cut-scenes. Scenery, doors and collision stay.")
                  : nullptr);
        if (back && !modal) Open(Screen::Main);
    }
    if (g_conMsg.size() && (g_conListOpen || g_conLay))
        Wrapped(dl, Font::Small, ImVec2(px, L.H * 0.83f), Alpha(col::OrangeText, a), g_conMsg.c_str(), L.panelW);
    // the name box (NEW LAYOUT, RENAME, COPY) and the delete question
    if (NameBoxIsOpen()) {
        std::string name;
        int r = NameBoxFrame(dl, L.W, L.H, dt, inReal, &name);
        if (r == 1 && m) {
            std::string why, st;
            name = ConstructLayoutCleanName(name);
            if (g_conNameOp == 1) ConStart(m, "", name, false, g_conMission, inReal.pad);
            else if (g_conNameOp == 2) { if (ConstructLayoutRename(m->c.key, g_conNameStem, name.empty() ? std::string("Layout") : name, &why)) g_conMsg = "Renamed."; else g_conMsg = "Not renamed: " + why; }
            else if (g_conNameOp == 3) {
                if (ConstructLayoutCopy(m->c.key, g_conNameStem, name, &st, &why)) g_conMsg = "Copied."; else g_conMsg = "Not copied: " + why;
                g_conLaySel = 0;
            }
            g_conLays.erase(m->c.key);
        }
        if (r) g_conNameOp = 0;
    } else if (g_conDelAsk && m) {
        g_conDelT += dt;
        std::string nm, it;
        for (auto& l : Lays(m->c.key)) if (l.stem == g_conNameStem) { nm = l.name; it = ItemsText(l); }
        std::string q = "Delete the layout \"" + nm + "\" (" + it + ")?\nIts files move to lpc\\construct\\backup.";
        int ans = ConfirmBox(dl, L.W, L.H, fminf(1.f, g_conDelT * 5.f), g_conDelT, q, 1, &g_conDelSel, inReal, navReal);
        if (ans) {
            g_conDelAsk = false;
            InputReset();
            if (ans == 1) {
                std::string why;
                if (ConstructLayoutDelete(m->c.key, g_conNameStem, &why)) g_conMsg = "Deleted \"" + nm + "\"."; else g_conMsg = "Not deleted: " + why;
                g_conLays.erase(m->c.key);
                if (Lays(m->c.key).empty()) g_conLay = false;
            }
        }
    }
}

// ---------------------------------------------------------------- settings screen
bool g_blurHooked;  // the motion-blur hook only exists if the game started with blur off

struct SetRow { const char* label; const char* help; bool live; };
const SetRow kSet[] = {
    {"FIELD OF VIEW", "Field of view on foot, in degrees. Game default is 45. Cutscenes keep their framing.", true},
    {"MOUSE SENSITIVITY", "Camera turn per mouse count on foot, as a multiple of our default (0.05 degrees per count). "
                          "Raw input: no acceleration, no dead zone.", true},
    {"AIM SENSITIVITY", "The same while aiming or zoomed (default 0.035 degrees per count, divided by the zoom).", true},
    {"INVERT MOUSE Y", "Push the mouse forward to look down.", true},
    {"RETICLE", "Locked: the camera turns the moment the mouse moves, reticle stays centered. "
                "Free: LP2's original drifting reticle.", true},
    {"MOTION BLUR", "Camera motion blur, everywhere including cutscenes.", true},
    {"SWAP WHILE MOVING", "Keep your momentum through weapon and thermal-energy swaps.", false},
    {"PARTNER CATCH-UP", "AI partners left far behind are moved up to you.", false},
    {"NEW MENUS", "Off brings LP2's original title and main menu back.", false},
    {"BACK", "", true},
};
constexpr int kSetRows = sizeof(kSet) / sizeof(kSet[0]);

void WriteFloat(const wchar_t* sec, const wchar_t* key, float v) {
    char b[32];
    sprintf_s(b, "%.4g", v);
    IniWrite(sec, key, b);
}

int g_catchUp = -1, g_swap = -1, g_newMenus = -1;

void SettingValue(int i, char* out, size_t n) {
    auto& s = feel::g_set;
    switch (i) {
        case 0: if (g_cfg.fov <= 0.f) sprintf_s(out, n, "Game default"); else sprintf_s(out, n, "%.0f", g_cfg.fov); break;
        case 1: sprintf_s(out, n, "%.2fx", s.sensFoot / 0.05f); break;
        case 2: sprintf_s(out, n, "%.2fx", s.sensAim / 0.035f); break;
        case 3: sprintf_s(out, n, "%s", s.invertY ? "On" : "Off"); break;
        case 4: sprintf_s(out, n, "%s", s.lockedReticle ? "Locked" : "Free"); break;
        case 5: sprintf_s(out, n, "%s", s.blurOff ? "Off" : "On"); break;
        case 6: sprintf_s(out, n, "%s", g_swap ? "On" : "Off"); break;
        case 7: sprintf_s(out, n, "%s", g_catchUp ? "On" : "Off"); break;
        case 8: sprintf_s(out, n, "%s", g_newMenus ? "On" : "Off"); break;
        default: out[0] = 0;
    }
}

void SettingChange(int i, int d) {
    auto& s = feel::g_set;
    switch (i) {
        case 0: {
            float f = g_cfg.fov;
            if (f <= 0.f) f = d > 0 ? 46.f : 0.f;
            else { f += d; if (f < 30.f) f = 0.f; if (f > 110.f) f = 110.f; }
            g_cfg.fov = f;
            WriteFloat(L"Camera", L"FOV", f);
            break;
        }
        case 1: s.sensFoot = fmaxf(0.005f, fminf(0.25f, roundf((s.sensFoot + d * 0.0025f) / 0.0025f) * 0.0025f));
                WriteFloat(L"Mouse", L"Sensitivity", s.sensFoot); break;
        case 2: s.sensAim = fmaxf(0.005f, fminf(0.25f, roundf((s.sensAim + d * 0.0025f) / 0.0025f) * 0.0025f));
                WriteFloat(L"Mouse", L"AimSensitivity", s.sensAim); break;
        case 3: s.invertY = !s.invertY; IniWrite(L"Mouse", L"InvertY", s.invertY ? "1" : "0"); break;
        case 4: s.lockedReticle = !s.lockedReticle; IniWrite(L"Feel", L"Reticle", s.lockedReticle ? "Locked" : "Free"); break;
        case 5: s.blurOff = !s.blurOff; IniWrite(L"Feel", L"MotionBlur", s.blurOff ? "0" : "1"); break;
        case 6: g_swap = !g_swap; IniWrite(L"Feel", L"SwapWhileMoving", g_swap ? "1" : "0"); break;
        case 7: g_catchUp = !g_catchUp; IniWrite(L"Coop", L"PartnerCatchUp", g_catchUp ? "1" : "0"); break;
        case 8: g_newMenus = !g_newMenus; IniWrite(L"UI", L"NewMenus", g_newMenus ? "1" : "0"); break;
    }
}

// Keys 2026-11-02 (Chris: "keybinds should have their own page in the settings"): the settings screen is the pages
// of ui_setpages.cpp (tabs CONTROLS .. DISPLAY, shared with the in-game Start menu); its rows replace the old single list.
void SettingsScreen(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt) {
    float px = L.lx - (1.f - g_screenT) * L.H * 0.04f;
    Text(dl, Font::Title, ImVec2(px, L.H * 0.145f), Alpha(col::Ice, a), "SETTINGS", FontSize(Font::Title) * 0.08f);
    bool busy = SettingsPagesBusy();
    SettingsPagesFrame(dl, in, &nav, a, dt, L.H, px, L.H * 0.235f, L.panelW, L.H * 0.875f, L.rx, L.H * 0.30f, L.rw, true);
    if (!busy && !SettingsPagesBusy() && (nav & NavBack)) Open(Screen::Main);
}

// ---------------------------------------------------------------- main screen
void QuitGame() {
    // WM_CLOSE doesn't end LP2 at the title (2026-11-01 test: still running 8 s later; LP2 likely answers it with a
    // Flash confirm that is hidden under our menu). Nothing is unsaved at the title, so end the process directly,
    // the way quick start's restart does.
    Log("ui: quit from the main menu");
    TerminateProcess(GetCurrentProcess(), 0);
}
void MainScreen(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt) {
    // Forge9 2026-12-22: + CONSTRUCT after VERSUS ([Construct] Enabled=0 hides it)
    const char* all[] = {"CAMPAIGN", "LOADOUT", "VERSUS", "CONSTRUCT", "SETTINGS", "QUIT"};  // Tailor 2026-11-02: + LOADOUT
    const int idAll[] = {0, 1, 2, 5, 3, 4};
    const char* items[6];
    int ids[6], n = 0;
    for (int i = 0; i < 6; i++) if (idAll[i] != 5 || ConstructEnabled()) { items[n] = all[i]; ids[n] = idAll[i]; n++; }
    if (g_mainSel >= n) g_mainSel = n - 1;
    float px = L.lx - (1.f - g_screenT) * L.H * 0.04f;
    float y0 = L.H * 0.30f, w = L.panelW * 0.8f;
    bool accept = false;
    unsigned quitNav = nav;  // Atrium 2026-11-02: the quit question is the shared centred box (ConfirmBox, ui_ingame.cpp)
    if (g_quitAsk) {
        g_quitT += dt;
        nav = 0;
    }
    if (nav & NavUp) g_mainSel = (g_mainSel + n - 1) % n;
    if (nav & NavDown) g_mainSel = (g_mainSel + 1) % n;
    if (nav & NavAccept) accept = true;
    SelectionBar(dl, px, y0 + g_mainSel * L.rowH, w, a * (g_quitAsk ? 0.5f : 1.f), dt);
    for (int i = 0; i < n; i++) {
        bool hov = false;
        bool click = ListItem(dl, in, px, y0 + i * L.rowH, w, items[i], i == g_mainSel, a * (g_quitAsk ? 0.5f : 1.f), &hov);
        if (g_quitAsk) continue;
        if (hov && in.mouseMoved) g_mainSel = i;
        if (click) { g_mainSel = i; accept = true; }
    }
    float cy = y0 + n * L.rowH + L.H * 0.04f;
    std::string cont = ContinueLine();
    if (!cont.empty()) Text(dl, Font::Body, ImVec2(px, cy), Alpha(col::IceDim, a), Fit(Font::Body, cont, L.panelW).c_str());
    if (accept && !g_quitAsk) {
        switch (ids[g_mainSel]) {
            case 5: Open(Screen::Construct); ConReset(); return;   // Forge9
            case 0: Open(Screen::Campaign); return;
            case 1:  // Tailor 2026-11-02: loadout & customization (ui_custom.cpp); lead: behind [UI] NewCustom until approved
                if (IniInt(L"UI", L"NewCustom", 1)) { CustomOpen(); return; }
                Toast("Loadout & Customization is coming soon.");
                break;
            case 2: Toast("Versus is coming later."); break;
            case 3: Open(Screen::Settings); return;
            case 4: g_quitAsk = true; g_quitSel = 1; g_quitT = 0.f; InputReset(); break;
        }
    }
    if (g_quitAsk) {  // Atrium 2026-11-02: the same box as LP2's quit question in game (centred, never over the hints)
        int ans = ConfirmBox(dl, L.W, L.H, fminf(1.f, g_quitT * 5.f), g_quitT, "Do you want to quit the game?", 1, &g_quitSel, in, quitNav);
        if (ans == 1) QuitGame();
        if (ans) { g_quitAsk = false; InputReset(); }
    }
}

// ---------------------------------------------------------------- starting overlay
void StartingScreen(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float t) {
    // Relay 2026-11-02: never a frozen-looking panel: the steps (set-up, loading, ready) with the current one
    // highlighted, LP2's scene and the seconds counting, and the bar always moving
    StartProgress pr = StartProgressNow();
    float x = L.lx, y = L.H * 0.30f, w = L.panelW, h = L.H * 0.40f;
    float wrap = w - L.H * 0.03f;
    Panel(dl, ImVec2(x - L.H * 0.02f, y), ImVec2(x + w, y + h), a);
    Text(dl, Font::Item, ImVec2(x, y + L.H * 0.025f), Alpha(col::Ice, a), "STARTING", FontSize(Font::Item) * 0.08f);
    float ly = y + L.H * 0.085f;
    ly += Wrapped(dl, Font::Body, ImVec2(x, ly), Alpha(col::OrangeText, a), g_runLine.c_str(), wrap) + L.H * 0.02f;
    const char* names[] = {"Session set-up", "Loading the level", "Ready"};
    for (int i = 1; i <= 3; i++) {
        bool done = pr.step > i, cur = pr.step == i;
        float cy = ly + FontSize(Font::Body) * 0.55f, cx = x + L.H * 0.01f, r = L.H * 0.008f;
        if (done) dl->AddCircleFilled(ImVec2(cx, cy), r, Alpha(col::Orange, a));
        else if (cur) {  // spinner
            float ang = t * 6.f;
            dl->PathArcTo(ImVec2(cx, cy), r, ang, ang + 4.2f, 16);
            dl->PathStroke(Alpha(col::Orange, a), 0, L.H * 0.003f);
        } else dl->AddCircle(ImVec2(cx, cy), r, Alpha(col::Muted, a), 16, L.H * 0.0015f);
        std::string label = cur && !pr.text.empty() ? pr.text : names[i - 1];
        if (cur && i < 3) { char b[32]; sprintf_s(b, "   %.0f s", pr.seconds); label += b; }
        Text(dl, Font::Body, ImVec2(x + L.H * 0.03f, ly), Alpha(cur ? col::Ice : done ? col::IceDim : col::Muted, a),
             Fit(Font::Body, label, wrap - L.H * 0.03f).c_str());
        ly += L.H * 0.045f;
    }
    std::string sub = "LP2 scene: " + pr.scene + (pr.fallback ? "   (through LP2's menus: keep the game window in front)" : "");
    Wrapped(dl, Font::Small, ImVec2(x, ly + L.H * 0.005f), Alpha(col::Muted, a), sub.c_str(), wrap);
    // moving bar
    float by = y + h - L.H * 0.035f, bw = w - L.H * 0.03f;
    dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw, by + L.H * 0.004f), Alpha(col::SteelEdge, a));
    float p = fmodf(t * 0.6f, 1.f);
    float s0 = x + bw * fmaxf(0.f, p - 0.25f), s1 = x + bw * p;
    dl->AddRectFilled(ImVec2(s0, by - L.H * 0.001f), ImVec2(s1, by + L.H * 0.005f), Alpha(col::Orange, a));
    // Cancel only by holding Back for 1 s (Chris, 2026-11-02: a stray Esc / click on the hint cancelled a start
    // half-way, which leaves you in LP2's own menus). The hint fills while you hold.
    static float hold;
    hold = (in.held & NavBack) ? hold + ImGui::GetIO().DeltaTime : 0.f;
    Hint kb[] = {{"HOLD ESC", "Cancel", 0}};
    Hint pad[] = {{"HOLD B", "Cancel", 0}};
    KeyHints(dl, in, in.pad ? pad : kb, 1, a);
    if (hold > 0.f) {
        float hx = L.lx, hy = L.H * 0.955f, hw = L.H * 0.16f;
        dl->AddRectFilled(ImVec2(hx, hy), ImVec2(hx + hw * fminf(hold, 1.f), hy + L.H * 0.004f), Alpha(col::Orange, a));
    }
    if (hold >= 1.f) {
        hold = 0.f;
        Log("ui: start cancelled by holding %s", in.pad ? "B" : "Esc/Backspace");
        StartCancel();
    }
}

// ---------------------------------------------------------------- countdown (Relay 2026-11-02)
// Halo 3 style: centered "STARTING IN" and a big orange number, 5..1, one tick per second (the number pops and a ring
// runs down); the party roster stays. A tap of Esc / B / right click cancels (nothing has started yet).
void CountdownScreen(ImDrawList* dl, const InputFrame& in, unsigned nav, float a, float dt) {
    float before = g_countdown;
    g_countdown -= dt;
    int n = (int)ceilf(g_countdown);
    if ((int)ceilf(before) != n && n > 0) Log("ui: countdown %d", n);
    float cx = L.W * 0.5f, cy = L.H * 0.44f;
    float frac = g_countdown - floorf(g_countdown);  // 1 -> 0 within each second
    if (g_countdown <= 0.f) frac = 0.f;
    // dim the middle a little so the number reads over any video frame
    dl->AddRectFilledMultiColor(ImVec2(cx - L.H * 0.5f, cy - L.H * 0.25f), ImVec2(cx, cy + L.H * 0.25f), WithA(col::Shade, 0),
                                WithA(col::Shade, (int)(120 * a)), WithA(col::Shade, (int)(120 * a)), WithA(col::Shade, 0));
    dl->AddRectFilledMultiColor(ImVec2(cx, cy - L.H * 0.25f), ImVec2(cx + L.H * 0.5f, cy + L.H * 0.25f), WithA(col::Shade, (int)(120 * a)),
                                WithA(col::Shade, 0), WithA(col::Shade, 0), WithA(col::Shade, (int)(120 * a)));
    const char* head = "STARTING IN";
    float tr = FontSize(Font::Item) * 0.18f;
    Text(dl, Font::Item, ImVec2(cx - TextWidth(Font::Item, head, tr) * 0.5f, cy - L.H * 0.17f), Alpha(col::Ice, a), head, tr);
    char num[8];
    sprintf_s(num, "%d", n < 1 ? 1 : n);
    float pop = 1.f + 0.35f * powf(frac, 6.f);  // the tick: big at the start of each second, settles fast
    float size = FontSize(Font::Title) * 2.6f * pop;
    ImVec2 ts = GetFont(Font::Title)->CalcTextSizeA(size, FLT_MAX, 0.f, num);
    dl->AddText(GetFont(Font::Title), size, ImVec2(cx - ts.x * 0.5f, cy - ts.y * 0.5f), Alpha(col::Orange, a * (0.75f + 0.25f * frac)), num);
    float r = L.H * 0.11f;
    dl->AddCircle(ImVec2(cx, cy), r, Alpha(col::SteelEdge, a), 64, L.H * 0.003f);
    dl->PathArcTo(ImVec2(cx, cy), r, -1.5708f, -1.5708f + 6.2832f * frac, 64);
    dl->PathStroke(Alpha(col::Orange, a), 0, L.H * 0.005f);
    std::string line = std::string(g_cdStage.game == 1 ? "Lost Planet  -  " : "Lost Planet 2  -  ") + g_cdStage.label + "  -  " + kDiff[g_cdDiff];
    line = Fit(Font::Body, line, L.H * 16.f / 9.f * 0.8f);
    Text(dl, Font::Body, ImVec2(cx - TextWidth(Font::Body, line.c_str()) * 0.5f, cy + L.H * 0.15f), Alpha(col::IceDim, a), line.c_str());
    Hint kb[] = {{"ESC", "Cancel", NavBack}};
    Hint pad[] = {{"B", "Cancel", NavBack}};
    unsigned hn = KeyHints(dl, in, in.pad ? pad : kb, 1, a);
    if ((nav | hn) & NavBack) {
        g_countdown = -1.f;
        Log("ui: countdown cancelled");
        InputReset();
        return;
    }
    if (g_countdown <= 0.f && ProfileLoading()) {  // Relay: the profile is still loading at the title: hold at 1
        g_countdown = 0.f;
        const char* t = "Loading your profile...";
        Text(dl, Font::Small, ImVec2(cx - TextWidth(Font::Small, t) * 0.5f, cy + L.H * 0.2f), Alpha(col::Muted, a), t);
        return;
    }
    if (g_countdown <= 0.f) {
        g_countdown = -1.f;
        std::string why;
        g_runLine = std::string(g_cdStage.game == 1 ? "Lost Planet  -  " : "Lost Planet 2  -  ") + g_cdStage.label + "  -  " + kDiff[g_cdDiff];
        if (!StartCampaign(g_cdStage, g_cdDiff, in.pad, &why)) { g_campMsg = why; Toast(why); }
        InputReset();
    }
}

void Cursor(ImDrawList* dl, const InputFrame& in) {
    if (!in.showCursor) return;
    float s = L.H * 0.022f, x = in.mouseX, y = in.mouseY;
    ImVec2 p[3] = {ImVec2(x, y), ImVec2(x, y + s), ImVec2(x + s * 0.68f, y + s * 0.68f)};
    dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    dl->AddTriangle(p[0], p[1], p[2], WithA(col::Outline, 230), L.H * 0.0015f);
}

float g_time;
unsigned g_hintNav;

}  // namespace

bool MenuWantsFrame() { return g_toastT > 0.f || g_noteT > 0.f; }

// Corner notification, bottom right (inside the right band at 32:9): spinner while Busy, a tick for Done, red for Error.
void NotifyDraw(ImDrawList* dl, float W, float H, float dt) {
    AcquireSRWLockExclusive(&g_noteLock);
    std::string t = g_note;
    UiNotifyKind k = g_noteKind;
    if (g_noteNew) { g_noteNew = false; g_noteAge = 0.f; }
    g_noteT -= dt;
    g_noteAge += dt;
    float left = g_noteT;
    ReleaseSRWLockExclusive(&g_noteLock);
    if (left <= 0.f || t.empty()) return;
    float na = fminf(1.f, left * 2.f) * fminf(1.f, g_noteAge * 6.f);
    float maxW = (L.band > 0.f ? L.band : W * 0.3f) - H * 0.12f;
    t = Fit(Font::Small, t, fmaxf(maxW, H * 0.2f));
    float fs = FontSize(Font::Small), pad = H * 0.012f, icon = fs * 1.2f;
    float tw = TextWidth(Font::Small, t.c_str());
    float x1 = W - H * 0.07f, x0 = x1 - tw - icon - pad * 3.f, y1 = H * 0.90f, y0 = y1 - fs - pad * 2.f;
    Panel(dl, ImVec2(x0, y0), ImVec2(x1, y1), na);
    ImVec2 c(x0 + pad + icon * 0.5f, (y0 + y1) * 0.5f);
    float r = icon * 0.38f;
    if (k == UiNotifyKind::Busy) {
        float ang = g_noteAge * 6.f;
        dl->PathArcTo(c, r, ang, ang + 4.2f, 16);
        dl->PathStroke(Alpha(col::Orange, na), 0, H * 0.0025f);
    } else if (k == UiNotifyKind::Done) {
        dl->PathLineTo(ImVec2(c.x - r, c.y));
        dl->PathLineTo(ImVec2(c.x - r * 0.3f, c.y + r * 0.7f));
        dl->PathLineTo(ImVec2(c.x + r, c.y - r * 0.7f));
        dl->PathStroke(Alpha(col::Orange, na), 0, H * 0.003f);
    } else {
        dl->AddCircleFilled(c, r * 0.6f, Alpha(k == UiNotifyKind::Error ? col::DangerDot : col::IceDim, na));
    }
    Text(dl, Font::Small, ImVec2(x0 + pad * 2.f + icon, y0 + pad), Alpha(k == UiNotifyKind::Error ? col::DangerText : col::Ice, na), t.c_str());
}

void MenuFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    ComputeLayout(W, H);
    g_time += dt;
    g_appear = Approach(g_appear, 1.f, 5.f, dt);
    g_screenT = Approach(g_screenT, 1.f, 12.f, dt);
    float a = g_appear;
    unsigned nav = in.nav | g_hintNav;
    g_hintNav = 0;
    if (in.rclick) nav |= NavBack;

    bool starting = StartStatus(nullptr) == StartState::Running;
    bool title = InTitle();
    // Forge9: a Construct session that left its map ends here (profile off, progress block lifted); CHANGE MAP opens
    // the map screen
    if (title && !starting && ConstructModeAtTitle()) { Open(Screen::Construct); ConReset(); }
    static bool profileAsked;  // Relay 2026-11-02: load the profile (save) quietly while the title menu shows
    if (!profileAsked && InTitleScene() && IniInt(L"UI", L"LoadProfileAtTitle", 1)) { profileAsked = true; StartLoadProfile(); }
    static int debugScreen = -1;  // dev: [UI] DebugScreen=Campaign|CampaignList opens it once at the title (screenshots)
    if (debugScreen < 0) {
        std::string s = IniStr(L"UI", L"DebugScreen", "");
        debugScreen = s == "Campaign" ? 1 : s == "CampaignList" ? 2 : s == "Settings" ? 3 : s == "Countdown" ? 4 : s == "Modifiers" ? 5 : 0;
        if (s == "CampaignMap") debugScreen = 6;      // Atlas3 2026-11-06: Campaign with the mission map
        if (s == "CampaignListMap") debugScreen = 7;  // Atlas3 2026-11-06: the chapter list with the mission map
        if (s == "CampaignMapCompact") { debugScreen = 6; g_mapCompactTest = true; }  // Atlas3 2026-11-06: compact map (dev)
        // Keys 2026-11-02: Settings.<Page> (Settings.Keybinds, Settings.Hud, ...) opens that settings page
        static const char* pages[] = {"Controls", "Keybinds", "Camera", "Gameplay", "Hud", "Audio", "Display"};
        for (int p = 0; p < 7; p++)
            if (!_stricmp(s.c_str(), (std::string("Settings.") + pages[p]).c_str())) { debugScreen = 3; SettingsPagesOpen(p); }
    }
    if (title && debugScreen > 0) {
        Open(debugScreen == 3 ? Screen::Settings : debugScreen == 0 ? Screen::Main : Screen::Campaign);
        if (debugScreen == 2 || debugScreen == 7) { BuildLists(); g_listOpen = true; g_listSel = g_stage[g_game]; g_listTop = 0; }  // Atlas3: + 7
        if (debugScreen >= 6) { g_mapView = true; g_mapViewRead = true; }  // Atlas3 2026-11-06: map view for the shot
        if (debugScreen == 5) g_modOpen = true;  // Relay: the modifiers panel (screenshots)
        if (debugScreen == 4) BuildLists();
        if (debugScreen == 4 && CurStage()) { g_cdStage = *CurStage(); g_cdDiff = g_diff; g_countdown = 5.f; }  // dev: a real start after the countdown (tests)
        debugScreen = 0;
    }
    if (!title && g_countdown >= 0.f) g_countdown = -1.f;  // the scene moved on under us: no start
    if (title && !starting && g_countdown < 0.f && g_screen == Screen::Settings && !CustomActive() && SettingsPagesPeek(in)) {
        HudPeekFrame(dl, W, H, dt, true, in);   // HudScale2: the full-screen HUD preview / the layout screen
        return;
    }
    if (title || starting) {
        BackdropDraw(dl, W, H, starting ? 0.15f : 0.f);
        LeftShade(dl, a);
        SkinUnderlay(dl);  // MenuTheme2: Lost Planet's orbit arc
        Logo(dl, a);
        if (starting) {
            StartingScreen(dl, in, nav, a, g_time);
        } else if (g_countdown >= 0.f) {
            Roster(dl, in, a);
            CountdownScreen(dl, in, nav, a, dt);
        } else {
            float sa = a * g_screenT;
            if (CustomActive()) {  // Tailor 2026-11-02: the loadout screen draws its own panels and key hints
                CustomFrame(dl, W, H, dt, in, nav);
            } else {
            switch (g_screen) {
                case Screen::Main: Roster(dl, in, sa); MainScreen(dl, in, nav, sa, dt); break;
                case Screen::Campaign: Roster(dl, in, sa); CampaignScreen(dl, in, nav, sa, dt); break;
                case Screen::Settings: SettingsScreen(dl, in, nav, sa, dt); break;
                case Screen::Construct: ConstructScreen(dl, in, nav, sa, dt); break;   // Forge9 (offline only: no party panel)
            }
            if (!(g_screen == Screen::Construct && (NameBoxIsOpen() || g_conDelAsk)))   // Forge9: the name box / question has its own
                g_hintNav = StandardHints(dl, in, a, g_screen != Screen::Main);  // a clicked key hint acts next frame
            }
            Text(dl, Font::Small, ImVec2(W - L.H * 0.07f - TextWidth(Font::Small, "Lost Planet Combined " LPC_VERSION),
                                         H * 0.93f), Alpha(col::Muted, a * 0.8f), "Lost Planet Combined " LPC_VERSION);
        }
    }
    // failed / cancelled start, Versus etc.: a toast, shown in any scene
    StartState ss = StartStatus(nullptr);
    static StartState lastSs = StartState::Idle;
    if (ss != lastSs && ss == StartState::Failed) { std::string t; StartStatus(&t); Toast(t); }
    if (ss != lastSs && ss == StartState::Running) Open(Screen::Main);  // come back to the main menu next time
    lastSs = ss;
    if (g_toastT > 0.f) {
        g_toastT -= dt;
        float ta = fminf(1.f, g_toastT * 3.f) * fminf(1.f, (4.f - g_toastT) * 6.f);
        // Relay 2026-11-02: no wider than the left panel; long toasts wrap upwards
        float maxW = L.panelW + H * 0.02f - H * 0.05f;
        float tw = fminf(TextWidth(Font::Body, g_toast.c_str()), maxW);
        float th = GetFont(Font::Body)->CalcTextSizeA(FontSize(Font::Body), FLT_MAX, tw + 1.f, g_toast.c_str()).y;
        float ph = fmaxf(H * 0.06f, th + H * 0.03f);
        float x = L.lx - H * 0.02f, y = H * 0.86f - ph;
        Panel(dl, ImVec2(x, y), ImVec2(x + tw + H * 0.05f, y + ph), ta);
        Wrapped(dl, Font::Body, ImVec2(x + H * 0.025f, y + (ph - th) * 0.5f), Alpha(col::Ice, ta), g_toast.c_str(), tw + 1.f);
    }
    NotifyDraw(dl, W, H, dt);
    if (title || starting) Cursor(dl, in);
}

// Menus 2026-11-28: the pause menu's MODIFIERS page (CHANGE RULES MID-GAME = On; ui_ingame.cpp)
bool PauseRulesShown(bool* readOnly) {
    bool guest = false;
    std::string v = HostRule("MidGameRules", &guest);
    if (readOnly) *readOnly = guest;
    return !_stricmp(v.c_str(), "On") || v == "1";
}
bool PauseRulesFrame(ImDrawList* dl, const InputFrame& in, unsigned* nav, float a, float dt, float x, float y, float w,
                     float bottom, float H, bool active) {
    bool ro = false;
    PauseRulesShown(&ro);
    // Mods1 2026-12-24: the page goes back to its category list when the pause menu opens or the page is picked
    // (ui_ingame.cpp), never by time: a hitch over 0.3 s closed the open category and the next Left / Right was lost
    return RulesList(dl, in, nav, a, dt, x, y, w, bottom, H, false, ro, active);
}
void PauseRulesOpen() { g_modEdit = -1; g_modTop = 0; g_modCat = -1; g_catSel = 0; g_resetAsk = -1; g_rulesRead = false; if (g_modSel >= kRuleN) g_modSel = 0; }   // (Roar6: LPC.ini read again: it may have changed behind the menu)

// Menus 2026-11-28: door menu.* (tests by injected input in a hidden copy, never real input). Input: mx / my (cursor),
// click / rclick, wheel N (notches, + up), nav / padNav (Nav bits: 1 up 2 down 4 left 8 right 16 accept 32 back),
// hitList / hitRow + hitY / hitX / hitVX / hitLX / hitRX / hitShown (where that row was drawn), changes (value changes
// so far), editing (a row is being edited). State: screen (0 main 1 campaign 2 settings 3 modifiers 4 stage list 5
// loadout; write 1 / 2 / 3 at the title opens it), sel, edit, top, value (the selected row's value index).
bool InputDoorGet(const char* w, double* v);  // ui_input.cpp
bool InputDoorSet(const char* w, double v);
int MenuScreenNow() {
    if (CustomActive()) return 5;
    if (g_screen == Screen::Settings) return 2;
    if (g_screen == Screen::Campaign) return g_modOpen ? 3 : g_listOpen ? 4 : 1;
    if (g_screen == Screen::Construct) return g_conListOpen ? 7 : g_conLay ? 8 : 6;   // Forge9
    return 0;
}
bool MenuDoorGet(const char* w, double* v) {
    if (InputDoorGet(w, v)) return true;
    int s = MenuScreenNow();
    if (!strcmp(w, "screen")) { *v = s; return true; }
    // Roar6 2026-12-22: the modifier categories, on any screen (the lobby's list and the pause menu's page are one list):
    // modCat (-1 the category list; write N opens category N), modCatSel, modSel (kRules index; 34 BACK, 35 RESET),
    // modValue (the selected rule's option), modChanged (rules off their default), ruleCount, catCount, catErrors
    // (0 = every rule in exactly one category), modCatChanged0..8, modReread (write 1: read LPC.ini [Rules] again)
    if (!strcmp(w, "modCat")) { *v = g_modCat; return true; }
    if (!strcmp(w, "modCatSel")) { *v = g_catSel; return true; }
    if (!strcmp(w, "modSel")) { *v = g_modSel; return true; }
    if (!strcmp(w, "modValue")) { ReadRules(); *v = g_modSel < kRuleN ? g_rule[g_modSel] : -1; return true; }
    if (!strcmp(w, "modChanged")) { ReadRules(); *v = RulesChanged(); return true; }
    if (!strcmp(w, "modResetAsk")) { *v = g_resetAsk; return true; }
    if (!strcmp(w, "ruleCount")) { *v = kRuleN; return true; }
    if (!strcmp(w, "catCount")) { *v = kCatN; return true; }
    if (!strcmp(w, "catErrors")) { BuildCats(); *v = g_catErrors; return true; }
    if (!strncmp(w, "modCatChanged", 13)) {
        int c = atoi(w + 13);
        ReadRules(); BuildCats();
        if (c < 0 || c >= kCatN) return false;
        int n = 0;
        for (int k = 0; k < g_catLen[c]; k++) n += g_rule[g_catRule[c][k]] != 0;
        *v = n;
        return true;
    }
    if (!strcmp(w, "sel")) { *v = s == 3 ? (g_modCat < 0 ? g_catSel : g_modSel) : s == 1 ? g_campSel : s == 2 ? SettingsPagesSel() : s == 4 ? g_listSel : s == 6 ? g_conSel : s == 7 ? g_conListSel : s == 8 ? g_conLaySel : g_mainSel; return true; }
    if (!strcmp(w, "con_act")) { *v = g_conAct; return true; }   // Forge9: the layouts list's action panel row (-1 closed)
    if (!strcmp(w, "con_layouts")) { ConMap* m = ConCur(); *v = m ? (double)Lays(m->c.key).size() : 0; return true; }
    if (!strcmp(w, "con_ask")) { *v = NameBoxIsOpen() ? 1 : g_conDelAsk ? 2 : 0; return true; }   // 1 name box, 2 delete question
    if (!strcmp(w, "con_group")) { *v = g_conGroup; return true; }   // Forge9: CONSTRUCT's map screen
    if (!strcmp(w, "con_map")) { *v = g_conIdx[g_conGroup]; return true; }
    if (!strcmp(w, "con_mission")) { *v = g_conMission; return true; }
    if (!strcmp(w, "con_maps")) { *v = (double)g_conMaps[g_conGroup].size(); return true; }
    if (!strcmp(w, "edit")) { *v = s == 3 ? g_modEdit : s == 1 ? g_campEdit : s == 2 ? SettingsPagesEditRow() : -1; return true; }
    if (!strcmp(w, "top")) { *v = s == 3 ? g_modTop : s == 4 ? g_listTop : -1; return true; }
    if (!strcmp(w, "value")) {
        if (s == 3) { *v = g_modSel < kRuleN ? g_rule[g_modSel] : -1; return true; }
        if (s == 1) { *v = g_campSel == 0 ? g_game : g_campSel == 1 ? g_stage[g_game] : g_campSel == 2 ? g_diff : -1; return true; }
        *v = -1;
        return true;
    }
    return false;
}
bool MenuDoorSet(const char* w, double v) {
    if (InputDoorSet(w, v)) return true;
    if (!strcmp(w, "modCat")) { ReadRules(); BuildCats(); int c = (int)v; if (c < -1 || c >= kCatN) return false; OpenCat(c); if (c < 0) g_modTop = 0; return true; }
    if (!strcmp(w, "modReread")) { g_rulesRead = false; ReadRules(); return true; }
    if (!strcmp(w, "screen")) {
        if (!InTitle()) return false;
        int s = (int)v;
        if (s == 0) { Open(Screen::Main); g_modOpen = false; return true; }
        if (s == 1) { Open(Screen::Campaign); g_modOpen = false; return true; }
        if (s == 2) { Open(Screen::Settings); return true; }
        if (s == 3) { Open(Screen::Campaign); ReadRules(); g_modOpen = true; g_modSel = 0; g_modEdit = -1; g_modTop = 0; g_modCat = -1; g_catSel = 0; g_resetAsk = -1; return true; }
        if (s == 6) { Open(Screen::Construct); ConReset(); return true; }   // Forge9
        return false;
    }
    return false;
}

void MenuSetBlurHooked(bool on) { g_blurHooked = on; }
bool MenuBlurHooked() { return g_blurHooked; }  // Keys 2026-11-02: settings pages (MOTION BLUR note)

}  // namespace ui

void UiNotify(const char* text, UiNotifyKind kind) {  // ui.h, any thread
    using namespace ui;
    AcquireSRWLockExclusive(&g_noteLock);
    g_note = text ? text : "";
    g_noteKind = kind;
    g_noteT = kind == UiNotifyKind::Busy ? 30.f : 3.5f;
    g_noteNew = true;
    ReleaseSRWLockExclusive(&g_noteLock);
    Log("ui: notify %s", text ? text : "");
}

namespace ui {

// Reel 2026-11-05: the game the menu is on, for the title video (ui_titlevideo.cpp; read on the game thread).
// The Campaign switch once the lists exist, else what BuildLists will pick: [UI] LastGame, or the loaded LP1 table.
int MenuGameNow() {
    if (g_listsBuilt) return g_game;
    int last = IniInt(L"UI", L"LastGame", 0);
    return last == 1 || (last == 0 && !LoadedLp1Table().empty()) ? 1 : 2;
}

// Atrium 2026-11-02: the same settings rows for the in-game pause menu (ui_ingame.cpp); BACK is not a row there.
int SettingsRows() { return kSetRows - 1; }
const char* SettingsLabel(int i) { return i >= 0 && i < kSetRows - 1 ? kSet[i].label : ""; }
const char* SettingsHelp(int i) { return i >= 0 && i < kSetRows - 1 ? kSet[i].help : ""; }
bool SettingsLive(int i) { return i >= 0 && i < kSetRows - 1 && kSet[i].live; }
bool SettingsIsToggle(int i) { return i >= 3; }
void SettingsValue(int i, char* out, size_t n) {
    if (g_catchUp < 0) { g_catchUp = IniInt(L"Coop", L"PartnerCatchUp", 1) != 0; g_swap = feel::g_set.swapWhileMoving; g_newMenus = 1; }
    SettingValue(i, out, n);
}
void SettingsStep(int i, int d) {
    if (g_catchUp < 0) { g_catchUp = IniInt(L"Coop", L"PartnerCatchUp", 1) != 0; g_swap = feel::g_set.swapWhileMoving; g_newMenus = 1; }
    if (i >= 0 && i < kSetRows - 1) SettingChange(i, d);
}

}  // namespace ui
