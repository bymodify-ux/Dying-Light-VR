// Tests for croucheye_logic.h - the view is lifted for the player's own crouch only, and never in one update.
#include <cmath>
#include <cstdio>
#include "croucheye_logic.h"

using dlvr::croucheye::Lift;
static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)
constexpr float kDt = 0.014f;

int main()
{
    Lift a;   // test 16, 16:17:18: a mantle, 1.1 m "too low", the game's own crouch
    for (int i = 0; i < 50; ++i) { CHECK(a.Step(true, false, true, true, 1.1f, kDt) == 0.0f); }
    Lift b;   // the player's crouch, the eye 8 cm low
    float was = 0.0f, most = 0.0f;
    for (int i = 0; i < 60; ++i) { const float n = b.Step(true, i < 40, true, true, 0.08f, kDt); most = std::fmax(most, std::fabs(n - was)); was = n; }
    CHECK(std::fabs(was - 0.08f) < 1e-4f);   // reached, and kept while the game comes up
    CHECK(most <= 0.0071f);
    for (int i = 0; i < 20; ++i) { const float n = b.Step(true, true, true, true, 0.60f, kDt); most = std::fmax(most, std::fabs(n - was)); was = n; }
    CHECK(was == 0.0f && most <= 0.0071f);   // climbs out of the crouch: an animation, let go gently
    for (int i = 0; i < 20; ++i) { b.Step(true, true, true, true, 0.08f, kDt); }
    CHECK(b.Step(false, false, true, false, 0.0f, kDt) > 0.06f);   // stands up: gently too
    for (int i = 0; i < 20; ++i) { was = b.Step(false, false, true, false, 0.0f, kDt); }
    CHECK(was == 0.0f && !b.own);
    CHECK(b.Step(true, false, true, true, 0.2f, kDt) == 0.0f);   // the next one is the game's
    Lift c;   // the game's pose is not skipped: all of it, at once
    CHECK(std::fabs(c.Step(true, true, false, true, 0.7f, kDt) - 0.7f) < 1e-6f);
    CHECK(c.Step(true, true, false, true, -0.1f, kDt) == 0.0f);
    CHECK(c.Step(true, true, false, true, 5.0f, kDt) == 1.0f);
    if (!g_fail) { std::printf("all croucheye tests passed\n"); }
    return g_fail ? 1 : 0;
}
