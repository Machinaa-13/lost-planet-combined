// Construct rotation (Forge5, 2026-12-09): yaw / pitch / roll in degrees -> a 3x3 matrix and a quaternion. One
// convention everywhere (DLL kit + cursor + UI, and work\lp1-port\construct_bake.py rot()): R = Ry(yaw) * Rx(pitch) *
// Rz(roll), applied to model-space points (origin = the piece's bottom centre). Yaw 0 faces +z (LP2: facing (sin, 0,
// cos)); pitch > 0 lifts the front (+z) edge; roll > 0 lifts the +x side (your left when you face the piece's front).
#pragma once
#include <cmath>

struct ConRot {
    float m[3][3];   // m[row][col]; world = m * local
    ConRot(float yawDeg = 0.f, float pitchDeg = 0.f, float rollDeg = 0.f) {
        const float d = 3.14159265f / 180.f;
        float cy = cosf(yawDeg * d), sy = sinf(yawDeg * d), cp = cosf(pitchDeg * d), sp = sinf(pitchDeg * d);
        float cr = cosf(rollDeg * d), sr = sinf(rollDeg * d);
        // Ry = [cy 0 sy; 0 1 0; -sy 0 cy], Rx = [1 0 0; 0 cp sp; 0 -sp cp], Rz = [cr -sr 0; sr cr 0; 0 0 1]
        float a[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
        float b[3][3] = {{1, 0, 0}, {0, cp, sp}, {0, -sp, cp}};   // +pitch: +z goes up
        float c[3][3] = {{cr, -sr, 0}, {sr, cr, 0}, {0, 0, 1}};
        float ab[3][3];
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { ab[i][j] = 0; for (int k = 0; k < 3; k++) ab[i][j] += a[i][k] * b[k][j]; }
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { m[i][j] = 0; for (int k = 0; k < 3; k++) m[i][j] += ab[i][k] * c[k][j]; }
    }
    void apply(const float in[3], float out[3]) const {       // local -> world (no translation)
        float o[3];
        for (int i = 0; i < 3; i++) o[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2];
        out[0] = o[0]; out[1] = o[1]; out[2] = o[2];
    }
    void inverse(const float in[3], float out[3]) const {     // world -> local (transpose)
        float o[3];
        for (int i = 0; i < 3; i++) o[i] = m[0][i] * in[0] + m[1][i] * in[1] + m[2][i] * in[2];
        out[0] = o[0]; out[1] = o[1]; out[2] = o[2];
    }
    bool level() const { return fabsf(m[1][1] - 1.f) < 1e-5f; }
    // Forge6: groups and magnets
    ConRot operator*(const ConRot& o) const {   // this then o's frame: (A * B) x = A (B x)
        ConRot r;
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { r.m[i][j] = 0; for (int k = 0; k < 3; k++) r.m[i][j] += m[i][k] * o.m[k][j]; }
        return r;
    }
    ConRot transposed() const { ConRot r; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[i][j] = m[j][i]; return r; }
    // back to yaw / pitch / roll (degrees) for R = Ry(yaw) Rx(pitch) Rz(roll): row 1 = (cp sr, cp cr, sp), column 2 =
    // (cp sy, sp, cp cy); straight up / down (cp ~ 0): roll 0, yaw from column 0
    void euler(float* yaw, float* pitch, float* roll) const {
        const float r2d = 180.f / 3.14159265f;
        float sp = m[1][2] < -1.f ? -1.f : m[1][2] > 1.f ? 1.f : m[1][2];
        *pitch = asinf(sp) * r2d;
        if (fabsf(sp) > 0.9999f) { *roll = 0.f; *yaw = atan2f(-m[2][0], m[0][0]) * r2d; }
        else { *roll = atan2f(m[1][0], m[1][1]) * r2d; *yaw = atan2f(m[0][2], m[2][2]) * r2d; }
        if (*yaw < 0.f) *yaw += 360.f;
        if (fabsf(*pitch) < 1e-3f) *pitch = 0.f;
        if (fabsf(*roll) < 1e-3f) *roll = 0.f;
    }
    void quat(float q[4]) const {   // (x, y, z, w); yaw only gives (0, sin(yaw/2), 0, cos(yaw/2)) as before
        float t = m[0][0] + m[1][1] + m[2][2];
        if (t > 0) {
            float s = sqrtf(t + 1.f) * 2.f;
            q[3] = 0.25f * s; q[0] = (m[2][1] - m[1][2]) / s; q[1] = (m[0][2] - m[2][0]) / s; q[2] = (m[1][0] - m[0][1]) / s;
        } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
            float s = sqrtf(1.f + m[0][0] - m[1][1] - m[2][2]) * 2.f;
            q[3] = (m[2][1] - m[1][2]) / s; q[0] = 0.25f * s; q[1] = (m[0][1] + m[1][0]) / s; q[2] = (m[0][2] + m[2][0]) / s;
        } else if (m[1][1] > m[2][2]) {
            float s = sqrtf(1.f + m[1][1] - m[0][0] - m[2][2]) * 2.f;
            q[3] = (m[0][2] - m[2][0]) / s; q[0] = (m[0][1] + m[1][0]) / s; q[1] = 0.25f * s; q[2] = (m[1][2] + m[2][1]) / s;
        } else {
            float s = sqrtf(1.f + m[2][2] - m[0][0] - m[1][1]) * 2.f;
            q[3] = (m[1][0] - m[0][1]) / s; q[0] = (m[0][2] + m[2][0]) / s; q[1] = (m[1][2] + m[2][1]) / s; q[2] = 0.25f * s;
        }
    }
};
