// audiorec (Rig, 2026-11-24): records ONE process tree's audio to a WAV file, by PID, with Windows process loopback
// (AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK, Windows 10 20348+). Written after Microsoft's ApplicationLoopback
// sample (Windows-classic-samples, MIT; the unchanged sample is built next to it as ApplicationLoopback.exe).
// Differences from the sample: a duration and a STOP file, 32-bit float 48 kHz stereo, a JSON status line on stdout,
// --session-volume V (same, but the level is set to V instead of muting), and --mute-session: while recording, the target's own audio sessions are muted in the Windows mixer (so a game copy
// recorded in the background is not heard on Chris's speakers) and put back exactly as they were afterwards.
// GUI subsystem: never opens a console window. Run it with stdout redirected (work\tools\audio_compare.py does).
//
//   audiorec.exe <pid> <seconds> <out.wav> [--mute-session] [--exclude] [--stop <file>]
// Exit: 0 ok, 2 usage, 3 activation failed, 4 capture failed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <mmreg.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#pragma comment(lib, "mmdevapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

static FILE* g_out;
static void Say(const char* fmt, ...) {
    if (!g_out) return;
    va_list a; va_start(a, fmt); vfprintf(g_out, fmt, a); va_end(a);
    fputc('\n', g_out); fflush(g_out);
}

// ---- activation completion handler (agile, so the callback may come on any MTA thread)
struct Handler : IActivateAudioInterfaceCompletionHandler, IAgileObject {
    LONG ref = 1;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT hr = E_FAIL;
    IAudioClient* client = nullptr;
    STDMETHODIMP QueryInterface(REFIID riid, void** p) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *p = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        } else if (riid == __uuidof(IAgileObject)) {
            *p = static_cast<IAgileObject*>(this);
        } else { *p = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT ahr = E_FAIL; IUnknown* u = nullptr;
        hr = op->GetActivateResult(&ahr, &u);
        if (SUCCEEDED(hr)) hr = ahr;
        if (SUCCEEDED(hr) && u) hr = u->QueryInterface(__uuidof(IAudioClient), (void**)&client);
        if (u) u->Release();
        SetEvent(done);
        return S_OK;
    }
};

// ---- the target's sessions in the mixer (all active render endpoints), muted while we record, then restored
struct Muted { ISimpleAudioVolume* vol; BOOL was; float level; };
static std::vector<Muted> g_muted;
static float g_setLevel = -1.f;   // --session-volume V: set this level instead of muting (restored afterwards)
static void MuteSessions(DWORD pid) {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return;
    IMMDeviceCollection* devs = nullptr;
    en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devs);
    UINT nd = 0; if (devs) devs->GetCount(&nd);
    for (UINT d = 0; d < nd; d++) {
        IMMDevice* dev = nullptr; devs->Item(d, &dev); if (!dev) continue;
        IAudioSessionManager2* mgr = nullptr;
        dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr);
        IAudioSessionEnumerator* se = nullptr;
        if (mgr) mgr->GetSessionEnumerator(&se);
        int ns = 0; if (se) se->GetCount(&ns);
        for (int i = 0; i < ns; i++) {
            IAudioSessionControl* c = nullptr; se->GetSession(i, &c); if (!c) continue;
            IAudioSessionControl2* c2 = nullptr; c->QueryInterface(IID_PPV_ARGS(&c2));
            DWORD sp = 0; if (c2) c2->GetProcessId(&sp);
            if (c2 && sp == pid) {
                ISimpleAudioVolume* v = nullptr; c->QueryInterface(IID_PPV_ARGS(&v));
                BOOL was = FALSE; float lvl = 1.f;
                if (v && SUCCEEDED(v->GetMute(&was)) && SUCCEEDED(v->GetMasterVolume(&lvl)) &&
                    SUCCEEDED(g_setLevel >= 0 ? v->SetMasterVolume(g_setLevel, nullptr) : v->SetMute(TRUE, nullptr)))
                    g_muted.push_back({v, was, lvl});
                else if (v) v->Release();
            }
            if (c2) c2->Release();
            c->Release();
        }
        if (se) se->Release();
        if (mgr) mgr->Release();
        dev->Release();
    }
    if (devs) devs->Release();
    en->Release();
}
static void RestoreSessions() {
    for (auto& m : g_muted) { m.vol->SetMute(m.was, nullptr); m.vol->SetMasterVolume(m.level, nullptr); m.vol->Release(); }
    g_muted.clear();
}

static void Put32(FILE* f, DWORD v) { fwrite(&v, 4, 1, f); }
static void Put16(FILE* f, WORD v) { fwrite(&v, 2, 1, f); }

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    g_out = stdout;  // valid only when the parent gave us a handle (redirected); Say() is harmless otherwise
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc < 4) { Say("{\"ok\":false,\"error\":\"usage: audiorec <pid> <seconds> <out.wav> [--mute-session] [--exclude] [--stop file]\"}"); return 2; }
    DWORD pid = wcstoul(argv[1], nullptr, 0);
    double secs = _wtof(argv[2]);
    std::wstring outPath = argv[3];
    bool mute = false, exclude = false;
    std::wstring stopFile;
    for (int i = 4; i < argc; i++) {
        if (!wcscmp(argv[i], L"--mute-session")) mute = true;
        else if (!wcscmp(argv[i], L"--exclude")) exclude = true;
        else if (!wcscmp(argv[i], L"--session-volume") && i + 1 < argc) { mute = true; g_setLevel = (float)_wtof(argv[++i]); }
        else if (!wcscmp(argv[i], L"--stop") && i + 1 < argc) stopFile = argv[++i];
    }
    if (!pid || secs <= 0 || secs > 3600) { Say("{\"ok\":false,\"error\":\"bad pid or seconds (0 < s <= 3600)\"}"); return 2; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (mute) MuteSessions(pid);
    if (mute && g_muted.empty()) Say("{\"note\":\"no audio session of pid %lu yet: nothing muted\"}", pid);

    AUDIOCLIENT_ACTIVATION_PARAMS ap = {};
    ap.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    ap.ProcessLoopbackParams.TargetProcessId = pid;
    ap.ProcessLoopbackParams.ProcessLoopbackMode = exclude ? PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
                                                           : PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv = {};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(ap);
    pv.blob.pBlobData = (BYTE*)&ap;
    Handler* h = new Handler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, h, &op);
    if (SUCCEEDED(hr)) { WaitForSingleObject(h->done, 10000); hr = h->hr; }
    IAudioClient* ac = h->client;
    if (FAILED(hr) || !ac) { RestoreSessions(); Say("{\"ok\":false,\"error\":\"activation failed 0x%08lX\"}", hr); return 3; }

    WAVEFORMATEX fmt = {};
    fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = 48000;
    fmt.wBitsPerSample = 32;
    fmt.nBlockAlign = fmt.nChannels * fmt.wBitsPerSample / 8;
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &fmt, nullptr);
    IAudioCaptureClient* cc = nullptr;
    if (SUCCEEDED(hr)) hr = ac->SetEventHandle(ev);
    if (SUCCEEDED(hr)) hr = ac->GetService(IID_PPV_ARGS(&cc));
    FILE* f = nullptr;
    if (SUCCEEDED(hr) && _wfopen_s(&f, outPath.c_str(), L"wb")) hr = E_ACCESSDENIED;
    if (FAILED(hr)) { RestoreSessions(); Say("{\"ok\":false,\"error\":\"capture init failed 0x%08lX\"}", hr); return 4; }
    // RIFF / fmt (18 bytes) / fact / data; sizes patched at the end
    fwrite("RIFF", 1, 4, f); Put32(f, 0); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); Put32(f, 18); fwrite(&fmt, 18, 1, f);
    fwrite("fact", 1, 4, f); Put32(f, 4); Put32(f, 0);
    fwrite("data", 1, 4, f); Put32(f, 0);
    long dataStart = ftell(f);

    LARGE_INTEGER qf, q0, qn; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&q0);
    SYSTEMTIME st; GetSystemTime(&st);
    FILETIME ft; SystemTimeToFileTime(&st, &ft);
    ULONGLONG startUnix100 = (((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000ULL;
    hr = ac->Start();
    size_t nSessions = g_muted.size();
    // the caller may make the target loud only after this line (its sessions are muted / turned down now)
    Say("{\"ready\":%s,\"sessions\":%u,\"hr\":\"0x%08lX\"}", SUCCEEDED(hr) ? "true" : "false", (unsigned)nSessions, hr);
    ULONGLONG frames = 0, silentFrames = 0, glitches = 0;
    float peak = 0.f;
    std::vector<float> zero;
    UINT64 want = (UINT64)(secs * fmt.nSamplesPerSec);
    while (SUCCEEDED(hr) && frames < want) {
        WaitForSingleObject(ev, 200);
        if (!stopFile.empty() && GetFileAttributesW(stopFile.c_str()) != INVALID_FILE_ATTRIBUTES) break;
        for (;;) {
            UINT32 n = 0;
            if (FAILED(cc->GetNextPacketSize(&n)) || !n) break;
            BYTE* data = nullptr; DWORD flags = 0;
            if (FAILED(hr = cc->GetBuffer(&data, &n, &flags, nullptr, nullptr))) break;
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) glitches++;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                zero.assign((size_t)n * 2, 0.f);
                fwrite(zero.data(), fmt.nBlockAlign, n, f);
                silentFrames += n;
            } else {
                const float* s = (const float*)data;
                for (UINT32 k = 0; k < n * 2; k++) { float a = s[k] < 0 ? -s[k] : s[k]; if (a > peak) peak = a; }
                fwrite(data, fmt.nBlockAlign, n, f);
            }
            frames += n;
            cc->ReleaseBuffer(n);
        }
        QueryPerformanceCounter(&qn);
        // process loopback delivers nothing while the target is silent: pad with silence so the file keeps wall time
        UINT64 wall = (UINT64)((double)(qn.QuadPart - q0.QuadPart) / qf.QuadPart * fmt.nSamplesPerSec);
        if (wall > frames + fmt.nSamplesPerSec / 5) {
            UINT64 pad = wall - frames;
            if (pad > want - frames) pad = want - frames;
            zero.assign((size_t)pad * 2, 0.f);
            fwrite(zero.data(), fmt.nBlockAlign, (size_t)pad, f);
            frames += pad; silentFrames += pad;
        }
    }
    ac->Stop();
    RestoreSessions();
    long end = ftell(f);
    DWORD dataBytes = (DWORD)(end - dataStart);
    fseek(f, 4, SEEK_SET); Put32(f, (DWORD)(end - 8));
    fseek(f, dataStart - 12, SEEK_SET); Put32(f, (DWORD)frames);   // fact: sample frames
    fseek(f, dataStart - 4, SEEK_SET); Put32(f, dataBytes);
    fclose(f);
    char outA[MAX_PATH * 2];
    WideCharToMultiByte(CP_UTF8, 0, outPath.c_str(), -1, outA, sizeof(outA), nullptr, nullptr);
    for (char* p = outA; *p; p++) if (*p == '\\') *p = '/';
    Say("{\"ok\":%s,\"pid\":%lu,\"file\":\"%s\",\"seconds\":%.3f,\"rate\":48000,\"channels\":2,\"silent_s\":%.3f,"
        "\"peak\":%.7f,\"glitches\":%llu,\"muted_sessions\":%d,\"session_level\":%.4f,\"start_unix_ms\":%llu,\"hr\":\"0x%08lX\"}",
        SUCCEEDED(hr) ? "true" : "false", pid, outA, frames / 48000.0, silentFrames / 48000.0, peak, glitches,
        (int)nSessions, g_setLevel, startUnix100 / 10000ULL, hr);
    CoUninitialize();
    return SUCCEEDED(hr) ? 0 : 4;
}
