// Mission map component (Atlas3, 2026-11-06). Interface and background: ui_map.h. Notes: notes\new-ui.md "Mission map".
#include "ui_map.h"
#include "ui_internal.h"
#include "ui_ingame.h"  // StatsPlayer (whose LPCStats.ini section)
#include "../dev/construct_profile.h"   // Forge9m 2026-12-22: Construct records no ranks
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
    if (CProfileNoProgress()) { CProfileRefused("rank"); return; }   // Forge9m 2026-12-22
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
            dl->AddRectFilled(b0, b1, Alpha(foc ? WithA(col::Orange, 70) : WithA(col::RowFill, 220), a));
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
    // Atlas3 2026-11-06: a header strip above the map: "E.D.N. III" left, the rank legend right (outside the map)
    float hfs = FontSize(Font::Small), hdr = hfs * 1.9f;
    {
        float hy = p0.y + pad * 0.5f + (hdr - hfs) * 0.5f;
        float cap = Text(dl, Font::Small, ImVec2(p0.x + pad * 1.5f, hy), Alpha(col::IceDim, a), "E.D.N. III", hfs * 0.12f);
        AccentLine(dl, ImVec2(p0.x + pad * 1.5f, hy + hfs * 1.12f), cap, a);
        if (!compact && f.game != 1) {
            const char* legends[] = {"BEST RANK   S  A  B  C  D     -  not cleared", "S  A  B  C  D    -  not cleared"};
            float room = (p1.x - pad * 1.5f) - (p0.x + pad * 1.5f + cap + hfs * 2.f);
            for (const char* t : legends) {
                float tw = TextWidth(Font::Small, t, hfs * 0.06f);
                if (tw > room) continue;
                Text(dl, Font::Small, ImVec2(p1.x - pad * 1.5f - tw, hy), Alpha(col::Muted, a), t, hfs * 0.06f);
                break;
            }
        }
    }
    ImVec2 m0(p0.x + pad, p0.y + pad + hdr), m1(p1.x - pad, p1.y - pad);
    float mw0 = m1.x - m0.x, mh0 = m1.y - m0.y;
    dl->PushClipRect(m0, m1, true);
    dl->AddRectFilled(m0, m1, Alpha(WithA(col::Shade, 235), a));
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
    ImU32 tint = Alpha(col::MapTint, a);  // steel; the png is grey, its ice caps near white
    for (int k = -2; k <= 2; k++) {
        float xa = x0 + k * period;
        if (xa > m1.x || xa + mw < m0.x) continue;
        dl->AddImage((ImTextureID)pic, ImVec2(xa, y0), ImVec2(xa + mw, y0 + mh), ImVec2(0, 0), ImVec2(1, 1), tint);
    }
    float vh = mh0 * 0.22f, vw = mw0 * 0.12f;
    ImU32 dk = Alpha(WithA(col::Shade, 200), a), cl = Alpha(WithA(col::Shade, 0), a);
    dl->AddRectFilledMultiColor(m0, ImVec2(m1.x, m0.y + vh), dk, dk, cl, cl);
    dl->AddRectFilledMultiColor(ImVec2(m0.x, m1.y - vh), m1, cl, cl, dk, dk);
    dl->AddRectFilledMultiColor(m0, ImVec2(m0.x + vw, m1.y), dk, cl, cl, dk);
    dl->AddRectFilledMultiColor(ImVec2(m1.x - vw, m0.y), m1, cl, dk, dk, cl);

    // Atlas3 2026-11-06 (lead's 16:9 review): layout first, then drawing. The focus card goes where it covers no other
    // marker (right / left / below / above the marker, never over the focus marker); the other markers' tags take a
    // free spot around their marker (right / left / above / below) clear of the card, the markers and each other, or
    // are left out. The legend lives in the frame header, outside the map.
    float rr = fmaxf(H * 0.0045f, mh0 * 0.011f);
    double now = ImGui::GetTime();
    ImVec2 pos[7];
    for (int ep = 1; ep <= 6; ep++) {
        if (!g_map.has[ep]) continue;
        pos[ep] = ImVec2(WrapNear(x0 + g_map.u[ep] * mw, cx, period), y0 + g_map.v[ep] * mh);
    }
    bool lp1 = f.game == 1;
    int focusEp = lp1 || !(f.episode >= 1 && f.episode <= 6 && g_map.has[f.episode]) ? 0 : f.episode;
    float fs = FontSize(Font::Small);
    struct Box { float x0, y0, x1, y1; };
    auto hit = [](const Box& p, const Box& q) { return p.x0 < q.x1 && q.x0 < p.x1 && p.y0 < q.y1 && q.y0 < p.y1; };
    auto around = [&](int e, float r) { return Box{pos[e].x - r, pos[e].y - r, pos[e].x + r, pos[e].y + r}; };
    Box inner{m0.x + pad * 0.5f, m0.y + pad * 0.5f, m1.x - pad * 0.5f, m1.y - pad * 0.5f};
    auto inside = [&](const Box& b) { return b.x0 >= inner.x0 && b.y0 >= inner.y0 && b.x1 <= inner.x1 && b.y1 <= inner.y1; };

    // ---- the focus card: size, then the side with free space
    char title[96] = "", bestLine[64] = "";
    int bd = -1, best = 0, mask = 0;
    float box = 0.f, cpad = fs * 0.7f, cw = 0.f, chh = 0.f, cwp = 0.f, picH = 0.f;
    bool withPic = false;
    Box card{0, 0, 0, 0};
    if (focusEp) {
        ImVec2 c = pos[focusEp];
        if (f.title && *f.title) sprintf_s(title, "%s", f.title);
        else sprintf_s(title, "EPISODE %d", focusEp);
        best = f.part > 0 ? MapBestRank(focusEp, f.part, &bd) : 0;
        mask = f.part > 0 ? MapClearedMask(focusEp, f.part) : 0;
        if (f.part <= 0) sprintf_s(bestLine, "Prologue: no rank");
        else if (best) sprintf_s(bestLine, "BEST RANK  %s  on %s", MapRankLetter(best), kGameDiffName[bd < 0 ? 0 : bd]);
        else sprintf_s(bestLine, "NOT CLEARED YET");
        box = compact ? FontSize(Font::Body) * 1.35f : FontSize(Font::Item) * 1.35f;
        float rowW = RankRow(dl, ImVec2(0, 0), focusEp, f.part, box, a, false);
        cw = fmaxf(fmaxf(TextWidth(Font::Body, title), rowW), TextWidth(Font::Small, bestLine, fs * 0.06f));
        cw = fmaxf(cw, TextWidth(Font::Small, "CHAPTERS  -  BEST RANK", fs * 0.06f));
        chh = cpad * 2.f + FontSize(Font::Body) * 1.25f + fs * 1.2f + box + cpad * 0.8f + fs * 1.25f + fs * 1.25f;
        withPic = f.picture && !compact && chh + cw * 9.f / 16.f + cpad <= (inner.y1 - inner.y0) * 0.92f;  // only if it fits
        picH = withPic ? cw * 9.f / 16.f : 0.f;
        if (withPic) chh += picH + cpad;
        cwp = cw + cpad * 2.f;
        float gap = rr * 4.6f;  // clear of the focus marker's brackets
        float cyMid = c.y - chh * 0.35f;
        Box cand[] = {
            {c.x + gap, cyMid, c.x + gap + cwp, cyMid + chh},                         // right
            {c.x - gap - cwp, cyMid, c.x - gap, cyMid + chh},                         // left
            {c.x - cwp * 0.5f, c.y + gap, c.x + cwp * 0.5f, c.y + gap + chh},          // below
            {c.x - cwp * 0.5f, c.y - gap - chh, c.x + cwp * 0.5f, c.y - gap},          // above
            {c.x + gap, c.y - chh + gap, c.x + gap + cwp, c.y + gap},                  // right, raised
            {c.x - gap - cwp, c.y - chh + gap, c.x - gap, c.y + gap},                  // left, raised
        };
        Box focusB = around(focusEp, gap * 0.92f);
        float bestScore = 1e9f;
        for (Box b : cand) {
            // slide into the map, keeping the side
            float dy = fmaxf(inner.y0 - b.y0, 0.f) - fmaxf(b.y1 - inner.y1, 0.f);
            float dx = fmaxf(inner.x0 - b.x0, 0.f) - fmaxf(b.x1 - inner.x1, 0.f);
            b.y0 += dy; b.y1 += dy; b.x0 += dx; b.x1 += dx;
            float score = 0.f;
            if (!inside(b)) score += 500.f;
            if (hit(b, focusB)) score += 1000.f;
            for (int e = 1; e <= 6; e++)
                if (e != focusEp && g_map.has[e] && hit(b, around(e, rr * 2.4f))) score += 100.f;
            score += fabsf(dx) + fabsf(dy) * 0.25f;  // prefer spots that needed little sliding
            if (score < bestScore) { bestScore = score; card = b; }
        }
    }

    // ---- tags of the other markers ("EP n S A -"), placed clear of everything else
    struct Tag { Box b; char t[48]; bool on; } tags[7] = {};
    if (!compact && !lp1) {
        Box placed[7];
        int np = 0;
        for (int ep = 1; ep <= 6; ep++) {
            Tag& tg = tags[ep];
            if (!g_map.has[ep] || ep == focusEp) continue;
            int k = sprintf_s(tg.t, "EP %d ", ep);
            for (int p = 1; p <= kParts[ep] && k < 40; p++) {
                int r = MapBestRank(ep, p);
                k += sprintf_s(tg.t + k, sizeof(tg.t) - k, "%s%s", p > 1 ? " " : "", r ? MapRankLetter(r) : "-");
            }
            float tw = TextWidth(Font::Small, tg.t, fs * 0.06f) + fs * 0.5f, th = fs * 1.2f;
            ImVec2 c = pos[ep];
            float g = rr * 2.6f;
            Box cand[] = {{c.x + g, c.y - th * 0.5f, c.x + g + tw, c.y + th * 0.5f},
                          {c.x - g - tw, c.y - th * 0.5f, c.x - g, c.y + th * 0.5f},
                          {c.x - tw * 0.5f, c.y - g - th, c.x + tw * 0.5f, c.y - g},
                          {c.x - tw * 0.5f, c.y + g, c.x + tw * 0.5f, c.y + g + th}};
            for (const Box& b : cand) {
                bool ok = inside(b) && !(focusEp && (hit(b, card) || hit(b, around(focusEp, rr * 4.f))));
                for (int e = 1; ok && e <= 6; e++)
                    if (g_map.has[e] && e != ep && hit(b, around(e, rr * 2.2f))) ok = false;
                for (int i = 0; ok && i < np; i++)
                    if (hit(b, placed[i])) ok = false;
                if (ok) { tg.b = b; tg.on = true; placed[np++] = b; break; }
            }
        }
    }

    // hover / click (a marker hidden under the card doesn't take the mouse)
    if (in) {
        float bestD = rr * 3.2f;
        bool overCard = focusEp && in->mouseX >= card.x0 && in->mouseX <= card.x1 && in->mouseY >= card.y0 && in->mouseY <= card.y1;
        for (int ep = 1; ep <= 6; ep++) {
            if (!g_map.has[ep] || (overCard && ep != focusEp)) continue;
            float dx = in->mouseX - pos[ep].x, dy = in->mouseY - pos[ep].y, dd = sqrtf(dx * dx + dy * dy);
            if (dd < bestD && in->mouseX >= m0.x && in->mouseX <= m1.x && in->mouseY >= m0.y && in->mouseY <= m1.y) {
                bestD = dd; res.hoveredEpisode = ep;
            }
        }
        if (res.hoveredEpisode && in->click) res.clickedEpisode = res.hoveredEpisode;
    }
    // focus crosshair under the markers
    if (focusEp) {
        ImVec2 c = pos[focusEp];
        ImU32 ln = Alpha(col::Orange, a * 0.22f);
        dl->AddLine(ImVec2(m0.x, c.y), ImVec2(m1.x, c.y), ln, 1.f);
        dl->AddLine(ImVec2(c.x, m0.y), ImVec2(c.x, m1.y), ln, 1.f);
    }
    for (int ep = 1; ep <= 6; ep++) {
        if (!g_map.has[ep] || ep == focusEp) continue;
        ImVec2 c = pos[ep];
        int cleared = 0;
        for (int p = 1; p <= kParts[ep]; p++) cleared += MapBestRank(ep, p) > 0;
        bool hov = ep == res.hoveredEpisode;
        float ma = lp1 ? a * 0.45f : a;
        dl->AddCircle(c, rr * 1.9f, Alpha(hov ? col::Ice : col::SteelEdge, ma), 24, hov ? 2.f : 1.5f);
        dl->AddCircleFilled(c, rr * 0.75f, Alpha(cleared ? col::Ice : col::IceDim, ma * (cleared ? 1.f : 0.7f)), 16);
        const Tag& tg = tags[ep];
        if (!tg.on) continue;
        dl->AddRectFilled(ImVec2(tg.b.x0, tg.b.y0), ImVec2(tg.b.x1, tg.b.y1), Alpha(WithA(col::Steel, 185), ma));
        Text(dl, Font::Small, ImVec2(tg.b.x0 + fs * 0.25f, tg.b.y0 + fs * 0.1f),
             Alpha(hov ? col::Ice : cleared ? col::IceDim : col::Muted, ma), tg.t, fs * 0.06f);
    }
    // the focused marker: orange, pulsing ring, corner brackets, and its card
    if (focusEp) {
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
        // card, with a thin leader line from the marker to the card's nearest edge
        ImVec2 c0(card.x0, card.y0), c1(card.x1, card.y1);
        ImVec2 lp(fminf(fmaxf(c.x, c0.x), c1.x), fminf(fmaxf(c.y, c0.y), c1.y));
        dl->AddLine(c, lp, Alpha(col::Orange, a * 0.6f), 1.f);
        dl->AddRectFilled(c0, c1, Alpha(WithA(col::Steel, 228), a));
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
    if (lp1) {
        const char* t = "LOST PLANET: 50 years earlier on the same planet. Its mission locations aren't placed on this map yet.";
        dl->AddText(GetFont(Font::Small), fs, ImVec2(m0.x + pad, m1.y - pad - fs * 2.4f), Alpha(col::IceDim, a), t, nullptr,
                    mw0 - pad * 2.f);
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
