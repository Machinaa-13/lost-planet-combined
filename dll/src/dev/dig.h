// Dig piles (Cache, 2026-11-02): LP2's buried pickups ("Q Dig" snow mounds uOm8100/8103/8104) for the dev door.
// How digging works: notes\engine\weapons.md "Buried pickups / dig piles". Dev builds only (called from the door).
#pragma once
#include <string>
#include <vector>

struct DigMound {
    void* unit;           // the mound (uOm81XX)
    std::string cls;      // uOm8100 / uOm8103 / uOm8104
    float pos[3];
    float life, lifeMax;  // digs left / digs needed (mound life = the item's userData[3])
    int rno;              // routine byte +0x19 (3 = dug once, 4 = dug out)
    void* item;           // the buried weapon / VS (+0x1194)
    std::string itemCls;
    int itemDigCnt;       // the item's mItemDigCnt (+0x1796): non-zero = still buried (can't be picked up / boarded)
    float dist;           // cm from `from`
};

// Every live snow mound, nearest first (any thread; guarded reads).
std::vector<DigMound> DigList(const float* from);
// Game thread (door job at the safe point): dig the mound nearest to `from` once (all = until it is dug out), through
// the mound's own "set life" entry (vtable slot 336, the one the network handler cNetRule 0x01015D10 case 2 uses).
bool DigNow(const float* from, bool all, float maxDist, std::string* why, std::string* what);
// a unit's position (+0x30), guarded; false for null / unreadable
bool DigUnitPos(void* unit, float out[3]);
