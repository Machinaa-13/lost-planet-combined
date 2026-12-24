// Chapter preview pictures for the campaign screen (Chris, 2026-11-02: "like Halo when you choose a chapter").
// PNGs generated on this PC from the player's own game files (work\ui-assets\chapter_pictures.py) live in
// game\LP2\nativePC\lpc\ui\chapters\<key>.png: lp2_<ep>_<ch>.png for LP2 chapters, lp1_s<NNN>.png for LP1 stages.
// Loaded with WIC on first use and cached (missing files are remembered too, so a missing picture costs one lookup).
#include "ui_internal.h"
#include <d3d11.h>
#include <wincodec.h>
#include <map>
#include <string>

namespace ui {

static ID3D11Device* g_dev;
static std::map<std::string, ID3D11ShaderResourceView*> g_cache;
static std::map<ID3D11ShaderResourceView*, float> g_aspect;  // width / height

float PictureAspect(ID3D11ShaderResourceView* srv) {
    auto it = g_aspect.find(srv);
    return it == g_aspect.end() ? 16.f / 9.f : it->second;
}

void PicturesSetDevice(ID3D11Device* dev) { g_dev = dev; }

static ID3D11ShaderResourceView* LoadPng(const std::wstring& file) {
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES || !g_dev) return nullptr;
    static IWICImagingFactory* wic;
    if (!wic) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return nullptr;
    }
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h)) && w && h && w <= 4096 && h <= 4096) {
        std::string px((size_t)w * h * 4, '\0');
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)px.size(), (BYTE*)&px[0]))) {
            D3D11_TEXTURE2D_DESC d = {};
            d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init = {px.data(), w * 4, 0};
            ID3D11Texture2D* tex = nullptr;
            if (SUCCEEDED(g_dev->CreateTexture2D(&d, &init, &tex))) {
                if (SUCCEEDED(g_dev->CreateShaderResourceView(tex, nullptr, &srv))) g_aspect[srv] = (float)w / (float)h;
                tex->Release();
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    return srv;
}

// The picture for a stage, or null (no file yet). Keys tried: LP1 "lp1_s104" from the table name; LP2
// "lp2_2_01" and "lp2_2_1"; Forge10: the dev room "dev" (written by work\ui-assets\map_pictures.py, as missing maps).
ID3D11ShaderResourceView* ChapterPicture(const StageEntry& st) {
    std::string keys[2];
    if (st.game == 1 && st.lp1Table.find("redirect_dev") != std::string::npos) keys[0] = "dev";
    else if (st.game == 1) {
        size_t p = st.lp1Table.find("_s");
        while (p != std::string::npos && !(p + 5 <= st.lp1Table.size() && isdigit((unsigned char)st.lp1Table[p + 2])))
            p = st.lp1Table.find("_s", p + 1);
        if (p == std::string::npos) return nullptr;
        keys[0] = "lp1_" + st.lp1Table.substr(p + 1, 4);
    } else {
        char a[32], b[32];
        sprintf_s(a, "lp2_%d_%02d", st.episode, st.area);
        sprintf_s(b, "lp2_%d_%d", st.episode, st.area);
        keys[0] = a; keys[1] = b;
    }
    for (auto& k : keys) {
        if (k.empty()) continue;
        auto it = g_cache.find(k);
        if (it == g_cache.end()) {
            std::wstring file = g_gameDir + L"\\nativePC\\lpc\\ui\\chapters\\" + std::wstring(k.begin(), k.end()) + L".png";
            it = g_cache.emplace(k, LoadPng(file)).first;
        }
        if (it->second) return it->second;
    }
    return nullptr;
}

// Forge10: the file name (no .png) ChapterPicture looks for first; "" if the stage has none
std::string PictureKey(const StageEntry& st) {
    if (st.game == 1 && st.lp1Table.find("redirect_dev") != std::string::npos) return "dev";
    if (st.game == 1) {
        size_t p = st.lp1Table.find("_s");
        while (p != std::string::npos && !(p + 5 <= st.lp1Table.size() && isdigit((unsigned char)st.lp1Table[p + 2])))
            p = st.lp1Table.find("_s", p + 1);
        return p == std::string::npos ? std::string() : "lp1_" + st.lp1Table.substr(p + 1, 4);
    }
    char a[32];
    sprintf_s(a, "lp2_%d_%02d", st.episode, st.area);
    return a;
}
// Forge10: forget the pictures that were missing (map_pictures.py may have written them since), so the map list
// shows a new one without a restart
void PicturesForgetMissing() {
    for (auto it = g_cache.begin(); it != g_cache.end();) it = it->second ? std::next(it) : g_cache.erase(it);
}

// Atrium 2026-11-02: any picture under nativePC\lpc\ui\ (e.g. "maps\RADER_MAP_1_01_A101_1_ID_HQ.png"), cached
ID3D11ShaderResourceView* UiPicture(const std::string& rel) {
    auto it = g_cache.find("ui:" + rel);
    if (it == g_cache.end()) {
        std::wstring file = g_gameDir + L"\\nativePC\\lpc\\ui\\" + std::wstring(rel.begin(), rel.end());
        it = g_cache.emplace("ui:" + rel, LoadPng(file)).first;
    }
    return it->second;
}

}  // namespace ui
