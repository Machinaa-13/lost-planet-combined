// Dig piles (Cache, 2026-11-02): read and dig LP2's snow mounds from the dev door (`door dig [list|once|out]`).
//
// What the game does (notes\engine\weapons.md "Buried pickups / dig piles"):
//   uWeapon::vfunc_05 0x00C83A00 / uVitalSuit::vfunc_05 0x00B3D3E0 (the unit's set-up after creation) copy userData[3]
//   to mItemDigCnt (+0x1796). Non-zero: a mound is created (class 6, model 0x81, variant from userData[2]: 0 uOm8100,
//   1 uOm8103, 2 uOm8104) on the item, its life (mLifeMax +0x18D4 and mLife) = the dig count, its +0x1194 = the item.
//   While mItemDigCnt != 0 the weapon can't be picked up (0x009A9CF0) and the VS can't be boarded.
//   Each dig lowers the mound's life and sets mUCharFlag0 bit 3 (+ bit 2 when it reaches 0); uOm8100::vfunc_53
//   0x00D0B220 then sends the new life to the other players (0x00D0B0A0) and switches the mound's routine
//   (+0x19) to 3 (vfunc_95: shrink a little) or 4 (vfunc_96 0x00D0AB10: clear the item's mItemDigCnt, sink, remove).
//   uOm8100::vfunc_336 0x00D0B1A0 (__thiscall, int life, RET 4) = "set life to min(current, life)" with those flags;
//   the network receive (cNetRule::vfunc_06 -> 0x01015D10 case 2) calls it for remote players' digs, so it does not
//   re-broadcast (+0x2064 = 1). We call that: in solo it is exactly a dig; in co-op the other players would not see it.
#include "../lpc.h"
#include "dig.h"
#include "../lp2_locks.h"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault
#include <algorithm>
#include <cmath>

namespace {

constexpr int kPos = 0x30, kRno = 0x19, kLifeMax = 0x18D4, kItem = 0x1194, kDigCnt = 0x1796;
constexpr int kSlotSetLife = 336;  // uOm8100::vfunc_336 0x00D0B1A0

using GetLife_t = float(__thiscall*)(void*);
const GetLife_t GetLife = (GetLife_t)0x009B6F80;
using MoundSetLife_t = void(__fastcall*)(void*, void*, int);  // __thiscall, RET 4

const char* UnitClass(uint8_t* obj) {
    Lp2LockSnap lp2snap29;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        using GetDTI_t = uint8_t*(__fastcall*)(void*, void*);
        uint8_t* dti = ((GetDTI_t)(*(void***)obj)[4])(obj, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap29, "dig.cpp:29")) { return "?"; }
}
uint8_t* LineFirst(int line) {
    __try {
        uint8_t* su = *(uint8_t**)0x018D0CD0;  // g_sPlanetUnit: move lines at +0x20, 0x18 each, first unit +0xC
        return su ? *(uint8_t**)(su + 0x20 + line * 0x18 + 0xC) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
uint8_t* NextUnit(uint8_t* u) {
    __try { return *(uint8_t**)(u + 0xC); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
bool IsMound(const char* c) {
    return !strcmp(c, "uOm8100") || !strcmp(c, "uOm8103") || !strcmp(c, "uOm8104");
}

bool Fill(uint8_t* u, const char* cls, const float* from, DigMound& m) {
    __try {
        m.unit = u;
        m.cls = cls;
        memcpy(m.pos, u + kPos, sizeof(m.pos));
        m.life = GetLife(u);
        m.lifeMax = *(float*)(u + kLifeMax);
        m.rno = u[kRno];
        m.item = *(void**)(u + kItem);
        m.itemCls = m.item ? UnitClass((uint8_t*)m.item) : "";
        m.itemDigCnt = m.item ? *(int16_t*)((uint8_t*)m.item + kDigCnt) : 0;
        m.dist = 0.f;
        if (from) {
            float d = 0.f;
            for (int i = 0; i < 3; i++) d += (m.pos[i] - from[i]) * (m.pos[i] - from[i]);
            m.dist = sqrtf(d);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool CallSetLife(void* mound, int life) {
    Lp2LockSnap lp2snap70;   // Hang 2026-11-25: give back LP2 locks a fault leaves held
    __try {
        auto fn = (MoundSetLife_t)(*(void***)mound)[kSlotSetLife];
        fn(mound, nullptr, life);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), lp2snap70, "dig.cpp:70")) { return false; }
}

}  // namespace

bool DigUnitPos(void* unit, float out[3]) {
    if (!unit) return false;
    __try { memcpy(out, (uint8_t*)unit + kPos, 3 * sizeof(float)); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::vector<DigMound> DigList(const float* from) {
    std::vector<DigMound> out;
    for (int line = 0; line < 64; line++)
        for (uint8_t* u = LineFirst(line); u; u = NextUnit(u)) {
            const char* c = UnitClass(u);
            DigMound m;
            if (IsMound(c) && Fill(u, c, from, m)) out.push_back(m);
            if (out.size() > 512) break;
        }
    std::sort(out.begin(), out.end(), [](const DigMound& a, const DigMound& b) { return a.dist < b.dist; });
    return out;
}

bool DigNow(const float* from, bool all, float maxDist, std::string* why, std::string* what) {
    auto list = DigList(from);
    const DigMound* m = nullptr;
    for (auto& x : list)
        if (x.life > 0.f && x.rno != 4) { m = &x; break; }  // skip mounds already being removed
    if (!m) { *why = list.empty() ? "no snow mound in this area" : "every mound is already dug out"; return false; }
    if (maxDist > 0.f && m->dist > maxDist) {
        char b[160];
        _snprintf_s(b, _TRUNCATE, "nearest mound (%s) is %.0f cm away (max %.0f; teleport next to it or pass a range)",
                    m->cls.c_str(), m->dist, maxDist);
        *why = b;
        return false;
    }
    int now = (int)lroundf(m->life);
    int next = all || now <= 1 ? 0 : now - 1;
    if (!CallSetLife(m->unit, next)) { *why = "mound set-life faulted (caught)"; return false; }
    char b[200];
    _snprintf_s(b, _TRUNCATE, "%s at (%.0f, %.0f, %.0f) %.0f cm away: life %d -> %d of %.0f, item %s (mItemDigCnt %d)",
                m->cls.c_str(), m->pos[0], m->pos[1], m->pos[2], m->dist, now, next, m->lifeMax,
                m->itemCls.empty() ? "-" : m->itemCls.c_str(), m->itemDigCnt);
    *what = b;
    Log("dig: %s", b);
    return true;
}
