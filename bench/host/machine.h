// bench_host: runs a function of the game's exe, or ours, natively in this 32-bit process on made-up or recorded memory.
//
// Memory model ("managed" pages): .data of the exe, the arena (objects we invent), recorded pages of a real game. All
// of them start inaccessible. The first touch faults, the page is filled with content that depends only on the current
// case, and the run goes on. After a run every touched page is compared with what it held before, byte for byte: that
// finds every write without having to understand a single instruction. Ours then runs on exactly the same memory at the
// same addresses.
// Stepping (trap flag) is only used to steer: which branches ran, which fields were read, what they were compared with.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>
extern "C" {
#include "../../dll/third_party/minhook/src/hde/hde32.h"
}
typedef uint32_t u32; typedef uint8_t u8; typedef uint16_t u16; typedef uint64_t u64;

constexpr u32 IMG = 0x00400000, IMG_END = 0x01A23000, IMG_END64K = 0x01A30000;
constexpr u32 STK = 0x2E000000, STK_SIZE = 0x100000, ENTRY_ESP = STK + 0xC0000;
constexpr u32 TRAP = 0x2F000000, TRAP_SIZE = 0x10000, VSLOT = TRAP + 0x8000;    // VSLOT: empty virtual functions, see MachineInit
constexpr u32 ARENA = 0x30000000, ARENA_SIZE = 0x20000000, OBJ = 0x40000, OBJ_BASE = 0x8000;
constexpr u32 REGLOC = 0xFFFF0000;   // pseudo addresses: the registers on entry (eax ecx edx ebx esp ebp esi edi)
constexpr u32 RETLOC = 0xE0000000;   // pseudo addresses: results of calls we answered ourselves
constexpr int MAXARG = 12;

inline u32 mix(u32 a, u32 b) { u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u); h ^= h >> 15; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; return h ^ (h >> 16); }
inline float asF(u32 v) { float f; memcpy(&f, &v, 4); return f; }
inline u32 asU(float f) { u32 v; memcpy(&v, &f, 4); return v; }
inline bool nanInf(u32 v) { return (v & 0x7F800000u) == 0x7F800000u; }

enum Role : u8 { R_NONE = 0, R_PTR, R_FLOAT, R_SMALL, R_FIXED };

struct Overlay { u32 addr, val; u8 size; bool exotic; };
struct Case {
    u32 seed = 1; int profile = 0;          // 0 mixed values, 1 zeros, 2 small numbers, 9 recorded memory as it is
    std::vector<Overlay> ov;
    bool exotic() const { for (auto& o : ov) if (o.exotic) return true; return false; }
};
struct Origin { bool ok = false; u32 addr = 0; u8 size = 0, shift = 0; u32 mask = 0xFFFFFFFF, add = 0; };
struct Read { u32 addr, val, ip; u8 size; bool flt; };
struct Cmp { u32 ip; Origin o; u32 target; u8 kind; };   // kind 'c' value compare, 'f' float compare, 't' bit test (target = mask)
struct Change { u32 addr, before, after; };
struct Event { u32 target, ecx; u32 args[8]; int n; };
struct Run {
    bool ok = false; std::string why; bool system = false, retry = false, timeout = false;
    u32 eax = 0, edx = 0, esp = 0, ebx = 0, esi = 0, edi = 0, ebp = 0; bool hasSt0 = false; double st0 = 0;
    std::vector<Change> ch; std::vector<Event> ev;
    std::vector<u32> bail;                   // where it stopped, for messages
};
struct Stub { u32 addr; int pop = -1; bool confirmed = false, fp = false; int guess = 0, tried = 0; int idx = 0; };
struct Outcome { u32 ip, to; bool operator<(const Outcome& o) const { return ip != o.ip ? ip < o.ip : to < o.to; } bool operator==(const Outcome& o) const { return ip == o.ip && to == o.to; } };
struct Scan { std::set<u32> ins; std::set<Outcome> outs; int retN = -1; bool x87 = false, weird = false; int jumps = 0; std::set<u32> calls; };

extern std::vector<std::string> g_imports;
void MachineInit(const char* exePath, const char* statePath);
void ScanFn(u32 a, u32 lo, u32 hi, Scan& s, int depth);
void Reset();                                 // forget everything learned (a new function)
Run Exec(void* fn, const Case& c, int variant, bool step, bool ours);
std::string LocName(u32 a);
u32 LocValue(u32 a, const Case& c);
u32 Provide(u32 a, const Case& c);            // dword content of a managed address before the run

// what one function call needs to know, set per function
struct Setup { u32 fn = 0; int retN = 0; char args[16] = ""; bool thisCall = true; bool known = false; const std::set<u32>* own = nullptr; u32 recEcx = 0, recArgs[8] = {}; bool rec = false; u16 fcw = 0x027F; u32 mxcsr = 0x1F80; };
extern Setup g_setup;
extern u32 g_oursFrom, g_oursTo;              // where our DLL's code is
extern volatile ULONGLONG g_deadline;           // this function's time is over then (GetTickCount64); 10 s later the process stops itself
extern int g_learned;                         // goes up with every role learned: stored cases then mean something else
extern std::unordered_map<u32, u8> g_role;    // location -> Role
extern std::map<u32, Stub> g_stubs;
extern std::set<int> g_hidden;                // registers (not ecx) that are used as an argument
// trace of the last stepped run
extern std::vector<Read> g_reads; extern std::vector<Cmp> g_cmps; extern std::map<Outcome, u32> g_edges; extern u32 g_steps;
