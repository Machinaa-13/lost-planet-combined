// Developer overlay (Dear ImGui), drawn on top of everything in IDXGISwapChain::Present. F11 opens / closes it
// ([Dev] OverlayKey, a virtual-key code; F1 until 2026-11-01).
// Input: LP2 reads keyboard and mouse through DirectInput 8 (we are its dinput8.dll proxy), so the overlay takes
// the mouse from there too: IDirectInput8::CreateDevice is hooked to learn which device is the mouse and which the
// keyboard, and IDirectInputDevice8::GetDeviceState / GetDeviceData are hooked on their vtables. While the overlay
// is open the game gets empty input (no movement, no buttons, no keys) and the mouse moves our own cursor instead.
// No Win32 window-message input: Present may run on another thread than the window, and ImGui is single-threaded,
// so everything ImGui sees is gathered in atomics here and handed over at the start of each overlay frame.
#include "lpc.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <d3d11.h>
#include <dxgi.h>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>
#include "dev/cheats.h"
#include "dev/photo.h"  // photo mode (lead 2026-11-02)
#include "dev/spawn.h"  // Armory 2026-11-02
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "dev/quickstart.h"
#include "ui/ui.h"
#include "ui/ui_ingame.h"  // Atrium 2026-11-02: TabGameKey  // LPC UI: our front-end menus draw in this frame and read input from these hooks
#include "lp1/mission.h"  // Forge 2026-11-02: LP1 mission runtime (radio subtitles, clear panel, F11 section)
#include "dev/bgcopy.h"  // Gate 2026-11-06: background copies read no input
#include "dev/frametimes.h"  // Smooth 2026-11-06: frame-time recorder
#include "dev/bugreport.h"  // Report 2026-11-29: bug report key (F9)
#include "dev/construct.h"  // Forge1 2026-12-08: Construct (map editing mode)

static std::atomic<bool> g_open;
static int g_overlayKey = VK_F11;  // [Dev] OverlayKey (Chris, 2026-11-01: the whole dev menu on F11)
static std::atomic<long> g_mouseDx, g_mouseDy, g_wheel;   // DirectInput deltas since the last overlay frame
static std::atomic<unsigned> g_buttons;                    // DirectInput buttons (bit 0 = left, 1 = right)

bool OverlayOpen() { return g_open.load(); }
void OverlaySetOpen(bool on) { g_open = on; }  // Warp: "Load now" closes the overlay so the level starts with input

// ---------------------------------------------------------------- DirectInput
static void* g_mouseDev;     // IDirectInputDevice8 the game created for GUID_SysMouse
static void* g_keyboardDev;  // and for GUID_SysKeyboard

using GetDeviceState_t = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, LPVOID);
using GetDeviceData_t = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(void*, REFGUID, void**, LPUNKNOWN);
static GetDeviceState_t oGetDeviceState;
static GetDeviceData_t oGetDeviceData;
static CreateDevice_t oCreateDevice;

static HRESULT STDMETHODCALLTYPE hkGetDeviceState(void* dev, DWORD size, LPVOID data) {
    HRESULT hr = oGetDeviceState(dev, size, data);
    if (SUCCEEDED(hr) && data) BgCopyDeviceState(dev == g_mouseDev ? 1 : dev == g_keyboardDev ? 2 : 0, size, data);  // Gate 2026-11-06: zeroed in a background copy
    if (SUCCEEDED(hr) && data && (dev == g_mouseDev || dev == g_keyboardDev)) {  // Forge1 2026-12-08: Construct reads keys / mouse; edit mode keeps them from the game and our other UI
        ConstructDeviceState(dev == g_mouseDev ? 1 : 2, data, size);
        if (!g_open && ConstructCapturing()) { memset(data, 0, size); return hr; }
    }
    if (SUCCEEDED(hr) && data && !g_open) {  // LPC UI: our menus read first and keep the input from the game while up
        bool eat = dev == g_keyboardDev ? UiKeyboardState((BYTE*)data, size) : dev == g_mouseDev ? UiMouseState(data, size) : false;
        if (eat) memset(data, 0, size);
    }
    if (SUCCEEDED(hr) && data && dev == g_keyboardDev) QuickStartKeyboard((BYTE*)data, size);
    if (SUCCEEDED(hr) && data) {  // Tailor 2026-11-02: the emote-wheel key is ours (LP2 binds F1 to one of its emotes)
        int dik = dev == g_keyboardDev ? EmoteGameKey() : 0, mb = dev == g_mouseDev ? EmoteGameMouseButton() : -1;
        if (dik > 0 && (DWORD)dik < size) ((BYTE*)data)[dik] = 0;
        int tabDik = dev == g_keyboardDev ? TabGameKey() : 0;  // Atrium 2026-11-02: the hold-Tab overlay key is ours
        if (tabDik > 0 && (DWORD)tabDik < size) ((BYTE*)data)[tabDik] = 0;
        if (mb >= 0 && size == sizeof(DIMOUSESTATE2)) ((DIMOUSESTATE2*)data)->rgbButtons[mb] = 0;
        else if (mb >= 0 && mb < 4 && size == sizeof(DIMOUSESTATE)) ((DIMOUSESTATE*)data)->rgbButtons[mb] = 0;
    }
    if (SUCCEEDED(hr) && data && !g_open && PhotoCapturing() && (dev == g_mouseDev || dev == g_keyboardDev)) {  // photo mode: input flies the camera
        if (dev == g_mouseDev && size >= sizeof(DIMOUSESTATE)) { auto* m = (DIMOUSESTATE*)data; PhotoMouse(m->lX, m->lY, m->lZ); }
        memset(data, 0, size);
        return hr;
    }
    if (FAILED(hr) || !data || !g_open) return hr;
    if (dev == g_mouseDev && (size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2))) {
        auto* m = (DIMOUSESTATE*)data;
        g_mouseDx += m->lX; g_mouseDy += m->lY; g_wheel += m->lZ;
        g_buttons = (m->rgbButtons[0] & 0x80 ? 1u : 0u) | (m->rgbButtons[1] & 0x80 ? 2u : 0u);
    }
    memset(data, 0, size);  // the game sees no input while the overlay is open
    return hr;
}

static HRESULT STDMETHODCALLTYPE hkGetDeviceData(void* dev, DWORD size, LPDIDEVICEOBJECTDATA od, LPDWORD inout, DWORD flags) {
    HRESULT hr = oGetDeviceData(dev, size, od, inout, flags);
    if (SUCCEEDED(hr) && inout) BgCopyDeviceData(dev == g_mouseDev ? 1 : dev == g_keyboardDev ? 2 : 0, inout);  // Gate 2026-11-06: no events in a background copy
    if (SUCCEEDED(hr) && inout && !g_open && UiCapturing()) {  // LPC UI: buffered input goes to our menus
        if (od && (dev == g_mouseDev || dev == g_keyboardDev))
            for (DWORD i = 0; i < *inout; i++) {
                auto* e = (DIDEVICEOBJECTDATA*)((BYTE*)od + i * size);
                if (dev == g_mouseDev) UiMouseEvent(e->dwOfs, e->dwData);
                else UiKeyEvent(e->dwOfs, (e->dwData & 0x80) != 0);
            }
        *inout = 0;
        return hr;
    }
    if (SUCCEEDED(hr) && inout && !g_open && PhotoCapturing() && (dev == g_mouseDev || dev == g_keyboardDev)) { *inout = 0; return hr; }  // photo mode
    if (SUCCEEDED(hr) && inout && !g_open && ConstructCapturing() && (dev == g_mouseDev || dev == g_keyboardDev)) { *inout = 0; return hr; }  // Forge1 2026-12-08: Construct edit mode
    if (SUCCEEDED(hr) && inout && od && (dev == g_keyboardDev || dev == g_mouseDev)) {  // Tailor 2026-11-02: drop the emote-wheel key's events
        DWORD ofs = 0xFFFFFFFF;
        if (dev == g_keyboardDev && EmoteGameKey() > 0) ofs = (DWORD)EmoteGameKey();
        if (dev == g_mouseDev && EmoteGameMouseButton() >= 0) ofs = DIMOFS_BUTTON0 + (DWORD)EmoteGameMouseButton();
        if (ofs != 0xFFFFFFFF) {
            DWORD n = 0;
            for (DWORD i = 0; i < *inout; i++) {
                auto* e = (DIDEVICEOBJECTDATA*)((BYTE*)od + i * size);
                if (e->dwOfs == ofs) continue;
                if (n != i) memcpy((BYTE*)od + n * size, e, size);
                n++;
            }
            *inout = n;
        }
    }
    if (FAILED(hr) || !inout || !g_open) return hr;
    if (dev == g_mouseDev && od) {
        for (DWORD i = 0; i < *inout; i++) {
            auto* e = (DIDEVICEOBJECTDATA*)((BYTE*)od + i * size);
            switch (e->dwOfs) {
                case DIMOFS_X: g_mouseDx += (LONG)e->dwData; break;
                case DIMOFS_Y: g_mouseDy += (LONG)e->dwData; break;
                case DIMOFS_Z: g_wheel += (LONG)e->dwData; break;
                case DIMOFS_BUTTON0: g_buttons = (g_buttons & ~1u) | (e->dwData & 0x80 ? 1u : 0u); break;
                case DIMOFS_BUTTON1: g_buttons = (g_buttons & ~2u) | (e->dwData & 0x80 ? 2u : 0u); break;
            }
        }
    }
    *inout = 0;  // events are consumed by the overlay, the game gets none
    return hr;
}

static void HookDeviceVtable(void* dev) {
    void** vt = *(void***)dev;
    static void* hooked[4];  // ANSI and wide device vtables may differ
    for (void* h : hooked) if (h == vt) return;
    for (auto& h : hooked) if (!h) { h = vt; break; }
    if (!oGetDeviceState) {
        HookCode(vt[9], (void*)hkGetDeviceState, (void**)&oGetDeviceState, "IDirectInputDevice8::GetDeviceState");
        HookCode(vt[10], (void*)hkGetDeviceData, (void**)&oGetDeviceData, "IDirectInputDevice8::GetDeviceData");
    }
}

static HRESULT STDMETHODCALLTYPE hkCreateDevice(void* di, REFGUID g, void** out, LPUNKNOWN outer) {
    HRESULT hr = oCreateDevice(di, g, out, outer);
    if (SUCCEEDED(hr) && out && *out) {
        if (IsEqualGUID(g, GUID_SysMouse)) g_mouseDev = *out;
        else if (IsEqualGUID(g, GUID_SysKeyboard)) g_keyboardDev = *out;
        else return hr;
        Log("overlay: DirectInput %s device %p", g_mouseDev == *out ? "mouse" : "keyboard", *out);
        HookDeviceVtable(*out);
    }
    return hr;
}

void OverlayWrapDirectInput(void* di) {  // called by our DirectInput8Create export with the new IDirectInput8
    if (!di || oCreateDevice) return;
    void** vt = *(void***)di;
    HookCode(vt[3], (void*)hkCreateDevice, (void**)&oCreateDevice, "IDirectInput8::CreateDevice");
}

// ---------------------------------------------------------------- Present
using Present_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
static Present_t oPresent;
static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static bool g_ready;
static bool g_f1Was;
static bool g_overlayAllowed = true;  // [Dev] Overlay (LPC UI: Present is also hooked for our menus when it is 0)
static float g_cursor[2];
static LARGE_INTEGER g_freq, g_last;

static bool GameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static std::vector<std::string> RedirectTables() {  // nativePC\lpc\redirect_*.txt
    std::vector<std::string> r;
    WIN32_FIND_DATAA fd;
    std::string dir;
    {
        char buf[MAX_PATH];
        WideCharToMultiByte(CP_UTF8, 0, g_gameDir.c_str(), -1, buf, MAX_PATH, nullptr, nullptr);
        dir = std::string(buf) + "\\nativePC\\lpc\\";
    }
    HANDLE h = FindFirstFileA((dir + "redirect_*.txt").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return r;
    do r.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
    FindClose(h);
    return r;
}

// Players and AI partners: the party's characters from party.cpp (sPlanetUnit move line PL_CHAR).
// (sGameManager mpPlayer[16] at +0x28 are per-player records, not characters: wrong source before 2026-10-31.)
static void UnitsPanel() {
    if (!ImGui::CollapsingHeader("Players and partners", ImGuiTreeNodeFlags_DefaultOpen)) return;
    PartyMember rows[16];
    int n = PartyRead(rows, 16);
    if (!n) { ImGui::TextDisabled("(none: not in gameplay)"); return; }
    float me[3];
    bool haveMe = DevPosition(me);
    if (ImGui::BeginTable("units", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Who");
        ImGui::TableSetupColumn("Unit");
        ImGui::TableSetupColumn("Position (x, y, z)");
        ImGui::TableSetupColumn("Distance");
        ImGui::TableHeadersRow();
        for (int i = 0; i < n; i++) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(rows[i].you ? "you" : "partner");
            ImGui::TableNextColumn(); ImGui::TextUnformatted(rows[i].name);
            ImGui::TableNextColumn(); ImGui::Text("%.0f, %.0f, %.0f", rows[i].pos[0], rows[i].pos[1], rows[i].pos[2]);
            ImGui::TableNextColumn();
            if (haveMe) {
                float dx = rows[i].pos[0] - me[0], dy = rows[i].pos[1] - me[1], dz = rows[i].pos[2] - me[2];
                ImGui::Text("%.1f m", sqrtf(dx * dx + dy * dy + dz * dz) / 100.f);  // world units are centimetres
            } else {
                ImGui::TextDisabled("-");
            }
        }
        ImGui::EndTable();
    }
}

// Campaign unlocks: sGameManager::mCampaignProgressNo (+0xF4) is the furthest area table index reached, and every
// chapter up to it can be picked. sPlanetArea::requestArea (0x0083B7A0) raises it through the setter 0x007DDEB0 and
// copies it to the player's lobby record (sNetRuleMediator g 0x01852850, u16 at +0x1A8 + slot * 0x7C; slot from
// 0x008029C0 on g 0x01852144). 161 = aArea_6_05, the last campaign entry before the Episode 6 epilogue.
constexpr unsigned kLastCampaignArea = 161;

static const char* AreaName(unsigned index) {  // area table 0x017465F8, 16-byte entries, class name pointer at +12
    if (index >= 0xC2) return "?";
    const char* nm = *(const char**)(0x017465F8 + index * 16 + 12);
    return nm ? nm : "?";
}

static bool CampaignProgress(unsigned* out) {
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm) return false;
        *out = *(unsigned*)(gm + 0xF4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static void SetCampaignProgress(unsigned index) {
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        if (!gm) return;
        ((void(__thiscall*)(void*, unsigned))0x007DDEB0)(gm, index);
        BYTE* rule = *(BYTE**)0x01852850;
        void* net = *(void**)0x01852144;
        if (rule && net) {
            unsigned slot = ((unsigned(__fastcall*)(void*))0x008029C0)(net);
            if (slot < 16) *(WORD*)(rule + 0x1A8 + slot * 0x7C) = (WORD)index;
        }
        Log("dev: campaign progress set to %u (%s)", index, AreaName(index));
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("dev: campaign progress write failed"); }
}

static void CampaignPanel() {
    ImGui::SeparatorText("Campaign");
    unsigned p;
    if (!CampaignProgress(&p)) { ImGui::TextDisabled("(game not ready)"); return; }
    ImGui::Text("Furthest chapter reached: %s (area %u)", AreaName(p), p);
    if (p < kLastCampaignArea) {
        if (ImGui::Button("Unlock all chapters")) SetCampaignProgress(kLastCampaignArea);
        ImGui::SameLine();
        ImGui::TextDisabled("saved with your next save; reopen Create Game to see it");
    } else {
        ImGui::TextDisabled("all chapters unlocked");
    }
}

static void Panel() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Lost Planet Combined - developer (F11)");

    float pos[3];
    ImGui::Text("%.0f fps   scene: %s", io.Framerate, CurrentScene());
    if (DevPosition(pos)) ImGui::Text("position  x %.0f   y %.0f   z %.0f", pos[0], pos[1], pos[2]);
    else ImGui::TextDisabled("position  (not in gameplay)");

    UnitsPanel();

    ImGui::SeparatorText("Movement");
    bool fly = DevFly();
    if (ImGui::Checkbox("Fly (F5)", &fly)) DevSetFly(fly);
    ImGui::SameLine();
    ImGui::TextDisabled("W/S/A/D, Space up, Ctrl down, Shift x4");
    int level = DevSpeedLevel();
    ImGui::Text("Speed (F6)");
    for (int i = 0; i < 4; i++) {
        ImGui::SameLine();
        char label[8];
        sprintf_s(label, "x%d", 1 << i);
        if (ImGui::RadioButton(label, level == i)) DevSetSpeedLevel(i);
    }

    if (CheatsAvailable()) {  // dev\cheats.cpp: your own character only
        ImGui::SeparatorText("Cheats");
        bool god = CheatGet("god"), energy = CheatGet("energy");
        if (ImGui::Checkbox("God mode", &god)) CheatSet("god", god);
        ImGui::SameLine();
        if (ImGui::Checkbox("Infinite T-ENG", &energy)) CheatSet("energy", energy);
        ImGui::SameLine();  // Ghost 2026-11-06: notarget
        bool notarget = CheatGet("notarget");
        if (ImGui::Checkbox("No target", &notarget)) CheatSet("notarget", notarget);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Enemies don't see, target or attack you");
        SpawnPanel();  // Armory 2026-11-02: give weapon / spawn VS or enemy (dev\spawn.cpp)
    }
    PhotoPanel();  // dev\photo.cpp

    ImGui::SeparatorText("Camera");
    ImGui::SliderFloat("FOV", &g_cfg.fov, 0.f, 110.f, g_cfg.fov <= 0.f ? "game default" : "%.0f");
    if (ImGui::Button("Save FOV to LPC.ini")) {
        wchar_t v[32];
        swprintf_s(v, L"%.0f", g_cfg.fov);
        WritePrivateProfileStringW(L"Camera", L"FOV", v, (g_gameDir + L"\\LPC.ini").c_str());
    }

    ConstructPanel();  // Forge1 2026-12-08: dev/construct.cpp
    QuickStartPanel();
    Lp1MissionPanel();  // Forge 2026-11-02: LP1 mission runtime
    { void RewindPanelHost(); RewindPanelHost(); }  // Rewind: save-states / history / time (door/rewind.cpp)
    CampaignPanel();
    { void TracerPanel(); TracerPanel(); }  // Tracer 2026-11-29: Sounds & effects (src\dev\tracer.cpp)

    // raw table picker for developers: closed by default, the Quick start stage picker is the normal way
    if (!ImGui::CollapsingHeader("Advanced: raw LP1 table file (applies on restart)")) { ImGui::End(); return; }
    static std::vector<std::string> tables;
    static char current[MAX_PATH];
    static bool loaded;
    if (!loaded) {
        tables = RedirectTables();
        wchar_t w[MAX_PATH];
        GetPrivateProfileStringW(L"LP1Test", L"Redirect", L"", w, MAX_PATH, (g_gameDir + L"\\LPC.ini").c_str());
        WideCharToMultiByte(CP_UTF8, 0, w, -1, current, MAX_PATH, nullptr, nullptr);
        loaded = true;
    }
    const char* shown = strrchr(current, '\\') ? strrchr(current, '\\') + 1 : (current[0] ? current : "(off)");
    if (ImGui::BeginCombo("Redirect", shown)) {
        if (ImGui::Selectable("(off)", !current[0])) {
            current[0] = 0;
            WritePrivateProfileStringW(L"LP1Test", L"Redirect", L"", (g_gameDir + L"\\LPC.ini").c_str());
        }
        for (auto& t : tables) {
            if (ImGui::Selectable(t.c_str(), t == shown)) {
                sprintf_s(current, "lpc\\%s", t.c_str());
                wchar_t w[MAX_PATH];
                MultiByteToWideChar(CP_UTF8, 0, current, -1, w, MAX_PATH);
                WritePrivateProfileStringW(L"LP1Test", L"Redirect", w, (g_gameDir + L"\\LPC.ini").c_str());
                Log("overlay: LP1 table set to %s (restart to apply)", current);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::End();
}

static void Frame(IDXGISwapChain* sc) {
    if (!g_ready) {
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) return;
        g_dev->GetImmediateContext(&g_ctx);
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;  // window positions are not saved
        io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
        DXGI_SWAP_CHAIN_DESC d;
        sc->GetDesc(&d);
        float scale = d.BufferDesc.Height >= 1080 ? d.BufferDesc.Height / 1080.f : 1.f;
        ImFontConfig fc;
        fc.SizePixels = 15.f * scale;
        io.Fonts->AddFontDefault(&fc);
        UiAddFonts((float)d.BufferDesc.Height);  // LPC UI
        ImGui::StyleColorsDark();
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImVec4* c = ImGui::GetStyle().Colors;  // Lost Planet colours: thermal-energy orange accents on dark steel
        ImVec4 orange(1.0f, 0.48f, 0.10f, 1.0f), orangeDim(1.0f, 0.48f, 0.10f, 0.55f);
        c[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.08f, 0.10f, 0.92f);
        c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.13f, 0.16f, 1.0f);
        c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrabActive] = orange;
        c[ImGuiCol_SliderGrab] = orangeDim;
        c[ImGuiCol_Button] = c[ImGuiCol_Header] = c[ImGuiCol_FrameBgActive] = ImVec4(1.0f, 0.48f, 0.10f, 0.25f);
        c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = orangeDim;
        c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = orange;
        c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = orange;
        ImGui_ImplDX11_Init(g_dev, g_ctx);
        g_cursor[0] = d.BufferDesc.Width / 2.f;
        g_cursor[1] = d.BufferDesc.Height / 2.f;
        QueryPerformanceFrequency(&g_freq);
        QueryPerformanceCounter(&g_last);
        g_ready = true;
        Log("overlay: ready (%ux%u, UI scale %.2f)", d.BufferDesc.Width, d.BufferDesc.Height, scale);
    }

    bool f1 = g_overlayAllowed && g_overlayKey && GameFocused() && (GetAsyncKeyState(g_overlayKey) & 0x8000);  // [Dev] OverlayKey
    if (f1 && !g_f1Was) {
        g_open = !g_open;
        g_mouseDx = g_mouseDy = g_wheel = 0;
        g_buttons = 0;
        Log("overlay: %s", g_open ? "open" : "closed");
    }
    g_f1Was = f1;
    PhotoPresent();  // photo mode: free-camera flight (dev\photo.cpp)
    ConstructPresent();  // Forge1 2026-12-08: Construct camera flight + keys (dev/construct.cpp)
    static HWND clipWnd;  // mouseclip.cpp: keep the mouse inside the game window while it is in front
    if (!clipWnd) { DXGI_SWAP_CHAIN_DESC cd; if (SUCCEEDED(sc->GetDesc(&cd))) clipWnd = cd.OutputWindow; }
    MouseClipFrame(clipWnd);
    BgCopyFrame();  // Gate 2026-11-06: background copies (XInput hooks, foreground tracking)
    HookStressFrame();  // Starthang 2026-12-24: [Dev] HookStress test (hooks.cpp)
    bool ui = UiVisible();  // LPC UI: our menus draw with the overlay closed too
    bool mission = Lp1MissionOverlayWanted();  // Forge 2026-11-02: LP1 radio subtitle / mission complete panel
    bool construct = ConstructOverlayWanted();  // Forge1 2026-12-08: Construct screen (ui/ui_construct.cpp)
    if (!g_open && !ui && !mission && !construct) return;

    ImGuiIO& io = ImGui::GetIO();
    DXGI_SWAP_CHAIN_DESC d;
    sc->GetDesc(&d);
    io.DisplaySize = ImVec2((float)d.BufferDesc.Width, (float)d.BufferDesc.Height);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    io.DeltaTime = (float)(now.QuadPart - g_last.QuadPart) / g_freq.QuadPart;
    if (io.DeltaTime <= 0.f) io.DeltaTime = 1.f / 60.f;
    g_last = now;

    if (g_open) {  // the overlay's own cursor (LPC UI keeps its own in ui\ui_input.cpp)
    g_cursor[0] += (float)g_mouseDx.exchange(0);
    g_cursor[1] += (float)g_mouseDy.exchange(0);
    if (g_cursor[0] < 0) g_cursor[0] = 0;
    if (g_cursor[1] < 0) g_cursor[1] = 0;
    if (g_cursor[0] > io.DisplaySize.x - 1) g_cursor[0] = io.DisplaySize.x - 1;
    if (g_cursor[1] > io.DisplaySize.y - 1) g_cursor[1] = io.DisplaySize.y - 1;
    io.AddMousePosEvent(g_cursor[0], g_cursor[1]);
    unsigned b = g_buttons;
    io.AddMouseButtonEvent(0, (b & 1) != 0);
    io.AddMouseButtonEvent(1, (b & 2) != 0);
    long w = g_wheel.exchange(0);
    if (w) io.AddMouseWheelEvent(0.f, w / 120.f);
    }
    io.MouseDrawCursor = g_open;

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    if (construct) ConstructUiDraw();  // Forge1 2026-12-08 (foreground draw list: over the game and our menus, under the bug note)
    if (ui) UiDraw(sc);  // LPC UI
    if (mission) Lp1MissionDraw();  // Forge 2026-11-02 (src\lp1\mission.cpp)
    if (g_open) Panel();
    BugNoteDraw();  // Report 2026-11-29: the bug report's note box, over everything (ui\ui_bugnote.cpp)
    ImGui::Render();

    ID3D11Texture2D* back = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) || !back) return;
    ID3D11RenderTargetView* rtv = nullptr;
    g_dev->CreateRenderTargetView(back, nullptr, &rtv);
    back->Release();
    if (!rtv) return;
    ID3D11RenderTargetView* oldRtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* oldDsv = nullptr;
    g_ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRtv, &oldDsv);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRtv, oldDsv);
    for (auto* r : oldRtv) if (r) r->Release();
    if (oldDsv) oldDsv->Release();
    rtv->Release();
}

static HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    static bool failed;
    if (flags & DXGI_PRESENT_TEST) return oPresent(sc, sync, flags);  // Smooth 2026-11-06 (same as before: nothing of ours runs)
    FrameTimesPresentBegin();  // Smooth 2026-11-06: frame boundary for the frame-time recorder (dev\frametimes.cpp)
    double t0 = FtNowMs();     // Smooth 2026-11-06
    { void Lp1DemoShadowPresent(); Lp1DemoShadowPresent(); }  // Cine9 2026-12-23: LP1 cut-scenes' material twins (lp1\lp1_demoshadow.cpp)
    { void Lp1DemoPostPresent(IDXGISwapChain*); Lp1DemoPostPresent(sc); }  // Cine9 2026-12-02: LP1 cut-scene post filters (lp1\lp1_demopost.cpp), part of the game picture
    ShotPresent(sc);  // before the overlay draws, so it isn't in the picture
    BugReportPresentBefore(sc);  // Report 2026-11-29: bug report key, the game's frame (before our UI)
    if (!failed) {
        __try { Frame(sc); }
        __except (EXCEPTION_EXECUTE_HANDLER) { failed = true; g_open = false; Log("overlay: disabled after an exception"); }
    }
    ShotAfterOverlay(sc);  // Vista 2026-11-02: LPC.shotui = screenshot with our UI
    BugReportPresentAfter(sc);  // Report 2026-11-29: the full frame (with our HUD / menus), then the note box
    double t1 = FtNowMs();                  // Smooth 2026-11-06
    FrameTimesAdd(FT_OVERLAY, t1 - t0);     // Smooth 2026-11-06: our shot / overlay / UI work in Present
    HRESULT hr = oPresent(sc, sync, flags);
    FrameTimesPresentEnd(FtNowMs() - t1);   // Smooth 2026-11-06: the real Present (GPU / DWM wait)
    return hr;
}

void OverlaySetKey(int vk) { g_overlayKey = vk; }  // Keys 2026-11-02: settings KEYBINDS page (live)

void OverlayAttach(IDXGISwapChain* sc) {  // called once the game's swap chain exists (window.cpp)
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_overlayAllowed = GetPrivateProfileIntW(L"Dev", L"Overlay", 1, ini.c_str()) != 0;
    g_overlayKey = GetPrivateProfileIntW(L"Dev", L"OverlayKey", VK_F11, ini.c_str());
    if (!g_overlayAllowed && !UiEnabled()) return;  // LPC UI: our menus need the Present hook too
    void** vt = *(void***)sc;
    HookCode(vt[8], (void*)hkPresent, (void**)&oPresent, "IDXGISwapChain::Present (overlay)");
}
