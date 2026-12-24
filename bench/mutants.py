"""Deliberate small mistakes in the rebuilt functions. CHECK has to find every one of them (test_bench.py).
Each: (kind, function address, text in dll\\src\\game\\ctrl_camera.cpp that occurs once, what it becomes).
REQUIRED are the five kinds the lead asked for; MORE are there to look for blind spots.
SAME are changes that look like mistakes but cannot make a difference: CHECK must NOT complain about them."""
REQUIRED = [
    ("sign", 0x008DEB50, "< kEpsilon) z += 1.0f;", "< kEpsilon) z -= 1.0f;"),
    ("off by one", 0x008DD400, "    for (int i = 0; i < kQuakes; i++)\n        if (*(float*)", "    for (int i = 0; i < kQuakes - 1; i++)\n        if (*(float*)"),
    ("wrong field", 0x008DD170, "self->tgtOld = Vec3{from->target.x, from->target.y,", "self->tgtOld = Vec3{from->target.x, from->pos.y,"),
    ("missing clamp", 0x008DF040, "(player < 2 ? player : 1)", "(player < 2 || offset == 0x56 ? player : 1)"),
    ("float against double", 0x008DEB50, "if (sqrtf(dz * dz + dx * dx) < kEpsilon)", "if (sqrt((double)dz * dz + (double)dx * dx) < kEpsilon)"),
]
MORE = [
    ("< against <=", 0x008DEB50, "dx * dx) < kEpsilon)", "dx * dx) <= kEpsilon)"),
    ("limit a little off", 0x008DEB50, "dx * dx) < kEpsilon)", "dx * dx) < 1.2e-7f)"),
    ("wrong component", 0x008DEB50, "cam->up = Vec3{up->x, up->y,", "cam->up = Vec3{up->x, up->x,"),
    ("null check gone", 0x008DEB50, "    if (!cam) return;\n", ""),
    ("one constant", 0x008DE380, "t == 0x1E;", "t == 0x1F;"),
    ("range end", 0x008DE380, "t < 7)", "t < 6)"),
    ("signed against unsigned", 0x008DEC90, "(uint8_t)(m->category() - 1) > 7", "(int)(m->category() - 1) > 7"),
    ("record size", 0x008DEC90, "index * 0x1C, 0x1C)", "index * 0x1C, 0x18)"),
    ("wrong virtual function", 0x008DEC90, "vtable[0x110 / 4]", "vtable[0x114 / 4]"),
    ("forgotten write", 0x008DD170, "    self->timeMax = time;\n", ""),
    ("condition half", 0x008DE0D0, "self->active != 0 && target != current", "self->active != 0"),
    ("order of writes", 0x008DE0D0, "        self->active = 0;", "        self->active = 1;"),
    ("wrong bit", 0x008DE350, "(kind == 1 || kind == 2)", "(kind == 1 || kind == 3)"),
    ("mask", 0x008DE350, "(m->typeId & 0xFF000000u) == 0xFF000000u", "(m->typeId & 0xFE000000u) == 0xFE000000u"),
    ("rule number", 0x008DF1C0, "== 14 /*mRuleNo*/", "== 15 /*mRuleNo*/"),
    (">= against >", 0x008DEA90, "timer >= 1.0f", "timer > 1.0f"),
    ("calls swapped", 0x008DEA90, "vtable[0x1DC / 4]", "vtable[0x1E0 / 4]"),
    ("start value", 0x008DD2E0, "= 1.0f;  // mDesScale", "= 0.0f;  // mDesScale"),
    ("one byte too many", 0x008DD2E0, "        q[0x30] = 0;", "        *(uint16_t*)(q + 0x30) = 0;"),
    ("stride", 0x008DD400, "self + kQuakeBase + i * kQuakeSize + 0x20)", "self + kQuakeBase + i * kQuakeSize + 0x24)"),
    ("and against or", 0x008E5DF0, "m->code[1] == 0x20 && m->code[2] != 0", "(m->code[1] == 0x20 || m->code[2] != 0)"),
    ("size of a copy", 0x008DCF10, "0xB30, 64)", "0xB30, 60)"),
    ("comparison turned", 0x008DD100, "u->code[1] == 0x00", "u->code[1] >= 0x00"),
]
SAME = [
    ("clamp that is redundant", 0x008DEA90, "        if (timer < 0.f) timer = 0.f;\n", ""),
    ("one subtraction in double", 0x008DEA90, "timer -= DeltaTime();", "timer = (float)((double)timer - (double)DeltaTime());"),
    ("order of a sum", 0x008DEB50, "dz * dz + dx * dx", "dx * dx + dz * dz"),
]
