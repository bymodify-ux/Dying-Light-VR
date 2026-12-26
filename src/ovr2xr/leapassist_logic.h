// leapassist_logic.h - landing help on the level designers' own leap points (Jay, test 48: "a slight magnetic effect to things the original game would
// use as leaping points"). Pure: no game access, tests/leapassist_logic_test.cpp. World is Y-up, metres.
//
// The designers named the pieces: pole_climb_a (the 12 m poles, 772 placed; its top is a disc only ~0.22 m wide) and Old Town's ot_jump_* (hotel sign,
// street lamp, billboard lamps). The standing line of each was measured on its drawn triangles (height maps, 2026-12-17).
#pragma once
#include <cmath>
#include <cstring>

namespace leap {

struct V3 { float x = 0, y = 0, z = 0; };
inline V3 Add(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 Mul(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float LenH(V3 a) { return std::sqrt(a.x * a.x + a.z * a.z); }
inline float Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline bool Fin(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

// mesh = the name without folder and ".msh"; a..b = the line to stand on, the mesh's own axes; down = how far below the line a hand can still hold the
// piece (the pole's shaft; 0 = only the line itself)
struct Kind { const char* mesh; V3 a, b; float down; };
constexpr Kind kKinds[] = {
    { "pole_climb_a",           { 0, 0.20f, 0 },          { 0, 0.20f, 0 },         11.0f },
    { "ot_jump_hotel_sign_a",   { 0, 0.39f, 1.10f },      { 0, 0.39f, 1.70f },     0.0f },
    { "ot_jump_lamp_b",         { 0, -0.01f, -1.90f },    { 0, -0.01f, -2.60f },   0.0f },
    { "ot_jump_lamp_b_dam",     { 0, -0.01f, -1.90f },    { 0, -0.01f, -2.60f },   0.0f },
    { "ot_jump_billboard_lamp", { -2.20f, 0.17f, -0.40f }, { 2.20f, 0.17f, -0.40f }, 0.0f },
};
constexpr int kKindCount = static_cast<int>(sizeof(kKinds) / sizeof(kKinds[0]));
inline int KindOf(const char* mesh)
{
    if (!mesh) { return -1; }
    const char* s = mesh;
    for (const char* p = mesh; *p; ++p) { if (*p == '/' || *p == '\\') { s = p + 1; } }
    size_t n = std::strlen(s);
    if (n > 4 && s[n - 4] == '.') { n -= 4; }
    for (int k = 0; k < kKindCount; ++k) {
        if (std::strlen(kKinds[k].mesh) != n) { continue; }
        size_t i = 0;
        for (; i < n; ++i) {
            const char c = s[i] >= 'A' && s[i] <= 'Z' ? static_cast<char>(s[i] + 32) : s[i];
            if (c != kKinds[k].mesh[i]) { break; }
        }
        if (i == n) { return k; }
    }
    return -1;
}
inline V3 Rot(const float q[4], V3 v)   // q = x y z w, any length
{
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 1e-6f)) { return v; }
    const float x = q[0] / n, y = q[1] / n, z = q[2] / n, w = q[3] / n;
    const V3 t = { 2 * (y * v.z - z * v.y), 2 * (z * v.x - x * v.z), 2 * (x * v.y - y * v.x) };
    return { v.x + w * t.x + y * t.z - z * t.y, v.y + w * t.y + z * t.x - x * t.z, v.z + w * t.z + x * t.y - y * t.x };
}
struct Perch { V3 a, b; float down = 0; int kind = -1; };
// One placed piece -> its standing line. A tilted one (the top no longer flat) or one scaled far off is no leap point.
inline bool Place(int kind, V3 pos, V3 scale, const float q[4], Perch* out)
{
    if (kind < 0 || kind >= kKindCount || !Fin(pos) || !Fin(scale)) { return false; }
    if (scale.x < 0.4f || scale.y < 0.4f || scale.z < 0.4f || scale.x > 2.5f || scale.y > 2.5f || scale.z > 2.5f) { return false; }
    if (Rot(q, { 0, 1, 0 }).y < 0.97f) { return false; }
    const auto at = [&](V3 l) { return Add(pos, Rot(q, { l.x * scale.x, l.y * scale.y, l.z * scale.z })); };
    out->a = at(kKinds[kind].a);
    out->b = at(kKinds[kind].b);
    out->down = kKinds[kind].down * scale.y;
    out->kind = kind;
    return Fin(out->a) && Fin(out->b);
}
// the point of the standing line nearest p, seen from above
inline V3 NearestH(const Perch& q, V3 p)
{
    const V3 d = Sub(q.b, q.a);
    const float l2 = d.x * d.x + d.z * d.z;
    float t = l2 > 1e-6f ? ((p.x - q.a.x) * d.x + (p.z - q.a.z) * d.z) / l2 : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return Add(q.a, Mul(d, t));
}

// --- the flight ---
constexpr float kGravity = 9.81f;
constexpr float kMaxFallS = 1.8f;       // a landing further off than this is nobody's aim yet
constexpr float kAboveM = 0.03f;        // the feet this far over the top before they are drawn in (below it the pole's side is in the way)
constexpr float kNearM = 1.0f;          // this close from above, a slow body (let go of at the pole's own top) is always meant
constexpr float kSlowMps = 2.5f;
constexpr float kLateralM = 0.9f;       // a jump must pass the point within this + 8 % of the way ...
constexpr float kLateralShare = 0.08f;
constexpr float kShortShare = 1.35f;    // ... at no less than 1 / this of the speed needed (a jump falling short gets this much more)
constexpr float kLongShare = 0.45f;     // ... and an over-long one is braked to no less than this share of its speed
constexpr float kMaxChangeMps = 3.5f;   // the whole correction is never bigger than this: help, not a flight of its own
constexpr float kMaxMps = 9.0f;
constexpr float kAccel = 18.0f;         // m/s2: the correction comes in over a few frames
constexpr float kTouchM = 0.12f;        // landed = the feet this close to the line's height ...
constexpr float kTouchSideM = 0.45f;    // ... and this close to it sideways
constexpr unsigned long long kSettleMs = 350;   // after the landing the body is stopped this long, so the run does not carry it off
constexpr float kSettleMps = 1.2f;      // ... while it is drawn onto the middle no faster than this

// seconds until feet at height y0 with upward speed vy fall through `top`; < 0 = they never reach it from above
inline float FallTime(float y0, float vy, float top, float g = kGravity)
{
    const float h = y0 - top, disc = vy * vy + 2 * g * h;
    if (!(disc >= 0.0f) || !(g > 0)) { return -1.0f; }
    const float t = (vy + std::sqrt(disc)) / g;
    return t > 0.0f ? t : (h >= -0.02f ? 0.0f : -1.0f);
}
struct Aim { bool ok = false; V3 at{}, vel{}; float t = 0, change = 0, dist = 0; };
// Is this perch where the jump is going, or nearly? vel = the horizontal velocity that lands on it.
inline Aim AimAt(const Perch& p, V3 feet, V3 v, bool engaged)
{
    Aim r;
    const float loose = engaged ? 1.35f : 1.0f;      // once helped, it is not dropped at the edge
    const float speed = LenH(v);
    const float t = FallTime(feet.y, v.y, NearestH(p, feet).y);
    if (!(t >= 0.0f) || t > kMaxFallS) { return r; }
    const V3 land = { feet.x + v.x * t, 0, feet.z + v.z * t };
    r.at = NearestH(p, land);
    const V3 to = { r.at.x - feet.x, 0, r.at.z - feet.z };
    r.dist = LenH(to);
    r.t = t;
    const float tt = t < 0.08f ? 0.08f : t;
    r.vel = { to.x / tt, 0, to.z / tt };
    const float need = LenH(r.vel);
    if (need > kMaxMps * loose) { return r; }
    r.change = LenH(Sub(r.vel, { v.x, 0, v.z }));
    if (r.change > kMaxChangeMps * loose) { return r; }
    if (r.dist <= kNearM * loose && speed <= kSlowMps * loose) { r.ok = true; return r; }
    if (speed < 0.5f) { return r; }
    const float along = (to.x * v.x + to.z * v.z) / speed, side = std::fabs(to.x * v.z - to.z * v.x) / speed;
    if (along <= 0.0f || side > (kLateralM + kLateralShare * r.dist) * loose) { return r; }
    const float ratio = need / speed;
    r.ok = ratio <= kShortShare * loose && ratio >= kLongShare / loose;
    return r;
}
// the velocity to send this frame: from `now` toward the aim, no harder than kAccel. Below the top the body only rises beside it.
inline V3 Steer(const Aim& a, V3 feet, V3 now, float dt)
{
    V3 want = a.vel;
    if (feet.y < a.at.y + kAboveM && a.dist < 0.75f) { want = { 0, 0, 0 }; }
    if (!(dt > 0.0f)) { dt = 0.0f; }
    if (dt > 0.05f) { dt = 0.05f; }
    V3 d = { want.x - now.x, 0, want.z - now.z };
    const float l = LenH(d), m = kAccel * dt;
    if (l > m) { d = Mul(d, m / l); }
    return { now.x + d.x, 0, now.z + d.z };
}
inline bool Landed(V3 feet, V3 at, bool inAir)
{
    return !inAir && std::fabs(feet.y - at.y) <= kTouchM + 0.1f && LenH(Sub(feet, at)) <= kTouchSideM;
}
inline V3 Settle(V3 feet, V3 at)
{
    V3 d = { at.x - feet.x, 0, at.z - feet.z };
    const float l = LenH(d);
    if (l < 0.03f) { return {}; }
    const float s = l * 6.0f < kSettleMps ? l * 6.0f : kSettleMps;
    return Mul(d, s / l);
}

// --- the hands ---
constexpr float kHandM = 0.45f;         // a closing hand this close to a leap point, in the air, catches it
constexpr float kHandStepM = 0.10f, kHandMaxM = 0.30f;   // the search moves toward it in these steps, no further than the swept-catch rule allows (0.35)
// the point of the piece a hand would hold: the line, or the shaft under it
inline V3 HoldPoint(const Perch& p, V3 hand)
{
    V3 q = NearestH(p, hand);
    const float lo = q.y - p.down, hi = q.y - 0.04f;
    q.y = p.down > 0.0f ? (hand.y < lo ? lo : hand.y > hi ? hi : hand.y) : q.y - 0.04f;
    return q;
}
inline bool HandNear(const Perch& p, V3 hand) { return Len(Sub(HoldPoint(p, hand), hand)) <= kHandM; }

// --- the climb-up: the top's middle when the held edge belongs to a leap point ---
inline bool TopOf(const Perch& p, V3 lip, V3* mid)
{
    const V3 q = NearestH(p, lip);
    if (std::fabs(q.y - lip.y) > 0.30f || LenH(Sub(q, lip)) > 0.40f) { return false; }
    *mid = q;
    return true;
}
}  // namespace leap
