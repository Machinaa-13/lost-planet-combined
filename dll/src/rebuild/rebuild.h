// Rebuild framework: swap original game functions for our C++ one at a time, and verify them by behaviour.
//
// Each rebuilt function is registered with its address, the LPC.ini group that switches it, and what memory it
// touches (bytes of *this, pointer arguments, pointers stored inside *this). Three modes:
//   off     the original runs.
//   use     [Rebuild] <group>=1 (or <name>=1): our function runs instead of the original.
//   verify  [Rebuild] Verify=1: the original runs for real; in the same call we run ours on copies of the
//           memory it touches (taken just before the original ran) and compare the results with what the
//           original produced (floats within a tolerance). Results go to rebuild-verify.csv per situation.
#pragma once
#include "../lpc.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace rb {

struct PtrArg { int index; int size; };       // pointer argument: snapshot `size` bytes it points to
struct Inner { int thisOffset; int size; };   // pointer stored in *this at thisOffset: snapshot `size` bytes

struct Info {
    const char* name;
    DWORD address;
    const char* group;
    int thisSize;                 // bytes of *this to snapshot (0: function doesn't touch *this)
    std::vector<PtrArg> args;
    std::vector<Inner> inner;
    void* hook = nullptr;         // our hook entry
    void* original = nullptr;     // MinHook trampoline to the game's code
    bool use = false, verify = false;
};

Info* Register(const Info& info);   // during static init, from REBUILD_* registrations
void InstallAll();                  // after MinHook init: read LPC.ini, hook everything
const char* Situation();            // "foot", "aim", "vs" (+ camera mode), "menu"
void NoteCamera(void* uCtrlCamera); // the update hook records the active gameplay camera
void* Camera();
void NoteFrame();                  // once per game frame (dev\warp.cpp hkAreaMove)
void* CameraIfFresh();              // Camera() if the camera update ran in the last 0.5 s or 2 game frames (else null: not in gameplay)
void LogCameraState();

// dev door (src\door): list and switch rebuilt functions live (call on the game thread at the safe point)
struct SwitchInfo { const char* name; DWORD address; const char* group; bool use, verify, hooked; };
std::vector<SwitchInfo> Switches();
bool Switch(const char* nameOrGroup, bool use, std::string* before, std::string* why);  // before = "name=1,name=0"
void Shutdown();                    // lpc_game.dll unload: stop the results thread

// ---- one verification: snapshots before/after the original, scratch copies for our version
class Shadow {
public:
    Shadow(Info* info, void* self, const std::vector<void*>& argPtrs);
    void After();                                        // call right after the original returned
    void* ScratchThis() { return m_info->thisSize ? m_scratch[0].data() : m_self; }
    void* ScratchArg(int index, void* live);             // scratch copy for pointer argument `index`
    void Finish(bool retEqual, const char* retDesc);     // compare all regions, record result
    bool Translate(uint32_t scratchValue, uint32_t* live); // scratch-region pointer -> the live one
private:
    struct Region { uint8_t* live; int size; int kind; int which; };  // kind 0 this, 1 arg, 2 inner
    Info* m_info;
    void* m_self;
    std::vector<Region> m_regions;
    std::vector<std::vector<uint8_t>> m_before, m_after, m_scratch;
};

// float / int return comparison
template <typename R> inline bool SameValue(R a, R b, Shadow& sh) {
    if constexpr (std::is_floating_point_v<R>) {
        if (std::isnan(a) && std::isnan(b)) return true;
        return std::fabs(a - b) <= 1e-4f * (std::fabs(a) > 1.f ? std::fabs(a) : 1.f);
    } else if constexpr (std::is_pointer_v<R>) {
        uint32_t live;
        if (sh.Translate((uint32_t)(uintptr_t)b, &live)) return (uint32_t)(uintptr_t)a == live;
        return a == b;
    } else if constexpr (std::is_same_v<R, bool> || sizeof(R) == 1) {
        return (uint8_t)a == (uint8_t)b;
    } else {
        return a == b;
    }
}

template <typename T> inline void* AsPtr(T& v) { return (void*)&v; }

// ---- generic hook for __thiscall functions (hooked as __fastcall with a dummy edx)
template <int Id, typename R, typename... A>
struct ThisCall {
    using Orig = R(__fastcall*)(void*, void*, A...);
    using Impl = R (*)(void*, A...);
    static inline Info* info;
    static inline Impl impl;

    template <size_t... I>
    static R RunScratch(Shadow& sh, std::tuple<A...>& t, std::index_sequence<I...>) {
        return impl(sh.ScratchThis(), Map<I>(sh, std::get<I>(t))...);
    }
    template <size_t I, typename T> static T Map(Shadow& sh, T v) {
        if constexpr (std::is_pointer_v<T>) return (T)sh.ScratchArg((int)I, (void*)v);
        else return v;
    }

    static R __fastcall Hook(void* self, void* edx, A... a) {
        auto orig = (Orig)info->original;
        if (!info->verify) return info->use ? impl(self, a...) : orig(self, edx, a...);
        std::vector<void*> ptrs{((void*)(uintptr_t)PtrBits(a))...};
        Shadow sh(info, self, ptrs);
        std::tuple<A...> t(a...);
        if constexpr (std::is_void_v<R>) {
            orig(self, edx, a...);
            sh.After();
            bool ok = true;
            try { RunScratch(sh, t, std::index_sequence_for<A...>{}); } catch (...) { ok = false; }
            sh.Finish(ok, ok ? "" : "rebuilt function threw");
        } else {
            R r = orig(self, edx, a...);
            sh.After();
            R mine{};
            bool threw = false;
            try { mine = RunScratch(sh, t, std::index_sequence_for<A...>{}); } catch (...) { threw = true; }
            char desc[96] = "";
            bool eq = !threw && SameValue(r, mine, sh);
            if (!eq) _snprintf_s(desc, _TRUNCATE, threw ? "rebuilt function threw" : "return differs: game %g, ours %g",
                                 (double)ToNum(r), (double)ToNum(mine));
            sh.Finish(eq, desc);
            return r;
        }
    }
    template <typename T> static uint32_t PtrBits(T v) {
        if constexpr (std::is_pointer_v<T>) return (uint32_t)(uintptr_t)v;
        else return 0;
    }
    template <typename T> static double ToNum(T v) {
        if constexpr (std::is_pointer_v<T>) return (double)(uintptr_t)v;
        else return (double)v;
    }
};

// ---- generic hook for __cdecl functions (no `this`)
template <int Id, typename R, typename... A>
struct Cdecl {
    using Fn = R(__cdecl*)(A...);
    static inline Info* info;
    static inline Fn impl;
    template <size_t... I>
    static R RunScratch(Shadow& sh, std::tuple<A...>& t, std::index_sequence<I...>) {
        return impl(Map<I>(sh, std::get<I>(t))...);
    }
    template <size_t I, typename T> static T Map(Shadow& sh, T v) {
        if constexpr (std::is_pointer_v<T>) return (T)sh.ScratchArg((int)I, (void*)v);
        else return v;
    }
    static R __cdecl Hook(A... a) {
        auto orig = (Fn)info->original;
        if (!info->verify) return info->use ? impl(a...) : orig(a...);
        std::vector<void*> ptrs{((void*)(uintptr_t)ThisCall<Id, R, A...>::PtrBits(a))...};
        Shadow sh(info, nullptr, ptrs);
        std::tuple<A...> t(a...);
        R r = orig(a...);
        sh.After();
        R mine{};
        bool threw = false;
        try { mine = RunScratch(sh, t, std::index_sequence_for<A...>{}); } catch (...) { threw = true; }
        bool eq = !threw && SameValue(r, mine, sh);
        sh.Finish(eq, eq ? "" : (threw ? "rebuilt function threw" : "return differs"));
        return r;
    }
};

}  // namespace rb

// Registration helpers. Id must be unique per rebuilt function (use the address).
#define REBUILD_THISCALL(addr, name, group, impl_fn, thisSize, args, inner, R, ...)                         \
    static const bool rb_reg_##addr = [] {                                                                   \
        using H = rb::ThisCall<addr, R, ##__VA_ARGS__>;                                                      \
        H::impl = (H::Impl)impl_fn;                                                                          \
        H::info = rb::Register(rb::Info{name, (DWORD)addr, group, thisSize, args, inner, (void*)&H::Hook});  \
        return true;                                                                                         \
    }()
#define REBUILD_CDECL(addr, name, group, impl_fn, args, R, ...)                                              \
    static const bool rb_reg_##addr = [] {                                                                   \
        using H = rb::Cdecl<addr, R, ##__VA_ARGS__>;                                                         \
        H::impl = (H::Fn)impl_fn;                                                                            \
        H::info = rb::Register(rb::Info{name, (DWORD)addr, group, 0, args, {}, (void*)&H::Hook});            \
        return true;                                                                                         \
    }()
