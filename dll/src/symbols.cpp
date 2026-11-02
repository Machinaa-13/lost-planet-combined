// Function names for crash reports: LPC.sym (generated from work\function-map by tools\gen_symbols.py),
// one "address<TAB>name" line per function, sorted by address.
#include "lpc.h"
#include <vector>
#include <algorithm>

struct Sym { DWORD addr; std::string name; };
static std::vector<Sym> g_syms;

void SymbolsLoad(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { Log("LPC.sym not found: crash reports will have no function names"); return; }
    DWORD size = GetFileSize(h, nullptr), got = 0;
    std::string data(size, '\0');
    ReadFile(h, data.data(), size, &got, nullptr);
    CloseHandle(h);
    size_t p = 0;
    while (p < data.size()) {
        size_t e = data.find('\n', p);
        if (e == std::string::npos) e = data.size();
        size_t t = data.find('\t', p);
        if (t != std::string::npos && t < e) {
            Sym s;
            s.addr = strtoul(data.c_str() + p, nullptr, 16);
            s.name = data.substr(t + 1, e - t - 1);
            if (!s.name.empty() && s.name.back() == '\r') s.name.pop_back();
            g_syms.push_back(std::move(s));
        }
        p = e + 1;
    }
    std::sort(g_syms.begin(), g_syms.end(), [](const Sym& a, const Sym& b) { return a.addr < b.addr; });
    Log("loaded %u symbols", (unsigned)g_syms.size());
}

DWORD SymbolFind(const char* name) {
    for (auto& s : g_syms) if (!_stricmp(s.name.c_str(), name)) return s.addr;
    return 0;
}

const char* SymbolNear(DWORD addr, DWORD* offset) {
    if (g_syms.empty()) return nullptr;
    auto it = std::upper_bound(g_syms.begin(), g_syms.end(), addr, [](DWORD a, const Sym& s) { return a < s.addr; });
    if (it == g_syms.begin()) return nullptr;
    --it;
    *offset = addr - it->addr;
    return it->name.c_str();
}
