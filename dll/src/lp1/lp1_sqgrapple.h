#pragma once
// Board 2026-11-25: the squad's grapple as LP1 plays it (aim -> fire + pull -> hang -> climb over the rim), instead of a
// bare reel and a placement on the ledge. Used by lp1_squad.cpp's StartAnchor / AnchorStep. [LP1Test] SquadGrappleAnim.
#include <windows.h>

typedef unsigned char u8;

int Lp1SqGrapAnim();                                  // [LP1Test] SquadGrappleAnim (0 = old: reel + placement)
void Lp1SqGrapLoad(const wchar_t* ini);
// LP1's aim before the shot (0x1100, 0.4 s): stop and face `aim`; Lp1SqGrapPreStep fires then
void Lp1SqGrapAim(u8* unit, int recordId, const float aim[3], double now);
// every frame of the grapple: 1 = still aiming, 2 = fired just now (count the shot from here), 3 = the shot faulted,
// 4 = pulled up to the wire's hit (the body is held there: hang + climb next), 0 = nothing to do
int Lp1SqGrapPreStep(u8* unit, double now);
// after LP2's anchor shot (uHuman::vfunc_502): LP2's own fire + pull act (0, 0x25) on the body
void Lp1SqGrapFired(u8* unit, int recordId);
// every frame while anchoring / finishing: logs each act change of the body (mActNo) with its position
void Lp1SqGrapTrace(u8* unit, int recordId, double now);
// the reel stopped at the rim: hang (0, 0x26), then climb over (0, 0x28) onto `land` (LP1's acts 0x2600 / 0x2800)
void Lp1SqGrapFinishBegin(u8* unit, int recordId, const float land[3], double now);
// 0 = still climbing, 1 = stands on the ledge (the caller gives the brain back)
int Lp1SqGrapFinishStep(u8* unit, double now);
bool Lp1SqGrapFinishing(u8* unit);
void Lp1SqGrapForget(u8* unit);
