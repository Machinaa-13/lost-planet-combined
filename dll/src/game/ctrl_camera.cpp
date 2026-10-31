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
