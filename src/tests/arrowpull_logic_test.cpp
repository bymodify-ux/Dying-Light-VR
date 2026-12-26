// arrowpull_logic_test.cpp - checks for arrowpull_logic.h (B3: pull stuck arrows by hand).
#include "../ovr2xr/arrowpull_logic.h"
#include <cstdio>

using namespace arrowpull;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-4f) { return std::fabs(a - b) <= e; }

int main()
{
    // ---- mesh kinds ----
    CHECK(KindOfMesh("weapon_arrow_a.msh") == 1);
    CHECK(KindOfMesh("Meshes/Weapons/WEAPON_ARROW_D") == 1);
    CHECK(KindOfMesh("dlc_wn_crossbow_bolt_b.msh") == 2);
    CHECK(KindOfMesh("wn_crossbow_f.msh") == 0);   // the crossbow itself
    CHECK(KindOfMesh("wn_bow_composite_a.msh") == 0);
    CHECK(KindOfMesh(nullptr) == 0 && KindOfMesh("") == 0);
    CHECK(LenOf(2) < LenOf(1));
    // ---- geometry ----
    {
        const float a[3] = { 0, 0, 0 }, b[3] = { 1, 0, 0 }, p[3] = { 0.5f, 0.1f, 0 }, q[3] = { 2, 0, 0 };
        float t = -1;
        CHECK(Near(SegDist(p, a, b, &t), 0.1f) && Near(t, 0.5f));
        CHECK(Near(SegDist(q, a, b, &t), 1.0f) && Near(t, 1.0f));
        const float u[3] = { 1, 0, 0 };
        CHECK(Near(LineDist(q, a, u), 0.0f));
    }
    // the buried tip: the arrow's origin lies on the line through the bone centre (a limb: the game used the centre)
    {
        const float shot[3] = { 0, 0, -1 }, hit[3] = { 0.05f, 0, 0 }, centre[3] = { 0, 0, -0.04f }, origin[3] = { 0, 0, 0.3f };
        CHECK(ChooseTip(origin, hit, centre, shot) == 1);
        const float origin2[3] = { 0.05f, 0, 0.3f };   // on the hit point's line (a torso / head bone)
        CHECK(ChooseTip(origin2, hit, centre, shot) == 0);
    }
    // the depth: from the tip back against the shot to the box's skin
    {
        const float mn[3] = { -0.05f, -0.05f, -0.2f }, mx[3] = { 0.05f, 0.05f, 0.2f }, sc[3] = { 1, 1, 1 };
        const float p[3] = { 0, 0.01f, 0 }, back[3] = { 0, 1, 0 };
        CHECK(Near(BoxExitM(p, back, mn, mx, sc), 0.04f));
        const float out[3] = { 0, 0.2f, 0 };
        CHECK(BoxExitM(out, back, mn, mx, sc) == 0.0f);
        const float sc2[3] = { 0.01f, 0.01f, 0.01f };   // centimetre units: 4 units = 4 cm
        const float mn2[3] = { -5, -5, -20 }, mx2[3] = { 5, 5, 20 }, p2[3] = { 0, 1, 0 };
        CHECK(Near(BoxExitM(p2, back, mn2, mx2, sc2), 0.04f));
        const float diag[3] = { 0.7071f, 0.7071f, 0 };
        CHECK(BoxExitM(p, diag, mn, mx, sc) > 0.04f);   // leaves through the x face after ~0.0707 m
    }
    // the hand to the shaft: only the outside part counts
    {
        Shaft s{ { 0, 1, 0 }, { 0, 0, 1 }, kArrowLenM, 0.06f };
        const float onOut[3] = { 0.03f, 1, 0.3f }, inside[3] = { 0, 1.02f, 0.0f };
        CHECK(Near(HandToShaft(s, onOut), 0.03f));
        CHECK(HandToShaft(s, inside) > 0.05f);   // at the buried part: the nearest outside point is 6 cm up the shaft
        float e[3];
        OuterEnd(s, e);
        CHECK(Near(e[2], kArrowLenM));
    }
    // ---- the pull ----
    {
        const float grab[3] = { 0, 0, 0.3f }, out[3] = { 0, 0, 1 };
        const tip::Tip t = ArrowTip();
        const float need = tip::PullOutN(t, 0.06f);
        CHECK(need > 25.0f && need < 40.0f);
        const float v[3] = { 0, 0, 1.0f };
        const float h1[3] = { 0, 0, 0.31f };   // 1 cm: 12 N - not yet
        CHECK(!PullCheck(grab, h1, v, out, t, 0.06f, false, false).out);
        const float h3[3] = { 0, 0, 0.335f };   // 3.5 cm: 42 N - out
        const Pull p = PullCheck(grab, h3, v, out, t, 0.06f, false, false);
        CHECK(p.out && Near(p.forceN, 42.0f, 0.1f));
        CHECK(!PullCheck(grab, h3, v, out, t, 0.06f, true, false).out);   // in bone: twice the force
        CHECK(PullCheck(grab, h3, v, out, t, 0.06f, true, true).out);     // two hands: half again
        const float still[3] = { 0, 0, 0.05f };
        CHECK(!PullCheck(grab, h3, still, out, t, 0.06f, false, false).out);   // not moving out any more
        const float side[3] = { 0.2f, 0, 0.3f }, vs[3] = { 1, 0, 0 };
        const Pull ps = PullCheck(grab, side, vs, out, t, 0.06f, false, false);   // a sideways tug of 20 cm: no pull along the shaft
        CHECK(!ps.out && ps.forceN == 0.0f);
        const float inw[3] = { 0, 0, 0.25f };
        CHECK(PullCheck(grab, inw, v, out, t, 0.06f, false, false).alongM < 0.0f);
    }
    {   // test 39: a blade the tip model lodged - by force along its way out (PullCheckN), not by a 8 cm follow-through
        const float grab[3] = { 0, 0, 0 }, out[3] = { 0, 0, 1 }, v[3] = { 0, 0, 0.8f };
        const float follow[3] = { 0, 0, 0.05f };    // the thrust's follow-through moves the hand 5 cm out at 0.8 m/s
        CHECK(!PullCheckN(grab, follow, v, out, 80.0f, false, false).out);   // 60 N < 80 N: it stays
        const float pull[3] = { 0, 0, 0.08f };
        CHECK(PullCheckN(grab, pull, v, out, 80.0f, false, false).out);      // 96 N >= 80 N, moving out: free
        CHECK(!PullCheckN(grab, pull, v, out, 80.0f, true, false).out);      // in bone: 160 N
        const float side[3] = { 0.3f, 0, 0 }, vs[3] = { 2, 0, 0 };
        CHECK(!PullCheckN(grab, side, vs, out, 80.0f, false, false).out);    // a sideways yank: nothing along the way out
        const tip::Tip t = ArrowTip();
        CHECK(PullCheck(grab, pull, v, out, t, 0.06f, false, false).needN == PullCheckN(grab, pull, v, out, tip::PullOutN(t, 0.06f), false, false).needN);
    }
    float u[3];
    const float z[3] = { 0, 0, 0 };
    CHECK(!Unit(z, u));
    std::printf("arrowpull_logic: %d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
