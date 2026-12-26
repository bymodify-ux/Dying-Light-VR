// heavyprop_logic.h - pure rules of Round C (physics combat plan): heavy world objects held by a POINT, tipped, lifted at one end,
// rolled and steered, and rolled THROUGH enemies. No engine, no Windows - unit-tested in src/tests/heavyprop_logic_test.cpp.
//
// The model (what heavyprop.cpp feeds and applies):
//  - A hand holds the object at the exact surface point it closed on (body-local). Each update a capped spring-damper pulls THAT POINT
//    toward the hand: F = k x - c (v_point - v_hand). The force is applied AT the point, so the engine's rigid body turns it into
//    torque: lift one end of a tank and it pivots on the other; push the top of a standing drum and it tips on its bottom rim; drag a
//    lying drum's rim and it spins on its axis. Nothing is scripted - the weight is the mass the engine already gives the body, the
//    limit is the hand's strength (a cap per hand). Two hands = two springs; a second player's hands are a third and fourth.
//  - The spring is not told to carry the weight: a load the hand cannot hold sags it (k x = load) until it slips past breakM.
//  - ROLL: a round object lying on its side in ground contact is kept rolling without slip - its spin about the axis and its speed
//    across the axis are pulled together, conserving the angular momentum about the contact line (a push makes it spin, a spin makes it
//    travel), less a rolling resistance. Gravity on a slope, walls and bodies stay the engine's.
//  - ROLL-THROUGH: a moving heavy body that knocks an enemy down hands it only part of its momentum (the enemy falls out of the way);
//    one that does not (a large enemy, a light object) is stopped like any collision of masses.
#pragma once
#include <cmath>

namespace heavy {

struct V3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
inline V3 Add(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 Mul(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline float Len(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Norm(V3 a) { const float l = Len(a); return l > 1e-6f ? Mul(a, 1.0f / l) : V3{}; }
inline bool Finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

// ---- what the object is (from its local bounding box and mass) ----
enum class Kind { Box = 0, Round = 1 };   // Round = a cylinder / drum / tank / bucket: two sides alike, one axis
struct Shape {
    Kind  kind = Kind::Box;
    int   axis = -1;         // Round: the local axis (0 x, 1 y, 2 z)
    float radius = 0.0f;     // Round: half the mean of the two alike sides
    float length = 0.0f;     // Round: along the axis; Box: the longest side
};
// size: the local box's three sides (m). Two sides within roundTol of each other (relative) and the object at least 6 cm across = Round;
// the axis is the third side. All three alike (a squat drum, a bucket): the axis is the local up (y) - the way it was modelled standing.
inline Shape ClassifyShape(const float size[3], float roundTol = 0.18f)
{
    Shape s;
    float L = 0.0f;
    for (int i = 0; i < 3; ++i) { if (!(size[i] > 0.0f) || !std::isfinite(size[i])) { return s; } L = std::fmax(L, size[i]); }
    s.length = L;
    auto alike = [&](float a, float b) { return std::fabs(a - b) <= roundTol * std::fmax(a, b); };
    const bool xy = alike(size[0], size[1]), yz = alike(size[1], size[2]), xz = alike(size[0], size[2]);
    int axis = -1;
    if (xy && yz && xz) { axis = 1; }
    else if (xz) { axis = 1; }
    else if (xy) { axis = 2; }
    else if (yz) { axis = 0; }
    if (axis < 0) { return s; }
    const int a = (axis + 1) % 3, b = (axis + 2) % 3;
    const float r = 0.25f * (size[a] + size[b]);
    if (r < 0.03f) { return s; }
    s.kind = Kind::Round;
    s.axis = axis;
    s.radius = r;
    s.length = size[axis];
    return s;
}

// A box can have two alike sides too (a 0.5 x 0.5 x 0.8 crate): the roll is kept only for what the mesh's NAME says is round.
// 1 = round by name, 0 = a box by name, -1 = the name says neither (or there is none).
inline bool NameHas(const char* s, const char* w)
{
    if (!s || !w || !*w) { return false; }
    for (const char* p = s; *p; ++p) {
        const char* a = p;
        const char* b = w;
        while (*a && *b && ((*a | 0x20) == (*b | 0x20))) { ++a; ++b; }
        if (!*b) { return true; }
    }
    return false;
}
inline int NameSaysRound(const char* mesh)
{
    if (!mesh || !*mesh) { return -1; }
    static const char* const kBox[] = { "box", "crate", "cabinet", "table", "chair", "fridge", "case", "plank", "board", "pallet", "door",
                                        "shelf", "locker", "chest" };
    static const char* const kRound[] = { "barrel", "drum", "tank", "propane", "gas", "canister", "bucket", "keg", "cylinder", "pipe",
                                          "tire", "tyre", "wheel", "bottle", "spool", "cask", "cable_reel", "reel", "can_", "_can", "log" };
    for (const char* w : kBox) { if (NameHas(mesh, w)) { return 0; } }
    for (const char* w : kRound) { if (NameHas(mesh, w)) { return 1; } }
    return -1;
}
// Rolls: round by its box AND (round by name, or no name to go by).
inline bool Rollable(const Shape& s, const char* mesh)
{
    if (s.kind != Kind::Round) { return false; }
    const int n = NameSaysRound(mesh);
    return n == 1 || (n == -1 && (!mesh || !*mesh));
}

// ---- the hand's hold on a point ----
struct GripConfig {
    float stiffness = 2600.0f;   // N/m - k
    float zeta = 0.8f;           // damping ratio against the (capped) effective mass
    float effMassCap = 60.0f;    // kg - the damper never assumes more than this (a 300 kg drum is still held by a hand's damping)
    float handCapN = 420.0f;     // N - one hand's strongest pull (about 43 kg of lift)
    float breakM = 0.45f;        // m - the point this far from the hand: it slipped from the grip
};
struct GripForce { V3 f; float stretch = 0.0f; float load = 0.0f; bool slipped = false; bool capped = false; };
// x = hand - point (m), rel = point velocity - hand velocity (m/s), mass = the body's (kg).
inline GripForce PointGrip(const GripConfig& c, V3 x, V3 rel, float mass)
{
    GripForce g;
    g.stretch = Len(x);
    if (!Finite(x) || !Finite(rel) || !(mass > 0.0f)) { g.slipped = true; return g; }
    if (g.stretch > c.breakM) { g.slipped = true; return g; }
    const float me = std::fmin(mass, c.effMassCap);
    const float damp = 2.0f * c.zeta * std::sqrt(c.stiffness * me);
    g.f = Sub(Mul(x, c.stiffness), Mul(rel, damp));
    const float fl = Len(g.f);
    if (fl > c.handCapN) { g.f = Mul(g.f, c.handCapN / fl); g.capped = true; }
    g.load = std::fmin(fl, c.handCapN) / c.handCapN;
    return g;
}

// ---- rolling ----
struct RollConfig {
    float maxTiltDeg = 30.0f;    // the axis within this of level = lying on its side
    float inertiaK = 0.5f;       // I = k m r^2 about the axis (0.5 solid, 1 thin shell; a full drum is near 0.5)
    float resistance = 0.035f;   // rolling resistance coefficient (x g, m/s^2 of slowing on the flat)
    float blend = 0.35f;         // share of the no-slip correction applied per update (the engine's contacts keep the rest)
    float minSpeed = 0.05f;      // below this (m/s) a lying object is left to rest
};
struct RollState { V3 v, w; };   // linear (m/s), angular (rad/s), world
struct RollResult { bool rolling = false; V3 v, w; float speed = 0.0f; };
// axisW: the object's axis in world (unit). up: world up. r: radius. dt: since the last update (s).
inline RollResult Roll(const RollConfig& c, RollState s, V3 axisW, float r, float dt, V3 up = { 0.0f, 1.0f, 0.0f })
{
    RollResult o;
    o.v = s.v;
    o.w = s.w;
    const V3 a = Norm(axisW);
    if (!(r > 0.01f) || !(dt > 0.0f) || !Finite(s.v) || !Finite(s.w) || Len(a) < 0.5f) { return o; }
    const float tilt = std::asin(std::fmin(1.0f, std::fabs(Dot(a, up)))) * 57.29578f;
    if (tilt > c.maxTiltDeg) { return o; }
    V3 d = Cross(a, up);                   // the direction a positive spin about a carries it
    const float dl = Len(d);
    if (dl < 0.3f) { return o; }
    d = Mul(d, 1.0f / dl);
    const float u = Dot(s.v, d);           // travel across the axis
    const float spin = Dot(s.w, a);        // spin about the axis
    // angular momentum about the contact line: m r u + I spin  ->  rolling speed u' = (u + k r spin) / (1 + k)
    float ur = (u + c.inertiaK * r * spin) / (1.0f + c.inertiaK);
    const float slow = c.resistance * 9.81f * dt;
    if (std::fabs(ur) <= slow) { ur = 0.0f; } else { ur -= ur > 0.0f ? slow : -slow; }
    if (std::fabs(ur) < c.minSpeed && std::fabs(u) < c.minSpeed && std::fabs(spin * r) < c.minSpeed) { return o; }
    const float nu = u + (ur - u) * c.blend;
    const float nspin = spin + (ur / r - spin) * c.blend;
    o.v = Add(s.v, Mul(d, nu - u));
    o.w = Add(s.w, Mul(a, nspin - spin));
    o.rolling = true;
    o.speed = std::fabs(ur);
    return o;
}

// ---- rolling through an enemy ----
// M: the object's mass, m: the enemy's (a standing zombie ~70 kg, a large one 150+). knocked: the hit put it on the ground.
// The share of its speed the object keeps: a felled enemy takes only `fallenShare` of its mass's worth of momentum (it goes down and
// under / aside), a standing one takes all (a plain inelastic collision of the two masses).
inline float RollThroughKeep(float M, float m, bool knocked, float fallenShare = 0.25f)
{
    if (!(M > 0.0f) || !(m >= 0.0f)) { return 0.0f; }
    const float eff = knocked ? m * fallenShare : m;
    return M / (M + eff);
}

// ---- which hold a grabbed object gets ----
enum class Hold { Light = 0, Point = 1, TooHeavyToLift = 2 };
// Light: the existing centre hold (physworld) carries it; Point: held by the point (a hand can lift part of it); TooHeavyToLift: still
// held by the point - it can be pushed, tipped, rolled and steered, but no hand's cap lifts its end (> 2 x handCap of weight per end).
inline Hold HoldFor(float mass, float lightMaxKg, float handCapN)
{
    if (!(mass > 0.0f)) { return Hold::Point; }
    if (mass <= lightMaxKg) { return Hold::Light; }
    return mass * 9.81f * 0.5f > 2.0f * handCapN ? Hold::TooHeavyToLift : Hold::Point;
}
inline const char* HoldName(Hold h) { return h == Hold::Light ? "LIGHT" : h == Hold::Point ? "POINT" : "TOO HEAVY TO LIFT - push / tip / roll"; }

// ==== Round D: weight, feel and balance - what can move (or wake) a heavy object ====

// The mass behind a blow (the tool plus the share of the arm that follows through), by the game's item type in fistswap's weight
// classes (WeightFactor): 1 feather - knives / small melee 11-12, pistols 18, throwables; 2 light - one-handed melee 13-14; 3 medium -
// rifles 21, bows 35, crossbows 37, two-handed sharp 15; 4 heavy - two-handed blunt 16-17 (the rebar-concrete, sledgehammers),
// shotguns 24. type < 0 = an empty hand.
inline int WeightClassOfType(int type)
{
    if (type < 0) { return 0; }
    if (type == 11 || type == 12 || type == 18) { return 1; }
    if (type == 15 || type == 21 || type == 35 || type == 37) { return 3; }
    if (type == 16 || type == 17 || type == 24) { return 4; }
    return 2;
}
inline float ToolMassKg(int type)
{
    static const float kKg[5] = { 1.5f, 1.2f, 2.5f, 4.0f, 7.0f };
    return kKg[WeightClassOfType(type)];
}

// A squeeze another grip layer holds back for a moment (test 43: the severed-limb search withholds every fresh grip for up to 150 ms) is
// judged at the first poll it is free again, up to kLatePressMs after it began. Before, the prop grab saw only the squeeze's first instant:
// "owned" there and the press was lost - a fast squeeze never took a prop, a slow one did. A layer that really took the press (a holster, a
// body) keeps it until the hand opens, so that press expires here.
constexpr unsigned long long kLatePressMs = 250;
struct LatePress { bool down = false, open = false; unsigned long long at = 0; };
inline bool PressNow(LatePress& p, bool down, bool owned, unsigned long long now)   // true once per squeeze: look for a prop now
{
    if (down && !p.down) { p.open = true; p.at = now; }
    p.down = down;
    if (!down || (p.open && now - p.at > kLatePressMs)) { p.open = false; }
    if (!p.open || owned) { return false; }
    p.open = false;
    return true;
}

// The impulse (N s) a blow of mass m closing at v (m/s, along the contact normal) gives a body of mass M: two masses meeting with
// restitution e - the reduced mass does the work, so a knife moves a drum almost nothing and a sledge a little, a hand moves a can a lot.
inline float StrikeImpulse(float m, float M, float v, float e = 0.2f)
{
    if (!(m > 0.0f) || !(M > 0.0f) || !(v > 0.0f) || !std::isfinite(v)) { return 0.0f; }
    return (1.0f + e) * (m * M / (m + M)) * v;
}
// The speed change it makes (m/s).
inline float StrikeDv(float m, float M, float v, float e = 0.2f) { return M > 0.0f ? StrikeImpulse(m, M, v, e) / M : 0.0f; }

// A swept ball (a -> b, radius r) against a box [mn, mx]: true = it reaches the box; *t = where along a -> b it first touches (0..1),
// *point = that touch point ON the box. A ball already touching at a: t = 0.
inline bool SweepBox(V3 a, V3 b, float r, const float mn[3], const float mx[3], float* tOut, V3* point)
{
    const float A[3] = { a.x, a.y, a.z }, D[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < 3; ++k) {
        const float lo = mn[k] - r, hi = mx[k] + r;
        if (std::fabs(D[k]) < 1e-7f) {
            if (A[k] < lo || A[k] > hi) { return false; }
            continue;
        }
        float ta = (lo - A[k]) / D[k], tb = (hi - A[k]) / D[k];
        if (ta > tb) { const float x = ta; ta = tb; tb = x; }
        t0 = std::fmax(t0, ta);
        t1 = std::fmin(t1, tb);
        if (t0 > t1) { return false; }
    }
    if (tOut) { *tOut = t0; }
    if (point) {
        const float P[3] = { A[0] + D[0] * t0, A[1] + D[1] * t0, A[2] + D[2] * t0 };
        float q[3];
        for (int k = 0; k < 3; ++k) { q[k] = std::fmin(std::fmax(P[k], mn[k]), mx[k]); }
        *point = { q[0], q[1], q[2] };
    }
    return true;
}

// ---- a blast, read from what it threw ----
// Bodies that gained at least minDv in one update, each along its own line (position, direction of the gain): the point nearest all
// lines (least squares) is where they were thrown from. Found only if >= 2 bodies, the lines are not parallel, the point lies behind
// every body (it pushed them away from it) and within maxR of each. impulse: the mean m |dv| the bodies took, at meanDist from it.
struct Blast { bool found = false; V3 centre; float impulse = 0.0f, meanDist = 0.0f; int n = 0; };
inline Blast FindBlast(const V3* pos, const V3* dv, const float* mass, int count, float minDv = 5.0f, float maxR = 10.0f)
{
    Blast b;
    float A[3][3] = {}, rhs[3] = {};
    int n = 0;
    float J = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float l = Len(dv[i]);
        if (!(l >= minDv) || !Finite(pos[i]) || !(mass[i] > 0.0f)) { continue; }
        const V3 d = Mul(dv[i], 1.0f / l);
        const float dd[3] = { d.x, d.y, d.z }, pp[3] = { pos[i].x, pos[i].y, pos[i].z };
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                const float m = (r == c ? 1.0f : 0.0f) - dd[r] * dd[c];
                A[r][c] += m;
                rhs[r] += m * pp[c];
            }
        }
        J += mass[i] * l;
        ++n;
    }
    if (n < 2) { return b; }
    const float det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
                      A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (std::fabs(det) < 1e-3f) { return b; }
    auto solve = [&](int col) {
        float M[3][3];
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { M[r][c] = c == col ? rhs[r] : A[r][c]; } }
        return (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
    };
    const V3 c = { solve(0), solve(1), solve(2) };
    if (!Finite(c)) { return b; }
    float dist = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float l = Len(dv[i]);
        if (!(l >= minDv) || !Finite(pos[i]) || !(mass[i] > 0.0f)) { continue; }
        const V3 away = Sub(pos[i], c);
        const float dl = Len(away);
        if (dl > maxR || Dot(away, dv[i]) <= 0.0f) { return b; }   // not pushed away from it, or too far
        dist += dl;
    }
    b.found = true;
    b.centre = c;
    b.n = n;
    b.impulse = J / n;
    b.meanDist = std::fmax(0.3f, dist / n);
    return b;
}
// The impulse (N s) the blast gives a body at distance d: falls with the square of the distance from where the bodies it threw were,
// at most 3x theirs; nothing past maxR.
inline float BlastImpulseAt(const Blast& b, float d, float maxR = 8.0f)
{
    if (!b.found || !(d >= 0.0f) || d > maxR) { return 0.0f; }
    const float k = (b.meanDist * b.meanDist) / std::fmax(d * d, 0.09f);
    return b.impulse * std::fmin(k, 3.0f);
}

// ---- contact with an object's own shape (its local box, or the solid cylinder inside it when round) ----
// q in the object's local frame. Returns the signed distance (negative = inside, by the depth to the nearest side); *closest = the
// nearest point on the surface, *normal = the outward normal there (unit).
inline float LocalContact(const float mn[3], const float mx[3], bool round, int axis, V3 q, V3* closest, V3* normal)
{
    const float Q[3] = { q.x, q.y, q.z };
    float C[3], N[3] = { 0.0f, 0.0f, 0.0f };
    float d = 0.0f;
    if (!round || axis < 0 || axis > 2) {
        bool inside = true;
        for (int k = 0; k < 3; ++k) {
            C[k] = std::fmin(std::fmax(Q[k], mn[k]), mx[k]);
            if (Q[k] < mn[k] || Q[k] > mx[k]) { inside = false; }
        }
        if (inside) {
            float best = 1e9f;
            int bk = 0, bs = 1;
            for (int k = 0; k < 3; ++k) {
                if (Q[k] - mn[k] < best) { best = Q[k] - mn[k]; bk = k; bs = -1; }
                if (mx[k] - Q[k] < best) { best = mx[k] - Q[k]; bk = k; bs = 1; }
            }
            for (int k = 0; k < 3; ++k) { C[k] = Q[k]; }
            C[bk] = bs > 0 ? mx[bk] : mn[bk];
            N[bk] = static_cast<float>(bs);
            d = -best;
        } else {
            const V3 v = { Q[0] - C[0], Q[1] - C[1], Q[2] - C[2] };
            d = Len(v);
            const V3 n = Norm(v);
            N[0] = n.x; N[1] = n.y; N[2] = n.z;
        }
    } else {
        const int a = (axis + 1) % 3, b = (axis + 2) % 3;
        const float ca = 0.5f * (mn[a] + mx[a]), cb = 0.5f * (mn[b] + mx[b]);
        const float R = 0.25f * ((mx[a] - mn[a]) + (mx[b] - mn[b]));
        const float lo = mn[axis], hi = mx[axis];
        const float ra = Q[a] - ca, rb = Q[b] - cb, rad = std::sqrt(ra * ra + rb * rb);
        const float ua = rad > 1e-6f ? ra / rad : 1.0f, ub = rad > 1e-6f ? rb / rad : 0.0f;
        const bool inAx = Q[axis] >= lo && Q[axis] <= hi, inRad = rad <= R;
        if (inAx && inRad) {
            const float dr = R - rad, dlo = Q[axis] - lo, dhi = hi - Q[axis];
            C[axis] = Q[axis]; C[a] = Q[a]; C[b] = Q[b];
            if (dr <= dlo && dr <= dhi) { C[a] = ca + ua * R; C[b] = cb + ub * R; N[a] = ua; N[b] = ub; d = -dr; }
            else if (dlo < dhi) { C[axis] = lo; N[axis] = -1.0f; d = -dlo; }
            else { C[axis] = hi; N[axis] = 1.0f; d = -dhi; }
        } else {
            const float cr = std::fmin(rad, R);
            C[axis] = std::fmin(std::fmax(Q[axis], lo), hi);
            C[a] = ca + ua * cr;
            C[b] = cb + ub * cr;
            const V3 v = { Q[0] - C[0], Q[1] - C[1], Q[2] - C[2] };
            d = Len(v);
            const V3 n = Norm(v);
            N[0] = n.x; N[1] = n.y; N[2] = n.z;
        }
    }
    if (closest) { *closest = { C[0], C[1], C[2] }; }
    if (normal) { *normal = { N[0], N[1], N[2] }; }
    return d;
}
// The deepest contact of a capsule (a -> b, radius r; local frame) with the shape: penetration (> 0 = touching), the surface point and
// outward normal there, and where along a -> b (0..1). 9 samples along the capsule.
struct CapsuleContact { float pen = -1e9f; V3 point, normal; float t = 0.0f; };
inline CapsuleContact CapsuleVsShape(const float mn[3], const float mx[3], bool round, int axis, V3 a, V3 b, float r)
{
    CapsuleContact c;
    for (int i = 0; i <= 8; ++i) {
        const float t = i / 8.0f;
        const V3 q = Add(a, Mul(Sub(b, a), t));
        V3 cp, n;
        const float d = LocalContact(mn, mx, round, axis, q, &cp, &n);
        const float pen = r - d;
        if (pen > c.pen) { c.pen = pen; c.point = cp; c.normal = n; c.t = t; }
    }
    return c;
}

// ---- grab-anywhere: sliding the weapon through the holding hand ----
// At the latch the holding hand is at 0 along the weapon's axis and the weapon spans [amin, amax] about it. The other hand pulls it
// `pulled` (m, along the axis): the weapon moves that much more, but never so far that the holding hand would leave it (margin m).
// Returns the slide to add to the latched one.
inline float RegripSlide(float pulled, float amin, float amax, float margin = 0.04f)
{
    if (!std::isfinite(pulled) || !(amax > amin)) { return 0.0f; }
    const float lo = margin - amax, hi = -margin - amin;
    if (lo > hi) { return 0.0f; }
    return std::fmin(std::fmax(pulled, lo), hi);
}

}  // namespace heavy
