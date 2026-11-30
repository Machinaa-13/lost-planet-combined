// Frame-time recorder (Smooth 2026-11-06). See frametimes.h and notes\engine\performance.md.
//
// One sample per real Present (overlay.cpp hkPresent): the time since the previous Present began. A spike is a frame
// longer than 2x the running median (median of the last 255 frames, recomputed every 16 frames). For each spike the
// list keeps what our own code spent in that frame: LPC.log writes (any thread), the door safe point, our overlay /
// UI draw, the game's frame limiter wait (Clock's frame-timer hook, door on only) and the real Present call.
#include "lpc.h"
#include "dev/frametimes.h"
#include "dev/debugkit.h"  // DebugKit 2026-11-29: spike watch (frame boundary, scopes, blame)
#include <algorithm>
#include <mutex>
#include <vector>

namespace {

bool g_on = false;
LARGE_INTEGER g_freq;
std::mutex g_m;

constexpr int kBins = 400;           // 0.25 ms bins up to 100 ms, then overflow
constexpr double kBinMs = 0.25;
struct Stats {
    unsigned long long frames = 0, spikes2 = 0, spikes3 = 0, over50 = 0, over100 = 0;
    double totalMs = 0, maxMs = 0;
    unsigned hist[kBins + 1] = {};
    void add(double ms, double med) {
        frames++;
        totalMs += ms;
        if (ms > maxMs) maxMs = ms;
        int b = (int)(ms / kBinMs);
        hist[b < 0 ? 0 : (b > kBins ? kBins : b)]++;
        if (med > 0 && ms > 2 * med) spikes2++;
        if (med > 0 && ms > 3 * med) spikes3++;
        if (ms > 50) over50++;
        if (ms > 100) over100++;
    }
    double pct(double p) const {  // percentile from the histogram (bin upper edge)
        if (!frames) return 0;
        unsigned long long want = (unsigned long long)(p * frames), n = 0;
        for (int i = 0; i <= kBins; i++) {
            n += hist[i];
            if (n > want) return i == kBins ? maxMs : (i + 1) * kBinMs;
        }
        return maxMs;
    }
};
Stats g_all, g_win;            // since reset / this 10-s window
double g_resetMs = 0, g_winStartMs = 0;

double g_last = 0;             // previous Present begin (ms)
double g_ring[255];
int g_ringN = 0, g_ringPos = 0, g_sinceMed = 0;
double g_median = 0;

volatile LONG64 g_cat[FT_COUNT];   // microseconds accumulated in the current frame
double g_presentMs = 0;            // the real Present of the previous frame
double g_catWin[FT_COUNT + 1], g_catWinMax[FT_COUNT + 1];  // window sums / max per frame (last = present)
unsigned g_logLinesWin = 0;

struct Spike { double atMs; SYSTEMTIME wall; unsigned long long frame; double ms, median; double cat[FT_COUNT + 1]; std::string scene; unsigned long long dkSeq; };
std::vector<Spike> g_spikes;   // newest last, at most 200
constexpr size_t kSpikesMax = 200;
}  // namespace

double FtNowMs() {
    if (!g_freq.QuadPart) QueryPerformanceFrequency(&g_freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)g_freq.QuadPart;
}

void FrameTimesInstall() {
    QueryPerformanceFrequency(&g_freq);
    g_on = GetPrivateProfileIntW(L"Dev", L"FrameTimes", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
    g_resetMs = g_winStartMs = FtNowMs();
    Log("frametimes: %s ([Dev] FrameTimes; door read frametimes / frametimes reset; summary every 10 s)", g_on ? "on" : "off");
}

void FrameTimesAdd(int cat, double ms) {
    if (DkSpikeOn() && cat >= 0 && cat < FT_COUNT) {  // DebugKit 2026-11-29: the same parts in the spike watch's frame
        static const char* const kName[FT_COUNT] = {"log writes", "door safe point", "overlay / UI draw", "frame limiter"};
        DkScopeNamed(kName[cat], ms, cat == FT_LIMITER ? "lp2: " : "ours: ");
    }
    if (!g_on || cat < 0 || cat >= FT_COUNT) return;
    InterlockedExchangeAdd64(&g_cat[cat], (LONG64)(ms * 1000.0));
    if (cat == FT_LOG) g_logLinesWin++;
}

void FrameTimesPresentEnd(double ms) {
    if (DkSpikeOn()) DkScopeNamed("present (GPU / DWM wait)", ms, "lp2: ");  // DebugKit 2026-11-29
    if (g_on) g_presentMs = ms;
}

static void SummaryLine(double now) {  // called with g_m held
    const Stats& w = g_win;
    double secs = (now - g_winStartMs) / 1000.0;
    const char* sc = CurrentScene();
    char b[600];
    _snprintf_s(b, _TRUNCATE,
                "frametimes: %.1f s %s, %llu frames (%.1f fps), median %.2f ms, p99 %.2f, max %.1f, spikes >2x %llu (%.1f/1000), "
                ">3x %llu, >50ms %llu; per frame avg/max ms: log %.3f/%.2f (%u lines), safe %.3f/%.2f, overlay %.3f/%.2f, "
                "limiter %.2f/%.2f, present %.2f/%.2f",
                secs, sc ? sc : "?", w.frames, w.frames / (secs > 0 ? secs : 1), g_median, w.pct(0.99), w.maxMs, w.spikes2,
                w.frames ? 1000.0 * w.spikes2 / w.frames : 0.0, w.spikes3, w.over50,
                w.frames ? g_catWin[FT_LOG] / w.frames : 0, g_catWinMax[FT_LOG], g_logLinesWin,
                w.frames ? g_catWin[FT_SAFE] / w.frames : 0, g_catWinMax[FT_SAFE],
                w.frames ? g_catWin[FT_OVERLAY] / w.frames : 0, g_catWinMax[FT_OVERLAY],
                w.frames ? g_catWin[FT_LIMITER] / w.frames : 0, g_catWinMax[FT_LIMITER],
                w.frames ? g_catWin[FT_COUNT] / w.frames : 0, g_catWinMax[FT_COUNT]);
    g_win = Stats();
    for (auto& v : g_catWin) v = 0;
    for (auto& v : g_catWinMax) v = 0;
    g_logLinesWin = 0;
    g_winStartMs = now;
    std::string line = b;
    // log outside the stats (Log's own time lands in the next frame's FT_LOG)
    g_m.unlock();
    Log("%s", line.c_str());
    g_m.lock();
}

void FrameTimesPresentBegin() {
    unsigned long long dkSeq = DkFrameSeq();  // DebugKit 2026-11-29: the frame that ends here
    DkFrameBoundary();                        // DebugKit 2026-11-29: spike watch frame boundary (dev\spikewatch.cpp)
    if (!g_on) return;
    double now = FtNowMs();
    double cat[FT_COUNT + 1];
    for (int i = 0; i < FT_COUNT; i++) cat[i] = InterlockedExchange64(&g_cat[i], 0) / 1000.0;
    cat[FT_COUNT] = g_presentMs;
    g_presentMs = 0;
    if (g_last == 0) { g_last = now; return; }
    double ms = now - g_last;
    g_last = now;
    std::lock_guard<std::mutex> l(g_m);
    g_ring[g_ringPos] = ms;
    g_ringPos = (g_ringPos + 1) % 255;
    if (g_ringN < 255) g_ringN++;
    if (++g_sinceMed >= 16 || g_median == 0) {
        if (g_ringN >= 31) {
            double tmp[255];
            std::copy(g_ring, g_ring + g_ringN, tmp);
            std::nth_element(tmp, tmp + g_ringN / 2, tmp + g_ringN);
            g_median = tmp[g_ringN / 2];
        }
        g_sinceMed = 0;
    }
    double med = g_ringN >= 31 ? g_median : 0;
    g_all.add(ms, med);
    g_win.add(ms, med);
    for (int i = 0; i <= FT_COUNT; i++) {
        g_catWin[i] += cat[i];
        if (cat[i] > g_catWinMax[i]) g_catWinMax[i] = cat[i];
    }
    if (med > 0 && ms > 2 * med) {
        Spike s;
        s.atMs = now - g_resetMs;
        GetLocalTime(&s.wall);
        s.frame = g_all.frames;
        s.ms = ms;
        s.median = med;
        for (int i = 0; i <= FT_COUNT; i++) s.cat[i] = cat[i];
        const char* sc = CurrentScene();
        s.scene = sc ? sc : "";
        s.dkSeq = dkSeq;  // DebugKit 2026-11-29
        g_spikes.push_back(s);
        if (g_spikes.size() > kSpikesMax) g_spikes.erase(g_spikes.begin());
    }
    if (now - g_winStartMs >= 10000.0) SummaryLine(now);
}

static door::Json StatsJ(const Stats& s, double secs) {
    door::Json j = door::Json::Object();
    j["seconds"] = std::floor(secs * 10 + 0.5) / 10;
    j["frames"] = s.frames;
    j["fps"] = secs > 0 ? std::floor(s.frames / secs * 10 + 0.5) / 10 : 0.0;
    j["avg_ms"] = s.frames ? s.totalMs / s.frames : 0.0;
    j["p50_ms"] = s.pct(0.5);
    j["p90_ms"] = s.pct(0.9);
    j["p99_ms"] = s.pct(0.99);
    j["p999_ms"] = s.pct(0.999);
    j["max_ms"] = s.maxMs;
    j["spikes_2x"] = s.spikes2;
    j["spikes_3x"] = s.spikes3;
    j["over_50ms"] = s.over50;
    j["over_100ms"] = s.over100;
    j["spikes_2x_per_1000"] = s.frames ? 1000.0 * s.spikes2 / s.frames : 0.0;
    j["spikes_3x_per_1000"] = s.frames ? 1000.0 * s.spikes3 / s.frames : 0.0;
    door::Json h = door::Json::Object();  // only the bins that have frames: "lo-hi ms": count
    for (int i = 0; i <= kBins; i++) {
        if (!s.hist[i]) continue;
        char k[32];
        if (i == kBins) _snprintf_s(k, _TRUNCATE, ">%.0f", kBins * kBinMs);
        else _snprintf_s(k, _TRUNCATE, "%.2f", i * kBinMs);
        h[k] = s.hist[i];
    }
    j["hist_0.25ms"] = h;
    return j;
}

door::Json FrameTimesRead() {
    door::Json j = door::Json::Object();
    j["ok"] = true;
    j["on"] = g_on;
    if (!g_on) { j["note"] = "[Dev] FrameTimes=0"; return j; }
    std::lock_guard<std::mutex> l(g_m);
    double now = FtNowMs();
    j["median_ms"] = g_median;
    j["since_reset"] = StatsJ(g_all, (now - g_resetMs) / 1000.0);
    door::Json sp = door::Json::Array();
    size_t from = g_spikes.size() > 60 ? g_spikes.size() - 60 : 0;
    for (size_t i = from; i < g_spikes.size(); i++) {
        const Spike& s = g_spikes[i];
        door::Json e = door::Json::Object();
        char w[16];
        _snprintf_s(w, _TRUNCATE, "%02d:%02d:%02d.%03d", s.wall.wHour, s.wall.wMinute, s.wall.wSecond, s.wall.wMilliseconds);
        e["wall"] = w;
        e["t"] = std::floor(s.atMs / 10) / 100;
        e["frame"] = s.frame;
        e["ms"] = std::floor(s.ms * 100 + 0.5) / 100;
        e["median"] = std::floor(s.median * 100 + 0.5) / 100;
        e["log"] = std::floor(s.cat[FT_LOG] * 100 + 0.5) / 100;
        e["safe"] = std::floor(s.cat[FT_SAFE] * 100 + 0.5) / 100;
        e["overlay"] = std::floor(s.cat[FT_OVERLAY] * 100 + 0.5) / 100;
        e["limiter"] = std::floor(s.cat[FT_LIMITER] * 100 + 0.5) / 100;
        e["present"] = std::floor(s.cat[FT_COUNT] * 100 + 0.5) / 100;
        e["scene"] = s.scene;
        if (DkSpikeOn()) {  // DebugKit 2026-11-29: where LP2 spent it (spike watch; only frames over [Dev] SpikeMs)
            door::Json b = DkBlameFor(s.dkSeq);
            if (b.type != door::Json::Null) e["blame"] = b;
        }
        sp.push(e);
    }
    j["spikes"] = sp;
    j["spikes_kept"] = (unsigned)g_spikes.size();
    return j;
}

door::Json FrameTimesCommand(const std::string& sub) {
    if (sub == "reset") {
        {
            std::lock_guard<std::mutex> l(g_m);
            g_all = Stats();
            g_spikes.clear();
            g_resetMs = FtNowMs();
        }
        door::Json j = door::Json::Object();
        j["ok"] = true;
        j["reset"] = true;
        return j;
    }
    if (sub.empty() || sub == "read") return FrameTimesRead();
    door::Json j = door::Json::Object();
    j["ok"] = false;
    j["error"] = "frametimes [read|reset]";
    return j;
}
