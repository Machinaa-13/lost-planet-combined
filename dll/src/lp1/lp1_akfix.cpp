// Mission 0 parity fixes (Akfix, 2026-11-24). Notes: notes\lp1-missions.md "Green Eye's reach, s223 sounds and nests
// (Akfix, 2026-11-24)".
//
// s223-EN13: the tutorial Akrid's entrance sound. LP1 uAk09::vfunc_52 (0x00754930, the set-up at the wake) ends with
// playSeByName("EF\EF_AK09_TOJO\EF_AK09_TOJO", 0, unit, unit, 1) when the stage is 0x223 (and the unit's +0xB80 / +0xB84
// let it through: s223's one uAk09, group 20). LP2's uAk09::vfunc_52 has no such call, so ours was silent.
// Here: on s223, the first frame a uAk09 is awake (cUnit +0xD80 bit 21 clear, set-up done: +0x18 low byte set), the
// converted bank plays request 0 (lp1_audit.py writes lpc\voice\EF_AK09_TOJO; Lp1AudioCue "se EF_AK09_TOJO 0", 2D as
// every converted LP1 SE). Once per unit. [LP1Test] Ak09Tojo=1 (0 = off).
#include "../lpc.h"
#include "mission.h"
#include "lp1_voice.h"
#include <unordered_set>

namespace {

using u8 = unsigned char;
constexpr DWORD kPlanetUnit = 0x018D0CD0;   // g_sPlanetUnit: line i at +0x20 + 0x18 i, first unit +0xC
constexpr int kAkridLine = 23;
bool g_tojo = true;
std::unordered_set<u8*> g_seen;
long g_played;

template <class T> bool Rd(const void* p, T* out) {
    __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void OnLoad(const char*) { g_seen.clear(); }
void OnUnload(const char*) { g_seen.clear(); }

void OnFrame(const char*, double, float) {
    if (!g_tojo) return;
    u8* su = nullptr;
    if (!Rd((void*)kPlanetUnit, &su) || !su) return;
    u8* u = nullptr;
    Rd(su + 0x20 + kAkridLine * 0x18 + 0xC, &u);
    for (int n = 0; u && n < 4000; n++) {
        DWORD type = 0, f = 0, d80 = 0, act = 0;
        if (Rd(u + 0x1C, &type) && (type & 0xFFFF0000) == 0x03090000 && Rd(u + 4, &f) && ((f & 7) == 1 || (f & 7) == 2) &&
            Rd(u + 0xD80, &d80) && !((d80 >> 21) & 1) && Rd(u + 0x18, &act) && (act & 0xFF) && !g_seen.count(u)) {
            g_seen.insert(u);
            bool ok = Lp1AudioCue("se EF_AK09_TOJO 0");
            g_played++;
            Lp1MissionLog("akfix: uAk09 %p awake: SE EF_AK09_TOJO 0 %s (LP1 uAk09::vfunc_52 0x00754930 on s223)", u,
                          ok ? "played" : "FAILED (voices off or lpc\\voice\\EF_AK09_TOJO missing: lp1_audit.py)");
        }
        u8* next = nullptr;
        if (!Rd(u + 0xC, &next)) break;
        u = next;
    }
}

const Lp1StageHook kHook = {"akfix (s223 sounds)", "s223", OnLoad, OnFrame, nullptr, OnUnload};

}  // namespace

long Lp1AkfixTojoPlayed() { return g_played; }

void Lp1AkfixInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_tojo = GetPrivateProfileIntW(L"LP1Test", L"Ak09Tojo", 1, ini.c_str()) != 0;
    Lp1MissionAddHook(&kHook);
    Log("lp1 akfix: [LP1Test] Ak09Tojo=%d (s223 tutorial Akrid entrance SE)", g_tojo);
}
