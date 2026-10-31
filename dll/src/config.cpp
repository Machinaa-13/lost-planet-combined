// LPC.ini in the game folder. Written with defaults on first start.
#include "lpc.h"
#include <cstdlib>

Config g_cfg;
std::wstring g_gameDir;

static const char kDefaultIni[] =
    "; Lost Planet Combined settings\r\n"
    "[General]\r\n"
    "; English, Japanese, German, French, Spanish, Italian, Korean, ChineseTraditional, ChineseHK, Portuguese,\r\n"
    "; Russian, Polish, Dutch, Finnish, Swedish, Danish, Norwegian, Czech, Hungarian, Slovak, or Auto (game decides)\r\n"
    "Language=English\r\n"
    "; 1 = go straight from start-up to the title screen (no logos / caution screen), 0 = show them\r\n"
    "SkipIntros=1\r\n"
    "\r\n"
    "[Display]\r\n"
    "; Borderless (borderless window at desktop size), Windowed, Fullscreen (the game's own exclusive mode)\r\n"
    "Mode=Borderless\r\n"
    "; Desktop, Game (use the game's Config.ini), or WIDTHxHEIGHT e.g. 2560x1440\r\n"
    "Resolution=Desktop\r\n"
    "\r\n"
    "[Camera]\r\n"
    "; Field of view on foot, in the game's units (the log shows the game default). 0 = game default\r\n"
    "FOV=0\r\n"
    "; Vital Suit FOV: reserved, not applied yet\r\n"
    "FOVVehicle=0\r\n";

static std::string Get(const wchar_t* ini, const char* sec, const char* key, const char* def) {
    char buf[256];
    std::wstring wsec(sec, sec + strlen(sec)), wkey(key, key + strlen(key)), wdef(def, def + strlen(def));
    wchar_t wbuf[256];
    GetPrivateProfileStringW(wsec.c_str(), wkey.c_str(), wdef.c_str(), wbuf, 256, ini);
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf), nullptr, nullptr);
    return buf;
}

void ConfigLoad() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w;
            WriteFile(h, kDefaultIni, sizeof(kDefaultIni) - 1, &w, nullptr);
            CloseHandle(h);
            Log("wrote default LPC.ini");
        }
    }
    g_cfg.language = Get(ini.c_str(), "General", "Language", "English");
    std::string mode = Get(ini.c_str(), "Display", "Mode", "Borderless");
    g_cfg.mode = !_stricmp(mode.c_str(), "Windowed") ? DisplayMode::Windowed
               : !_stricmp(mode.c_str(), "Fullscreen") ? DisplayMode::Fullscreen : DisplayMode::Borderless;
    std::string res = Get(ini.c_str(), "Display", "Resolution", "Desktop");
    if (!_stricmp(res.c_str(), "Game")) g_cfg.resGame = true;
    else if (_stricmp(res.c_str(), "Desktop")) {
        int w = 0, h = 0;
        if (sscanf_s(res.c_str(), "%dx%d", &w, &h) == 2 && w >= 640 && h >= 360) { g_cfg.resW = w; g_cfg.resH = h; }
        else Log("LPC.ini: bad Resolution '%s', using Desktop", res.c_str());
    }
    g_cfg.fov = (float)atof(Get(ini.c_str(), "Camera", "FOV", "0").c_str());
    g_cfg.fovVehicle = (float)atof(Get(ini.c_str(), "Camera", "FOVVehicle", "0").c_str());
    static const char* modes[] = {"Borderless", "Windowed", "Fullscreen"};
    Log("config: Language=%s Mode=%s Resolution=%s FOV=%.2f", g_cfg.language.c_str(), modes[(int)g_cfg.mode],
        g_cfg.resGame ? "Game" : g_cfg.resW ? res.c_str() : "Desktop", g_cfg.fov);
}
