// headwear_logic.h - N3 / K4: an open thing goes over a head, a ring onto the shoulders (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 10). Pure;
// headwear.cpp follows the head with our joint, tests/headwear_logic_test.cpp runs this. The openings are PROPS': shape_props.inc kShapeOpenings (N5: the
// widest round thing that goes in between the boxes), kShapeRings; container_props.inc for a container that has no boxes of its own.
#pragma once
#include <cmath>

#include "physhold_logic.h"
#include "playerbody_logic.h"
#include "propopen_logic.h"

namespace headwear {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len; using heavy::Norm;
using hold::Q; using hold::Rot; using hold::Conj; using hold::MulQ;

constexpr float kMaxOpenM = 0.45f;       // wider than this it hangs on no head
constexpr float kMaxKg = 25.0f;
constexpr float kShoulderM = 0.22f;      // the middle of the head -> the shoulders
constexpr float kNeckM = 0.17f;          // ... -> the middle of a tyre that lies on them
constexpr float kFaceCos = 0.64f, kFaceLoseCos = 0.42f;   // 50 degrees to begin, 65 to stay
constexpr float kAheadM = 0.60f;         // this far before the opening the head is let through already: the body's capsule is wider than the head
constexpr float kTiltRad = 0.20f;        // worn as crooked as it was put on, up to 11 degrees
constexpr float kEaseS = 0.25f;

// One opening. c, axis in the mesh's frame or the world; axis points OUT of the mouth. A ring is open both ways.
struct Opening { V3 c, axis; float r = 0.0f, depth = 0.0f; bool ring = false; };
// Nothing hangs across it: a ball as wide as a narrow head goes from well outside to the rim and meets no box (basket_d's handle arches over its middle).
inline bool WayIn(const char* mesh, const Opening& o)
{
    popen::Box b[popen::kMaxBoxes];
    const popen::Container* c = nullptr;
    const int n = popen::Fit(mesh, 0.0f, b, &c);
    for (float t = 0.60f; t > -0.01f; t -= 0.02f) {
        const V3 p = Add(o.c, Mul(o.axis, t));
        if (popen::OutOf(b, n, p) < 0.08f) { return false; }
    }
    return true;
}
inline int OpeningsOf(const char* mesh, Opening* out, int cap)
{
    int n = 0;
    bool told = false;
    for (const popen::ShapeOpening& s : popen::kShapeOpenings) {
        if (popen::Cmp(s.mesh, mesh) != 0) { continue; }
        told = true;
        Opening o;
        o.c = { s.c[0], s.c[1], s.c[2] };
        o.axis = Norm({ s.axis[0], s.axis[1], s.axis[2] });
        o.r = 0.5f * s.passM;
        o.depth = s.depthM;
        if (n < cap && !s.through && o.r <= kMaxOpenM && o.depth > 0.10f && WayIn(mesh, o)) { out[n++] = o; }   // a ring: below
    }
    const popen::Container* c = told ? nullptr : popen::Find(mesh);
    if (c && popen::Opens(*c) && n < cap) {
        const V3 rim = { c->rim[0], c->rim[1], c->rim[2] }, fl = { c->floor[0], c->floor[1], c->floor[2] };
        Opening o;
        o.c = rim;
        o.axis = Norm(Sub(rim, fl));
        o.r = std::fmin(c->rimHalfX, c->rimHalfZ) - std::fmin(std::fmax(c->wallM, 0.0f), 0.04f);
        o.depth = Len(Sub(rim, fl));
        if (o.r > 0.0f && o.r <= kMaxOpenM && o.depth > 0.10f) { out[n++] = o; }
    }
    for (const popen::ShapeRing& s : popen::kShapeRings) {
        if (n >= cap || popen::Cmp(s.mesh, mesh) != 0 || s.freeM[0] < 1.0f || s.freeM[1] < 1.0f) { continue; }   // a ring on a heap goes over nobody
        out[n++] = { { s.c[0], s.c[1], s.c[2] }, Norm({ s.axis[0], s.axis[1], s.axis[2] }), s.radius, s.halfM, true };
    }
    return n;
}
inline Opening InWorld(const Opening& o, const float W[12])
{
    Opening w = o;
    w.c = { W[0] * o.c.x + W[1] * o.c.y + W[2] * o.c.z + W[3], W[4] * o.c.x + W[5] * o.c.y + W[6] * o.c.z + W[7], W[8] * o.c.x + W[9] * o.c.y + W[10] * o.c.z + W[11] };
    w.axis = Norm({ W[0] * o.axis.x + W[1] * o.axis.y + W[2] * o.axis.z, W[4] * o.axis.x + W[5] * o.axis.y + W[6] * o.axis.z, W[8] * o.axis.x + W[9] * o.axis.y + W[10] * o.axis.z });
    return w;
}

struct Head { V3 c, up; float r = 0.10f, top = 0.13f; };   // world: its middle, its way up, half its width, middle -> crown
// The head out of its skin box: c, half in the bone's frame (metres), R the bone's turn (row-major), at its origin.
inline Head HeadOf(V3 at, const float R[9], V3 c, V3 half)
{
    const auto turn = [&](V3 v) { return V3{ R[0] * v.x + R[1] * v.y + R[2] * v.z, R[3] * v.x + R[4] * v.y + R[5] * v.z, R[6] * v.x + R[7] * v.y + R[8] * v.z }; };
    Head h;
    const V3 off = turn(c);
    h.c = Add(at, off);
    h.up = Len(off) > 0.03f ? Norm(off) : V3{ 0.0f, 1.0f, 0.0f };   // the bone starts at the neck's end
    const V3 e[3] = { turn({ 1.0f, 0.0f, 0.0f }), turn({ 0.0f, 1.0f, 0.0f }), turn({ 0.0f, 0.0f, 1.0f }) };
    const float l[3] = { half.x, half.y, half.z };
    int tall = 0;
    for (int k = 1; k < 3; ++k) { if (std::fabs(Dot(e[k], h.up)) > std::fabs(Dot(e[tall], h.up))) { tall = k; } }
    h.r = std::fmax(0.08f, std::fmin(0.20f, 0.5f * (l[(tall + 1) % 3] + l[(tall + 2) % 3])));
    h.top = std::fmax(0.09f, std::fmin(0.20f, l[tall]));
    return h;
}

// How the opening stands to the head. mouth = out of the opening, down over the head. in = how far the head's middle is past the rim (a ring: past its middle).
struct Way { V3 mouth; float cos = 0.0f, in = 0.0f, side = 0.0f; };
inline Way Look(const Opening& o, const Head& h)
{
    Way w;
    w.mouth = o.ring && Dot(o.axis, h.up) > 0.0f ? Mul(o.axis, -1.0f) : o.axis;
    w.cos = -Dot(w.mouth, h.up);
    const V3 d = Sub(h.c, o.c);
    w.in = -Dot(d, w.mouth);
    w.side = Len(Add(d, Mul(w.mouth, w.in)));
    return w;
}
inline bool Larger(const Opening& o, const Head& h) { return o.r > h.r + 0.01f; }
// Is nothing of this body to stop the thing? was = it was let through already.
inline bool Lets(const Opening& o, const Head& h, const Way& w, bool was)
{
    const float more = was ? 0.10f : 0.0f;
    return Larger(o, h) && w.cos > (was ? kFaceLoseCos : kFaceCos) && w.side < o.r + more && w.in > -kAheadM - more && w.in < (o.ring ? 0.60f : o.depth) + more;
}
// Let go of now, does it stay on?
inline bool On(const Opening& o, const Head& h, const Way& w)
{
    return Larger(o, h) && w.cos > kFaceLoseCos && w.side < o.r && (o.ring ? w.in > -0.02f && w.in < 0.50f : w.in > 0.03f && w.in < o.depth + 0.05f);
}
// Where the opening's middle rests, along the head's way up from its middle: the floor on the crown, or the rim on the shoulders; a ring lies on them.
inline float RestUp(const Opening& o, const Head& h) { return o.ring ? -kNeckM : std::fmax(h.top + 0.01f - o.depth, -kShoulderM); }
// The turn (world) that brings the mouth to kTiltRad of straight down over the head.
inline Q Straighten(const Way& w, const Head& h)
{
    const Q all = hold::Swing(w.mouth, Mul(h.up, -1.0f));
    const V3 l = hold::Log(all);
    const float a = Len(l);
    return a <= kTiltRad ? Q{} : hold::Exp(Mul(l, (a - kTiltRad) / a));
}
inline float Ease(float t) { const float u = std::fmax(0.0f, std::fmin(1.0f, t / kEaseS)); return u * u * (3.0f - 2.0f * u); }
inline Q Between(Q a, Q b, float u) { return hold::NormQ(MulQ(a, hold::Exp(Mul(hold::Log(MulQ(Conj(a), b)), u)))); }

// The player's head ball for a thing that goes over it: the walls have room, the floor still stops at the crown.
inline pbody::Cap Thin(pbody::Cap c)
{
    constexpr float kR = 0.04f;
    if (c.r > kR) { const float d = c.r - kR; (c.a.y > c.b.y ? c.a : c.b).y += d; c.r = kR; }
    return c;
}

// An object's matrix in its body's frame, and back (R = the body's inverse turn going in, its turn coming out).
inline void InFrame(const float Ri[9], const float pos[3], const float W[12], float rel[12])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            float v = 0.0f;
            for (int k = 0; k < 3; ++k) { v += Ri[3 * r + k] * (W[4 * k + c] - (c == 3 ? pos[k] : 0.0f)); }
            rel[4 * r + c] = v;
        }
    }
}
inline void OutOfFrame(const float R[9], V3 at, const float rel[12], float W[12])
{
    const float p[3] = { at.x, at.y, at.z };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) { W[4 * r + c] = R[3 * r] * rel[c] + R[3 * r + 1] * rel[4 + c] + R[3 * r + 2] * rel[8 + c] + (c == 3 ? p[r] : 0.0f); }
    }
}

// IS IT PUT there at each update, or does the joint alone carry it? Put = no lag. But the engine takes the place over only at a physics step, and what is
// drawn is written over from the body in between; when that goes wrong (test 48: 29 and 32 cm off, the reason not known), the joint does it. N6: not for good
// any more - it is tried again after a while, later each time. Put right, a thing is never further off than the head goes in two steps.
struct Placing {
    bool joint = false;                    // the joint alone, now
    int falls = 0;
    unsigned long long offMs = 0, untilMs = 0;
};
constexpr float kPutOffM = 0.15f, kPutBackM = 0.05f, kPutBackMps = 2.0f;   // back only on a calm head: at a run the change itself throws it about
constexpr unsigned long long kPutOffMs = 100, kPutAgainMs = 2000;
// off = how far it is from where it was put (or, with the joint, from its place); mps = the head's speed. 1 = the joint takes it from here, 2 = it is put there again, 0 = as before.
inline int Judge(Placing& p, float off, float mps, unsigned long long now)
{
    if (p.joint) {
        if (now < p.untilMs || off > kPutBackM || mps > kPutBackMps) { return 0; }
        p.joint = false;
        p.offMs = 0;
        return 2;
    }
    if (!(off > kPutOffM + 0.04f * mps)) { p.offMs = 0; return 0; }
    if (!p.offMs) { p.offMs = now; }
    if (now - p.offMs < kPutOffMs) { return 0; }
    p.joint = true;
    p.offMs = 0;
    p.untilMs = now + (kPutAgainMs << (p.falls < 4 ? p.falls : 4));
    ++p.falls;
    return 1;
}

// What holds it there: enough for a run and a turn of the head, little against a hand or a wall.
inline float HoldN(float kg) { return std::fmax(40.0f, kg * 60.0f); }
inline float HoldNm(float kg) { return std::fmax(3.0f, std::fmin(25.0f, kg * 4.0f)); }
constexpr float kHz = 20.0f, kTurnHz = 14.0f;   // stiffer than a hand: what lags behind the own head is seen
constexpr float kOffM = 0.20f;
constexpr unsigned long long kOffMs = 250;
// far from its place for kOffMs: knocked off
inline bool Lost(unsigned long long& since, float gap, unsigned long long now)
{
    if (!(gap > kOffM)) { since = 0; return false; }
    if (!since) { since = now; }
    return now - since >= kOffMs;
}

}  // namespace headwear
