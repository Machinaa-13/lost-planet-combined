// Screenshot key (LPC.ini [Dev] ShotKey, default F12 = 0x7B): saves the game's frame at full resolution to
// game\LP2\shots\<date-time>_<stage>_<scene>.png and logs a line with the stage, scene and player position, so
// Chris can say "look at my last screenshot". Taken at the start of Present, before the F1 overlay draws.
// The back buffer is copied to a CPU-readable texture on the render thread; the PNG is encoded with WIC on a
// worker thread.
#include "lpc.h"
#include "door/door.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

static int g_key = VK_F12;
static bool g_keyWas;

struct ShotJob { std::wstring path; UINT w, h; std::vector<uint8_t> bgra; };

static void Encode(ShotJob* job) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    bool ok = false;
    const std::wstring part = job->path + L".part";   // renamed when complete: nobody ever reads half a PNG (Turbo3 2026-12-23)
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(part.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) &&
        SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(job->w, job->h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        ok = SUCCEEDED(fr->SetPixelFormat(&fmt)) && fmt == GUID_WICPixelFormat32bppBGRA &&
             SUCCEEDED(fr->WritePixels(job->h, job->w * 4, (UINT)job->bgra.size(), job->bgra.data())) &&
             SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    }
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    if (f) f->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    if (ok) ok = MoveFileExW(part.c_str(), job->path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(part.c_str());
    if (!ok) Log("shot: writing the PNG failed: %ls", job->path.c_str());
    delete job;
}

static std::string StageName() {  // "s104" from [LP1Test] Redirect=lpc\redirect_env_full_s104.txt
    wchar_t v[MAX_PATH] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Redirect", L"", v, MAX_PATH, (g_gameDir + L"\\LPC.ini").c_str());
    std::wstring s(v);
    for (size_t i = 0; i + 3 < s.size(); i++)
        if (s[i] == L's' && iswdigit(s[i + 1]) && iswdigit(s[i + 2]) && iswdigit(s[i + 3]) &&
            (i + 4 == s.size() || !iswdigit(s[i + 4])))
            return std::string(1, 's') + char(s[i + 1]) + char(s[i + 2]) + char(s[i + 3]);
    return "lp2";
}

static std::wstring g_lastName;  // file name of the last capture (dev door "shot")
static std::wstring g_burstTag;  // Flake 2026-11-04: dev door "shot burst N": consecutive Presents -> <tag>_NN.png
static volatile LONG g_burstLeft;
static int g_burstIdx;
static bool g_beep;  // Merge 2026-11-06: door / LPC.shotui shots (agents, smoke tests) are silent
static void Capture(IDXGISwapChain* sc) {
    g_lastName.clear();
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11Texture2D *back = nullptr, *src = nullptr, *staging = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return;
    dev->GetImmediateContext(&ctx);
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) && back) {
        D3D11_TEXTURE2D_DESC d;
        back->GetDesc(&d);
        src = back;
        src->AddRef();
        if (d.SampleDesc.Count > 1) {  // resolve MSAA first
            D3D11_TEXTURE2D_DESC r = d;
            r.SampleDesc = {1, 0};
            r.BindFlags = 0;
            r.MiscFlags = 0;
            ID3D11Texture2D* res = nullptr;
            if (SUCCEEDED(dev->CreateTexture2D(&r, nullptr, &res))) {
                ctx->ResolveSubresource(res, 0, back, 0, d.Format);
                src->Release();
                src = res;
            }
        }
        D3D11_TEXTURE2D_DESC s = d;
        s.SampleDesc = {1, 0};
        s.Usage = D3D11_USAGE_STAGING;
        s.BindFlags = 0;
        s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        s.MiscFlags = 0;
        s.MipLevels = 1;
        s.ArraySize = 1;
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(dev->CreateTexture2D(&s, nullptr, &staging))) {
            ctx->CopyResource(staging, src);
            if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
                auto* job = new ShotJob;
                job->w = d.Width;
                job->h = d.Height;
                job->bgra.resize((size_t)d.Width * d.Height * 4);
                bool known = true;
                for (UINT y = 0; y < d.Height && known; y++) {
                    const uint8_t* row = (const uint8_t*)m.pData + (size_t)y * m.RowPitch;
                    uint8_t* out = job->bgra.data() + (size_t)y * d.Width * 4;
                    for (UINT x = 0; x < d.Width; x++, out += 4) {
                        switch (d.Format) {
                        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
                        case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
                            out[0] = row[x * 4]; out[1] = row[x * 4 + 1]; out[2] = row[x * 4 + 2]; break;
                        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                            out[0] = row[x * 4 + 2]; out[1] = row[x * 4 + 1]; out[2] = row[x * 4]; break;
                        case DXGI_FORMAT_R10G10B10A2_UNORM: {
                            uint32_t p = ((const uint32_t*)row)[x];
                            out[2] = uint8_t((p & 0x3FF) >> 2); out[1] = uint8_t(((p >> 10) & 0x3FF) >> 2);
                            out[0] = uint8_t(((p >> 20) & 0x3FF) >> 2);
                            break;
                        }
                        default: known = false;
                        }
                        out[3] = 255;
                    }
                }
                ctx->Unmap(staging, 0);
                if (!known) {
                    Log("shot: back buffer format %u not supported", (unsigned)d.Format);
                    delete job;
                } else {
                    CreateDirectoryW((g_gameDir + L"\\shots").c_str(), nullptr);
                    SYSTEMTIME t;
                    GetLocalTime(&t);
                    std::string stage = StageName();
                    const char* scene = CurrentScene();
                    wchar_t name[160];
                    swprintf_s(name, L"%04u%02u%02u-%02u%02u%02u_%hs_%hs.png", t.wYear, t.wMonth, t.wDay, t.wHour,
                               t.wMinute, t.wSecond, stage.c_str(), scene ? scene : "none");
                    if (!g_burstTag.empty())  // Flake 2026-11-04: burst frames get their own numbered names
                        swprintf_s(name, L"%ls_%02d.png", g_burstTag.c_str(), g_burstIdx);
                    // Turbo3 2026-12-23: a second shot in the same second gets _2, _3 ... (it used to overwrite the first)
                    static std::wstring lastBase;
                    static int sameName;
                    sameName = lastBase == name ? sameName + 1 : 1;
                    lastBase = name;
                    if (sameName > 1) {
                        name[wcslen(name) - 4] = 0;   // ".png"
                        swprintf_s(name, L"%ls_%d.png", std::wstring(name).c_str(), sameName);
                    }
                    job->path = g_gameDir + L"\\shots\\" + name;
                    g_lastName = name;
                    float p[3];
                    if (DevPosition(p))
                        Log("shot: shots\\%ls | stage %s | scene %s | position %.0f, %.0f, %.0f", name, stage.c_str(),
                            scene ? scene : "?", p[0], p[1], p[2]);
                    else
                        Log("shot: shots\\%ls | stage %s | scene %s | position (not in gameplay)", name, stage.c_str(),
                            scene ? scene : "?");
                    std::thread(Encode, job).detach();
                    if (g_burstTag.empty() && g_beep) MessageBeep(MB_OK);  // Flake 2026-11-04: no beep per burst frame; Merge 2026-11-06: only the screenshot key beeps
                }
            }
            staging->Release();
        }
        src->Release();
        back->Release();
    }
    if (ctx) ctx->Release();
    dev->Release();
}

// dev door (door.cpp "shot"): capture at the next Present; *path gets the file name under shots\, then done is set
static void* volatile g_doorDone;
static std::string* g_doorPath;
void ShotRequest(std::string* path, HANDLE done) {
    g_doorPath = path;
    InterlockedExchangePointer((void**)&g_doorDone, done);
}
bool ShotCancel() {  // true: the request was withdrawn before Present took it
    return InterlockedExchangePointer((void**)&g_doorDone, nullptr) != nullptr;
}

// Flake 2026-11-04: dev door "shot burst N": the next N Presents are captured as shots\<tag>_00.png ... (returns the tag)
std::string ShotBurst(int n) {
    if (g_burstLeft > 0 || n < 1) return "";
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t tag[64];
    swprintf_s(tag, L"burst%02u%02u%02u", t.wHour, t.wMinute, t.wSecond);
    g_burstTag = tag;
    g_burstIdx = 0;
    InterlockedExchange(&g_burstLeft, n > 60 ? 60 : n);
    char a[64];
    WideCharToMultiByte(CP_UTF8, 0, tag, -1, a, sizeof(a), nullptr, nullptr);
    return a;
}
bool ShotBurstBusy() { return g_burstLeft > 0; }

void ShotInstall() {
    g_key = GetPrivateProfileIntW(L"Dev", L"ShotKey", VK_F12, (g_gameDir + L"\\LPC.ini").c_str());
    Log("shot: screenshot key %#x -> shots\\", g_key);
}
void ShotSetKey(int vk) { g_key = vk; }  // Keys 2026-11-02: settings KEYBINDS page (live)

// Vista 2026-11-02: a screenshot *with* our UI (HUD, menus), for agents checking what they drew: write the file
// LPC.shotui in the game folder; after the overlay / UI drew, the frame is saved like F12 and the file name is
// written to LPC.shotui.done. Checked 10 times a second.
static void CaptureGuarded(IDXGISwapChain* sc) {
    __try { Capture(sc); } __except (EXCEPTION_EXECUTE_HANDLER) { Log("shot: capture failed (exception)"); }
}
void ShotAfterOverlay(IDXGISwapChain* sc) {
    static ULONGLONG next;
    if (GetTickCount64() < next) return;
    next = GetTickCount64() + 100;
    std::wstring req = g_gameDir + L"\\LPC.shotui";
    if (GetFileAttributesW(req.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW(req.c_str());
    CaptureGuarded(sc);
    if (FILE* f = _wfopen((req + L".done").c_str(), L"w")) {
        fputws(g_lastName.c_str(), f);
        fclose(f);
    }
}

void Lp1FxPresentStats(IDXGISwapChain* sc);  // Flake 2026-11-04: src\lp1\lp1_fx.cpp, door "fx stats"
void ShotPresent(IDXGISwapChain* sc) {  // overlay.cpp's Present hook, before the overlay draws
    DoorNotePresent();  // dev door: render fps
    Lp1FxPresentStats(sc);  // Flake 2026-11-04: frame statistics (returns at once unless "fx stats" runs)
    if (g_burstLeft > 0) {  // Flake 2026-11-04: dev door "shot burst N" (one capture per Present, N in a row)
        __try { Capture(sc); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        g_burstIdx++;
        if (InterlockedDecrement(&g_burstLeft) == 0) g_burstTag.clear();
    }
    if (HANDLE done = (HANDLE)InterlockedExchangePointer((void**)&g_doorDone, nullptr)) {  // dev door "shot"
        __try { Capture(sc); } __except (EXCEPTION_EXECUTE_HANDLER) { Log("shot: capture failed (exception)"); }
        char a[200] = "";
        WideCharToMultiByte(CP_UTF8, 0, g_lastName.c_str(), -1, a, sizeof(a), nullptr, nullptr);
        *g_doorPath = a;
        SetEvent(done);
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool down = pid == GetCurrentProcessId() && (GetAsyncKeyState(g_key) & 0x8000);
    if (down && !g_keyWas) {
        g_beep = true;  // Merge 2026-11-06
        __try { Capture(sc); } __except (EXCEPTION_EXECUTE_HANDLER) { Log("shot: capture failed (exception)"); }
        g_beep = false;  // Merge 2026-11-06
    }
    g_keyWas = down;
}
