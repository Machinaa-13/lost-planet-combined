// Display fonts of the Lost Planet theme (MenuTheme2 2026-12-03; notes\menu-theme-lp.md section 10 "Display font").
// Chris: "try to extract LP2's display font from the player's own install at runtime".
//   - Titles: LP2's own menu title face "3rdPlanet" (START / PC SETTINGS on LP2's title), read at run time from the
//     player's nativePC\flash\common\font_region4.gnd (then 1..3): a GFx font library = SWF tags, the font is a
//     DefineFont3 (tag 75) with glyph outlines (quadratic curves, 20480 units per em) and a layout table. We flatten the
//     outlines and rasterize them ourselves (even-odd, 5 sub-rows with exact span coverage). Nothing is copied to disk.
//   - "LostPlanet2 Signa" (LP2's cipher face of the orbit's data labels) for our orbit labels.
//   - Big items and any glyph a game font lacks: Windows' "Bahnschrift SemiBold Condensed" (a named instance of the
//     variable Bahnschrift, rasterized through GDI), the fallback when the game's file isn't there.
// The glyphs go into our own texture and our own ImFont objects (an ImFontAtlas used only as the texture holder), so
// ImGui's main atlas is untouched: the Halo theme's text keeps its exact glyph UVs. Built once, on the first Lost Planet
// frame (render thread, needs the device), per screen height. [UI] ThemeFont=Auto (LP2's faces when found) | Windows.
#include "ui_internal.h"
#include "imgui_internal.h"
#include <d3d11.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#pragma comment(lib, "gdi32.lib")  // the Windows fallback face (GDI glyph bitmaps)

namespace ui {

namespace {

struct Bmp {
    int cp = 0, w = 0, h = 0;
    float ox = 0.f, oy = 0.f, adv = 0.f;  // offset of the bitmap's top left from the pen (top of the line), advance
    std::vector<uint8_t> a;
    int ax = 0, ay = 0;                   // place in the atlas
};
struct Face {
    std::vector<Bmp> g;
    float size = 0.f, ascent = 0.f, descent = 0.f;
    ImFont* font = nullptr;
};

ID3D11Device* g_dev;
ImFontAtlas* g_atlas;                 // only the texture holder of our fonts
ID3D11ShaderResourceView* g_srv;
Face g_title, g_item, g_signa;
bool g_built, g_failed;
float g_builtH;
std::string g_titleSrc = "none", g_signaSrc = "none";
int g_glyphsGame, g_glyphsWin;

// ---------------------------------------------------------------- GFx DefineFont3
struct Bits {
    const uint8_t* b; size_t n, p, bit = 0;
    unsigned Ub(int k) {
        unsigned v = 0;
        for (int i = 0; i < k; i++) {
            if (p >= n) return v;
            v = (v << 1) | ((b[p] >> (7 - bit)) & 1);
            if (++bit == 8) { bit = 0; p++; }
        }
        return v;
    }
    int Sb(int k) {
        unsigned v = Ub(k);
        if (k && (v & (1u << (k - 1)))) return (int)v - (1 << k);
        return (int)v;
    }
};
struct Seg { float x0, y0, x1, y1; };
struct GfxGlyph { int cp; float adv; std::vector<Seg> segs; };
struct GfxFont { float ascent = 0, descent = 0; std::vector<GfxGlyph> g; };

uint16_t U16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

bool ReadFile(const std::wstring& path, std::vector<uint8_t>* out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 16 || n > 64 * 1024 * 1024) { fclose(f); return false; }
    out->resize((size_t)n);
    bool ok = fread(out->data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

// the DefineFont3 named `name` in a GFx file ("GFX" + version, uncompressed SWF body)
bool ParseGfxFont(const std::vector<uint8_t>& d, const char* name, GfxFont* out) {
    size_t n = d.size();
    if (n < 16 || d[0] != 'G' || d[1] != 'F' || d[2] != 'X') return false;
    size_t p = 8;
    int nbits = d[p] >> 3;
    p += (5 + 4 * nbits + 7) / 8 + 4;
    while (p + 2 <= n) {
        unsigned cl = U16(&d[p]); p += 2;
        unsigned code = cl >> 6, len = cl & 0x3F;
        if (len == 0x3F) { if (p + 4 > n) return false; len = U32(&d[p]); p += 4; }
        if (p + len > n) return false;
        if (code == 0) break;
        if (code == 75 && len > 8) {
            const uint8_t* t = &d[p];
            uint8_t flags = t[2], nl = t[4];
            std::string fn((const char*)t + 5, nl);
            while (!fn.empty() && fn.back() == 0) fn.pop_back();
            if (fn == name) {
                size_t q = 5 + nl;
                unsigned ng = U16(t + q); q += 2;
                bool wideOff = (flags & 0x08) != 0, wideCodes = (flags & 0x04) != 0, layout = (flags & 0x80) != 0;
                size_t base = q, os = wideOff ? 4 : 2;
                if (base + (ng + 1) * os > len) return false;
                auto off = [&](unsigned i) { return wideOff ? U32(t + base + i * 4) : U16(t + base + i * 2); };
                size_t codeOff = off(ng);
                out->g.resize(ng);
                for (unsigned i = 0; i < ng; i++) {
                    Bits bs{t, len, base + off(i)};
                    int nf = (int)bs.Ub(4), nlb = (int)bs.Ub(4);
                    int x = 0, y = 0, sx = 0, sy = 0;
                    bool open = false;
                    std::vector<Seg>& sg = out->g[i].segs;
                    for (int guard = 0; guard < 100000 && bs.p < len; guard++) {
                        if (bs.Ub(1) == 0) {
                            unsigned fl = bs.Ub(5);
                            if (fl == 0) break;
                            if (fl & 1) {
                                if (open && (x != sx || y != sy)) sg.push_back({(float)x, (float)y, (float)sx, (float)sy});
                                int mb = (int)bs.Ub(5);
                                x = bs.Sb(mb); y = bs.Sb(mb);
                                sx = x; sy = y; open = true;
                            }
                            if (fl & 2) bs.Ub(nf);
                            if (fl & 4) bs.Ub(nf);
                            if (fl & 8) bs.Ub(nlb);
                            if (fl & 16) return false;  // new styles: not in font glyphs
                        } else if (bs.Ub(1)) {  // straight edge
                            int nb = (int)bs.Ub(4) + 2;
                            int dx = 0, dy = 0;
                            if (bs.Ub(1)) { dx = bs.Sb(nb); dy = bs.Sb(nb); }
                            else if (bs.Ub(1)) dy = bs.Sb(nb);
                            else dx = bs.Sb(nb);
                            sg.push_back({(float)x, (float)y, (float)(x + dx), (float)(y + dy)});
                            x += dx; y += dy;
                        } else {  // quadratic curve: flattened into 8 pieces
                            int nb = (int)bs.Ub(4) + 2;
                            int cx = x + bs.Sb(nb), cy = y + bs.Sb(nb);
                            int ax = cx + bs.Sb(nb), ay = cy + bs.Sb(nb);
                            float px = (float)x, py = (float)y;
                            for (int k = 1; k <= 8; k++) {
                                float u = k / 8.f, v = 1.f - u;
                                float qx = v * v * x + 2 * v * u * cx + u * u * ax, qy = v * v * y + 2 * v * u * cy + u * u * ay;
                                sg.push_back({px, py, qx, qy});
                                px = qx; py = qy;
                            }
                            x = ax; y = ay;
                        }
                    }
                    if (open && (x != sx || y != sy)) sg.push_back({(float)x, (float)y, (float)sx, (float)sy});
                }
                size_t cq = base + codeOff;
                if (cq + ng * (wideCodes ? 2 : 1) > len) return false;
                for (unsigned i = 0; i < ng; i++) out->g[i].cp = wideCodes ? U16(t + cq + i * 2) : t[cq + i];
                size_t lq = cq + ng * (wideCodes ? 2 : 1);
                if (layout && lq + 6 + ng * 2 <= len) {
                    out->ascent = (float)(int16_t)U16(t + lq);
                    out->descent = (float)(int16_t)U16(t + lq + 2);
                    for (unsigned i = 0; i < ng; i++) out->g[i].adv = (float)(int16_t)U16(t + lq + 6 + i * 2);
                } else {
                    out->ascent = 20480.f * 0.86f; out->descent = 20480.f * 0.14f;
                    for (auto& g : out->g) g.adv = 10240.f;
                }
                return ng > 0;
            }
        }
        p += len;
    }
    return false;
}

// even-odd coverage of the segments (pixel space) into a w x h alpha bitmap
void Raster(const std::vector<Seg>& s, int w, int h, std::vector<uint8_t>* out) {
    const int SS = 5;
    std::vector<float> acc((size_t)w * h, 0.f);
    std::vector<float> xs;
    for (int py = 0; py < h; py++)
        for (int k = 0; k < SS; k++) {
            float y = py + (k + 0.5f) / SS;
            xs.clear();
            for (const Seg& e : s)
                if ((e.y0 <= y && e.y1 > y) || (e.y1 <= y && e.y0 > y))
                    xs.push_back(e.x0 + (y - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0));
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                float xa = fmaxf(0.f, xs[i]), xb = fminf((float)w, xs[i + 1]);
                for (int px = (int)floorf(xa); px < w && px <= (int)floorf(xb); px++) {
                    float c = fminf(xb, px + 1.f) - fmaxf(xa, (float)px);
                    if (c > 0.f) acc[(size_t)py * w + px] += c / SS;
                }
            }
        }
    out->resize(acc.size());
    for (size_t i = 0; i < acc.size(); i++) (*out)[i] = (uint8_t)fminf(255.f, acc[i] * 255.f + 0.5f);
}

void BakeGfx(const GfxFont& f, float S, Face* face) {
    float sc = S / (f.ascent + f.descent);
    face->size = S; face->ascent = f.ascent * sc; face->descent = f.descent * sc;
    for (const GfxGlyph& g : f.g) {
        if (g.cp < 32 || g.cp > 0xFFFF) continue;
        Bmp b;
        b.cp = g.cp;
        b.adv = floorf(g.adv * sc + 0.5f);
        if (!g.segs.empty()) {
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (const Seg& e : g.segs) {
                x0 = fminf(x0, fminf(e.x0, e.x1)); x1 = fmaxf(x1, fmaxf(e.x0, e.x1));
                y0 = fminf(y0, fminf(e.y0, e.y1)); y1 = fmaxf(y1, fmaxf(e.y0, e.y1));
            }
            int bx = (int)floorf(x0 * sc) - 1, by = (int)floorf((y0 + f.ascent) * sc) - 1;
            b.w = (int)ceilf(x1 * sc) + 1 - bx;
            b.h = (int)ceilf((y1 + f.ascent) * sc) + 1 - by;
            if (b.w > 0 && b.h > 0 && b.w < 1024 && b.h < 1024) {
                std::vector<Seg> px;
                px.reserve(g.segs.size());
                for (const Seg& e : g.segs)
                    px.push_back({e.x0 * sc - bx, (e.y0 + f.ascent) * sc - by, e.x1 * sc - bx, (e.y1 + f.ascent) * sc - by});
                Raster(px, b.w, b.h, &b.a);
                b.ox = (float)bx; b.oy = (float)by;
            } else b.w = b.h = 0;
        }
        face->g.push_back(std::move(b));
        g_glyphsGame++;
    }
}

// ---------------------------------------------------------------- Windows' font through GDI
bool BakeGdi(const wchar_t* faceName, float S, Face* face, const std::vector<int>& cps) {
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    HFONT hf = CreateFontW((int)S, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, DEFAULT_PITCH, faceName);
    HGDIOBJ old = hf ? SelectObject(dc, hf) : nullptr;
    wchar_t got[64] = {};
    GetTextFaceW(dc, 64, got);
    bool ok = hf && !_wcsicmp(got, faceName);
    if (ok) {
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        if (face->size == 0.f) { face->size = S; face->ascent = (float)tm.tmAscent; face->descent = (float)tm.tmDescent; }
        float shift = face->ascent - tm.tmAscent;  // a fallback glyph sits on the face's own baseline
        MAT2 m = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        std::vector<uint8_t> buf;
        for (int cp : cps) {
            bool have = false;
            for (const Bmp& b : face->g) if (b.cp == cp) { have = true; break; }
            if (have) continue;
            WORD gi = 0;
            wchar_t wc = (wchar_t)cp;
            if (GetGlyphIndicesW(dc, &wc, 1, &gi, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || gi == 0xFFFF) continue;
            GLYPHMETRICS gm;
            DWORD need = GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &m);
            if (need == GDI_ERROR) continue;
            Bmp b;
            b.cp = cp;
            b.adv = (float)gm.gmCellIncX;
            if (need > 0) {
                buf.resize(need);
                if (GetGlyphOutlineW(dc, cp, GGO_GRAY8_BITMAP, &gm, need, buf.data(), &m) == GDI_ERROR) continue;
                b.w = (int)gm.gmBlackBoxX; b.h = (int)gm.gmBlackBoxY;
                int pitch = (b.w + 3) & ~3;
                b.a.resize((size_t)b.w * b.h);
                for (int y = 0; y < b.h; y++)
                    for (int x = 0; x < b.w; x++) b.a[(size_t)y * b.w + x] = (uint8_t)(std::min)(255, buf[(size_t)y * pitch + x] * 255 / 64);
                b.ox = (float)gm.gmptGlyphOrigin.x;
                b.oy = (float)(tm.tmAscent - gm.gmptGlyphOrigin.y) + shift;
            }
            face->g.push_back(std::move(b));
            g_glyphsWin++;
        }
    }
    if (old) SelectObject(dc, old);
    if (hf) DeleteObject(hf);
    DeleteDC(dc);
    return ok;
}

std::vector<int> Latin1() {
    std::vector<int> v;
    for (int c = 32; c < 127; c++) v.push_back(c);
    for (int c = 160; c < 256; c++) v.push_back(c);
    v.push_back(0x2026);  // ...
    v.push_back(0x2013); v.push_back(0x2014);
    return v;
}

// ---------------------------------------------------------------- atlas
bool Upload(Face* faces[], int nf) {
    const int W = 1024;
    int x = 1, y = 1, rowH = 0;
    for (int f = 0; f < nf; f++)
        for (Bmp& b : faces[f]->g) {
            if (!b.w) continue;
            if (x + b.w + 1 > W) { x = 1; y += rowH + 1; rowH = 0; }
            b.ax = x; b.ay = y;
            x += b.w + 1;
            rowH = (std::max)(rowH, b.h);
        }
    int H = 1;
    while (H < y + rowH + 2) H <<= 1;
    if (H > 4096) return false;
    std::vector<uint32_t> px((size_t)W * H, 0x00FFFFFFu);
    px[0] = 0xFFFFFFFFu;  // a white texel (unused)
    for (int f = 0; f < nf; f++)
        for (const Bmp& b : faces[f]->g)
            for (int yy = 0; yy < b.h; yy++)
                for (int xx = 0; xx < b.w; xx++)
                    px[(size_t)(b.ay + yy) * W + b.ax + xx] = ((uint32_t)b.a[(size_t)yy * b.w + xx] << 24) | 0x00FFFFFFu;
    if (IniInt(L"UI", L"ThemeFontDump", 0)) {  // dev: the glyph texture's alpha as a PGM next to LPC.log
        FILE* f = _wfopen((g_gameDir + L"\\LPC.themefont.pgm").c_str(), L"wb");
        if (f) {
            fprintf(f, "P5 %d %d 255\n", W, H);
            for (uint32_t v : px) fputc((int)(v >> 24), f);
            fclose(f);
        }
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = W; d.Height = H; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA s{px.data(), (UINT)(W * 4), 0};
    ID3D11Texture2D* t = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, &s, &t)) || !t) return false;
    HRESULT hr = g_dev->CreateShaderResourceView(t, nullptr, &g_srv);
    t->Release();
    if (FAILED(hr) || !g_srv) return false;
    if (!g_atlas) g_atlas = IM_NEW(ImFontAtlas)();
    g_atlas->SetTexID((ImTextureID)(uintptr_t)g_srv);
    for (int f = 0; f < nf; f++) {
        Face* fc = faces[f];
        if (fc->g.empty()) continue;
        static ImFontConfig cfg[3];  // BuildLookupTable reads its source config (the ellipsis char)
        cfg[f].EllipsisChar = (ImWchar)0x2026;
        cfg[f].SizePixels = fc->size;
        ImFont* font = IM_NEW(ImFont)();
        font->Sources = &cfg[f];
        font->SourcesCount = 1;
        font->FontSize = fc->size;
        font->ContainerAtlas = g_atlas;
        font->Ascent = fc->ascent;
        font->Descent = -fc->descent;
        for (const Bmp& b : fc->g) {
            float u0 = (float)b.ax / W, v0 = (float)b.ay / H, u1 = (float)(b.ax + b.w) / W, v1 = (float)(b.ay + b.h) / H;
            font->AddGlyph(nullptr, (ImWchar)b.cp, b.ox, b.oy, b.ox + b.w, b.oy + b.h, u0, v0, u1, v1, b.adv);
        }
        font->BuildLookupTable();
        fc->font = font;
    }
    Log("ui: theme fonts: %dx%d texture, %d game glyphs, %d Windows glyphs (titles %s, labels %s)", W, H, g_glyphsGame,
        g_glyphsWin, g_titleSrc.c_str(), g_signaSrc.c_str());
    return true;
}

void Build(float screenH) {
    g_built = true;
    g_builtH = screenH;
    bool useGame = _stricmp(IniStr(L"UI", L"ThemeFont", "Auto").c_str(), "Windows") != 0;
    float sTitle = floorf(screenH * TN(NumFontTitle)), sItem = floorf(screenH * TN(NumFontItem));
    float sLabel = floorf(screenH * TN(NumFontSmall) * 0.62f);
    std::vector<int> cps = Latin1();
    if (useGame) {
        static const wchar_t* files[] = {L"font_region4.gnd", L"font_region1.gnd", L"font_region2.gnd", L"font_region3.gnd"};
        for (const wchar_t* fn : files) {
            std::vector<uint8_t> d;
            std::wstring path = g_gameDir + L"\\nativePC\\flash\\common\\" + fn;
            if (!ReadFile(path, &d)) continue;
            GfxFont t, s;
            if (g_title.g.empty() && ParseGfxFont(d, "3rdPlanet", &t)) {
                BakeGfx(t, sTitle, &g_title);
                char a[260];
                WideCharToMultiByte(CP_UTF8, 0, fn, -1, a, sizeof(a), nullptr, nullptr);
                g_titleSrc = std::string("LP2 3rdPlanet (") + a + ")";
            }
            if (g_signa.g.empty() && ParseGfxFont(d, "LostPlanet2 Signa", &s)) {
                BakeGfx(s, sLabel, &g_signa);
                g_signaSrc = "LP2 LostPlanet2 Signa";
            }
            if (!g_title.g.empty() && !g_signa.g.empty()) break;
        }
    }
    const wchar_t* cond = L"Bahnschrift SemiBold Condensed";
    bool okT = BakeGdi(cond, sTitle, &g_title, cps);   // the title face's missing glyphs (or all of it)
    if (g_titleSrc == "none" && okT) g_titleSrc = "Bahnschrift SemiBold Condensed";
    BakeGdi(cond, sItem, &g_item, cps);
    Face* faces[3] = {&g_title, &g_item, &g_signa};
    if (!g_dev || !Upload(faces, 3)) { g_failed = true; Log("ui: theme fonts not built (the menus keep Bahnschrift)"); }
}

}  // namespace

void ThemeFontsSetDevice(::ID3D11Device* dev) { if (!g_dev) g_dev = dev; }

// the Lost Planet theme's face for a menu font slot (null = the normal one): titles = LP2's 3rdPlanet (or Bahnschrift
// SemiBold Condensed), big items = Bahnschrift SemiBold Condensed. Only while a menu screen draws (never the HUD).
ImFont* LpDisplayFont(Font f) {
    if (f != Font::Title && f != Font::Item) return nullptr;
    if (g_failed || !g_dev || !SkinMenuFrame()) return nullptr;
    float H = ImGui::GetIO().DisplaySize.y;
    if (!g_built) {
        try { Build(H); }  // /EHa: a fault here must never take the whole UI down (the overlay disables itself)
        catch (...) { g_failed = true; g_built = true; Log("ui: theme fonts: build failed (fault); the menus keep Bahnschrift"); }
    }
    if (g_failed) return nullptr;
    ImFont* r = f == Font::Title ? g_title.font : g_item.font;
    return r && fabsf(r->FontSize - FontSize(f)) < 0.5f ? r : nullptr;  // built for another height: normal font
}
ImFont* LpLabelFont() { return g_built && !g_failed ? g_signa.font : nullptr; }

bool ThemeFontDoorGet(const char* w, double* v) {
    if (!strcmp(w, "fontGame")) { *v = g_title.font && g_titleSrc.rfind("LP2", 0) == 0 ? 1 : 0; return true; }
    if (!strcmp(w, "fontGlyphs")) { *v = g_glyphsGame + g_glyphsWin; return true; }
    return false;
}

}  // namespace ui
