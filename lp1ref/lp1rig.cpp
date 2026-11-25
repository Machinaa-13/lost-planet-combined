/* Rig 2026-11-24: outside-tool options of the LP1 guard DLL, switched by environment variables that
   lp1door.start(audio=..., ttd=...) sets for lp1safe, which LP1 inherits. All off by default.

   LP1RIG_AUDIO=<level>  (e.g. 0.0001) recording LP1's sound in the background (work\tools\audio_compare.py):
     - LP1's own audio session is set to <level> (0.0001 = -80 dB) before its first sound, so Chris hears nothing;
       process loopback records after that level, and audio_compare.py scales the WAV back up;
     - every DirectSound buffer gets DSBCAPS_GLOBALFOCUS, so LP1 keeps playing while its window is in the background
       (DirectSound mutes non-global buffers of a program that isn't in front).
   LP1RIG_TTD=1  a Time Travel Debugging recording will attach (work\tools\ttd_record.ps1): Windows' "not responding"
     ghost window is switched off for LP1 (a ghost window is a separate window the system draws over a hung one).
*/
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <dsound.h>
#include <stdlib.h>
#include "MinHook.h"

void RefLog(const char *f, ...);

static float g_level = -1.f;
static bool g_levelDone, g_levelOk;   // global focus only once the level is in (else LP1 stays background-silent)

static void SetOwnSessionLevel()
{
    if (g_levelDone || g_level < 0) return;
    g_levelDone = true;
    HRESULT ci = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = NULL; IMMDevice *dev = NULL; IAudioSessionManager *mgr = NULL; ISimpleAudioVolume *vol = NULL;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&en);
    if (SUCCEEDED(hr)) hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    if (SUCCEEDED(hr)) hr = dev->Activate(__uuidof(IAudioSessionManager), CLSCTX_ALL, NULL, (void **)&mgr);
    if (SUCCEEDED(hr)) hr = mgr->GetSimpleAudioVolume(NULL, FALSE, &vol);   // the process's default session (DirectSound's)
    if (SUCCEEDED(hr)) hr = vol->SetMasterVolume(g_level, NULL);
    g_levelOk = SUCCEEDED(hr);
    RefLog("rig: own audio session level %.5f -> 0x%08X%s", g_level, hr, g_levelOk ? "" : " (failed: no global focus, LP1 stays silent in the background)");
    if (vol) vol->Release(); if (mgr) mgr->Release(); if (dev) dev->Release(); if (en) en->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
}

typedef HRESULT(STDMETHODCALLTYPE *CreateSoundBuffer_t)(IDirectSound *, LPCDSBUFFERDESC, LPDIRECTSOUNDBUFFER *, LPUNKNOWN);
static CreateSoundBuffer_t oCreateSoundBuffer;
static long g_buffers;
static HRESULT STDMETHODCALLTYPE hkCreateSoundBuffer(IDirectSound *ds, LPCDSBUFFERDESC d, LPDIRECTSOUNDBUFFER *b, LPUNKNOWN u)
{
    if (g_levelOk && d && !(d->dwFlags & DSBCAPS_PRIMARYBUFFER) && !(d->dwFlags & DSBCAPS_GLOBALFOCUS)) {
        DSBUFFERDESC c = *d;
        c.dwFlags |= DSBCAPS_GLOBALFOCUS;
        if (InterlockedIncrement(&g_buffers) <= 3) RefLog("rig: DirectSound buffer flags 0x%08X -> global focus", d->dwFlags);
        return oCreateSoundBuffer(ds, &c, b, u);
    }
    return oCreateSoundBuffer(ds, d, b, u);
}
static void HookDevice(void *ds)
{
    if (!ds || oCreateSoundBuffer) return;
    void **vt = *(void ***)ds;   // IDirectSound / IDirectSound8: slot 3 = CreateSoundBuffer
    if (MH_CreateHook(vt[3], (void *)hkCreateSoundBuffer, (void **)&oCreateSoundBuffer) == MH_OK) MH_EnableHook(vt[3]);
}
typedef HRESULT(WINAPI *DSCreate_t)(LPCGUID, void **, LPUNKNOWN);
static DSCreate_t oDSCreate, oDSCreate8;
static HRESULT WINAPI hkDSCreate(LPCGUID g, void **out, LPUNKNOWN u)
{
    SetOwnSessionLevel();
    HRESULT hr = oDSCreate(g, out, u);
    if (SUCCEEDED(hr) && out) HookDevice(*out);
    RefLog("rig: DirectSoundCreate -> 0x%08X", hr);
    return hr;
}
static HRESULT WINAPI hkDSCreate8(LPCGUID g, void **out, LPUNKNOWN u)
{
    SetOwnSessionLevel();
    HRESULT hr = oDSCreate8(g, out, u);
    if (SUCCEEDED(hr) && out) HookDevice(*out);
    RefLog("rig: DirectSoundCreate8 -> 0x%08X", hr);
    return hr;
}

void RigInstall()   /* lp1ref.cpp Install(), after MH_Initialize, before MH_EnableHook(MH_ALL_HOOKS) */
{
    char b[64];
    if (GetEnvironmentVariableA("LP1RIG_TTD", b, sizeof b) && atoi(b)) {
        DisableProcessWindowsGhosting();
        RefLog("rig: TTD mode: no ghost window for LP1 while it is slow");
    }
    if (GetEnvironmentVariableA("LP1RIG_AUDIO", b, sizeof b)) {
        g_level = (float)atof(b);
        if (g_level <= 0.f || g_level > 1.f) g_level = 0.0001f;
        LoadLibraryA("dsound.dll");
        MH_CreateHookApi(L"dsound", "DirectSoundCreate", (void *)hkDSCreate, (void **)&oDSCreate);
        MH_CreateHookApi(L"dsound", "DirectSoundCreate8", (void *)hkDSCreate8, (void **)&oDSCreate8);
        RefLog("rig: audio capture mode: own session at %.5f, DirectSound buffers global focus", g_level);
    }
}
