// gloveflight_logic.h - the flight blend of upstream 1.2.5's gravity-glove take (lidhand.cpp: an item taken from afar eases from where it
// lay to the hand). Copied from upstream's gravglove_logic.h (lines 296-359) at the 1.2.6 blend: OUR gravity gloves (gravglove.*) replace
// upstream's, but lidhand keeps upstream's take path (LidHandGloveTake) so a later loot pull can use it. Pure, no Windows.
#pragma once

#include <cmath>
#include <cstring>

namespace dlvr {
namespace gglove {


// ---- THE FLIGHT's pose (spec §7 item 3): lidhand's per-tick placement writes, while a glove flight runs,
// Blend(W0, D . rel . placeLocal, EaseSmooth(t)) - W0 = the element's world just before the take. 3x4 rows, translation in [3] [7] [11].

// smoothstep, clamped to 0..1: slow out of the start, slow into the hand
inline float EaseSmooth(float t)
{
    if (!(t > 0.0f)) { return 0.0f; }
    if (t >= 1.0f) { return 1.0f; }
    return t * t * (3.0f - 2.0f * t);
}

// rotation part of a 3x4 -> unit quaternion {x, y, z, w} (Shepperd: the largest of w / x / y / z first)
inline void QuatFrom34(const float m[12], float q[4])
{
    const float m00 = m[0], m01 = m[1], m02 = m[2], m10 = m[4], m11 = m[5], m12 = m[6], m20 = m[8], m21 = m[9], m22 = m[10];
    const float tr = m00 + m11 + m22;
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (m21 - m12) / s; q[1] = (m02 - m20) / s; q[2] = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (m21 - m12) / s; q[0] = 0.25f * s; q[1] = (m01 + m10) / s; q[2] = (m02 + m20) / s;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (m02 - m20) / s; q[0] = (m01 + m10) / s; q[1] = 0.25f * s; q[2] = (m12 + m21) / s;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (m10 - m01) / s; q[0] = (m02 + m20) / s; q[1] = (m12 + m21) / s; q[2] = 0.25f * s;
    }
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 0.0f) { for (int i = 0; i < 4; ++i) { q[i] /= n; } }
}

// out = the rigid pose u of the way from a to b: translation lerp, rotation slerp along the shorter arc. u is clamped to 0..1.
// u = 0 / 1 return a / b exactly (the flight starts where the item lay and ends on lidhand's own placement).
inline void BlendRigid34(const float a[12], const float b[12], float u, float out[12])
{
    if (!(u > 0.0f)) { for (int i = 0; i < 12; ++i) { out[i] = a[i]; } return; }
    if (u >= 1.0f) { for (int i = 0; i < 12; ++i) { out[i] = b[i]; } return; }
    float qa[4], qb[4];
    QuatFrom34(a, qa);
    QuatFrom34(b, qb);
    float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (d < 0.0f) { for (float& c : qb) { c = -c; } d = -d; }
    float wa, wb;
    if (d > 0.9995f) {
        wa = 1.0f - u; wb = u;   // nearly the same rotation: lerp, normalised below
    } else {
        const float th = std::acos(d), s = std::sin(th);
        wa = std::sin((1.0f - u) * th) / s;
        wb = std::sin(u * th) / s;
    }
    float q[4];
    for (int i = 0; i < 4; ++i) { q[i] = wa * qa[i] + wb * qb[i]; }
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (float& c : q) { c /= n; }
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    out[0] = 1 - 2 * (y * y + z * z); out[1] = 2 * (x * y - z * w);     out[2] = 2 * (x * z + y * w);
    out[4] = 2 * (x * y + z * w);     out[5] = 1 - 2 * (x * x + z * z); out[6] = 2 * (y * z - x * w);
    out[8] = 2 * (x * z - y * w);     out[9] = 2 * (y * z + x * w);     out[10] = 1 - 2 * (x * x + y * y);
    for (int r = 0; r < 3; ++r) { out[4 * r + 3] = a[4 * r + 3] + (b[4 * r + 3] - a[4 * r + 3]) * u; }
}


}  // namespace gglove
}  // namespace dlvr
