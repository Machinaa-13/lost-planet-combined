// LiveUnit (Tracer, 2026-11-29): a unit / effect pointer that knows when it went stale. Use it instead of a raw unit
// pointer you keep across frames (Crash.md's HARD lesson as a type: Lp1StageHook::onUnload runs AFTER the old area's
// units were freed, and LP2 hands the same addresses to the next stage's units and pooled effects).
//
//   LiveUnit g_vs;                 // a global or member
//   g_vs.set(unit);                // remembers AreaExitCount(), the vtable and the move flags' "alive" state
//   if (u8* u = g_vs.get()) ...    // null once stale: another area instance, off the move lines, another vtable,
//                                  // or LP2's own alive flags (+4 & 7 is 1 or 2) cleared. Write / call LP2 only through get().
//   g_vs.getQuick()                // the same without walking the move lines (area instance + vtable + flags):
//                                  // for per-frame checks of many units; get() before a write after a long gap
//   g_vs.raw()                     // the old address for log lines only; never write through it
//
// Host side (src\*.cpp, src\lp1, src\dev, src\door, src\ui): AreaExitCount() lives in dev\warp.cpp. The hot-swappable
// module (rebuild\, game\, feel\, dev.cpp, party.cpp) has no AreaExitCount forward yet: ask the lead before using it there.
// The stale-pointer sweep (door `quarantine sweep`, dev\tracer.cpp) reports a LiveUnit holding a freed unit as "LiveUnit
// (safe: get() is null)" instead of as a raw stale pointer, by the magic word after the fields.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

unsigned AreaExitCount();   // dev\warp.cpp: campaign areas exited so far

class LiveUnit {
public:
    static const DWORD kMagic = 0x55564C4C;   // 'LLVU' after the fields: the sweep recognises a LiveUnit
    LiveUnit() = default;
    explicit LiveUnit(void* u) { set(u); }
    void set(void* u) {
        p_ = (unsigned char*)u;
        exits_ = AreaExitCount();
        vt_ = 0;
        if (p_ && !Read(p_, &vt_)) p_ = nullptr;
    }
    void clear() { p_ = nullptr; vt_ = 0; }
    // the unit, or null once it is not the same live unit any more
    unsigned char* get() const { return getQuick() && OnLines(p_) ? p_ : nullptr; }
    unsigned char* getQuick() const {
        if (!p_ || AreaExitCount() != exits_) return nullptr;
        DWORD vt = 0, fl = 0;
        if (!Read(p_, &vt) || vt != vt_ || !Read(p_ + 4, &fl)) return nullptr;
        fl &= 7;
        return (fl == 1 || fl == 2) ? p_ : nullptr;
    }
    unsigned char* raw() const { return p_; }
    bool sameArea() const { return p_ && AreaExitCount() == exits_; }
    unsigned exits() const { return exits_; }
    explicit operator bool() const { return get() != nullptr; }
    bool operator==(const void* u) const { return p_ == u; }

    // u is on one of sPlanetUnit's 64 move lines now (g_sPlanetUnit 0x018D0CD0: lines at +0x20, 0x18 each, head +0xC,
    // next unit +0xC). Game thread (or accept a racy answer).
    static bool OnLines(const void* u) {
        unsigned char* su = nullptr;
        if (!u || !Read((const void*)0x018D0CD0, &su) || !su) return false;
        for (int line = 0; line < 64; line++) {
            unsigned char* x = nullptr;
            Read(su + 0x20 + line * 0x18 + 0xC, &x);
            for (int n = 0; x && n < 8192; n++) {
                if (x == u) return true;
                if (!Read(x + 0xC, &x)) break;
            }
        }
        return false;
    }

private:
    template <class T> static bool Read(const void* a, T* out) {
        __try { *out = *(const T*)a; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    unsigned char* p_ = nullptr;
    unsigned exits_ = 0;
    DWORD vt_ = 0;
    DWORD magic_ = kMagic;
};
