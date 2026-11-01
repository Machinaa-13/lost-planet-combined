// LPC.ini access for the UI. The settings screen itself is in ui_menu.cpp; values are written back as soon as
// they change, and applied live where the module that owns them reads them every frame.
#include "ui_internal.h"

namespace ui {

std::wstring Ini() { return g_gameDir + L"\\LPC.ini"; }

int IniInt(const wchar_t* sec, const wchar_t* key, int def) { return (int)GetPrivateProfileIntW(sec, key, def, Ini().c_str()); }

std::string IniStr(const wchar_t* sec, const wchar_t* key, const char* def) {
    wchar_t wdef[256], w[512];
    MultiByteToWideChar(CP_UTF8, 0, def, -1, wdef, 256);
    GetPrivateProfileStringW(sec, key, wdef, w, 512, Ini().c_str());
    char a[1024];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, a, sizeof(a), nullptr, nullptr);
    std::string s(a);
    size_t c = s.find(';');  // trailing comments
    if (c != std::string::npos) s.resize(c);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

void IniWrite(const wchar_t* sec, const wchar_t* key, const char* value) {
    wchar_t w[512];
    MultiByteToWideChar(CP_UTF8, 0, value, -1, w, 512);
    WritePrivateProfileStringW(sec, key, w, Ini().c_str());
}

}  // namespace ui
