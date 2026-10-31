// Rebuilt uCtrlCamera functions (the gameplay camera). LPC.ini [Rebuild] uCtrlCamera=1 runs these instead of
// the game's; [Rebuild] Verify=1 shadow-checks them against the game's code. Tracker: work\rebuild\tracker.csv.
#include "../rebuild/rebuild.h"
#include "types.h"

using namespace lp2;

namespace {

// 0x008DE350: the model the camera follows, if it is a controllable unit (kind 1 or 2) with a valid type id.
Unit* GetControlledModel(CtrlCamera* self) {
    Unit* m = self->model;
    if (!m || (m->typeId & 0xFF000000u) == 0xFF000000u) return nullptr;
    uint32_t kind = m->flags & 7;
    return (kind == 1 || kind == 2) ? m : nullptr;
}

// 0x008DD100: human unit with sub-type 01 00 0D (category 01).
bool IsHumanSubtype010D(Unit* u) {
    return u->category() == 0x01 && u->code[0] == 0x01 && u->code[1] == 0x00 && u->code[2] == 0x0D;
}

// 0x008DE380: human unit of group 03 with sub-type 3..6 or 0x1E. A __thiscall whose `this` is unused
// (callers pass something in ECX and the function ends in RET 4), so it is registered as a thiscall.
bool IsHumanGroup3Special(void* /*unused*/, Unit* u) {
    if (!u || u->category() != 0x01 || u->code[1] != 0x03) return false;
    uint8_t t = u->code[2];
    return (t > 2 && t < 7) || t == 0x1E;
}

// 0x008DEC90: copy joint record `index` (28 bytes) of the followed model into `out`.
// Only units of category 1..8 have joint records; the table comes from the unit's virtual at vtable+0x110.
bool GetModelJoint(CtrlCamera* self, uint32_t* out, int index) {
    Unit* m = self->model;
    if (!m || (uint8_t)(m->category() - 1) > 7) return false;
    using GetJoints = uint8_t*(__thiscall*)(Unit*);
    uint8_t* joints = ((GetJoints)m->vtable[0x110 / 4])(m);
    if (!joints) return false;
    memcpy(out, joints + index * 0x1C, 0x1C);
    return true;
}

// 0x008DEB50: place the driven camera. If position and target are (almost) on the same vertical line,
// the position is lifted by 1 so the look direction never becomes straight up/down.
void SetCameraLook(CtrlCamera* self, const Vec3* pos, const Vec3* target, const Vec3* up) {
    float z = pos->z;
    float dx = pos->x - target->x, dz = pos->z - target->z;
    if (sqrtf(dz * dz + dx * dx) < kEpsilon) z += 1.0f;
    Camera* cam = self->camera;
    if (!cam) return;
    cam->pos = Vec3{pos->x, pos->y, z, 0.f};
    cam->target = Vec3{target->x, target->y, target->z, 0.f};
    cam->up = Vec3{up->x, up->y, up->z, 0.f};
}

// 0x008DD170: start a ChangePos move from the camera's current position/target to new ones over `time`.
void ChangePosStart(ChangePos* self, const Camera* from, const Vec3* posNew, const Vec3* tgtNew, float time) {
    if (!from) return;
    self->posOld = Vec3{from->pos.x, from->pos.y, from->pos.z, 0.f};
    self->tgtOld = Vec3{from->target.x, from->target.y, from->target.z, 0.f};
    self->posNew = Vec3{posNew->x, posNew->y, posNew->z, 0.f};
    self->tgtNew = Vec3{tgtNew->x, tgtNew->y, tgtNew->z, 0.f};
    self->time = time;
    self->timeMax = time;
}

// 0x008DE0D0: set a blend. `current` is always taken; a new target only restarts an active blend
// (and stops it: `active` is cleared, the caller's update picks it up).
void BlendSet(Blend* self, float target, float current, float duration) {
    self->current = current;
    if (self->active != 0 && target != current) {
        self->target = target;
        self->duration = duration;
        self->active = 0;
    }
}

// ---- batch 2 ----------------------------------------------------------------------------------------

// Globals the camera reads (singletons from work\structure\singletons.csv)
inline uint8_t* GameManager() { return *(uint8_t**)0x018520C0; }   // g_sGameManager
inline uint8_t* Main() { return *(uint8_t**)0x018D08AC; }          // g_sMain (sPlanetMain)
inline float DeltaTime() { return *(float*)(Main() + 0x14810); }   // sMain::mTrueDeltaTime

// Per-player camera parameters: entry 0 is the default. Only under rule 14 in game mode 0 do players 1+
// get their own entry (0xE8 bytes apart; index 2+ uses entry 1).
template <typename T>
T PlayerParam(const uint8_t* self, int8_t player, int offset) {
    uint8_t* gm = GameManager();
    bool perPlayer = gm[0x256] == 0 /*mGameMode*/ && *(int32_t*)(gm + 0x8174) == 14 /*mRuleNo*/ && player >= 1;
    int entry = !perPlayer ? 0 : (player < 2 ? player : 1);
    return *(const T*)(self + entry * 0xE8 + offset);
}
uint16_t CamParam56(uint8_t* self, int8_t p) { return PlayerParam<uint16_t>(self, p, 0x56); }  // 0x008DF040
uint8_t CamParam58(uint8_t* self, int8_t p) { return PlayerParam<uint8_t>(self, p, 0x58); }    // 0x008DF0A0
uint32_t CamParam38(uint8_t* self, int8_t p) { return PlayerParam<uint32_t>(self, p, 0x38); }  // 0x008DF100
uint32_t CamParam40(uint8_t* self, int8_t p) { return PlayerParam<uint32_t>(self, p, 0x40); }  // 0x008DF160
uint32_t CamParam44(uint8_t* self, int8_t p) { return PlayerParam<uint32_t>(self, p, 0x44); }  // 0x008DF1C0

// uCtrlCamera::QuakeControl: 16 Quake slots of 0x70 bytes from +0x20 (Quake: mVec +0x10, mTimer +0x20,
// mTimerMax +0x24, +0x28, mDesScale +0x2C, flag +0x30); mRno at +0x720.
constexpr int kQuakes = 16, kQuakeBase = 0x20, kQuakeSize = 0x70;

// 0x008DD400: is any shake running (any slot with a non-zero timer)?
bool QuakeAnyActive(uint8_t* self) {
    for (int i = 0; i < kQuakes; i++)
        if (*(float*)(self + kQuakeBase + i * kQuakeSize + 0x20) != 0.0f) return true;
    return false;
}

// 0x008DD2E0: clear all shakes (vector = the engine's zero vector at 0x018E08D0, timers 0, scale 1).
void QuakeReset(uint8_t* self) {
    const float* zero = (const float*)0x018E08D0;
    for (int i = 0; i < kQuakes; i++) {
        uint8_t* q = self + kQuakeBase + i * kQuakeSize;
        *(Vec3*)(q + 0x10) = Vec3{zero[0], zero[1], zero[2], 0.f};
        *(float*)(q + 0x20) = 0.f;   // mTimer
        *(float*)(q + 0x24) = 0.f;   // mTimerMax
        *(float*)(q + 0x28) = 0.f;
        *(float*)(q + 0x2C) = 1.0f;  // mDesScale
        q[0x30] = 0;
    }
    *(uint32_t*)(self + 0x720) = 0;  // mRno
}

// 0x008E5DF0: the followed model is a controllable unit with sub-type group 0x20 and a non-zero variant.
bool IsModelGroup20(CtrlCamera* self) {
    Unit* m = GetControlledModel(self);
    return m && m->code[1] == 0x20 && m->code[2] != 0;
}

// 0x008DCF10: MotionCameraControl::mParentMat (+0xB30), copied out.
void GetParentMatrix(uint8_t* self, float* out) { memcpy(out, self + 0xB30, 64); }

// 0x008DEA90: Vital Suit camera timer (uCtrlCamera::mCtrlCamVSTimer, +0x244). Only for a followed VS
// (type category 02): count the timer down; it is cleared unless both VS checks (virtuals at vtable+0x1DC
// and +0x1E0) are false and the timer is still at least 1. Returns whether the camera follows a VS.
bool VsCameraTimer(CtrlCamera* self) {
    Unit* m = GetControlledModel(self);
    if (!m || m->category() != 0x02) return false;
    float& timer = *(float*)((uint8_t*)self + 0x244);
    if (timer > 0.f) {
        timer -= DeltaTime();
        if (timer < 0.f) timer = 0.f;
    }
    using Check = bool(__thiscall*)(Unit*);
    bool a = ((Check)m->vtable[0x1DC / 4])(m);
    if (!a) {
        bool b = ((Check)m->vtable[0x1E0 / 4])(m);
        if (!b && timer >= 1.0f) return true;
    }
    timer = 0.f;
    return true;
}

}  // namespace

// ---- registrations: address, name, LPC.ini group, impl, bytes of *this, pointer args, pointers in *this, signature
REBUILD_THISCALL(0x008DE350, "uCtrlCamera::GetControlledModel", "uCtrlCamera", GetControlledModel, 0x204, {}, {}, void*);
REBUILD_THISCALL(0x008DD100, "Unit::IsHumanSubtype010D", "uCtrlCamera", IsHumanSubtype010D, 0x20, {}, {}, bool);
REBUILD_THISCALL(0x008DE380, "Unit::IsHumanGroup3Special", "uCtrlCamera", IsHumanGroup3Special, 0, {}, {}, bool, void*);
REBUILD_THISCALL(0x008DEC90, "uCtrlCamera::GetModelJoint", "uCtrlCamera", GetModelJoint, 0x204, (std::vector<rb::PtrArg>{{0, 0x1C}}), {},
                 bool, uint32_t*, int);
REBUILD_THISCALL(0x008DEB50, "uCtrlCamera::SetCameraLook", "uCtrlCamera", SetCameraLook, 0x54, {}, (std::vector<rb::Inner>{{0x50, 0x70}}),
                 void, const void*, const void*, const void*);
REBUILD_THISCALL(0x008DD170, "uCtrlCamera::ChangePos::Start", "uCtrlCamera", ChangePosStart, 0x58, {}, {},
                 void, const void*, const void*, const void*, float);
REBUILD_THISCALL(0x008DE0D0, "uCtrlCamera::Blend::Set", "uCtrlCamera", BlendSet, 0x14, {}, {}, void, float, float, float);
// batch 2
REBUILD_THISCALL(0x008DF040, "uCtrlCamera::Param::Get56", "uCtrlCamera", CamParam56, 0x140, {}, {}, uint16_t, int8_t);
REBUILD_THISCALL(0x008DF0A0, "uCtrlCamera::Param::Get58", "uCtrlCamera", CamParam58, 0x144, {}, {}, uint8_t, int8_t);
REBUILD_THISCALL(0x008DF100, "uCtrlCamera::Param::Get38", "uCtrlCamera", CamParam38, 0x124, {}, {}, uint32_t, int8_t);
REBUILD_THISCALL(0x008DF160, "uCtrlCamera::Param::Get40", "uCtrlCamera", CamParam40, 0x12C, {}, {}, uint32_t, int8_t);
REBUILD_THISCALL(0x008DF1C0, "uCtrlCamera::Param::Get44", "uCtrlCamera", CamParam44, 0x130, {}, {}, uint32_t, int8_t);
REBUILD_THISCALL(0x008DD400, "uCtrlCamera::QuakeControl::AnyActive", "uCtrlCamera", QuakeAnyActive, 0x724, {}, {}, bool);
REBUILD_THISCALL(0x008DD2E0, "uCtrlCamera::QuakeControl::Reset", "uCtrlCamera", QuakeReset, 0x724, {}, {}, void);
REBUILD_THISCALL(0x008E5DF0, "uCtrlCamera::IsModelGroup20", "uCtrlCamera", IsModelGroup20, 0x204, {}, {}, bool);
REBUILD_THISCALL(0x008DCF10, "uCtrlCamera::MotionCameraControl::GetParentMatrix", "uCtrlCamera", GetParentMatrix, 0xB70,
                 (std::vector<rb::PtrArg>{{0, 64}}), {}, void, float*);
REBUILD_THISCALL(0x008DEA90, "uCtrlCamera::VsCameraTimer", "uCtrlCamera", VsCameraTimer, 0x248, {}, {}, bool);
