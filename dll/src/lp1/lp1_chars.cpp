// LP1 characters on LP2 humans (Kin, 2026-11-02). Notes: notes\lp1-characters.md. Converter: work\lp1-port\lp1_char.py.
//
// The LP1 models themselves need no code: lp1_char.py converts them into LP2 custom-part models (hd/bd/bk/lg) and
// writes lpc\char\redirect_lp1_chars.txt, which swaps LP2's story parts (model\hm\hm26\<slot>26xx) for them when it
// is loaded as an LP1 table (LPC.ini [LP1Test] ExtraRedirect=...;lpc\char\redirect_lp1_chars.txt).
//
// What this file adds: (1) LP1 base maps on our part models (hkMatSetup below; always installed, inert unless a part
// model comes from lpc\char\), and (2) one consistent model set per human. LP2's story party in aArea_1_08 (which every LP1 stage
// borrows) mixes parts on purpose: player 0 wears hm26 2600 on all four slots, partner 1 wears 2602, partners 2 and
// 3 wear 2600's head / backpack with 2602's body / legs (storyCharacterPartCode 0x00F88A30, table per episode). With
// the parts redirected per model path, partners 2 and 3 would come out as half Wayne, half squad soldier.
//
// [LP1Test] Characters=1 (default 0): while an LP1 stage table is loaded (Lp1TablesLoaded), the story part code is
// replaced by one code per player for all four slots:
//   CharPlayer=0x26          player 0 -> hm26 2600 (redirected to lpc\char\wayne)
//   CharPartners=0x10026,0x20026,0x10026   players 1..3 -> 2601 (lpc\char\hm46 squad soldier), 2602 (hm44 officer), 2601
//   CharOverOwn=1            (default 1) also when the CHARACTERS host rule is "Own soldiers" (sGameManager +0x50870
//                            bit 3): the area start then takes your soldier's codes from getPresetPartCode instead,
//                            and in LP1 stages you are Wayne anyway. 0 = your own soldier stays yourself in LP1 stages.
// A code is LP2's part code: byte 0 model (0x26 = hm26), byte 1 colour, byte 2 sub-style (00 / 01 / 02 = 2600 /
// 2601 / 2602), byte 3 family. 0 = keep LP2's code for that player. LP2 loads the part archives for whatever codes the
// players have (CustomParts\<slot>26xx.arc), so any story code whose parts are redirected works.
//
// storyCharacterPartCode: uint32 __cdecl (int episode, int area, int player, int slot), plain RET (checked: every
// exit is `add esp,0x40; ret`). Callers: the area start's party set-up (uEventModel::vfunc_343 0x008CC550, 4 calls),
// the lobby record builder (buildLocalPersonalInfo 0x008202E0), the cutscene cast (FUN_00E7C090) and menu code.
// getPresetPartCode 0x0081F600: uint32 __thiscall (sGameManager*, u8 slot), RET 4 (both exits `ret 4`): the saved
// look's code | 0x20. With the own-soldier bit, your record's four codes come from it through buildLocalPersonalInfo
// 0x008202E0 (the 0x7C personal record; seen in the direct start: no story call for player 0), and FUN_00828CA0
// (setupSessionPlayers' record fill: story codes unless sGameManager +0x256 / +0x257) and uEventModel::vfunc_343
// also call it. We change only what it returns to those three (return address inside their bodies), never for the
// customize screens. In co-op every player builds their own personal info, so each one is Wayne in LP1 stages.
// NOT VERIFIED: the door's `direct 1 8` start never calls getPresetPartCode (checked with a call log, 2026-11-02),
// so this path only runs from the menus' campaign start; with the own-soldier bit the direct start keeps whatever
// codes your record already has.
// Only return values change, only while an LP1 table is loaded.
#include "../lpc.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <intrin.h>
#include <string>

namespace {

using StoryCode_t = uint32_t(__cdecl*)(int episode, int area, int player, int slot);
using PresetCode_t = uint32_t(__fastcall*)(void* gm, void* edx, int slot);   // __thiscall, RET 4
StoryCode_t oStoryCode;
PresetCode_t oPresetCode;
bool g_on, g_overOwn = false;   // lead 2026-11-02: CharOverOwn default 0 (Chris: "Own soldiers" keeps your soldier)
uint32_t g_code[4] = {0x26, 0x10026, 0x20026, 0x10026};
volatile LONG g_logged, g_loggedOwn;
constexpr uintptr_t kPartySetup = 0x008CC550, kPartySetupEnd = 0x008CC550 + 1989;   // uEventModel::vfunc_343
constexpr uintptr_t kSessionCodes = 0x00828CA0, kSessionCodesEnd = 0x00828CA0 + 736;  // setupSessionPlayers' record fill
constexpr uintptr_t kPersonal = 0x008202E0, kPersonalEnd = 0x008202E0 + 1670;     // buildLocalPersonalInfo (your record)

uint32_t __cdecl hkStoryCode(int episode, int area, int player, int slot) {
    uint32_t code = oStoryCode(episode, area, player, slot);
    if (!g_on || !Lp1TablesLoaded()) return code;
    uint32_t want = g_code[player & 3];
    if (!want) return code;
    if (InterlockedIncrement(&g_logged) <= 16)
        Log("lp1 chars: story part code ep %d area %d player %d slot %d: %08X -> %08X", episode & 0xFF, area, player,
            slot, code, want);
    return want;
}

uint32_t __fastcall hkPresetCode(void* gm, void* edx, int slot) {
    uint32_t code = oPresetCode(gm, edx, slot);
    uintptr_t ret = (uintptr_t)_ReturnAddress();
    bool ours = (ret >= kPartySetup && ret < kPartySetupEnd) || (ret >= kSessionCodes && ret < kSessionCodesEnd) ||
                (ret >= kPersonal && ret < kPersonalEnd);    if (!g_on || !g_overOwn || !g_code[0] || !ours || !Lp1TablesLoaded())
        return code;
    if (InterlockedIncrement(&g_loggedOwn) <= 8)
        Log("lp1 chars: own soldier's part code slot %d: %08X -> %08X (LP1 stage, CharOverOwn=1)", slot & 0xFF, code,
            g_code[0]);
    return g_code[0];
}

// The part's colour texture. cCustomParts loads <slot><code>_BM-00_<colour letter> for every part (uCustomModel
// +0xB58) and uCustomModel::vfunc_24 0x00F5D440 (thiscall (cMaterial*), RET 4; called once per material while the
// model's materials are built) sets it as the BaseMap of EVERY material (cMaterial BaseMap setter 0x00544580), then
// sets mAlphaRef from +0xB78 flags 0x1000 / 0x2000. LP2's parts have one texture set each, so that is their colour
// pick; an LP1 model has several texture sets per part and would be drawn with LP2's story texture on LP1's UVs.
// For our models (model resource +0xE0, path at resource +0x04, starting "lpc\char\") the colour texture is hidden
// for the call, so each material keeps its own LP1 base map; the alpha-ref part still runs.
using MatSetup_t = void(__fastcall*)(void* self, void* edx, void* material);
MatSetup_t oMatSetup;
volatile LONG g_loggedMat;

bool OurModel(BYTE* customModel) {
    __try {
        BYTE* res = *(BYTE**)(customModel + 0xE0);
        return res && _strnicmp((const char*)(res + 4), "lpc\\char\\", 9) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void __fastcall hkMatSetup(void* self, void* edx, void* material) {
    BYTE* s = (BYTE*)self;
    if (!OurModel(s)) {
        oMatSetup(self, edx, material);
        return;
    }
    void* colour = *(void**)(s + 0xB58);
    *(void**)(s + 0xB58) = nullptr;
    oMatSetup(self, edx, material);
    *(void**)(s + 0xB58) = colour;
    if (InterlockedIncrement(&g_loggedMat) <= 4)
        Log("lp1 chars: kept the LP1 base maps of %s (part colour texture not applied)", (const char*)(*(BYTE**)(s + 0xE0) + 4));
}

uint32_t ReadCode(const std::wstring& ini, const wchar_t* key, uint32_t def) {
    wchar_t buf[64];
    GetPrivateProfileStringW(L"LP1Test", key, L"", buf, 64, ini.c_str());
    if (!buf[0]) return def;
    return (uint32_t)wcstoul(buf, nullptr, 0);
}

}  // namespace

void Lp1CharsInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    // Always: inert unless a custom part's model is one of ours (lpc\char\...), i.e. the chars table is loaded.
    HookCode((void*)0x00F5D440, (void*)hkMatSetup, (void**)&oMatSetup, "uCustomModel::vfunc_24 0x00F5D440");
    // lead 2026-11-02 (Chris): no separate switch: the CHARACTERS host rule ([Rules] Characters, Modifiers panel) decides.
    // "Story characters": the start uses the story part codes for you too (ui_game.cpp: start option character 0), so
    // you are Wayne and the partners LP1's squad. "Own soldiers": you keep your own soldier (getPresetPartCode is left
    // alone); the AI partners still take story codes, so they are LP1's squad. [LP1Test] Characters=0 is a dev kill
    // switch only; CharOverOwn=1 (dev) makes you Wayne even with own soldiers.
    g_on = GetPrivateProfileIntW(L"LP1Test", L"Characters", 1, ini.c_str()) != 0;
    if (!g_on) return;
    g_overOwn = GetPrivateProfileIntW(L"LP1Test", L"CharOverOwn", 0, ini.c_str()) != 0;
    g_code[0] = ReadCode(ini, L"CharPlayer", g_code[0]);
    wchar_t buf[256];
    GetPrivateProfileStringW(L"LP1Test", L"CharPartners", L"", buf, 256, ini.c_str());
    if (buf[0]) {
        wchar_t* p = buf;
        for (int i = 1; i < 4 && *p; i++) {
            g_code[i] = (uint32_t)wcstoul(p, &p, 0);
            while (*p == L',' || *p == L' ') p++;
        }
    }
    Log("lp1 chars: on, LP1-stage part codes %08X %08X %08X %08X, over own soldier %d", g_code[0], g_code[1], g_code[2],
        g_code[3], (int)g_overOwn);
    HookCode((void*)0x00F88A30, (void*)hkStoryCode, (void**)&oStoryCode, "storyCharacterPartCode 0x00F88A30");
    if (g_overOwn)
        HookCode((void*)0x0081F600, (void*)hkPresetCode, (void**)&oPresetCode, "getPresetPartCode 0x0081F600");
}

// lead 2026-11-02: Kin's tables (lpc\char\) go after every LP1 table set, as [LP1Test] ExtraRedirect would, without
// an ini line: lp1_redirect.cpp appends what this returns ("" when off or not generated: lp1_char.py build).
std::string Lp1CharsTables() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    if (!GetPrivateProfileIntW(L"LP1Test", L"Characters", 1, ini.c_str())) return "";
    std::string out;
    for (const char* t : {"lpc\\char\\redirect_lp1_chars.txt", "lpc\\char\\redirect_lp1_npcs.txt"}) {
        std::wstring w(t, t + strlen(t));
        if (GetFileAttributesW((g_gameDir + L"\\nativePC\\" + w).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        out += (out.empty() ? "" : ";") + std::string(t);
    }
    return out;
}
