// LP1's InterMission screen between missions, in our style (Flow, 2026-11-24). Header: ui_intermission.h.
//
// What LP1 shows (uIdInterMission00, flow rows InterMission01..11; seen in game\LP1s 2026-11-24, shots in
// work\scratch\flow\lp1shots\flow_m0_05_InterMission01_*.png): its InterMission.arc background itmbg_00 (a briefing
// room, 1280x720) darkened under a fine grid, "Intermission" with a ring icon top left, "Mission 01" in sprite digits,
// then the mission's PDA rundown typed out under its headings Mission Objectives / Destination / Other (about 2 s for
// the title, the text done at ~8 s), then "A : Start Mission". BGM00001 (the title theme, carried by the archive)
// plays under it. LP1 loads the next stage behind it: START -> gameplay in 1.4 s.
//
// Ours: the same picture (converted from the player's own LP1 files by work\lp1-port\lp1_intermission.py into
// lpc\ui\lp1\intermission\), shown with the fill rule (own aspect, blurred copy on the sides), the same grid, and our
// Halo 3 style panel with LP1's own text in the player's language (lpc\lp1_objectives.json, Brief's converter),
// typed out at LP1's pace. START MISSION: Enter / Space / A / a click (while the text types, the first press shows all
// of it, as a skip). 16:9 the panel sits where LP1's text sits; 32:9 it docks in the left band and the picture's
// middle stays clear.
#include "ui_intermission.h"
#include "../lp1/lp1_flow.h"
#include "../lp1/lp1_objectives.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

bool Lp1DemoHolding();   // lp1\lp1_demo.h (Cine5 2026-11-25)

namespace ui {
namespace {

int g_mission = -1;        // the mission the screen was set up for
float g_t = 0.f;           // seconds on screen (UI time)
bool g_fromBlack = false;  // Cine5 2026-11-25: came up over the black held after a mission's closing demos (LP1: from black)
bool g_all = false;        // the whole text shows (typed out or skipped)
int g_lastSeenMission = 0; // door: last mission shown
Lp1ObjState g_rd;
bool g_haveRd = false;
constexpr float kTextStart = 2.0f;   // LP1: the title and "Mission 01" by 2 s, the text from ~2 s
constexpr float kCharsPerSec = 69.f; // LP1: ~275 characters typed by 6 s (Mission 01: all ~358 by ~7.2 s)

std::vector<std::string> Wrap(Font f, const std::string& text, float w) {
    std::vector<std::string> out;
    std::string line, word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string t = line.empty() ? word : line + " " + word;
        if (!line.empty() && TextWidth(f, t.c_str()) > w) { out.push_back(line); line = word; }
        else line = t;
        word.clear();
    };
    for (char c : text) { if (c == ' ' || c == '\n') flush(); else word += c; }
    flush();
    if (!line.empty()) out.push_back(line);
    return out;
}

// the first n characters (UTF-8 aware: never cuts inside a character)
std::string Head(const std::string& s, int n) {
    size_t i = 0;
    int c = 0;
    while (i < s.size() && c < n) {
        unsigned char b = (unsigned char)s[i];
        i += b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        c++;
    }
    return s.substr(0, i > s.size() ? s.size() : i);
}
int Chars(const std::string& s) { int c = 0; for (unsigned char b : s) c += (b & 0xC0) != 0x80; return c; }

void Diamond(ImDrawList* dl, float x, float cy, float r, ImU32 c) {
    dl->AddQuadFilled(ImVec2(x + r, cy - r), ImVec2(x + 2 * r, cy), ImVec2(x + r, cy + r), ImVec2(x, cy), c);
}

// LP1's picture with the fill rule (Chris 2026-10-30: "if it doesn't fit then we blur")
void Background(ImDrawList* dl, float W, float H, float a) {
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(0, 0, 0, g_fromBlack ? 255 : (int)(255 * a)));
    ID3D11ShaderResourceView* pic = UiPicture("lp1\\intermission\\itmbg_00.png");
    ID3D11ShaderResourceView* blur = UiPicture("lp1\\intermission\\itmbg_00_blur.png");
    if (pic) {
        float asp = PictureAspect(pic), pw = H * asp, ph = H;
        if (pw > W) { pw = W; ph = W / asp; }
        float x0 = (W - pw) * 0.5f, y0 = (H - ph) * 0.5f;
        bool fits = fabsf(pw - W) < 2.f && fabsf(ph - H) < 2.f;
        if (!fits && blur) dl->AddImage((ImTextureID)blur, ImVec2(0, 0), ImVec2(W, H), ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32(150, 150, 150, 255), a));
        dl->AddImage((ImTextureID)pic, ImVec2(x0, y0), ImVec2(x0 + pw, y0 + ph), ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32(255, 255, 255, 255), a));
    }
    // LP1 darkens the room and lays a fine grid over it
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 9, 13, (int)(150 * a)));
    float step = H / 48.f;
    ImU32 g = IM_COL32(140, 190, 200, (int)(16 * a));
    for (float x = fmodf(W * 0.5f, step); x < W; x += step) dl->AddLine(ImVec2(x, 0), ImVec2(x, H), g);
    for (float y = 0; y < H; y += step) dl->AddLine(ImVec2(0, y), ImVec2(W, y), g);
}

}  // namespace

bool IntermissionVisible() { return g_enabled && Lp1IntermissionNow().up; }

void IntermissionFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    Lp1Intermission im = Lp1IntermissionNow();
    if (!im.up) return;
    if (im.mission != g_mission) {
        g_mission = im.mission;
        g_lastSeenMission = im.mission;
        g_t = 0.f;
        g_fromBlack = Lp1DemoHolding();   // Cine5 2026-11-25 (lp1_demo.cpp: the closing demos' black is still up)
        g_all = false;
        g_rd = Lp1ObjState();
        g_haveRd = Lp1RundownFor(im.mission, &g_rd);
        InputReset();
        Log("intermission: up for mission %d (%s, rundown %s, picture %s)", im.mission, g_rd.rdTitle.c_str(),
            g_haveRd ? g_rd.rdLang.c_str() : "missing (lpc\\lp1_objectives.json)",
            UiPicture("lp1\\intermission\\itmbg_00.png") ? "ok" : "missing (lp1_intermission.py)");
    }
    g_t += dt;
    float a = fminf(1.f, g_t * 2.5f);
    Background(dl, W, H, a);

    // layout: LP1's text column (16:9: from 23 % to 69 % of the width); 32:9: the left band
    float center = H * 16.f / 9.f, band = W > center + 2.f ? (W - center) * 0.5f : 0.f;
    bool wide = band >= H * 0.62f;
    float cx0 = (W - fminf(W, center)) * 0.5f, cw = fminf(W, center);
    float lx = wide ? H * 0.07f : cx0 + cw * 0.075f;
    float px = wide ? lx : cx0 + cw * 0.21f;
    float pw = wide ? band - H * 0.11f : cw * 0.52f;
    float top = H * 0.205f, bottom = H * 0.80f, pad = H * 0.03f;

    // heading (LP1: "Intermission" with its ring icon top left)
    float r = FontSize(Font::Title) * 0.36f, hy = H * 0.05f;
    dl->AddCircle(ImVec2(lx + r, hy + FontSize(Font::Title) * 0.55f), r, Alpha(col::Orange, a), 24, fmaxf(1.5f, H * 0.003f));
    dl->AddCircleFilled(ImVec2(lx + r, hy + FontSize(Font::Title) * 0.55f), r * 0.35f, Alpha(col::Orange, a), 16);
    float tx = lx + r * 2.f + H * 0.015f;
    Text(dl, Font::Title, ImVec2(tx, hy), Alpha(col::Ice, a), "INTERMISSION", FontSize(Font::Title) * 0.1f);
    AccentLine(dl, ImVec2(tx, hy + FontSize(Font::Title) * 1.3f), H * 0.2f, a);
    Text(dl, Font::Small, ImVec2(tx, H * 0.12f), Alpha(col::OrangeText, a), "LOST PLANET  -  BRIEFING");

    {   // the panel fits the whole briefing (laid out in full, so it doesn't grow while the text types)
        float lh0 = FontSize(Font::Body) * 1.28f, ind0 = H * 0.028f, need = FontSize(Font::Item) * 1.45f;
        const std::string* tx[3] = {&g_rd.rdObjective, &g_rd.rdDestination, &g_rd.rdOther};
        for (int i = 0; g_haveRd && i < 3; i++)
            if (!tx[i]->empty()) need += lh0 * (1 + (float)Wrap(Font::Body, *tx[i], pw - ind0).size()) + H * 0.012f;
        if (!g_haveRd) need += lh0 * 2.f;
        bottom = fminf(H * 0.80f, fmaxf(top + H * 0.30f, top + need + pad));
    }
    Panel(dl, ImVec2(px - pad, top - pad), ImVec2(px + pw + pad, bottom), a);
    float y = top;
    char mline[32];
    sprintf_s(mline, "MISSION %02d", im.mission);
    float ta = fminf(1.f, fmaxf(0.f, (g_t - 0.9f) * 3.f)) * a;
    Text(dl, Font::Item, ImVec2(px, y), Alpha(col::Ice, ta), mline, FontSize(Font::Item) * 0.08f);
    if (g_haveRd && !g_rd.rdTitle.empty()) {
        float mw = TextWidth(Font::Item, mline, FontSize(Font::Item) * 0.08f);
        Text(dl, Font::Body, ImVec2(px + mw + H * 0.02f, y + (FontSize(Font::Item) - FontSize(Font::Body)) * 0.7f),
             Alpha(col::IceDim, ta), g_rd.rdTitle.c_str());
    }
    y += FontSize(Font::Item) * 1.45f;

    // the rundown, typed out at LP1's pace
    const std::string* heads[3] = {&g_rd.rdHeadObjectives, &g_rd.rdHeadDestination, &g_rd.rdHeadOther};
    const std::string* texts[3] = {&g_rd.rdObjective, &g_rd.rdDestination, &g_rd.rdOther};
    int total = 0;
    for (int i = 0; i < 3; i++) total += Chars(*texts[i]);
    int budget = g_all ? total : (int)fmaxf(0.f, (g_t - kTextStart) * kCharsPerSec);
    if (budget >= total) g_all = true;
    float lh = FontSize(Font::Body) * 1.28f, ind = H * 0.028f;
    for (int i = 0; g_haveRd && i < 3; i++) {
        if (texts[i]->empty()) continue;
        if (budget <= 0 && !g_all) break;
        float cy = y + FontSize(Font::Body) * 0.55f;
        Diamond(dl, px, cy, FontSize(Font::Body) * 0.24f, Alpha(col::Orange, a));
        Text(dl, Font::Body, ImVec2(px + ind, y), Alpha(col::OrangeText, a), heads[i]->c_str());
        y += lh;
        int n = Chars(*texts[i]);
        std::string shown = budget >= n ? *texts[i] : Head(*texts[i], budget);
        budget -= n;
        // wrap the whole text, then cut the lines to what is typed so far (no jumping words)
        auto lines = Wrap(Font::Body, *texts[i], pw - ind);
        int left = Chars(shown);
        for (auto& ln : lines) {
            if (left <= 0 || y > bottom - lh) break;
            int c = Chars(ln);
            Text(dl, Font::Body, ImVec2(px + ind, y), Alpha(col::Ice, a), (c <= left ? ln : Head(ln, left)).c_str());
            left -= c + 1;
            y += lh;
        }
        y += H * 0.012f;
    }
    if (!g_haveRd)
        Text(dl, Font::Small, ImVec2(px, y), Alpha(col::Muted, a), "(LP1's briefing text isn't converted: run work\\lp1-port\\lp1_objectives.py)");

    // START MISSION (after the text, as LP1's "A : Start Mission")
    bool armed = g_t >= 1.0f && !im.starting;
    unsigned nav = armed ? in.nav : 0u;
    float bh = H * 0.06f, bw = fminf(pw + pad * 2.f, H * 0.46f), bx = wide ? lx - pad : px + pw + pad - bw, by = bottom + H * 0.04f;
    ImVec2 b0(bx, by), b1(bx + bw, by + bh);
    bool hov = in.showCursor && in.mouseX >= b0.x && in.mouseX < b1.x && in.mouseY >= b0.y && in.mouseY < b1.y;
    bool press = (nav & NavAccept) || (armed && in.click);
    if (!g_all) {
        if (press) { g_all = true; InputReset(); Lp1IntermissionSkip(); }   // Sound12: LP1's sounds follow (lp1_flow.cpp)
    } else {
        float ba = fminf(1.f, a), sel = 1.f;
        dl->AddRectFilled(b0, b1, Alpha(IM_COL32(255, 122, 26, hov ? 95 : 75), ba * sel));
        dl->AddRect(b0, b1, Alpha(col::Orange, ba));
        dl->AddRectFilled(ImVec2(b0.x, b1.y - H * 0.004f), b1, Alpha(col::Orange, ba));
        const char* label = im.starting ? "LOADING MISSION..." : "START MISSION";
        float lw = TextWidth(Font::Body, label);
        Text(dl, Font::Body, ImVec2(bx + (bw - lw) * 0.5f, by + (bh - FontSize(Font::Body)) * 0.5f), Alpha(col::OrangeText, ba), label);
        if (!im.starting && ((nav & NavAccept) || (armed && in.click && hov))) {
            Lp1IntermissionStart(in.pad ? "pad" : in.click ? "mouse" : "keyboard");
            InputReset();
        }
    }
    const char* hint = im.starting ? "Loading the mission..."
                     : !g_all ? (in.pad ? "A  show all" : "ENTER  show all")
                     : (in.pad ? "A  start mission" : "ENTER  start mission");
    Text(dl, Font::Small, ImVec2(wide ? lx - pad : px - pad, by + bh + H * 0.025f), Alpha(im.starting ? col::OrangeText : col::IceDim, a), hint);
    if (in.showCursor) {
        float s = H * 0.022f, mx = in.mouseX, my = in.mouseY;
        ImVec2 p[3] = {ImVec2(mx, my), ImVec2(mx, my + s), ImVec2(mx + s * 0.68f, my + s * 0.68f)};
        dl->AddTriangleFilled(p[0], p[1], p[2], col::Ice);
    }
}

bool IntermissionDoorGet(const char* what, double* v) {
    std::string w = what;
    Lp1Intermission im = Lp1IntermissionNow();
    if (w == "up") { *v = im.up ? im.mission : 0; return true; }
    if (w == "typed") { *v = im.up && g_all ? 1 : 0; return true; }
    if (w == "since") { *v = im.up ? im.since : -1; return true; }
    if (w == "last") { *v = g_lastSeenMission; return true; }
    return false;
}

bool IntermissionDoorSet(const char* what, double v) {
    std::string w = what;
    if (w == "up") return Lp1IntermissionTest((int)v);
    if (w == "start") { if (!Lp1IntermissionNow().up) return false; g_all = true; Lp1IntermissionStart("door"); return true; }
    if (w == "showall") { if (!g_all) Lp1IntermissionSkip(); g_all = true; return true; }
    return false;
}

}  // namespace ui
