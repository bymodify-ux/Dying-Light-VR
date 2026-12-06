// trace 20261129_2140 (climbing item 3): pole_logic.h - the surface search, the light-grip slide and the jump off. No game access.
#include "pole_logic.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace dlvr;
using dlvr::climbing::Vec3;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); } } while (0)
static bool Near(float a, float b, float e = 0.0001f) { return std::fabs(a - b) <= e; }

// A fake world: a vertical plane x = px (a climbable when target), hit by any ray crossing it; plus an optional nearer non-climbable plane.
struct Planes {
    float px = 0.15f; bool target = true;
    float wallX = 99.0f;   // a non-climbable plane at x = wallX
    int casts = 0;
    bool operator()(Vec3 a, Vec3 b, Vec3& hit, bool& isTarget)
    {
        ++casts;
        isTarget = false;
        auto cross = [&](float x, Vec3& p) {
            if ((a.x - x) * (b.x - x) > 0 || a.x == b.x) return false;
            const float t = (x - a.x) / (b.x - a.x);
            p = { x, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
            return true;
        };
        Vec3 pw{}, pp{};
        const bool hw = cross(wallX, pw), hp = cross(px, pp);
        if (!hw && !hp) return false;
        const float dw = hw ? std::fabs(pw.x - a.x) : 1e9f, dp = hp ? std::fabs(pp.x - a.x) : 1e9f;
        if (dw < dp) { hit = pw; return true; }
        hit = pp; isTarget = target;
        return true;
    }
};

static void surface_find()
{
    Vec3 hit{}; float d = -1; int rays = 0;
    Planes w;
    int best = pole::SurfaceFind({ 0, 1.5f, 0 }, w, hit, d, rays);
    CHECK(best == 0 && rays == pole::kSurfDirs && w.casts == pole::kSurfDirs);   // the +x ray hits straight on
    CHECK(Near(hit.x, 0.15f) && Near(hit.y, 1.5f) && Near(d, 0.15f));
    Planes far; far.px = 0.35f;                                                  // past kReachM 0.30
    CHECK(pole::SurfaceFind({ 0, 1.5f, 0 }, far, hit, d, rays) == -1 && Near(d, -1.0f));
    Planes notClimbable; notClimbable.target = false;                           // a hit, but not a LadderDI
    CHECK(pole::SurfaceFind({ 0, 1.5f, 0 }, notClimbable, hit, d, rays) == -1);
    Planes behind; behind.px = -0.25f;                                           // the hand pushed past the surface: each ray starts
    best = pole::SurfaceFind({ 0, 1.5f, 0 }, behind, hit, d, rays);              // 0.30 m behind the hand, so it is still found
    CHECK(best >= 0 && Near(hit.x, -0.25f) && Near(d, 0.25f));
    // A non-climbable wall between the hand and the pipe blocks the ray from the hand's side, but the opposite ray starts 0.30 m past the
    // hand - beyond the pipe - and meets the pipe first: the fork's search grabs through a thin wall within reach (KNOWN, kept as theirs).
    Planes walled; walled.wallX = 0.08f;
    best = pole::SurfaceFind({ 0, 1.5f, 0 }, walled, hit, d, rays);
    CHECK(best == 4 && Near(hit.x, 0.15f));
    Planes wallOnly; wallOnly.target = false; wallOnly.px = 0.15f;              // the wall alone: nothing
    CHECK(pole::SurfaceFind({ 0, 1.5f, 0 }, wallOnly, hit, d, rays) == -1);
    Planes w2;
    CHECK(pole::SurfaceFind({ std::numeric_limits<float>::quiet_NaN(), 1.5f, 0 }, w2, hit, d, rays) == -1 && w2.casts == 0);
}

static void slide_grip()
{
    const float light[2] = { 0.6f, 0.6f }, full[2] = { 1.0f, 0.6f };
    CHECK(pole::SlideGrip(1, 1, light));
    CHECK(pole::SlideGrip(3, 3, light));
    CHECK(!pole::SlideGrip(3, 3, full));      // one hand squeezed fully: no slide
    CHECK(pole::SlideGrip(2, 3, full));       // only the held hand counts
    CHECK(!pole::SlideGrip(3, 1, light));     // a ledge hold too: no slide
    CHECK(!pole::SlideGrip(0, 0, light));
    const float nanSq[2] = { std::numeric_limits<float>::quiet_NaN(), 0.6f };
    CHECK(!pole::SlideGrip(1, 1, nanSq));
    const float edge[2] = { pole::kSlideGrip, 0 };
    CHECK(!pole::SlideGrip(1, 1, edge));      // at the threshold: holding, not sliding
}

static void slide_step()
{
    pole::Slide s;
    float down = -1;
    CHECK(pole::SlideStep(s, false, 1000, true, 3.0f, true, 0.0f, down) == pole::SlideResult::None && down == 0);
    CHECK(pole::SlideStep(s, true, 1000, true, 3.0f, true, 0.0f, down) == pole::SlideResult::Start && down == 0 && s.on);
    CHECK(pole::SlideStep(s, true, 1020, true, 2.99f, true, 0.0f, down) == pole::SlideResult::Move && Near(down, 2.5f * 0.020f));
    CHECK(pole::SlideStep(s, true, 1220, true, 2.90f, true, 0.0f, down) == pole::SlideResult::Move && Near(down, 2.5f * 0.05f));   // dt capped
    CHECK(pole::SlideStep(s, true, 1240, true, 0.03f, true, 0.0f, down) == pole::SlideResult::Bottom && !s.on);   // within 0.05 of the bottom
    // the last step never goes below the bottom
    pole::Slide b;
    pole::SlideStep(b, true, 0, true, 0.10f, true, 0.0f, down);
    CHECK(pole::SlideStep(b, true, 50, true, 0.06f, true, 0.0f, down) == pole::SlideResult::Move && Near(down, 0.06f));
    // stalled on the ground (no bottom known): 250 ms without 0.02 m of descent
    pole::Slide g;
    pole::SlideStep(g, true, 0, true, 1.0f, false, 0.0f, down);
    CHECK(pole::SlideStep(g, true, 100, true, 1.0f, false, 0.0f, down) == pole::SlideResult::Move);
    CHECK(pole::SlideStep(g, true, 200, true, 0.99f, false, 0.0f, down) == pole::SlideResult::Move);
    CHECK(pole::SlideStep(g, true, 260, true, 0.99f, false, 0.0f, down) == pole::SlideResult::Bottom);
    // still descending: no stall
    pole::Slide m;
    pole::SlideStep(m, true, 0, true, 2.0f, false, 0.0f, down);
    CHECK(pole::SlideStep(m, true, 200, true, 1.95f, false, 0.0f, down) == pole::SlideResult::Move);
    CHECK(pole::SlideStep(m, true, 400, true, 1.90f, false, 0.0f, down) == pole::SlideResult::Move);
    CHECK(pole::SlideStep(m, false, 420, true, 1.88f, false, 0.0f, down) == pole::SlideResult::Stop && !m.on);
    CHECK(m.slidM > 0.0f);
}

static void jump_off()
{
    Vec3 v{}; float yaw = 0;
    const float up = std::sqrt(2.0f * 9.8f * 1.2f);
    // the hands 0.4 m in +z from the feet; looking at the pole (+z): straight up
    int k = pole::JumpOff({ 0, 0, 1 }, true, { 0, 0, 0 }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleUp && Near(yaw, 0.0f, 0.01f) && Near(v.y, up) && Near(v.x, 0) && Near(v.z, 0));
    // 44 deg off: still up
    const float r44 = 44.0f * 0.0174533f;
    k = pole::JumpOff({ std::sin(r44), 0, std::cos(r44) }, true, { 0, 0, 0 }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleUp && Near(yaw, 44.0f, 0.05f));
    // 90 deg off (+x): along the look at 4.5 m/s
    k = pole::JumpOff({ 1, 0, 0 }, true, { 0, 0, 0 }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleLook && Near(yaw, 90.0f, 0.05f) && Near(v.x, 4.5f) && Near(v.z, 0) && Near(v.y, up));
    // looking away (-z), not normalised
    k = pole::JumpOff({ 0, 0, -2 }, true, { 0, 0, 0 }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleLook && Near(yaw, 180.0f, 0.05f) && Near(v.z, -4.5f));
    // the feet under the hands (into < 0.05): straight up, yaw unknown
    k = pole::JumpOff({ 1, 0, 0 }, true, { 0, 0, 0 }, { 0.02f, 1.8f, 0.02f }, v, yaw);
    CHECK(k == pole::kKindPoleUp && Near(yaw, -1.0f) && Near(v.x, 0));
    // no look / no feet: straight up
    k = pole::JumpOff({ 1, 0, 0 }, false, { 0, 0, 0 }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleUp && Near(v.y, up));
    const float n = std::numeric_limits<float>::quiet_NaN();
    k = pole::JumpOff({ 1, 0, 0 }, true, { n, n, n }, { 0, 1.8f, 0.4f }, v, yaw);
    CHECK(k == pole::kKindPoleUp && Near(v.y, up) && Near(v.x, 0));
}

// trace 20261129_2230 (item 3b): the ladder box test.
static void ladder_box()
{
    const Vec3 lo{ 0, 0, 0 }, hi{ 0.6f, 4.0f, 0.1f };
    CHECK(pole::InBox({ 0.3f, 2.0f, 0.05f }, lo, hi, 0.2f) && Near(pole::BoxGap({ 0.3f, 2.0f, 0.05f }, lo, hi), 0.0f));
    CHECK(pole::InBox({ 0.3f, 2.0f, 0.29f }, lo, hi, 0.2f) && Near(pole::BoxGap({ 0.3f, 2.0f, 0.29f }, lo, hi), 0.19f));   // in front, in margin
    CHECK(!pole::InBox({ 0.3f, 2.0f, 0.31f }, lo, hi, 0.2f) && Near(pole::BoxGap({ 0.3f, 2.0f, 0.31f }, lo, hi), 0.21f));
    CHECK(pole::InBox({ 0.3f, 4.19f, 0.05f }, lo, hi, 0.2f) && !pole::InBox({ 0.3f, 4.21f, 0.05f }, lo, hi, 0.2f));      // over the top
    CHECK(!pole::InBox({ -0.21f, 2.0f, 0.05f }, lo, hi, 0.2f));
    CHECK(Near(pole::BoxGap({ 0.9f, 5.0f, 0.05f }, lo, hi), std::sqrt(0.09f + 1.0f)));
    const float n = std::numeric_limits<float>::quiet_NaN();
    CHECK(!pole::InBox({ n, 2.0f, 0.05f }, lo, hi, 0.2f) && std::isinf(pole::BoxGap({ n, 2.0f, 0.05f }, lo, hi)));
    CHECK(!pole::InBox({ 0.3f, 2.0f, 0.05f }, hi, lo, 0.2f));   // an inverted box is no box
    CHECK(!pole::InBox({ 0.3f, 2.0f, 0.05f }, lo, hi, -0.1f));
}

// trace 20261130_1120 / 1200: the drawn hand on a ladder - onto its face, the nearest RUNG (0.30 m, measured on ladder_c) at / below the
// top, inside its width; then Jay's grip shift (away from the climber x awaySign, and up).
static void ladder_draw()
{
    CHECK(Near(pole::kLadderRungM, 0.30f));
    // RUN CL33 / CL34's ladder: forward +x, position (699.44 149.49 -48.21), box (699.39 144.71 -48.51)..(699.48 149.71 -47.90).
    const Vec3 top{ 699.44f, 149.49f, -48.21f }, fwd{ 1, 0, 0 }, lo{ 699.39f, 144.71f, -48.51f }, hi{ 699.48f, 149.71f, -47.90f };
    Vec3 o{}; int k = -1;
    // no shift (awaySign 0): 0.213 m in front (CL33's worst), 2.05 m under the top -> rung 7 (2.10; 2.05 / 0.3 = 6.83), onto the face
    CHECK(pole::LadderDrawPoint({ 699.227f, 149.49f - 2.05f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k));
    CHECK(k == 7 && Near(o.x, 699.44f, 1e-3f) && Near(o.y, 149.49f - 2.10f, 1e-3f) && Near(o.z, -48.21f, 1e-3f));
    // the 0.6 step's in-between rungs are taken now: 0.10 under rung 6 -> 6, 0.20 under rung 6 -> 7
    CHECK(pole::LadderDrawPoint({ 699.44f, 149.49f - 1.90f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && k == 6);
    CHECK(pole::LadderDrawPoint({ 699.44f, 149.49f - 2.00f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && k == 7);
    // behind the face (+x) also goes onto it
    CHECK(pole::LadderDrawPoint({ 699.60f, 148.0f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && Near(o.x, 699.44f, 1e-3f));
    // sideways: forward +x -> side = (-0, 0, 1) = +z. Box z -48.51..-47.90: centre -48.205, half 0.305, limit 0.255 from the centre
    CHECK(pole::LadderDrawPoint({ 699.44f, 148.0f, -47.70f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && Near(o.z, -48.205f + 0.255f, 1e-3f));
    CHECK(pole::LadderDrawPoint({ 699.44f, 148.0f, -48.80f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && Near(o.z, -48.205f - 0.255f, 1e-3f));
    CHECK(pole::LadderDrawPoint({ 699.44f, 148.0f, -48.30f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && Near(o.z, -48.30f, 1e-3f));
    // above the top -> rung 0; below the box -> the lowest rung not under lo.y: 15 (149.49 - 4.50 = 144.99 = ladder_c's bottom rung)
    CHECK(pole::LadderDrawPoint({ 699.44f, 150.2f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && k == 0 && Near(o.y, 149.49f, 1e-3f));
    CHECK(pole::LadderDrawPoint({ 699.44f, 144.0f, -48.21f }, top, fwd, lo, hi, 0.0f, 0.0f, 0.0f, o, k) && k == 15 && Near(o.y, 149.49f - 4.5f, 1e-3f));
    // Jay's grip: the right hand (up 0.0086, away 0.0382). Climber on -x (CL34's hands) -> away = +1 -> x + 0.0382; on +x -> -0.0382
    CHECK(pole::LadderDrawPoint({ 699.30f, 149.49f - 2.10f, -48.21f }, top, fwd, lo, hi, 1.0f, 0.0086f, 0.0382f, o, k) && k == 7);
    CHECK(Near(o.x, 699.44f + 0.0382f, 1e-4f) && Near(o.y, 149.49f - 2.10f + 0.0086f, 1e-4f) && Near(o.z, -48.21f, 1e-4f));
    CHECK(pole::LadderDrawPoint({ 699.60f, 149.49f - 2.10f, -48.21f }, top, fwd, lo, hi, -1.0f, 0.0086f, 0.0382f, o, k) &&
          Near(o.x, 699.44f - 0.0382f, 1e-4f));
    CHECK(pole::LadderDrawPoint({ 699.60f, 149.49f - 2.10f, -48.21f }, top, fwd, lo, hi, -7.0f, 0.0f, 0.03f, o, k) &&
          Near(o.x, 699.44f - 0.03f, 1e-4f));   // only the sign of awaySign counts
    // MADE TO MISS: a forward along +z - depth is now z, sideways is x (side = (-1, 0, 0)); an x/z mix-up fails these
    const Vec3 topZ{ 0, 3.0f, 0 }, fwdZ{ 0, 0, 2.0f }, loZ{ -0.3f, 0, -0.05f }, hiZ{ 0.3f, 3.2f, 0.05f };
    CHECK(pole::LadderDrawPoint({ 0.1f, 2.0f, -0.2f }, topZ, fwdZ, loZ, hiZ, 1.0f, 0.0f, 0.03f, o, k));
    CHECK(Near(o.z, 0.03f, 1e-4f) && Near(o.x, 0.1f, 1e-4f) && k == 3 && Near(o.y, 2.1f, 1e-4f));
    CHECK(pole::LadderDrawPoint({ 0.9f, 2.0f, 0.0f }, topZ, fwdZ, loZ, hiZ, 0.0f, 0.0f, 0.0f, o, k) && Near(o.x, 0.25f, 1e-4f));
    // refused: a vertical / zero forward, a NaN, an inverted box, a NaN shift - out = the anchor, step -1 (or the anchor kept)
    const float n = std::numeric_limits<float>::quiet_NaN();
    CHECK(!pole::LadderDrawPoint({ 1, 2, 3 }, topZ, { 0, 1, 0.2f }, loZ, hiZ, 0.0f, 0.0f, 0.0f, o, k) && Near(o.x, 1) && k == -1);
    CHECK(!pole::LadderDrawPoint({ 1, 2, 3 }, topZ, { 0, 0, 0 }, loZ, hiZ, 0.0f, 0.0f, 0.0f, o, k));
    CHECK(!pole::LadderDrawPoint({ n, 2, 3 }, topZ, fwdZ, loZ, hiZ, 0.0f, 0.0f, 0.0f, o, k));
    CHECK(!pole::LadderDrawPoint({ 0, 2, 0 }, topZ, fwdZ, hiZ, loZ, 0.0f, 0.0f, 0.0f, o, k));
    CHECK(!pole::LadderDrawPoint({ 0.1f, 2.0f, 0 }, topZ, fwdZ, loZ, hiZ, n, 0.0f, 0.03f, o, k) && Near(o.x, 0.1f) && k == -1);
}

// trace 20261130_1300: the ladder frame for the game grip. F's columns X / Y / Z = the climber's left / up / away from the climber.
static void ladder_frame()
{
    const float I[12] = { 0.1f, 0.2f, 0.3f, 1, 0, 0, 0, 1, 0, 0, 0, 1 };   // offset (0.1 0.2 0.3), identity rotation
    float R[9]; Vec3 off{};
    // CL33-35's ladder: forward +x, the climber on its -x side -> away = +1 -> Z = +x; facing +x the LEFT is -z -> X = (0, 0, -1)
    CHECK(pole::LadderHandFrame({ 1, 0, 0 }, 1.0f, I, R, off));
    CHECK(Near(R[0], 0) && Near(R[3], 0) && Near(R[6], -1));   // column 0 = X = (0, 0, -1)
    CHECK(Near(R[1], 0) && Near(R[4], 1) && Near(R[7], 0));    // column 1 = Y = up
    CHECK(Near(R[2], 1) && Near(R[5], 0) && Near(R[8], 0));    // column 2 = Z = (1, 0, 0) away
    CHECK(Near(off.x, 0.3f) && Near(off.y, 0.2f) && Near(off.z, -0.1f));   // F x (0.1 0.2 0.3) = 0.1 X + 0.2 Y + 0.3 Z
    // MADE TO MISS - right-handed: X . (Y x Z) = +1 (a left-handed or swapped frame fails it)
    const float det = R[0] * (R[4] * R[8] - R[5] * R[7]) - R[1] * (R[3] * R[8] - R[5] * R[6]) + R[2] * (R[3] * R[7] - R[4] * R[6]);
    CHECK(Near(det, 1.0f));
    // the climber on the other side: away -1 -> Z = -x, X = (0, 0, +1); a scaled / tilted forward flattens and normalises
    CHECK(pole::LadderHandFrame({ 2, 0.7f, 0 }, -3.0f, I, R, off) && Near(R[2], -1) && Near(R[8], 0) && Near(R[6], 1) && Near(R[5], 0));
    // a real row: the rotation is F x the row (column 0 of the row (a, b, c) -> a X + b Y + c Z)
    const float H[12] = { 0, 0, 0, 0.6f, 0, -0.8f, 0, 1, 0, 0.8f, 0, 0.6f };
    CHECK(pole::LadderHandFrame({ 0, 0, 1 }, 1.0f, H, R, off));   // Z = +z, X = (1, 0, 0)
    CHECK(Near(R[0], 0.6f) && Near(R[3], 0) && Near(R[6], 0.8f));  // 0.6 X + 0.8 Z
    // refusals: awaySign 0, a vertical / zero forward, NaN
    const float n = std::numeric_limits<float>::quiet_NaN();
    CHECK(!pole::LadderHandFrame({ 1, 0, 0 }, 0.0f, I, R, off));
    CHECK(!pole::LadderHandFrame({ 0, 1, 0.2f }, 1.0f, I, R, off));
    CHECK(!pole::LadderHandFrame({ n, 0, 1 }, 1.0f, I, R, off));
    CHECK(!pole::LadderHandFrame({ 1, 0, 0 }, n, I, R, off));
}

// trace 20261201_2000: a ladder hold's climb-up at the top - the game's own top-step rule (m_CanLeaveUp, m_BlockedRung < 0), top 2 rungs.
static void ladder_top_lip()
{
    const Vec3 face{ 699.44f, 149.49f, -48.21f }, into{ 1, 0, 0 };
    Vec3 lip{};
    CHECK(pole::LadderTopLip(0, true, -1, 149.71f, face, into, lip) == pole::LadderTopWhy::Ok);
    CHECK(Near(lip.x, 699.44f) && Near(lip.y, 149.71f) && Near(lip.z, -48.21f));   // the face point at the box top
    CHECK(pole::LadderTopLip(1, true, -1, 149.71f, face, into, lip) == pole::LadderTopWhy::Ok);
    // MADE TO MISS: the third rung down, the game's flag off, a blocked rung
    CHECK(pole::LadderTopLip(2, true, -1, 149.71f, face, into, lip) == pole::LadderTopWhy::NotNearTop);
    CHECK(pole::LadderTopLip(-1, true, -1, 149.71f, face, into, lip) == pole::LadderTopWhy::NotNearTop);
    CHECK(pole::LadderTopLip(0, false, -1, 149.71f, face, into, lip) == pole::LadderTopWhy::CannotLeaveUp);
    CHECK(pole::LadderTopLip(0, true, 0, 149.71f, face, into, lip) == pole::LadderTopWhy::BlockedRung);
    CHECK(pole::LadderTopLip(0, true, 3, 149.71f, face, into, lip) == pole::LadderTopWhy::BlockedRung);
    const float n = std::numeric_limits<float>::quiet_NaN();
    CHECK(pole::LadderTopLip(0, true, -1, n, face, into, lip) == pole::LadderTopWhy::BadInput);
    CHECK(pole::LadderTopLip(0, true, -1, 149.71f, face, { 0, 0, 0 }, lip) == pole::LadderTopWhy::BadInput);
    CHECK(pole::LadderTopLip(0, true, -1, 149.71f, face, { 0, 1, 0 }, lip) == pole::LadderTopWhy::BadInput);
    CHECK(pole::LadderTopLip(0, true, -1, 149.71f, { n, 0, 0 }, into, lip) == pole::LadderTopWhy::BadInput);
}

// trace 20261205_1815: turning around a pipe / pole - the rotation convention, the angle measure, the dead zone, the turn sense, the
// commanded step and the circle target.
static void orbit()
{
    const float n = std::numeric_limits<float>::quiet_NaN();
    // RotY is the hands' world mapping: x' = x c + z s, z' = -x s + z c (climbing.cpp :2345).
    const Vec3 r90 = pole::RotY({ 1, 0, 0 }, 1.5707963f);
    CHECK(Near(r90.x, 0.0f, 1e-5f) && Near(r90.z, -1.0f, 1e-5f) && Near(r90.y, 0.0f));
    CHECK(Near(pole::RotY({ 0, 2, 1 }, 0.3f).y, 2.0f));   // y kept
    // AngleAboutY inverts RotY, for many angles and lengths, and is length-free.
    for (int k = -17; k <= 17; ++k) {
        const float phi = static_cast<float>(k) * 0.18f;   // up to +-3.06 rad
        const Vec3 a{ 0.37f, 5.0f, -0.81f };
        const Vec3 b = pole::RotY(climbing::Mul(a, 2.5f), phi);
        CHECK(Near(pole::AngleAboutY(a, b), phi, 1e-4f));
    }
    CHECK(pole::AngleAboutY({ 0, 1, 0 }, { 1, 0, 0 }) == 0.0f);   // a vertical vector has no horizontal direction
    CHECK(pole::AngleAboutY({ n, 0, 0 }, { 1, 0, 0 }) == 0.0f);
    // RotAboutY: about a line through c, height kept; the distance from c kept.
    const Vec3 c{ 10, 0, -4 }, p{ 10.5f, 3, -4 };
    const Vec3 q = pole::RotAboutY(p, c, 0.7f);
    CHECK(Near(q.y, 3.0f));
    CHECK(Near(std::sqrt((q.x - c.x) * (q.x - c.x) + (q.z - c.z) * (q.z - c.z)), 0.5f, 1e-5f));
    CHECK(Near(pole::AngleAboutY(climbing::Sub(p, c), climbing::Sub(q, c)), 0.7f, 1e-5f));
    // The dead zone (the stock 0.30) and the clamp.
    CHECK(pole::OrbitInput(0.29f) == 0.0f && pole::OrbitInput(-0.29f) == 0.0f);
    CHECK(pole::OrbitInput(0.30f) == 0.30f && pole::OrbitInput(-0.5f) == -0.5f);
    CHECK(pole::OrbitInput(1.3f) == 1.0f && pole::OrbitInput(-1.3f) == -1.0f && pole::OrbitInput(n) == 0.0f);
    // The turn sense: OpenXR forward (0,0,-1) and right (1,0,0) mapped by ANY yaw through RotY = -1 (a rotation keeps it).
    for (int k = -6; k <= 6; ++k) {
        const float y = static_cast<float>(k) * 0.55f;
        CHECK(pole::TurnSense(pole::RotY({ 0, 0, -1 }, y), pole::RotY({ 1, 0, 0 }, y)) == -1);
        // a pitched head: the horizontal parts shrink, the sense does not change
        CHECK(pole::TurnSense(pole::RotY({ 0, -0.8f, -0.6f }, y), pole::RotY({ 1, 0, 0 }, y)) == -1);
    }
    CHECK(pole::TurnSense({ 0, 0, -1 }, { -1, 0, 0 }) == 1);        // a mirrored right = the other sense (refused by the caller)
    CHECK(pole::TurnSense({ 0, 0, -1 }, { 0, 0, -1 }) == 0);        // not perpendicular
    CHECK(pole::TurnSense({ 0, 1, 0 }, { 1, 0, 0 }) == 0);          // forward straight up
    CHECK(pole::TurnSense({ n, 0, 0 }, { 1, 0, 0 }) == 0);
    // The commanded step: stick right (+) = a LEFT view turn. With sense -1 a left turn is a POSITIVE RotY angle.
    const float dt = 0.01f;
    const float phiR = pole::OrbitStepAngle(1.0f, -1, dt);
    CHECK(Near(phiR, 90.0f * dt * 0.01745329f, 1e-6f));            // +0.0157 rad
    CHECK(Near(pole::OrbitStepAngle(-1.0f, -1, dt), -phiR, 1e-7f));
    CHECK(Near(pole::OrbitStepAngle(0.5f, -1, dt), 0.5f * phiR, 1e-7f));
    CHECK(Near(pole::OrbitStepAngle(1.0f, -1, 1.0f), pole::OrbitStepAngle(1.0f, -1, pole::kOrbitMaxDtS), 1e-7f));   // dt capped
    CHECK(pole::OrbitStepAngle(1.0f, 0, dt) == 0.0f && pole::OrbitStepAngle(n, -1, dt) == 0.0f && pole::OrbitStepAngle(1.0f, -1, 0) == 0.0f);
    // trace 20261205_1850: OrbitRate = OrbitStepAngle per second.
    CHECK(Near(pole::OrbitRate(1.0f, -1), pole::OrbitStepAngle(1.0f, -1, 0.01f) / 0.01f, 1e-4f));
    CHECK(Near(pole::OrbitRate(-0.5f, -1), -0.5f * pole::OrbitRate(1.0f, -1), 1e-6f));
    CHECK(pole::OrbitRate(1.0f, 0) == 0.0f && pole::OrbitRate(n, -1) == 0.0f);
    {   // The physical check of "stick right = you move to YOUR right": facing the pole (forward = toward c), the body's motion along the
        // head's right is positive. Body at c + (0,0,0.5), facing -z (toward c); right = RotY-mapped (1,0,0) at yaw 0 = (1,0,0).
        const Vec3 body{ c.x, 0, c.z + 0.5f };
        Vec3 v{};
        CHECK(pole::OrbitVelocity(body, c, 0.5f, pole::OrbitRate(1.0f, -1), v));
        CHECK(v.x > 0.0f && Near(v.y, 0.0f));                        // toward +x = the head's right
        CHECK(Near(std::sqrt(v.x * v.x + v.z * v.z), 0.5f * 90.0f * 0.01745329f, 1e-4f));   // |r| w, all tangential at r = r0
        // and the facing (toward c) after a short move turns LEFT: Cross(fwd_before, fwd_after).y > 0 (+1 = -sense)
        const Vec3 b1{ body.x + v.x * 0.02f, 0, body.z + v.z * 0.02f };
        const Vec3 f0{ c.x - body.x, 0, c.z - body.z }, f1{ c.x - b1.x, 0, c.z - b1.z };
        CHECK(pole::AngleAboutY(f0, f1) > 0.0f);
    }
    // The radial pull: back toward r0, capped, and zero at r0.
    Vec3 v{};
    CHECK(pole::OrbitVelocity({ c.x + 0.8f, 7, c.z }, c, 0.5f, 0.0f, v));
    CHECK(Near(v.x, -pole::kOrbitRadialMaxMps) && Near(v.z, 0.0f));  // 0.3 m out -> 1.2 m/s wanted, capped at 0.30
    CHECK(pole::OrbitVelocity({ c.x + 0.52f, 0, c.z }, c, 0.5f, 0.0f, v));
    CHECK(Near(v.x, -0.02f / pole::kOrbitRadialTauS, 1e-5f));
    CHECK(!pole::OrbitVelocity(c, c, 0.5f, 1.0f, v));                // on the centre line
    CHECK(!pole::OrbitVelocity({ c.x + 1, 0, c.z }, c, 0.0f, 1.0f, v));
    CHECK(!pole::OrbitVelocity({ c.x + 1, 0, c.z }, c, 0.5f, n, v));
    {   // THE RUN PO1 DEFECT, replayed: the velocity held for 20 ms physics steps (re-computed only at each step, as the motor sees a
        // stepped body). A full circle at full stick: the radius stays within 1 cm of r0, the angle reaches 360 in ~4 s, and the body's speed
        // never comes near the 4 m/s cap (the old one-tick target command ran into it).
        Vec3 b{ c.x, 0, c.z + 0.6f };
        const float w = pole::OrbitRate(1.0f, -1);
        float total = 0.0f, maxR = 0.0f, minR = 9.0f, maxSpeed = 0.0f;
        int steps = 0;
        while (total < 6.2831853f && steps < 1000) {
            Vec3 vv{};
            CHECK(pole::OrbitVelocity(b, c, 0.6f, w, vv));
            const Vec3 nb{ b.x + vv.x * 0.02f, 0, b.z + vv.z * 0.02f };
            total += pole::AngleAboutY(climbing::Sub(b, c), climbing::Sub(nb, c));
            b = nb; ++steps;
            const float r = std::sqrt((b.x - c.x) * (b.x - c.x) + (b.z - c.z) * (b.z - c.z));
            maxR = std::fmax(maxR, r); minR = std::fmin(minR, r);
            maxSpeed = std::fmax(maxSpeed, std::sqrt(vv.x * vv.x + vv.z * vv.z));
        }
        CHECK(maxR - 0.6f < 0.01f && 0.6f - minR < 0.01f);
        CHECK(steps >= 195 && steps <= 205);                          // 360 deg at 90 deg/s = 4.0 s = 200 steps of 20 ms
        CHECK(maxSpeed < 1.0f);
        // and a radius 5 cm off at the start settles, without overshooting the other way past 1 mm
        b = { c.x, 0, c.z + 0.65f };
        float lastErr = 0.05f; bool monotone = true;
        for (int i = 0; i < 100; ++i) {
            Vec3 vv{};
            CHECK(pole::OrbitVelocity(b, c, 0.6f, w, vv));
            b = { b.x + vv.x * 0.02f, 0, b.z + vv.z * 0.02f };
            const float err = std::sqrt((b.x - c.x) * (b.x - c.x) + (b.z - c.z) * (b.z - c.z)) - 0.6f;
            if (err > lastErr + 1e-4f || err < -0.001f) monotone = false;
            lastErr = err;
        }
        CHECK(monotone && std::fabs(lastErr) < 0.005f);
    }
    {   // ViewSpread, THE RUN PO1 STUTTER replayed: physics steps every 20 ms move the body 1.8 deg; the climbing tick (~130 / s) sees each
        // step on its first tick after it (registered 15-23 ms apart) and the view is paid on every tick. Every tick pays, the pay per tick
        // stays steady, the view is never more than ~3 steps behind, and once the steps stop the totals meet exactly.
        pole::ViewSpread s{};
        double t = 0.0, nextStep = 0.02;
        float paid = 0.0f, measured = 0.0f, minPay = 1e9f, maxPay = 0.0f, worstBehind = 0.0f;
        int zeroTicks = 0;
        const double tick = 1.0 / 130.0;
        for (int i = 0; i < 520; ++i) {   // 4 s
            t += tick;
            while (t >= nextStep) { pole::SpreadAdd(s, -1.8f, t); measured -= 1.8f; nextStep += 0.02; }
            const float pay = pole::SpreadTake(s, t);
            paid += pay;
            if (t > 0.1) {   // past the start-up ramp
                if (pay == 0.0f) ++zeroTicks;
                minPay = std::fmin(minPay, std::fabs(pay)); maxPay = std::fmax(maxPay, std::fabs(pay));
                worstBehind = std::fmax(worstBehind, std::fabs(measured - paid));
            }
        }
        CHECK(zeroTicks == 0);                                        // the view turns on EVERY tick (the defect: 2 of ~3 held)
        CHECK(maxPay < 2.0f * minPay);                                // steady (the old feed: 0 or a whole 1.8 deg step)
        CHECK(maxPay < 1.2f);                                         // never a whole step in one tick
        CHECK(worstBehind <= 3.0f * 1.8f + 1e-3f);                    // ~35 ms + one step behind at most
        CHECK(Near(pole::SpreadOwed(s), measured - paid, 1e-4f));
        // the steps stop: within kSpreadDelayS the rest is paid and the totals meet
        for (int i = 0; i < 10; ++i) { t += tick; paid += pole::SpreadTake(s, t); }
        CHECK(Near(paid, measured, 1e-3f) && Near(pole::SpreadOwed(s), 0.0f, 1e-4f));
        CHECK(pole::SpreadTake(s, t + 1.0) == 0.0f);                  // nothing more once caught up
    }
    {   // a step after a pause ramps (it is not sent in one tick); a flush sends everything owed; NaN / zero steps are ignored
        pole::ViewSpread s{};
        pole::SpreadAdd(s, 2.0f, 10.0);
        CHECK(s.n == 2 && Near(static_cast<float>(s.t[0]), static_cast<float>(10.0 - pole::kSpreadRampS)));
        float pr = pole::SpreadTake(s, 10.0);                         // q = 9.965 < the ramp start: nothing yet
        CHECK(pr == 0.0f);
        pr = pole::SpreadTake(s, 10.025);                             // q = 9.990: half way up the ramp (9.98 .. 10.0)
        CHECK(Near(pr, 1.0f, 1e-3f));
        CHECK(Near(pole::SpreadFlush(s), 1.0f, 1e-3f) && Near(pole::SpreadOwed(s), 0.0f));
        pole::ViewSpread z{};
        pole::SpreadAdd(z, n, 1.0); pole::SpreadAdd(z, 0.0f, 1.0);
        CHECK(z.n == 0 && pole::SpreadTake(z, 2.0) == 0.0f && pole::SpreadFlush(z) == 0.0f);
        // more than kSpreadPts steps keep the newest; two steps at one instant merge
        pole::ViewSpread m{};
        for (int i = 0; i < 20; ++i) pole::SpreadAdd(m, 1.0f, 1.0 + 0.02 * i);
        pole::SpreadAdd(m, 1.0f, 1.0 + 0.02 * 19);
        CHECK(m.n == pole::kSpreadPts && Near(m.measured, 21.0f) && Near(m.a[m.n - 1], 21.0f));
    }
}

int main()
{
    orbit();
    ladder_top_lip();
    ladder_frame();
    ladder_draw();
    ladder_box();
    surface_find();
    slide_grip();
    slide_step();
    jump_off();
    std::printf("%s: %d checks, %d failures\n", failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
