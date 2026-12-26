// lodge_logic_test.cpp - checks for lodge_logic.h (L1: a lodged blade stays in through the thrust).
#include "../ovr2xr/lodge_logic.h"
#include "../ovr2xr/arrowpull_logic.h"
#include <cstdio>
#include <initializer_list>

using namespace lodge;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-4f) { return std::fabs(a - b) <= e; }

int main()
{
    const float pin[3] = { 1, 1, 1 }, out[3] = { 0, 0, 1 };   // the blade went in along -z
    {   // the split
        const float in[3] = { 1, 1, 0.5f }, side[3] = { 1.4f, 1, 1 }, pull[3] = { 1, 1, 1.3f }, far[3] = { 1, 1, -0.2f };
        Gap g = Split(in, pin, out, 0.2f);
        CHECK(Near(g.along, -0.5f) && Near(g.side, 0) && Near(g.over, 0));          // the follow-through is free
        g = Split(side, pin, out, 0.2f);
        CHECK(Near(g.along, 0) && Near(g.side, 0.4f) && Near(g.over, 0.4f));
        CHECK(Near(Split(pull, pin, out, 0.2f).over, 0.0f, 1e-3f));                  // up to the freeing stretch + the spare
        CHECK(Near(Split(pull, pin, out, 0.0f).over, 0.2f, 1e-3f));
        CHECK(Near(Split(far, pin, out, 0.2f).over, 0.3f, 1e-3f));                   // past an arm's follow-through
    }
    // test 40's three: gap 0.46-0.53 m within 61 ms, whatever its direction - never torn in the grace
    for (float gap : { 0.46f, 0.53f, 0.47f }) {
        Tear t{};
        bool torn = false;
        for (unsigned ms = 0; ms < kGraceMs; ms += 11) { torn |= Torn(t, 1000 + ms, ms, gap, 0.36f, true); }
        CHECK(!torn);
    }
    {   // after the grace: only a gap that lasts
        Tear t{};
        CHECK(!Torn(t, 1300, 300, 0.5f, 0.45f, false) && !Torn(t, 1400, 400, 0.5f, 0.45f, false));
        CHECK(Torn(t, 1450, 450, 0.5f, 0.45f, false));
        t = Tear{};
        CHECK(!Torn(t, 1300, 300, 0.5f, 0.45f, false) && !Torn(t, 1400, 400, 0.1f, 0.45f, false));   // back in reach: the clock starts again
        CHECK(!Torn(t, 1460, 460, 0.5f, 0.45f, false) && !Torn(t, 1600, 600, 0.5f, 0.45f, false) && Torn(t, 1610, 610, 0.5f, 0.45f, false));
        t = Tear{};
        CHECK(!Torn(t, 1300, 300, 0.3f, 0.45f, true) && Torn(t, 1450, 450, 0.3f, 0.45f, true));      // a flung body: the smaller gap
        t = Tear{};
        CHECK(!Torn(t, 1300, 300, 0.2f, 0.45f, true) && !Torn(t, 1900, 900, 0.2f, 0.45f, true));
    }
    {   // the hardest pull-out of test 40 in bone (332 N x2 = 0.55 m of stretch) can be reached before the tear: test 39's order was wrong
        const float need = 332.0f * 2.0f, stretch = need / arrowpull::kHandNPerM, v[3] = { 0, 0, 0.5f };
        const float hand[3] = { 1, 1, 1 + stretch + 0.01f };
        CHECK(stretch > 0.45f * 0.8f);   // the old tear distance in bone
        CHECK(arrowpull::PullCheckN(pin, hand, v, out, 332.0f, true, false).out);
        CHECK(Split(hand, pin, out, stretch).over < 0.01f);
    }
    CHECK(!MayPull(0) && !MayPull(249) && MayPull(250));
    // X1a: a tip row under the skin (or in the hitbox's 2 cm) sticks; one 3 cm off does not
    CHECK(RowIn(-0.05f) && RowIn(0.02f) && !RowIn(0.03f));
    // a CAME ALONG lodge stays in only with tip rows, in a body (not a prop, not a grab on the stuck), still in
    CHECK(StaysIn(true, true, false, false, 0.05f) && !StaysIn(false, true, false, false, 0.05f) && !StaysIn(true, false, false, false, 0.05f));
    CHECK(!StaysIn(true, true, true, false, 0.05f) && !StaysIn(true, true, false, true, 0.05f) && !StaysIn(true, true, false, false, 0.004f));
    {   // X1b: one hand torn off when the BODY pulls away hard enough for 60 ms; never two hands, never the player's own yank
        Recoil r;
        CHECK(BodyPullN(0.346f, true) <= 130.0f && BodyPullN(0.05f, true) > BodyPullN(0.05f, false) && BodyPullN(0.1f, false) == PullN(0.1f, false));
        CHECK(HeadMore(0.061f, 0.202f, true) < 0.08f && HeadMore(0.283f, 0.153f, true) == 0.0f && HeadMore(0.061f, 0.202f, false) == 0.202f);
        {   // test 10's second chop (26 cm deep, 317 N): the same hand, 0.17 m out, now has it moving
            const SlideIn was{ 0.17f, 0.263f, PullN(0.202f, true), false }, is{ 0.17f, 0.14f, BodyPullN(0.202f, true), false };
            CHECK(SlideStep(0.0f, was).slide == 0.0f && SlideStep(0.0f, is).slide > 0.0f);
        }
        CHECK(!TornOff(r, 1000, false, 0.30f, 1.2f) && !TornOff(r, 1050, false, 0.30f, 1.2f) && TornOff(r, 1060, false, 0.30f, 1.2f));
        r = Recoil{};
        CHECK(!TornOff(r, 1000, true, 0.30f, 1.2f) && !TornOff(r, 1100, true, 0.30f, 1.2f));      // two hands: dragged instead
        r = Recoil{};
        CHECK(!TornOff(r, 1000, false, 0.40f, 0.1f) && !TornOff(r, 1100, false, 0.40f, 0.1f));    // the bone still: the player's yank
        r = Recoil{};
        CHECK(!TornOff(r, 1000, false, 0.20f, 1.2f) && !TornOff(r, 1100, false, 0.20f, 1.2f));    // 240 N: the grip holds
        CHECK(!TornOff(r, 1200, false, 0.30f, 1.2f) && !TornOff(r, 1230, false, 0.10f, 1.2f) && !TornOff(r, 1300, false, 0.30f, 1.2f));   // the clock restarts
    }
    {   // X1b: the drag - both hands, alive, the body pulling away; capped 1.5 m/s, flat, eased over 0.2 s
        CHECK(DragWanted(true, true, 0.5f) && !DragWanted(false, true, 0.5f) && !DragWanted(true, false, 0.5f) && !DragWanted(true, true, 0.1f));
        CHECK(std::fabs(DragSpeed(0.5f, 0.10f) - 0.5f) < 1e-4f && std::fabs(DragSpeed(0.5f, 0.25f) - 1.1f) < 1e-4f && DragSpeed(4.0f, 1.0f) == kDragMaxMps);
        float v[2];
        const float up[3] = { 0.0f, 3.0f, 0.0f }, side[3] = { 3.0f, 2.0f, 4.0f };
        CHECK(!DragWay(up, 1.0f, v) && v[0] == 0.0f && v[1] == 0.0f);   // straight up: no drag
        CHECK(DragWay(side, 1.5f, v) && std::fabs(v[0] - 0.9f) < 1e-4f && std::fabs(v[1] - 1.2f) < 1e-4f);
        float k = 0.0f;
        k = DragEase(k, true, 0.1f); CHECK(std::fabs(k - 0.5f) < 1e-4f);
        k = DragEase(k, true, 0.2f); CHECK(k == 1.0f);
        k = DragEase(k, false, 0.1f); CHECK(std::fabs(k - 0.5f) < 1e-4f);
        k = DragEase(k, false, 0.5f); CHECK(k == 0.0f);
    }
    std::printf("lodge_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
