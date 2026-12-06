// Menu sounds of the Lost Planet theme (MenuTheme2 2026-12-03; notes\menu-theme-lp.md "Sounds").
// Chris: "menu sounds per game, loaded from the player's own install". The theme picks the set by the game the menu is
// on (ThemeGame, the same switch as the second accent):
//   LP1: LP1's own SYSTEM_00 bank (SYSTEM\SYSTEM_00 from the player's LP1, converted at install time into
//        nativePC\lpc\voice\SYSTEM_00 by work\lp1-port\lp1_doorsfx.py), played through Lp1SysSe (lp1_hints.cpp);
//   LP2: LP2's Flash menu SE bank, the one LP2's own menus play (playMenuSe 0x00832F00 on g_sPlanetFlash +0x78);
//   ours: a short synthesized tick / thunk (no file) when the game's bank isn't there.
// Request ids (from the games' code, not traced by ear):
//   LP2 bank +0x78: 7 cursor (82 callers), 8 decide (the yes/no dialog 0x00EBBE40 plays it for YES), 0x10 cancel (the
//       same dialog for NO / back);
//   LP1 SYSTEM_00: 0 page flip (hint pages 7 <-> 8), 9 START (InterMission), 1 page open / close (VERIFIED in
//       notes\lp1-rules\sound-system.md); used as move / decide / back.
// The Halo theme stays silent (as before themes). Sounds play only while our UI holds the input (menus, pause, dialogs).
// LP2 calls run on the game thread (ThemeSoundGameThread, from MusicGameThread) under the lp2_locks guard.
#include "ui_internal.h"
#include "../lp2_locks.h"
#include <atomic>
#include <cmath>
#include <vector>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

void Lp1SysSe(int req);  // lp1\lp1_hints.cpp (game thread)

namespace ui {

namespace {

std::atomic<unsigned> g_pending[SndCount];
unsigned g_played[SndCount], g_fallback[SndCount], g_lp1[SndCount], g_lp2[SndCount];
bool g_mouseOnRow, g_mouseOnRowLast;
int g_last = -1, g_lastSrc;

const int kLp2Id[SndCount] = {7, 8, 0x10, 7};
const int kLp1Id[SndCount] = {0, 9, 1, 0};

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool PlayLp2(int id) {
    using PlayMenuSe_t = char(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int id, int owner, int unit);
    BYTE *snd = nullptr, *pf = nullptr, *res = nullptr;
    if (!Rd((void*)0x0185289C, &snd) || !snd) return false;        // g_sSound
    if (!Rd((void*)0x018E0860, &pf) || !pf) return false;          // g_sPlanetFlash
    if (!Rd(pf + 0x78, &res) || !res) return false;                // its menu SE bank (read fresh: never kept)
    Lp2LockSnap snap;
    __try { ((PlayMenuSe_t)0x00832F00)(snd, nullptr, res, id, -1, 0); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "ui_sound.cpp playMenuSe")) { return false; }
}

bool Lp1BankThere() {
    static int have = -1;
    if (have < 0) {
        DWORD a = GetFileAttributesW((g_gameDir + L"\\nativePC\\lpc\\voice\\SYSTEM_00.srq").c_str());
        have = a != INVALID_FILE_ATTRIBUTES;
    }
    return have == 1;
}

// ours: a short tone burst, made once per kind (16-bit mono WAV in memory), scaled by [Audio] Master x Effects
std::vector<char> g_wav[SndCount];
int g_wavVol = -1;
void MakeWav(int kind, float vol) {
    const int rate = 22050;
    float dur = kind == SndDecide ? 0.11f : kind == SndBack ? 0.10f : 0.035f;
    float f0 = kind == SndDecide ? 420.f : kind == SndBack ? 260.f : 1650.f;
    float f1 = kind == SndDecide ? 240.f : kind == SndBack ? 150.f : 1400.f;
    int n = (int)(rate * dur);
    std::vector<char>& w = g_wav[kind];
    w.assign(44 + n * 2, 0);
    auto put32 = [&](int o, unsigned v) { memcpy(&w[o], &v, 4); };
    auto put16 = [&](int o, unsigned short v) { memcpy(&w[o], &v, 2); };
    memcpy(&w[0], "RIFF", 4); put32(4, 36 + n * 2); memcpy(&w[8], "WAVEfmt ", 8);
    put32(16, 16); put16(20, 1); put16(22, 1); put32(24, rate); put32(28, rate * 2); put16(32, 2); put16(34, 16);
    memcpy(&w[36], "data", 4); put32(40, n * 2);
    float ph = 0.f;
    for (int i = 0; i < n; i++) {
        float t = (float)i / n, f = f0 + (f1 - f0) * t;
        ph += 6.2831853f * f / rate;
        float env = (1.f - t) * (1.f - t) * fminf(1.f, i / (rate * 0.002f));
        float s = sinf(ph) * 0.8f + (kind == SndMove ? 0.f : 0.25f * sinf(ph * 0.5f));
        short v = (short)(s * env * vol * 22000.f);
        memcpy(&w[44 + i * 2], &v, 2);
    }
}
void PlayOurs(int kind) {
    int vol = IniInt(L"Audio", L"MasterVolume", 100) * IniInt(L"Audio", L"EffectsVolume", 100);
    if (vol <= 0) return;
    if (vol != g_wavVol) { for (int k = 0; k < SndCount; k++) MakeWav(k, vol / 10000.f); g_wavVol = vol; }
    PlaySoundA(g_wav[kind].data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

}  // namespace

void UiSound(Snd s) {
    if (s < 0 || s >= SndCount || !ThemeLp() || !::UiCapturing()) return;
    g_pending[s]++;
}

void SkinSoundInput(const InputFrame& in) {
    g_mouseOnRowLast = g_mouseOnRow;
    g_mouseOnRow = false;
    if (in.nav & (NavUp | NavDown | NavPrev | NavNext)) UiSound(SndMove);
    else if (in.nav & (NavLeft | NavRight)) UiSound(SndChange);
    if (in.nav & NavAccept || (in.click && g_mouseOnRowLast)) UiSound(SndDecide);
    if (in.nav & NavBack || in.rclick) UiSound(SndBack);
}
void SkinSoundMouseOnRow() { g_mouseOnRow = true; }

void ThemeSoundGameThread() {
    for (int k = 0; k < SndCount; k++) {
        unsigned n = g_pending[k].exchange(0);
        if (!n) continue;
        int game = ThemeGame();
        bool ok = false;
        if (game == 1 && Lp1BankThere()) { Lp1SysSe(kLp1Id[k]); ok = true; g_lp1[k]++; g_lastSrc = 1; }
        else if (game == 2) { ok = PlayLp2(kLp2Id[k]); if (ok) { g_lp2[k]++; g_lastSrc = 2; } }
        if (!ok) { PlayOurs(k); g_fallback[k]++; g_lastSrc = 3; }
        g_played[k]++;
        g_last = k;
    }
}

bool ThemeSoundDoorGet(const char* w, double* v) {
    if (!strcmp(w, "sounds")) { unsigned t = 0; for (int k = 0; k < SndCount; k++) t += g_played[k]; *v = t; return true; }
    if (!strcmp(w, "soundLast")) { *v = g_last; return true; }
    if (!strcmp(w, "soundSource")) {  // of the last: 1 LP1 bank, 2 LP2 bank, 3 ours, 0 none
        *v = g_last < 0 ? 0 : g_lastSrc;
        return true;
    }
    return false;
}

}  // namespace ui
