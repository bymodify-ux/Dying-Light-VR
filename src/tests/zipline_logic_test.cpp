// trace 20261201_2100 (climbing item 4): zipline_logic.h - the grabbable-segment distance. No game access.
#include "zipline_logic.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace dlvr;
using dlvr::climbing::Vec3;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); } } while (0)
static bool Near(float a, float b, float e = 0.0001f) { return std::fabs(a - b) <= e; }

int main()
{
    // A 10 m line along +x at y = 5: grabbable x 0 .. 5.5 (10 - 4.5).
    zipline::Line l{{0, 5, 0}, {10, 5, 0}, {1, 0, 0}};
    Vec3 c{};
    // under the middle, 0.2 m below
    CHECK(Near(zipline::GrabDistance({3, 4.8f, 0}, l, c), 0.2f));
    CHECK(Near(c.x, 3) && Near(c.y, 5) && Near(c.z, 0));
    // to the side
    CHECK(Near(zipline::GrabDistance({2, 5, 0.25f}, l, c), 0.25f));
    // before A clamps to A
    CHECK(Near(zipline::GrabDistance({-0.3f, 5, 0}, l, c), 0.3f));
    CHECK(Near(c.x, 0));
    // MADE TO MISS: past the cut end (x 8, on the cable) is NOT grabbable there - clamps to x 5.5, 2.5 m away
    CHECK(Near(zipline::GrabDistance({8, 5, 0}, l, c), 2.5f));
    CHECK(Near(c.x, 5.5f));
    // the cut end itself
    CHECK(Near(zipline::GrabDistance({5.5f, 5, 0}, l, c), 0.0f));
    // MADE TO MISS: a 4 m line is shorter than the cut - nothing grabbable
    zipline::Line s{{0, 5, 0}, {4, 5, 0}, {1, 0, 0}};
    CHECK(zipline::GrabDistance({1, 5, 0}, s, c) < 0.0f);
    // a line of exactly 4.5 m: empty
    zipline::Line z{{0, 5, 0}, {4.5f, 5, 0}, {1, 0, 0}};
    CHECK(zipline::GrabDistance({0, 5, 0}, z, c) < 0.0f);
    // NaN anywhere
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(zipline::GrabDistance({nan, 5, 0}, l, c) < 0.0f);
    zipline::Line n = l; n.b.y = nan;
    CHECK(zipline::GrabDistance({1, 5, 0}, n, c) < 0.0f);
    // D not unit (a zero record = the game's empty record)
    zipline::Line zero{};
    CHECK(zipline::GrabDistance({0, 0, 0}, zero, c) < 0.0f);
    // a sloped line (down 30 deg along +x): D unit, closest point on it
    const float cs = std::cos(0.5235988f), sn = std::sin(0.5235988f);
    zipline::Line sl{{0, 10, 0}, {20 * cs, 10 - 20 * sn, 0}, {cs, -sn, 0}};
    const float d = zipline::GrabDistance({5 * cs, 10 - 5 * sn - 0.1f, 0}, sl, c);
    CHECK(d > 0.0f && d < 0.1f);   // 0.1 m straight down = 0.1 cos30 off a sloped line
    CHECK(Near(d, 0.1f * cs, 0.001f));
    static_assert(zipline::kReachM > 0.0f && zipline::kReachM < 1.0f, "reach");

    // trace 20261201_2140 (item 4b): the cable frame, the hand on it, along / off the line, who still holds.
    float F[9];
    // level D = +z: X = (1, 0, 0) (the rider's LEFT = the clip frame's +x), Y = up, Z = D
    CHECK(zipline::CableFrame({0, 0, 1}, F));
    CHECK(Near(F[0], 1) && Near(F[3], 0) && Near(F[6], 0));    // X column
    CHECK(Near(F[1], 0) && Near(F[4], 1) && Near(F[7], 0));    // Y column
    CHECK(Near(F[2], 0) && Near(F[5], 0) && Near(F[8], 1));    // Z column
    // level D = +x: left of a rider facing +x is -z
    CHECK(zipline::CableFrame({1, 0, 0}, F) && Near(F[0], 0) && Near(F[6], -1) && Near(F[4], 1));
    // 30 deg downhill along +x: Z = D, Y perpendicular to D and upward, all unit, X still horizontal (-z)
    CHECK(zipline::CableFrame({cs, -sn, 0}, F));
    CHECK(Near(F[2], cs) && Near(F[5], -sn) && Near(F[8], 0));
    CHECK(Near(F[1] * F[2] + F[4] * F[5] + F[7] * F[8], 0) && F[4] > 0.8f && Near(F[1] * F[1] + F[4] * F[4] + F[7] * F[7], 1));
    CHECK(Near(F[0], 0) && Near(F[3], 0) && Near(F[6], -1));
    // MADE TO MISS: a vertical cable, a NaN and a non-unit D are refused
    CHECK(!zipline::CableFrame({0, 1, 0}, F));
    CHECK(!zipline::CableFrame({0.1f, 0.995f, 0}, F));         // ~5.7 deg from vertical
    CHECK(!zipline::CableFrame({nan, 0, 1}, F));
    CHECK(!zipline::CableFrame({0, 0, 2}, F));
    // the hand: an identity-rotation hold with offset (0.1, -0.05, 0.02) on a +x cable at G (3, 5, 0)
    CHECK(zipline::CableFrame({1, 0, 0}, F));
    const float hold[12] = { 0.1f, -0.05f, 0.02f, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    float rot[9]; Vec3 o{};
    CHECK(zipline::HandOnCable(F, {3, 5, 0}, hold, rot, o));
    for (int k = 0; k < 9; ++k) CHECK(Near(rot[k], F[k]));    // rot = F x I
    CHECK(Near(o.x, 3.02f) && Near(o.y, 4.95f) && Near(o.z, -0.1f));   // G + 0.1 X(-z) - 0.05 Y + 0.02 Z(+x)
    CHECK(!zipline::HandOnCable(F, {nan, 5, 0}, hold, rot, o));
    // along / off the line
    CHECK(Near(zipline::AlongCable({4, 5, 0}, {3, 5, 0}, {1, 0, 0}), 1.0f));
    CHECK(Near(zipline::AlongCable({2.5f, 5.3f, 0}, {3, 5, 0}, {1, 0, 0}), -0.5f));
    CHECK(Near(zipline::OffLine({7, 5.03f, 0.04f}, {0, 5, 0}, {1, 0, 0}), 0.05f));
    // who still holds (gripOff 0.2)
    const float sq[2] = { 0.1f, 0.9f }; const bool ok[2] = { true, true };
    CHECK(zipline::StillHolding(3u, sq, ok, 0.2f) == 2u);      // the left let go, the right holds
    const bool bad[2] = { false, true };
    CHECK(zipline::StillHolding(3u, sq, bad, 0.2f) == 3u);     // a failed read keeps holding
    const float edge[2] = { 0.2f, 0.2000001f };
    CHECK(zipline::StillHolding(3u, edge, ok, 0.2f) == 2u);    // MADE TO MISS: exactly gripOff = let go; just above = held
    CHECK(zipline::StillHolding(1u, sq, ok, 0.2f) == 0u);      // the only holding hand let go -> nobody holds
    std::printf("zipline_logic_test: %d check(s), %d failure(s)\n", checks, failures);
    return failures;
}
