// door_logic.h: which words the door probe reports, and the angle a hand gives a door.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include "../ovr2xr/door_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace doorlogic;
static bool Is(const char* a, const char* b) { return a && b && !std::strcmp(a, b); }
static bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }
static void Hand(float deg, float r, float out[3])   // a point of the leaf (along +X when closed) at this door angle
{
    out[0] = r * std::cos(deg / kDeg); out[1] = 1.19f; out[2] = -r * std::sin(deg / kDeg);
}

int main()
{
    // the probe: a 1 s swing in 0.1 s samples, still for the rest
    float deg[25], rad[25], prog[25], back[25], neg[25], wave[25], jump[25], still[25], clock[25], bad[25];
    for (int i = 0; i < 25; ++i) {
        const float p = i < 10 ? i / 10.0f : 1.0f;
        deg[i] = 90.0f * p; rad[i] = 1.5708f * p; prog[i] = p; back[i] = 1.5708f * (1.0f - p); neg[i] = -90.0f * p;
        wave[i] = i % 2 ? 1.0f : 0.0f; jump[i] = i < 5 ? 0.0f : 1.0f; still[i] = 1.0f; clock[i] = 12.0f + 0.1f * i; bad[i] = p;
    }
    bad[7] = std::numeric_limits<float>::quiet_NaN();
    CHECK(Is(RampTo(deg, 25), "90")); CHECK(Is(RampTo(neg, 25), "90")); CHECK(Is(RampTo(rad, 25), "1.5708"));
    CHECK(Is(RampTo(prog, 25), "1")); CHECK(Is(RampTo(back, 25), "0"));
    for (const float* v : { wave, jump, still, clock, bad }) { CHECK(!RampTo(v, 25)); }
    CHECK(!RampTo(deg, 3));
    CHECK(!RampTo(deg, 6));   // a swing cut short ends nowhere known

    // the angle: the hand on the handle takes the door with it, both ways
    float h0[3], p[3], t = 0.0f;
    for (float r : { 0.886f, 1.076f }) {
        for (int s : { -1, 1 }) {
            Hand(0.0f, r, h0);
            Hold h = Take(h0, 0.0f);
            for (int d = 0; d <= 90; ++d) { Hand(static_cast<float>(s * d), r, p); CHECK(Near(Follow(h, p), static_cast<float>(s * d))); }
            CHECK(h.side == s);
            for (int d = 90; d <= 170; d += 5) { Hand(static_cast<float>(s * d), r, p); CHECK(Near(Follow(h, p), 90.0f * s)); }    // no further than the game's own range
            for (int d = 170; d <= 260; d += 5) { Hand(static_cast<float>(s * d), r, p); CHECK(Near(Follow(h, p), 90.0f * s)); }   // and past 180 it does not flip
            for (int d = 260; d >= -60; d -= 5) { Hand(static_cast<float>(s * d), r, p); CHECK(Follow(h, p) * s >= 0.0f); }        // nor through its own frame
            CHECK(h.deg == 0.0f && LetGo(h) == 0.0f);
        }
    }
    // the first 5 degrees pick no side
    Hand(0.0f, 1.0f, h0);
    Hold h = Take(h0, 0.0f);
    Hand(3.0f, 1.0f, p); CHECK(Near(Follow(h, p), 3.0f) && h.side == 0 && LetGo(h) == 0.0f);
    Hand(-4.0f, 1.0f, p); CHECK(Near(Follow(h, p), -4.0f) && h.side == 0);
    Hand(-6.0f, 1.0f, p); CHECK(Near(Follow(h, p), -6.0f) && h.side == -1 && Near(LetGo(h), -6.0f));
    // an open door is taken where it stands, off the handle's own line, and closes
    Hand(-70.0f, 0.9f, h0);
    h = Take(h0, -60.0f);
    CHECK(h.side == -1 && Near(h.deg, -60.0f));
    Hand(-40.0f, 0.9f, p); CHECK(Near(Follow(h, p), -30.0f));
    Hand(0.0f, 0.9f, p); CHECK(Near(Follow(h, p), 0.0f));
    // height does not matter; a hand at the hinge changes nothing
    Hand(30.0f, 1.0f, p); Hand(0.0f, 1.0f, h0); p[1] = 2.5f;
    CHECK(TurnDeg(h0, p, &t) && Near(t, 30.0f));
    h = Take(h0, 0.0f); Follow(h, p);
    const float hinge[3] = { 0.05f, 1.0f, -0.05f };
    CHECK(Near(Follow(h, hinge), 30.0f) && !TurnDeg(h0, hinge, &t));
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
