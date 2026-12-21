// Gravity gloves (pickups only) - spec docs/superpowers/specs/2026-12-21-gravity-gloves-design.md §5, plan
// docs/superpowers/plans/2026-12-21-gravity-gloves.md Task 6. The decision only: no OpenXR, no Windows, no logging, no game access, so
// src_beta/src/tests/gravglove_logic_test.cpp compiles it alone. gravglove.cpp reads the inputs, lights / restores the skin, buzzes, and
// hands the item to lidhand's take; lidhand flies it (its placement blend) and holds it.
//
// Per hand: Idle -> Target (an open, steady, free hand's palm ray picks an item) -> Locked (squeeze) -> Flight (a pull toward the head)
// -> Done; Cancel from Locked / Flight. Done / Cancel last one Step, then Idle (which needs the hand OPEN again to target).
#pragma once

#include "meleethrow_logic.h"   // mthrow::kGripPress 0.5 / kGripRelease 0.4 - the grip's hysteresis, shared

#include <cmath>

namespace dlvr {
namespace gglove {

struct Params {
    float  maxAngleDeg;    // a candidate within this angle of the palm ray can be the target
    float  maxHandSpeed;   // m/s - the hand must be slower than this to target (a swing / reach never lights anything)
    float  pullSpeed;      // m/s toward the head - the pull that starts the flight
    double pullWindowMs;   // the pull counts its peak over this window
    double flightMs;       // the flight's length
    float  enemyM;         // an enemy nearer than this: no lock, no flight
    // GG1's refinement (trace 20261221_1440; Jay: "the gaze for it also felt very limited")
    float  stayAngleDeg;   // a lit item stays lit out to this angle off the aim
    float  switchDeg;      // another item takes over from the lit one only when this much nearer the aim
    float  reachWeight;    // how much of the aim is the eye -> hand line (0 = the palm alone)
};

// The angle between two unit vectors, degrees (clamped - never NaN).
inline float AngleDeg(const float a[3], const float b[3])
{
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    return std::acos(d > 1.0f ? 1.0f : (d < -1.0f ? -1.0f : d)) * 57.29578f;
}

// THE AIM (trace 20261221_1440): the palm-out ray blended with the line from the eye through the hand (where the hand reaches), so a hand
// reaching low aims at the floor ahead, not at the feet. The line counts in proportion to how much the palm already faces along it - a
// palm square to it, or facing the player, aims with the palm alone. eye == nullptr (no view) or a hand at the eye -> the palm alone.
// palm = unit vector; out = unit vector.
inline void AimDir(const float palm[3], const float hand[3], const float* eye, float weight, float out[3])
{
    out[0] = palm[0]; out[1] = palm[1]; out[2] = palm[2];
    if (!eye || !(weight > 0.0f)) { return; }
    float r[3] = { hand[0] - eye[0], hand[1] - eye[1], hand[2] - eye[2] };
    const float rl = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (!(rl > 1e-3f)) { return; }
    for (float& v : r) { v /= rl; }
    const float c = palm[0] * r[0] + palm[1] * r[1] + palm[2] * r[2];
    if (!(c > 0.0f)) { return; }
    const float w = (weight > 1.0f ? 1.0f : weight) * c;
    float a[3] = { (1.0f - w) * palm[0] + w * r[0], (1.0f - w) * palm[1] + w * r[1], (1.0f - w) * palm[2] + w * r[2] };
    const float al = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (!(al > 1e-4f)) { return; }
    out[0] = a[0] / al; out[1] = a[1] / al; out[2] = a[2] / al;
}

struct Cand {
    const void* id;   // the item
    float dir[3];     // unit vector palm -> item (game world)
    float dist;       // m, palm -> item
    bool  hasHl;      // the mesh has an _hl twin of its current skin (the glow); false = the buzz only
};

// The candidate nearest the palm ray within maxAngleDeg; an equal angle -> the nearer. -1 = none.
inline int PickBest(const float palmDir[3], const Cand* c, int n, float maxAngleDeg)
{
    const float cosMax = std::cos(maxAngleDeg * 0.017453292f);
    int best = -1;
    float bestDot = -2.0f, bestDist = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float d = palmDir[0] * c[i].dir[0] + palmDir[1] * c[i].dir[1] + palmDir[2] * c[i].dir[2];
        if (!(d >= cosMax)) { continue; }
        const bool tie = std::fabs(d - bestDot) <= 1e-6f;
        if (best < 0 || (d > bestDot && !tie) || (tie && c[i].dist < bestDist)) {
            best = i;
            bestDot = d;
            bestDist = c[i].dist;
        }
    }
    return best;
}

// THE POINTER IN GAME WORLD (trace 20261221_1455; Jay: "aim with the controller like the menu laser"). The rig publishes the grip's game-world
// rotation cWorld = Ry(bodyYaw) x quat(grip) (boneblend.cpp, row-major [3*r+c]); R = cWorld x quat(gripQ)^T recovers that yaw, which is then
// applied to the pointer's forward (-Z of aimQ, the same tracking space). Only the yaw is kept (atan2 of R's Y-rotation terms), so a few ms
// between the rig's grip sample and ours cannot tilt the ray. q = (x, y, z, w). False when R holds no usable yaw.
inline bool PointerWorld(const float cWorld[9], const float gripQ[4], const float aimQ[4], float out[3])
{
    const auto mat = [](const float q[4], float m[9]) {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
        m[3] = 2 * (x * y + z * w);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
        m[6] = 2 * (x * z - y * w);     m[7] = 2 * (y * z + x * w);     m[8] = 1 - 2 * (x * x + y * y);
    };
    float g[9], a[9];
    mat(gripQ, g);
    mat(aimQ, a);
    // R = cWorld x g^T: R[r][c] = sum_k cWorld[r][k] * g[c][k]
    float R[9];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            R[3 * r + c] = cWorld[3 * r] * g[3 * c] + cWorld[3 * r + 1] * g[3 * c + 1] + cWorld[3 * r + 2] * g[3 * c + 2];
        }
    }
    // Ry = { c 0 s ; 0 1 0 ; -s 0 c }: s from R[0][2] - R[2][0], c from R[0][0] + R[2][2]
    const float sy = R[2] - R[6], cy = R[0] + R[8];
    const float l = std::sqrt(sy * sy + cy * cy);
    if (!(l > 1e-3f)) { return false; }
    const float s = sy / l, c = cy / l;
    const float f[3] = { -a[2], -a[5], -a[8] };
    out[0] = c * f[0] + s * f[2];
    out[1] = f[1];
    out[2] = -s * f[0] + c * f[2];
    const float ol = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (!(ol > 1e-4f)) { return false; }
    for (int i = 0; i < 3; ++i) { out[i] /= ol; }
    return true;
}

// The pick that keeps what is lit (trace 20261221_1440): `cur` (the lit item, nullptr = none) stays while it is listed within stayAngleDeg
// of the aim, unless another within maxAngleDeg is at least switchDeg nearer; otherwise PickBest. -1 = none.
inline int PickHeld(const float aim[3], const Cand* c, int n, const void* cur, float maxAngleDeg, float stayAngleDeg, float switchDeg)
{
    const int b = PickBest(aim, c, n, maxAngleDeg);
    if (!cur) { return b; }
    int k = -1;
    for (int i = 0; i < n && k < 0; ++i) {
        if (c[i].id == cur) { k = i; }
    }
    if (k < 0) { return b; }
    const float ak = AngleDeg(aim, c[k].dir);
    if (!(ak <= stayAngleDeg)) { return b; }
    if (b >= 0 && b != k && AngleDeg(aim, c[b].dir) + switchDeg <= ak) { return b; }
    return k;
}

enum class State { Idle, Target, Locked, Flight, Done, Cancel };

struct In {
    double      tMs;                // monotonic ms
    float       grip;               // the raw squeeze 0..1 (hysteresis inside: press >= kGripPress, open < kGripRelease)
    float       handSpeed;          // m/s, the hand's speed (targeting needs it below maxHandSpeed)
    float       speedTowardHead;    // m/s, the hand's velocity along hand -> head (+ = toward)
    bool        handFree;           // spec §7 item 6: no weapon / carry / lid / other owner on this hand
    bool        climbOwns;          // ClimbOwnsArms()
    bool        inReachTake;        // the in-reach take owns this hand's squeeze (lidhand's zone)
    bool        targetAlive;        // the shown / locked item still exists and is still in the set
    const void* pickId;             // the palm ray's pick this tick (nullptr = none)
    float       enemyM;             // the nearest enemy, m (infinity = none / not read)
    bool        otherHandOwnsPick;  // the other hand already shows / locks / flies pickId
    bool        takeFromOther = false;   // this squeeze takes pickId from the other hand, which only showed it (trace 20261221_1437)
};

struct Out {
    State       s = State::Idle;
    const void* target = nullptr;   // the item lit / locked / flying (nullptr = none) - the glue lights exactly this one
    bool        changedTarget = false;
    bool        lockedNow = false;
    bool        startFlight = false;
    float       flightT = 0.0f;     // 0..1 during Flight (1 at Done)
    bool        cancel = false;
};

class Machine {
public:
    Out Step(const Params& p, const In& in)
    {
        Out o;
        if (s_ == State::Done || s_ == State::Cancel) {
            s_ = State::Idle;
            target_ = nullptr;
            o.changedTarget = true;
        }
        const bool open = in.grip < mthrow::kGripRelease;
        const bool pressed = in.grip >= mthrow::kGripPress;
        const bool enemyNear = in.enemyM < p.enemyM;
        switch (s_) {
        case State::Idle:
        case State::Target: {
            const bool ownerFree = in.handFree && !in.climbOwns && !in.inReachTake;
            // a squeeze toward the item the OTHER hand only shows: lock it straight away (the glue already dropped it from that hand)
            if (pressed && in.takeFromOther && ownerFree && in.pickId && in.targetAlive && !enemyNear) {
                if (in.pickId != target_) { o.changedTarget = true; }
                target_ = in.pickId;
                s_ = State::Locked;
                o.lockedNow = true;
                peakN_ = 0;
                break;
            }
            if (s_ == State::Target && pressed) {
                // the squeeze: lock what is lit - unless another owner took the hand, or an enemy is near (the squeeze is spent)
                if (ownerFree && in.targetAlive && !enemyNear) {
                    s_ = State::Locked;
                    o.lockedNow = true;
                    peakN_ = 0;
                } else {
                    s_ = State::Idle;
                    target_ = nullptr;
                    o.changedTarget = true;
                }
                break;
            }
            // a NEW item needs a steady hand; the one already lit survives a moving hand (trace 20261221_1440)
            const bool steady = in.handSpeed < p.maxHandSpeed || (s_ == State::Target && in.pickId == target_);
            const bool canTarget = ownerFree && steady && in.pickId && !in.otherHandOwnsPick && in.targetAlive;
            if (s_ == State::Target && !open && !pressed && in.targetAlive && ownerFree) {
                break;   // the grip between release and press: hold what is lit
            }
            if (open && canTarget) {
                if (in.pickId != target_) {
                    target_ = in.pickId;
                    o.changedTarget = true;
                }
                s_ = State::Target;
            } else {
                if (target_) { o.changedTarget = true; }
                target_ = nullptr;
                s_ = State::Idle;
            }
            break;
        }
        case State::Locked: {
            if (open || !in.targetAlive || in.climbOwns || !in.handFree) {
                s_ = State::Cancel;
                o.cancel = true;
                break;
            }
            Push(in.tMs, in.speedTowardHead, p.pullWindowMs);
            if (Peak() >= p.pullSpeed && !enemyNear) {
                s_ = State::Flight;
                o.startFlight = true;
                t0_ = in.tMs;
            }
            break;
        }
        case State::Flight: {
            if (open || !in.targetAlive) {
                s_ = State::Cancel;
                o.cancel = true;
                break;
            }
            const double u = p.flightMs > 0.0 ? (in.tMs - t0_) / p.flightMs : 1.0;
            if (u >= 1.0) {
                s_ = State::Done;
                o.flightT = 1.0f;
            } else {
                o.flightT = static_cast<float>(u < 0.0 ? 0.0 : u);
            }
            break;
        }
        default:
            break;
        }
        o.s = s_;
        o.target = target_;
        return o;
    }
    State state() const { return s_; }
    const void* target() const { return target_; }
    // the other hand took what this one showed (trace 20261221_1437): back to Idle, nothing shown. The glue calls it only in Target.
    void Drop() { s_ = State::Idle; target_ = nullptr; }

private:
    static constexpr int kRing = 32;   // >= 150 ms of frames up to 200 Hz
    void Push(double t, float v, double windowMs)
    {
        // drop samples older than the window, then add this one (the oldest falls off a full ring)
        int keep = 0;
        for (int i = 0; i < peakN_; ++i) {
            if (t - ringT_[i] <= windowMs) { ringT_[keep] = ringT_[i]; ringV_[keep] = ringV_[i]; ++keep; }
        }
        peakN_ = keep;
        if (peakN_ == kRing) {
            for (int i = 1; i < kRing; ++i) { ringT_[i - 1] = ringT_[i]; ringV_[i - 1] = ringV_[i]; }
            --peakN_;
        }
        ringT_[peakN_] = t;
        ringV_[peakN_] = v;
        ++peakN_;
    }
    float Peak() const
    {
        float m = -1.0e30f;
        for (int i = 0; i < peakN_; ++i) { if (ringV_[i] > m) { m = ringV_[i]; } }
        return m;
    }

    State       s_ = State::Idle;
    const void* target_ = nullptr;
    double      t0_ = 0.0;
    double      ringT_[kRing] = {};
    float       ringV_[kRing] = {};
    int         peakN_ = 0;
};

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
