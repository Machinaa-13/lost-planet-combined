// Mission map component (Atlas3, 2026-11-06). Interface and background: ui_map.h. Notes: notes\new-ui.md "Mission map".
#include "ui_map.h"
#include "ui_internal.h"
#include "ui_ingame.h"  // StatsPlayer (whose LPCStats.ini section)
#include <cmath>
#include <cstdio>
#include <map>

namespace ui {

namespace {

// ---------------------------------------------------------------- the converter's data (lpc\ui\map\lp2_map.txt)
struct MapData {
    bool tried = false, ok = false;
    float aspect = 915.f / 342.f;   // png width / height
    float wrap = 1.f;               // east-west repeat, fraction of the png width
    float u[7] = {}, v[7] = {};     // episode 1..6 marker, fractions of the png
    bool has[7] = {};
} g_map;

void LoadMap() {
    if (g_map.tried) return;
    g_map.tried = true;
    std::wstring f = g_gameDir + L"\\nativePC\\lpc\\ui\\map\\lp2_map.txt";
    FILE* fp = _wfopen(f.c_str(), L"rb");
    if (!fp) { Log("map: %ls missing (run work\\ui-assets\\mission_map.py)", f.c_str()); return; }
    char line[256];
    int n = 0;
    while (fgets(line, sizeof(line), fp)) {
        int ep, w, h;
        float a, b;
        if (sscanf_s(line, "size\t%d\t%d", &w, &h) == 2 && w > 0 && h > 0) g_map.aspect = (float)w / (float)h;
        else if (sscanf_s(line, "wrap\t%f", &a) == 1 && a > 0.5f && a <= 1.f) g_map.wrap = a;
        else if (sscanf_s(line, "ep\t%d\t%f\t%f", &ep, &a, &b) == 3 && ep >= 1 && ep <= 6) {
            g_map.u[ep] = a; g_map.v[ep] = b; g_map.has[ep] = true; n++;
        }
    }
    fclose(fp);
    g_map.ok = n > 0 && UiPicture("map\\lp2_worldmap.png") != nullptr;
    Log("map: %d episode markers, wrap %.4f, picture %s", n, g_map.wrap, g_map.ok ? "ok" : "missing");
}

// ---------------------------------------------------------------- LP2's save (guarded reads)
// cInfoGame (sInfoManager g 0x01852238, +0x3E0 mGame) +0x20F0 + (episode-1)*0x750 + (part-1)*0xB0 + difficulty:
// the best rank of that chapter on that difficulty. Written by uIdChapterResult::vfunc_05 0x00EC4F90 through
// 0x00EC3540 (keeps the max of the stored and the new rank from 0x00EC29B0); read by LP2's main menu CAMPAIGN page
// 0x00F08340 (shows 5 - value: 0 = S .. 4 = D, 5 = "-"), and 0x007E7EA0 (episode cleared on all 4 difficulties).
int ReadRankByte(int ep, int part, int diff) {
    __try {
        BYTE* im = *(BYTE**)0x01852238;
        if (!im) return 0;
        int v = im[0x3E0 + 0x20F0 + (ep - 1) * 0x750 + (part - 1) * 0xB0 + diff];
        return v <= 5 ? v : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

const int kParts[7] = {0, 3, 3, 3, 5, 3, 4};
const int kMenuToGame[4] = {3, 0, 1, 2};      // our menu (Easy, Normal, Hard, Extreme) -> LP2's difficulty value
const char* kGameDiffName[4] = {"Normal", "Hard", "Extreme", "Easy"};

std::wstring Wide(const std::string& s) {
    wchar_t w[256];
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 256);
    return w;
}
std::wstring StatsFile() { return g_gameDir + L"\\LPCStats.ini"; }
std::wstring RankSection() { return L"BestRank." + Wide(StatsPlayer()); }

int RankFromLetter(const wchar_t* s) {
    switch (s[0]) {
        case L'S': case L's': return 5;
        case L'A': case L'a': return 4;
        case L'B': case L'b': return 3;
        case L'C': case L'c': return 2;
        case L'D': case L'd': return 1;
    }
    return 0;
}

ImU32 RankColour(int r) { return r >= 5 ? col::Orange : r == 4 ? col::OrangeText : r > 0 ? col::Ice : col::Muted; }

float WrapNear(float x, float centre, float period) {  // the copy of x nearest to centre
    if (period <= 0.f) return x;
    float k = floorf((centre - x) / period + 0.5f);
    return x + k * period;
}

}  // namespace

// ---------------------------------------------------------------- ranks
int MapPartsOf(int episode) { return episode >= 1 && episode <= 6 ? kParts[episode] : 0; }

int MapRank(int episode, int part, int lp2Difficulty) {
    if (episode < 1 || episode > 6 || part < 1 || part > kParts[episode] || lp2Difficulty < 0 || lp2Difficulty > 3) return 0;
    return ReadRankByte(episode, part, lp2Difficulty);
}

int MapBestRank(int episode, int part, int* diffOut) {
    int best = 0, bd = -1;
    for (int i = 0; i < 4; i++) {  // Easy .. Extreme: on a tie the harder difficulty is the one named
        int d = kMenuToGame[i], r = MapRank(episode, part, d);
        if (r > 0 && r >= best) { best = r; bd = d; }
    }
    if (diffOut) *diffOut = bd;
    return best;
}

int MapClearedMask(int episode, int part) {
    int m = 0;
    for (int i = 0; i < 4; i++) if (MapRank(episode, part, kMenuToGame[i]) > 0) m |= 1 << i;
    return m;
}

const char* MapRankLetter(int rank) {
    static const char* k[] = {"", "D", "C", "B", "A", "S"};
    return rank >= 0 && rank <= 5 ? k[rank] : "";
}

int StagePart(const StageEntry& st) {
    if (st.game != 2 || st.tableIndex < 0 || st.tableIndex >= 0xC2) return 0;
    return ((const BYTE*)(0x017465F8 + st.tableIndex * 16))[2];
}

std::string StageRankKey(const StageEntry& st) {
    if (st.game == 2) { char k[32]; sprintf_s(k, "lp2_%d_%d", st.episode, StagePart(st)); return k; }
    size_t p = st.lp1Table.find("_s");  // "...\\lp1_s104.txt" style table name -> "lp1_s104"
    while (p != std::string::npos && !(p + 5 <= st.lp1Table.size() && isdigit((unsigned char)st.lp1Table[p + 2])))
        p = st.lp1Table.find("_s", p + 1);
    return p == std::string::npos ? std::string() : "lp1_" + st.lp1Table.substr(p + 1, 4);
}

int MapLp1Rank(const std::string& key) {
    if (key.empty()) return 0;
    wchar_t v[16];
    GetPrivateProfileStringW(RankSection().c_str(), Wide(key).c_str(), L"", v, 16, StatsFile().c_str());
    return RankFromLetter(v);
}

void MapRecordRank(const std::string& key, int rank) {
    if (key.empty() || rank < 1 || rank > 5) return;
    int old = MapLp1Rank(key);
    if (old >= rank) return;
    WritePrivateProfileStringW(RankSection().c_str(), Wide(key).c_str(), Wide(MapRankLetter(rank)).c_str(), StatsFile().c_str());
    Log("map: best rank %s = %s (was %s)", key.c_str(), MapRankLetter(rank), old ? MapRankLetter(old) : "none");
}

int StageBestRank(const StageEntry& st) {
    if (st.game == 2) return MapBestRank(st.episode, StagePart(st));
    return MapLp1Rank(StageRankKey(st));
}

bool MapAvailable() { LoadMap(); return g_map.ok; }

// ---------------------------------------------------------------- drawing
namespace {

// A row of rank boxes for an episode's chapters; the focused part gets the orange frame. Returns the width used.
float RankRow(ImDrawList* dl, ImVec2 pos, int ep, int focusPart, float box, float a, bool draw) {
    int n = MapPartsOf(ep);
    float gap = box * 0.18f, x = pos.x;
    for (int p = 1; p <= n; p++) {
        if (draw) {
            int r = MapBestRank(ep, p);
            ImVec2 b0(x, pos.y), b1(x + box, pos.y + box);
            bool foc = p == focusPart;
            dl->AddRectFilled(b0, b1, Alpha(foc ? IM_COL32(255, 122, 26, 70) : IM_COL32(20, 28, 38, 220), a));
            dl->AddRect(b0, b1, Alpha(foc ? col::Orange : col::SteelEdge, a), 0.f, 0, foc ? box * 0.07f : box * 0.035f);
            const char* s = r ? MapRankLetter(r) : "-";
            Font f = box > FontSize(Font::Item) * 1.1f ? Font::Item : Font::Body;
            float tw = TextWidth(f, s), fs = FontSize(f);
            Text(dl, f, ImVec2(x + (box - tw) * 0.5f, pos.y + (box - fs) * 0.5f), Alpha(RankColour(r), a), s);
        }
        x += box + gap;
    }
    return n ? x - gap - pos.x : 0.f;
}

}  // namespace

MapResult DrawMissionMap(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const MapFocus& f, float a, const InputFrame* in, bool compact) {
    MapResult res;
    LoadMap();
    float H = ImGui::GetIO().DisplaySize.y, dt = ImGui::GetIO().DeltaTime;
    float rh = p1.y - p0.y;
    if (rh < 8.f || p1.x - p0.x < 8.f) return res;
    Panel(dl, p0, p1, a);
    float pad = fminf(H * 0.012f, rh * 0.04f);
    ImVec2 m0(p0.x + pad, p0.y + pad), m1(p1.x - pad, p1.y - pad);
    float mw0 = m1.x - m0.x, mh0 = m1.y - m0.y;
    dl->PushClipRect(m0, m1, true);
    dl->AddRectFilled(m0, m1, Alpha(IM_COL32(6, 10, 15, 235), a));
    ID3D11ShaderResourceView* pic = g_map.ok ? UiPicture("map\\lp2_worldmap.png") : nullptr;
    if (!pic) {
        const char* t = "MAP NOT BUILT YET  -  run work\\ui-assets\\mission_map.py";
        Text(dl, Font::Small, ImVec2(m0.x + pad, (m0.y + m1.y - FontSize(Font::Small)) * 0.5f), Alpha(col::Muted, a), t);
        dl->PopClipRect();
        return res;
    }
    // the map covers the rect (height first; wider rects than the map's aspect fill the width), panned east-west
    float mh = mh0, mw = mh * g_map.aspect;
    if (mw < mw0) { mw = mw0; mh = mw / g_map.aspect; }
    float period = g_map.wrap * mw;
    float cx = (m0.x + m1.x) * 0.5f, cy = (m0.y + m1.y) * 0.5f;
    float y0 = cy - mh * 0.5f;
    // pan: the focused episode in the middle (eased; the short way round the planet)
    static float panU[2] = {-1.f, -1.f};
    float& pu = panU[compact ? 1 : 0];
    float targetU = f.episode >= 1 && f.episode <= 6 && g_map.has[f.episode] ? g_map.u[f.episode] : 0.5f;
    if (pu < 0.f) pu = targetU;
    float d = targetU - pu, w = g_map.wrap;
    d -= w * floorf(d / w + 0.5f);
    pu += d * (1.f - expf(-dt * 7.f));
    if (pu < 0.f) pu += w;
    if (pu > w) pu -= w;
    float x0 = cx - pu * mw;
    // map copies, steel tint (the png is grey); then veils: darker edges, dim top/bottom
    ImU32 tint = Alpha(IM_COL32(96, 116, 138, 255), a);  // steel; the png is grey, its ice caps near white
    for (int k = -2; k <= 2; k++) {
        float xa = x0 + k * period;
        if (xa > m1.x || xa + mw < m0.x) continue;
        dl->AddImage((ImTextureID)pic, ImVec2(xa, y0), ImVec2(xa + mw, y0 + mh), ImVec2(0, 0), ImVec2(1, 1), tint);
    }
    float vh = mh0 * 0.22f, vw = mw0 * 0.12f;
    ImU32 dk = Alpha(IM_COL32(6, 10, 15, 200), a), cl = Alpha(IM_COL32(6, 10, 15, 0), a);
    dl->AddRectFilledMultiColor(m0, ImVec2(m1.x, m0.y + vh), dk, dk, cl, cl);
    dl->AddRectFilledMultiColor(ImVec2(m0.x, m1.y - vh), m1, cl, cl, dk, dk);
    dl->AddRectFilledMultiColor(m0, ImVec2(m0.x + vw, m1.y), dk, cl, cl, dk);
    dl->AddRectFilledMultiColor(ImVec2(m1.x - vw, m0.y), m1, cl, dk, dk, cl);

    // markers
    float rr = fmaxf(H * 0.0045f, mh0 * 0.011f);
    double now = ImGui::GetTime();
    ImVec2 pos[7];
    for (int ep = 1; ep <= 6; ep++) {
        if (!g_map.has[ep]) continue;
        pos[ep] = ImVec2(WrapNear(x0 + g_map.u[ep] * mw, cx, period), y0 + g_map.v[ep] * mh);
    }
    bool lp1 = f.game == 1;
    int focusEp = lp1 ? 0 : f.episode;
    // hover / click
    if (in) {
        float best = rr * 3.2f;
        for (int ep = 1; ep <= 6; ep++) {
            if (!g_map.has[ep]) continue;
            float dx = in->mouseX - pos[ep].x, dy = in->mouseY - pos[ep].y, dd = sqrtf(dx * dx + dy * dy);
            if (dd < best && in->mouseX >= m0.x && in->mouseX <= m1.x && in->mouseY >= m0.y && in->mouseY <= m1.y) {
                best = dd; res.hoveredEpisode = ep;
            }
        }
        if (res.hoveredEpisode && in->click) res.clickedEpisode = res.hoveredEpisode;
    }
    // focus crosshair under the markers
    if (focusEp && g_map.has[focusEp]) {
        ImVec2 c = pos[focusEp];
        ImU32 ln = Alpha(col::Orange, a * 0.22f);
        dl->AddLine(ImVec2(m0.x, c.y), ImVec2(m1.x, c.y), ln, 1.f);
        dl->AddLine(ImVec2(c.x, m0.y), ImVec2(c.x, m1.y), ln, 1.f);
    }
    float fs = FontSize(Font::Small);
    for (int ep = 1; ep <= 6; ep++) {
        if (!g_map.has[ep] || ep == focusEp) continue;
        ImVec2 c = pos[ep];
        int cleared = 0;
        for (int p = 1; p <= kParts[ep]; p++) cleared += MapBestRank(ep, p) > 0;
        bool hov = ep == res.hoveredEpisode;
        float ma = lp1 ? a * 0.45f : a;
        dl->AddCircle(c, rr * 1.9f, Alpha(hov ? col::Ice : col::SteelEdge, ma), 24, hov ? 2.f : 1.5f);
        dl->AddCircleFilled(c, rr * 0.75f, Alpha(cleared ? col::Ice : col::IceDim, ma * (cleared ? 1.f : 0.7f)), 16);
        if (compact || lp1) continue;
        // small tag: "EP n" + the chapters' best ranks
        char t[48];
        int k = sprintf_s(t, "EP %d ", ep);
        for (int p = 1; p <= kParts[ep] && k < 40; p++) {
            int r = MapBestRank(ep, p);
            k += sprintf_s(t + k, sizeof(t) - k, "%s%s", p > 1 ? " " : "", r ? MapRankLetter(r) : "-");
        }
        float tw = TextWidth(Font::Small, t, fs * 0.06f);
        ImVec2 tp(c.x + rr * 2.6f, c.y - fs * 0.55f);
        if (tp.x + tw > m1.x - pad) tp.x = c.x - rr * 2.6f - tw;
        dl->AddRectFilled(ImVec2(tp.x - fs * 0.25f, tp.y - fs * 0.1f), ImVec2(tp.x + tw + fs * 0.25f, tp.y + fs * 1.1f),
                          Alpha(IM_COL32(9, 13, 19, 170), ma));
        Text(dl, Font::Small, tp, Alpha(hov ? col::Ice : cleared ? col::IceDim : col::Muted, ma), t, fs * 0.06f);
    }
    // the focused marker: orange, pulsing ring, corner brackets, and its card
    if (focusEp && g_map.has[focusEp]) {
        ImVec2 c = pos[focusEp];
        float ph = (float)fmod(now, 1.6) / 1.6f;
        dl->AddCircle(c, rr * (1.6f + ph * 2.6f), Alpha(col::Orange, a * (1.f - ph)), 32, 2.f);
        dl->AddCircle(c, rr * 1.9f, Alpha(col::Orange, a), 32, 2.f);
        dl->AddCircleFilled(c, rr * 0.95f, Alpha(col::Orange, a), 16);
        float b = rr * 3.4f, bl = rr * 1.2f;
        ImU32 bc = Alpha(col::OrangeText, a * 0.9f);
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2) {
                ImVec2 q(c.x + sx * b, c.y + sy * b);
                dl->AddLine(q, ImVec2(q.x - sx * bl, q.y), bc, 1.5f);
                dl->AddLine(q, ImVec2(q.x, q.y - sy * bl), bc, 1.5f);
            }
        // card
        char title[96];
        if (f.title && *f.title) sprintf_s(title, "%s", f.title);
        else sprintf_s(title, "EPISODE %d", focusEp);
        int bd = -1, best = f.part > 0 ? MapBestRank(focusEp, f.part, &bd) : 0;
        int mask = f.part > 0 ? MapClearedMask(focusEp, f.part) : 0;
        char bestLine[64];
        if (f.part <= 0) sprintf_s(bestLine, "Prologue: no rank");
        else if (best) sprintf_s(bestLine, "BEST RANK  %s  on %s", MapRankLetter(best), kGameDiffName[bd < 0 ? 0 : bd]);
        else sprintf_s(bestLine, "NOT CLEARED YET");
        float box = compact ? FontSize(Font::Body) * 1.35f : FontSize(Font::Item) * 1.35f;
        float cpad = fs * 0.7f;
        float rowW = RankRow(dl, ImVec2(0, 0), focusEp, f.part, box, a, false);
        float cw = fmaxf(fmaxf(TextWidth(Font::Body, title), rowW), TextWidth(Font::Small, bestLine, fs * 0.06f));
        cw = fmaxf(cw, TextWidth(Font::Small, "CLEARED  E  N  H  X", fs * 0.06f));
        float chh = cpad * 2.f + FontSize(Font::Body) * 1.25f + fs * 1.2f + box + cpad * 0.8f + fs * 1.25f + fs * 1.25f;
        bool withPic = f.picture && !compact && chh + cw * 9.f / 16.f + cpad <= mh0 - pad * 2.f;  // the picture only if it fits
        float picH = withPic ? cw * 9.f / 16.f : 0.f;
        if (withPic) chh += picH + cpad;
        float cwp = cw + cpad * 2.f;
        // right of the marker, or left when it doesn't fit or would cover another episode's marker there
        auto covers = [&](float x) {
            for (int e = 1; e <= 6; e++)
                if (e != focusEp && g_map.has[e] && pos[e].x > x - rr * 3.f && pos[e].x < x + cwp + rr * 3.f &&
                    pos[e].y > c.y - chh * 0.35f - rr * 3.f && pos[e].y < c.y + chh * 0.65f + rr * 3.f) return true;
            return false;
        };
        float xr = c.x + rr * 4.4f, xl = c.x - rr * 4.4f - cwp;
        bool fitR = xr + cwp <= m1.x - pad, fitL = xl >= m0.x + pad;
        ImVec2 c0(fitR && (!covers(xr) || !fitL || covers(xl)) ? xr : fitL ? xl : xr, c.y - chh * 0.35f);
        if (c0.x + cwp > m1.x - pad) c0.x = m1.x - pad - cwp;
        if (c0.x < m0.x + pad) c0.x = m0.x + pad;
        c0.y = fminf(fmaxf(c0.y, m0.y + pad), m1.y - pad - chh);
        ImVec2 c1(c0.x + cwp, c0.y + chh);
        dl->AddRectFilled(c0, c1, Alpha(IM_COL32(9, 13, 19, 228), a));
        dl->AddRect(c0, c1, Alpha(col::SteelEdge, a));
        dl->AddRectFilled(ImVec2(c0.x, c0.y), ImVec2(c0.x + H * 0.004f, c1.y), Alpha(col::Orange, a));  // orange edge
        float ty = c0.y + cpad, tx = c0.x + cpad;
        if (withPic) {
            float pa = PictureAspect(f.picture), ba = 16.f / 9.f;
            ImVec2 i0(tx, ty), i1(tx + cw, ty + picH);
            if (fabsf(pa - ba) < 0.05f) dl->AddImage((ImTextureID)f.picture, i0, i1, ImVec2(0, 0), ImVec2(1, 1), Alpha(IM_COL32_WHITE, a));
            else {  // LP2's round menu pictures: centre crop
                float v = 0.5f * (1.f - pa / ba);
                dl->AddImage((ImTextureID)f.picture, i0, i1, ImVec2(0.f, v), ImVec2(1.f, 1.f - v), Alpha(IM_COL32_WHITE, a));
            }
            ty += picH + cpad;
        }
        Text(dl, Font::Body, ImVec2(tx, ty), Alpha(col::Ice, a), title);
        ty += FontSize(Font::Body) * 1.25f;
        Text(dl, Font::Small, ImVec2(tx, ty), Alpha(col::Muted, a), "CHAPTERS  -  BEST RANK", fs * 0.06f);
        ty += fs * 1.2f;
        RankRow(dl, ImVec2(tx, ty), focusEp, f.part, box, a, true);
        ty += box + cpad * 0.8f;
        Text(dl, Font::Small, ImVec2(tx, ty), Alpha(best ? col::OrangeText : col::IceDim, a), bestLine, fs * 0.06f);
        ty += fs * 1.25f;
        // cleared on: E N H X pips (our menu order)
        float x = tx + Text(dl, Font::Small, ImVec2(tx, ty), Alpha(col::Muted, a), "CLEARED  ", fs * 0.06f);
        static const char* kD[] = {"E", "N", "H", "X"};
        for (int i = 0; i < 4; i++)
            x += Text(dl, Font::Small, ImVec2(x, ty), Alpha((mask >> i) & 1 ? col::Orange : col::SteelEdge, a), kD[i], fs * 0.06f) + fs * 0.6f;
    }
    // caption top left, rank key bottom right (full view)
    float cap = Text(dl, Font::Small, ImVec2(m0.x + pad, m0.y + pad * 0.6f), Alpha(col::IceDim, a), "E.D.N. III", fs * 0.12f);
    AccentLine(dl, ImVec2(m0.x + pad, m0.y + pad * 0.6f + fs * 1.15f), cap, a);
    if (lp1) {
        const char* t = "LOST PLANET: 50 years earlier on the same planet. Its mission locations aren't placed on this map yet.";
        dl->AddText(GetFont(Font::Small), fs, ImVec2(m0.x + pad, m1.y - pad - fs * 2.4f), Alpha(col::IceDim, a), t, nullptr,
                    mw0 - pad * 2.f);
    } else if (!compact) {
        const char* t = "BEST RANK  S  A  B  C  D     -  not cleared";
        float tw = TextWidth(Font::Small, t, fs * 0.06f);
        Text(dl, Font::Small, ImVec2(m1.x - pad - tw, m1.y - pad - fs * 1.1f), Alpha(col::Muted, a), t, fs * 0.06f);
    }
    dl->PopClipRect();
    // thin frame + orange corner ticks (our panel look)
    dl->AddRect(m0, m1, Alpha(col::SteelEdge, a));
    float tk = H * 0.018f;
    ImU32 oc = Alpha(col::Orange, a);
    dl->AddLine(m0, ImVec2(m0.x + tk, m0.y), oc, 2.f);
    dl->AddLine(m0, ImVec2(m0.x, m0.y + tk), oc, 2.f);
    dl->AddLine(m1, ImVec2(m1.x - tk, m1.y), oc, 2.f);
    dl->AddLine(m1, ImVec2(m1.x, m1.y - tk), oc, 2.f);
    return res;
}

}  // namespace ui
