// weaponflight_logic.h - F2 (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 11): everything that flies, thrown by either hand or kicked, by
// one rule. Pure; tests/weaponflight_logic_test.cpp. Frames are mtx34 row-major with unit axes; p is a point of the thing in that frame.
#pragma once
#include <cmath>
#include "physdmg_logic.h"

namespace wflight {

constexpr float kHitMps = 3.0f;                    // slower does nothing: what lies on an enemy, or has fallen, is no flight
constexpr unsigned long long kSlowMs = 700;        // a toss up is slow at its top for 0.6 s and still a flight
constexpr unsigned long long kGraceMs = 300;       // the body has its speed an update or two after the launch
constexpr unsigned long long kMaxMs = 4000;
constexpr float kStepM = 0.04f;
constexpr int kMaxSteps = 24;
constexpr float kJumpMps = 60.0f;                  // further than this in an update: it was put there, it did not fly there
constexpr float kBounce = 0.25f, kSlide = 0.7f;

using physdmg::Dot; using physdmg::Len;

struct Life { unsigned long long at = 0, slowAt = 0; };
enum class End { No, Slow, Old };
inline End LifeStep(Life& l, float mps, unsigned long long now)
{
    if (now - l.at > kMaxMs) { return End::Old; }
    if (mps >= kHitMps || now - l.at < kGraceMs) { l.slowAt = 0; return End::No; }
    if (!l.slowAt) { l.slowAt = now; }
    return now - l.slowAt > kSlowMs ? End::Slow : End::No;
}

// F3: a live charge that touches an enemy stays with it and goes off soon after - unless the player stands too near: then its fuse is its own.
constexpr float kGoOffS = 0.5f, kOwnFuseM = 2.5f;
constexpr unsigned long long kGoOffLateMs = 700;   // not gone off by then (a contact set its fuse anew): now
constexpr unsigned long long kClingMaxMs = 11000;
constexpr float kClingPull = 20.0f, kClingMaxMps = 12.0f;
inline bool Shorten(float playerM) { return playerM >= kOwnFuseM; }
// the speed that keeps it at its place on the moving body
inline void ClingVel(const float at[3], const float was[3], const float now[3], float dt, float v[3])
{
    for (int k = 0; k < 3; ++k) { v[k] = (now[k] - at[k]) * kClingPull + (dt > 1e-4f ? (now[k] - was[k]) / dt : 0.0f); }
    const float l = Len(v);
    for (int k = 0; k < 3 && l > kClingMaxMps; ++k) { v[k] *= kClingMaxMps / l; }
}

inline void At(const float H[12], const float p[3], float o[3])
{
    for (int r = 0; r < 3; ++r) { o[r] = H[4 * r] * p[0] + H[4 * r + 1] * p[1] + H[4 * r + 2] * p[2] + H[4 * r + 3]; }
}
inline void Turn(const float H[12], const float d[3], float o[3]) { for (int r = 0; r < 3; ++r) { o[r] = H[4 * r] * d[0] + H[4 * r + 1] * d[1] + H[4 * r + 2] * d[2]; } }
inline void Back(const float H[12], const float d[3], float o[3]) { for (int c = 0; c < 3; ++c) { o[c] = H[c] * d[0] + H[4 + c] * d[1] + H[8 + c] * d[2]; } }
// between two updates (t 0..1). Over one update it turns a few tens of degrees at most: mixed, then its axes made unit again.
inline void Mix(const float A[12], const float B[12], float t, float o[12])
{
    for (int i = 0; i < 12; ++i) { o[i] = A[i] + (B[i] - A[i]) * t; }
    for (int c = 0; c < 3; ++c) {
        const float l = std::sqrt(o[c] * o[c] + o[4 + c] * o[4 + c] + o[8 + c] * o[8 + c]);
        if (l > 1e-3f) { o[c] /= l; o[4 + c] /= l; o[8 + c] /= l; }
    }
}
// how fast a point of it goes: its middle's speed and its turn. The turn is measured over the update, the speed is the body's own.
inline void PointVel(const float A[12], const float B[12], float dt, const float mid[3], const float vel[3], const float p[3], float o[3])
{
    const float d[3] = { p[0] - mid[0], p[1] - mid[1], p[2] - mid[2] };
    float a[3], b[3];
    Turn(A, d, a);
    Turn(B, d, b);
    for (int k = 0; k < 3; ++k) { o[k] = vel[k] + (dt > 1e-4f ? (b[k] - a[k]) / dt : 0.0f); }
}
inline int Steps(const float A[12], const float B[12], float reach)
{
    float way = 0.0f;
    const float ends[4][3] = { { 0, 0, 0 }, { reach, 0, 0 }, { 0, reach, 0 }, { 0, 0, reach } };
    for (const auto& e : ends) {
        float a[3], b[3];
        At(A, e, a);
        At(B, e, b);
        const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        way = std::fmax(way, Len(d));
    }
    const int n = static_cast<int>(std::ceil(way / kStepM));
    return n < 1 ? 1 : n > kMaxSteps ? kMaxSteps : n;
}
// The mass behind a point of a thing nobody holds: all of it at its middle, less toward its ends (it turns away instead).
inline float FreeKg(float kg, float inertiaCom, float distM)
{
    if (!(kg > 0.0f)) { return 0.0f; }
    return inertiaCom > 1e-5f ? 1.0f / (1.0f / kg + distM * distM / inertiaCom) : kg;
}
inline float ComInertia(const physdmg::Profile& p) { return std::fmax(0.0f, p.iOrigin - p.mass * p.comS * p.comS); }
// It comes off what it hit: n = the skin's way out.
inline void BounceOff(const float v[3], const float n[3], float o[3])
{
    const float in = Dot(v, n);
    for (int k = 0; k < 3; ++k) { o[k] = in < 0.0f ? (v[k] - in * n[k]) * kSlide - in * kBounce * n[k] : v[k]; }
}

}  // namespace wflight
