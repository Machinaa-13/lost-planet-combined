// Title video per game (Reel, 2026-11-05). Chris: "LP1 has cool videos for menus in the background; can we take those
// and integrate them into our main menu?" ... "I just want them to all play like how the main menu does it already".
//
// What it does: behind our main menu (aTitle), the video follows the game the menu is on (the Campaign screen's
// < LOST PLANET > switch, or before that the Continue game, [UI] LastGame): LP1 plays LP1's own menu videos back to
// back in a loop, titlemenu1 -> 2 -> 3 -> 1 ..., LP2 plays its own title_bg_ep01 (now looped too). Switching the game
// in the menu swaps the video live. The backdrop (ui_backdrop.cpp: capture, blur bands) keeps the last frame while a
// clip opens (TitleVideoHold), so a swap shows no black frame. All clips are 1280x720 WMV3, the same size and aspect as
// LP2's own, so the fill rule and blur work unchanged.
//
// LP2's side (notes\engine\rendering.md "Title video (uMovie)"):
//   sGameManager +0x2B8 movie state (0 idle, 1 create, 2 wait open, 3 playing, 4 stopping, 5 shut down), +0x2E4 clip
//   index into 0x0174529C (0 = movie\title_bg_ep01), +0x2E5 request (2 = stop: aTitle::vfunc_08), +0x54F0 the uMovie,
//   +0x54F4 its draw unit. Updated by 0x007FC9A0 (__fastcall gm, plain RET) from sGameManager::vfunc_06.
//   It creates the uMovie with mLoop = false, so on its own the clip plays once; at the end (status 7/8) state 3/4
//   shuts the movie down.
//   uMovie: +0x24 mLoop, +0x25 mAudioEnable, +0x28 frames shown since Play, +0x2C mStatus (0 none, 1 clip set,
//   2 opening, 3 ready, 4 playing, 7 stopping / clip ended, 8 stopped), +0x3C clip (rMovieOnDisk), +0x40 next clip.
//   Movie setter 0x00554340 (thiscall res, RET 4; only in status 0/3/8), Play 0x00553790 / Stop 0x00553850 (fastcall).
// Our hook on 0x007FC9A0 takes the end of a clip (and a game switch) away from LP2: at status 8 it sets the next clip
// and plays it when ready; LP2's shut-down never sees it. A stop request (leaving the title) always goes to LP2.
//
// LP1 itself (cDemoStartUp, its main menu; LP1 0x009D9D10): titlemenu1-3 in order, (index + 1) % 3 per clip, start
// index random per menu visit, mAudioEnable = false. Their audio tracks are digital silence anyway (checked by decoding,
// work\scratch\reel\rms), like LP2's title_bg_ep01. demoloop.wmv is LP1's PRESS START title (cDemoTitle) with real 5.1
// sound; it is not part of the menu loop and not used here.
//
// LPC.ini [UI] (read live every second):
//   TitleVideo      = Auto (default: follow the menu's game) | LP1 | LP2 | Off (leave LP2's own video alone)
//   TitleVideoLp1   = the LP1 clips that loop, in this order (default 1,3). Chris 2026-11-05: "maybe the one with the
//                     Akrid worms doesn't really work": that is titlemenu2 (worm Akrid burrowing through the snow in
//                     its first 40 s), so it is left out by default; 1,2,3 brings it back. 1 = the Akrid hive cave,
//                     3 = snow mountains, a road and a tower. Changes apply from the next clip.
//   TitleVideoSwitchSkip = 3 (s): a game switch starts the new clip this far in, past its fade-in from black (every
//                     clip opens with ~3 s of fade-in; measured), so a switch is a cut, not a dip to black. 0 = from 0.
//   TitleVideoStart = First (default: the list's first clip each launch) | Random (LP1's way: random first, then in order)
// Files: nativePC\lpc\movie\titlemenu1-3.wmv, copied unchanged from the player's own LP1 (nativePC\movie). Missing
// files: LP2's video plays (a missing resource is fatal in LP2, so nothing is requested that isn't on disk).
#include "ui_internal.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <cstdint>
#include <cstdlib>
#include <cstring>

using namespace ui;

namespace {

using GmMovie_t = void(__fastcall*)(BYTE* gm);
GmMovie_t oGmMovie;
constexpr uintptr_t kGmMovie = 0x007FC9A0;
using SetMovie_t = void(__fastcall*)(BYTE* movie, void* edx, BYTE* res);  // thiscall, RET 4
const SetMovie_t kSetMovie = (SetMovie_t)0x00554340;
using MovieCall_t = void(__fastcall*)(BYTE* movie);
const MovieCall_t kPlay = (MovieCall_t)0x00553790;
const MovieCall_t kStop = (MovieCall_t)0x00553850;
const MovieCall_t kShutDown = (MovieCall_t)0x00553880;  // any status but 0/9 -> 9 -> 0
const MovieCall_t kSeek = (MovieCall_t)0x005538F0;  // to mSeekTime (+0xAC, s); status 3/4/6/8 -> 10 (seeking) -> 11
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
const GetResource_t kGetResource = (GetResource_t)0x0049FE10;  // sResource::getResource (lp1_redirect hooks it)
using Release_t = void(__fastcall*)(BYTE* res);
const Release_t kRelease = (Release_t)0x0049D2F0;            // releaseResource
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;            // g_sPlanetResource
BYTE* const kMovieOnDiskDti = (BYTE*)0x018E1890;              // rMovieOnDisk::DTI (extension "wmv")

constexpr uint32_t kGmState = 0x2B8, kGmRequest = 0x2E5, kGmMovieOff = 0x54F0;
constexpr uint32_t kLoop = 0x24, kAudio = 0x25, kFrames = 0x28, kStatus = 0x2C, kNext = 0x40, kSeekTime = 0xAC;

struct Clip { const char* path; const wchar_t* file; };
const Clip kLp2 = {"movie\\title_bg_ep01", L"movie\\title_bg_ep01.wmv"};
const Clip kLp1[3] = {{"lpc\\movie\\titlemenu1", L"lpc\\movie\\titlemenu1.wmv"},
                      {"lpc\\movie\\titlemenu2", L"lpc\\movie\\titlemenu2.wmv"},
                      {"lpc\\movie\\titlemenu3", L"lpc\\movie\\titlemenu3.wmv"}};

enum class Mode { Auto, Lp1, Lp2, Off };
Mode g_mode = Mode::Auto;
bool g_randomStart;
DWORD g_iniTick;
bool g_lp1Files;                // every listed LP1 clip is on disk
int g_list[3] = {0, 2}, g_listN = 2;  // TitleVideoLp1 as clip indices (0-based)
std::string g_listStr;
bool g_checked;

BYTE* g_movie;                  // the uMovie we're following
int g_game = 2;                 // whose clip it plays (1 / 2)
int g_clip = -1;                // LP1 clip index playing (-1 = LP2's)
int g_lp1Next;                  // the next LP1 clip
bool g_pending;                 // a clip is set; Play once it's ready
bool g_skipNext;                // a game switch: seek past the new clip's fade-in from black before Play
bool g_seeking;
DWORD g_seekTick;
float g_skip = 3.f;             // [UI] TitleVideoSwitchSkip (s): every clip opens with a ~3 s fade-in from black
bool g_switch;                  // a Stop of ours for a game switch is under way
int g_fails;
volatile bool g_hold;           // render thread: keep the backdrop's last frame
DWORD g_holdTick;               // when the hold began (for the log)
DWORD g_firstTick;              // when ReplaceFirst last started an LP1 clip
int g_firstIdx = -1;

void Hold(bool on, const char* why) {
    if (on == g_hold) return;
    g_hold = on;
    if (on) g_holdTick = GetTickCount();
    else Log("titlevideo: backdrop live again after %lu ms (%s)", GetTickCount() - g_holdTick, why);
}

bool FileThere(const wchar_t* rel) {
    std::wstring p = g_gameDir + L"\\nativePC\\" + rel;
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

void ReadIni() {
    DWORD now = GetTickCount();
    if (g_checked && now - g_iniTick < 1000) return;
    g_iniTick = now;
    std::string m = IniStr(L"UI", L"TitleVideo", "Auto");
    Mode mode = _stricmp(m.c_str(), "LP1") == 0 ? Mode::Lp1 : _stricmp(m.c_str(), "LP2") == 0 ? Mode::Lp2
              : _stricmp(m.c_str(), "Off") == 0 ? Mode::Off : Mode::Auto;
    if (mode != g_mode || !g_checked) Log("titlevideo: [UI] TitleVideo=%s", m.c_str());
    g_mode = mode;
    g_skip = (float)atof(IniStr(L"UI", L"TitleVideoSwitchSkip", "3").c_str());
    if (g_skip < 0.f || g_skip > 20.f) g_skip = 3.f;
    std::string list = IniStr(L"UI", L"TitleVideoLp1", "1,3");
    if (!g_checked || list != g_listStr) {  // (re)build the LP1 clip list
        g_listStr = list;
        g_listN = 0;
        for (char ch : list)
            if (ch >= '1' && ch <= '3' && g_listN < 3) {
                int i = ch - '1';
                bool dup = false;
                for (int k = 0; k < g_listN; k++) dup |= g_list[k] == i;
                if (!dup) g_list[g_listN++] = i;
            }
        g_lp1Files = g_listN > 0;
        for (int k = 0; k < g_listN; k++) g_lp1Files &= FileThere(kLp1[g_list[k]].file);
        if (!g_checked) g_randomStart = _stricmp(IniStr(L"UI", L"TitleVideoStart", "First").c_str(), "Random") == 0;
        g_lp1Next = g_randomStart && g_listN ? (int)(GetTickCount() % g_listN) : 0;
        g_checked = true;
        Log("titlevideo: [UI] TitleVideoLp1=%s: %d LP1 clip(s) %s (nativePC\\lpc\\movie\\titlemenuN.wmv), first titlemenu%d",
            list.c_str(), g_listN, g_lp1Files ? "found" : "MISSING or none listed: LP2's title video plays for both games",
            g_listN ? g_list[g_lp1Next] + 1 : 0);
    }
}

// 1 = LP1's clips, 2 = LP2's, 0 = hands off
int Wanted() {
    if (g_mode == Mode::Off) return 0;
    int g = g_mode == Mode::Lp1 ? 1 : g_mode == Mode::Lp2 ? 2 : MenuGameNow();
    if (g == 1 && !g_lp1Files) g = 2;
    return g == 1 ? 1 : 2;
}

BYTE* Load(const Clip& c) {
    if (!FileThere(c.file)) { Log("titlevideo: %ls missing; not requested", c.file); return nullptr; }
    Lp2LockSnap lp2snap155;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        return sr ? kGetResource(sr, nullptr, kMovieOnDiskDti, c.path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap155, "ui_titlevideo.cpp:155")) { Log("titlevideo: getResource fault %08X", GetExceptionCode()); return nullptr; }
}

// the next clip for game g (LP1: in order from g_lp1Next)
const Clip& Pick(int g, int* idx) {
    if (g == 1 && g_listN) {
        if (g_lp1Next >= g_listN) g_lp1Next = 0;
        *idx = g_list[g_lp1Next];
        g_lp1Next = (g_lp1Next + 1) % g_listN;
        return kLp1[*idx];
    }
    *idx = -1;
    return kLp2;
}

// status 8: give the stopped movie its next clip (the setter takes its own reference)
bool SetNext(BYTE* m, int g, bool skipIntro) {
    int idx;
    const Clip& c = Pick(g, &idx);
    BYTE* res = Load(c);
    if (!res && g == 1) { g = 2; res = Load(kLp2); idx = -1; }
    if (!res) { Log("titlevideo: no clip could be loaded; LP2 shuts the video down"); return false; }
    m[kLoop] = 0;
    m[kAudio] = 0;  // silent tracks; LP1 plays its menu videos without audio too
    kSetMovie(m, nullptr, res);
    kRelease(res);
    g_game = g; g_clip = idx; g_pending = true; g_switch = false;
    g_skipNext = skipIntro && g_skip > 0.f; g_seeking = false;
    Log("titlevideo: next clip %s%s", g == 1 ? kLp1[idx].path : kLp2.path, g_skipNext ? " (game switch: from its fade-in's end)" : "");
    return true;
}

// right after LP2 created the movie (state 1 -> 2): swap the clip it set (+0x40, not opened yet) for LP1's
void ReplaceFirst(BYTE* m) {
    int idx;
    // the profile load at boot leaves aTitle and comes back 2 s later (a new movie): keep the clip that just began
    bool again = g_firstIdx >= 0 && GetTickCount() - g_firstTick < 20000 &&
                 g_listStr.find((char)('1' + g_firstIdx)) != std::string::npos;  // (still listed)
    const Clip& c = again ? kLp1[g_firstIdx] : Pick(1, &idx);
    if (again) idx = g_firstIdx;
    BYTE* res = Load(c);
    if (!res) { g_lp1Files = false; return; }
    BYTE* old = *(BYTE**)(m + kNext);
    *(BYTE**)(m + kNext) = res;  // our getResource reference goes to the movie (as the setter's would)
    if (old) kRelease(old);
    m[kAudio] = 0;
    g_game = 1; g_clip = idx;
    if (!again) { g_firstIdx = idx; g_firstTick = GetTickCount(); }
    Log("titlevideo: first clip %s instead of LP2's%s", c.path, again ? " (the same clip again: title re-entered)" : "");
}

// true = skip LP2's movie update this frame
bool Manage(BYTE* gm) {
    BYTE* m = *(BYTE**)(gm + kGmMovieOff);
    int state = *(int*)(gm + kGmState);
    if (!m || !InTitleScene()) {
        if (g_movie) Log("titlevideo: movie gone (state %d)", state);
        g_movie = nullptr; g_pending = g_switch = g_seeking = g_skipNext = false; Hold(false, "left the title");
        return false;
    }
    if (m != g_movie) {  // LP2 created a (new) title movie with its own clip
        g_movie = m; g_game = 2; g_clip = -1; g_pending = g_switch = false; g_fails = 0;
        Log("titlevideo: LP2's title movie %p (status %d)", m, *(int*)(m + kStatus));
    }
    int st = *(int*)(m + kStatus);
    if (gm[kGmRequest] == 2) {  // leaving the title: LP2 stops it; only finish our own pending open first
        if (g_pending && (st == 3 || st == 11)) { kPlay(m); g_pending = g_seeking = false; }
        return g_pending && (st == 1 || st == 2 || st == 10);
    }
    if (state != 3 && state != 4) return false;
    int want = Wanted();
    if (!want) { Hold(false, "off"); return false; }
    if (g_pending) {
        if (st == 3 && g_skipNext) {  // a switch: start where the clip's picture is up (no cut to black)
            g_skipNext = false;
            *(float*)(m + kSeekTime) = g_skip;
            kSeek(m);
            g_seeking = true; g_seekTick = GetTickCount();
        } else if (st == 3 || (st == 11 && g_seeking)) {
            kPlay(m);
            g_pending = g_seeking = false;
            Log("titlevideo: playing %s%s", g_game == 1 ? kLp1[g_clip].path : kLp2.path, st == 11 ? " (after the seek)" : "");
        } else if (st == 10 && GetTickCount() - g_seekTick > 3000 && g_seeking) {
            g_seeking = false;  // LP2's player normally answers within a frame or two: give up on this clip
            Log("titlevideo: seek still running after 3 s: shutting the clip down (the next one opens from 0)");
            kShutDown(m);       // -> status 0 -> the "failed to open" branch below loads LP2's clip
        } else if (st == 0) {  // the open failed (player state 9)
            g_pending = false;
            Log("titlevideo: %s failed to open", g_game == 1 ? kLp1[g_clip].path : kLp2.path);
            if (++g_fails > 3 || !SetNext(m, 2, false)) { Hold(false, "off"); return false; }
        }
        return true;
    }
    if (st == 4) {
        if (want != g_game) {
            Log("titlevideo: game switch %d -> %d", g_game, want);
            Hold(true, ""); g_switch = true;
            kStop(m);
            return true;
        }
        if (g_hold && *(int*)(m + kFrames) >= 3) Hold(false, "3 frames of the new clip shown");  // the new clip's frames are on screen
        return false;
    }
    if (st == 7) { Hold(true, ""); return true; }  // clip ended or our Stop: keep LP2's shut-down away
    if (st == 8) {
        Hold(true, "");
        if (SetNext(m, g_switch ? want : g_game, g_switch)) return true;
        Hold(false, "off");
        return false;
    }
    return false;
}

void __fastcall hkGmMovie(BYTE* gm) {
    bool skip = false;
    __try {
        ReadIni();
        skip = Manage(gm);
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("titlevideo: fault %08X; hands off", GetExceptionCode()); g_mode = Mode::Off; Hold(false, "off"); }
    if (skip) return;
    int before = 0;
    __try { before = *(int*)(gm + kGmState); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    oGmMovie(gm);
    __try {  // LP2 just created the title movie: start LP1's first clip in its place (no LP2 frame shows)
        BYTE* m = *(BYTE**)(gm + kGmMovieOff);
        if (before == 1 && m && InTitleScene() && *(int*)(m + kStatus) == 1 && g_mode != Mode::Off && Wanted() == 1) {
            // LP2's state 2 calls Play once it's open, for either clip; if the swap fails, LP2's own opens
            g_movie = m; g_game = 2; g_clip = -1; g_pending = g_switch = false; g_fails = 0;
            ReplaceFirst(m);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("titlevideo: fault after create %08X", GetExceptionCode()); }
}

}  // namespace

namespace ui {

void TitleVideoInstall() {
    if (!HookCode((void*)kGmMovie, (void*)hkGmMovie, (void**)&oGmMovie, "sGameManager title movie 0x007FC9A0 (title video per game)"))
        Log("titlevideo: hook failed; LP2's own title video only");
}

bool TitleVideoHold() { return g_hold; }

}  // namespace ui
