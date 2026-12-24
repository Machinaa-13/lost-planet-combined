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

// HudFeel 2026-12-02 (m01-HU03): LP1's own radio window, measured in real LP1 (game\LP1h, s104 h1 radio 40 "Wayne, you
// should be able to use that VS." and the data post's Luka line; shots work\scratch\hudfeel\lp1_call_frames.png,
// game\LP1h\shots\hf_call_00..25.png every 0.13 s). In LP1's 1280x720 layout (we map it onto the middle 16:9):
//  - text window x 424..856, y 572..676: dark steel (about (16,26,40) at 72 %), an orange band along the top (y 572..579,
//    (193,115,19) fading inwards) and the bottom (668..675); text white, left at x 474, lines 23 px apart from y ~592;
//  - name plate x 588..708, y 536..568 (same steel), the caller's name centred in white (sprite speaker + 6); a voice
//    ring left of it, centre (567, 552), r 15: dark disc, white rim, an orange inner ring that pulses with the voice;
//  - "CALL" bar x 570..709, y 347..373 (red, ~45 %), white tracked "CALL", in the middle of the screen: it blinks ~0.3 s
//    on / 0.4 s off four times from ~0.3 s after the call opens, gone by ~2.9 s;
//  - opening: the steel box fades in (~0.13 s), bands / plate / ring at ~0.26 s, the text all at once ~0.5 s later.
// Only a new message (key) opens it again; its later pages swap the text in place. [LP1Test] RadioLook=1 (0 = our box).
// Size (Chris 2026-12-22, Lost Planet theme: "make it smaller it takes too much of the screen"): with that theme the
// whole window is drawn at 65 % around its bottom centre and the CALL bar at 65 % around its own centre. [UI]
// RadioScale=65 (percent, 40..100; 100 = LP1's own size). The other themes keep LP1's size.
namespace {
int g_look = -1;
bool Lp1Look() {
    if (g_look < 0) g_look = GetPrivateProfileIntW(L"LP1Test", L"RadioLook", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    return g_look != 0;
}
float RadioScale() {
    static int s = -1;
    if (s < 0) {
        s = GetPrivateProfileIntW(L"UI", L"RadioScale", 65, (g_gameDir + L"\\LPC.ini").c_str());
        s = s < 40 ? 40 : s > 100 ? 100 : s;
        Log("lp1 radio: window at %d %% of LP1's size in the Lost Planet theme", s);
    }
    return ui::ThemeLp() ? s / 100.f : 1.f;
}
std::string g_lastKey, g_lastText;
double g_openT, g_lastSeenT;
double NowS() { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart; }
ImU32 A(int r, int g, int b, float a) { int v = (int)(a * 255.f + 0.5f); return IM_COL32(r, g, b, v < 0 ? 0 : v > 255 ? 255 : v); }
void DrawLp1Window(const std::string& text, int speaker, const std::string& key) {
    double now = NowS();
    if (key != g_lastKey || now - g_lastSeenT > 0.5) { g_openT = now; g_lastKey = key; }   // a new message (or after a gap)
    g_lastSeenT = now;
    float t = (float)(now - g_openT);
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float cw = H * 16.f / 9.f;
    if (cw > W) cw = W;
    float k0 = cw / 1280.f, z = RadioScale() * ui::HudGroupScale(ui::HgRadio), ox = (W - cw) * 0.5f, oy = (H - cw * 9.f / 16.f) * 0.5f;
    float k = k0 * z, ay = 676.f;   // sizes; the point (640, ay) stays where LP1 has it: the window's bottom edge
    auto P = [&](float x, float y) {
        return ImVec2(floorf(ox + 640.f * k0 + (x - 640.f) * k + 0.5f), floorf(oy + ay * k0 + (y - ay) * k + 0.5f));
    };
    float boxA = t < 0.13f ? t / 0.13f : 1.f;
    float partA = t < 0.2f ? 0.f : t < 0.3f ? (t - 0.2f) / 0.1f : 1.f;
    // text window
    dl->AddRectFilled(P(424, 572), P(856, 676), A(16, 26, 40, 0.72f * boxA));
    for (int band = 0; band < 2; band++) {   // orange edge: bright at the outer edge, fading over 7 px
        for (int i = 0; i < 7; i++) {
            float y = band == 0 ? 572.f + i : 675.f - i;
            float a = (i < 2 ? 1.f : 1.f - (i - 1) / 6.f) * partA;
            dl->AddRectFilled(P(424, y), P(856, y + 1.f), A(193, 115, 19, a));
        }
    }
    ImFont* body = ui::GetFont(ui::Font::Body);
    float fs = 21.f * k;
    if (t >= 0.45f && !text.empty()) {
        ImVec2 tp = P(474, 588);
        dl->AddText(body, fs, ImVec2(tp.x + 1, tp.y + 1), A(0, 0, 0, 0.55f), text.c_str(), nullptr, 372.f * k);
        dl->AddText(body, fs, tp, IM_COL32(245, 245, 245, 255), text.c_str(), nullptr, 372.f * k);
    }
    const char* who = Lp1RadioCaller(speaker);
    if (who && partA > 0.f) {
        dl->AddRectFilled(P(588, 536), P(708, 568), A(16, 26, 40, 0.72f * partA), 2.f * k);
        std::string name = who;   // LP1's plates: "Gale", "Luka", "Rick" (capital, then lower case)
        for (size_t i = 1; i < name.size(); i++) if (name[i] >= 'A' && name[i] <= 'Z') name[i] = (char)(name[i] + 32);
        float ns = 23.f * k;
        ImVec2 sz = body->CalcTextSizeA(ns, FLT_MAX, 0.f, name.c_str());
        ImVec2 c = P(648, 552);
        dl->AddText(body, ns, ImVec2(floorf(c.x - sz.x * 0.5f), floorf(c.y - sz.y * 0.5f)), A(250, 250, 250, partA), name.c_str());
        // voice ring
        ImVec2 rc = P(567, 552);
        dl->AddCircleFilled(rc, 15.f * k, A(8, 14, 20, 0.85f * partA), 24);
        dl->AddCircle(rc, 14.f * k, A(235, 240, 245, 0.8f * partA), 24, fmaxf(1.f, 1.5f * k));
        float pulse = 0.5f + 0.5f * sinf(t * 9.f);
        dl->AddCircle(rc, (4.f + 5.f * pulse) * k, A(234, 170, 79, partA), 20, fmaxf(1.f, 2.2f * k));
    }
    // CALL: blinks 0.3 s on / 0.4 s off, four times from 0.3 s
    float ct = t - 0.3f;
    if (ct >= 0.f && ct < 2.8f && fmodf(ct, 0.7f) < 0.32f) {
        ay = 360.f;   // around its own centre
        dl->AddRectFilled(P(570, 347), P(709, 373), A(150, 38, 36, 0.48f), 2.f * k);
        ImFont* sm = ui::GetFont(ui::Font::Small);
        float cs = 22.f * k;
        float w = Tracked(dl, sm, cs, ImVec2(0, 0), 0, "CALL", 3.f * k, false);
        ImVec2 c = P(639.5f, 360);
        Tracked(dl, sm, cs, ImVec2(c.x - w * 0.5f, c.y - cs * 0.55f), IM_COL32(250, 250, 250, 235), "CALL", 3.f * k, true);
    }
}
}  // namespace

void Lp1RadioDraw(const std::string& text, int speaker, const std::string& key) {
    if (text.empty()) return;
    // HudScale2 2026-12-24: the radio follows the HUD size (HudScale x Radio and messages; 100 % = as before), its text
    // from the built font nearest above the size
    ui::TextScaleScope textScale(ui::HudGroupScale(ui::HgRadio));
    if (Lp1Look()) { DrawLp1Window(text, speaker, key); return; }
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float scale = H / 1080.f * ui::HudGroupScale(ui::HgRadio);
    const ImU32 orange = ui::col::Orange, ice = ui::col::RadioIce, steel = ui::col::RadioSteel;  // theme tokens (MenuTheme2)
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
    if (ui::ThemeLp()) ui::PanelFocus(dl, a, b, 1.f, true);  // MenuTheme2: the Lost Planet theme's chamfered panel, brackets lit
    else {
        dl->AddRectFilled(a, b, steel, 6.f * scale);
        dl->AddRectFilled(a, ImVec2(a.x + 4.f * scale, b.y), orange, 2.f);
    }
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

// HudArt 2026-12-24: the radio window's top edge now, 0..1 of the screen height (1 = no window): LP1's HUD lifts its prompts
float Lp1RadioTop() {
    if (NowS() - g_lastSeenT > 0.2) return 1.f;
    return (676.f - 144.f * RadioScale() * ui::HudGroupScale(ui::HgRadio)) / 720.f;
}
