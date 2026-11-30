// walkview_logic_test.cpp - walk_view_steady (ovr2xr/walkview_logic.h).
#include "walkview_logic.h"

#include <cmath>
#include <cstdio>

using namespace dlvr::walkview;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

static In Base(unsigned long long now, float bx, float by, float bz, float ox, float oz, bool stickIdle)
{
    In in;
    in.enabled = true;
    in.onFoot = true;
    in.stickIdle = stickIdle;
    in.base[0] = bx; in.base[1] = by; in.base[2] = bz;
    in.origin[0] = ox; in.origin[2] = oz;
    in.now = now;
    return in;
}

// standing still remembers the base; a strafe pose that moves it is pulled back once the share has eased in
static void strafe_pose_is_removed()
{
    State s;
    unsigned long long t = 1000;
    Out o;
    for (; t < 2000; t += 11) { o = Step(s, Base(t, 0.0f, 1.65f, 0.10f, 0.0f, 0.0f, true)); }
    CHECK(s.have && o.still);
    CHECK(Near(o.shift[0], 0.0f, 1e-5f) && Near(o.shift[1], 0.0f, 1e-5f));   // standing: nothing to remove
    CHECK(o.k > 0.99f);                                                         // the share is on while standing (no jump at starts)
    // strafe right at 3 m/s with the stick pushed: the pose moves the base 6 cm sideways and 3 cm down
    float ox = 0.0f;
    for (int i = 0; i < 60; ++i, t += 11) {
        ox += 3.0f * 0.011f;
        o = Step(s, Base(t, -0.06f, 1.62f, 0.10f, ox, 0.0f, false));
    }
    CHECK(!o.still);
    CHECK(Near(s.ref[0], 0.0f, 1e-5f));                    // the reference was not refreshed while walking
    CHECK(Near(o.shift[0], 0.06f, 1e-4f) && Near(o.shift[1], 0.03f, 1e-4f));
    CHECK(Near(o.shift[2], 0.0f, 1e-5f));
}

// the stick held with the body blocked (walking into a wall) is not standing still: no refresh
static void stick_blocks_refresh()
{
    State s;
    unsigned long long t = 1000;
    Out o;
    for (; t < 2000; t += 11) { o = Step(s, Base(t, 0.0f, 1.65f, 0.0f, 0.0f, 0.0f, false)); }
    CHECK(!s.have && !o.still && Near(o.k, 0.0f, 1e-6f));
}

// crouched / busy / off foot: the share lets go (and no refresh); a gap over kMaxM is let through quickly
static void lets_go()
{
    State s;
    unsigned long long t = 1000;
    Out o;
    for (; t < 2000; t += 11) { o = Step(s, Base(t, 0.0f, 1.65f, 0.0f, 0.0f, 0.0f, true)); }
    CHECK(o.k > 0.99f);
    In c = Base(t, 0.0f, 1.20f, 0.0f, 0.0f, 0.0f, true);
    c.crouched = true;
    o = Step(s, c);
    CHECK(!o.eligible && !o.still && o.k < 1.0f);
    for (int i = 0; i < 12; ++i) { t += 11; c.now = t; o = Step(s, c); }
    CHECK(Near(o.k, 0.0f, 1e-6f) && Near(s.ref[1], 1.65f, 1e-5f));   // the crouch did not become the standing height
    // back up: eases in again over kEaseInS
    for (int i = 0; i < 40; ++i) { t += 11; o = Step(s, Base(t, 0.0f, 1.65f, 0.0f, 0.0f, 0.0f, true)); }
    CHECK(o.k > 0.99f);
    // a slide the duck does not flag: the base drops 0.6 m - let through within ~kEaseOutS
    for (int i = 0; i < 10; ++i) { t += 11; o = Step(s, Base(t, 0.0f, 1.05f, 0.0f, 0.0f, 0.0f, false)); }
    CHECK(o.tooFar && Near(o.k, 0.0f, 1e-6f));
    // busy (a climb) and off foot: not eligible
    In b = Base(t + 11, 0.0f, 1.65f, 0.0f, 0.0f, 0.0f, true);
    b.busy = true;
    CHECK(!Step(s, b).eligible);
    b.busy = false; b.onFoot = false;
    CHECK(!Step(s, b).eligible);
    // switched off: the share is 0 at once
    In d = Base(t + 33, 0.0f, 1.60f, 0.0f, 0.0f, 0.0f, true);
    d.enabled = false;
    o = Step(s, d);
    CHECK(Near(o.k, 0.0f, 1e-6f) && Near(o.shift[1], 0.0f, 1e-6f));
}

int main()
{
    strafe_pose_is_removed();
    stick_blocks_refresh();
    lets_go();
    if (g_fail == 0) { std::printf("walkview_logic_test: all passed\n"); }
    return g_fail;
}
