// hitease_logic.h - pure: an enemy's hit shakes the view less (Jay, local test 4: "dramatically shaking the camera, making me sick. Let's
// lower the shake from enemy attacks"; 2026-12-25: "camera shake adjustments").
// Test 16 [HITCAM]: at a hit's landing the eye went 225 mm in one update against the body, side and up 4 to 15 times what running does.
// The eye bone's place on the body is followed slowly; what jumps away from it while a hit reaction plays is mostly taken off again.
//  - Only the jump: the place it drifts to is followed, so the view never stays off the body.
//  - Never the player's own head: a jump counts only when it is there WITH and WITHOUT the real head's movement (which of the two the
//    eye bone carries sideways is not known), and then the smaller one.
//  - Never running: the eye and the feet are read a step apart, so an offset up to about one update of walking is no jolt.
// The caller adds the result to the camera base and the hand anchor alike: the hands stay on the controllers.
// Tested in tests/hitease_logic_test.cpp.
#pragma once

#include <cmath>
#include "hitcam_logic.h"

namespace dlvr {
namespace hitease {

using hitcam::V3;
constexpr float kFreeM = 0.03f;        // this far off is never a jolt
constexpr float kPhaseS = 0.02f;       // ... plus this long at the feet's speed
constexpr float kMostM = 0.15f;        // never more than this taken off
constexpr float kCalmS = 0.15f, kHitS = 0.60f;   // how fast the resting place follows, without / during a hit
constexpr float kInS = 0.03f, kOutS = 0.30f;     // the easing comes in and goes out over this
constexpr float kGapS = 0.25f;         // not run for this long: begin anew
constexpr float kFeetJumpM = 0.5f;     // a teleport / a load: begin anew

struct Ease {
    bool on = false;
    V3 slowA, slowB, feet;   // the eye on the body less the real head / as it is (body frame); the feet in the world
    float speed = 0.0f, w = 0.0f;
};
// One axis: what of a and b is a jolt beyond `band`; 0 when they disagree on the side.
inline float Jolt(float a, float b, float band)
{
    if (a * b <= 0.0f) { return 0.0f; }
    const float m = std::fmin(std::fabs(a), std::fabs(b)) - band;
    return m <= 0.0f ? 0.0f : (a > 0.0f ? m : -m);
}
// eye, feet: world. head: the real head in the tracking space. (cby, sby): the body's yaw. keep: 1 = the game's own jolt, 0.25 = a quarter.
// Returns the world correction for the view; *joltM = how big the jolt was.
inline V3 Step(Ease& s, V3 eye, V3 feet, V3 head, float cby, float sby, bool hit, float keep, float dt, float* joltM)
{
    *joltM = 0.0f;
    const V3 b = hitcam::ToBody(hitcam::Sub(eye, feet), cby, sby), a = hitcam::Sub(b, head);
    if (!std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z) || !(dt > 0.0f)) { return {}; }
    const V3 fs = hitcam::Sub(feet, s.feet);
    if (!s.on || dt > kGapS || hitcam::Len(fs) > kFeetJumpM) {
        s = Ease{};
        s.on = true; s.slowA = a; s.slowB = b; s.feet = feet;
        return {};
    }
    s.feet = feet;
    s.speed += (hitcam::Len(fs) / dt - s.speed) * (1.0f - std::exp(-dt / 0.10f));
    s.w = hit ? std::fmin(1.0f, s.w + dt / kInS) : std::fmax(0.0f, s.w - dt / kOutS);
    const float k = 1.0f - std::exp(-dt / (s.w > 0.0f ? kHitS : kCalmS));
    const auto follow = [k](V3& o, V3 to) { o.x += (to.x - o.x) * k; o.y += (to.y - o.y) * k; o.z += (to.z - o.z) * k; };
    const V3 da = hitcam::Sub(a, s.slowA), db = hitcam::Sub(b, s.slowB);
    follow(s.slowA, a);
    follow(s.slowB, b);
    if (!(s.w > 0.0f)) { return {}; }
    const float band = kFreeM + kPhaseS * s.speed;
    const V3 j = { Jolt(da.x, db.x, band), Jolt(da.y, db.y, band), Jolt(da.z, db.z, band) };
    *joltM = hitcam::Len(j);
    const float cut = 1.0f - std::fmax(0.0f, std::fmin(1.0f, keep));
    float g = -cut * s.w;
    const float len = *joltM * std::fabs(g);
    if (len > kMostM) { g *= kMostM / len; }
    return hitcam::TurnStep({ j.x * g, j.y * g, j.z * g }, cby, sby);
}

// [VIEWJUMP]: how far the view went on the body in one update that neither the real head nor a run explains (world lengths, body frame).
struct Jump {
    bool on = false;
    V3 a, b, feet;
    float speed = 0.0f;
    float Step(V3 view, V3 feetNow, V3 head, float cby, float sby, float dt)
    {
        const V3 nb = hitcam::ToBody(hitcam::Sub(view, feetNow), cby, sby), na = hitcam::Sub(nb, head), fs = hitcam::Sub(feetNow, feet);
        if (!std::isfinite(na.x + na.y + na.z) || !(dt > 0.0f)) { on = false; return 0.0f; }
        const bool ok = on && dt <= kGapS && hitcam::Len(fs) <= kFeetJumpM;
        const V3 da = hitcam::Sub(na, a), db = hitcam::Sub(nb, b);
        speed = ok ? speed + (hitcam::Len(fs) / dt - speed) * (1.0f - std::exp(-dt / 0.10f)) : 0.0f;
        on = true; a = na; b = nb; feet = feetNow;
        if (!ok) { return 0.0f; }
        const float band = kFreeM + kPhaseS * speed;
        return hitcam::Len({ Jolt(da.x, db.x, band), Jolt(da.y, db.y, band), Jolt(da.z, db.z, band) });
    }
};

}  // namespace hitease
}  // namespace dlvr
