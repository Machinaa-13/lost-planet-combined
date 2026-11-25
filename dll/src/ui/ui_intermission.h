// LP1's InterMission screen between missions, in our style (Flow, 2026-11-24). Code: ui_intermission.cpp; the flow
// that opens it: lp1\lp1_flow.cpp. Notes: notes\new-ui.md "InterMission screen (Flow, 2026-11-24)".
#pragma once
#include "ui_internal.h"

namespace ui {
bool IntermissionVisible();   // the screen is up (it takes input and hides LP2's Flash)
void IntermissionFrame(ImDrawList* dl, float W, float H, float dt, const InputFrame& in);
bool IntermissionDoorGet(const char* what, double* v);   // door ui.intermission*
bool IntermissionDoorSet(const char* what, double v);
}  // namespace ui
