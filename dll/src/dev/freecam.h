// Free camera (Lens, 2026-11-02; dev\freecam.cpp). The base for V1's photo mode: while on, the gameplay camera shows
// a pose we set instead of the game's own. No input here: keyboard / mouse flight and a toggle key go on top
// (the lead), the dev door drives it with `freecam ...` (notes\door.md).
#pragma once

struct FreeCamPose {
    float pos[3];     // eye, centimetres, y up
    float target[3];  // look-at point
    float fov;        // vertical degrees (uCamera::mFov); <= 0 = keep the game's
};

void FreeCamSet(bool on);                    // any thread; takes effect at the next camera update
bool FreeCamOn();
void FreeCamSetPose(const float pos[3], const float target[3], float fov);
FreeCamPose FreeCamGetPose();                // the pose we apply (when off: the last one set, or the game's
                                             // camera as captured by FreeCamSeedFromGame)
// Blizzard 2026-11-24: the game's own camera of this frame (captured right after the game's update, before the free
// camera overwrites it); false when there is none yet. LP1 effects keep following it while the free camera is on.
bool FreeCamGamePose(FreeCamPose* out);
bool FreeCamSeedFromGame();                  // copy the game's current camera into the pose (call before
                                             // FreeCamSet(true) so the view doesn't jump); false outside gameplay
void FreeCamSetFar(float farPlane);          // > 0: far plane while on (restored when off); 0 = the game's
// camera update hook (rebuild.cpp hkUpdate): Before runs before the game's code, After right after it
void FreeCamBefore(void* ctrlCamera);
void FreeCamAfter(void* ctrlCamera);
// Crumble6 2026-11-29: the camera shake (uCtrlCamera::vfunc_06 -> 0x008F3BD0) runs after the update and scales the
// quake by |camera - pivot| / PosDist: a free camera 160 m from your character shook +-4 m and went under the floor
// (s111 "black slab", parity s111-VI21). The hook (rebuild.cpp) calls this after the shake: the pose again while on.
void FreeCamQuakeAfter(void* ctrlCamera);
unsigned FreeCamQuakesHeld();                // frames the free camera undid a shake (door `freecam read` quakeHeld)
