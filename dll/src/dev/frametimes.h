// Frame-time recorder (Smooth 2026-11-06): ms from Present to Present, histogram, spike list (> 2x the running
// median), a one-line LPC.log summary every 10 s, and the door's `read frametimes` / `frametimes reset`.
// LPC.ini [Dev] FrameTimes=1 (default 1; 0 = off: one compare per Present). Works with the door off (log line only).
// Notes: notes\engine\performance.md.
#pragma once
#include "door/json.h"

void FrameTimesInstall();                  // main.cpp
void FrameTimesPresentBegin();             // overlay.cpp hkPresent, first thing (the frame boundary)
void FrameTimesPresentEnd(double ms);      // overlay.cpp hkPresent, time inside the real Present
// time spent in one of our parts during the current frame (any thread), for the spike list
enum FtCat { FT_LOG = 0, FT_SAFE, FT_OVERLAY, FT_LIMITER, FT_COUNT };
void FrameTimesAdd(int cat, double ms);
double FtNowMs();                          // QPC in ms

door::Json FrameTimesRead();               // door: read frametimes
door::Json FrameTimesCommand(const std::string& sub);  // door: frametimes reset|read
