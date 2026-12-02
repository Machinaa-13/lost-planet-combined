// LP1 radio line: who is calling (Callsign, 2026-11-05). Header: lp1_radio_ui.h.
// Chris: "dialog from the radio doesn't show you who is actually calling you".
//
// What LP1 does (LostPlanetDX10.exe, the radio window uIdMessage00, layout tool\SprLayout\message in core*.arc):
//   * Every in-game radio message (msg_eng_02; zone kinds 2 and 33, the mission radio lists) starts with two control
//     cells: 0x2B (open the radio window) and 0x12B (speaker, param 0..13). The message state 0x00CD2FAC keeps the
//     speaker at +0x2D.
//   * The window's update (vfunc_15 0x0095CC70) shows the speaker as a NAME PLATE, not a portrait: it sets the
//     layout part "006_char_name" (+0x98) to sprite speaker + 6 (a switch over 0..16; 7 falls to the default 0xD,
//     which is 7 + 6 anyway). The window also has "008_call_0/1" (a "CALL" bar) and "007_voicegraph" (the moving
//     voice meter). No face picture anywhere.
//   * The sprites are message\design_jpn\mess-design (rSprAnm, 47 single-frame sprites) on the texture
//     mess-design_BM (448x432 DXT5, white glyphs in the alpha channel; one per language: _f_ _g_ _i_ _k_ _s_).
//     Sprites 6..19 = 14 name plates, 112x32 each, column by column: speakers 0..13 below. Sprites 20..22
//     (speakers 14..16) are voice-meter circles, not names; LP1's radio file never uses them. The texture also has
//     Jose, Derek and Bernie (sprites 36..38), which no speaker number reaches.
//   * work\lp1-port\lp1_speakers.py prints the table from the files and crops the plates for checking.
// What we do: the same names in our own font (orange, like the HUD's speaker line), above the line. Unknown or
// missing speaker = "RADIO" (as before). LP1's cut-scene subtitles (msg_eng_01) carry no speaker codes at all.
#include "../lpc.h"
#include "lp1_radio_ui.h"
#include "imgui.h"
#include "../ui/ui_internal.h"  // the LPC UI fonts (ui::GetFont), when [UI] NewMenus loaded them
#include "../ui/ui.h"           // HudFeel 2026-12-02: BugNoteVisible
#include "../ui/ui_ingame.h"    // HudFeel 2026-12-02: pause menu / Tab / Action Report / alerts (Lp1RadioCovered)
#include "../ui/ui_custom.h"    // HudFeel 2026-12-02: CustomInRoom
#include <cfloat>
#include <cmath>

namespace {

// speaker (MSG1 0x12B param) -> LP1 name plate (mess-design sprite speaker + 6)
const char* const kCallers[] = {
    "GALE",       // 0  (Mission 0: "Follow me.", "I'll disengage the lock.")
    "LUKA",       // 1  (data posts, "Wayne, be careful out there.")
    "RICK",       // 2  (VS hints: "you should be able to use that VS")
    "YURI",       // 3  ("Sensors are indicating a very large heat signature up ahead!")
    "BASIL",      // 4
    "JOE",        // 5
    "BANDERO",    // 6
    "KEITH",      // 7  (Mission 0 squad)
    "CHAPPY",     // 8  (Mission 0 squad)
    "BAMBINO",    // 9
    "DOUG",       // 10 (Mission 0 squad)
    "GARRETT",    // 11 (Mission 0 squad)
    "UNKNOWN",    // 12 (enemy soldiers' chatter)
    "COMMANDER",  // 13 (versus announcements)
};

int g_on = -1;  // [LP1Test] RadioCaller, read once

bool On() {
    if (g_on < 0) g_on = GetPrivateProfileIntW(L"LP1Test", L"RadioCaller", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return g_on != 0;
}

// a small "signal" mark (three rising bars) before the caller's name
void SignalMark(ImDrawList* dl, ImVec2 p, float h, ImU32 c) {
    float bw = floorf(h * 0.16f + 0.5f), gap = floorf(h * 0.12f + 0.5f);
    if (bw < 1.f) bw = 1.f;
    if (gap < 1.f) gap = 1.f;
    for (int i = 0; i < 3; i++) {
        float bh = floorf(h * (0.4f + 0.3f * i) + 0.5f);
        float x = floorf(p.x) + i * (bw + gap);
        dl->AddRectFilled(ImVec2(x, floorf(p.y + h - bh)), ImVec2(x + bw, floorf(p.y + h)), c);
    }
}

// text with letter spacing (the HUD's labels are tracked) and a 1 px shadow; returns the width
float Tracked(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s, float tracking, bool draw) {
    float x = floorf(p.x);
    for (const char* q = s; *q; q++) {
        if (draw) {
            dl->AddText(f, size, ImVec2(x + 1, floorf(p.y) + 1), IM_COL32(0, 0, 0, 170), q, q + 1);
            dl->AddText(f, size, ImVec2(x, floorf(p.y)), c, q, q + 1);
        }
        x += f->CalcTextSizeA(size, FLT_MAX, 0.f, q, q + 1).x + tracking;
    }
    return x - floorf(p.x) - (*s ? tracking : 0.f);
}

}  // namespace

const char* Lp1RadioCaller(int speaker) {
    if (speaker < 0 || speaker >= (int)(sizeof(kCallers) / sizeof(kCallers[0]))) return nullptr;
    return kCallers[speaker];
}

void Lp1RadioDraw(const std::string& text, int speaker) {
    if (text.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float scale = H / 1080.f;
    const ImU32 orange = IM_COL32(255, 122, 26, 255), ice = IM_COL32(232, 242, 250, 255), steel = IM_COL32(14, 18, 24, 200);
    ImFont* body = ui::GetFont(ui::Font::Body);
    ImFont* small = ui::GetFont(ui::Font::Small);
    float fs = body == font ? 26.f * scale : ui::FontSize(ui::Font::Body);
    float ls = 18.f * scale;  // label size: as the old "RADIO" label
    const char* who = On() ? Lp1RadioCaller(speaker) : nullptr;
    const char* label = who ? who : "RADIO";
    float track = 1.5f * scale;
    float markW = who ? ls * 0.72f + 8.f * scale : 0.f;
    float labelW = markW + Tracked(dl, small, ls, ImVec2(0, 0), 0, label, track, false);
    ImVec2 ts = body->CalcTextSizeA(fs, W * 0.6f, 0.f, text.c_str());
    float pad = 14.f * scale;
    float inner = ts.x > 360.f * scale ? ts.x : 360.f * scale;
    if (labelW > inner) inner = labelW;
    float bw = inner + pad * 2, bh = ts.y + pad * 2 + ls + 4.f * scale;
    ImVec2 a(floorf(W * 0.5f - bw * 0.5f), floorf(H * 0.80f - bh * 0.5f)), b(a.x + bw, a.y + bh);
    dl->AddRectFilled(a, b, steel, 6.f * scale);
    dl->AddRectFilled(a, ImVec2(a.x + 4.f * scale, b.y), orange, 2.f);
    ImVec2 lp(a.x + pad, a.y + pad * 0.6f);
    if (who) SignalMark(dl, ImVec2(lp.x, lp.y + ls * 0.12f), ls * 0.72f, orange);
    Tracked(dl, small, ls, ImVec2(lp.x + markW, lp.y), orange, label, track, true);
    ImVec2 tp(floorf(a.x + pad), floorf(a.y + pad + ls));
    dl->AddText(body, fs, ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 170), text.c_str(), nullptr, W * 0.6f);
    dl->AddText(body, fs, tp, ice, text.c_str(), nullptr, W * 0.6f);
}

bool Lp1RadioCovered() {
    return IngameVisible() || TabVisible() || ReportVisible() || IngameAlertVisible() || Lp1ContinueVisible() ||
           Lp1HintCardModal() || BugNoteVisible() || CustomInRoom();
}

bool Lp1RadioHeld() {
    __try {
        const unsigned char* m = *(const unsigned char* const*)0x018D08AC;   // g_sMain (sPlanetMain)
        return m && (*(const DWORD*)(m + 0x14594) & 0x1000) != 0;            // STA_PAUSE_NOW
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
