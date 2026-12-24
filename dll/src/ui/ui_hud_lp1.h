// LP1's classic HUD, the drawing half (HudArt 2026-12-24). Look and numbers: notes\hud-lp1-classic.md.
// The seam: ui_hud.cpp reads the game, fills Lp1HudValues, decides WHERE each group goes (Lp1HudPlace) and WHETHER this
// style is on. ui_hud_lp1.cpp only draws: it never reads the game and never reads a setting.
// All places inside are LP1's own 1280 x 720 units; a group's Lp1HudPlace turns them into pixels.
#pragma once
#include "ui_internal.h"

namespace ui {

// One group = one anchor and one size. pixel = (ox, oy) + unit * k.
enum Lp1Group {
    LgVitals,       // top left: life, T-ENG, respawns left, partner rows
    LgRadar,        // top right: radar, hit wedge, post arrow, loading mark
    LgPosts,        // top centre: data posts
    LgLeft,         // bottom left: grenade / left arm, second left item, left offer
    LgRight,        // bottom right: gun in hand, stowed gun, right offer, boost bar
    LgCentre,       // bottom centre: boss bar, prompts
    LgMiddle,       // the aim point: reticle, reload arc, DANGER, scope
    LgCount
};
struct Lp1HudPlace {
    float ox = 0, oy = 0, k = 1;
    int group = 0;              // whose size it follows (HudGroup)
    float dx = 0, dy = 0;       // the player's own position: pixels away from there, cut at the screen's edges
};
struct Lp1HudBox { ImVec2 lo, hi; bool has = false; };                 // what a place drew this frame, pixels

struct Lp1Gun {                 // one weapon place
    const void* id = nullptr;   // the unit (only compared, never read): a new one starts LP1's slide
    bool has = false;
    int icon = 0;               // LP2's HUD icon number (cockpit +0x9A.. right, +0xAF.. left)
    int cls = 0;                // LP2's weapon class byte (0x30, 0x41 ...): used when the icon number is unknown
    int count = 0;              // rounds carried
    bool inf = false;           // unlimited: LP1's infinity sign
    bool noCount = false;       // no number at all (T-ENG Supplier)
    bool full = false;          // carries the maximum: yellow digits
    char name[32] = "";         // text for a gun whose name is not one of LP1's name pictures ("" = the converter's name)
};
struct Lp1Arm {                 // the reload arc of the gun in hand / of one suit arm
    bool shown = false;
    float mag = 1.f;            // 0..1 rounds in the magazine (or heat / charge)
    bool reloading = false;     // the ticks fill in yellow
    bool hot = false;           // LP2 only: overheated = red ticks
    bool energy = false;        // T-ENG weapon: cyan ring instead of the ticks
    bool empty = false;         // nothing left: the crossed-out cartridge blinks
};
enum Lp1Aim { LaNone = 1, LaEnemy = 2, LaUse = 3, LaFriend = 4, LaTeng = 5 };   // LP2's aim state (+0xF4)
struct Lp1Mark {                // a mark on the radar
    enum Kind { Enemy, BigEnemy, Friend, FriendVs, FriendHelp, Post } kind = Enemy;
    float right = 0, ahead = 0; // metres to your right / ahead of the camera
    float up = 0;               // height above you in metres (LP1 fades marks by it)
};
struct Lp1Partner { char name[32]; float life; bool vs, help; };
struct Lp1Post { int no; int state; };                         // 0 neutral, 1 ours, 2 the other side's
struct Lp1Prompt { char key[16]; char label[64]; bool pad, hold; };
struct Lp1Boss { char name[48]; float life; bool wide; };      // life 0..1; wide = LP2's last boss: the bar across 200..1080

struct Lp1HudValues {
    // which parts LP2 would draw now (its own hide rules)
    bool showVitals = false, showWeapons = false, showReticle = false, showRadar = false, showPrompts = false, scope = false;
    bool sample = false;        // the settings preview: own memory, nothing slides or blinks
    bool calm = false;          // Reduce flashing: nothing pulses or blinks
    bool colorBlind = false;    // our normal HUD's colours for enemies, partners, life and warnings, and marks at the sight
    bool contrast = false;      // dark outlines, darker plates
    bool ownSight = true;       // LP1's reticle; false = the caller drew the one the player picked (the reload arc stays)

    float plate = 1.f;          // strength of the panels' dark plates: 1 = LP1's (black, 50 %), 1.5 = 75 %

    const void* unit = nullptr; // what you control (only compared)
    bool vs = false;
    float life = 1.f;           // 0..1
    float energy = 0.f;
    int energyState = 0;        // 0 normal, 1 low, 2 flowing in

    Lp1Gun right, stowed, offerRight, left, left2, offerLeft;   // in a suit right / left are the arms
    Lp1Arm arm[2];              // [1] = gun in hand / right arm, [0] = left arm (suit only)
    float boost = -1.f;         // suit boost bar 0..1, -1 = this suit has none

    int aim = LaNone;
    float aimX = 640, aimY = 360;   // in LgMiddle's units (640, 360 = the centre)

    float north = 0.f;          // where north is, radians clockwise from the top of the screen
    const Lp1Mark* marks = nullptr; int markCount = 0;
    struct Hit { float angle, age; };   // angle clockwise from ahead, age in seconds
    const Hit* hits = nullptr; int hitCount = 0;
    float arrowAngle = 0.f, arrowAlpha = 0.f;   // LP1's arrow to the next post

    bool teamShown = false;     // respawns left
    float team = 0.f;           // 0..1
    int teamValue = 0;
    const Lp1Partner* partners = nullptr; int partnerCount = 0;
    const Lp1Post* posts = nullptr; int postCount = 0;
    const Lp1Prompt* prompts = nullptr; int promptCount = 0;
    bool mash = false;          // LP1's mash button over the prompt, with the progress as the ten ticks under it
    float hold = 0.f;           // that progress, 0..1
    float promptLift = 0.f;     // units up: a radio line is where the prompts are (LP1: 96)
    bool enterNoTeng = false;   // the first prompt is "Enter" and T-ENG is 0: LP1's red band
    const Lp1Boss* bosses = nullptr; int bossCount = 0;
};

// False (and one log line, once) when lpc\ui\hud1 is missing or broken: the caller then draws our normal HUD.
bool Lp1HudReady();
// Default places. groupScale[HgCount] = HudGroupScale of each group (1 = LP1's size: 720 units = the screen height),
// margin = HudScale: the corner a group hangs from stays, so a bigger group grows inward. edge false = the middle 16:9.
void Lp1HudDefaultPlaces(float W, float H, const float* groupScale, float margin, bool edge, Lp1HudPlace out[LgCount]);
// box (may be null) gets what each place drew, for the caller's collision limit.
void Lp1HudDraw(ImDrawList* dl, float W, float H, float dt, const Lp1HudValues& v, const Lp1HudPlace place[LgCount],
                Lp1HudBox box[LgCount]);
// The style went off or the area changed: forget slides, trails and DANGER.
// For the settings page: the size a HudGroup really got last frame, HUD SCALE x its own size (1 = 100 %; 0 = not drawn yet).
// Smaller than HudGroupScale(g) = the groups on that side would meet, so a bigger setting changes nothing any more.
float Lp1HudSizeReached(int g);
extern int g_lp1Solid[2];   // vertex range of the scope in this frame's draw list, {0, 0} = none: HUD OPACITY leaves it alone
void Lp1HudReset();

}  // namespace ui
