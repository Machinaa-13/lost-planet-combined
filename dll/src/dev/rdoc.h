// RenderDoc in a test copy (Rig, 2026-11-24): [Dev] RenderDoc=1 loads RenderDoc's renderdoc.dll before LP2 creates
// its device, through RenderDoc's in-app API, with capture keys, focus keys and overlay all off. Captures are taken only
// through the door (`rdoc capture [name]`). Never in game\LP2 (Chris's copy); compiled out with /DLPC_NO_DOOR.
// notes\tool-scout.md "Installed tools", notes\door.md "RenderDoc captures (Rig, 2026-11-24)".
#pragma once
#include "../door/json.h"
#include <string>
#include <vector>

void RdocInstall();   // main.cpp: after MinHook init (CrashInstall), before WindowInstall
bool RdocLoaded();
// window.cpp: when RenderDoc patched the exe's import of D3D11CreateDeviceAndSwapChain, our hook goes onto RenderDoc's
// hook function (inline) instead of the import slot, which RenderDoc re-patches on every LoadLibrary. False = not
// loaded (use the import hook as before).
bool RdocHookCreateDevice(void* detour, void** original);

door::Json RdocCommand(const std::vector<std::string>& args);  // door: rdoc status | capture [name] [frames]
