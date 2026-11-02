// Game types used by rebuilt code. Offsets come from the game's own property registration
// (work\structure\class_fields.csv) and from the code that uses them; only fields we touch are named.
#pragma once
#include <cstddef>
#include <cstdint>

namespace lp2 {

constexpr float kEpsilon = 1.1920929e-07f;  // the game's FLT_EPSILON constant (0x016F7D78)

struct Vec3 { float x, y, z, w; };          // MtVector3: 16 bytes, w unused (written as 0)

// Fields shared by every unit (cUnit / uCoord / uModel...) that the camera reads.
// The 4 bytes at +0x18..+0x1B and the type id at +0x1C..+0x1F identify the unit: +0x1F is the
// category byte of the explicit type id (01 human, 02 Vital Suit, 03 Akrid, ...).
struct Unit {
    void** vtable;
    uint32_t flags;          // +0x04: low 3 bits = unit kind (1, 2 = controllable model); bits 3..8 = move line
    uint8_t pad08[0x04];
    Unit* next;              // +0x0C: next unit on the move line (party.cpp)
    Unit* prev;              // +0x10: previous unit on the move line
    float deltaTime;         // +0x14: cUnit::mDeltaTime (reflected): sMain dt x move-line speed
    uint8_t code[4];         // +0x18: cUnit::mRno (reflected u32): active, mode, step, phase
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

// Reflected fields (work\structure\class_fields.csv) of singletons our code reads by raw offset today.
// Only certain offsets/types; the rest is padding. Manual: notes\engine\game-state.md.

// sMain / sPlanetMain (g_sMain 0x018D08AC)
struct Main {
    uint8_t pad00[0x38];
    float fps;               // +0x38 mFps (29.97 after sPlanetMain reset); dt 1.0 = one frame at mFps
    float maxFps;            // +0x3C mMaxFps
    uint8_t pad40[0x04];
    float actualFps;         // +0x44 mActualFps
    uint8_t pad48[0x20];
    float deltaTime;         // +0x68 mDeltaTime
    uint8_t pad6C[0x04];
    float deltaTimeLimite;   // +0x70 mDeltaTimeLimite
    float globalSpeed;       // +0x74 mGlobalSpeed
    uint8_t pad78[0x14810 - 0x78];
    float trueDeltaTime;     // +0x14810 sPlanetMain::mTrueDeltaTime
    int32_t userLanguage;    // +0x14814 sPlanetMain::mUserLanguage (LCID table index)
};

// sGameManager (g_sGameManager 0x018520C0)
struct GameManager {
    uint8_t pad00[0x28];
    void* player[16];        // +0x28 mpPlayer[16] (per-player records, not characters)
    uint8_t pad68[0xF4 - 0x68];
    uint32_t campaignProgressNo;  // +0xF4 mCampaignProgressNo (furthest area table index; setter 0x007DDEB0)
    uint8_t padF8[0x254 - 0xF8];
    uint8_t playerNum;       // +0x254 mPlayerNum
    uint8_t pad255[2];
    uint8_t episodeNo;       // +0x257 mEpisodeNo
    uint8_t pad258[2];
    uint8_t areaNo;          // +0x25A mAreaNo
};

// sNetRuleMediator (g 0x01852850): host rules
struct NetRuleMediator {
    uint8_t pad00[0x70];
    uint8_t openSlot;        // +0x70 session size at host start
    uint8_t privateSlot;     // +0x71
    uint8_t pad72[4];
    uint8_t difficulty;      // +0x76
};

static_assert(offsetof(Unit, deltaTime) == 0x14 && offsetof(Unit, typeId) == 0x1C, "Unit layout");
static_assert(offsetof(Main, deltaTime) == 0x68 && offsetof(Main, trueDeltaTime) == 0x14810, "Main layout");
static_assert(offsetof(GameManager, campaignProgressNo) == 0xF4 && offsetof(GameManager, areaNo) == 0x25A, "GameManager layout");
static_assert(offsetof(NetRuleMediator, difficulty) == 0x76, "NetRuleMediator layout");

}  // namespace lp2
