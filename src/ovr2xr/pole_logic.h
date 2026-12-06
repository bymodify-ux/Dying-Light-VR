// trace 20261129_2140 (climbing item 3): pipes, poles and ladders grabbed anywhere on OUR motor - the pure decisions only (no game
// access). World is Y-up, metres. Ported in shape from the leoamaro01 fork's climbhand_logic.h P5 (PoleSurfaceFind, SlideGrip /
// SlideStep, JumpInto / LookJumpVelocity), re-expressed on climbing::Vec3; every value is a STARTING value to tune in a run.
#pragma once

#include "climbing_logic.h"

#include <cmath>
#include <cstdint>

namespace dlvr {
namespace pole {

using climbing::Vec3;

// The surface search around the hand (the fork's kSurfDirs / kSurfBackM, ClimbReachM 0.30): 8 horizontal directions + up + down, each
// ray from kSurfBackM behind the hand (a hand pushed into the pole still finds its surface) to kReachM past it. The hit on a climbable
// nearest the hand within kReachM wins.
constexpr int   kSurfDirs  = 10;
constexpr float kSurfBackM = 0.30f;
constexpr float kReachM    = 0.30f;
// The light grip that slides (the fork's climb_slide_grip 0.85 / climb_slide_mps 2.5): every pole hold's squeeze under kSlideGrip
// (the hold itself stays until the release threshold, 0.3). The slide ends at the bottom: the feet within kSlideBottomM of the
// climbable's world bottom, or the feet not kSlideStallM lower for kSlideStallMs (the ground, or something solid).
constexpr float              kSlideGrip    = 0.85f;
constexpr float              kSlideMps     = 2.5f;
constexpr float              kSlideBottomM = 0.05f;
constexpr float              kSlideStallM  = 0.02f;
constexpr unsigned long long kSlideStallMs = 250;
constexpr float              kSlideMaxDtS  = 0.05f;   // a long gap between ticks never jumps the anchors
// The jump off (the fork's climb_jump_side_deg 45): the head's look within kJumpSideDeg of "toward the pole" (the feet -> where the
// hands hold) = straight up; past it = along the look. Speeds = the game's own jump-off shape (ENGINE_ARCH §15: +D38930 / +DD5C00 =
// 4.5 m/s horizontal + a 1.2-1.3 jump height), the same numbers our push-off uses (Config launchPushMinMps / launchPushHeightM).
constexpr float kJumpSideDeg  = 45.0f;
constexpr float kJumpIntoMinM = 0.05f;
constexpr float kJumpSideMps  = 4.5f;
constexpr float kJumpHeightM  = 1.2f;
// The two launch kinds this adds to climbing::Out::launchKind (1..7 are the hold's own let-go launches).
constexpr int kKindPoleUp = 8, kKindPoleLook = 9;
// trace 20261129_2230 (item 3b, RUN CL32: the rays found no rung ladder): a ladder is grabbed from the game's own ladder target - the
// hand inside its world box + kLadderBoxMarginM (a starting value; verticalclimb used 0.18 / 0.24). The target is remembered
// kLadderKeepMs (the pick may drop once you are on it).
constexpr float kLadderBoxMarginM = 0.20f;
constexpr unsigned long long kLadderKeepMs = 3000;

// How far p is outside the box lo..hi (0 inside); a NaN anywhere = +inf.
inline float BoxGap(Vec3 p, Vec3 lo, Vec3 hi)
{
    if (!climbing::Finite(p) || !climbing::Finite(lo) || !climbing::Finite(hi) || hi.x < lo.x || hi.y < lo.y || hi.z < lo.z) {
        return INFINITY;
    }
    auto axis = [](float v, float a, float b) { return v < a ? a - v : (v > b ? v - b : 0.0f); };
    const float dx = axis(p.x, lo.x, hi.x), dy = axis(p.y, lo.y, hi.y), dz = axis(p.z, lo.z, hi.z);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
// p inside the box grown by margin on every side.
inline bool InBox(Vec3 p, Vec3 lo, Vec3 hi, float margin)
{
    if (!climbing::Finite(p) || !climbing::Finite(lo) || !climbing::Finite(hi) || !std::isfinite(margin) || margin < 0 ||
        hi.x < lo.x || hi.y < lo.y || hi.z < lo.z) {
        return false;
    }
    return p.x >= lo.x - margin && p.x <= hi.x + margin && p.y >= lo.y - margin && p.y <= hi.y + margin &&
        p.z >= lo.z - margin && p.z <= hi.z + margin;
}

// trace 20261130_1120 (Jay: the hands "actually sitting on the ladder correctly (semi-game driven)"): where a ladder hold's DRAWN hand
// sits. The game's own ladder is a grid of 0.6 m steps down from a top point (OUR gamedll +D3A110 / +D3CEE0, ENGINE_ARCH §4b: 0.59999996
// for a ladder / pipe, up = (0, 1, 0)). trace 20261130_1200 (RUN CL34: every second grab moved to the next rung): the VISIBLE rungs are
// every kLadderRungM - measured on OUR mesh ladder_c (16 rungs at y = 0 .. -4.50 from its origin = the LadderDI position; the game's step
// = 2 rungs). kLadderEdgeM (a starting value) keeps the hand inside the box's side edge.
constexpr float kLadderRungM = 0.30f;
constexpr float kLadderEdgeM = 0.05f;
// (trace 20261130_1200's kLadderGripUpM / kLadderGripAwayM - Jay's scene offset against the holder pin - REMOVED by trace
// 20261130_1300: the hand now takes the GAME's ladder grip, ladder_hold.inc, see LadderHandFrame.)
// anchor = where the hold grabbed; top / fwd = the ladder's position and forward (the plane through top along fwd is its face); lo / hi
// = its world box. out = the anchor moved onto the face (depth 0), its sideways offset kept inside the box's extent along the face, its
// height on the nearest rung at or below top and not below lo.y; then shifted awayM along fwd x awaySign (the side away from the climber:
// +1 / -1, 0 = no shift) and upM up. step = that rung's index down from top. false = unusable input.
inline bool LadderDrawPoint(Vec3 anchor, Vec3 top, Vec3 fwd, Vec3 lo, Vec3 hi, float awaySign, float upM, float awayM, Vec3& out,
                            int& step)
{
    out = anchor; step = -1;
    if (!climbing::Finite(anchor) || !climbing::Finite(top) || !climbing::Finite(fwd) || !climbing::Finite(lo) ||
        !climbing::Finite(hi) || hi.x < lo.x || hi.y < lo.y || hi.z < lo.z) {
        return false;
    }
    const float nl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    if (!(nl > 0.5f)) return false;
    const Vec3 n{ fwd.x / nl, 0.0f, fwd.z / nl };
    const Vec3 side{ -n.z, 0.0f, n.x };
    float s = (anchor.x - top.x) * side.x + (anchor.z - top.z) * side.z;
    const float ext = 0.5f * (std::fabs(side.x) * (hi.x - lo.x) + std::fabs(side.z) * (hi.z - lo.z));
    const float centre = (0.5f * (lo.x + hi.x) - top.x) * side.x + (0.5f * (lo.z + hi.z) - top.z) * side.z;
    const float lim = ext - kLadderEdgeM > 0.0f ? ext - kLadderEdgeM : 0.0f;
    if (s < centre - lim) s = centre - lim;
    if (s > centre + lim) s = centre + lim;
    int k = static_cast<int>(std::floor((top.y - anchor.y) / kLadderRungM + 0.5f));
    if (k < 0) k = 0;
    while (k > 0 && top.y - static_cast<float>(k) * kLadderRungM < lo.y) --k;
    if (!std::isfinite(awaySign) || !std::isfinite(upM) || !std::isfinite(awayM)) return false;
    const float a = (awaySign > 0.0f ? 1.0f : (awaySign < 0.0f ? -1.0f : 0.0f)) * awayM;
    out = { top.x + side.x * s + n.x * a, top.y - static_cast<float>(k) * kLadderRungM + upM, top.z + side.z * s + n.z * a };
    step = k;
    return climbing::Finite(out);
}

// trace 20261130_1300 (Jay: "Turn from the games clip relative to the ladder"): the ladder frame F and the game grip in the world.
// F's columns: Z = fwd flattened x awaySign (AWAY from the climber), Y = up (0, 1, 0), X = Y x Z (the climber's LEFT - the clip's model
// frame, where the left hand sits at +x facing +z). hold = ladder_hold.inc's row: [0..2] the hand bone origin minus the grip point G,
// [3..11] the hand bone rotation (3x3 row-major, basis in the COLUMNS), both in that frame. rot = F x hold rotation, off = F x hold offset
// (the world hand origin = G + off). false = a flat / NaN forward, awaySign 0 or a non-finite result (the caller keeps the palm pin).
// trace 20261201_2000 (Jay after RUN CL38: "I tried pushing myself up like I would with other climbs"): a LADDER hold at the top may start
// OUR climb-up - only on the top rung or the one below (LadderDrawPoint's step), and only where the GAME lets the player leave at the top:
// OUR gamedll +D364F0 (the step-up permission) at the top step needs the LadderDI's m_CanLeaveUp (+881) set and m_BlockedRung (+892) < 0
// (ENGINE_ARCHITECTURE §4c). lip = the drawn face point at the box top (the landing side's floor, §4c); into = away from the climber.
constexpr int kLadderTopRungs = 2;
enum class LadderTopWhy { Ok, NotNearTop, CannotLeaveUp, BlockedRung, BadInput };
inline LadderTopWhy LadderTopLip(int step, bool canLeaveUp, int blockedRung, float boxTopY, Vec3 face, Vec3 into, Vec3& lip)
{
    lip = face;
    if (!std::isfinite(boxTopY) || !climbing::Finite(face) || !climbing::Finite(into) || std::fabs(into.y) > 0.01f) return LadderTopWhy::BadInput;
    const float l = std::sqrt(into.x * into.x + into.z * into.z);
    if (!(l > 0.9f && l < 1.1f)) return LadderTopWhy::BadInput;
    if (step < 0 || step >= kLadderTopRungs) return LadderTopWhy::NotNearTop;
    if (!canLeaveUp) return LadderTopWhy::CannotLeaveUp;
    if (blockedRung >= 0) return LadderTopWhy::BlockedRung;
    lip = { face.x, boxTopY, face.z };
    return LadderTopWhy::Ok;
}
inline const char* LadderTopWhyName(LadderTopWhy w)
{
    switch (w) {
    case LadderTopWhy::Ok: return "allowed";
    case LadderTopWhy::NotNearTop: return "not on the top two rungs";
    case LadderTopWhy::CannotLeaveUp: return "the ladder's m_CanLeaveUp is 0 (the game does not let you leave at its top)";
    case LadderTopWhy::BlockedRung: return "the ladder's m_BlockedRung is set (the game blocks its top steps)";
    default: return "bad input (box top / face / direction)";
    }
}

inline bool LadderHandFrame(Vec3 fwd, float awaySign, const float hold[12], float rot[9], Vec3& off)
{
    off = {};
    if (!hold || !rot || !climbing::Finite(fwd) || !std::isfinite(awaySign) || awaySign == 0.0f) return false;
    const float nl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
    if (!(nl > 0.5f)) return false;
    const float sg = awaySign > 0.0f ? 1.0f : -1.0f;
    const Vec3 Z{ fwd.x / nl * sg, 0.0f, fwd.z / nl * sg };
    const Vec3 Y{ 0.0f, 1.0f, 0.0f };
    const Vec3 X{ Y.y * Z.z - Y.z * Z.y, Y.z * Z.x - Y.x * Z.z, Y.x * Z.y - Y.y * Z.x };
    const float F[9] = { X.x, Y.x, Z.x, X.y, Y.y, Z.y, X.z, Y.z, Z.z };   // row-major, columns X / Y / Z
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            rot[3 * r + c] = F[3 * r] * hold[3 + c] + F[3 * r + 1] * hold[6 + c] + F[3 * r + 2] * hold[9 + c];
        }
    }
    off = { F[0] * hold[0] + F[1] * hold[1] + F[2] * hold[2], F[3] * hold[0] + F[4] * hold[1] + F[5] * hold[2],
            F[6] * hold[0] + F[7] * hold[1] + F[8] * hold[2] };
    for (int i = 0; i < 9; ++i) { if (!std::isfinite(rot[i])) return false; }
    return climbing::Finite(off);
}

inline Vec3 SurfDir(int i)
{
    static const Vec3 k[kSurfDirs] = {
        { 1, 0, 0 }, { 0.7071f, 0, 0.7071f }, { 0, 0, 1 }, { -0.7071f, 0, 0.7071f },
        { -1, 0, 0 }, { -0.7071f, 0, -0.7071f }, { 0, 0, -1 }, { 0.7071f, 0, -0.7071f },
        { 0, 1, 0 }, { 0, -1, 0 } };
    return k[i < 0 ? 0 : (i >= kSurfDirs ? kSurfDirs - 1 : i)];
}

// cast(from, to, hitPoint, isTarget) -> true on a hit; isTarget = the hit belongs to a climbable. Returns the ray index that won
// (0-based) or -1. hitOut / distOut = that hit and its distance from the hand.
template <class CastFn>
inline int SurfaceFind(Vec3 hand, CastFn&& cast, Vec3& hitOut, float& distOut, int& raysOut)
{
    int best = -1;
    float bestD = 1e9f;
    raysOut = 0;
    distOut = -1.0f;
    if (!climbing::Finite(hand)) { return -1; }
    for (int i = 0; i < kSurfDirs; ++i) {
        const Vec3 d = SurfDir(i);
        const Vec3 from = climbing::Sub(hand, climbing::Mul(d, kSurfBackM));
        const Vec3 to = climbing::Add(hand, climbing::Mul(d, kReachM));
        Vec3 hit{};
        bool target = false;
        ++raysOut;
        if (!cast(from, to, hit, target) || !target || !climbing::Finite(hit)) { continue; }
        const float dist = climbing::Length(climbing::Sub(hit, hand));
        if (std::isfinite(dist) && dist <= kReachM && dist < bestD) { bestD = dist; best = i; hitOut = hit; }
    }
    if (best >= 0) { distOut = bestD; }
    return best;
}

// Every holding hand grips lightly (true) - only when every active hold is a pole hold. held = the hold bits, poleHeld = the pole hold
// bits, sq = each hand's squeeze.
inline bool SlideGrip(unsigned held, unsigned poleHeld, const float sq[2])
{
    if (!held || (held & ~poleHeld)) { return false; }
    for (int h = 0; h < 2; ++h) {
        if ((held & (1u << h)) && !(std::isfinite(sq[h]) && sq[h] < kSlideGrip)) { return false; }
    }
    return true;
}

struct Slide {
    bool on = false;
    unsigned long long t0 = 0, lastMs = 0, stallMs = 0;
    float stallY = 0.0f, y0 = 0.0f, slidM = 0.0f;
    bool haveY0 = false;
};
enum class SlideResult { None, Start, Move, Stop, Bottom };
// One game tick. grip = SlideGrip. downOut = how far the anchors move down this tick (m, >= 0). Bottom = every pole hold must end (the
// plain drop: the player stands at the foot); Stop = the grip tightened / the holds ended. The first tick of a slide only times.
inline SlideResult SlideStep(Slide& s, bool grip, unsigned long long now, bool haveFeet, float feetY, bool haveLo, float loY,
                             float& downOut)
{
    downOut = 0.0f;
    if (!grip) {
        const bool was = s.on;
        s.on = false;
        return was ? SlideResult::Stop : SlideResult::None;
    }
    if (!s.on) {
        s = Slide();
        s.on = true;
        s.t0 = s.lastMs = s.stallMs = now;
        s.stallY = haveFeet ? feetY : 0.0f;
        s.y0 = s.stallY;
        s.haveY0 = haveFeet;
        return SlideResult::Start;
    }
    float dt = now >= s.lastMs ? static_cast<float>(now - s.lastMs) * 0.001f : 0.0f;
    s.lastMs = now;
    if (dt > kSlideMaxDtS) { dt = kSlideMaxDtS; }
    if (haveFeet && std::isfinite(feetY)) {
        if (haveLo && std::isfinite(loY) && feetY - loY <= kSlideBottomM) { s.on = false; return SlideResult::Bottom; }
        if (feetY < s.stallY - kSlideStallM) { s.stallY = feetY; s.stallMs = now; }
        else if (now - s.stallMs >= kSlideStallMs) { s.on = false; return SlideResult::Bottom; }
    }
    float d = kSlideMps * dt;
    if (haveFeet && haveLo && std::isfinite(feetY) && std::isfinite(loY) && d > feetY - loY) { d = feetY - loY; }
    if (!(d > 0.0f)) { d = 0.0f; }
    downOut = d;
    s.slidM += d;
    return SlideResult::Move;
}

// The jump off a pole. into = the feet -> the mean of the held anchors (horizontal); under kJumpIntoMinM (the feet under the hands) =
// not known = straight up. Returns kKindPoleUp / kKindPoleLook, v = the launch velocity (world m/s), yawOut = the look's angle from
// into (deg, -1 = not known).
inline int JumpOff(Vec3 look, bool haveLook, Vec3 feet, Vec3 holdMid, Vec3& v, float& yawOut)
{
    const float up = std::sqrt(2.0f * 9.8f * kJumpHeightM);
    v = { 0.0f, up, 0.0f };
    yawOut = -1.0f;
    float ix = holdMid.x - feet.x, iz = holdMid.z - feet.z;
    const float il = std::sqrt(ix * ix + iz * iz);
    const float ll = std::sqrt(look.x * look.x + look.z * look.z);
    if (!haveLook || !climbing::Finite(feet) || !climbing::Finite(holdMid) || !(il > kJumpIntoMinM) || !std::isfinite(il) ||
        !(ll > 1e-3f) || !std::isfinite(ll)) {
        return kKindPoleUp;
    }
    ix /= il; iz /= il;
    float c = (look.x * ix + look.z * iz) / ll;
    c = c > 1.0f ? 1.0f : (c < -1.0f ? -1.0f : c);
    yawOut = std::acos(c) * 57.29578f;
    if (yawOut < kJumpSideDeg) { return kKindPoleUp; }
    v = { look.x / ll * kJumpSideMps, up, look.z / ll * kJumpSideMps };
    return kKindPoleLook;
}

// ===== trace 20261205_1815 (Jay: "1, the view turns with you" -> "Yes, build it"): turning around a pipe / pole with the left stick. =====
// The stock game (ENGINE_ARCHITECTURE §4d, Mac 2022 = comparison): pipes only, |stick| < 0.30 = no turn, stick x 90 deg/s, the facing turns
// with it. The body, the view and the held anchors rotate together about the pole's vertical centre line.
constexpr float kOrbitDeadzone   = 0.30f;
constexpr float kOrbitDegPerS    = 90.0f;
constexpr float kOrbitMaxAnchorM = 0.25f;   // a held anchor further than this (horizontal) from the box centre = the box is not the pole's
constexpr float kOrbitMinRadiusM = 0.15f;   // the body this close to / this far from the centre = no turn (degenerate / not on this pole)
constexpr float kOrbitMaxRadiusM = 1.20f;
constexpr float kOrbitMaxStepDeg = 10.0f;   // a measured step over this in one tick is not the turn (a teleport): the turn ends
constexpr float kOrbitMaxDtS     = 0.05f;   // a long gap between ticks never commands a long step
constexpr unsigned long long kOrbitTrailMs = 60;   // after the stick lets go, the last commanded motion is still measured this long

// The world rotation about +Y used for the hands' world positions (climbing.cpp: x' = x c + z s, z' = -x s + z c). y is kept.
inline Vec3 RotY(Vec3 v, float phi)
{
    const float c = std::cos(phi), s = std::sin(phi);
    return { v.x * c + v.z * s, v.y, -v.x * s + v.z * c };
}
// p rotated by phi about the vertical line through c.
inline Vec3 RotAboutY(Vec3 p, Vec3 c, float phi)
{
    const Vec3 r = RotY({ p.x - c.x, 0.0f, p.z - c.z }, phi);
    return { c.x + r.x, p.y, c.z + r.z };
}
// The signed horizontal angle (radians) that RotY applies to take the direction of a to the direction of b. 0 for a degenerate input.
inline float AngleAboutY(Vec3 a, Vec3 b)
{
    const float cy = a.z * b.x - a.x * b.z;   // climbing::Cross(a, b).y - RotY by +phi makes it +|a||b| sin(phi)
    const float d = a.x * b.x + a.z * b.z;
    if (!std::isfinite(cy) || !std::isfinite(d) || (cy == 0.0f && d == 0.0f)) return 0.0f;
    return std::atan2(cy, d);
}
// The stick's X past the dead zone (the stock rule: the raw value once past it), clamped to -1..1; 0 inside it or for a NaN.
inline float OrbitInput(float x)
{
    if (!std::isfinite(x) || std::fabs(x) < kOrbitDeadzone) return 0.0f;
    return x > 1.0f ? 1.0f : (x < -1.0f ? -1.0f : x);
}
// The rotation sense of a RIGHT turn in the world convention above: the sign of Cross(forward, right).y for the head's horizontal forward
// and right. A rotation keeps it, so with the hands' mapping it is -1 (OpenXR forward (0,0,-1) x right (1,0,0)). 0 = not decidable (either
// direction flat / NaN, or the two not near perpendicular).
inline int TurnSense(Vec3 fwd, Vec3 right)
{
    const float fl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z), rl = std::sqrt(right.x * right.x + right.z * right.z);
    if (!std::isfinite(fl) || !std::isfinite(rl) || fl < 0.2f || rl < 0.2f) return 0;
    const float cy = (fwd.z * right.x - fwd.x * right.z) / (fl * rl);
    if (!std::isfinite(cy) || std::fabs(cy) < 0.9f) return 0;
    return cy > 0.0f ? 1 : -1;
}
// One tick's commanded rotation (radians, the RotY convention): stick right (input > 0) = move right round the pole you face = a LEFT turn
// of the view; a right turn rotates world vectors with sign `sense` (TurnSense). turnDeg (+ = right) = -input x kOrbitDegPerS x dt.
inline float OrbitStepAngle(float input, int sense, float dtS)
{
    if (!std::isfinite(input) || !std::isfinite(dtS) || dtS <= 0.0f || (sense != 1 && sense != -1)) return 0.0f;
    if (dtS > kOrbitMaxDtS) dtS = kOrbitMaxDtS;
    const float turnDeg = -input * kOrbitDegPerS * dtS;
    return static_cast<float>(sense) * turnDeg * 0.01745329252f;
}
// trace 20261205_1850 (RUN PO1: the shortfall + a radial shake): the walk physics steps 50 / s and HOLDS the published velocity for each
// 20 ms step, while the climbing tick runs ~130 / s - so the command must be a RATE, never "close this distance in one tick" (that closed
// the radius error in ~7.7 ms, moved 2.6x it per step - an unstable loop that ran into the 4 m/s cap). The orbit's angular rate (rad/s, the
// RotY convention), the same sign rule as OrbitStepAngle.
constexpr float kOrbitRadialTauS   = 0.25f;   // the radius drifts back to r0 with this time constant: 0.08 of the error per 20 ms step
constexpr float kOrbitRadialMaxMps = 0.30f;
inline float OrbitRate(float input, int sense)
{
    if (!std::isfinite(input) || (sense != 1 && sense != -1)) return 0.0f;
    return static_cast<float>(sense) * (-input * kOrbitDegPerS) * 0.01745329252f;
}
// The body's velocity for a turn at rate w about the vertical line through c: along RotY's tangent (d/dphi of the body's direction from c =
// (u.z, 0, -u.x)) at |r| x w, plus a pull back to radius r0 of (r0 - |r|) / kOrbitRadialTauS, capped at kOrbitRadialMaxMps. y = 0. false =
// the body on the centre line / bad input.
inline bool OrbitVelocity(Vec3 body, Vec3 c, float r0, float w, Vec3& v)
{
    v = {};
    if (!climbing::Finite(body) || !climbing::Finite(c) || !std::isfinite(r0) || r0 <= 0.0f || !std::isfinite(w)) return false;
    const float dx = body.x - c.x, dz = body.z - c.z, l = std::sqrt(dx * dx + dz * dz);
    if (!std::isfinite(l) || l < 1e-4f) return false;
    const float ux = dx / l, uz = dz / l;
    float radial = (r0 - l) / kOrbitRadialTauS;
    if (radial > kOrbitRadialMaxMps) radial = kOrbitRadialMaxMps;
    if (radial < -kOrbitRadialMaxMps) radial = -kOrbitRadialMaxMps;
    v = { uz * l * w + ux * radial, 0.0f, -ux * l * w + uz * radial };
    return climbing::Finite(v);
}

// trace 20261205_1850 (RUN PO1: "slight view/rig stuttering/doubling whilst turning"): the body's angle changes only on a physics step
// (50 / s), so the view follows the body's MEASURED cumulative angle kSpreadDelayS behind, linearly interpolated between the measured
// steps - longer than the gap between two steps (20 ms; registered on ~7.7 ms ticks: 15-23 ms), so every frame lies between two known
// points and turns. A step after a pause (no point for kSpreadPauseS) starts its ramp kSpreadRampS before it. Times in seconds (QPC -
// GetTickCount64's ~15.6 ms resolution cannot time a 20 ms step).
constexpr float kSpreadDelayS = 0.035f;
constexpr float kSpreadPauseS = 0.060f;
constexpr float kSpreadRampS  = 0.020f;
constexpr int   kSpreadPts    = 8;
struct ViewSpread {
    double t[kSpreadPts]{};
    float  a[kSpreadPts]{};   // cumulative measured degrees at t, oldest first
    int    n = 0;
    float  measured = 0.0f;   // cumulative measured
    float  paid = 0.0f;       // cumulative sent to the view
};
inline void SpreadPush(ViewSpread& s, double t, float a)
{
    if (s.n == kSpreadPts) {
        for (int i = 1; i < kSpreadPts; ++i) { s.t[i - 1] = s.t[i]; s.a[i - 1] = s.a[i]; }
        s.n = kSpreadPts - 1;
    }
    s.t[s.n] = t; s.a[s.n] = a; ++s.n;
}
// A measured step (degrees, signed) registered at nowS.
inline void SpreadAdd(ViewSpread& s, float stepDeg, double nowS)
{
    if (!std::isfinite(stepDeg) || stepDeg == 0.0f || !std::isfinite(nowS)) return;
    if (s.n > 0 && nowS <= s.t[s.n - 1]) { s.measured += stepDeg; s.a[s.n - 1] = s.measured; return; }   // same instant: merge
    if (s.n == 0 || nowS - s.t[s.n - 1] > kSpreadPauseS) {
        double t0 = nowS - kSpreadRampS;
        if (s.n > 0 && t0 <= s.t[s.n - 1]) t0 = s.t[s.n - 1];
        SpreadPush(s, t0, s.measured);   // the ramp's start: still at the previous total
    }
    s.measured += stepDeg;
    SpreadPush(s, nowS, s.measured);
}
// The view's share this tick (degrees, signed): the interpolated measured angle at nowS - kSpreadDelayS, minus what was already sent.
inline float SpreadTake(ViewSpread& s, double nowS)
{
    if (s.n == 0 || !std::isfinite(nowS)) return 0.0f;
    const double q = nowS - kSpreadDelayS;
    float target = s.a[s.n - 1];
    if (q <= s.t[0]) target = s.a[0];
    else {
        for (int i = 1; i < s.n; ++i) {
            if (q <= s.t[i]) {
                const double span = s.t[i] - s.t[i - 1];
                const float f = span > 0.0 ? static_cast<float>((q - s.t[i - 1]) / span) : 1.0f;
                target = s.a[i - 1] + (s.a[i] - s.a[i - 1]) * f;
                break;
            }
        }
    }
    const float pay = target - s.paid;
    s.paid = target;
    return pay;
}
// Everything measured and not yet sent (degrees, signed) - sent at once when the turn's holds end.
inline float SpreadFlush(ViewSpread& s)
{
    const float pay = s.measured - s.paid;
    s.paid = s.measured;
    return pay;
}
inline float SpreadOwed(const ViewSpread& s) { return s.measured - s.paid; }

} // namespace pole
} // namespace dlvr
