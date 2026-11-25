// Audio volumes in Settings > AUDIO (Volume 2026-11-07, Chris: "can you add audio volume in the settings").
// Header: ui_volume.h. Notes: notes\engine\sound.md "Volume settings (Volume, 2026-11-07)".
//
// LP2's mixer (sSound = sPlanet2Sound, g 0x018DE7F8): every voice's level = total (+0x3CF08) x its category master
// (+0x3CF0C SE, +0x3CF10 BGM, +0x3CF14 Env, +0x3CF18 Voice, +0x3CF1C System, +0x3CF20 Event; voice +0x48 = category
// 0..5), computed by 0x0056FE80 every voice update. LP2's options menu has only BGM and SE: 0x00832680 (every sound
// update, when sInfoManager +0x28 bits 0x400 / 0x800 are set) sets BGM = scene scale (+0x42AF0) x BGM %, and SE, Env,
// Event, System, Voice = their scene scales (+0x42AEC / F4 / F8 / FC / +0x42B00) x SE %; +0x42B04 mutes SE and Env
// (area loads, aEvent cut-scenes). sPlanetMain sets the total every frame to 1 / 0 by the window being active.
// What LP2's data uses (work\scratch\volume\sreqcat.py / strqcat.py over every arc): almost every SE request, voices
// included (HM_VOICE, PL_VOICE, the RV radio banks), is category SE; 128 Event requests are Voice. Streams: BGM =
// music, Env = ambience, System and Event = cut-scene soundtracks (one mix of voices, music and effects).
//
// Ours (personal settings, LPC.ini [Audio], the AUDIO page):
//   total            = LP2's (window active) x MASTER                          (hook 0x00575CF0)
//   SE, Env          = scene scale x EFFECTS (0 while LP2 mutes them)           (0x00832680 replaced: LP2's own
//   BGM              = scene scale x MUSIC; MENU MUSIC while our menu is up      setters, every sound update, LP2's
//   Voice, System,   = scene scale x VOICE (radio, cut-scene soundtracks)        option percentages are not used)
//   Event
//   per voice (0x0056FE80 replaced): an SE voice from a voice bank (\HM_VOICE\, \PL_VOICE\, \VS_VOICE\, \RV\ radio,
//   our LP1 radio lpc\voice\) uses SE's scene scale x VOICE (0 while LP2 mutes SE); an LP1 cut-scene soundtrack
//   (BGM stream from lpc\demo\) uses BGM's scene scale x VOICE. Everything else exactly as LP2.
// So LP1's radio, music, results theme and cut-scenes (lp1_voice / lp1_demo, all through sSound), the menu music
// (ui_music) follow the same rows; the menu videos have no sound (ui_titlevideo: mAudioEnable 0).
// MUTE WHEN UNFOCUSED off (default): LP2's background mute is skipped. Agents' game copies ([Dev] NoActivate=1) always
// keep it (they must stay silent for Chris) unless [Dev] AudioInBackground=1 (loopback tests; was lp1_voice.cpp's hook).
// Door evidence: LPC.log "audio: stats at 0x..." = struct VolStats below (read @0x...:f32 / u32).
#include "ui_internal.h"
#include "ui_custom.h"   // CustomMenuUp: the loadout screen / customize room is part of the menu (menu music)
#include "ui_volume.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>

std::string Lp1MissionStage();   // lp1\mission.cpp: "s104" while an LP1 stage's mission data is loaded (Sound 2026-11-24)

namespace ui {
namespace {

constexpr uintptr_t kSoundPtr = 0x018DE7F8;      // g_sSound (the sPlanet2Sound)
constexpr uintptr_t kInfoManager = 0x01852238;   // g_sInfoManager: +0x28 config change bits, +0x48 / +0x4C LP2's BGM / SE %
constexpr uintptr_t kApply = 0x00832680;         // sPlanet2Sound config volumes -> masters (__fastcall, plain RET)
constexpr uintptr_t kCatGain = 0x0056FE80;       // voice (EAX) -> total x category master (XMM0); clobbers ECX, XMM1
constexpr uintptr_t kSetTotal = 0x00575CF0;      // sSound::setTotalVolume (thiscall float level, int toDb), RET 8
constexpr uint32_t kTotal = 0x3CF08, kMasters = 0x3CF0C;
constexpr uint32_t kBase = 0x42AEC, kMute = 0x42B04;   // scene scales SE BGM Env Event System Voice; mute SE + Env
constexpr uint32_t kSeVoices = 0x20, kSeVoiceSize = 0x4E0, kSeVoiceN = 0x80;
constexpr uint32_t kStVoices = 0x27020, kStVoiceSize = 0x800, kStVoiceN = 8;
constexpr uint32_t kVoiceCat = 0x48, kSePackage = 0x4D0, kStRequest = 0x4E8;

using SetLevel_t = void(__fastcall*)(BYTE* snd, void* edx, float level, int toDb);  // thiscall, RET 8
const SetLevel_t SetSe = (SetLevel_t)0x00575D80, SetBgm = (SetLevel_t)0x00575E10, SetEnv = (SetLevel_t)0x00575EA0,
                 SetVoiceCat = (SetLevel_t)0x00575F30, SetSystem = (SetLevel_t)0x00575FC0, SetEvent = (SetLevel_t)0x00576050;
SetLevel_t oSetTotal;
using Apply_t = void(__fastcall*)(BYTE* snd);
Apply_t oApply;
void* oCatGain;

const wchar_t* const kKeys[VolCount] = {L"MasterVolume", L"MusicVolume", L"EffectsVolume", L"VoiceVolume", L"MenuMusicVolume"};
const char* const kNames[VolCount] = {"master", "music", "effects", "voice", "menu music"};
volatile int g_vol[VolCount] = {100, 100, 100, 100, 100};
volatile bool g_muteUnfocused;
bool g_keepBgMute;     // [Dev] NoActivate=1 (an agent's background copy): LP2's background mute always stays
bool g_neverBgMute;    // [Dev] AudioInBackground=1 (dev test aid): never muted in the background
bool g_active;
volatile bool g_ready;          // the per-voice values below are set
volatile float g_voiceSe;       // voice-bank SE voices: SE scene scale x VOICE (0 while LP2 mutes SE)
volatile float g_demoBgm;       // LP1 cut-scene soundtracks: BGM scene scale x VOICE
// Sound 2026-11-24: LP1 stages are mixed as loud as real LP1 where LP2 lets us. Measured with process loopback
// (work\tools\audio_gain.py: the same Ogg / wave fitted in 4 s windows; LP1k vs LP2v, s104 start / radio 40):
// LP1 plays BGM00002 at -3.1 dB of the file, ours at -10.9 dB; the radio line 6..8 dB under LP1's; the ambience
// bed ~12 dB under (our baked loop is also a power-preserving mix of LP1's 2-4 overlapping waves). LP2 caps a
// stream voice's gain at 1.9953 (+6 dB: +7 / +10 / +6 with a +6 dB STRQ level all measured -4.9 dB), so the music
// stays 1.8 dB under LP1. [Audio] Lp1StageGainDb (default 6) on every voice while an LP1 stage is up,
// Lp1AmbienceGainDb (default 6.3) on top for the ambience beds (lpc\<stage>\sound\SEQ_BGS_* packages).
volatile float g_lp1Gain = 1.f, g_lp1AmbGain = 1.f;
float g_lp1Db = 6.f, g_lp1AmbDb = 6.3f;

// What the door can read (address in LPC.log). Written by the game thread (Apply) and the sound thread (CatGain).
struct VolStats {
    uint32_t magic = 0x534C4F56;   // 'VOLS'
    int32_t vol[VolCount];         // the settings as applied
    float masters[6];              // what we set: SE BGM Env Voice System Event (before the total)
    float total;                   // sSound total after our hook (LP2's x MASTER)
    float voiceSe, demoBgm;
    uint32_t applyCalls, totalCalls;
    uint32_t gainCalls[3];         // CatGain: other / voice-bank SE / LP1 cut-scene stream
    float lastM[3];                // the category factor used last time per kind (before the total)
    uint32_t menu, mute, bgMuted;  // menu music up, LP2's SE mute, LP2 asked for the background mute
    int32_t lp2Bgm, lp2Se;         // LP2's own option percentages (not used; for the notes)
} g_stats;

int Clamp(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }

void ReadIni(bool log) {
    for (int k = 0; k < VolCount; k++) {
        int v = Clamp(IniInt(L"Audio", kKeys[k], 100));
        if (log && v != g_vol[k]) Log("audio: [Audio] %S %d -> %d", kKeys[k], g_vol[k], v);
        g_vol[k] = v;
    }
    bool m = IniInt(L"Audio", L"MuteWhenUnfocused", 1) != 0;
    if (log && m != g_muteUnfocused) Log("audio: [Audio] MuteWhenUnfocused %d -> %d", (int)g_muteUnfocused, (int)m);
    g_muteUnfocused = m;
    float d = (float)atof(IniStr(L"Audio", L"Lp1StageGainDb", "6").c_str()), da = (float)atof(IniStr(L"Audio", L"Lp1AmbienceGainDb", "6.3").c_str());
    if (log && (d != g_lp1Db || da != g_lp1AmbDb)) Log("audio: [Audio] Lp1StageGainDb %.1f, Lp1AmbienceGainDb %.1f", d, da);
    g_lp1Db = d; g_lp1AmbDb = da;
}

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

// ---------------------------------------------------------------- per voice (sound thread: no logging, SEH only)
bool PathOf(BYTE* res, char* p) {  // cResource path (+4, char[64]), lower case
    __try {
        if (!res) return false;
        const char* s = (const char*)(res + 4);
        int i = 0;
        for (; i < 64 && s[i]; i++) { char c = s[i]; p[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
        p[i] = 0;
        return i > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool VoiceBank(BYTE* v) {
    char p[68];
    if (!PathOf(*(BYTE**)(v + kSePackage), p)) return false;
    return strstr(p, "\\hm_voice\\") || strstr(p, "\\pl_voice\\") || strstr(p, "\\vs_voice\\") || strstr(p, "\\rv\\") ||
           !strncmp(p, "lpc\\voice\\", 10);
}
bool AmbienceBank(const char* p) {   // lpc\s104\sound\seq_bgs_1040 (lower case)
    return !strncmp(p, "lpc\\s", 5) && strstr(p, "\\sound\\seq_bgs") != nullptr;
}
bool DemoStream(BYTE* v) {
    char p[68];
    return PathOf(*(BYTE**)(v + kStRequest), p) && !strncmp(p, "lpc\\demo\\", 9);
}

extern "C" float __cdecl VolCatGain(BYTE* v) {
    BYTE* s = *(BYTE**)kSoundPtr;
    uint32_t cat = *(uint32_t*)(v + kVoiceCat);
    float total = *(float*)(s + kTotal);
    if (cat > 5) return total * 0.f;   // LP2: unknown category = 0
    float m = *(float*)(s + kMasters + 4 * cat);
    int kind = 0;
    float lp1 = g_lp1Gain;   // Sound 2026-11-24: 1 outside LP1 stages
    if (lp1 != 1.f && g_lp1AmbGain != 1.f) {
        uintptr_t off = (uintptr_t)(v - s);
        char p[68];
        if (off >= kSeVoices && off < kSeVoices + kSeVoiceN * kSeVoiceSize && (off - kSeVoices) % kSeVoiceSize == 0 &&
            PathOf(*(BYTE**)(v + kSePackage), p) && AmbienceBank(p))
            lp1 *= g_lp1AmbGain;
    }
    if (g_ready && (cat == 0 || cat == 1)) {
        uintptr_t off = (uintptr_t)(v - s);
        if (cat == 0 && off >= kSeVoices && off < kSeVoices + kSeVoiceN * kSeVoiceSize && (off - kSeVoices) % kSeVoiceSize == 0) {
            if (VoiceBank(v)) { m = g_voiceSe; kind = 1; }
        } else if (cat == 1 && off >= kStVoices && off < kStVoices + kStVoiceN * kStVoiceSize && (off - kStVoices) % kStVoiceSize == 0) {
            if (DemoStream(v)) { m = g_demoBgm; kind = 2; }
        }
    }
    g_stats.gainCalls[kind]++;
    g_stats.lastM[kind] = m;
    return total * m * lp1;
}

// LP2 calls it with the voice in EAX and takes the result from XMM0; it clobbers only ECX and XMM1, and its callers
// keep EDX (0x00570890 / 0x00571480 read the voice through EDX after it). Everything else is kept here.
__declspec(naked) void hkCatGain() {
    __asm {
        push ecx
        push edx
        push eax
        sub esp, 0x74
        movups [esp + 0x00], xmm1
        movups [esp + 0x10], xmm2
        movups [esp + 0x20], xmm3
        movups [esp + 0x30], xmm4
        movups [esp + 0x40], xmm5
        movups [esp + 0x50], xmm6
        movups [esp + 0x60], xmm7
        push eax
        call VolCatGain
        add esp, 4
        fstp dword ptr [esp + 0x70]
        movups xmm1, [esp + 0x00]
        movups xmm2, [esp + 0x10]
        movups xmm3, [esp + 0x20]
        movups xmm4, [esp + 0x30]
        movups xmm5, [esp + 0x40]
        movups xmm6, [esp + 0x50]
        movups xmm7, [esp + 0x60]
        movss xmm0, dword ptr [esp + 0x70]
        add esp, 0x74
        pop eax
        pop edx
        pop ecx
        ret
    }
}

// ---------------------------------------------------------------- per sound update (game thread)
bool MenuUp() {
    __try { return InTitle() || CustomMenuUp(); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void __fastcall hkApply(BYTE* snd) {
    BYTE* im = *(BYTE**)kInfoManager;
    if (im) {
        *(uint32_t*)(im + 0x28) &= ~0xC00u;   // what LP2's own apply consumes
        g_stats.lp2Bgm = *(int32_t*)(im + 0x48);
        g_stats.lp2Se = *(int32_t*)(im + 0x4C);
    }
    static double lastRead;
    double now = Now();
    if (now - lastRead > 0.5) { lastRead = now; ReadIni(true); }
    const float* base = (const float*)(snd + kBase);  // SE BGM Env Event System Voice
    bool mute = snd[kMute] != 0, menu = MenuUp();
    float music = g_vol[VolMusic] * 0.01f, fx = g_vol[VolEffects] * 0.01f, voice = g_vol[VolVoice] * 0.01f;
    float bgm = (menu ? g_vol[VolMenuMusic] : g_vol[VolMusic]) * 0.01f;
    (void)music;
    float m[6] = {mute ? 0.f : base[0] * fx, base[1] * bgm, mute ? 0.f : base[2] * fx, base[5] * voice, base[4] * voice, base[3] * voice};
    SetSe(snd, nullptr, m[0], 0);
    SetBgm(snd, nullptr, m[1], 0);
    SetEnv(snd, nullptr, m[2], 0);
    SetVoiceCat(snd, nullptr, m[3], 0);
    SetSystem(snd, nullptr, m[4], 0);
    SetEvent(snd, nullptr, m[5], 0);
    g_voiceSe = mute ? 0.f : base[0] * voice;
    bool lp1Stage = !menu && !Lp1MissionStage().empty();   // Sound 2026-11-24
    g_lp1Gain = lp1Stage ? powf(10.f, g_lp1Db / 20.f) : 1.f;
    g_lp1AmbGain = lp1Stage ? powf(10.f, g_lp1AmbDb / 20.f) : 1.f;
    static int lp1Logged = -1;
    if ((int)lp1Stage != lp1Logged) {
        lp1Logged = (int)lp1Stage;
        Log("audio: LP1 stage gain %s (%+.1f dB, ambience %+.1f dB on top)", lp1Stage ? "on" : "off", g_lp1Db, g_lp1AmbDb);
    }
    g_demoBgm = base[1] * voice;
    g_ready = true;
    for (int k = 0; k < 6; k++) g_stats.masters[k] = m[k];
    for (int k = 0; k < VolCount; k++) g_stats.vol[k] = g_vol[k];
    g_stats.voiceSe = g_voiceSe;
    g_stats.demoBgm = g_demoBgm;
    g_stats.menu = menu;
    g_stats.mute = mute;
    g_stats.applyCalls++;
    static int lastLogged[VolCount + 2] = {-1};
    int now2[VolCount + 2] = {g_vol[0], g_vol[1], g_vol[2], g_vol[3], g_vol[4], (int)menu, (int)mute};
    if (memcmp(now2, lastLogged, sizeof(now2))) {
        memcpy(lastLogged, now2, sizeof(now2));
        Log("audio: applied master %d%%, music %d%%, effects %d%%, voice %d%%, menu music %d%% (%s%s): SE %.2f BGM %.2f Env %.2f "
            "Voice %.2f System %.2f Event %.2f, voice banks %.2f, LP1 cut-scenes %.2f (LP2's own options BGM %d SE %d, not used)",
            g_vol[0], g_vol[1], g_vol[2], g_vol[3], g_vol[4], menu ? "menu" : "game", mute ? ", LP2 mutes SE" : "",
            m[0], m[1], m[2], m[3], m[4], m[5], (float)g_voiceSe, (float)g_demoBgm, g_stats.lp2Bgm, g_stats.lp2Se);
    }
}

void __fastcall hkSetTotal(BYTE* snd, void* edx, float level, int toDb) {
    bool bgMute = toDb == 0 && level <= 0.f;   // sPlanetMain: the window isn't active
    g_stats.bgMuted = bgMute;
    if (bgMute && (g_neverBgMute || (!g_muteUnfocused && !g_keepBgMute))) level = 1.f;
    oSetTotal(snd, edx, level, toDb);
    __try {
        float& t = *(float*)(snd + kTotal);
        t *= g_vol[VolMaster] * 0.01f;
        g_stats.total = t;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_stats.totalCalls++;
}

}  // namespace

// ---------------------------------------------------------------- API (ui_volume.h)
void VolumeInstall() {
    for (int k = 0; k < VolCount; k++)   // visible in LPC.ini
        if (IniStr(L"Audio", kKeys[k], "").empty()) IniWrite(L"Audio", kKeys[k], "100");
    if (IniStr(L"Audio", L"MuteWhenUnfocused", "").empty()) IniWrite(L"Audio", L"MuteWhenUnfocused", "1");   // default on (Chris 11-07: "mute when away")
    ReadIni(false);
    bool dev = IniInt(L"Dev", L"Enabled", 0) != 0;
    g_neverBgMute = dev && IniInt(L"Dev", L"AudioInBackground", 0) != 0;
    g_keepBgMute = IniInt(L"Dev", L"NoActivate", 0) != 0;
    bool a = HookCode((void*)kApply, (void*)hkApply, (void**)&oApply, "sPlanet2Sound config volumes 0x00832680 ([Audio] volumes)");
    bool b = a && HookCode((void*)kCatGain, (void*)hkCatGain, &oCatGain, "sSound voice category gain 0x0056FE80 ([Audio] VoiceVolume)");
    bool c = a && HookCode((void*)kSetTotal, (void*)hkSetTotal, (void**)&oSetTotal, "sSound total volume 0x00575CF0 ([Audio] MasterVolume, MuteWhenUnfocused)");
    g_active = a && b && c;
    Log("audio: volumes %s: master %d, music %d, effects %d, voice %d, menu music %d, mute when unfocused %d%s%s; stats at 0x%p",
        g_active ? "on" : "NOT ALL HOOKED", g_vol[0], g_vol[1], g_vol[2], g_vol[3], g_vol[4], (int)g_muteUnfocused,
        g_keepBgMute && !g_neverBgMute ? " (background copy: LP2's background mute kept)" : "",
        g_neverBgMute ? " ([Dev] AudioInBackground: never muted in the background)" : "", (void*)&g_stats);
}

int VolumeGet(int kind) { return kind >= 0 && kind < VolCount ? g_vol[kind] : 0; }

void VolumeStep(int kind, int d) {
    if (kind < 0 || kind >= VolCount) return;
    int v = Clamp((g_vol[kind] + (d < 0 ? -5 : 5)) / 5 * 5);
    g_vol[kind] = v;
    char b[16];
    sprintf_s(b, "%d", v);
    IniWrite(L"Audio", kKeys[kind], b);
    (void)kNames;
}

bool VolumeMuteUnfocused() { return g_muteUnfocused; }
void VolumeToggleMuteUnfocused() {
    g_muteUnfocused = !g_muteUnfocused;
    IniWrite(L"Audio", L"MuteWhenUnfocused", g_muteUnfocused ? "1" : "0");
}
bool VolumeActive() { return g_active; }

}  // namespace ui
