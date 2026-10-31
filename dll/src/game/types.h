// Game types used by rebuilt code. Offsets come from the game's own property registration
// (work\structure\class_fields.csv) and from the code that uses them; only fields we touch are named.
#pragma once
#include <cstdint>

namespace lp2 {

constexpr float kEpsilon = 1.1920929e-07f;  // the game's FLT_EPSILON constant (0x016F7D78)

struct Vec3 { float x, y, z, w; };          // MtVector3: 16 bytes, w unused (written as 0)

// Fields shared by every unit (cUnit / uCoord / uModel...) that the camera reads.
// The 4 bytes at +0x18..+0x1B and the type id at +0x1C..+0x1F identify the unit: +0x1F is the
// category byte of the explicit type id (01 human, 02 Vital Suit, 03 Akrid, ...).
struct Unit {
    void** vtable;
    uint32_t flags;          // +0x04: low 3 bits = unit kind (1, 2 = controllable model)
    uint8_t pad08[0x10];
    uint8_t code[4];         // +0x18: sub-type bytes
    uint32_t typeId;         // +0x1C: explicit type id (category in the top byte)

    uint8_t category() const { return (uint8_t)(typeId >> 24); }
};

// uCamera (mFarPlane 0x24, mNearPlane 0x28, mAspect 0x2C, mFov 0x30, mCameraPos 0x40, mCameraUp 0x50, mTargetPos 0x60)
struct Camera {
    uint8_t pad00[0x24];
    float farPlane, nearPlane, aspect, fov;
    uint8_t pad34[0x0C];
    Vec3 pos;      // +0x40
    Vec3 up;       // +0x50
    Vec3 target;   // +0x60
};

// uCtrlCamera::ChangePos: smooth move of camera position/target over time
struct ChangePos {
    uint8_t pad00[0x10];
    Vec3 posOld;   // +0x10 mPosOld
    Vec3 posNew;   // +0x20 mPosNew
    Vec3 tgtOld;   // +0x30 mTgtOld
    Vec3 tgtNew;   // +0x40 mTgtNew
    float time;    // +0x50 mTime
    float timeMax; // +0x54 mTimeMax
};

// uCtrlCamera: only the fields used so far
struct CtrlCamera {
    uint8_t pad000[0x50];
    Camera* camera;          // +0x50 the uPlanetCamera this controller drives
    uint8_t pad054[0x200 - 0x54];
    Unit* model;             // +0x200 mpModel: the unit the camera follows
};

// A short value blend used by the camera (e.g. the zoom/FOV target): set target / start / duration
struct Blend {
    uint32_t pad0;
    uint32_t active;   // +0x04
    float duration;    // +0x08
    float target;      // +0x0C
    float current;     // +0x10
};

}  // namespace lp2
