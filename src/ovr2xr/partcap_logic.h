// partcap_logic.h - K5: a shove of ours moves no part of a ragdoll faster than 15 m/s (plan 2026-12-15-one-sword-one-rifle-one-hold.md, section 10). Pure.
//
// EVERY SPEED HERE IS THE ENGINE'S OWN, so its clock is the game's: in the x-ray's slow motion a part that flies at 10 m/s still reads 10. Nothing may be
// measured as "moved so far in so much of our time". And a force waits for the next physics step: at a tenth of the speed that is 200 ms of ours, in which
// more shoves come and the speed still reads the old one. So what was given since the reading last changed counts as already there.
#pragma once
#include <cstdint>

#include "heavyprop_logic.h"

namespace partcap {

using heavy::V3; using heavy::Add; using heavy::Mul; using heavy::Dot; using heavy::Len;

constexpr float kMaxMps = 15.0f;
constexpr unsigned long long kForgetMs = 1000;   // a shove that never showed (refused, the body is gone)

// How much of the change dv (0..1) leaves |v + dv| at most at the limit; what is faster already may be turned and slowed, not sped up.
inline float Share(V3 v, V3 dv, float most = kMaxMps)
{
    const float a = Dot(dv, dv), b = Dot(v, dv), top = std::fmax(most, Len(v)), c = std::fmin(0.0f, Dot(v, v) - top * top);
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c)) { return 0.0f; }
    if (a < 1e-12f) { return 1.0f; }
    return std::fmax(0.0f, std::fmin(1.0f, (-b + std::sqrt(b * b - a * c)) / a));
}

struct Given { const void* obj = nullptr; int body = -1; V3 seen{}, dv{}; unsigned long long ms = 0; };
struct Ledger { Given g[24]; };

// The same with what still waits for its step; the share it returns is written down as given.
inline float Take(Ledger& l, const void* obj, int body, V3 v, V3 dv, unsigned long long now)
{
    Given* s = &l.g[0];
    for (Given& x : l.g) {
        if (x.obj == obj && x.body == body) { s = &x; break; }
        if (x.ms < s->ms) { s = &x; }
    }
    const bool waits = s->obj == obj && s->body == body && now - s->ms < kForgetMs && s->seen.x == v.x && s->seen.y == v.y && s->seen.z == v.z;
    const V3 was = waits ? s->dv : V3{};
    const float k = Share(Add(v, was), dv);
    *s = { obj, body, v, Add(was, Mul(dv, k)), now };
    return k;
}

}  // namespace partcap
