// physhold_logic.h - the rules of G1 (safe hands) and G2 (one hold for every prop). No engine, no Windows: physjoint.cpp runs Rows() inside the
// engine's solver, physhold.cpp feeds it, tests/physhold_logic_test.cpp runs the same code in a small rigid body simulation.
//
// WHY THE OLD HOLDS SHOOK (read in engine_x64_rwdi.dll, 2026-12-15): the physics steps at a FIXED 50 Hz (the solver's fps is a constant) while our
// update runs with the headset, 72-120 Hz. Forces ADD UP until the next step. Both old holds worked out "the force that closes the gap in one
// of OUR updates" and gave it every update: one step then got it once, twice or three times, and held it for 20 ms instead of 11. In the
// simulation (the test) that alone is survived; with the prop's pose read ONE STEP LATE as well, the light hold rings by 0.2-0.5 m at 90-120 Hz,
// which is what test 41's log shows. That the game's reading is a step late is not measured, only likely (the engine draws between two steps).
// THE HOLD NOW is a joint of ours in the engine's own solver: six rows, asked for at every step, whatever our frame rate is.
//  - rows 1-3: the held point goes to the hand; rows 4-6: the prop turns with the hand. World axes.
//  - each row is a damped spring solved IMPLICITLY (Catto, "Soft Constraints"): with k = m w^2 and c = 2 z m w, against the mass the prop
//    really shows along that row, it cannot overshoot more than a damped spring does, at any frame rate, mass or stiffness.
//  - each row has a force limit: what one hand can do. The spring's share is capped at it; the damping has a little more (kDampRoom), so a prop
//    too heavy to follow hangs and is still damped.
#pragma once
#include <cmath>
#include <cstdint>
#include "heavyprop_logic.h"   // heavy::V3 and its small algebra, Shape

namespace hold {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
using heavy::Finite;

struct Q { float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f; };
inline Q MulQ(Q a, Q b)
{
    return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
inline Q Conj(Q a) { return { -a.x, -a.y, -a.z, a.w }; }
inline Q NormQ(Q a)
{
    const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w);
    return l > 1e-6f ? Q{ a.x / l, a.y / l, a.z / l, a.w / l } : Q{};
}
inline V3 Rot(Q q, V3 v)
{
    const V3 u = { q.x, q.y, q.z };
    const V3 t = Mul(Cross(u, v), 2.0f);
    return Add(Add(v, Mul(t, q.w)), Cross(u, t));
}
// a rotation as one vector (axis x angle, the short way round) and back
inline V3 Log(Q q)
{
    q = NormQ(q);
    if (q.w < 0.0f) { q = { -q.x, -q.y, -q.z, -q.w }; }
    const V3 u = { q.x, q.y, q.z };
    const float s = Len(u);
    return s < 1e-6f ? Mul(u, 2.0f) : Mul(u, 2.0f * std::atan2(s, q.w) / s);
}
inline Q Exp(V3 r)
{
    const float a = Len(r);
    if (a < 1e-6f) { return NormQ({ 0.5f * r.x, 0.5f * r.y, 0.5f * r.z, 1.0f }); }
    const V3 u = Mul(r, std::sin(0.5f * a) / a);
    return { u.x, u.y, u.z, std::cos(0.5f * a) };
}
// the shortest turn that takes direction a to direction b (both unit length)
inline Q Swing(V3 a, V3 b)
{
    const float d = Dot(a, b);
    if (d < -0.9999f) { const V3 p = std::fabs(a.x) < 0.8f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 }; return Exp(Mul(Norm(Cross(a, p)), 3.14159265f)); }
    const V3 c = Cross(a, b);
    return NormQ({ c.x, c.y, c.z, 1.0f + d });
}
// from a rotation matrix (row-major 3x3, columns = the axes)
inline Q FromR(const float m[9])
{
    const float t = m[0] + m[4] + m[8];
    Q q;
    if (t > 0.0f) { const float s = 2.0f * std::sqrt(t + 1.0f); q = { (m[7] - m[5]) / s, (m[2] - m[6]) / s, (m[3] - m[1]) / s, 0.25f * s }; }
    else if (m[0] > m[4] && m[0] > m[8]) { const float s = 2.0f * std::sqrt(1.0f + m[0] - m[4] - m[8]); q = { 0.25f * s, (m[1] + m[3]) / s, (m[2] + m[6]) / s, (m[7] - m[5]) / s }; }
    else if (m[4] > m[8]) { const float s = 2.0f * std::sqrt(1.0f + m[4] - m[0] - m[8]); q = { (m[1] + m[3]) / s, 0.25f * s, (m[5] + m[7]) / s, (m[2] - m[6]) / s }; }
    else { const float s = 2.0f * std::sqrt(1.0f + m[8] - m[0] - m[4]); q = { (m[2] + m[6]) / s, (m[5] + m[7]) / s, 0.25f * s, (m[3] - m[1]) / s }; }
    return NormQ(q);
}
inline void ToR(Q q, float m[9])
{
    const V3 c[3] = { Rot(q, { 1, 0, 0 }), Rot(q, { 0, 1, 0 }), Rot(q, { 0, 0, 1 }) };
    for (int k = 0; k < 3; ++k) { m[k] = c[k].x; m[3 + k] = c[k].y; m[6 + k] = c[k].z; }
}

// ---- G2: the hold's rows ----
constexpr float kTwoPi = 6.2831853f;
constexpr float kDampRoom = 1.25f, kTurnRoom = 2.0f;   // a hanging prop swings about the hand: the grip stops that harder than it holds
constexpr float kHangHz = 1.0f;
// K2: with two hands the two held places already turn the prop with the line between them. What is left is the turn ABOUT that line: one joint asks for it.
enum class Turns { Full, About, None };
// K3: a place where the player's body meets the prop. local = the prop's point (body frame), at = the player's skin there, out = the way off the player.
struct Touch { V3 local, at, out; };
constexpr int kTouches = 6;
struct Drive {              // what one hand asks for (physhold.cpp, every update)
    bool  on = false;
    V3    local;            // the held point in the body's frame
    V3    at, vel;          // where it should be (the palm) and how fast that moves, world
    Q     turn;             // how the body should be turned, world
    V3    spin;             // ... and how fast that turns
    float forceN = 420.0f, torqueNm = 25.0f;
    float hz = 10.0f, turnHz = 8.0f, zeta = 1.2f;
    bool  noLift = false;   // push / tip only: never pulls up
    float upN = 0.0f;       // R5: > 0: it lifts and presses down with this much at most (a walking hand bobs)
    Turns turns = Turns::Full;
    V3    axis;             // Turns::About: the line between the held places, body frame, unit
    bool  backstop = false; // K3: no hand at all - the player's body: touch[] only push the prop off, vel = how fast the body moves, forceN = at most
    int   nTouch = 0;
    Touch touch[kTouches];
};
struct Body {               // the engine's body at this step
    V3    pos;
    Q     q;
    V3    v, w;
    float mass = 0.0f;
    float invI[9] = {};     // body frame, row-major
};
struct Row { V3 l, a; float c = 0.0f, cfm = 0.0f, lo = 0.0f, hi = 0.0f; };   // l.v + a.w = c - cfm * force, lo <= force <= hi
inline V3 InvI(const Body& b, V3 t)
{
    const V3 u = Rot(Conj(b.q), t);
    return Rot(b.q, { b.invI[0] * u.x + b.invI[1] * u.y + b.invI[2] * u.z, b.invI[3] * u.x + b.invI[4] * u.y + b.invI[5] * u.z,
                      b.invI[6] * u.x + b.invI[7] * u.y + b.invI[8] * u.z });
}
inline float Axis(V3 v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }
// One row of a damped spring: err to go, want = the target's own speed, m = the mass (or inertia) this row feels.
inline void Soft(Row& r, float err, float want, float m, float hz, float zeta, float limit, float room, float h)
{
    const float w = kTwoPi * hz, k = m * w * w, c = 2.0f * zeta * m * w;
    const float pull = k * err;
    if (std::fabs(pull) <= limit) { r.cfm = 1.0f / (h * k + c); r.c = want + pull * r.cfm; }
    else {   // the spring at its limit: a steady pull, damped for the slow swing that is left (kHangHz) - the full damping would be treacle
        r.cfm = 1.0f / std::fmax(2.0f * m * kTwoPi * kHangHz, c * limit / std::fabs(pull));
        r.c = want + (pull > 0.0f ? limit : -limit) * r.cfm;
    }
    r.lo = -room * limit;
    r.hi = room * limit;
}
inline void NoRows(Row out[6])
{
    for (int k = 0; k < 6; ++k) {
        out[k] = Row{};
        const V3 e = { k % 3 == 0 ? 1.0f : 0.0f, k % 3 == 1 ? 1.0f : 0.0f, k % 3 == 2 ? 1.0f : 0.0f };
        if (k < 3) { out[k].l = e; } else { out[k].a = e; }
        out[k].cfm = 1.0f;
    }
}
// K3: the player's body against the prop: one row per touch, it only pushes. A gap that is still open may close in this step, not more; what is already
// inside comes out no faster than kOutOfBodyMps.
constexpr float kOutOfBodyMps = 1.0f, kTouchHz = 20.0f;
inline bool TouchRows(const Drive& d, const Body& b, float h, Row out[6])
{
    if (!Finite(d.vel) || !(d.forceN > 0.0f)) { return false; }
    for (int k = 0; k < d.nTouch && k < kTouches; ++k) {
        const Touch& t = d.touch[k];
        const V3 r = Rot(b.q, t.local);
        Row o;
        o.l = t.out;
        o.a = Cross(r, t.out);
        const float gap = Dot(Sub(Add(b.pos, r), t.at), t.out), im = 1.0f / b.mass + Dot(o.a, InvI(b, o.a)), want = Dot(d.vel, t.out);
        if (!std::isfinite(gap) || !(im > 0.0f) || !std::isfinite(im) || std::fabs(Len(t.out) - 1.0f) > 0.01f) { continue; }
        Soft(o, std::fmax(0.0f, -gap), want, 1.0f / im, kTouchHz, 1.0f, d.forceN, 1.0f, h);
        o.c = gap > 0.0f ? want - gap / h : std::fmin(o.c, want + kOutOfBodyMps);
        o.lo = 0.0f;
        out[k] = o;
    }
    return true;
}
// The six rows at this step. h = the step (s). Anything not finite = rows that do nothing.
inline bool Rows(const Drive& d, const Body& b, float h, Row out[6])
{
    NoRows(out);
    if (d.backstop) { return d.on && h > 1e-4f && b.mass > 0.01f && Finite(b.pos) && TouchRows(d, b, h, out); }
    const V3 r = Rot(b.q, d.local);
    const V3 err = Sub(d.at, Add(b.pos, r)), turn = Log(MulQ(d.turn, Conj(b.q)));
    if (!d.on || !(h > 1e-4f) || !(b.mass > 0.01f) || !Finite(err) || !Finite(turn) || !Finite(d.vel) || !Finite(d.spin)) { return false; }
    Row o[6];
    for (int k = 0; k < 6; ++k) { o[k] = out[k]; }
    for (int k = 0; k < 3; ++k) {
        const V3 e = o[k].l;
        o[k].a = Cross(r, e);
        const float im = 1.0f / b.mass + Dot(o[k].a, InvI(b, o[k].a));
        const float ii = Dot(e, InvI(b, e));
        if (!(im > 0.0f) || !std::isfinite(im) || !(ii > 1e-6f) || !std::isfinite(ii)) { return false; }
        Soft(o[k], Axis(err, k), Axis(d.vel, k), 1.0f / im, d.hz, d.zeta, d.forceN, kDampRoom, h);
        Soft(o[3 + k], Axis(turn, k), Axis(d.spin, k), 1.0f / ii, d.turnHz, d.zeta, d.torqueNm, kTurnRoom, h);
    }
    if (d.turns != Turns::Full) {
        Row one;
        one.a = Rot(b.q, d.axis);
        const float ii = Dot(one.a, InvI(b, one.a));
        if (d.turns == Turns::About && std::fabs(Len(one.a) - 1.0f) < 0.01f && ii > 1e-6f && std::isfinite(ii)) {
            Soft(one, Dot(turn, one.a), Dot(d.spin, one.a), 1.0f / ii, d.turnHz, d.zeta, d.torqueNm, kTurnRoom, h);
            o[3] = one;
        } else { o[3] = out[3]; }
        o[4] = out[4];
        o[5] = out[5];
    }
    if (d.upN > 0.0f) { o[1].hi = std::fmin(o[1].hi, d.upN); o[1].lo = std::fmax(o[1].lo, -d.upN); }
    if (d.noLift) { o[1].hi = 0.0f; }
    for (int k = 0; k < 6; ++k) { out[k] = o[k]; }
    return true;
}

// ---- G2: two hands on one prop: it turns with the line between them ----
struct TwoHands { bool on = false; V3 line; Q prop; Q hand[2]; };   // as both hands had it
constexpr float kLineMinM = 0.08f;   // palms closer than this give no line: each hand turns it as if alone
inline bool TwoHandsBegin(TwoHands& t, const V3 palm[2], Q prop, const Q hand[2])
{
    t = TwoHands{};
    const V3 l = Sub(palm[1], palm[0]);
    if (Len(l) < kLineMinM) { return false; }
    t = { true, Norm(l), prop, { hand[0], hand[1] } };
    return true;
}
// How the prop should be turned: the line's swing, and about the line the mean of both wrists.
inline Q TwoHandsTurn(const TwoHands& t, const V3 palm[2], const Q hand[2])
{
    const V3 l = Sub(palm[1], palm[0]);
    if (Len(l) < 0.5f * kLineMinM) { return t.prop; }
    const Q swing = Swing(t.line, Norm(l));
    float twist = 0.0f;
    for (int h = 0; h < 2; ++h) { twist += 0.5f * Dot(Log(MulQ(Conj(swing), MulQ(hand[h], Conj(t.hand[h])))), t.line); }
    return NormQ(MulQ(swing, MulQ(Exp(Mul(t.line, twist)), t.prop)));
}

// K2: the start moves along with the prop. Swing() from a start that is nearly opposite is all noise: a tremble of 1 mm becomes a spin.
constexpr float kRebaseCos = 0.866f;   // 30 deg
inline bool TwoHandsRebase(TwoHands& t, const V3 palm[2], Q prop, const Q hand[2])
{
    const V3 l = Sub(palm[1], palm[0]);
    if (!t.on || Len(l) < kLineMinM || Dot(t.line, Norm(l)) > kRebaseCos) { return false; }
    t = { true, Norm(l), prop, { hand[0], hand[1] } };
    return true;
}
// ---- K2: calm ----
// What two hands ask for, without their tremble: near the last asking it follows over kCalmS, further off at once. It never lags more than the far limit.
constexpr float kCalmS = 0.15f, kCalmNearM = 0.004f, kCalmFarM = 0.015f, kCalmNearRad = 0.02f, kCalmFarRad = 0.08f;
struct Calm { bool on = false; V3 mid; Q turn; };
inline float CalmShare(float off, float near_, float far_, float dt)
{
    const float u = std::fmax(0.0f, std::fmin(1.0f, (off - near_) / (far_ - near_)));
    return dt / (dt + kCalmS * (1.0f - u));
}
inline void CalmStep(Calm& c, V3 mid, Q turn, float dt)
{
    if (!c.on || !(dt > 0.0f) || !Finite(c.mid)) { c = { true, mid, turn }; return; }
    const V3 d = Sub(mid, c.mid), r = Log(MulQ(turn, Conj(c.turn)));
    c.mid = Add(c.mid, Mul(d, CalmShare(Len(d), kCalmNearM, kCalmFarM, dt)));
    c.turn = NormQ(MulQ(Exp(Mul(r, CalmShare(Len(r), kCalmNearRad, kCalmFarRad, dt))), c.turn));
}
// PX3: ONE hand. Its raw pose went straight into the drive: 2 mm of tracking noise at 90 Hz came out as 3.1 mm of shake at the held point (the speed that is
// asked for along with the place is made of the same noise). Now the hand is followed by a tracker that goes on at the speed it has seen, so a steady move is
// not late, and leans on the last pose only while the hand is near where the tracker expects it: 1.1 mm, a slow move 3-8 ms later, a quick one not at all (the test).
constexpr float kFollowS = 0.06f, kFollowNearM = 0.004f, kFollowFarM = 0.012f, kFollowNearRad = 0.02f, kFollowFarRad = 0.06f;
struct Follow { bool on = false; V3 at, vel; Q turn; V3 spin; };
inline float FollowShare(float off, float near_, float far_, float dt)
{
    const float u = std::fmax(0.0f, std::fmin(1.0f, (off - near_) / (far_ - near_)));
    return dt / (dt + kFollowS * (1.0f - u * u * (3.0f - 2.0f * u)));
}
inline void FollowStep(Follow& f, V3 at, Q turn, float dt)
{
    if (!f.on || !(dt > 0.0f) || !Finite(f.at) || !Finite(f.vel) || !Finite(f.spin)) { f = { true, at, {}, turn, {} }; return; }
    const V3 on = Add(f.at, Mul(f.vel, dt)), e = Sub(at, on);
    const Q onQ = MulQ(Exp(Mul(f.spin, dt)), f.turn);
    const V3 r = Log(MulQ(turn, Conj(onQ)));
    const float a = FollowShare(Len(e), kFollowNearM, kFollowFarM, dt), b = FollowShare(Len(r), kFollowNearRad, kFollowFarRad, dt);
    f.at = Add(on, Mul(e, a));
    f.vel = Add(f.vel, Mul(e, a * a / (2.0f - a) / dt));
    f.turn = NormQ(MulQ(Exp(Mul(r, b)), onQ));
    f.spin = Add(f.spin, Mul(r, b * b / (2.0f - b) / dt));
}
// A light prop that is caught (on a wall, the ground) is not pressed with all two hands have: 840 N against a 5 kg chair is the jitter. 0 = all the strength,
// 1 = eased. It comes back as soon as the prop is free.
constexpr float kEaseMaxKg = 12.0f, kCaughtM = 0.025f, kFreeM = 0.015f, kEaseS = 0.15f;
constexpr uint64_t kCaughtMs = 150;
struct Ease { uint64_t since = 0; float u = 0.0f; };
inline float EasedN(Ease& e, float gap, float kg, float fullN, uint64_t now, float dt)
{
    if (!(kg < kEaseMaxKg)) { e = Ease{}; return fullN; }
    if (gap > kCaughtM) { if (!e.since) { e.since = now ? now : 1; } } else if (!(gap > kFreeM)) { e.since = 0; }
    const float to = e.since && now - e.since >= kCaughtMs ? 1.0f : 0.0f, step = std::fmax(0.0f, dt) / kEaseS;
    e.u = to > e.u ? std::fmin(to, e.u + step) : std::fmax(to, e.u - step);
    const float soft = std::fmin(fullN, std::fmax(60.0f, 1.5f * 9.81f * kg));
    return fullN + (soft - fullN) * e.u;
}

// ---- G2: too far apart for too long = it slips ----
constexpr float kSlipM = 0.40f, kTornM = 0.80f;
constexpr uint64_t kSlipMs = 350;
inline bool Slips(uint64_t& since, float gap, uint64_t now)
{
    if (!std::isfinite(gap) || gap > kTornM) { return true; }
    if (gap <= kSlipM) { since = 0; return false; }
    if (!since) { since = now; }
    return now - since >= kSlipMs;
}
// ---- H1: all hands on a prop ask for ONE place ----
// Test 43: two hands 60 mm closer together than the points they held each pulled the bucket to themselves with all they had (721 and 753 N). The prop is
// asked to be where the middle of its points is in the middle of the palms, and each hand pulls its point to where THAT puts it: no two pull apart.
inline V3 OnePlace(const V3* palm, const V3* local, int n, Q turn)   // where the body's own frame goes
{
    V3 p, l;
    for (int i = 0; i < n; ++i) { p = Add(p, Mul(palm[i], 1.0f / n)); l = Add(l, Mul(local[i], 1.0f / n)); }
    return Sub(p, Rot(turn, l));
}
// A point's velocity from its positions, with the tracking noise taken off (tau 15 ms).
inline V3 Smooth(V3 was, V3 now, float dt) { const float k = dt / (dt + 0.015f); return Add(was, Mul(Sub(now, was), k)); }
// A hand that stands still asks for no speed at all: below `slow` the tracking's own tremble is all there is, by 4 x slow it is all real.
constexpr float kStillMps = 0.08f, kStillRadS = 0.25f;
inline V3 Asked(V3 v, float slow)
{
    const float u = std::fmax(0.0f, std::fmin(1.0f, (Len(v) - slow) / (3.0f * slow)));
    return Mul(v, u * u * (3.0f - 2.0f * u));
}
// The point was taken up to a hand's reach away from the palm: it comes into the hand over this long, not in one jerk.
constexpr float kReelS = 0.10f;
inline float Reel(float sinceGrip) { return sinceGrip <= 0.0f ? 1.0f : std::exp(-sinceGrip / kReelS); }

// ---- G1: the hold point is ON the object ----
// The point of the shape nearest p, all in the prop's frame: a round thing is a cylinder about its axis, anything else its box. From inside it is
// the nearest wall.
inline V3 OnShape(const float mn[3], const float mx[3], const heavy::Shape& s, V3 p)
{
    float q[3] = { p.x, p.y, p.z }, c[3], half[3];
    for (int k = 0; k < 3; ++k) { c[k] = 0.5f * (mn[k] + mx[k]); half[k] = 0.5f * (mx[k] - mn[k]); q[k] -= c[k]; }
    if (s.kind == heavy::Kind::Round && s.axis >= 0 && s.axis < 3) {
        const int a = s.axis, u = (a + 1) % 3, v = (a + 2) % 3;
        float rad = std::sqrt(q[u] * q[u] + q[v] * q[v]);
        const float H = half[a], R = s.radius;
        if (rad < 1e-5f) { q[u] = 1e-5f; q[v] = 0.0f; rad = 1e-5f; }
        float nr = std::fmin(rad, R), na = std::fmax(-H, std::fmin(H, q[a]));
        if (rad < R && std::fabs(q[a]) < H) { if (R - rad <= H - std::fabs(q[a])) { nr = R; } else { na = q[a] < 0.0f ? -H : H; } }
        q[u] *= nr / rad;
        q[v] *= nr / rad;
        q[a] = na;
    } else {
        bool in = true;
        for (int k = 0; k < 3; ++k) { if (std::fabs(q[k]) >= half[k]) { in = false; q[k] = q[k] < 0.0f ? -half[k] : half[k]; } }
        if (in) {
            int b = 0;
            for (int k = 1; k < 3; ++k) { if (half[k] - std::fabs(q[k]) < half[b] - std::fabs(q[b])) { b = k; } }
            q[b] = q[b] < 0.0f ? -half[b] : half[b];
        }
    }
    return { q[0] + c[0], q[1] + c[1], q[2] + c[2] };
}

// ---- G1: a hand that closes to grip does not strike ----
// From the squeeze leaving rest until the grip has been decided. A hand closed for longer than that is a fist, and a fist strikes.
constexpr float kOpen = 0.15f, kShut = 0.60f;
constexpr uint64_t kClosingMs = 700, kDecideMs = 300;
struct Closing { uint64_t began = 0, shut = 0; };
inline bool MayStrike(Closing& c, float squeeze, uint64_t now)
{
    if (!(squeeze >= kOpen)) { c = Closing{}; return true; }
    if (!c.began) { c.began = now; }
    if (squeeze >= kShut && !c.shut) { c.shut = now; }
    return c.shut ? now - c.shut >= kDecideMs : now - c.began >= kClosingMs;
}

// ---- G1: a held prop and the player's own body ----
// The gap between a world box and the player (an upright capsule on its feet). Negative = inside.
constexpr float kBodyR = 0.35f, kBodyTop = 1.80f, kClearM = 0.05f;
inline float GapToPlayer(V3 feet, const float mn[3], const float mx[3])
{
    const float dx = std::fmax(0.0f, std::fmax(mn[0] - feet.x, feet.x - mx[0])), dz = std::fmax(0.0f, std::fmax(mn[2] - feet.z, feet.z - mx[2]));
    const float lo = feet.y + kBodyR, hi = feet.y + kBodyTop - kBodyR;
    const float dy = std::fmax(0.0f, std::fmax(mn[1] - hi, lo - mx[1]));
    return std::sqrt(dx * dx + dy * dy + dz * dz) - kBodyR;
}
// A jump of the player's speed (m/s between two readings ~50 ms apart) worth a line.
constexpr float kJumpMps = 3.0f;

}  // namespace hold
