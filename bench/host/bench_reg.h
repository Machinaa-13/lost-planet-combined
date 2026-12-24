// Force-included (/FI) in front of dll\src\game\*.cpp when bench builds them on their own (bench\build.py): the same
// REBUILD_* lines that register a function with the DLL register it with bench instead, with its signature.
// The game sources themselves are not changed.
#pragma once
#include "../../dll/src/rebuild/rebuild.h"
#undef REBUILD_THISCALL
#undef REBUILD_CDECL

namespace bench {
struct Entry {
    unsigned address;
    const char* name;
    void* entry;        // callable with the game's own calling convention
    char ret;           // v void, b 1 byte, w 2 bytes, d 4 bytes, q 8 bytes, f float, D double (both in st(0))
    char args[16];      // one letter per stack argument: c/C signed/unsigned byte, s/S word, d dword, f float, p pointer, B bool, 2 = 8 bytes
    int thisCall;
    void* impl;         // the function behind it
};
int Add(const Entry& e);

template <typename T> constexpr char Kind() {
    if constexpr (std::is_void_v<T>) return 'v';
    else if constexpr (std::is_same_v<T, bool>) return 'B';
    else if constexpr (std::is_floating_point_v<T>) return sizeof(T) == 4 ? 'f' : '2';
    else if constexpr (std::is_pointer_v<T>) return 'p';
    else if constexpr (sizeof(T) == 1) return std::is_signed_v<T> ? 'c' : 'C';
    else if constexpr (sizeof(T) == 2) return std::is_signed_v<T> ? 's' : 'S';
    else if constexpr (sizeof(T) == 8) return '2';
    else return 'd';
}
template <typename T> constexpr char Ret() {
    if constexpr (std::is_void_v<T>) return 'v';
    else if constexpr (std::is_floating_point_v<T>) return sizeof(T) == 4 ? 'f' : 'D';
    else return sizeof(T) == 1 ? 'b' : sizeof(T) == 2 ? 'w' : sizeof(T) == 8 ? 'q' : 'd';
}
template <typename R, typename... A> int AddT(unsigned a, const char* n, void* e, int t, void* impl) {
    Entry x{a, n, e, Ret<R>(), {Kind<A>()..., 0}, t, impl};
    return Add(x);
}
template <int Id, typename R, typename... A> struct This {
    using Impl = R (*)(void*, A...);
    static inline Impl impl;
    static R __fastcall Entry_(void* self, void*, A... a) { return impl(self, a...); }
};
template <int Id, typename R, typename... A> struct Cdecl {
    using Fn = R(__cdecl*)(A...);
    static inline Fn impl;
    static R __cdecl Entry_(A... a) { return impl(a...); }
};
}  // namespace bench

#define REBUILD_THISCALL(addr, name, group, impl_fn, thisSize, args, inner, R, ...)                        \
    static const int bench_reg_##addr = [] {                                                                \
        using H = bench::This<addr, R, ##__VA_ARGS__>;                                                      \
        H::impl = (H::Impl)impl_fn;                                                                         \
        return bench::AddT<R, ##__VA_ARGS__>(addr, name, (void*)&H::Entry_, 1, (void*)H::impl);                           \
    }()
#define REBUILD_CDECL(addr, name, group, impl_fn, args, R, ...)                                             \
    static const int bench_reg_##addr = [] {                                                                \
        using H = bench::Cdecl<addr, R, ##__VA_ARGS__>;                                                     \
        H::impl = (H::Fn)impl_fn;                                                                           \
        return bench::AddT<R, ##__VA_ARGS__>(addr, name, (void*)&H::Entry_, 0, (void*)H::impl);                           \
    }()
