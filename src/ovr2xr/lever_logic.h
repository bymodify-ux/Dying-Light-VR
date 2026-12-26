// lever_logic.h - P2 (PHYSICS, 2026-12-15): a weapon lodged in a prop is a LEVER - the hand and the prop are one rigid link through the
// blade. Pure, engine-free. Tests: tests/lever_logic_test.cpp.
// The held weapon has no body of its own, so the hand's force goes straight onto the prop's body: a force F at the grip, r away from the
// entry, is F at the entry plus the torque r x F. The same thing is F at the ONE point entry + s r, with s = 1 for the whole torque and less
// when the wrists cannot hold it (torqueMaxNm) - so one push does both, and nothing is ever set by position.
// A twist of the hand (the blade turned in the hole) is a pure couple: two opposite pushes.
// Written free of who asks, so J1's one hold core can take it over as it is.
#pragma once
#include <cmath>

namespace lever {

struct Cfg {
    float stiffness = 2600.0f;    // N/m (heavyprop's point grip)
    float zeta = 0.8f;
    float handCapN = 420.0f;      // one hand
    float torqueMaxNm = 120.0f;   // one hand, the lever arm's torque
    float twistMaxNm = 12.0f;     // one wrist, about any axis
    float twistNmPerRad = 25.0f;
    float maxRate2 = 600.0f;      // (rad/s)^2: no spring faster than the update rate can follow (11 ms)
};
struct Push { float f[3] = {}, at[3] = {}; float pullN = 0, torqueNm = 0, wantNm = 0; bool capped = false, ok = false; };

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void Cross(const float a[3], const float b[3], float o[3])
{
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }

// entry: where the blade goes in; grip: where the pinned hand is; hand: where the real hand is; rel: the grip point's velocity on the prop
// minus the hand's; effKg: the mass the prop shows at the grip point; hands: 1 or 2.
// wantNm = the torque the hand asks for before the wrist's cap (what can snap the blade out).
inline Push Pull(const Cfg& c, const float entry[3], const float grip[3], const float hand[3], const float rel[3], float effKg, int hands)
{
    Push o;
    const float me = std::fmin(std::fmax(effKg, 0.1f), 60.0f), n = hands > 1 ? 2.0f : 1.0f;
    const float k = std::fmin(c.stiffness, me * c.maxRate2), damp = 2.0f * c.zeta * std::sqrt(k * me);
    float r[3], t[3];
    for (int i = 0; i < 3; ++i) { o.f[i] = k * (hand[i] - grip[i]) - damp * rel[i]; r[i] = grip[i] - entry[i]; }
    float F = Len(o.f);
    if (!std::isfinite(F) || !std::isfinite(Len(r))) { return Push{}; }
    if (F > c.handCapN * n) { for (float& x : o.f) { x *= c.handCapN * n / F; } F = c.handCapN * n; o.capped = true; }
    Cross(r, o.f, t);
    o.pullN = F;
    o.wantNm = Len(t);
    const float cap = c.torqueMaxNm * n, s = o.wantNm > cap ? cap / o.wantNm : 1.0f;
    o.torqueNm = o.wantNm * s;
    if (s < 1.0f) { o.capped = true; }
    for (int i = 0; i < 3; ++i) { o.at[i] = entry[i] + r[i] * s; }
    o.ok = true;
    return o;
}

// The rotation that takes the pinned hand to the real one, as axis x angle (world, rad). Rows of 3x3, the axes as columns.
inline void RotError(const float pinned[9], const float real[9], float e[3])
{
    float R[9];   // real * pinned^T
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) { R[i * 3 + j] = real[i * 3] * pinned[j * 3] + real[i * 3 + 1] * pinned[j * 3 + 1] + real[i * 3 + 2] * pinned[j * 3 + 2]; }
    }
    const float v[3] = { R[7] - R[5], R[2] - R[6], R[3] - R[1] };
    const float s = 0.5f * Len(v), co = 0.5f * (R[0] + R[4] + R[8] - 1.0f);
    const float a = std::atan2(s, co);
    for (int i = 0; i < 3; ++i) { e[i] = s > 1e-4f ? v[i] * 0.5f / s * a : 0.0f; }
}

// The twist: a couple of two opposite pushes f at entry +- arm. w: the prop's angular velocity; inertia: its moment (kg m2).
struct Couple { float f[3] = {}, arm[3] = {}; float nm = 0; bool ok = false; };
inline Couple Twist(const Cfg& c, const float err[3], const float w[3], float inertia, int hands)
{
    Couple o;
    const float I = std::fmax(inertia, 0.005f), k = std::fmin(c.twistNmPerRad, I * c.maxRate2), damp = 2.0f * c.zeta * std::sqrt(k * I);
    float t[3];
    for (int i = 0; i < 3; ++i) { t[i] = k * err[i] - damp * w[i]; }
    float T = Len(t);
    const float cap = c.twistMaxNm * (hands > 1 ? 2.0f : 1.0f);
    if (!std::isfinite(T) || T < 0.05f) { return o; }
    if (T > cap) { for (float& x : t) { x *= cap / T; } T = cap; }
    // an arm across the torque, 0.4 m end to end; f so that arm x f (both ends) = t
    const float ax[3] = { std::fabs(t[0]) < 0.6f * T ? 1.0f : 0.0f, std::fabs(t[0]) < 0.6f * T ? 0.0f : 1.0f, 0.0f };
    Cross(t, ax, o.arm);
    const float l = Len(o.arm);
    if (!(l > 1e-6f)) { return Couple{}; }
    for (float& x : o.arm) { x *= 0.2f / l; }
    Cross(t, o.arm, o.f);
    for (float& x : o.f) { x /= 2.0f * 0.04f; }   // 2 arm x f = t, |arm|^2 = 0.04
    o.nm = T;
    o.ok = true;
    return o;
}

// Sideways levering frees the blade only past the material's snap-out torque, held for kSnapMs.
constexpr unsigned kSnapMs = 150;
struct Snap { unsigned long long since = 0; };
inline bool Snapped(Snap& s, unsigned long long now, float wantNm, float snapNm)
{
    if (!(snapNm > 0.0f) || wantNm < snapNm) { s.since = 0; return false; }
    if (!s.since) { s.since = now ? now : 1; return false; }
    return now - s.since >= kSnapMs;
}

}  // namespace lever
