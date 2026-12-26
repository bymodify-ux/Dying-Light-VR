// balance_logic.h - a weapon held off its grip (W3) and the same weapon as a club (W4, 2026-12-16). One body for both: the capsules the weapon
// is solid with and its real weight, so no weapon is named and a mesh without a row works too. Pure. Vectors in metres, +Y up in the world;
// mtx34 = 3x4 row-major without scale.
#pragma once
#include <cmath>

namespace dlvr::balance {

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
inline void Cross(const float a[3], const float b[3], float o[3])
{
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}

struct Body { float kg = 0.0f, com[3] = {}, i = 0.0f; };   // com in the capsules' frame, i = about it, across the weapon's length (kg m2)

// The capsules' weight by their volume. The sum along all axes is taken as a rod's: half the trace of the tensor.
inline Body FromCaps(const float (*a)[3], const float (*b)[3], const float* r, int n, float kg)
{
    Body o;
    if (!(kg > 0.0f)) { return o; }
    float vol = 0.0f;
    for (int k = 0; k < n; ++k) {
        float d[3] = { b[k][0] - a[k][0], b[k][1] - a[k][1], b[k][2] - a[k][2] };
        const float v = 3.14159265f * r[k] * r[k] * (Len(d) + 1.3333f * r[k]);
        if (!(v > 0.0f) || !std::isfinite(v)) { continue; }
        vol += v;
        for (int c = 0; c < 3; ++c) { o.com[c] += v * 0.5f * (a[k][c] + b[k][c]); }
    }
    if (!(vol > 0.0f)) { return Body{}; }
    for (float& c : o.com) { c /= vol; }
    for (int k = 0; k < n; ++k) {
        float d[3], m[3];
        for (int c = 0; c < 3; ++c) { d[c] = b[k][c] - a[k][c]; m[c] = 0.5f * (a[k][c] + b[k][c]) - o.com[c]; }
        const float l = Len(d), v = 3.14159265f * r[k] * r[k] * (l + 1.3333f * r[k]);
        if (v > 0.0f && std::isfinite(v)) { o.i += kg * v / vol * (Dot(m, m) + l * l / 12.0f + 0.25f * r[k] * r[k]); }
    }
    o.kg = kg;
    if (!std::isfinite(o.i) || !std::isfinite(Len(o.com))) { return Body{}; }
    o.i = std::fmax(o.i, 1.0e-4f);
    return o;
}

// ---- W3: one hand holds it away from its balance point: the wrist gives a little, the heavy end sinks and swings after the hand ----
constexpr float kWristNm = 45.0f;       // per radian: 3.6 kg held 25 cm off its balance point sinks 11 degrees
constexpr float kDampRatio = 0.6f;      // it settles with hardly a second swing: calm in the hand
constexpr float kSwayMax = 0.45f;       // rad
constexpr float kAccMax = 25.0f;        // m/s2 of the hand that counts

struct Sway { float th[3] = {}, w[3] = {}; };   // the weapon's turn from where the hand holds it (world, rad) and its speed

// arm = hand -> balance point (world). steady = another hand carries it too: it goes back to where the hands hold it.
inline void SwayStep(Sway& s, const Body& b, const float arm[3], const float handAcc[3], bool steady, float dt)
{
    if (!(dt > 0.0f) || !(b.kg > 0.0f) || !std::isfinite(Len(arm)) || !std::isfinite(Len(s.th)) || !std::isfinite(Len(s.w))) { s = Sway{}; return; }
    dt = std::fmin(dt, 0.05f);
    float f[3] = { 0.0f, -9.81f, 0.0f }, tau[3] = {};
    const float al = Len(handAcc), k = std::isfinite(al) && al > 0.0f ? std::fmin(1.0f, kAccMax / al) : 0.0f;
    if (!steady) {
        for (int c = 0; c < 3; ++c) { f[c] = b.kg * (f[c] - (k > 0.0f ? handAcc[c] * k : 0.0f)); }
        Cross(arm, f, tau);
    }
    const float I = std::fmax(b.i + b.kg * Dot(arm, arm), 0.004f), c = 2.0f * kDampRatio * std::sqrt(kWristNm * I);
    const int n = static_cast<int>(std::ceil(dt / 0.004f));
    const float h = dt / n;
    for (int i = 0; i < n; ++i) {
        for (int x = 0; x < 3; ++x) {   // the drag is taken implicitly: never unstable
            s.w[x] = (s.w[x] + (tau[x] - kWristNm * s.th[x]) / I * h) / (1.0f + c / I * h);
            s.th[x] += s.w[x] * h;
        }
    }
    const float l = Len(s.th);
    if (l > kSwayMax) { for (int x = 0; x < 3; ++x) { s.th[x] *= kSwayMax / l; s.w[x] *= 0.5f; } }
}

// Turn the weapon about a point by a rotation vector (world).
inline void TurnAbout(float m[12], const float at[3], const float th[3])
{
    const float a = Len(th);
    if (!(a > 1.0e-6f) || !std::isfinite(a)) { return; }
    const float x = th[0] / a, y = th[1] / a, z = th[2] / a, c = std::cos(a), s = std::sin(a), t = 1.0f - c;
    const float R[9] = { t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x, t * x * z - s * y, t * y * z + s * x, t * z * z + c };
    float o[12];
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 4; ++k) {
            o[4 * r + k] = 0.0f;
            for (int j = 0; j < 3; ++j) { o[4 * r + k] += R[3 * r + j] * (m[4 * j + k] - (k == 3 ? at[j] : 0.0f)); }
        }
        o[4 * r + 3] += at[r];
    }
    for (int k = 0; k < 12; ++k) { m[k] = o[k]; }
}

// Two body holds: the turn about the first hand that brings the second hand's place on the weapon (from) in line with that hand (to).
constexpr float kSteerSpanM = 0.08f;    // hands closer together give no line
inline bool SteerTurn(const float hand[3], const float from[3], const float to[3], float share, float th[3])
{
    float u[3], v[3], x[3];
    for (int k = 0; k < 3; ++k) { u[k] = from[k] - hand[k]; v[k] = to[k] - hand[k]; th[k] = 0.0f; }
    const float lu = Len(u), lv = Len(v);
    if (!(lu > kSteerSpanM) || !(lv > kSteerSpanM)) { return false; }
    Cross(u, v, x);
    const float s = Len(x) / (lu * lv), c = Dot(u, v) / (lu * lv);
    if (!(s > 1.0e-6f) || !std::isfinite(s)) { return std::isfinite(s); }
    const float a = std::atan2(s, c) * share;
    for (int k = 0; k < 3; ++k) { th[k] = x[k] / (s * lu * lv) * a; }
    return true;
}

// ---- W4: the club ----
constexpr float kClubMps = 3.0f;        // of the arm's own doing: under it a gun only shoves (M5)
constexpr float kArmM = 0.08f;

// What stands behind a blow at p when the hand holds the weapon at grip (both in the capsules' frame): the weapon turning about the hand, never
// more than its weight, and the arm's share. Held by the barrel the stock is far out and fast; held at the grip the muzzle end is.
inline float MassAt(const Body& b, const float grip[3], const float p[3], float armKg)
{
    float c[3], d[3];
    for (int k = 0; k < 3; ++k) { c[k] = b.com[k] - grip[k]; d[k] = p[k] - grip[k]; }
    const float l = std::fmax(Len(d), kArmM);
    return std::fmin(b.kg, (b.i + b.kg * Dot(c, c)) / (l * l)) + armKg;
}

struct Club { bool hit = false; float mps = 0.0f, kg = 0.0f; };
// into = the touching point's speed into the body, handInto = the hand's share of it through the world, armMps = the arm's own speed: walking or
// driving into somebody is no blow.
inline Club ClubOf(const Body& b, const float grip[3], const float p[3], float into, float handInto, float armMps, float armKg)
{
    Club o;
    if (!std::isfinite(into) || !std::isfinite(handInto) || !std::isfinite(armMps) || !(b.kg > 0.0f)) { return o; }
    o.mps = handInto > armMps ? into - handInto + armMps : into;
    o.kg = MassAt(b, grip, p, armKg);
    o.hit = o.mps >= kClubMps;
    return o;
}

}  // namespace dlvr::balance
