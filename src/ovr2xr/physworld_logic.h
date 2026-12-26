// physworld_logic.h - the hand / held tool against the world: the remembered contact plane (tests/physworld_logic_test.cpp).
//
// Test 28d (dlvr_physics.log): a hand resting on or scraping along a surface CHATTERED - BLOCKED at 12-13 mm (the 12 mm skin + ~1 mm
// real), "free after 0.00-0.03 s", BLOCKED again 10-30 ms later, dozens of times a second. Two faults:
//  1. contact was decided per frame from "did the ray go in", so +-1 mm of tracking (or of the drawn-minus-offset reconstruction)
//     flipped it every frame;
//  2. the skin was added only when the tool was IN: at +0 mm the correction was 0, at -0.1 mm it was 12 mm - a 12 mm pop per flip.
// The fix: once in, the surface's plane is remembered and the correction is CONTINUOUS - push = skin - signed distance (>= 0), so
// a tool 1 mm out is held at the skin like one 1 mm in. Contact ends only when the real tool is a whole skin clear of the plane (12 mm of
// hysteresis), or when the rays miss while the tool is clearly through the plane (it slid off the edge - the surface is not there),
// or when no ray has seen the surface for holdMs.
#pragma once
#include <cmath>
#include <cstdint>

namespace physworld {

struct Plane {
    bool on = false;
    float p[3] = {}, n[3] = {};   // a point on the surface, the unit normal (out, toward the hand)
    uint64_t seenMs = 0;          // the last frame a ray saw it
};

struct PlaneOut {
    bool contact = false;
    float push = 0.0f;            // the correction along n (m): skin - the nearest tool point's signed distance, >= 0
    float pen = 0.0f;             // the real penetration (m), >= 0 - for the logs, the drop and the pass-through
    float n[3] = {};
};

// The tolerance before a miss counts as "slid off the edge": a tool this far through the remembered plane with no ray seeing it.
constexpr float kEdgeTolM = 0.010f;

inline float SignedDist(const float x[3], const Plane& pl)
{
    return (x[0] - pl.p[0]) * pl.n[0] + (x[1] - pl.p[1]) * pl.n[1] + (x[2] - pl.p[2]) * pl.n[2];
}

// One frame. hit / hp / hn = what the rays found this frame (hn unit, facing the tool's outside); a, b = the REAL tool's two ends.
inline PlaneOut PlaneStep(Plane& pl, bool hit, const float hp[3], const float hn[3], const float a[3], const float b[3], uint64_t now,
                          float skin, unsigned holdMs)
{
    PlaneOut o;
    if (hit) {
        const float nl = std::sqrt(hn[0] * hn[0] + hn[1] * hn[1] + hn[2] * hn[2]);
        if (std::isfinite(nl) && nl > 0.5f) {
            pl.on = true;
            for (int k = 0; k < 3; ++k) { pl.p[k] = hp[k]; pl.n[k] = hn[k] / nl; }
            pl.seenMs = now;
        }
    }
    if (!pl.on) { return o; }
    const float sa = SignedDist(a, pl), sb = SignedDist(b, pl);
    const float sd = sa < sb ? sa : sb;
    const bool stale = now - pl.seenMs > holdMs;
    if (!std::isfinite(sd) || sd >= skin || (!hit && (stale || sd < -kEdgeTolM))) {
        pl = Plane{};
        return o;
    }
    o.contact = true;
    o.push = skin - sd;
    o.pen = sd < 0.0f ? -sd : 0.0f;
    for (int k = 0; k < 3; ++k) { o.n[k] = pl.n[k]; }
    return o;
}

// Test 29: a quarter of the blocks (100 of 414) re-blocked within 100 ms of a release, mostly right after a DEEP entry (74-215 mm):
// once the real hand is deep in a wall every ray STARTS inside the geometry and sees nothing, so the miss read as "slid off the edge".
// The probe: while a plane is held and the rays miss, one ray along the plane's normal from OUTSIDE the surface (4 cm above it, however
// deep the tool is) down past the tool's nearest end - it sees the surface if it is still under the tool, wall or moving object alike.
constexpr float kProbeOutM = 0.04f, kProbePastM = 0.02f;
inline bool ProbeSegment(const Plane& pl, const float a[3], const float b[3], float from[3], float to[3])
{
    if (!pl.on) { return false; }
    const float sa = SignedDist(a, pl), sb = SignedDist(b, pl);
    if (!std::isfinite(sa) || !std::isfinite(sb)) { return false; }
    const float* q = sa < sb ? a : b;
    const float sd = sa < sb ? sa : sb;
    const float up = (sd < 0.0f ? -sd : 0.0f) + kProbeOutM;    // to 4 cm outside the surface
    const float down = (sd > 0.0f ? sd : 0.0f) + kProbePastM;  // to 2 cm past the surface or the tool, whichever is deeper
    for (int k = 0; k < 3; ++k) { from[k] = q[k] + pl.n[k] * up; to[k] = q[k] - pl.n[k] * down; }
    return true;
}

// ---- the prop hold (test 31: "the cardboard box spasmed, then flew out of the hand") ----
// The old hold was a 6 Hz position spring damped by the COM's frame-to-frame difference. The engine's pose reaches us a frame late
// (or two); with that delay the spring rang at 0.3 m even at the exact mass, and past 0.6 m from the hand the box was let go as
// "snagged" - the spasm, then the fly-off. The hold is now a VELOCITY servo: follow the target point's own velocity (the hand's
// motion AND its turn about an off-centre grip) plus a gentle pull of the error over tau, and each frame take away only part (gain)
// of the gap to that velocity, measured on the engine's own body velocity. Simulated: stable with 2 frames of delay at a 1.5x mass
// error and 1 frame at 2.5x (the old one rang at 1 frame, 1x). Should the engine's delay be worse, the ringing guard backs the gain
// off: the push reversing 4 times inside 15 frames while the prop is 3+ cm off.
struct HoldCfg {
    float tau = 0.15f;        // s - the error's pull: x / tau
    float gain = 0.30f;       // the share of the velocity gap taken away per frame
    float gainMin = 0.12f;
    float vCorrMax = 3.0f;    // m/s - the pull's cap (a snag is not yanked back at 10 m/s)
    float accCap = 300.0f;    // m/s^2 per kg (HIGGS's motor: 2300 N, below)
    float forceCap = 2300.0f; // N
};
struct HoldState {
    float gain = 0.0f;        // 0 = not started: the cfg's
    float prevDv[3] = {};
    bool  have = false;
    int   flips = 0, sinceFlip = 0;
    unsigned backoffs = 0;
    float peakErr = 0.0f, peakRel = 0.0f;   // m, m/s (the prop against the target point) - for the log
};
struct HoldOut {
    float f[3] = {};
    float err = 0.0f;         // m
    bool backedOff = false;
};
// x = target - COM; vTgt the target point's velocity; vBody the body's; share 1 (one hand) or 0.5 (each of two hands on it).
// The force carries the share of the weight (y up).
inline HoldOut HoldStep(HoldState& s, const HoldCfg& c, const float x[3], const float vTgt[3], const float vBody[3], float mass, float dt,
                        float share)
{
    HoldOut o;
    if (s.gain <= 0.0f) { s.gain = c.gain; }
    if (!(dt > 0.0f) || !(mass > 0.0f)) { return o; }
    o.err = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    float corr[3];
    const float cl = o.err / c.tau, k = cl > c.vCorrMax ? c.vCorrMax / cl : 1.0f;
    for (int i = 0; i < 3; ++i) { corr[i] = x[i] / c.tau * k; }
    float dv[3], rel = 0.0f;
    for (int i = 0; i < 3; ++i) {
        dv[i] = s.gain * (vTgt[i] + corr[i] - vBody[i]);
        rel += (vBody[i] - vTgt[i]) * (vBody[i] - vTgt[i]);
    }
    rel = std::sqrt(rel);
    if (o.err > s.peakErr) { s.peakErr = o.err; }
    if (rel > s.peakRel) { s.peakRel = rel; }
    // the ringing guard
    const float dl = std::sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
    const float pl = std::sqrt(s.prevDv[0] * s.prevDv[0] + s.prevDv[1] * s.prevDv[1] + s.prevDv[2] * s.prevDv[2]);
    if (s.have && dl > 1e-4f && pl > 1e-4f && o.err > 0.03f &&
        (dv[0] * s.prevDv[0] + dv[1] * s.prevDv[1] + dv[2] * s.prevDv[2]) < -0.5f * dl * pl) {
        ++s.flips;
        s.sinceFlip = 0;
    } else if (++s.sinceFlip > 15) {
        s.flips = 0;
    }
    if (s.flips >= 4) {
        s.gain = std::fmax(c.gainMin, s.gain * 0.6f);
        s.flips = 0;
        ++s.backoffs;
        o.backedOff = true;
    }
    for (int i = 0; i < 3; ++i) { s.prevDv[i] = dv[i]; }
    s.have = true;
    float a[3] = { dv[0] / dt, dv[1] / dt + 9.81f, dv[2] / dt };
    const float al = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    const float acap = std::fmin(c.accCap, c.forceCap / mass);
    if (al > acap) { for (float& v : a) { v *= acap / al; } }
    for (int i = 0; i < 3; ++i) { o.f[i] = share * mass * a[i]; }
    return o;
}

}  // namespace physworld
