// mfgrab: save still frames from a video as BMP using Windows Media Foundation (no extra libraries).
// Usage: mfgrab <video> <out_prefix> <seconds> [<seconds> ...]   ->  <out_prefix>_<sec>s.bmp
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "propsys.lib")

static bool SaveBmp(const wchar_t* path, const BYTE* bgra, int w, int h, LONG stride) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"wb") || !f) return false;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = w; ih.biHeight = -h; ih.biPlanes = 1; ih.biBitCount = 32;
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + w * h * 4;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    for (int y = 0; y < h; y++) fwrite(bgra + (size_t)y * stride, 4, w, f);
    fclose(f);
    return true;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) { fwprintf(stderr, L"usage: mfgrab <video> <out_prefix> <seconds>...\n"); return 1; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);
    IMFAttributes* attr = nullptr;
    MFCreateAttributes(&attr, 1);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);  // lets the reader convert to RGB32
    IMFSourceReader* rd = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(argv[1], attr, &rd);
    if (FAILED(hr)) { fwprintf(stderr, L"open failed 0x%08lx\n", hr); return 2; }
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt);
    if (FAILED(hr)) { fwprintf(stderr, L"RGB32 output not available 0x%08lx\n", hr); return 3; }
    IMFMediaType* cur = nullptr;
    rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
    LONG stride = (LONG)MFGetAttributeUINT32(cur, MF_MT_DEFAULT_STRIDE, w * 4);
    wprintf(L"%ux%u\n", w, h);
    for (int i = 3; i < argc; i++) {
        double sec = _wtof(argv[i]);
        PROPVARIANT pos;
        InitPropVariantFromInt64((LONGLONG)(sec * 10000000.0), &pos);
        rd->SetCurrentPosition(GUID_NULL, pos);
        PropVariantClear(&pos);
        IMFSample* s = nullptr;
        DWORD flags = 0;
        LONGLONG ts = 0;
        for (int tries = 0; tries < 100 && !s; tries++) {  // first decoded frame at or after the seek point
            hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
        }
        if (!s) { fwprintf(stderr, L"no frame at %.1fs\n", sec); continue; }
        IMFMediaBuffer* b = nullptr;
        s->ConvertToContiguousBuffer(&b);
        BYTE* data = nullptr;
        DWORD len = 0;
        b->Lock(&data, nullptr, &len);
        wchar_t out[MAX_PATH];
        swprintf_s(out, L"%s_%03ds.bmp", argv[2], (int)sec);
        LONG st = stride < 0 ? -stride : stride;
        std::vector<BYTE> img(data, data + len);
        if (stride < 0) {  // bottom-up: flip
            for (UINT32 y = 0; y < h; y++) memcpy(&img[(size_t)y * st], data + (size_t)(h - 1 - y) * st, st);
        }
        SaveBmp(out, img.data(), w, h, st);
        wprintf(L"%s at %.2fs\n", out, ts / 1e7);
        b->Unlock();
        b->Release();
        s->Release();
    }
    rd->Release();
    MFShutdown();
    return 0;
}
