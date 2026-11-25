// LP1's hint screens drawn in our style (Hint, 2026-11-24). Game side and data: lp1\lp1_hints.h / .cpp.
// LP1 (uIdExposition00, shots work\scratch\hint\lp1_page*.png): the game dimmed (black 0xB0), an orange title bar,
// the page text left, the picture right (the controller with orange callout lines to the button labels on the VS pages,
// the two data posts on page 1), "(Default Setting)" bottom right on the VS pages and "(A):Back to Game" at the bottom;
// no HUD. Ours: the same parts as a Halo 3 style steel card in the middle 16:9 (32:9: the sides stay dimmed), LP1's
// text and pictures (lpc\lp1_hints.json, lpc\ui\lp1hint\*.png), button glyphs as controller letters or, with keyboard
// and mouse, the key LP2's key config has for that action. Closes on A / Enter / Space / the A key / left click (LP1's
// keys + mouse); pages 7 / 8 flip with X / right click / Q / E / LB / RB.
#include "ui_internal.h"
#include "../lp1/lp1_hints.h"
#include "ui_keys.h"
#include <cmath>
#include <cstring>

namespace ui {
namespace {

// LP1 button glyph n (MSG1 code 282 n) -> controller label, LP2 key-config entry for keyboard players (-1 none).
// 0 A, 2 X, 3 Y, 4 LS seen on LP1's pages (game\LP1g shots); 1, 5..9 from the pages' wording (GAB-25M / L-P-9999).
struct GlyphDef { const char* pad; ImU32 colour; int cfg; const char* kbText; };
const GlyphDef kGlyph[10] = {
    {"A", IM_COL32(96, 178, 66, 255), 19, nullptr},      // JUMP (hover, accelerate, descend)
    {"B", IM_COL32(214, 64, 48, 255), 36, nullptr},      // AVOID
    {"X", IM_COL32(52, 118, 214, 255), 11, nullptr},     // STRIKE (VS saw, smoke, brake, drill dash)
    {"Y", IM_COL32(226, 190, 40, 255), 37, nullptr},     // DASH (dash, long jump, transform, ascend)
    {"LS", IM_COL32(92, 96, 112, 255), -1, "WASD"},      // the move stick
    {"RS", IM_COL32(92, 96, 112, 255), -1, "MOUSE"},
    {"LB", IM_COL32(92, 96, 112, 255), 8, nullptr},
    {"RB", IM_COL32(92, 96, 112, 255), 12, nullptr},
    {"RT", IM_COL32(92, 96, 112, 255), 7, nullptr},      // SHOT
    {"LT", IM_COL32(92, 96, 112, 255), 8, nullptr},      // GRENADE (the left weapon)
};

unsigned CfgWord(int i) {   // LP2's key config entry i (sInfoManager +0x68), 0xFFFFFFFF none / unreadable
    __try {
        BYTE* im = *(BYTE**)0x01852238;
        return im ? *(unsigned*)(im + 0x68 + i * 4) : 0xFFFFFFFF;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0xFFFFFFFF; }
}
std::string KeyOf(int g) {   // keyboard text for glyph g from LP2's live key config (sInfoManager +0x68)
    if (g < 0 || g > 9) return "?";
    if (kGlyph[g].kbText) return kGlyph[g].kbText;
    unsigned c = kGlyph[g].cfg >= 0 ? CfgWord(kGlyph[g].cfg) : 0xFFFFFFFF;
    if (c == 0xFFFFFFFF) return kGlyph[g].pad;
    int key = (int)c;
    if (c & 0x80000000u) {
        switch (c & 0xFF) { case 3: key = 1; break; case 4: key = 2; break; case 5: key = 4; break;
                            case 0xC: key = kKeyWheelUp; break; case 0xD: key = kKeyWheelDown; break; default: return kGlyph[g].pad; }
    }
    return KeyDisplayName(key);
}

float GlyphWidth(int g, bool kb, float fs) {
    if (!kb) return fs * (strlen(kGlyph[g].pad) > 1 ? 1.55f : 1.1f);
    return TextWidth(Font::Small, KeyOf(g).c_str()) + fs * 0.55f;
}
void DrawGlyph(ImDrawList* dl, int g, bool kb, float x, float y, float fs, float a) {
    if (g < 0 || g > 9) return;
    float sh = FontSize(Font::Small);
    if (!kb) {   // a controller button: coloured disc (sticks / bumpers / triggers: a grey pill), white letter
        const char* t = kGlyph[g].pad;
        float w = GlyphWidth(g, false, fs) - fs * 0.12f, h = fs * 1.0f, cy = y + fs * 0.5f;
        dl->AddRectFilled(ImVec2(x, cy - h * 0.5f), ImVec2(x + w, cy + h * 0.5f), Alpha(kGlyph[g].colour, a), h * 0.5f);
        Text(dl, Font::Small, ImVec2(x + (w - TextWidth(Font::Small, t)) * 0.5f, cy - sh * 0.5f), Alpha(col::Ice, a), t);
        return;
    }
    std::string k = KeyOf(g);
    float w = GlyphWidth(g, true, fs) - fs * 0.12f, bh = sh * 1.15f, by = y + (fs - bh) * 0.5f;
    dl->AddRect(ImVec2(x, by), ImVec2(x + w, by + bh), Alpha(col::Orange, a), fs * 0.12f, 0, fs * 0.07f);
    Text(dl, Font::Small, ImVec2(x + (w - TextWidth(Font::Small, k.c_str())) * 0.5f, by + (bh - sh) * 0.5f), Alpha(col::Ice, a), k.c_str());
}

// one LP1 line: words and <Gn> glyphs, wrapped at w; returns the height used (dl null = measure)
float Flow(ImDrawList* dl, Font f, float x, float y, float w, ImU32 c, const std::string& s, bool kb, float a) {
    ImFont* font = GetFont(f);
    float fs = FontSize(f), lh = fs * 1.3f, cx = x, cy = y, sp = font->CalcTextSizeA(fs, FLT_MAX, 0.f, " ").x;
    size_t i = 0;
    while (i < s.size()) {
        int g = -1;
        std::string tok;
        if (s.compare(i, 2, "<G") == 0 && s.find('>', i) != std::string::npos) {
            size_t e = s.find('>', i);
            g = atoi(s.c_str() + i + 2);
            i = e + 1;
        } else {
            size_t e = i;
            while (e < s.size() && s[e] != ' ' && s.compare(e, 2, "<G") != 0) e++;
            tok = s.substr(i, e - i);
            i = e;
        }
        bool space = i < s.size() && s[i] == ' ';
        while (i < s.size() && s[i] == ' ') i++;
        float tw = g >= 0 ? GlyphWidth(g, kb, fs) : font->CalcTextSizeA(fs, FLT_MAX, 0.f, tok.c_str()).x;
        if (cx + tw > x + w && cx > x) { cx = x; cy += lh; }
        if (dl) {
            if (g >= 0) DrawGlyph(dl, g, kb, cx, cy, fs, a);
            else dl->AddText(font, fs, ImVec2(floorf(cx), floorf(cy)), c, tok.c_str());
        }
        cx += tw + (space ? sp : 0.f);
    }
    return cy - y + lh;
}

void Picture(ImDrawList* dl, const char* rel, ImVec2 a, ImVec2 b, float alpha) {
    if (auto* srv = UiPicture(rel)) dl->AddImage((ImTextureID)srv, a, b, ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32_WHITE, alpha));
}

std::string Plain(std::string s) {   // LP1's "<G0>:Back to Game" -> "Back to Game" (we draw the key ourselves)
    while (s.compare(0, 2, "<G") == 0 && s.find('>') != std::string::npos) s.erase(0, s.find('>') + 1);
    while (!s.empty() && (s[0] == ':' || s[0] == ' ')) s.erase(0, 1);
    return s;
}

bool g_aWas, g_xWas, g_lmbWas;
float g_lastAge = 99.f;
bool KeyEdge(int vk, bool* was) {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool down = pid == GetCurrentProcessId() && (GetAsyncKeyState(vk) & 0x8000);
    bool edge = down && !*was;
    *was = down;
    return edge;
}

}  // namespace
}  // namespace ui

using namespace ui;

bool Lp1HintCardVisible() { return g_enabled && Lp1HintVisible(); }
bool Lp1HintCardModal() { return g_enabled && Lp1HintModal(); }

void Lp1HintFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in) {
    Lp1HintPage pg;
    float age = 0.f;
    bool closing = false;
    if (!Lp1HintView(&pg, &age, &closing)) return;
    static float fade;
    if (age < g_lastAge) fade = 0.f;   // a new card
    g_lastAge = age;
    fade = closing ? fmaxf(0.f, fade - dt * 3.f) : fminf(1.f, fade + dt * 6.f);
    float a = fade;
    // input (LP1 0x009590D0 state 3: pad A, mouse left, Enter, the A key; ours + Space / Start as accept)
    // co-op (Chris 2026-11-24): a local card that doesn't take the input; the same keys close it and also reach the
    // game (Space jumps, a click fires); the mouse isn't ours there, so the left button is read directly
    const bool coop = Lp1HintCoopCard();
    bool aKey = KeyEdge('A', &g_aWas), xKey = KeyEdge('X', &g_xWas), lmb = KeyEdge(VK_LBUTTON, &g_lmbWas);
    bool click = coop ? lmb : in.click;
    if (!closing && age > 0.15f) {
        if ((in.nav & NavAccept) || click || aKey)
            Lp1HintDismiss(click ? "left click" : aKey ? "the A key" : in.pad ? "pad A" : "Enter / Space");
        else if ((pg.page == 7 || pg.page == 8) && (in.rclick || xKey || (in.nav & (NavPrev | NavNext)))) Lp1HintFlip();
    }
    const Lp1HintText& tx = Lp1HintStrings();
    bool kb = !in.pad;
    // the game dimmed (LP1: black at 0xB0 over the whole screen)
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(4, 7, 11, (int)((coop ? 70 : 176) * a)));  // co-op: you still see the fight
    // LP1's 1280 x 720 layout in the middle 16:9
    float s = fminf(W / 1280.f, H / 720.f), ox = (W - 1280.f * s) * 0.5f, oy = (H - 720.f * s) * 0.5f;
    auto P = [&](float x, float y) { return ImVec2(ox + x * s, oy + y * s + (1.f - a) * 12.f * s); };
    ImVec2 c0 = P(112, 78), c1 = P(1168, 652);
    Panel(dl, c0, c1, a);
    // title bar: orange strip as LP1's, the page title in ice white
    dl->AddRectFilledMultiColor(P(112, 82), P(1168, 128), Alpha(IM_COL32(255, 122, 26, 150), a), Alpha(IM_COL32(255, 122, 26, 40), a),
                                Alpha(IM_COL32(255, 122, 26, 40), a), Alpha(IM_COL32(255, 122, 26, 150), a));
    float tfs = FontSize(Font::Item);
    Text(dl, Font::Small, ImVec2(P(140, 0).x, P(0, 105).y - FontSize(Font::Small) * 0.5f), Alpha(col::Orange, a), "HINT",
         FontSize(Font::Small) * 0.2f);
    Text(dl, Font::Item, ImVec2(P(140, 0).x + TextWidth(Font::Small, "HINT", FontSize(Font::Small) * 0.2f) + tfs * 0.8f,
                                P(0, 105).y - tfs * 0.5f), Alpha(col::Ice, a), pg.title.c_str());
    AccentLine(dl, P(112, 128), 1056.f * s, a);
    // text: left column (whole width on page 2, which has no picture)
    bool pic = !pg.art.empty();
    float tx0 = 144.f, tw = pic ? (pg.art == "post" ? 590.f : 430.f) : 990.f;
    float y = P(0, 160).y;
    for (auto& ln : pg.lines) {
        if (ln.text.empty()) { y += FontSize(Font::Body) * 0.7f; continue; }
        Font f = ln.head ? Font::Item : Font::Body;
        float ind = ln.head ? 0.f : (ln.indent > 0 ? 16.f : 0.f);
        y += Flow(dl, f, P(tx0 + ind, 0).x, y, (tw - ind) * s, Alpha(ln.head ? col::Ice : col::IceDim, a), ln.text, kb, a);
    }
    // picture: LP1's art, at LP1's places
    if (pg.art == "post") {
        Picture(dl, "lp1hint\\post_off.png", P(726, 300), P(726 + 130 * 0.98f, 300 + 208 * 0.98f), a);
        Picture(dl, "lp1hint\\post_on.png", P(890, 194), P(890 + 237 * 0.98f, 194 + 321 * 0.98f), a);
    } else if (pg.art == "pad") {
        ImVec2 p0 = P(552, 258), p1 = P(552 + 331 * 0.98f, 258 + 234 * 0.98f);
        Picture(dl, "lp1hint\\pad.png", p0, p1, a);
        // callouts: orange line from the button to the label at the right edge (LP1's bars), top to bottom
        int n = (int)pg.callouts.size();
        for (int i = 0; i < n; i++) {
            const auto& c = pg.callouts[i];
            // LP1's bars 010_bar_0 / _1 / _2 sit at y 222 / 278 / 334 (shots of pages 3 and 6); others: in order
            float ly = c.bar >= 0 && c.bar <= 2 ? 222.f + c.bar * 56.f : 222.f + i * 56.f;
            ImVec2 lab = P(1136, ly);
            float lw = TextWidth(Font::Body, c.label.c_str());
            Text(dl, Font::Body, ImVec2(lab.x - lw, lab.y - FontSize(Font::Body)), Alpha(col::Ice, a), c.label.c_str());
            ImVec2 l0 = P(1136, ly + 16), l1 = P(860, ly + 16);
            dl->AddLine(l0, l1, Alpha(col::Orange, a), fmaxf(1.f, 1.6f * s));
            if (c.glyph >= 0 && c.glyph < 10 && tx.havePoint[c.glyph]) {
                ImVec2 b(p0.x + (p1.x - p0.x) * tx.padPoint[c.glyph][0], p0.y + (p1.y - p0.y) * tx.padPoint[c.glyph][1]);
                ImVec2 knee(b.x, l1.y);
                dl->AddLine(l1, knee, Alpha(col::Orange, a), fmaxf(1.f, 1.6f * s));
                dl->AddLine(knee, b, Alpha(col::Orange, a), fmaxf(1.f, 1.6f * s));
                dl->AddCircle(b, 7.f * s, Alpha(col::Orange, a), 16, fmaxf(1.f, 1.6f * s));
            }
        }
        if (kb) Text(dl, Font::Small, ImVec2(p0.x, p1.y + 6.f * s), Alpha(col::Muted, a), "Keyboard: the keys in the text are yours (Settings > KEYBINDS)");
    }
    if (pg.defaultSetting && !tx.defaultSetting.empty()) {
        float w = TextWidth(Font::Body, tx.defaultSetting.c_str());
        Text(dl, Font::Body, ImVec2(P(1136, 0).x - w, P(0, 552).y), Alpha(col::IceDim, a), tx.defaultSetting.c_str());
    }
    // footer: the close key (and the page keys on the GAB-25M pages), as LP1 at the bottom centre
    float fy = P(0, 612).y, fs = FontSize(Font::Body);
    std::string back = Plain(tx.back.empty() ? "Back to Game" : tx.back);
    bool two = pg.page == 7 || pg.page == 8;
    std::string other = two ? Plain(pg.page == 7 ? tx.next : tx.prev) : "";
    float gw = GlyphWidth(0, kb, fs), w1 = gw + fs * 0.3f + TextWidth(Font::Body, back.c_str());
    float w2 = two ? GlyphWidth(2, kb, fs) + fs * 0.3f + TextWidth(Font::Body, other.c_str()) + fs * 2.f : 0.f;
    float fx = P(640, 0).x - (w1 + w2) * 0.5f;
    if (kb) {   // keyboard: ENTER box (LP1's own keys: Enter, Space, A; mouse: click)
        float kw = TextWidth(Font::Small, "ENTER") + fs * 0.55f, sh = FontSize(Font::Small), bh = sh * 1.15f, by = fy + (fs - bh) * 0.5f;
        dl->AddRect(ImVec2(fx, by), ImVec2(fx + kw, by + bh), Alpha(col::Orange, a), fs * 0.12f, 0, fs * 0.07f);
        Text(dl, Font::Small, ImVec2(fx + fs * 0.27f, by + (bh - sh) * 0.5f), Alpha(col::Ice, a), "ENTER");
        gw = kw;
    } else DrawGlyph(dl, 0, false, fx, fy, fs, a);
    Text(dl, Font::Body, ImVec2(fx + gw + fs * 0.3f, fy), Alpha(col::Ice, a), back.c_str());
    if (two) {
        float x2 = fx + w1 + fs * 2.f;
        DrawGlyph(dl, 2, false, x2, fy, fs, a);
        Text(dl, Font::Body, ImVec2(x2 + GlyphWidth(2, false, fs) + fs * 0.3f, fy), Alpha(col::Ice, a), other.c_str());
    }
    if (coop) {   // co-op: say why nothing stopped
        const char* note = "CO-OP: THE GAME KEEPS RUNNING";
        Text(dl, Font::Small, ImVec2(P(1136, 0).x - TextWidth(Font::Small, note, FontSize(Font::Small) * 0.15f), P(0, 98).y),
             Alpha(col::Ice, a * 0.8f), note, FontSize(Font::Small) * 0.15f);
    }
    if (!coop && in.showCursor) {   // the mouse can close it too: our cursor
        ImVec2 m(in.mouseX, in.mouseY);
        dl->AddTriangleFilled(m, ImVec2(m.x, m.y + 18.f * s), ImVec2(m.x + 12.f * s, m.y + 13.f * s), Alpha(col::Ice, a));
    }
}
