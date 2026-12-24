// LP1 stages: placed objects don't block the nav mesh (Squad7, 2026-12-23, job "objblock").
// LP2: cObjAdj::updatePush 0x00FA2820 (thiscall, RET 4) marks the nav polygons under each collision shape of an object
// (0x008384F0, thiscall on sPlanetAI 0x018528E0, RET 0xC: (shape node, clear, bits) -> cAISvPathManager::setNodeAttrIn*
// capsule / AABB / OBB) with bit 0x400000 (0x80000 for some category-2 types and a few LP2 areas). canUseLink 0x00FB5B40
// refuses a 0x400000 polygon unless the unit's +0xCD0 is 1, so soldiers (+0xCD0 = 3) path around every crate. With our
// big generated LP1 polygons a small crate blocks whole polygons: s121's pirate 82 was shut off from its route node by
// two uOm8639 (notes\engine\ai-and-think.md "What the game refuses on s121").
// LP1 has no such marking: its path nodes (cPathNode +0x68 bit 1, from the way data in sPathFind::buildMesh 0x006789E0)
// are never changed at run time, and LP1's cObjAdj (0x009B7C70..) only pushes units (applyPush 0x009B84D0); cPathFind's
// filters are the node flag, width +0x64 and a mask callback (expandNode 0x009D6870). Units go around objects by the
// push alone, as in LP1.
// Here: on LP1 stages a 0x400000 mark (the set; clears pass) that comes from cObjAdj::updatePush is dropped, except for
// classes in [LP1Test] Lp1ObjNavKeep (prefixes, comma separated; default "uOm83" = LP1 doors). On s104 the marks come
// from objects (uOm86xx), Akrid (uAk0E) and VS (uVs04 / 05 / CB) alike; LP1 marks none of them. Other marks (other bits,
// other callers) pass. [LP1Test] Lp1ObjNavBlock=0 (default) = LP1's rule; 1 = LP2's (every object blocks). LP2 areas:
// never touched.
#include "../lpc.h"
#include "../lp2_locks.h"
#include "mission.h"
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

typedef unsigned char u8;
constexpr DWORD kUpdatePush = 0x00FA2820;   // cObjAdj::updatePush (thiscall, 1 arg)
constexpr DWORD kMarkShape = 0x008384F0;    // sPlanetAI: nav attribute bits in a collision shape (thiscall, 3 args)
constexpr int kObjBit = 0x400000;
constexpr DWORD kNavArea = 0x00CE09C0;      // uOm::updateNavArea (thiscall, 1 arg: 0 = block, 1 = open; RET 4)

using Push_t = void(__fastcall*)(void*, void*, char);
using Mark_t = void(__fastcall*)(void*, void*, void*, char, int);
using NavArea_t = void(__fastcall*)(void*, void*, int);
Push_t oPush = nullptr;
Mark_t oMark = nullptr;
NavArea_t oNavArea = nullptr;

int g_block = 0;                     // [LP1Test] Lp1ObjNavBlock
std::vector<std::string> g_keep;     // [LP1Test] Lp1ObjNavKeep
thread_local void* t_adj = nullptr;  // the cObjAdj whose updatePush is running on this thread

struct Count { long set = 0, clear = 0, dropped = 0, area = 0; bool kept = false; };
std::mutex g_l;
std::map<std::string, Count> g_counts;   // per class, this stage
std::map<DWORD, long> g_other;           // 0x400000 marks from other callers (return address), this stage
std::string g_stage;                     // LP1 stage the cache is for
bool g_lp1 = false;

const char* ClassName(const u8* u) {   // getDTI = vtable slot 4; MtDTI name at +4
    using GetDTI_t = u8*(__fastcall*)(const void*, void*);
    Lp2LockSnap snap;
    __try {
        u8* dti = ((GetDTI_t)(*(void***)u)[4])(u, nullptr);
        return dti ? *(const char**)(dti + 4) : "?";
    } __except (Lp2LockFault(GetExceptionCode(), snap, "lp1_objblock.cpp ClassName")) { return "?"; }
}

bool OnLp1Stage() {   // caller holds g_l. Asked every time: marks come during the load too (VS, objects)
    std::string s = Lp1TableStage();
    if (s != g_stage) { g_stage = s; g_counts.clear(); g_other.clear(); }
    g_lp1 = !s.empty() && (s[0] == 's' || s[0] == 'S');
    return g_lp1;
}

const u8* AdjUnit(void* adj) {   // cObjAdj +0x48 = its unit
    __try { return *(const u8**)((u8*)adj + 0x48); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

bool Keep(const char* cls) {
    for (const std::string& k : g_keep) if (!k.empty() && strncmp(cls, k.c_str(), k.size()) == 0) return true;
    return false;
}

void __fastcall hkPush(void* adj, void* edx, char a) {
    void* was = t_adj;
    t_adj = adj;
    oPush(adj, edx, a);
    t_adj = was;
}

void __fastcall hkMark(void* ai, void* edx, void* shape, char clear, int bits) {
    if (bits == kObjBit) {
        void* adj = t_adj;
        void* ret = _ReturnAddress();
        std::lock_guard<std::mutex> l(g_l);
        if (OnLp1Stage()) {
            if (!adj) { g_other[(DWORD)(uintptr_t)ret]++; }
            else {
                const u8* unit = AdjUnit(adj);
                const char* cls = unit ? ClassName(unit) : "?";
                Count& c = g_counts[cls];
                (clear ? c.clear : c.set)++;
                c.kept = g_block > 0 || Keep(cls);
                // only the set is dropped: a clear is a plain AND-NOT (cAISvPathManager::setNodeAttrBits 0x00587050,
                // no count), so one for a mark made before (during the load, or a kept class) is harmless
                if (!c.kept && !clear) { c.dropped++; return; }
            }
        }
    }
    oMark(ai, edx, shape, clear, bits);
}

// uOm::updateNavArea: an object blocks (0x80000) or opens the polygons its collision shapes cover (sPlanetAI
// blockNavArea 0x00835540 / setNavAttrInCapsule 0x008355B0 / setNavAttrInBox 0x00835680 -> cAISvPathManager). s121: the
// uOm8639 crate at (-21446 -11431 75435) blocks polygon 1401, on the only short way to pirate 82 (canUseLink 0x00FB5B40
// refuses a 0x80000 polygon from one without it). Same rule as the marks above: the block is dropped, the open passes.
void __fastcall hkNavArea(void* om, void* edx, int open) {
    if (!open && om) {
        std::lock_guard<std::mutex> l(g_l);
        if (OnLp1Stage()) {
            const char* cls = ClassName((const u8*)om);
            Count& c = g_counts[cls];
            c.area++;
            c.kept = g_block > 0 || Keep(cls);
            if (!c.kept) { c.dropped++; return; }
        }
    }
    oNavArea(om, edx, open);
}

void OnUnload(const char* stage) {
    std::lock_guard<std::mutex> l(g_l);
    std::string s;
    for (auto& kv : g_counts) {
        char t[160];
        sprintf_s(t, " %s set %ld clear %ld area %ld%s;", kv.first.c_str(), kv.second.set, kv.second.clear, kv.second.area,
                  kv.second.kept ? " (kept)" : " (dropped)");
        s += t;
    }
    for (auto& kv : g_other) { char t[64]; sprintf_s(t, " other caller %08X x%ld;", (unsigned)kv.first, kv.second); s += t; }
    Lp1MissionLog("objblock: %s: object nav marks (0x400000 set / clear, 0x80000 area blocks):%s", stage ? stage : "?", s.empty() ? " none" : s.c_str());
    g_counts.clear();
    g_other.clear();
    g_stage.clear();
}
const Lp1StageHook kHook = {"objblock: LP1 objects don't block the nav mesh (Squad7)", nullptr, nullptr, nullptr, nullptr, OnUnload};

}  // namespace

// For the door / scenarios: "class set clear area dropped" per class on the current stage.
std::string Lp1ObjBlockCounts() {
    std::lock_guard<std::mutex> l(g_l);
    std::string s;
    for (auto& kv : g_counts) {
        char t[160];
        sprintf_s(t, "%s%s %ld %ld %ld %ld", s.empty() ? "" : ", ", kv.first.c_str(), kv.second.set, kv.second.clear, kv.second.area,
                  kv.second.dropped);
        s += t;
    }
    for (auto& kv : g_other) { char t[64]; sprintf_s(t, "%sother %08X %ld", s.empty() ? "" : ", ", (unsigned)kv.first, kv.second); s += t; }
    return s;
}

void Lp1ObjBlockInstall() {
    static bool done;
    if (done) return;
    done = true;
    std::wstring ini = g_gameDir + L"\\LPC.ini";
    g_block = GetPrivateProfileIntW(L"LP1Test", L"Lp1ObjNavBlock", 0, ini.c_str());
    wchar_t w[256] = {};
    GetPrivateProfileStringW(L"LP1Test", L"Lp1ObjNavKeep", L"uOm83", w, 256, ini.c_str());
    std::string cur;
    for (const wchar_t* p = w;; p++) {
        if (*p == L',' || *p == 0) {
            size_t a = cur.find_first_not_of(' '), b = cur.find_last_not_of(' ');
            if (a != std::string::npos) g_keep.push_back(cur.substr(a, b - a + 1));
            cur.clear();
            if (!*p) break;
        } else cur += (char)*p;
    }
    HookCode((void*)kUpdatePush, (void*)hkPush, (void**)&oPush, "cObjAdj::updatePush 0x00FA2820 (objblock: which object marks the nav mesh, Squad7)");
    HookCode((void*)kMarkShape, (void*)hkMark, (void**)&oMark, "nav attribute in a collision shape 0x008384F0 (objblock: LP1 objects don't block, Squad7)");
    HookCode((void*)kNavArea, (void*)hkNavArea, (void**)&oNavArea, "uOm::updateNavArea 0x00CE09C0 (objblock: LP1 objects don't block, Squad7)");
    Lp1MissionAddHook(&kHook);
    std::string k;
    for (auto& s : g_keep) k += (k.empty() ? "" : ",") + s;
    Log("lp1 objblock: [LP1Test] Lp1ObjNavBlock=%d (0 = LP1: objects don't block the nav mesh), Lp1ObjNavKeep=%s", g_block, k.c_str());
}
