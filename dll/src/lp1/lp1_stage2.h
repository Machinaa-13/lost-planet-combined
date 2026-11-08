// Mission 2 pieces (Stage2, 2026-11-07): LP1 real-time event op 0x18 ("effect n"). Code: lp1_stage2.cpp.
// Notes: notes\lp1-missions.md "Mission 2 objects, radio, events (Stage2, 2026-11-07)".
// Data: work\lp1-port\lp1_event_fx.py -> lpc\lp1_event_fx.json (LP1's table 0x00CBA100) and the WP_COMMON_00 SE bank
// (work\lp1-port\lp1_voice.py SE_BANKS -> lpc\voice\WP_COMMON_00.spc/.srq). Switch: LPC.ini [LP1Test] EventEffects=1
// (default; 0 = only logged, as before).
#pragma once

// LP1 uRealEventCtrl::opEffect 0x006A8F30, called by lp1_events.cpp for op 0x18 (game thread). Plays LP1's SE
// (WP_COMMON_00 request 0, or 26 for type-3 entries) and logs where LP1 puts its shot-hit effect. False = no data / off.
bool Lp1EventEffect(unsigned n, const char* who);
