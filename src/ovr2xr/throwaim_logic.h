// throwaim_logic.h - the throw's aim help (Jay 2026-12-16: "if we throw a weapon in the distance it hones in a narrow cone onto the enemies"). One rule for both
// hands, a kicked prop, weapon or grenade (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 10). Pure; tests/throwaim_logic_test.cpp.
// The throw keeps its speed; only its direction turns, and only onto an enemy that already was within the cone of where the throw would have hit.
#pragma once
#include <cmath>

#include "heavyprop_logic.h"

namespace throwaim {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len;

constexpr float kConeDeg = 12.0f, kMinM = 1.5f, kMaxM = 25.0f, kMinMps = 4.0f, kG = 9.81f;

struct Target { V3 at, vel; };                        // the point to hit (chest or head) and how fast it moves
struct Aim { int i = -1; V3 v; float offDeg = 0.0f, timeS = 0.0f; };   // i = -1: nobody; v is then the throw as it was

// The launch velocity of this speed that reaches `to`, by the flatter of the two arcs. False = too far for this speed.
inline bool Arc(V3 from, V3 to, float speed, float g, V3* v, float* timeS)
{
    const V3 d = Sub(to, from);
    const float x = std::sqrt(d.x * d.x + d.z * d.z), s2 = speed * speed;
    if (x < 0.05f || !(speed > 0.1f)) { return false; }
    const float disc = s2 * s2 - g * (g * x * x + 2.0f * d.y * s2);
    if (!(disc >= 0.0f)) { return false; }
    const float tanA = g > 1e-3f ? (s2 - std::sqrt(disc)) / (g * x) : d.y / x;
    const float cosA = 1.0f / std::sqrt(1.0f + tanA * tanA), level = speed * cosA;
    *v = { d.x / x * level, speed * cosA * tanA, d.z / x * level };
    *timeS = x / level;
    return true;
}
inline Aim Help(V3 from, V3 v, const Target* t, int n, float coneDeg = kConeDeg, float maxM = kMaxM, float g = kG)
{
    Aim best;
    best.v = v;
    const float speed = Len(v);
    if (!(speed >= kMinMps)) { return best; }         // a toss to the other hand is no throw
    float bestDeg = coneDeg;
    for (int i = 0; i < n; ++i) {
        const float dist = Len(Sub(t[i].at, from));
        if (!(dist >= kMinM && dist <= maxM)) { continue; }
        V3 want;
        float time = dist / speed;
        bool ok = true;
        for (int k = 0; k < 3 && ok; ++k) { ok = Arc(from, Add(t[i].at, Mul(t[i].vel, time)), speed, g, &want, &time); }   // where it will be
        if (!ok) { continue; }
        const float c = Dot(want, v) / (speed * Len(want)), deg = std::acos(std::fmax(-1.0f, std::fmin(1.0f, c))) * 57.29578f;
        if (deg < bestDeg) { bestDeg = deg; best.i = i; best.v = want; best.offDeg = deg; best.timeS = time; }
    }
    return best;
}

}  // namespace throwaim
