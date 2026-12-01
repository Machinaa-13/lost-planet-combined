// One-key bug report (Report, 2026-11-29). What it writes and why: bugreport.h. Notes: notes\dev-overlay.md "Bug
// report key (F9)", notes\how-to-report-a-bug.md (for Chris).
//
// Timing (Chris: never block the game for more than ~100 ms):
//   render thread, key frame:  game frame -> staging copy before our UI draws, full frame -> staging copy after it
//                              (two GPU copies, no wait); the note box opens
//   render thread, next frames: one non-blocking Map per frame (D3D11_MAP_FLAG_DO_NOT_WAIT), rows copied out
//   worker thread:             state reads (the door's own read commands), LPC.log tail, the event ring, LPC.ini copy,
//                              report.txt, then the PNGs (WIC), then the note when the box closes
// `report status` (door) answers the render-thread time the last report cost (total and the worst single frame).
#include "bugreport.h"
#include "../lpc.h"
#include "warp.h"
#include "bgcopy.h"
#include "../door/door.h"
#include "../door/json.h"
#include "../lp1/mission.h"
#include "../ui/ui.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef LPC_GIT_SHA
#define LPC_GIT_SHA "unknown"  // build.bat passes /DLPC_GIT_SHA (git rev-parse --short HEAD, "+dirty" with local edits)
#endif

using door::Json;
door::Json DoorReadForReport(const std::string& line);   // door\door.cpp (read-only commands)
namespace door { std::string ProbeEventsRecent(double seconds, int maxN, int* n); }  // door\probe.cpp
namespace ui { bool InTitle(); }                         // ui\ui_game.cpp
bool IngameVisible();                                    // ui\ui_ingame.cpp: our pause menu
extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

int g_key = VK_F9;
bool g_on = true;
bool g_keyWas;
std::atomic<int> g_inject{0};     // door: 1 = as the key, 2 = "report now" (no note box)
std::mutex g_mx;                  // g_injNote, g_last*
std::string g_injNote;
std::atomic<bool> g_busy{false};
ULONGLONG g_nextOk;
std::string g_lastFolder, g_lastResult;
int g_count;
double g_lastRenderMs, g_lastRenderMax, g_lastSeconds;
int g_lastMapFrames;
std::atomic<long> g_ignored{0};

double NowMs() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring Widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// ---------------------------------------------------------------- the job
struct Shot {
    ID3D11Texture2D* st = nullptr;  // staging copy (render thread only)
    UINT w = 0, h = 0;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    std::vector<uint8_t> px;        // w * h * 4, as the back buffer had it
    bool done = false, ok = false;
};
struct Job {
    SYSTEMTIME t{};
    double t0 = 0;
    bool box = true;                // open the note box
    bool boxShown = false;
    std::string note;               // the box's line / door "report now <note>"
    bool noteSaved = false;
    std::atomic<bool> written{false};  // the PNGs are on disk
    Shot shot[2];                   // 0 the game's frame (before our UI), 1 the full frame (after it)
    int frames = 0;                 // Presents since the key
    double renderMs = 0, renderMax = 0;
    int mapFrames = 0;
    HANDLE pixels = CreateEventW(nullptr, TRUE, FALSE, nullptr);    // both shots read back (or failed)
    HANDLE noteDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // the note box closed (or never opened)
    ~Job() {
        CloseHandle(pixels);
        CloseHandle(noteDone);
        for (auto& s : shot) if (s.st) s.st->Release();
    }
};
Job* g_rjob;       // the render thread's job until its pixels are out
bool g_wantUi;     // take the full frame after our UI draws (this Present)
std::mutex g_noteMx;
Job* g_noteJob;    // the job the note box answers

bool Readable(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM:
        case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R10G10B10A2_UNORM: return true;
        default: return false;
    }
}

// render thread: back buffer -> a new staging texture (resolved first if multisampled). No wait for the GPU.
void CopyFrame(IDXGISwapChain* sc, Shot* s) {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11Texture2D *back = nullptr, *src = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) { s->done = true; return; }
    dev->GetImmediateContext(&ctx);
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) && back) {
        D3D11_TEXTURE2D_DESC d;
        back->GetDesc(&d);
        if (!Readable(d.Format)) {
            Log("bugreport: back buffer format %u not supported", (unsigned)d.Format);
        } else {
            src = back;
            src->AddRef();
            if (d.SampleDesc.Count > 1) {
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
            D3D11_TEXTURE2D_DESC sd = d;
            sd.SampleDesc = {1, 0};
            sd.Usage = D3D11_USAGE_STAGING;
            sd.BindFlags = 0;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            sd.MiscFlags = 0;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            if (SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &s->st))) {
                ctx->CopyResource(s->st, src);
                s->w = d.Width;
                s->h = d.Height;
                s->fmt = d.Format;
            }
            src->Release();
        }
        back->Release();
    }
    if (!s->st) s->done = true;
    ctx->Release();
    dev->Release();
}

// render thread, the frames after the key: one shot read back per frame, never waiting for the GPU (after 30 frames
// it waits: a GPU that slow is stuck anyway). Returns true when the job is finished (the worker owns it from then on).
bool PollReadback(IDXGISwapChain* sc, Job* j, double t0) {
    if (j->frames < 1) return false;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) return false;
    dev->GetImmediateContext(&ctx);
    for (auto& s : j->shot) {
        if (s.done) continue;
        D3D11_MAPPED_SUBRESOURCE m;
        HRESULT hr = ctx->Map(s.st, 0, D3D11_MAP_READ, j->frames > 30 ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) break;
        if (SUCCEEDED(hr)) {
            size_t row = (size_t)s.w * 4;
            try {
                s.px.resize(row * s.h);
                for (UINT y = 0; y < s.h; y++) memcpy(s.px.data() + y * row, (const uint8_t*)m.pData + (size_t)y * m.RowPitch, row);
                s.ok = true;
            } catch (...) { s.px.clear(); s.px.shrink_to_fit(); Log("bugreport: no memory for the %ux%u frame", s.w, s.h); }
            ctx->Unmap(s.st, 0);
        } else {
            Log("bugreport: reading the frame back failed (0x%08lX)", (unsigned long)hr);
        }
        s.st->Release();
        s.st = nullptr;
        s.done = true;
        break;  // one per frame: each copy-out is ~5-10 ms at 5120x1440
    }
    ctx->Release();
    dev->Release();
    if (!j->shot[0].done || !j->shot[1].done) return false;
    double dt = NowMs() - t0;
    j->renderMs += dt;
    if (dt > j->renderMax) j->renderMax = dt;
    j->mapFrames = j->frames;
    g_rjob = nullptr;
    SetEvent(j->pixels);  // the worker may delete j from here on
    return true;
}

// ---------------------------------------------------------------- worker: files
bool WriteText(const std::wstring& path, const std::string& s) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr) && w == s.size();
    CloseHandle(h);
    return ok;
}

bool EncodePng(const std::wstring& path, Shot& s) {
    if (!s.ok || s.px.empty()) return false;
    uint8_t* p = s.px.data();
    size_t n = (size_t)s.w * s.h;
    switch (s.fmt) {  // to BGRA, opaque
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            for (size_t i = 0; i < n; i++, p += 4) { uint8_t r = p[0]; p[0] = p[2]; p[2] = r; p[3] = 255; }
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            for (size_t i = 0; i < n; i++, p += 4) {
                uint32_t v = *(uint32_t*)p;
                p[2] = uint8_t((v & 0x3FF) >> 2); p[1] = uint8_t(((v >> 10) & 0x3FF) >> 2); p[0] = uint8_t(((v >> 20) & 0x3FF) >> 2);
                p[3] = 255;
            }
            break;
        default:
            for (size_t i = 0; i < n; i++, p += 4) p[3] = 255;
    }
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) &&
        SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(s.w, s.h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        ok = SUCCEEDED(fr->SetPixelFormat(&fmt)) && fmt == GUID_WICPixelFormat32bppBGRA &&
             SUCCEEDED(fr->WritePixels(s.h, s.w * 4, (UINT)s.px.size(), s.px.data())) && SUCCEEDED(fr->Commit()) &&
             SUCCEEDED(enc->Commit());
    }
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    if (f) f->Release();
    s.px.clear();
    s.px.shrink_to_fit();
    return ok;
}

// the last `seconds` of LPC.log (its lines start with [hh:mm:ss.mmm], local time)
std::string LogTail(double seconds, int* lines) {
    *lines = 0;
    HANDLE h = CreateFileW((g_gameDir + L"\\LPC.log").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    LONGLONG take = sz.QuadPart < (8 << 20) ? sz.QuadPart : (8 << 20);
    LARGE_INTEGER at;
    at.QuadPart = sz.QuadPart - take;
    SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
    std::string buf((size_t)take, '\0');
    DWORD got = 0;
    if (take > 0) ReadFile(h, &buf[0], (DWORD)take, &got, nullptr);
    CloseHandle(h);
    buf.resize(got);
    SYSTEMTIME t;
    GetLocalTime(&t);
    long nowMs = ((t.wHour * 60L + t.wMinute) * 60L + t.wSecond) * 1000L + t.wMilliseconds;
    size_t pos = at.QuadPart > 0 ? buf.find('\n') + 1 : 0, start = std::string::npos;
    while (pos < buf.size()) {
        int hh, mm, ss, ms;
        if (buf[pos] == '[' && sscanf_s(buf.c_str() + pos, "[%d:%d:%d.%d]", &hh, &mm, &ss, &ms) == 4) {
            long d = nowMs - (((hh * 60L + mm) * 60L + ss) * 1000L + ms);
            if (d < -43200000L) d += 86400000L;
            if (d <= (long)(seconds * 1000.0) && d > -60000L) { start = pos; break; }
        }
        size_t nl = buf.find('\n', pos);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    if (start == std::string::npos) return "";
    std::string out = buf.substr(start);
    for (char c : out) if (c == '\n') (*lines)++;
    return out;
}

// ---------------------------------------------------------------- worker: state
const char* const kReads[][2] = {
    {"status", "status"}, {"scene", "read scene"}, {"player", "read player"}, {"camera", "read camera"},
    {"fps", "read fps"}, {"party", "read party"}, {"party_status", "party status"}, {"time", "time read"},
    {"frametimes", "read frametimes"}, {"mission", "mission status"}, {"flags", "mission flags"},
    {"demo", "mission demo"}, {"vs", "mission vs"},
    {"act_no", "read player.mActNo"}, {"act_step", "read player.mActStep"}, {"act_req", "read player.mActReqNo"},
    {"action_category", "read player.mActionCategory"}, {"quat", "read player.mQuat"}, {"life", "read player.mLife"},
    {"motion", "read @player+0x2A4:u32"},       // uModel::mMotion[0] (+0x2A0, 0x100 each): +4 motion no (u16)
    {"motion_frame", "read @player+0x2B8:f32"}, // ... +0x18 frame
    {"view_camera", "read @g_sCamera.mViewport[0].mpCamera"},
    {"view_pos", "read @g_sCamera.mViewport[0].mpCamera->mCameraPos"},
    {"view_target", "read @g_sCamera.mViewport[0].mpCamera->mTargetPos"},
    {"view_fov", "read @g_sCamera.mViewport[0].mpCamera->mFov"},
};

Json Gather() {
    Json st = Json::Object();
    for (auto& r : kReads) {
        Json a;
        try { a = DoorReadForReport(r[1]); } catch (...) { a = Json::Object(); a["ok"] = false; a["error"] = "exception"; }
        st[r[0]] = a;
    }
    Json u = Json::Object();  // our own state, no door needed
    const char* sc = CurrentScene();
    const char* ar = CurrentArea();
    u["scene"] = sc ? sc : "";
    u["area"] = ar ? ar : "";
    std::string lp1 = Lp1MissionStage(), tables = Lp1CurrentTable();  // the mission data outlives a warp to LP2 for a while:
    if (!lp1.empty() && (!Lp1TablesLoaded() || tables.find(lp1) == std::string::npos)) {   // an LP1 stage only with its tables
        u["lp1_stage_stale"] = lp1;
        lp1.clear();
    }
    u["lp1_stage"] = lp1;
    u["lp1_tables"] = tables;
    u["lp1_mission"] = Lp1MissionNumber();
    u["lp1_on"] = Lp1MissionOn();
    std::string wt;
    WarpStatus(&wt);
    u["warp"] = wt;
    u["title_menu"] = ui::InTitle();
    u["pause_menu"] = IngameVisible();
    u["dev_overlay"] = OverlayOpen();
    u["door"] = DoorEnabled();
    u["instance"] = Narrow(g_gameDir.substr(g_gameDir.find_last_of(L"\\/") + 1));
    st["ours"] = u;
    return st;
}

const Json* Val(const Json& st, const char* key) {  // a read's "value" (null when the read failed)
    const Json* a = st.get(key);
    if (!a || !a->flag("ok")) return nullptr;
    return a->get("value");
}
bool Vec(const Json* v, double* out, size_t n) {
    if (!v || v->type != Json::Arr || v->a.size() < n) return false;
    for (size_t i = 0; i < n; i++) out[i] = v->a[i].n;
    return true;
}
std::string F(const char* fmt, ...) {
    char b[1024];
    va_list a;
    va_start(a, fmt);
    _vsnprintf_s(b, _TRUNCATE, fmt, a);
    va_end(a);
    return b;
}
std::string Section(const wchar_t* sec) {  // "k=v, k=v" of an LPC.ini section
    std::vector<wchar_t> b(8192);
    DWORD n = GetPrivateProfileSectionW(sec, b.data(), (DWORD)b.size(), (g_gameDir + L"\\LPC.ini").c_str());
    std::string out;
    for (DWORD i = 0; i < n;) {
        std::wstring kv(&b[i]);
        i += (DWORD)kv.size() + 1;
        if (kv.empty() || kv[0] == L';') continue;
        if (!out.empty()) out += ", ";
        out += Narrow(kv);
    }
    return out.empty() ? "(none)" : out;
}
std::string Ini(const wchar_t* sec, const wchar_t* key) {
    wchar_t v[256] = {};
    GetPrivateProfileStringW(sec, key, L"", v, 256, (g_gameDir + L"\\LPC.ini").c_str());
    return v[0] ? Narrow(v) : "(default)";
}

std::string StageTag(const Json& st) {
    const Json* u = st.get("ours");
    std::string s = u ? u->str("lp1_stage") : "";
    if (s.empty() && u) s = u->str("area");
    if (s.empty() && u) s = u->str("scene");
    if (s.empty()) s = "none";
    for (char& c : s) if (!isalnum((unsigned char)c) && c != '_' && c != '-') c = '_';
    return s;
}

std::string StageLabel(const std::string& lp1) {
    if (lp1.size() < 2) return "";
    int n = atoi(lp1.c_str() + 1);
    for (auto& l : WarpLevels(false)) if (l.lp1Stage == n) return l.label;
    return "";
}

std::string BuildLine(const Json& st) {
    wchar_t dll[MAX_PATH] = {};
    GetModuleFileNameW((HMODULE)&__ImageBase, dll, MAX_PATH);
    std::string when = "?";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(dll, GetFileExInfoStandard, &fa)) {
        FILETIME lt;
        SYSTEMTIME s;
        FileTimeToLocalFileTime(&fa.ftLastWriteTime, &lt);
        FileTimeToSystemTime(&lt, &s);
        when = F("%04u-%02u-%02u %02u:%02u", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute);
    }
    std::string kind = "single DLL";
    const Json* s = st.get("status");
    const Json* m = s ? s->get("module") : nullptr;
    if (m && m->flag("split"))
        kind = "split build, " + (m->flag("loaded") ? m->str("info") + (m->flag("active") ? "" : " (inactive)") : std::string("no lpc_game.dll loaded"));
    return F("LPC %s, git %s, compiled %s %s, dinput8.dll of %s, %s", LPC_VERSION, LPC_GIT_SHA, __DATE__, __TIME__,
             when.c_str(), kind.c_str());
}

std::string ReportText(const Job* j, const Json& st, const std::string& folder, int logLines, int events, bool pngs) {
    const SYSTEMTIME& t = j->t;
    const Json* u = st.get("ours");
    std::string o;
    o += "Lost Planet Combined bug report\r\n";
    o += F("Time:       %04u-%02u-%02u %02u:%02u:%02u.%03u (local)\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
           t.wSecond, t.wMilliseconds);
    if (j->noteSaved) o += "Note:       " + j->note + "\r\n";
    else if (j->boxShown && WaitForSingleObject(j->noteDone, 0) != WAIT_OBJECT_0) o += "Note:       (still being typed)\r\n";
    else o += "Note:       (none)\r\n";
    o += "Build:      " + BuildLine(st) + "\r\n";
    o += F("Copy:       %s, pid %lu, folder reports\\%s\r\n", u ? u->str("instance").c_str() : "?", GetCurrentProcessId(), folder.c_str());
    // where
    std::string lp1 = u ? u->str("lp1_stage") : "";
    std::string area = u ? u->str("area") : "", scene = u ? u->str("scene") : "";
    if (!lp1.empty()) {
        std::string lab = StageLabel(lp1);
        o += F("Where:      LP1 stage %s%s%s (borrowed area %s, scene %s)\r\n", lp1.c_str(), lab.empty() ? "" : ": ",
               lab.c_str(), area.c_str(), scene.c_str());
    } else {
        std::string lab;
        if (!area.empty()) for (auto& l : WarpLevels(false)) if (l.table.empty() && l.label.find(area) != std::string::npos) { lab = l.label; break; }
        o += F("Where:      %s%s%s (scene %s)\r\n", area.empty() ? "?" : area.c_str(), lab.empty() ? "" : ": ", lab.c_str(), scene.c_str());
    }
    if (const Json* m = st.get("mission")) {
        if (m->flag("ok") && !lp1.empty()) {
            o += F("Mission:    %d %s%s\r\n", (int)m->num("mission", -1), m->str("mission_name").c_str(), m->flag("cleared") ? " (cleared)" : "");
            const Json* cp = m->get("checkpoint");
            double p[3];
            if (cp && cp->flag("valid") && Vec(cp->get("pos"), p, 3))
                o += F("Checkpoint: %s (stage %s) at %.0f, %.0f, %.0f, angle %.1f\r\n", cp->str("from").c_str(),
                       cp->str("stage").c_str(), p[0], p[1], p[2], cp->num("angle"));
            else
                o += "Checkpoint: none (stage start)\r\n";
            auto list = [&](const char* k) {
                std::string s;
                if (const Json* a = m->get(k)) for (auto& v : a->a) { if (!s.empty()) s += " "; s += v.dump(); }
                return s.empty() ? std::string("-") : s;
            };
            o += "Groups:     awake " + list("groups_awake") + " | deleted " + list("groups_deleted") + " | spent " + list("groups_spent") + "\r\n";
        }
    }
    if (const Json* fl = st.get("flags")) {
        if (fl->flag("ok") && !lp1.empty()) {
            std::string s;
            auto words = [&](const char* k, const char* name) {
                const Json* a = fl->get(k);
                if (!a) return;
                for (size_t i = 0; i < a->a.size(); i++) {
                    const Json& w = a->a[i];
                    std::string v = w.type == Json::Str ? w.s : w.dump();
                    if (v == "0x00000000" || v == "0") continue;
                    s += F(" %s%u=%s", name, (unsigned)i, v.c_str());
                }
            };
            words("global", "g");
            words("mission", "m");
            o += "Flags:     " + (s.empty() ? std::string(" all clear") : s) + " (non-zero words; full list in state.json)\r\n";
        }
    }
    // player
    const Json* pl = st.get("player");
    bool inGame = pl && pl->flag("available");
    if (inGame) {
        double p[3] = {}, q[4] = {};
        Vec(pl->get("pos"), p, 3);
        std::string facing = "?";
        if (Vec(Val(st, "quat"), q, 4)) {  // MT quaternion x, y, z, w: forward = +Z rotated
            double fx = 2 * (q[0] * q[2] + q[3] * q[1]), fz = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
            facing = F("yaw %.1f deg (quat %.3f %.3f %.3f %.3f)", atan2(fx, fz) * 57.29578, q[0], q[1], q[2], q[3]);
        }
        const Json* life = Val(st, "life");
        o += F("Player:     %s at %.0f, %.0f, %.0f (cm), facing %s, life %s%s\r\n", pl->str("class").c_str(), p[0], p[1], p[2],
               facing.c_str(), life ? life->dump().c_str() : "?", pl->flag("fly") ? ", FLYING (dev)" : "");
        int cat = (int)pl->num("category", 0);
        o += F("In:         %s (type id %s)\r\n", cat == 2 ? "a Vital Suit (the camera follows the VS)" : cat == 1 ? "on foot" : "?",
               pl->str("typeId").c_str());
        const Json *an = Val(st, "act_no"), *as = Val(st, "act_step"), *aq = Val(st, "act_req"), *mo = Val(st, "motion"),
                   *mf = Val(st, "motion_frame"), *ac = Val(st, "action_category");
        unsigned actNo = an ? (unsigned)an->n : 0;
        o += F("Act:        mActNo 0x%04X (mode 0x%02X, step 0x%02X), request %s, category %s; motion 0x%X frame %s\r\n", actNo,
               actNo & 0xFF, as ? (unsigned)as->n : 0u, aq ? F("0x%X", (unsigned)aq->n).c_str() : "?",
               ac ? ac->dump().c_str() : "?", mo ? ((unsigned)mo->n & 0xFFFF) : 0u, mf ? F("%.1f", mf->n).c_str() : "?");
    } else {  // our pause menu and cut-scenes have no gameplay camera: your character from the party list
        std::string why = pl ? pl->str("why") : std::string("no read");
        bool have = false;
        if (const Json* pa = st.get("party")) if (const Json* list = pa->get("party")) for (auto& e : list->a) {
            double p[3];
            if (!e.flag("you") || !Vec(e.get("pos"), p, 3)) continue;
            o += F("Player:     %s at %.0f, %.0f, %.0f (cm; from the party list: %s)\r\n", e.str("class").c_str(), p[0], p[1], p[2], why.c_str());
            have = true;
            break;
        }
        if (!have) o += "Player:     " + why + "\r\n";
    }
    // camera
    double cp[3], ct[3];
    if (Vec(Val(st, "view_pos"), cp, 3) && Vec(Val(st, "view_target"), ct, 3)) {
        double dx = ct[0] - cp[0], dy = ct[1] - cp[1], dz = ct[2] - cp[2];
        double yaw = atan2(dx, dz) * 57.29578, pitch = atan2(dy, sqrt(dx * dx + dz * dz)) * 57.29578;
        const Json* fov = Val(st, "view_fov");
        const Json* vc = Val(st, "view_camera");
        o += F("Camera:     %s at %.0f, %.0f, %.0f looking at %.0f, %.0f, %.0f (yaw %.1f, pitch %.1f), fov %s\r\n",
               vc && vc->type == Json::Str ? vc->s.c_str() : "?", cp[0], cp[1], cp[2], ct[0], ct[1], ct[2], yaw, pitch,
               fov ? F("%.1f", fov->n).c_str() : "?");
    }
    if (const Json* c = st.get("camera")) if (c->flag("available"))
        o += F("            gameplay camera mode %s, zoom %s, LPC FOV setting %s\r\n", c->str("mode").c_str(), c->str("zoomNow").c_str(), c->str("cfg_fov").c_str());
    // cut-scene / menus
    std::string cut = "none";
    if (const Json* d = st.get("demo")) if (d->flag("ok") && !d->str("demo").empty() && d->str("state") != "idle")
        cut = F("LP1 demo %s, %s, frame %.0f of %s, %.1f s in", d->str("demo").c_str(), d->str("state").c_str(), d->num("frame"),
                d->str("frames").c_str(), d->num("seconds"));
    if (cut == "none" && scene.rfind("aEvent", 0) == 0) cut = "LP2 event scene " + scene;
    o += "Cut-scene:  " + cut + "\r\n";
    std::string menus;
    if (u && u->flag("title_menu")) menus += "title / main menu, ";
    if (u && u->flag("pause_menu")) menus += "pause menu, ";
    if (u && u->flag("dev_overlay")) menus += "F11 dev overlay, ";
    if (!menus.empty()) menus.resize(menus.size() - 2);
    o += "Menus:      " + (menus.empty() ? std::string("none") : menus) + "\r\n";
    if (u && !u->str("warp").empty()) o += "Warp:       " + u->str("warp") + "\r\n";
    // partners
    if (const Json* pa = st.get("party")) {
        const Json* list = pa->get("party");
        std::string s;
        int n = 0;
        double me[3] = {};
        if (pl) Vec(pl->get("pos"), me, 3);
        if (list) for (auto& e : list->a) if (e.flag("you")) Vec(e.get("pos"), me, 3);
        if (list) for (auto& e : list->a) {
            if (e.flag("you")) continue;
            double p[3] = {};
            Vec(e.get("pos"), p, 3);
            double d = sqrt((p[0] - me[0]) * (p[0] - me[0]) + (p[1] - me[1]) * (p[1] - me[1]) + (p[2] - me[2]) * (p[2] - me[2])) / 100.0;
            s += F("%s%s at %.0f, %.0f, %.0f (%.1f m)", n ? "; " : "", e.str("class").c_str(), p[0], p[1], p[2], d);
            n++;
        }
        const Json* ps = st.get("party_status");
        bool off = ps && ps->flag("off");
        o += F("Partners:   %d%s%s%s\r\n", n, off ? " (party OFF by the dev room)" : "", n ? ": " : "", s.c_str());
    }
    o += "Rules:      [Rules] " + Section(L"Rules") + "\r\n";
    o += F("Look:       LP1 filter %.2f, gamma %.2f, saturation %.2f, brightness %.2f (live values)\r\n", Lp1LookFilterValue(0),
           Lp1LookFilterValue(1), Lp1LookFilterValue(2), Lp1LookBrightness());
    o += F("Weather:    particles %d (0 off, 1 LP1, 2 small), opacity %d %%\r\n", Lp1FxWeatherValue(0), Lp1FxWeatherValue(1));
    o += "Feel:       [Feel] " + Section(L"Feel") + "\r\n";
    o += F("Camera set: FOV %s, first person FOV %s\r\n", Ini(L"Camera", L"FOV").c_str(), Ini(L"Camera", L"FOVFirstPerson").c_str());
    if (const Json* f = st.get("fps")) o += F("FPS:        render %.1f, game updates %.1f / s\r\n", f->num("render_fps"), f->num("game_updates_per_s"));
    if (const Json* ft = st.get("frametimes")) if (ft->flag("on")) o += F("Frame time: median %.2f ms\r\n", ft->num("median_ms"));
    if (const Json* tm = st.get("time")) if (tm->flag("ok"))
        o += F("Door time:  %s, scale %.2f%s\r\n", tm->flag("paused") ? "PAUSED" : "running", tm->num("scale", 1), tm->flag("uncapped") ? ", uncapped" : "");
    if (const Json* s = st.get("status")) if (s->flag("ok")) {
        const Json* e = s->get("errors_last_60s");
        o += "Errors:     last 60 s: " + (e ? e->dump() : std::string("?")) + "\r\n";
    }
    o += F("Files:      %s, state.json, lpc_log.txt (%d lines, last 60 s), events.jsonl (%d events, last 30 s%s), settings.ini%s\r\n",
           pngs ? "shot_ui.png (with HUD / menus), shot_game.png (without)" : "screenshots MISSING", logLines, events,
           DoorEnabled() ? "" : "; door off", j->noteSaved ? ", note.txt" : "");
    o += F("Capture:    render thread %.1f ms over %d frames (worst frame %.1f ms)\r\n", j->renderMs, j->mapFrames + 1, j->renderMax);
    return o;
}

void Worker(Job* j) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    double w0 = NowMs();
    Json st;
    try { st = Gather(); } catch (...) { st = Json::Object(); Log("bugreport: reading the state raised an exception"); }
    std::string stage = StageTag(st);
    std::wstring root = g_gameDir + L"\\reports";
    CreateDirectoryW(root.c_str(), nullptr);
    const SYSTEMTIME& t = j->t;
    std::string folder = F("%04u%02u%02u-%02u%02u%02u_%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, stage.c_str());
    for (int i = 2; GetFileAttributesW((root + L"\\" + Widen(folder)).c_str()) != INVALID_FILE_ATTRIBUTES && i < 50; i++)
        folder = F("%04u%02u%02u-%02u%02u%02u_%s_%d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, stage.c_str(), i);
    std::wstring dir = root + L"\\" + Widen(folder);
    CreateDirectoryW(dir.c_str(), nullptr);
    int logLines = 0, events = 0;
    std::string logTail = LogTail(60.0, &logLines);
    std::string ev = door::ProbeEventsRecent(30.0, 4000, &events);
    WriteText(dir + L"\\state.json", st.dump());
    WriteText(dir + L"\\lpc_log.txt", logTail);
    WriteText(dir + L"\\events.jsonl", ev);
    CopyFileW((g_gameDir + L"\\LPC.ini").c_str(), (dir + L"\\settings.ini").c_str(), FALSE);
    WriteText(dir + L"\\report.txt", ReportText(j, st, folder, logLines, events, false));
    Log("bugreport: reports\\%s | %s (state %.0f ms)", folder.c_str(), stage.c_str(), NowMs() - w0);
    bool pngs = false;
    if (WaitForSingleObject(j->pixels, 10000) != WAIT_OBJECT_0) {
        Log("bugreport: no frame read back within 10 s (game not presenting?): report without screenshots");
        WriteText(dir + L"\\report.txt", ReportText(j, st, folder, logLines, events, false));
        std::lock_guard<std::mutex> l(g_noteMx);
        if (g_noteJob == j) g_noteJob = nullptr;
        g_busy = false;  // j stays with the render thread (leaked if it never presents again)
        if (SUCCEEDED(co)) CoUninitialize();
        return;
    }
    bool a = EncodePng(dir + L"\\shot_ui.png", j->shot[1]);
    bool b = EncodePng(dir + L"\\shot_game.png", j->shot[0]);
    pngs = a && b;
    if (!pngs) Log("bugreport: screenshot %s failed", !a ? "shot_ui.png" : "shot_game.png");
    j->written = true;
    WriteText(dir + L"\\report.txt", ReportText(j, st, folder, logLines, events, pngs));
    bool noteOk = WaitForSingleObject(j->noteDone, 300000) == WAIT_OBJECT_0;
    if (!noteOk) {
        std::lock_guard<std::mutex> l(g_noteMx);
        if (g_noteJob == j) g_noteJob = nullptr;
    }
    if (j->noteSaved) WriteText(dir + L"\\note.txt", j->note + "\r\n");
    if (j->noteSaved || j->boxShown) WriteText(dir + L"\\report.txt", ReportText(j, st, folder, logLines, events, pngs));
    double secs = (NowMs() - j->t0) / 1000.0;
    Log("bugreport: saved reports\\%s (%s, note %s, render thread %.1f ms, worst frame %.1f ms)", folder.c_str(),
        pngs ? "2 screenshots" : "screenshots missing", j->noteSaved ? ("\"" + j->note + "\"").c_str() : "none", j->renderMs, j->renderMax);
    UiNotify(pngs ? "Report saved" : "Report saved (no screenshots)", pngs ? UiNotifyKind::Done : UiNotifyKind::Error);
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_lastFolder = Narrow(dir);
        g_lastResult = pngs ? "saved" : "saved without screenshots";
        g_count++;
        g_lastRenderMs = j->renderMs;
        g_lastRenderMax = j->renderMax;
        g_lastMapFrames = j->mapFrames;
        g_lastSeconds = secs;
    }
    g_nextOk = GetTickCount64() + 1000;
    delete j;
    g_busy = false;
    if (SUCCEEDED(co)) CoUninitialize();
}

}  // namespace

// ---------------------------------------------------------------- render thread
void BugReportPresentBefore(IDXGISwapChain* sc) {
    if (!g_on) return;
    double t0 = NowMs();
    if (Job* j = g_rjob) {
        j->frames++;
        bool finished = false;
        try { finished = PollReadback(sc, j, t0); } catch (...) {}
        if (!finished) {
            double dt = NowMs() - t0;
            j->renderMs += dt;
            if (dt > j->renderMax) j->renderMax = dt;
        }
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool down = g_key > 0 && g_key < 256 && pid == GetCurrentProcessId() && (GetAsyncKeyState(g_key) & 0x8000);
    bool edge = down && !g_keyWas;
    g_keyWas = down;
    int inj = g_inject.exchange(0);
    if (!edge && !inj) return;
    if (g_rjob || g_busy || (!inj && GetTickCount64() < g_nextOk)) {  // (the 1 s pause after a report: real key bounces only)
        g_ignored++;
        Log("bugreport: key ignored (the last report is still being written)");
        return;
    }
    t0 = NowMs();
    Job* j = new Job;
    GetLocalTime(&j->t);
    j->t0 = t0;
    j->box = inj != 2;
    if (inj == 2) {
        std::lock_guard<std::mutex> l(g_mx);
        j->note = g_injNote;
        j->noteSaved = !j->note.empty();
        SetEvent(j->noteDone);
    }
    g_busy = true;
    try { CopyFrame(sc, &j->shot[0]); } catch (...) { j->shot[0].done = true; }
    g_rjob = j;
    g_wantUi = true;
    Log("bugreport: %s: capturing", inj ? (inj == 2 ? "door report now" : "door report key") : "report key");
    std::thread(Worker, j).detach();
    double dt = NowMs() - t0;
    j->renderMs += dt;
    if (dt > j->renderMax) j->renderMax = dt;
}

void BugReportPresentAfter(IDXGISwapChain* sc) {
    if (!g_wantUi) return;
    g_wantUi = false;
    Job* j = g_rjob;
    if (!j) return;
    double t0 = NowMs();
    try { CopyFrame(sc, &j->shot[1]); } catch (...) { j->shot[1].done = true; }
    if (j->box) {
        { std::lock_guard<std::mutex> l(g_noteMx); g_noteJob = j; }
        j->boxShown = BugNoteShow();
        if (!j->boxShown) {
            { std::lock_guard<std::mutex> l(g_noteMx); g_noteJob = nullptr; }
            SetEvent(j->noteDone);
        }
    }
    double dt = NowMs() - t0;
    j->renderMs += dt;  // the key frame's two halves count as one frame
    if (j->renderMs > j->renderMax) j->renderMax = j->renderMs;
}

void BugReportNoteDone(const std::string& text, bool saved) {
    Job* j;
    {
        std::lock_guard<std::mutex> l(g_noteMx);
        j = g_noteJob;
        g_noteJob = nullptr;
    }
    if (!j) return;
    j->note = text;
    j->noteSaved = saved && !text.empty();
    if (!j->written) UiNotify("Saving report...", UiNotifyKind::Busy);
    SetEvent(j->noteDone);  // the worker may delete j from here on
}

void BugReportSetKey(int vk) { g_key = vk; }
int BugReportKey() { return g_key; }

void BugReportInstall() {
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_on = GetPrivateProfileIntW(L"Dev", L"Report", 1, ini.c_str()) != 0;
    g_key = GetPrivateProfileIntW(L"Dev", L"ReportKey", VK_F9, ini.c_str());
    if (g_on) Log("bugreport: bug report key %#x -> reports\\ (git %s)", g_key, LPC_GIT_SHA);
    else Log("bugreport: off ([Dev] Report=0)");
}

// ---------------------------------------------------------------- door: report [key] | type <text> | enter | esc | status | now [note]
namespace door {
Json BugReportCommand(const std::vector<std::string>& args, const std::string& agent) {
    std::string sub = args.empty() ? "key" : args[0];
    for (char& c : sub) c = (char)tolower((unsigned char)c);
    std::string rest;
    for (size_t i = 1; i < args.size(); i++) { if (i > 1) rest += " "; rest += args[i]; }
    Json j = Json::Object();
    j["ok"] = true;
    if (sub == "status") {
        std::lock_guard<std::mutex> l(g_mx);
        j["on"] = g_on;
        j["key"] = g_key;
        j["busy"] = (bool)g_busy;
        j["capturing"] = g_rjob != nullptr;
        j["box"] = BugNoteState();
        j["text"] = BugNoteText();
        j["count"] = g_count;
        j["ignored"] = (long)g_ignored;
        j["last"] = g_lastFolder;
        j["result"] = g_lastResult;
        j["render_ms"] = g_lastRenderMs;
        j["render_max_ms"] = g_lastRenderMax;
        j["readback_frames"] = g_lastMapFrames;
        j["seconds"] = g_lastSeconds;
        return j;
    }
    if (!g_on) { j["ok"] = false; j["error"] = "[Dev] Report=0"; return j; }
    if (sub == "key" || sub == "now") {
        if (g_busy || g_inject) { j["ok"] = false; j["error"] = "a report is still being written"; return j; }
        if (sub == "now") { std::lock_guard<std::mutex> l(g_mx); g_injNote = rest; }
        g_inject = sub == "now" ? 2 : 1;
        Log("bugreport: door %s by %s", sub.c_str(), agent.c_str());
        j["queued"] = true;
        j["note"] = "taken at the next Present; `report status` shows the folder when it is saved";
        return j;
    }
    if (sub == "type" || sub == "enter" || sub == "esc") {
        if (BugNoteState() != 1) { j["ok"] = false; j["error"] = "the note box is not open"; return j; }
        BugNoteInject(rest.c_str(), sub == "type" ? 0 : sub == "enter" ? 1 : 2);
        j["text"] = BugNoteText();
        return j;
    }
    j["ok"] = false;
    j["error"] = "report [key] | type <text> | enter | esc | status | now [note]";
    return j;
}
}  // namespace door
