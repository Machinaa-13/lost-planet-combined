// Menu music (Chorus, 2026-11-02). Notes: notes\menu-music.md, notes\engine\sound.md ("Menu music").
// Chris: "have all the menu themes from both games play, random when you open".
//
// While our title menu is up (ui::InTitle(): the title scene, or the profile loading there) we play a random track
// from a pool through LP2's own stream BGM system: one generated rSoundStreamRequest per track
// (nativePC\lpc\menu\music\<key>.stq, work\menu-music\menu_music.py), loaded with getResource(.., 1) and requested
// with sSound's stream-request call 0x005778F0 like the title scene does. Category 1 = BGM, so the game's BGM
// volume applies. No repeat of the last track; the next one crossfades in (2.5 s) when the current one has played
// (tracks.txt "play s": to the loop end, short loops repeated to >= 80 s); a level start fades it out over 1 s.
//
// LP2's own title / menu BGM is dropped in the same call (hkStreamRequest): always "sound\bgm\title\title" and the
// Sound Menu jukebox ("sound\bgm\SoundTrack\..."), from the first frame (so the boot never plays the old theme), and
// while our menu is up any other stream request that isn't ours (e.g. what the hidden profile load asks for).
//
// LPC.ini [Audio] MenuMusic = Random (default: the menu pool of both games) | LP1 | LP2 | All | <track key or name>
//   | Off (no menu music) | Game (LP2's own title music as before, nothing of ours). Re-read every 2 s at the title.
// [Audio] MenuMusicToast = 1: "Now playing" corner notice (UiNotify) when a track starts.
// Safe by default: tracks whose .stq / .sngw is missing are left out (LP2 makes a missing file fatal); LP2's BGM is
// only dropped while our pool has a playable track; if our first track isn't in a voice within 2 s, FallBack()
// gives LP2's own menu music back for the session.
// Entry points: UiInstall -> MusicInstall (ui_main.cpp), MusicGameThread (dev\warp.cpp hkAreaMove).
#include "ui_internal.h"
#include "ui_custom.h"  // Tailor 2026-11-02: the loadout screen (and its room scene) is part of the menu
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <cstdint>
#include <intrin.h>   // Tracer 2026-11-29: _AddressOfReturnAddress
#include <cstdio>
#include <cstring>
#include <random>

using namespace ui;

namespace {

// ---------------------------------------------------------------- game side
// sSound stream request: void __thiscall (sSound* this, rSoundStreamRequest* res, int request, int owner, 0, 0),
// ret 0x14. Queues the request (critical section +0x3CEF0) for the sound update; takes its own reference on res.
using StreamRequest_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a, int b);
StreamRequest_t oStreamRequest;
constexpr uintptr_t kStreamRequest = 0x005778F0;
BYTE** const kSound = (BYTE**)0x0185289C;            // sPlanet2Sound* (the title scene uses this one)
BYTE** const kPlanetResource = (BYTE**)0x018D0CCC;   // g_sPlanetResource
BYTE* const kStrqDti = (BYTE*)0x018E19D0;            // rSoundStreamRequest::DTI
using GetResource_t = BYTE*(__fastcall*)(BYTE* self, void* edx, BYTE* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(BYTE* res);
const Release_t mtRelease = (Release_t)0x0049D2F0;   // g_sResource->releaseResource(res)
// sSound stream voices: count at +0x3CEEC, voice i at +0x27020 + i*0x800. Voice: +0x10 state, +0x14 status
// (1 / 5 = busy, 2 = stopping), +0x18 owning stream request, +0x20 request number, +0xC8 delay (f32),
// +0x4E8 stream request (held reference). cResource: path char[64] at +4.
constexpr uint32_t kVoices = 0x27020, kVoiceSize = 0x800, kVoiceCount = 0x3CEEC;

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

bool ResPath(BYTE* res, char* out, size_t n) {
    __try {
        if (!res) return false;
        strncpy(out, (const char*)(res + 4), n - 1);
        out[n - 1] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Voice { BYTE* res; int req; uint32_t state, status; bool busy; };
int Voices(Voice* out, int max) {
    __try {
        BYTE* snd = *kSound;
        if (!snd) return 0;
        uint32_t n = *(uint32_t*)(snd + kVoiceCount);
        if (n > 16) n = 16;
        int k = 0;
        for (uint32_t i = 0; i < n && k < max; i++) {
            BYTE* v = snd + kVoices + i * kVoiceSize;
            uint32_t st = *(uint32_t*)(v + 0x10), ss = *(uint32_t*)(v + 0x14);
            bool busy = (st != 0 && ss != 2) || ss == 1 || ss == 5 || *(float*)(v + 0xC8) > 0.f;
            if (!busy) continue;
            out[k++] = Voice{*(BYTE**)(v + 0x4E8), *(int*)(v + 0x20), st, ss, busy};
        }
        return k;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

BYTE* LoadStrq(const char* path) {
    Lp2LockSnap lp2snap88;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        BYTE* sr = *kPlanetResource;
        if (!sr) return nullptr;
        // sResource::getResource itself, not sPlanetResource's slot 11: that one adds 0x80 (archives only), which
        // makes a loose file a miss (seen: "flags 0x81"). 1 = load from file (nativePC\<path>.stq) now.
        GetResource_t f = (GetResource_t)0x0049FE10;
        return f(sr, nullptr, kStrqDti, path, 1);
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap88, "ui_music.cpp:88")) { Log("music: getResource fault %08X", GetExceptionCode()); return nullptr; }
}

void Request(BYTE* res, int req) {
    BYTE* snd = *kSound;
    if (snd && res && oStreamRequest) oStreamRequest(snd, nullptr, res, req, -1, 0, 0);
}

// ---------------------------------------------------------------- pool
struct Track { std::string key, name, wave; int game = 2; bool menu = false; float play = 90.f, len = 90.f; bool bad = false; int fails = 0; };
std::vector<Track> g_tracks;
std::vector<int> g_pool, g_bag;
std::string g_mode = "random";
bool g_toast = true;
volatile bool g_ownTitle;   // suppress LP2's title / jukebox BGM (mode != Game and we have tracks)
volatile bool g_inMenu;     // our menu is up (title, not starting a level): suppress every other stream request
bool g_fallback;            // our playback failed this session: LP2's own menu music plays (FallBack)
bool g_verified;            // one of our tracks was seen in a voice
int g_last = -1;
std::mt19937 g_rng;

struct Playing { BYTE* res = nullptr; int idx = -1; double start = 0; };
Playing g_cur;
struct Fading { BYTE* res; double until; };
std::vector<Fading> g_fading;

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// LP2 treats a resource file it can't open as a fatal error ("Failed open file", MessageBox, seen in a test), so
// every file a track needs is checked before we ask for it: the .stq and the stream's wave (.sngw).
bool NativeFile(const std::string& rel, const char* ext) {
    std::wstring w(rel.begin(), rel.end());
    std::wstring p = g_gameDir + L"\\nativePC\\" + w + std::wstring(ext, ext + strlen(ext));
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool TrackFilesThere(const Track& t) {
    bool ok = !t.wave.empty() && NativeFile("lpc\\menu\\music\\" + t.key, ".stq") && NativeFile(t.wave, ".sngw");
    if (!ok) Log("music: %s left out: lpc\\menu\\music\\%s.stq or its wave '%s.sngw' missing", t.key.c_str(), t.key.c_str(), t.wave.c_str());
    return ok;  // (an old tracks.txt without the wave column: left out, not risked)
}

void LoadTracks() {
    g_tracks.clear();
    std::wstring p = g_gameDir + L"\\nativePC\\lpc\\menu\\music\\tracks.txt";
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) { Log("music: no nativePC\\lpc\\menu\\music\\tracks.txt (run work\\menu-music\\menu_music.py): menu music off"); return; }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        std::vector<std::string> c;
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        for (size_t a = 0;;) {
            size_t b = s.find('\t', a);
            c.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
            if (b == std::string::npos) break;
            a = b + 1;
        }
        if (c.size() < 6) continue;
        Track t;
        t.key = c[0]; t.game = atoi(c[1].c_str()); t.menu = c[2] == "menu";
        t.play = (float)atof(c[3].c_str()); t.len = (float)atof(c[4].c_str()); t.name = c[5];
        if (c.size() > 6) t.wave = c[6];
        if (!TrackFilesThere(t)) t.bad = true;
        g_tracks.push_back(t);
    }
    fclose(f);
    int bad = 0;
    for (auto& t : g_tracks) bad += t.bad;
    Log("music: %d tracks in tracks.txt (%d left out: files missing)", (int)g_tracks.size(), bad);
}

void BuildPool() {
    g_pool.clear();
    std::string m = g_mode;
    for (int i = 0; i < (int)g_tracks.size(); i++) {
        const Track& t = g_tracks[i];
        if (t.bad) continue;
        bool in = m == "random" ? t.menu
                : m == "lp1" ? t.game == 1
                : m == "lp2" ? (t.game == 2 && t.menu)
                : m == "all";
        if (in) g_pool.push_back(i);
    }
    if (g_pool.empty() && m != "random" && m != "lp1" && m != "lp2" && m != "all" && m != "off" && m != "game") {
        for (int i = 0; i < (int)g_tracks.size(); i++)  // a single track by key, else by (part of) its name
            if (!g_tracks[i].bad && Lower(g_tracks[i].key) == m) g_pool.push_back(i);
        if (g_pool.empty())
            for (int i = 0; i < (int)g_tracks.size(); i++)
                if (!g_tracks[i].bad && Lower(g_tracks[i].name).find(m) != std::string::npos) { g_pool.push_back(i); break; }
        if (g_pool.empty()) Log("music: [Audio] MenuMusic=%s matches no track", m.c_str());
    }
    g_bag.clear();
}

bool InPool(int idx) { return std::find(g_pool.begin(), g_pool.end(), idx) != g_pool.end(); }

int Pick() {
    if (g_pool.empty()) return -1;
    if (g_bag.empty()) {  // a shuffled pass over the whole pool, then the next one ("loop the pool")
        g_bag = g_pool;
        std::shuffle(g_bag.begin(), g_bag.end(), g_rng);
        if (g_bag.size() > 1 && g_bag.back() == g_last) std::swap(g_bag.back(), g_bag.front());
    }
    int i = g_bag.back();
    g_bag.pop_back();
    return i;
}

void ReadSettings(bool log) {
    std::string m = Lower(IniStr(L"Audio", L"MenuMusic", "Random"));
    if (m.empty()) m = "random";
    g_toast = IniInt(L"Audio", L"MenuMusicToast", 1) != 0;
    if (m != g_mode || log) {
        if (m != g_mode) Log("music: [Audio] MenuMusic %s -> %s", g_mode.c_str(), m.c_str());
        g_mode = m;
        BuildPool();
        if (log) Log("music: mode %s, pool %d tracks", g_mode.c_str(), (int)g_pool.size());
    }
    // Safe by default (lead): we only take LP2's menu BGM away while ours can play (or Off was asked for)
    g_ownTitle = g_mode != "game" && !g_tracks.empty() && !g_fallback && (g_mode == "off" || !g_pool.empty());
}

// Our playback failed (nothing loads, or the voice never shows up): give LP2's own menu music back for this
// session, and restart the title's own request if the title scene is up (we dropped it).
void FallBack(const char* why) {
    if (g_fallback) return;
    g_fallback = true;
    g_ownTitle = false;
    g_inMenu = false;
    Log("music: FALLBACK to LP2's own menu music: %s", why);
    BYTE* snd = *kSound;
    __try {
        BYTE* area = snd ? *(BYTE**)(snd + 0x41B54) : nullptr;  // sPlanet2Sound Area: the title keeps its STRQ here
        char p[68];
        if (area && ResPath(area, p, sizeof(p)) && _stricmp(p, "sound\\bgm\\title\\title") == 0) {
            Request(area, 0);  // as aTitle::vfunc_06: 0 = stop + prepare the title wave, 1 = resume it
            Request(area, 1);
            Log("music: restarted LP2's title music");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void StopCurrent(int req, float fade) {
    if (!g_cur.res) return;
    Request(g_cur.res, req);
    g_fading.push_back(Fading{g_cur.res, Now() + fade + 1.0});
    Log("music: stop %s (request %d)", g_tracks[g_cur.idx].key.c_str(), req);
    g_cur = Playing();
}

bool Start(int idx, int req) {
    Track& t = g_tracks[idx];
    std::string path = "lpc\\menu\\music\\" + t.key;
    if (!TrackFilesThere(t)) { t.bad = true; BuildPool(); return false; }  // deleted since the start?
    BYTE* res = LoadStrq(path.c_str());
    if (!res) {
        if (++t.fails >= 2) {
            Log("music: can't load %s.stq (twice): track left out", path.c_str());
            t.bad = true;
            BuildPool();
        } else {
            Log("music: can't load %s.stq", path.c_str());
        }
        return false;
    }
    Request(res, req);
    g_cur.res = res; g_cur.idx = idx; g_cur.start = Now();
    g_last = idx;
    Log("music: play %s \"%s\" (request %d, %.0f s)", t.key.c_str(), t.name.c_str(), req, t.play);
    if (g_toast) UiNotify(("Now playing   " + t.name).c_str(), UiNotifyKind::Info);
    return true;
}

bool StartNext(int req) {
    for (int tries = 0; tries < 4; tries++) {
        int i = Pick();
        if (i < 0) return false;
        if (Start(i, req)) return true;
    }
    return false;
}

bool Alive(BYTE* res) {
    Voice v[16];
    int n = Voices(v, 16);
    for (int i = 0; i < n; i++) if (v[i].res == res) return true;
    return false;
}

void LogVoices() {  // what the stream voices play, when it changes (the test evidence: we can't hear)
    static std::string last;
    Voice v[16];
    int n = Voices(v, 16);
    std::string s;
    for (int i = 0; i < n; i++) {
        char p[68] = "?", b[128];
        ResPath(v[i].res, p, sizeof(p));
        snprintf(b, sizeof(b), "%s%s#%d(%u/%u)", s.empty() ? "" : ", ", p, v[i].req, v[i].state, v[i].status);
        s += b;
    }
    if (s != last) { Log("music: streams now: %s", s.empty() ? "(none)" : s.c_str()); last = s; }
}

void __fastcall hkStreamRequest(BYTE* snd, void* edx, BYTE* res, int req, int owner, int a, int b) {
    { void TracerNoteCaller(void*); TracerNoteCaller(_AddressOfReturnAddress()); }   // Tracer 2026-11-29: exact caller for door `who` (dev/tracer.cpp)
    if (res && g_ownTitle) {
        char p[68];
        if (ResPath(res, p, sizeof(p)) && _strnicmp(p, "lpc\\menu\\", 9) != 0) {
            bool lp2Menu = _stricmp(p, "sound\\bgm\\title\\title") == 0 || _strnicmp(p, "sound\\bgm\\SoundTrack\\", 21) == 0;
            if (lp2Menu || g_inMenu) {
                static int logged;
                if (logged++ < 60) Log("music: dropped LP2 stream request %s #%d%s", p, req, lp2Menu ? "" : " (our menu is up)");
                return;
            }
        }
    }
    oStreamRequest(snd, edx, res, req, owner, a, b);
}

// sPlanet2Sound "fade every stream voice" step: void __thiscall (sPlanet2Sound*, float level 0..1), ret 4. Run by
// the title scene's start (aTitle::vfunc_06 via 0x00832CE0: also when the profile load returns to aTitle) and by
// the area loader, then every frame of its fade timer (+0x42ACC, 0x00833D80). While our menu music is up it would
// cut our track when the profile finishes loading, and coming back from a level it would cut ours while fading the
// level's music out. So while our track plays it is protected the game's own way: the function spares the voices of
// up to 5 "kept" stream requests (+0x41B54 + 4*i, i = 0..4) whose bit i is set in the mask at +0x42AD4. For the call
// we put ours into a free kept slot with its bit set, then restore slot and mask; every other voice fades as before.
// (A mask of 0 would take the "stop everything" branch; with our bit set it walks the voices instead: same result
// for the others.) A level start stops ours first (g_curRes = null), so area loads fade everything as before.
using FadeAll_t = void(__fastcall*)(BYTE* self, void* edx, float level);
FadeAll_t oFadeAll;
constexpr uintptr_t kFadeAll = 0x00832830;
constexpr uint32_t kKept = 0x41B54, kKeptMask = 0x42AD4;
BYTE* volatile g_curRes;  // the track we play now (game thread writes; the sound update reads)
void __fastcall hkFadeAll(BYTE* self, void* edx, float level) {
    BYTE* ours = g_curRes;
    int slot = -1;
    if (ours && self)
        for (int i = 4; i >= 0 && slot < 0; i--)
            if (*(BYTE**)(self + kKept + 4 * i) == nullptr) slot = i;
    if (slot < 0) { oFadeAll(self, edx, level); return; }
    uint32_t& mask = *(uint32_t*)(self + kKeptMask);
    BYTE*& kept = *(BYTE**)(self + kKept + 4 * slot);
    uint32_t oldMask = mask;
    kept = ours;
    mask = oldMask | (1u << slot);
    oFadeAll(self, edx, level);
    kept = nullptr;
    mask = oldMask;
    static int logged;
    if (logged++ < 5) Log("music: our track kept through LP2's fade-all-streams (level %.2f, kept slot %d)", level, slot);
}

bool g_installed;

}  // namespace

// ---------------------------------------------------------------- entry points (ui.h)
void MusicInstall() {
    g_rng.seed((unsigned)(Now() * 1000003.0));
    TracerSweepIgnore(&g_rng, sizeof(g_rng), "ui_music shuffle RNG state");   // LiveUnit 2026-11-30: its words only look like pointers
    LoadTracks();
    if (IniStr(L"Audio", L"MenuMusic", "").empty()) IniWrite(L"Audio", L"MenuMusic", "Random");  // visible in LPC.ini
    ReadSettings(true);
    if (g_tracks.empty()) return;
    g_installed = HookCode((void*)kStreamRequest, (void*)hkStreamRequest, (void**)&oStreamRequest,
                           "sSound stream request 0x005778F0 (menu music)");
    if (g_installed)
        HookCode((void*)kFadeAll, (void*)hkFadeAll, (void**)&oFadeAll, "sPlanet2Sound fade-all-streams 0x00832830 (menu music)");
}

static void Tick();
void MusicGameThread() {
    ThemeSoundGameThread();  // MenuTheme2 2026-12-03: the Lost Planet theme's menu sounds (game thread)
    if (!g_installed) return;
    Tick();
    g_curRes = g_cur.res;
}

static void Tick() {
    double now = Now();
    for (size_t i = 0; i < g_fading.size();)  // our reference on faded-out tracks
        if (now >= g_fading[i].until) { mtRelease(g_fading[i].res); g_fading.erase(g_fading.begin() + i); }
        else i++;
    bool starting = StartStatus(nullptr) == StartState::Running;
    bool menu = (InTitle() || CustomMenuUp()) && !starting;  // Tailor 2026-11-02: + our loadout screen / LP2's customize room
    static double lastRead, lastCheck;
    static bool wasMenu;
    if (menu && (!wasMenu || now - lastRead > 2.0)) { ReadSettings(false); lastRead = now; }
    g_inMenu = menu && g_ownTitle;
    if (menu != wasMenu) Log("music: menu %s%s", menu ? "up" : "gone", starting ? " (a level is starting)" : "");
    wasMenu = menu;
    bool play = menu && g_ownTitle && g_mode != "off" && !g_pool.empty();
    if (!play) {
        StopCurrent(3, 1.0f);
        if (now - lastCheck > 1.0) { lastCheck = now; if (menu) LogVoices(); }
        return;
    }
    static double retryAt;
    static int failedRounds;
    if (!g_cur.res) {
        if (now >= retryAt) {
            if (StartNext(4)) failedRounds = 0;
            else if (!g_verified && ++failedRounds >= 2) { FallBack("no menu track loads"); return; }
            else retryAt = now + 3.0;  // nothing loaded: try again in a few seconds
        }
        lastCheck = now;
        return;
    }
    if (!g_verified) {  // safe by default: our first track must show up in a stream voice within 2 s
        if (Alive(g_cur.res)) {
            g_verified = true;
            Log("music: playback confirmed (%s in a stream voice after %.2f s)", g_tracks[g_cur.idx].key.c_str(), now - g_cur.start);
        } else if (now - g_cur.start > 2.0) {
            StopCurrent(3, 0.f);
            FallBack("our track never reached a stream voice");
            return;
        }
    }
    const Track& t = g_tracks[g_cur.idx];
    double el = now - g_cur.start;
    bool switchNow = !InPool(g_cur.idx);  // the setting changed under it
    if (switchNow || el >= t.play - 2.5) {
        if (g_pool.size() > 1 || switchNow) {
            StopCurrent(2, 2.5f);
            StartNext(1);
        } else if (t.play + 0.5f >= t.len) {  // a single track without a loop: start it again when it ends
            if (el >= t.len) { StopCurrent(3, 0.f); StartNext(4); }
        } else {
            g_cur.start = now - 2.5;  // a single looping track: it loops on its own
        }
        return;
    }
    if (now - lastCheck > 1.0) {
        lastCheck = now;
        LogVoices();
        if (el > 4.0 && !Alive(g_cur.res)) {  // something stopped ours (a scene change): go on with the next one
            Log("music: %s is no longer playing; next track", t.key.c_str());
            g_fading.push_back(Fading{g_cur.res, now + 1.0});
            g_cur = Playing();
            StartNext(4);
        }
    }
}
