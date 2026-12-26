// handstop_logic.h - an open hand and the weapon in the other hand (M6, 2026-12-17, pictures 32 / 33 / 38: the hand went through the blade).
// Pure. The weapon = capsules in its own frame, the hand = the line palm -> fingertips with a thickness. mtx34 row-major, no scale.
#pragma once
#include <cmath>

namespace handstop {

constexpr int   kMax = 12;
constexpr float kHandR = 0.022f;      // half a palm
constexpr float kGiveUpM = 0.14f;     // held back further than this the hand has gone round it: through, until it is clear
constexpr float kEaseS = 0.10f;

struct Solid { float a[kMax][3] = {}, b[kMax][3] = {}, r[kMax] = {}; int n = 0; };
struct State { bool side[kMax] = {}, through = false; float nrm[kMax][3] = {}, w = 0.0f, last[3] = {}; };   // nrm = the side of each part the hand is on (its frame)

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Cl(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

// the nearest points of two segments: d = from q's to p's
inline float SegSeg(const float p0[3], const float p1[3], const float q0[3], const float q1[3], float d[3])
{
    float u[3], v[3], w[3];
    for (int k = 0; k < 3; ++k) { u[k] = p1[k] - p0[k]; v[k] = q1[k] - q0[k]; w[k] = p0[k] - q0[k]; }
    const float a = Dot(u, u), b = Dot(u, v), c = Dot(v, v), e = Dot(u, w), f = Dot(v, w), den = a * c - b * b;
    float s = den > 1e-9f ? Cl((b * f - c * e) / den) : 0.0f, t = c > 1e-9f ? Cl((b * s + f) / c) : 0.0f;
    s = a > 1e-9f ? Cl((b * t - e) / a) : 0.0f;
    for (int k = 0; k < 3; ++k) { d[k] = w[k] + s * u[k] - t * v[k]; }
    return std::sqrt(Dot(d, d));
}

// The nearest place on the weapon's lines to p; off = p from there. Returns the distance, r = that part's thickness.
inline float Nearest(const Solid& w, const float p[3], float at[3], float* r)
{
    float best = 9.0f;
    for (int i = 0; i < w.n; ++i) {
        float d[3];
        const float l = SegSeg(p, p, w.a[i], w.b[i], d);
        if (l < best) { best = l; *r = w.r[i]; for (int k = 0; k < 3; ++k) { at[k] = p[k] - d[k]; } }
    }
    return best;
}

// A hand that keeps the weapon has its palm ON it: p (the palm in the weapon's frame) comes to at most `gap` off that part's surface.
inline bool OnIt(const Solid& w, float p[3], float gap)
{
    float at[3] = {}, r = 0.0f;
    const float d = Nearest(w, p, at, &r), want = r + gap;
    if (!w.n || !std::isfinite(d) || d <= want) { return false; }
    for (int k = 0; k < 3; ++k) { p[k] = at[k] + (p[k] - at[k]) * want / d; }
    return true;
}

// palm, tip = the hand's line in the weapon's frame; on = it is an open hand with nothing to do on the weapon. shift = what moves the hand (same frame).
// Every part remembers on which side of it the hand was: a hand found on the other side went through it, not round it.
inline bool Step(State& s, const Solid& w, const float palm[3], const float tip[3], bool on, float dt, float shift[3])
{
    float sh[3] = {}, d[3];
    bool in = false;
    for (int k = 0; k < 3; ++k) { shift[k] = 0.0f; }
    if (!(w.n > 0) || !std::isfinite(Dot(palm, palm)) || !std::isfinite(Dot(tip, tip))) { s = State{}; return false; }
    const bool sides = !s.through;
    for (int it = 0; it < 8; ++it) {
        float p0[3], p1[3], push[3] = {}, deep = 0.0005f;
        for (int k = 0; k < 3; ++k) { p0[k] = palm[k] + sh[k]; p1[k] = tip[k] + sh[k]; }
        for (int i = 0; i < w.n; ++i) {
            const float l = SegSeg(p0, p1, w.a[i], w.b[i], d), R = w.r[i] + kHandR;
            float n[3], x = R - l;
            if (l > 1e-5f) { for (int k = 0; k < 3; ++k) { n[k] = d[k] / l; } } else { for (int k = 0; k < 3; ++k) { n[k] = s.side[i] ? s.nrm[i][k] : k == 1 ? 1.0f : 0.0f; } }
            if (sides && s.side[i] && Dot(n, s.nrm[i]) < 0.0f) { for (float& c : n) { c = -c; } x = R + l; }   // past the middle: back the way it came
            if (x > deep) { deep = x; for (int k = 0; k < 3; ++k) { push[k] = n[k] * x; } }
        }
        if (!(deep > 0.0005f)) { break; }
        in = true;
        for (int k = 0; k < 3; ++k) { sh[k] += push[k]; }
    }
    if (!in) { s.through = false; }
    if (in && std::sqrt(Dot(sh, sh)) > kGiveUpM) { s.through = true; }
    for (int i = 0; i < w.n; ++i) {       // the sides as the hand is drawn
        float p0[3], p1[3];
        for (int k = 0; k < 3; ++k) { p0[k] = palm[k] + sh[k]; p1[k] = tip[k] + sh[k]; }
        const float l = SegSeg(p0, p1, w.a[i], w.b[i], d);
        s.side[i] = !s.through && on && l > 1e-5f && l < 0.25f;
        for (int k = 0; k < 3 && s.side[i]; ++k) { s.nrm[i][k] = d[k] / l; }
    }
    if (!in) { s.w = on ? 1.0f : 0.0f; return false; }
    if (on && !s.through) { for (int k = 0; k < 3; ++k) { s.last[k] = sh[k]; } }
    const float e = dt > 0.0f ? dt / kEaseS : 0.0f;       // reached from outside it stops at once; opened or let go inside it eases
    s.w = on && !s.through ? std::fmin(1.0f, s.w + e) : std::fmax(0.0f, s.w - e);
    for (int k = 0; k < 3; ++k) { shift[k] = s.last[k] * s.w; }
    return s.w > 0.0f;
}

}  // namespace handstop
