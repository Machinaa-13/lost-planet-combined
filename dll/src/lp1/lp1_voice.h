// LP1 radio voices and scripted audio cues for LP1 missions in LP2 (Chime, 2026-11-02). Code: lp1_voice.cpp.
// Notes: notes\lp1-missions.md "Voices and audio cues (Chime, 2026-11-02)", notes\engine\sound.md.
// Data: work\lp1-port\lp1_voice.py -> nativePC\lpc\voice\ (LP1's radio banks RV_xxxx as LP2 SE banks, cues.stq,
// voice_table.txt, page_seconds.txt, stage_music.txt). Switch: LPC.ini [LP1Test] Voices=1 (default; 0 = text only).
// Every call: game thread only (stage hooks, door jobs, the sPlanetArea update). All are no-ops when off.
#pragma once
#include <string>

namespace door { struct Json; }

void Lp1VoiceInstall();                      // Lp1MissionInstall (mission.cpp)
void Lp1VoiceFrame();                        // dev\warp.cpp hkAreaMove, every game update (schedules, cues)
void Lp1VoiceOnShow(int kind, int no);       // mission.cpp Show(): a radio message was queued for the subtitle line
void Lp1VoiceReportOpened();                 // Cine2 2026-11-06: ui_report.cpp, the Action Report opened on an LP1
                                             // clear: LP1's results theme starts now (never over the clear cut-scene)

// ---- for teammates (Script's event interpreter, doors, bosses ...)
bool Lp1VoicePlay(int kind, int no);         // speak a radio message now (kind 2 / 33 = LP1 msg_eng_02 number), LP1's
                                             // radio clicks included; false = LP1 has no voice for it in this mission
void Lp1VoiceStop();                         // stop the line that is playing
float Lp1VoiceSeconds(int kind, int no);     // the line's length in s (0 = none or LP1's silent placeholder)
bool Lp1MusicBgm(int bgmNo);                 // LP1 FUN_00690FC0: start LP1 track BGM000nn (file-name digits, e.g. 7 =
                                             // BGM00007) of this stage's music (lpc\<stage>\sound\bgm); false = not here
void Lp1MusicRearmZones();                   // Cine2 2026-11-08: the zone you stand in starts its track again (after a
                                             // cut-scene faded the stage music out); game thread
int Lp1MusicStopOwn(void* strq);             // Cine2 2026-11-08: stop only the stream voices this STRQ started (a
                                             // cut-scene's soundtrack on skip; other LP1 tracks keep playing); game thread
bool Lp1MusicLayer(int bgmNo, void* owner = nullptr);               // Sound 2026-11-24: LP1 playBgm(2, n) + level 127 on slot 2 (the layer the
                                             // uAk00 family uses): start the track if it isn't playing (no cross-fade);
                                             // a playing one is left as it is (LP1 returns early)
bool Lp1MusicFade(float seconds);            // fade every LP1 track out (event op 0x1C; <= 0.5 s fast, else 2 s)
bool Lp1AudioCue(const char* name);          // "quake" (event op 0x1B), "results" (LP1 results theme), "fade", "stop",
                                             // "bgm <n>", "voice <kind> <no>", "click <0..4>"
door::Json Lp1VoiceJson();                   // door "mission audio": state, loaded banks, schedule, playing voices
