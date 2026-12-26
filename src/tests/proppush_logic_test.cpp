// proppush_logic_test.cpp - proppush_logic.h (G5): a big crate 0.5 m from a ledge goes over by a blast, by one sprint and by two palms.
#include "../ovr2xr/proppush_logic.h"
#include <cstdio>
using namespace push;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
constexpr float kG = 9.81f, kMu = 0.5f;
static float Slide(float v) { return v * v / (2.0f * kMu * kG); }
static float J0(float ratio, float range, float d) { const float k = 1.0f - d / range; return d < range ? 120.0f * ratio * k * k : 0.0f; }   // propphys::BlastWakeImpulse

// hands on a crate at `hz` updates a second, the solver at 50 Hz: how far after 4 s. fixed = with Steady()
static float Pushed(float kg, float forceN, float hz, bool fixed)
{
    float v = 0.0f, x = 0.0f, acc = 0.0f, f = 0.0f;
    const float dt = 1.0f / hz;
    for (float t = 0.0f; t < 4.0f; t += dt) {
        f += v < 1.4f ? (fixed ? Steady(forceN, dt) : forceN) : 0.0f;   // faster than the walk behind it, the palms lose it
        for (acc += dt; acc >= kStepS; acc -= kStepS) {
            v += f / kg * kStepS;
            v = std::fmax(0.0f, v - kMu * kG * kStepS);
            x += v * kStepS;
            f = 0.0f;
        }
    }
    return x;
}

int main()
{
    const float mn[3] = { -0.61f, 0, -0.62f }, mx[3] = { 0.61f, 1.26f, 0.62f };   // crate_full_b's size
    const float m2 = FacingM2(mn, mx, { 1, 0, 0 });
    CHECK(std::fabs(m2 - 1.24f * 1.26f) < 1e-3f);
    // ---- blast ----
    std::printf("a red barrel and an 86 kg crate:");
    float was = 1e9f;
    for (float d = 2.0f; d < 8.5f; d += 1.0f) {
        const float v = Blast(J0(1.5f, 8, d), m2, 86) / 86;
        std::printf(" %.0f m %.1f m/s %.2f m |", d, v, Slide(v));
        CHECK(v < was);
        was = v;
        if (d == 2.0f) { CHECK(v > 2.7f && v < 3.6f && Slide(v) > 0.7f); }
    }
    std::printf("\n");
    for (float d = 1.0f; d < 7.0f; d += 0.5f) {
        for (float side = 0.05f; side < 0.6f; side += 0.05f) {
            const float J = J0(1.5f, 8, d), real = std::fmin(J / 0.011f, 9000.0f) * 0.02f;
            CHECK(Blast(J, side * side, 1.0f) <= real + 1e-3f);   // a can, a bucket: never faster than before
        }
    }
    CHECK(Blast(50, 1.5f, 0.5f) <= 0.5f * kMaxMps + 1e-3f && Blast(0, 1, 1) == 0.0f && Blast(50, 1, 0) == 0.0f);
    CHECK(Missing(260, 86, 0) == 260 && Missing(260, 86, 5) == 0 && std::fabs(Missing(260, 86, 1) - 174) < 1e-3f && Missing(260, 86, -2) == 260);
    // ---- the run ----
    CHECK(std::fabs(Run(6, 0, 86) / 86 - 2.89f) < 0.02f && Slide(Run(6, 0, 86) / 86) > 0.5f);
    CHECK(Run(2.5f, 0, 86) == 0.0f && Run(30, 0, 86) == 0.0f && Run(6, 6.5f, 86) == 0.0f && Run(6, 3, 86) < Run(6, 0, 86));
    {
        const V3 feet = { -1.0f, 0, 0.2f };
        const Meet m = MeetBox(feet, mn, mx);
        CHECK(m.on && std::fabs(m.gap - 0.04f) < 1e-3f && m.dir.x > 0.99f && std::fabs(m.at.y - 0.63f) < 1e-3f);
        const float lowMx[3] = { 0.61f, 0.2f, 0.62f }, highMn[3] = { -0.61f, 1.7f, -0.62f }, highMx[3] = { 0.61f, 2.5f, 0.62f };
        CHECK(!MeetBox(feet, mn, lowMx).on && !MeetBox(feet, highMn, highMx).on && !MeetBox({ 0, 1.26f, 0 }, mn, mx).on);   // stepped over, over the head, stood on
    }
    {   // standing askew by 45 degrees: its corner is 0.86 m from its middle, its flat side 0.61
        const float s = 0.70711f, W[12] = { s, 0, s, 0, 0, 1, 0, 0, -s, 0, s, 0 }, I[12] = { s, 0, -s, 0, 0, 1, 0, 0, s, 0, s, 0 };
        const float wmn[3] = { -0.87f, 0, -0.87f }, wmx[3] = { 0.87f, 1.26f, 0.87f };
        const V3 feet = { -0.9f, 0, -0.9f };                         // in front of a flat side: 1.273 m from the middle
        const Meet m = MeetTurned(feet, W, I, mn, mx, wmn, wmx), flat = MeetBox(feet, wmn, wmx);
        CHECK(m.on && std::fabs(m.gap - (1.273f - 0.615f - kPlayerR)) < 0.02f && flat.gap < 0.0f && std::fabs(m.dir.x - s) < 0.02f);
    }
    {   // a sprint into it at 90 Hz, the engine stops the player dead at the crate: one blow, with the speed of the run
        Going g;
        Once o;
        int blows = 0;
        float J = 0.0f, x = -4.0f;
        double t = 10.0;
        for (int i = 0; i < 270; ++i, t += 1.0 / 90.0) {
            x = std::fmin(-0.61f - kPlayerR, x + 6.0f / 90.0f);
            Step(g, { x, 0, 0 }, t);
            const Meet m = MeetBox({ x, 0, 0 }, mn, mx);
            const float v = Toward(g, m.dir);
            const uint64_t ms = static_cast<uint64_t>(t * 1000.0);
            if (m.on && MayHit(o, mn, m.gap, ms) && Run(v, 0, 86) > 0.0f) { J += Run(v, 0, 86); Hit(o, ms); ++blows; }
        }
        std::printf("a sprint at 6 m/s: %d blow, %.1f m/s, slides %.2f m\n", blows, J / 86, Slide(J / 86));
        CHECK(blows == 1 && J / 86 > 2.6f && J / 86 < 3.1f);
        Going w;                                                        // a walk: nothing. A teleport past it: nothing
        for (int i = 0; i < 90; ++i, t += 1.0 / 90.0) { Step(w, { -3.0f + 2.5f * i / 90.0f, 0, 0 }, t); }
        CHECK(Run(Toward(w, { 1, 0, 0 }), 0, 86) == 0.0f);
        Step(w, { 8, 0, 0 }, t);
        CHECK(Toward(w, { 1, 0, 0 }) == 0.0f);
    }
    // ---- the palms ----
    std::printf("palms on 86 kg for 4 s: one %.2f m, two %.2f m (72 Hz %.2f, 120 Hz %.2f) | without the step rule ONE hand at 90 Hz %.2f m\n", Pushed(86, kHandN, 90, true), Pushed(86, 2 * kHandN, 90, true),
                Pushed(86, 2 * kHandN, 72, true), Pushed(86, 2 * kHandN, 120, true), Pushed(86, kHandN, 90, false));
    CHECK(Pushed(86, kHandN, 90, true) < 0.02f && Pushed(86, 2 * kHandN, 90, true) > 0.5f && Pushed(86, 2 * kHandN, 72, true) > 0.5f && Pushed(86, 2 * kHandN, 120, true) > 0.5f);
    {
        Lean l;
        int a = 0;
        CHECK(!LeansOn(l, &a, 600, 1000) && !LeansOn(l, &a, 600, 1200) && LeansOn(l, &a, 600, 1260) && !LeansOn(l, &a, 100, 1300) && !LeansOn(l, &a, 600, 1310));
    }
    std::printf("proppush_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
