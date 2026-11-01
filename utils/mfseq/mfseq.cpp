// mfseq: one sequential pass through a video, saving a frame every <interval> seconds (exact decode, no keyframe snapping).
// Usage: mfseq <video> <out_prefix> <interval_s> [start_s] [end_s]  -> <out_prefix>_<ms>.bmp (halved size)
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
static bool SaveBmp(const wchar_t* path, const BYTE* bgra, int w, int h) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"wb") || !f) return false;
    BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = w; ih.biHeight = -h; ih.biPlanes = 1; ih.biBitCount = 32;
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + w * h * 4;
    fwrite(&fh, sizeof(fh), 1, f); fwrite(&ih, sizeof(ih), 1, f);
    fwrite(bgra, 4, (size_t)w * h, f); fclose(f); return true;
}
int wmain(int argc, wchar_t** argv) {
    if (argc < 4) { fwprintf(stderr, L"usage: mfseq <video> <out_prefix> <interval> [start] [end]\n"); return 1; }
    double iv = _wtof(argv[3]), st = argc > 4 ? _wtof(argv[4]) : 0, en = argc > 5 ? _wtof(argv[5]) : 1e9;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); MFStartup(MF_VERSION);
    IMFAttributes* attr = nullptr; MFCreateAttributes(&attr, 1);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    IMFSourceReader* rd = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(argv[1], attr, &rd);
    if (FAILED(hr)) { fwprintf(stderr, L"open failed 0x%08lx\n", hr); return 2; }
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    IMFMediaType* mt = nullptr; MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video); mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt);
    if (FAILED(hr)) { fwprintf(stderr, L"RGB32 not available 0x%08lx\n", hr); return 3; }
    IMFMediaType* cur = nullptr; rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
    UINT32 w = 0, h = 0; MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
    LONG stride = (LONG)MFGetAttributeUINT32(cur, MF_MT_DEFAULT_STRIDE, w * 4);
    wprintf(L"%ux%u\n", w, h);
    if (st > 0) { PROPVARIANT pos; InitPropVariantFromInt64((LONGLONG)(st * 1e7), &pos); rd->SetCurrentPosition(GUID_NULL, pos); PropVariantClear(&pos); }
    double next = st; int n = 0; LONGLONG last = 0;
    std::vector<BYTE> half((size_t)(w / 2) * (h / 2) * 4);
    for (;;) {
        IMFSample* s = nullptr; DWORD flags = 0; LONGLONG ts = 0;
        hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { if (s) s->Release(); break; }
        if (!s) continue;
        last = ts; double t = ts / 1e7;
        if (t > en) { s->Release(); break; }
        if (t + 1e-3 >= next) {
            IMFMediaBuffer* b = nullptr; s->ConvertToContiguousBuffer(&b);
            BYTE* data = nullptr; DWORD len = 0; b->Lock(&data, nullptr, &len);
            LONG sa = stride < 0 ? -stride : stride;
            for (UINT32 y = 0; y < h / 2; y++) {
                UINT32 sy = stride < 0 ? (h - 1 - 2 * y) : 2 * y;
                const BYTE* r0 = data + (size_t)sy * sa; const BYTE* r1 = r0 + (stride < 0 ? -sa : sa);
                for (UINT32 x = 0; x < w / 2; x++) for (int c = 0; c < 4; c++)
                    half[((size_t)y * (w / 2) + x) * 4 + c] = (BYTE)((r0[x * 8 + c] + r0[x * 8 + 4 + c] + r1[x * 8 + c] + r1[x * 8 + 4 + c] + 2) / 4);
            }
            wchar_t out[MAX_PATH]; swprintf_s(out, L"%s_%06d.bmp", argv[2], (int)(t * 1000 + 0.5));
            SaveBmp(out, half.data(), w / 2, h / 2);
            wprintf(L"%s %.2f\n", out, t); n++;
            while (next <= t + 1e-3) next += iv;
            b->Unlock(); b->Release();
        }
        s->Release();
    }
    wprintf(L"saved %d, last ts %.2f\n", n, last / 1e7);
    rd->Release(); MFShutdown(); return 0;
}
