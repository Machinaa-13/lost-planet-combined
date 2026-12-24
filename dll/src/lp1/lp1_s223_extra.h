// LP1 s223 (Mission 0) remaining scripting gaps (Script3, 2026-11-03). Notes: notes\lp1-missions.md
// "Mission 0 remaining gaps (Script3, 2026-11-03)". Code: lp1_s223_extra.cpp.
//
// What this file adds (each piece is LP1's behaviour, read from LP1's exe, done with LP2's own systems):
//   * real-time event ops that were only logged: pad vibration (op 0x16 -> LP2 sVibMgr pad request 0x00875070),
//     camera shake (op 0x17 -> sVibMgr camera request 0x008756B0), op 0x1E = LP1's camera reset behind the player
//     (0x006BBD20; it is NOT "get out of the VS") -> LP2 uCtrlCamera "camera behind" 0x008F6390.
//   * the s223 squad brains' conditions LP1 asks of cThinkNpc / cThink (0x006E0C90 / 0x006CAC10) that read false
//     before: enemy within a register's range (6) and "fight until clear" (0x60000000), facing angles (8, 9, 0x6000001F),
//     area boxes (10, 11, 12, 13), target distance (0x6000001C / 1E), move-target pitch (0x60000020).
//   * LP1's HUD action prompts that the tutorial drives through global flag word 0 (LP1 HUD 0x0094F750, element
//     "053_b-button-action", patterns of etc\cockpit\interf_01): 0/5 "Fire Anchor", 0/6 "Close Gate",
//     0/7 "Activate Wire", 0/8 "Release", drawn with our UI and the player's own LP2 keys.
//   * the player's "on the wire" state for cScr223 (LP1 unit +0xD90 bit 29 = LP2 uHuman mUCharFlag2 +0xD7C bit 29).
// Switches ([LP1Test]): EventRumble=1, EventShake=1, EventCamReset=1, NpcConditions=1, NpcLedge=1, Lp1Prompts=1.
#pragma once

void Lp1S223ExtraInstall();                    // from Lp1MissionInstall (mission.cpp, one marked call)

// real-time event ops (lp1_events.cpp calls these; game thread). true = the LP2 call was made.
bool Lp1ExtraVibration(unsigned level, unsigned startValue, unsigned endValue, unsigned frames, unsigned prio);
bool Lp1ExtraShake(const float amp[3], unsigned frames, float decay, unsigned prio);
bool Lp1ShakeTimeOn();             // [LP1Test] Lp1ShakeTime: LP1's shake / rumble lengths in LP1's 1/60 s (door fps.lp1Shakes)
void Lp1ShakeTimeSet(bool on);
bool Lp1ExtraCameraBehind();

// NPC think conditions (lp1_events.cpp NpcCond default branch). false = not handled here (caller answers false).
struct Lp1NpcCondCtx {
    int record;            // ObjSet record id (state key)
    const void* unit;      // squad unit or nullptr (virtual)
    float pos[3];
    float yaw;             // degrees, forward = (sin, 0, cos); valid when hasYaw
    bool hasYaw;
    float move[3];         // LP1 unit +0xC80 (move target)
    float look[3];         // LP1 unit +0xD20 (look target)
    const float* regs;     // 16 think registers
    // Foes3 2026-12-04: LP1 think +0x38 (cmd 0x60000025's pick, until it dies) for squad members; thinkKnown = use it
    // for conditions 0x6000001C / 1E / 1F (else: the nearest enemy within 60 m, Script3's reading)
    bool thinkKnown, hasThink;
    float think[3];
};
bool Lp1NpcCondExtra(const Lp1NpcCondCtx& c, unsigned cond, unsigned arg, bool* result);

// the player's character hangs on the anchor wire (LP2 +0xD7C bit 29, mStatus 0x800000): LP1 unit +0xD90 bit 29
bool Lp1PlayerOnWire();

// overlay (mission.cpp Lp1MissionOverlayWanted / Lp1MissionDraw, Present thread)
bool Lp1ExtraOverlayWanted();
void Lp1ExtraDraw();
