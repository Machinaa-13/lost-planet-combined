// unitclass.h (Cine9 2026-12-22, m01-CS18): how big is this LP2 unit's class? sPlanetUnit's move lines mix classes: the
// Akrid / character line 23 starts with the stage's uPlanetCamera (0xF0 bytes). Code that walks a line and reads or
// writes character fields (+0xB20, +0xD0C, +0x1D88 ...) without asking for the class first works in the memory of
// whatever was allocated after the camera. Check UnitHas(u, end of the last field) (or a type id / vtable) before that.
#pragma once
#include <windows.h>
// sizeof the unit's class from its MtDTI (vtable slot 4 getDTI = `mov eax, dti; ret`, size = DTI +0x18, low 24 bits:
// notes\mt-dti.md); 0 = not readable / not an MT object. Reads only, never calls into the object.
inline DWORD UnitClassSize(const void* u) {
    __try {
        const DWORD vt = *(const DWORD*)u;
        if (vt < 0x00401000 || vt >= 0x02000000) return 0;
        const BYTE* f = *(const BYTE* const*)(vt + 4 * 4);
        if ((DWORD)f < 0x00401000 || (DWORD)f >= 0x02000000 || f[0] != 0xB8 || f[5] != 0xC3) return 0;
        return *(const DWORD*)(*(const DWORD*)(f + 1) + 0x18) & 0xFFFFFF;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
inline bool UnitHas(const void* u, DWORD end) { return u && UnitClassSize(u) >= end; }
