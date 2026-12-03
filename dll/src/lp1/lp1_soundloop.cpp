// Our LP1 sounds never outlive their wave (Loop, 2026-11-29). Chris: "sometimes there is audio looping" (Mission 0
// while grappling, a gun-like sound; Mission 1 a barrel). Notes: notes\engine\sound.md "Sounds that never end (Loop)".
//
// LP2 loops an SE voice whenever its wave has a loop in its smpl chunk (end > 0); there is no loop flag in the request.
// LP1 is the same (FWSE loop points; LP1 request kind 1 = play, as LP2's), and LP1 stops every looping SE it starts
// with an explicit stop (e.g. WP_0000 14, the wire reel: uHuman 0x0083EEF0 starts it, vfunc_265 / 364 / 453 / 458 stop
// it). Two ways ours broke that:
//   * lp1_hivesound.build_bank (used by lp1_se3d.py) gave every wave of a kind-1 request a whole-wave loop: all
//     positional object banks (OM_860EP barrels, OM_8601P roof pieces, OM_8633P rocks, OM_8317P / 8318P doors,
//     EF_SUITEKIP drips, EF_WATERP) looped for ever after a one-shot. Fixed in the data (lp1_se3d.py, loops only where
//     LP1's wave has loop points).
//   * lp1_unitsfx.cpp played WP_0000 14 (a real LP1 loop) at the end of a grapple pull and never stopped it. Fixed
//     there (owner per human, stopped when the human leaves the wire act).
// This file is the safety net and the measurement: every game update (warp hkAreaMove -> Lp1VoiceFrame ->
// Lp1CueLogFrame) it looks at LP2's 128 SE voices (sSound +0x20 + i * 0x4E0: +0x10 state, +0x14 status, +0x18 the
// rSoundRequest, +0x1C the request number, +0x24 the owner, +0x4D0 the rSoundPackage; startSeVoice 0x00578B20) and, for
// voices of our LP1 one-shot banks (lpc\<stage>\sound\unit\..., lpc\voice\...), compares the voice's age with its
// wave's length (parsed from our .srq / .spc on disk: samples / rate, pitch in cents at request +0x28). A voice still
// playing 0.5 s after its wave's end (and not re-requested in that time) is an overrun: logged, door event
// "sound_overrun", and with [LP1Test] SoundLoopGuard=1 (default) stopped through sSound::stopSe 0x005776E0
// (res, request, owner, 1; RET 0x10). Loops we mean to hold (WP_0000 14 while on the wire) register with
// Lp1SoundLoopHold and are left alone. Zone banks (lpc\<stage>\sound\EF_*, amb, bgm: LP1 ambience LP2's SE generator
// starts and stops) are not watched.
// Door: soundloop.active / overruns / stopped / held / worst / guard (fields.cpp). Scenario scenarios\suite\soundloop.py.
#include "../lpc.h"
#include "../door/json.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace door { void ProbeEvent(const char* kind, const Json& data); }   // door/probe.cpp

namespace {

BYTE** const kSound = (BYTE**)0x0185289C;   // sPlanet2Sound* (an sSound)
constexpr uint32_t kSeVoices = 0x20, kSeVoiceSize = 0x4E0, kSeVoiceCount = 128;
using SeStop_t = void(__fastcall*)(BYTE* snd, void* edx, BYTE* res, int req, int owner, int flag);   // RET 0x10
const SeStop_t SeStop = (SeStop_t)0x005776E0;

bool g_guard = true;
bool g_inited = false;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CopyPath(const BYTE* res, char* b) {
    __try { memcpy(b, res + 4, 64); b[64] = 0; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
double Now() { return LpcTestNow(); }   // Turbo 2026-11-29: QPC seconds; game time under the door's test-only `time speed` (lpc.h)

// ---------------------------------------------------------------- our banks as files: request -> wave length / loop
struct ReqInfo { float seconds = 0; bool loop = false; bool known = false; };
struct BankInfo { bool ok = false; std::map<int, ReqInfo> req; float maxSeconds = 0; bool anyLoop = false; };
std::map<std::string, BankInfo> g_bankInfo;   // lower-case path (no extension)

bool ReadFile(const std::string& rel, std::vector<uint8_t>* out) {
    std::wstring w(rel.begin(), rel.end());
    FILE* f = _wfopen((g_gameDir + L"\\nativePC\\" + w).c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = n > 0 && n < (64 << 20);
    if (ok) { out->resize((size_t)n); ok = fread(out->data(), 1, (size_t)n, f) == (size_t)n; }
    fclose(f);
    return ok;
}
template <class T> bool Get(const std::vector<uint8_t>& d, size_t o, T* v) {
    if (o + sizeof(T) > d.size()) return false;
    memcpy(v, d.data() + o, sizeof(T));
    return true;
}
struct Wave { float seconds = 0; bool loop = false; };
// SPAC v10 (lp1_sound_fmt.py): waves from 0x20 (RIFF header without samples, or -1), splits 0x2C (program, split, ...,
// +0x28 wave index). MS-ADPCM fmt: +4 rate, +12 block align, +18 samples per block; smpl data +44 / +48 loop start / end.
bool ParseSpac(const std::vector<uint8_t>& d, std::vector<Wave>* waves, std::map<std::pair<int, int>, int>* splits) {
    uint32_t nw = 0, nsp = 0, osp = 0;
    if (d.size() < 0x20 || memcmp(d.data(), "SPAC", 4) || !Get(d, 8, &nw) || !Get(d, 16, &nsp) || !Get(d, 24, &osp)) return false;
    if (nw > 4096 || nsp > 65536) return false;
    size_t o = 0x20;
    for (uint32_t i = 0; i < nw; i++) {
        int32_t first = 0;
        if (!Get(d, o, &first)) return false;
        if (first == -1) { waves->push_back(Wave()); o += 4; continue; }
        uint32_t riff = 0;
        if (!Get(d, o + 4, &riff)) return false;
        size_t p = o + 12, end = o + 8 + riff;
        uint32_t rate = 0, ds = 0, spb = 0, ls = 0, le = 0;
        uint16_t align = 0;
        bool haveData = false;
        for (int guard = 0; guard < 16 && p + 8 <= d.size(); guard++) {
            char id[4]; uint32_t sz = 0;
            memcpy(id, d.data() + p, 4);
            if (!Get(d, p + 4, &sz)) return false;
            if (!memcmp(id, "fmt ", 4)) {
                Get(d, p + 8 + 4, &rate); Get(d, p + 8 + 12, &align);
                uint16_t s16 = 0; Get(d, p + 8 + 18, &s16); spb = s16;
                p += 8 + sz + (sz & 1);
            } else if (!memcmp(id, "data", 4)) {
                ds = sz; haveData = true; p += 8;          // the samples are in the pool, not here
            } else if (!memcmp(id, "smpl", 4)) {
                Get(d, p + 8 + 44, &ls); Get(d, p + 8 + 48, &le);
                p += 8 + sz + (sz & 1);
                break;
            } else {
                p += 8 + sz + (sz & 1);
            }
            if (haveData && p >= end - ds) break;
        }
        if (!haveData) return false;
        Wave w;
        double samples = (align && spb) ? (double)(ds / align) * spb : 0.0;
        w.seconds = rate ? (float)(samples / rate) : 0.f;
        w.loop = le > 0 && le > ls;
        waves->push_back(w);
        o += (size_t)riff - ds + 8;                        // header length (as lp1_sound_fmt.Spac.load)
    }
    for (uint32_t i = 0; i < nsp; i++) {
        uint32_t pid = 0, sno = 0, wi = 0;
        size_t q = osp + 0x2C * (size_t)i;
        if (!Get(d, q, &pid) || !Get(d, q + 4, &sno) || !Get(d, q + 0x28, &wi)) return false;
        (*splits)[{(int)pid, (int)sno}] = (int)wi;
    }
    return true;
}
void LoadBank(const std::string& path, BankInfo& B);
BankInfo& Info(const std::string& path) {
    auto it = g_bankInfo.find(path);
    if (it != g_bankInfo.end()) return it->second;
    BankInfo& B = g_bankInfo[path];
    LoadBank(path, B);
    return B;
}
// (Tracer 2026-11-29: split from Info so the F11 sound panel can read lengths without touching g_bankInfo)
void LoadBank(const std::string& path, BankInfo& B) {
    std::vector<uint8_t> q, s;
    std::vector<Wave> waves;
    std::map<std::pair<int, int>, int> splits;
    if (!ReadFile(path + ".srq", &q) || !ReadFile(path + ".spc", &s) || !ParseSpac(s, &waves, &splits)) {
        Log("lp1 soundloop: %s: bank files not read (not watched)", path.c_str());
        return;
    }
    uint32_t n = 0;
    if (q.size() < 0x34 || memcmp(q.data(), "SREQ", 4) || !Get(q, 8, &n) || n > 65536) return;
    for (uint32_t i = 0; i < n; i++) {
        size_t r = 0x34 + 0xA0 * (size_t)i;
        uint16_t no = 0, pg = 0, sp = 0;
        uint8_t kind = 0;
        int32_t cents = 0;
        if (!Get(q, r, &no) || !Get(q, r + 8, &kind) || !Get(q, r + 0x1E, &pg) || !Get(q, r + 0x20, &sp) || !Get(q, r + 0x28, &cents)) break;
        if (kind != 1) continue;   // 4 = a random set: its members are kind-1 requests of the same bank
        auto w = splits.find({pg, sp});
        if (w == splits.end() || w->second < 0 || w->second >= (int)waves.size()) continue;
        ReqInfo R;
        float speed = powf(2.f, (float)cents / 1200.f);
        R.seconds = waves[w->second].seconds / (speed > 0.01f ? speed : 1.f);
        R.loop = waves[w->second].loop;
        R.known = true;
        B.req[no] = R;
        if (R.seconds > B.maxSeconds) B.maxSeconds = R.seconds;
        B.anyLoop |= R.loop;
    }
    B.ok = true;
    return;
}
std::string Lower(const char* p) {
    std::string s(p);
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
// our one-shot banks: unit banks (lp1_unitsfx.py) and lpc\voice\... (lp1_se3d.py positional banks, lp1_voice.py 2D)
bool Watched(const std::string& p) {
    if (p.compare(0, 4, "lpc\\") != 0) return false;
    return p.find("\\sound\\unit\\") != std::string::npos || p.compare(0, 10, "lpc\\voice\\") == 0;
}

// ---------------------------------------------------------------- held loops (Lp1SoundLoopHold)
struct Hold { const void* res; int req; int owner; };
std::vector<Hold> g_holds;
bool Held(const void* res, int req, int owner) {
    for (const Hold& h : g_holds)
        if (h.res == res && h.req == req && (h.owner == -1 || h.owner == owner)) return true;
    return false;
}

// ---------------------------------------------------------------- the watch
struct Track { BYTE* res = nullptr; int req = -1; int owner = 0; double age = 0; bool on = false; double stopAt = -1; bool over = false; double nextNote = 0; };
Track g_tr[kSeVoiceCount];
std::map<std::pair<const void*, int>, double> g_lastReq;   // our requests (Lp1SoundLoopNoteRequest): last request time
// Fix2 2026-12-02: SE requests come from LP2's worker threads (unit updates in sMain::parallelFor, Scaleform): unlocked
// inserts from several threads broke the tree and 5 workers spun in its lookup for ever (LP2f hang at the LP2 1-3
// intro, crash61202-144621-hang.txt: hkSePlayAt -> Lp1SoundLoopNoteRequest -> map _Find_lower_bound).
SRWLOCK g_reqLock = SRWLOCK_INIT;
volatile LONG g_stressRunning, g_stressThreads;   // Crash4 2026-12-03: door soundloop.stress (Lp1SoundLoopStress below)
volatile LONG64 g_stressCalls;
volatile double g_stressUntil;
unsigned g_active, g_overruns, g_stopped, g_logged, g_lp2Notes;
// sounds meant to last (LP2 area ambience / SE generator zones, music-like beds): not noted
bool Ambience(const std::string& p) {
    static const char* const k[] = {"\\event\\", "\\bgm\\", "\\env\\", "\\amb", "\\seq_", "\\ef\\", "lpc\\"};
    for (const char* x : k) if (p.find(x) != std::string::npos) return true;
    return false;
}
double g_worst;          // seconds past the expected end, worst of the voices playing now
double g_worstEver;
double g_last;

bool SePaused() {        // sPlanet2Sound +0x42AB6 bit 0: every SE paused (0x00577800; LP2's pause menu)
    BYTE* s = nullptr; uint8_t b = 0;
    return Rd(kSound, &s) && s && Rd(s + 0x42AB6, &b) && (b & 1);
}
bool StopVoice(BYTE* res, int req, int owner) {
    int32_t refs = 0;
    if (!res || !Rd(res + 0x44, &refs) || refs < 1) return false;   // a freed request: addRef would DebugBreak (Hang)
    Lp2LockSnap snap;
    __try { BYTE* s = *kSound; if (!s) return false; SeStop(s, nullptr, res, req, owner, 1); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_soundloop.cpp StopVoice")) { return false; }
}

}  // namespace

// Loops we start on purpose (lp1_unitsfx.cpp: WP_0000 14 while a human is on the wire): not overruns while held.
// owner -1 = every owner. on=false takes the hold back (the caller stops the sound itself).
void Lp1SoundLoopHold(const void* res, int req, int owner, bool on) {
    for (size_t i = 0; i < g_holds.size(); i++)
        if (g_holds[i].res == res && g_holds[i].req == req && g_holds[i].owner == owner) {
            if (!on) g_holds.erase(g_holds.begin() + i);
            return;
        }
    if (on && g_holds.size() < 64) g_holds.push_back(Hold{res, req, owner});
}
// lp1_cuelog.cpp's positional SE hook: one of our banks was requested (a new voice of it is not an overrun of the old)
void Lp1SoundLoopNoteRequest(const void* res, int req) {
    if (!res) return;
    double now = Now();
    AcquireSRWLockExclusive(&g_reqLock);
    if (g_lastReq.size() < 4096) g_lastReq[{res, req}] = now;
    ReleaseSRWLockExclusive(&g_reqLock);
}

void Lp1SoundLoopFrame() {
    if (!g_inited) {
        g_inited = true;
        g_guard = GetPrivateProfileIntW(L"LP1Test", L"SoundLoopGuard", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;
        Log("lp1 soundloop: %s ([LP1Test] SoundLoopGuard: our LP1 one-shot SEs that play past their wave's end are %s)",
            g_guard ? "on" : "watch only", g_guard ? "stopped" : "only logged");
    }
    double now = Now();
    double dt = g_last > 0 ? now - g_last : 0.0;
    g_last = now;
    if (dt > 0.1) dt = 0.1;              // a load / hitch: not counted as play time
    if (SePaused()) dt = 0.0;
    BYTE* snd = nullptr;
    if (!Rd(kSound, &snd) || !snd) return;
    unsigned active = 0;
    double worst = 0;
    for (uint32_t i = 0; i < kSeVoiceCount; i++) {
        BYTE* v = snd + kSeVoices + i * kSeVoiceSize;
        uint32_t st = 0, ss = 0;
        BYTE* res = nullptr; int req = -1, owner = 0;
        Track& T = g_tr[i];
        bool on = Rd(v + 0x10, &st) && Rd(v + 0x14, &ss) && ((st != 0 && ss != 2) || ss == 1 || ss == 5) &&
                  Rd(v + 0x18, &res) && res && Rd(v + 0x1C, &req) && Rd(v + 0x24, &owner);
        if (!on || res != T.res || req != T.req || owner != T.owner) {
            T = Track();
            if (!on) continue;
            T.res = res; T.req = req; T.owner = owner; T.on = true;
        }
        T.age += dt;
        char pb[65] = {0};
        if (!CopyPath(res, pb)) continue;
        std::string path = Lower(pb);
        if (!Watched(path)) {   // LP2's own banks: only logged (their loops are LP2's to stop), once at 20 s, then each minute
            if (T.age >= T.nextNote && T.age >= 20.0 && g_lp2Notes < 60 && !Ambience(path)) {
                T.nextNote = T.age + 60.0;
                g_lp2Notes++;
                Log("lp1 soundloop: LP2 voice %s request %d (owner %08X) playing %.0f s (not ours: logged only)", pb, req, (unsigned)owner, T.age);
                door::Json j = door::Json::Object();
                j["path"] = std::string(pb);
                j["request"] = req;
                j["seconds"] = (double)(int)T.age;
                door::ProbeEvent("sound_long_lp2", j);
            }
            continue;
        }
        active++;
        BankInfo& B = Info(path);
        if (!B.ok) continue;
        auto r = B.req.find(req);
        float len = r != B.req.end() ? r->second.seconds : B.maxSeconds;
        bool loops = r != B.req.end() ? r->second.loop : B.anyLoop;
        if (len <= 0.f) continue;
        double past = T.age - (len + 0.5);
        double lastReq = -1.0;
        AcquireSRWLockShared(&g_reqLock);
        auto lr = g_lastReq.find({res, req});
        if (lr != g_lastReq.end()) lastReq = lr->second;
        ReleaseSRWLockShared(&g_reqLock);
        if (lastReq >= 0.0 && now - lastReq < len + 0.5) continue;   // asked again: a newer voice of it
        if (past <= 0 || Held(res, req, owner)) continue;
        if (past > worst) worst = past;
        if (!T.over) {
            T.over = true;
            g_overruns++;
            if (g_logged++ < 40)
                Log("lp1 soundloop: %s request %d (owner %08X) still playing %.1f s after its %.2f s wave (%s)%s", pb, req,
                    (unsigned)owner, past + 0.5, len, loops ? "looping wave" : "one-shot", g_guard ? ": stopped" : "");
            door::Json j = door::Json::Object();
            j["path"] = std::string(pb);
            j["request"] = req;
            j["seconds"] = (double)(int)(T.age * 100.0) / 100.0;
            j["expected"] = (double)(int)(len * 100.0) / 100.0;
            j["looping"] = loops;
            door::ProbeEvent("sound_overrun", j);
        }
        if (g_guard && (T.stopAt < 0 || now - T.stopAt > 1.0)) {
            if (StopVoice(res, req, owner)) g_stopped++;
            T.stopAt = now;
        }
    }
    g_active = active;
    g_worst = worst;
    if (worst > g_worstEver) g_worstEver = worst;
    AcquireSRWLockExclusive(&g_reqLock);
    if (g_lastReq.size() > 2048) g_lastReq.clear();
    ReleaseSRWLockExclusive(&g_reqLock);
}
// stage going away (before lp1_unitsfx releases its banks): every looping voice of ours stops with it, held or not
void Lp1SoundLoopStopAll(const char* why) {
    BYTE* snd = nullptr;
    if (!Rd(kSound, &snd) || !snd) return;
    unsigned n = 0;
    for (uint32_t i = 0; i < kSeVoiceCount; i++) {
        BYTE* v = snd + kSeVoices + i * kSeVoiceSize;
        uint32_t st = 0, ss = 0;
        BYTE* res = nullptr; int req = -1, owner = 0;
        if (!Rd(v + 0x10, &st) || !Rd(v + 0x14, &ss) || !((st != 0 && ss != 2) || ss == 1 || ss == 5)) continue;
        if (!Rd(v + 0x18, &res) || !res || !Rd(v + 0x1C, &req) || !Rd(v + 0x24, &owner)) continue;
        char pb[65] = {0};
        if (!CopyPath(res, pb)) continue;
        std::string path = Lower(pb);
        if (!Watched(path)) continue;
        BankInfo& B = Info(path);
        auto r = B.req.find(req);
        if (!B.ok || r == B.req.end() || !r->second.loop) continue;
        if (StopVoice(res, req, owner)) n++;
    }
    g_holds.clear();
    if (n) Log("lp1 soundloop: %s: %u looping voice(s) of our banks stopped", why, n);
}
bool Lp1SoundLoopDoorGet(const char* name, double* v) {
    if (!strcmp(name, "active")) *v = g_active;
    else if (!strcmp(name, "overruns")) *v = g_overruns;
    else if (!strcmp(name, "stopped")) *v = g_stopped;
    else if (!strcmp(name, "held")) *v = (double)g_holds.size();
    else if (!strcmp(name, "worst")) *v = g_worstEver;
    else if (!strcmp(name, "guard")) *v = g_guard ? 1 : 0;
    else if (!strcmp(name, "stress")) *v = g_stressRunning;            // Crash4: 1 while the stress threads run
    else if (!strcmp(name, "stressCalls")) *v = (double)g_stressCalls;
    else if (!strcmp(name, "lastReq")) { AcquireSRWLockShared(&g_reqLock); *v = (double)g_lastReq.size(); ReleaseSRWLockShared(&g_reqLock); }
    else return false;
    return true;
}
// Crash4 2026-12-03: regression for the worker race Fix2 locked (door `write soundloop.stress <seconds>`, scenario
// crash_warploop): 4 threads note requests as fast as they can while the game thread's frame searches and clears the
// table, as LP2's move workers do during s111's rock falls. Unlocked this broke the tree within a second (MissionDiff's
// s111 hang 2026-12-02 17:48, LP2n: a worker spinning in std::map::operator[] under hkRockBreak -> hkSePlayAt).
namespace {
DWORD WINAPI StressThread(LPVOID p) {
    unsigned seed = (unsigned)(uintptr_t)p * 2654435761u;
    while (GetTickCount64() / 1000.0 < g_stressUntil) {   // wall clock (a paused / slowed game must not stretch it)
        for (int i = 0; i < 256; i++) {
            seed = seed * 1664525u + 1013904223u;
            const void* res = (const void*)(uintptr_t)(0x7FF00000u + ((seed >> 8) % 3000u) * 16u);   // never a real request
            Lp1SoundLoopNoteRequest(res, (int)(seed >> 28));
        }
        InterlockedAdd64(&g_stressCalls, 256);
    }
    if (InterlockedDecrement(&g_stressThreads) == 0) InterlockedExchange(&g_stressRunning, 0);
    return 0;
}
}  // namespace
bool Lp1SoundLoopStress(double seconds) {
    if (g_stressRunning || seconds <= 0) return false;
    if (seconds > 30) seconds = 30;
    g_stressCalls = 0;
    g_stressUntil = GetTickCount64() / 1000.0 + seconds;
    InterlockedExchange(&g_stressRunning, 1);
    InterlockedExchange(&g_stressThreads, 4);
    for (int i = 0; i < 4; i++) {
        HANDLE h = CreateThread(nullptr, 0, StressThread, (LPVOID)(uintptr_t)(i + 1), 0, nullptr);
        if (h) CloseHandle(h);
        else if (InterlockedDecrement(&g_stressThreads) == 0) InterlockedExchange(&g_stressRunning, 0);
    }
    Log("lp1 soundloop: stress test: 4 threads note requests for %.0f s (the game thread keeps searching / clearing)", seconds);
    return true;
}
bool Lp1SoundLoopDoorSet(const char* name, double v) {
    if (!strcmp(name, "stress")) return Lp1SoundLoopStress(v);
    if (!strcmp(name, "guard")) { g_guard = v != 0; Log("lp1 soundloop: guard %s (door)", g_guard ? "on" : "off (watch only)"); return true; }
    if (!strcmp(name, "reset")) { g_overruns = g_stopped = 0; g_worstEver = 0; g_logged = 0; return true; }
    if (!strcmp(name, "dump")) {   // every SE voice playing now (any bank) with its age: LPC.log "lp1 soundloop: voice ..."
        BYTE* snd = nullptr;
        if (!Rd(kSound, &snd) || !snd) return false;
        unsigned n = 0;
        for (uint32_t i = 0; i < kSeVoiceCount; i++) {
            const Track& T = g_tr[i];
            if (!T.on || !T.res) continue;
            char pb[65] = {0};
            if (!CopyPath(T.res, pb)) continue;
            Log("lp1 soundloop: voice %3u %s request %d owner %08X playing %.1f s", i, pb, T.req, (unsigned)T.owner, T.age);
            n++;
        }
        Log("lp1 soundloop: %u SE voice(s) playing", n);
        return true;
    }
    return false;
}

// Tracer 2026-11-29: the wave length of each request of one of our banks (lower-case path without extension, as Info)
// for the F11 "Sounds & effects" panel (dev\tracer.cpp keeps its own cache). Reads the files only: any thread.
bool Lp1SoundLoopBankLengths(const char* path, std::map<int, std::pair<float, bool>>* out) {
    if (!path || !out) return false;
    BankInfo B;
    LoadBank(Lower(path), B);
    for (auto& kv : B.req) (*out)[kv.first] = {kv.second.seconds, kv.second.loop};
    return B.ok;
}
