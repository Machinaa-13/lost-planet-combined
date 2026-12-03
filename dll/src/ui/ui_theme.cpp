// Menu themes (MenuTheme2 2026-12-03; design notes\menu-theme-lp.md).
#include "ui_internal.h"

namespace ui {

extern unsigned g_drawHash;  // ui_main.cpp
extern int g_drawVerts;

bool ThemeDoorGet(const char* w, double* v) {
    if (!strcmp(w, "drawHash")) { *v = (double)g_drawHash; return true; }
    if (!strcmp(w, "drawVerts")) { *v = g_drawVerts; return true; }
    if (!strcmp(w, "theme")) { *v = 0; return true; }
    if (!strcmp(w, "themeReload")) { *v = 0; return true; }
    if (!strcmp(w, "themeGame")) { *v = 2; return true; }
    return false;
}
bool ThemeDoorSet(const char* w, double v) { (void)w; (void)v; return false; }

}  // namespace ui
