// Language. The game decides it in one place: sPlanetMain init (0x0084DAC0) calls 0x0084D900(-1), which reads
// "Language" (an LCID string such as "1033") from HKCU, then HKLM, \SOFTWARE\CAPCOM\LOSTPLANET 2 and returns its
// index in the table at 0x01748F00. With no registry value (a copied install never ran Steam's install script)
// and argument -1, it returns 0xB = Russian. The result lands in sPlanetMain::mUserLanguage (+0x14814).
// We replace the decision with LPC.ini [General] Language; "Auto" keeps the game's own logic.
#include "lpc.h"

// index = position in the game's LCID table at 0x01748F00
static const struct { const char* name; int index; int lcid; } kLangs[] = {
    {"English", 1, 1033}, {"Japanese", 2, 1041}, {"German", 3, 1031}, {"French", 4, 1036}, {"Spanish", 5, 1034},
    {"Italian", 6, 1040}, {"Korean", 7, 1042}, {"ChineseTraditional", 8, 1028}, {"ChineseHK", 9, 3076},
    {"Portuguese", 10, 2070}, {"Russian", 11, 1049}, {"Polish", 12, 1045}, {"Dutch", 13, 1043}, {"Finnish", 14, 1035},
    {"Swedish", 15, 1053}, {"Danish", 16, 1030}, {"Norwegian", 17, 1044}, {"Czech", 18, 1029}, {"Hungarian", 19, 1038},
    {"Slovak", 20, 1051},
};

static const char* NameOf(int idx) {
    for (auto& l : kLangs) if (l.index == idx) return l.name;
    return "?";
}

// __thiscall int sPlanetMain::decideLanguage(int hint): ecx = sPlanetMain, callee pops the argument.
// Hooked as __fastcall with a dummy edx, which has the same stack cleanup.
using DecideLanguage_t = int(__fastcall*)(void* self, void* edx, int hint);
static DecideLanguage_t oDecideLanguage;
static int g_forced = -1;

static int __fastcall hkDecideLanguage(void* self, void* edx, int arg) {
    int game = oDecideLanguage(self, edx, arg);
    int r = g_forced >= 0 ? g_forced : game;
    Log("language: game decided %d (%s), using %d (%s)", game, NameOf(game), r, NameOf(r));
    return r;
}

void LanguageInstall() {
    if (!_stricmp(g_cfg.language.c_str(), "Auto")) { Log("language: Auto (game decides)"); }
    else {
        for (auto& l : kLangs) if (!_stricmp(l.name, g_cfg.language.c_str())) g_forced = l.index;
        if (g_forced < 0) { Log("LPC.ini: unknown Language '%s', using English", g_cfg.language.c_str()); g_forced = 1; }
    }
    HookCode((void*)0x0084D900, (void*)hkDecideLanguage, (void**)&oDecideLanguage, "language decision 0x0084D900");
}

// sPlanetMain is at g_sMain (0x018D08AC); sApp at g_sApp (0x018D0CC0)
void LogGameState() {
    __try {
        auto main = *(BYTE**)0x018D08AC;
        auto app = *(BYTE**)0x018D0CC0;
        if (main) {
            int ul = *(int*)(main + 0x14814);
            Log("state: sPlanetMain::mUserLanguage=%d (%s) mUserGameRegion=%d mUserCountry=%d", ul, NameOf(ul),
                *(int*)(main + 0x14818), *(int*)(main + 0x1481C));
        }
        if (app) Log("state: sApp::mLanguage=%d", *(int*)(app + 0x259C));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("state: could not read game state");
    }
}
