// Quick start: from the title screen straight into a playable area, offline, cutscenes skipped.
//
// How: a key script fed into the game's own DirectInput keyboard reads (QuickStartKeyboard, called from the
// overlay's GetDeviceState hook for the keyboard device), so the game runs its normal menu flow:
//   aTitle (START) -> aGuide (save prompt: BACK = no save, brightness) -> aMainMenu (Campaign) -> aCampaign
//   (Connection Type: Offline, Create Game) -> aCampaignLobby (Start Game, "Begin the Mission?" Yes)
//   -> sPlanetArea::requestArea(episode, chapter) -> opening cutscenes (aArea_OP_* / aEvent) -> aArea_1_08.
// The default script is the one job 05's test runs used (work\scratch\runclear.ps1), with the same timings.
// Keys only reach the game: nothing goes through the Windows message queue, so another focused window never
// gets them, and the game reads no keyboard while it is in the background (the script clock pauses then).
//
// Guards: the script stops at once on any scene outside the menu path (so it can never wander into PC SETTINGS,
// options, versus or the LP2 save/load screens), if you press a key yourself (F-keys, Alt, Tab and Windows keys
// excepted), if the overlay is opened (it pauses), and if no area is reached within 150 s. Every step is logged.
//
// Why keys and not a direct call (option A): the menus are Flash screens (uIdTitle, uIdCampaign, uIdCampaignLobby)
// whose ActionScript callbacks do the session set-up (offline network mode, game mode, rule, episode/chapter,
// difficulty, AI partners) before the scene state machines read the result fields; aCampaignLobby::vfunc_07
// (0x0089CD80) only then calls requestArea(g_sGameManager mEpisodeNo, mAreaNo). Calling requestArea from the
// title skips that set-up. See notes\quick-start.md for the direct path and what is still unknown.
#include "quickstart.h"
#include "../lpc.h"
#include "imgui.h"
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace {

enum class Phase { Off, Script, Reach, Done, Stopped };
struct Step {
    enum Kind { Key, Wait, Scene } kind;
    BYTE dik = 0;
    float secs = 0.f;
    std::string scene;
};

const char kDefaultScript[] =
    "@aTitle, WAIT 4, RETURN 4.5, BACK 3.5, RETURN 3.5, RETURN 3, RETURN 4.5, RETURN 4, RETURN 3.5, UP 2.5, RETURN 2";

CRITICAL_SECTION g_lock;
Phase g_phase = Phase::Off;
std::vector<Step> g_script;
size_t g_step;
double g_stepStart, g_nextAt, g_pressUntil, g_lastTick, g_phaseStart, g_sceneSince, g_skipNext, g_escAt;
BYTE g_pressDik;
std::string g_scene;
BYTE g_realPrev[256];
bool g_skipCutscenes, g_onLaunch;
char g_status[160] = "off";
volatile LONG g_startRequest, g_stopRequest;  // overlay -> game thread

std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }

double Now() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

void SetStatus(const char* fmt, ...) {
    char buf[160];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    EnterCriticalSection(&g_lock);
    strcpy_s(g_status, buf);
    LeaveCriticalSection(&g_lock);
}

struct KeyName { const char* name; BYTE dik; };
const KeyName kKeys[] = {
    {"RETURN", 0x1C}, {"ENTER", 0x1C}, {"BACK", 0x0E}, {"BACKSPACE", 0x0E}, {"ESCAPE", 0x01}, {"ESC", 0x01},
    {"UP", 0xC8}, {"DOWN", 0xD0}, {"LEFT", 0xCB}, {"RIGHT", 0xCD}, {"SPACE", 0x39}, {"TAB", 0x0F},
    {"Q", 0x10}, {"W", 0x11}, {"E", 0x12}, {"R", 0x13}, {"T", 0x14}, {"Y", 0x15}, {"U", 0x16}, {"I", 0x17},
    {"O", 0x18}, {"P", 0x19}, {"A", 0x1E}, {"S", 0x1F}, {"D", 0x20}, {"F", 0x21}, {"G", 0x22}, {"H", 0x23},
    {"J", 0x24}, {"K", 0x25}, {"L", 0x26}, {"Z", 0x2C}, {"X", 0x2D}, {"C", 0x2E}, {"V", 0x2F}, {"B", 0x30},
    {"N", 0x31}, {"M", 0x32},
};

std::string Trim(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

bool Parse(const std::string& text, std::vector<Step>* out) {
    out->clear();
    size_t p = 0;
    while (p <= text.size()) {
        size_t c = text.find(',', p);
        std::string tok = Trim(text.substr(p, c == std::string::npos ? std::string::npos : c - p));
        p = c == std::string::npos ? text.size() + 1 : c + 1;
        if (tok.empty()) continue;
        Step s{};
        if (tok[0] == '@') {
            s.kind = Step::Scene;
            s.scene = Trim(tok.substr(1));
        } else {
            size_t sp = tok.find(' ');
            std::string name = tok.substr(0, sp);
            s.secs = sp == std::string::npos ? 1.f : (float)atof(tok.c_str() + sp);
            if (!_stricmp(name.c_str(), "WAIT")) {
                s.kind = Step::Wait;
            } else {
                s.kind = Step::Key;
                for (auto& k : kKeys) if (!_stricmp(name.c_str(), k.name)) s.dik = k.dik;
                if (!s.dik) { Log("quickstart: unknown key '%s' in QuickStartKeys", name.c_str()); return false; }
            }
        }
        out->push_back(s);
    }
    return !out->empty();
}

bool IsArea(const std::string& s) { return s.rfind("aArea_", 0) == 0 && s.rfind("aArea_OP", 0) != 0; }
bool IsCutscene(const std::string& s) { return s == "aEvent" || s.rfind("aArea_OP", 0) == 0; }
bool OnMenuPath(const std::string& s) {
    static const char* ok[] = {"aTitle", "aGuide", "aColorBar", "aMainMenu", "aCampaign", "aCampaignLobby", "aCampaignLobbySplit",
                               "aCampaignResult", "aEvent",  // OP -> aCampaignResult -> aArea_1_08 on a new game
                               "(start-up)", "aInit", "aPowerOn", "aLogo"};
    for (auto* o : ok) if (s == o) return true;
    return s.rfind("aArea_", 0) == 0;
}

void Stop(const char* why) {
    g_phase = Phase::Stopped;
    g_pressUntil = 0;
    Log("quickstart: stopped: %s (scene %s, step %u)", why, g_scene.c_str(), (unsigned)g_step);
    SetStatus("stopped: %s", why);
}

void Begin(double now) {
    std::wstring ini = Ini();
    wchar_t w[512];
    GetPrivateProfileStringW(L"Dev", L"QuickStartKeys", L"", w, 512, ini.c_str());
    char a[512];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    std::string text = a[0] ? a : kDefaultScript;
    if (!Parse(text, &g_script)) { Stop("bad QuickStartKeys"); return; }
    g_phase = Phase::Script;
    g_step = 0;
    g_stepStart = g_phaseStart = now;
    g_nextAt = 0;
    Log("quickstart: started, %u steps: %s", (unsigned)g_script.size(), text.c_str());
    SetStatus("running: waiting for the title screen");
}

void Press(BYTE dik, double now) {
    g_pressDik = dik;
    g_pressUntil = now + 0.12;  // the game polls once per frame; held for several frames like a real tap
}

// cutscene skip: Escape opens the skip prompt, Enter confirms (what Chris does by hand)
void SkipCutscene(double now) {
    if (!IsCutscene(g_scene) || now - g_sceneSince < 2.5) return;
    if (g_escAt && now >= g_escAt) {
        Press(0x1C, now);
        g_escAt = 0;
        Log("quickstart: cutscene skip: Enter in %s", g_scene.c_str());
        return;
    }
    if (!g_escAt && now >= g_skipNext && now >= g_pressUntil) {
        Press(0x01, now);
        g_escAt = now + 1.5;
        g_skipNext = now + 5.0;
        Log("quickstart: cutscene skip: Escape in %s", g_scene.c_str());
    }
}

void RunScript(double now) {
    while (g_step < g_script.size()) {
        Step& s = g_script[g_step];
        if (s.kind == Step::Scene) {
            if (g_scene != s.scene) {
                if (now - g_stepStart > 30.0) Stop("expected scene did not come");
                return;
            }
        } else if (!g_nextAt) {
            if (s.kind == Step::Key) {
                Press(s.dik, now);
                Log("quickstart: step %u: key 0x%02X in %s, then %.1f s", (unsigned)g_step, s.dik, g_scene.c_str(), s.secs);
            }
            g_nextAt = now + s.secs;
            SetStatus("running: step %u of %u (%s)", (unsigned)g_step + 1, (unsigned)g_script.size(), g_scene.c_str());
            return;
        } else if (now < g_nextAt) {
            return;
        }
        g_step++;
        g_stepStart = now;
        g_nextAt = 0;
    }
    g_phase = Phase::Reach;
    g_phaseStart = now;
    g_skipNext = 0;
    Log("quickstart: menu script done, waiting for a playable area");
    SetStatus("running: loading / skipping cutscenes");
}

}  // namespace

bool QuickStartActive() { return g_phase == Phase::Script || g_phase == Phase::Reach; }

void QuickStartKeyboard(BYTE* keys, DWORD size) {
    if (!keys || size < 256) return;
    double now = Now();
    // pause the clock across gaps (game in the background, loading hitches), so waits are real foreground time
    double gap = g_lastTick ? now - g_lastTick : 0.0;
    g_lastTick = now;
    if (gap > 0.25) {
        double shift = gap - 1.0 / 60.0;
        g_stepStart += shift; g_phaseStart += shift; g_sceneSince += shift;
        if (g_nextAt) g_nextAt += shift;
        if (g_skipNext) g_skipNext += shift;
        if (g_escAt) g_escAt += shift;
        g_pressUntil = 0;
    }
    std::string scene = CurrentScene();
    if (scene != g_scene) { g_scene = scene; g_sceneSince = now; g_escAt = 0; }

    if (InterlockedExchange(&g_stopRequest, 0) && QuickStartActive()) Stop("stopped from the overlay");
    if (InterlockedExchange(&g_startRequest, 0) && !QuickStartActive()) Begin(now);

    bool active = QuickStartActive();
    if (OverlayOpen()) {  // the overlay owns the keyboard: pause, don't count its keys as "you took over"
        memcpy(g_realPrev, keys, 256);
        if (active) SetStatus("paused: close the overlay (F1) to continue");
        return;
    }
    if (active) {
        for (int i = 0; i < 256; i++) {
            bool down = (keys[i] & 0x80) != 0, was = (g_realPrev[i] & 0x80) != 0;
            bool ignored = (i >= 0x3B && i <= 0x44) || i == 0x57 || i == 0x58 ||  // F1..F12
                           i == 0x38 || i == 0xB8 || i == 0x0F || i == 0xDB || i == 0xDC;  // Alt, Tab, Win
            if (down && !was && !ignored) { Stop("you pressed a key"); break; }
        }
    }
    memcpy(g_realPrev, keys, 256);

    if (g_phase == Phase::Script || g_phase == Phase::Reach) {
        if (!OnMenuPath(g_scene)) Stop("left the menu path");
    }
    if (g_phase == Phase::Script) RunScript(now);
    if (g_phase == Phase::Reach) {
        SkipCutscene(now);
        if (IsArea(g_scene) && now - g_sceneSince > 4.0) {
            g_phase = Phase::Done;
            Log("quickstart: in %s after %.0f s", g_scene.c_str(), now - g_phaseStart);
            SetStatus("done: in %s", g_scene.c_str());
        } else if (now - g_phaseStart > 150.0) {
            Stop("no playable area within 150 s");
        }
    } else if (g_skipCutscenes) {
        SkipCutscene(now);
    }
    if (now < g_pressUntil) keys[g_pressDik] = 0x80;
}

static void Restart(const wchar_t* redirect) {
    std::wstring ini = Ini();
    if (redirect) WritePrivateProfileStringW(L"LP1Test", L"Redirect", redirect, ini.c_str());
    WritePrivateProfileStringW(L"Dev", L"QuickStartOnce", L"1", ini.c_str());
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    // relaunch after this process is gone (a second running copy would fight over the window and devices)
    std::wstring cmd = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & start \"\" \"" + std::wstring(exe) + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, g_gameDir.c_str(), &si, &pi)) {
        Log("quickstart: restart failed (%lu)", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Log("quickstart: restarting into the level (table %ls)", redirect ? redirect : L"unchanged");
    TerminateProcess(GetCurrentProcess(), 0);
}

void QuickStartInstall() {
    InitializeCriticalSection(&g_lock);
    std::wstring ini = Ini();
    g_onLaunch = GetPrivateProfileIntW(L"Dev", L"QuickStart", 0, ini.c_str()) != 0;
    bool once = GetPrivateProfileIntW(L"Dev", L"QuickStartOnce", 0, ini.c_str()) != 0;
    g_skipCutscenes = GetPrivateProfileIntW(L"Dev", L"SkipCutscenes", 0, ini.c_str()) != 0;
    if (once) WritePrivateProfileStringW(L"Dev", L"QuickStartOnce", L"0", ini.c_str());  // one shot, even if we crash
    if (g_onLaunch || once) InterlockedExchange(&g_startRequest, 1);
    Log("quickstart: %s, SkipCutscenes=%d", g_onLaunch ? "on (QuickStart=1)" : once ? "this launch (QuickStartOnce)" : "off",
        g_skipCutscenes);
    if (g_onLaunch || once) SetStatus("armed: starts at the title screen");
}

void QuickStartPanel() {
    ImGui::SeparatorText("Quick start");
    char st[160];
    EnterCriticalSection(&g_lock);
    strcpy_s(st, g_status);
    LeaveCriticalSection(&g_lock);
    ImGui::TextWrapped("Status: %s", st);
    std::wstring ini = Ini();
    if (ImGui::Checkbox("Quick start on every launch", &g_onLaunch))
        WritePrivateProfileStringW(L"Dev", L"QuickStart", g_onLaunch ? L"1" : L"0", ini.c_str());
    if (ImGui::Checkbox("Skip cutscenes (always)", &g_skipCutscenes))
        WritePrivateProfileStringW(L"Dev", L"SkipCutscenes", g_skipCutscenes ? L"1" : L"0", ini.c_str());
    bool atTitle = strcmp(CurrentScene(), "aTitle") == 0;
    if (ImGui::Button(atTitle ? "Go from the title" : "Go (on the title screen only)") && atTitle)
        InterlockedExchange(&g_startRequest, 1);
    ImGui::SameLine();
    if (QuickStartActive() && ImGui::Button("Stop")) InterlockedExchange(&g_stopRequest, 1);

    // stage picker: readable names for the playable stages; raw test tables only behind "Show test tables".
    // Every LP1 stage borrows the prologue area (LPC.ini [LP1Test] RedirectScene=aArea_1_08).
    struct Stage { std::string label, file, what; };
    static const Stage kKnown[] = {
        {"LP2  -  Prologue (no LP1 content)", "", "LP2's own first mission, unchanged."},
        {"LP1  -  Mission 5, part 1  -  Snowfield (s211)", "redirect_env_full_s211.txt",
         "Open snowfield with LP1's sky. Walk, scenery, grenades, partner, LP1 fog and light."},
        {"LP1  -  Mission 5, part 2  -  Ice caves (s112)", "redirect_env_full.txt",
         "The ice caves from the first LP1 test. Walk, scenery, grenades, partner, LP1 fog and light."},
        {"LP1  -  Mission 5, part 3  -  Ice cave (s113)", "redirect_env_full_s113.txt",
         "Second ice cave. Walk, scenery, grenades, partner, LP1 fog and light."},
    };
    static std::vector<Stage> stages;
    static std::vector<std::string> allFiles;
    static bool showTests = false, built = false, lastShowTests = false;
    static int pick = -1;
    char dir[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, (g_gameDir + L"\\nativePC\\lpc\\").c_str(), -1, dir, MAX_PATH, nullptr, nullptr);
    if (!built || showTests != lastShowTests) {
        stages.clear();
        allFiles.clear();
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((std::string(dir) + "redirect_*.txt").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do allFiles.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        auto exists = [&](const std::string& f) {
            for (auto& a : allFiles) if (!_stricmp(a.c_str(), f.c_str())) return true;
            return false;
        };
        // nativePC\lpc\stages.txt (written by the LP1 converters): "label <TAB> table file <TAB> description" per line,
        // in campaign order; an empty table file = plain LP2. Without it, the built-in list below is used.
        std::vector<Stage> listed;
        if (FILE* f = fopen((std::string(dir) + "stages.txt").c_str(), "rb")) {
            char line[1024];
            while (fgets(line, sizeof(line), f)) {
                std::string s(line);
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                if (s.empty() || s[0] == '#') continue;
                size_t t1 = s.find('\t'), t2 = t1 == std::string::npos ? t1 : s.find('\t', t1 + 1);
                Stage st;
                st.label = s.substr(0, t1);
                st.file = t1 == std::string::npos ? "" : s.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1);
                st.what = t2 == std::string::npos ? "" : s.substr(t2 + 1);
                // the table may be given with its folder ("lpc\redirect_x.txt"); keep only the file name
                size_t slash = st.file.find_last_of("\\/");
                if (slash != std::string::npos) st.file = st.file.substr(slash + 1);
                if (st.file.empty() || exists(st.file)) listed.push_back(st);
            }
            fclose(f);
        }
        if (!listed.empty()) stages = listed;
        else for (auto& k : kKnown) if (k.file.empty() || exists(k.file)) stages.push_back(k);
        if (showTests)
            for (auto& f : allFiles) {
                bool known = false;
                for (size_t j = 0; j < stages.size() && !known; j++) known = !_stricmp(stages[j].file.c_str(), f.c_str());
                if (!known) stages.push_back({"test: " + f, f, "Developer test table (see notes\\lp1-map-test*.md)."});
            }
        built = true;
        lastShowTests = showTests;
        pick = -1;
    }
    if (pick < 0) {  // preselect the current table
        wchar_t w[MAX_PATH];
        GetPrivateProfileStringW(L"LP1Test", L"Redirect", L"", w, MAX_PATH, ini.c_str());
        char cur[MAX_PATH];
        WideCharToMultiByte(CP_UTF8, 0, w, -1, cur, MAX_PATH, nullptr, nullptr);
        const char* base = strrchr(cur, '\\') ? strrchr(cur, '\\') + 1 : cur;
        pick = 0;
        for (int i = 0; i < (int)stages.size(); i++) if (!_stricmp(stages[i].file.c_str(), base)) pick = i;
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 24);
    if (ImGui::BeginCombo("Stage", stages[pick].label.c_str())) {
        for (int i = 0; i < (int)stages.size(); i++) {
            if (ImGui::Selectable(stages[i].label.c_str(), i == pick)) pick = i;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", stages[i].what.c_str());
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart into it")) {
        std::wstring red;
        if (!stages[pick].file.empty()) {
            wchar_t w[MAX_PATH];
            MultiByteToWideChar(CP_UTF8, 0, stages[pick].file.c_str(), -1, w, MAX_PATH);
            red = std::wstring(L"lpc\\") + w;
        }
        Restart(red.c_str());
    }
    ImGui::TextWrapped("%s", stages[pick].what.c_str());
    ImGui::Checkbox("Show test tables", &showTests);
    ImGui::TextDisabled("LP1 stages load in the prologue area. No save is written.");
}
