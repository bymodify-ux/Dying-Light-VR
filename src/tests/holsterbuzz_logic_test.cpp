// holsterbuzz_logic_test.cpp - a holster buzzes for a hand that is held there, never for one that passes.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "holsterbuzz_logic.h"

static int g_n = 0, g_bad = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_bad; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

using holsterbuzz::Stay;

int main()
{
    const float still[3] = { 0.1f, 0.2f, 0.3f };
    for (double dt : { 5.0, 11.1, 16.0, 33.0 }) {
        {   // held: one buzz, at the hold time, and never again while it stays (20 s)
            Stay s;
            int n = 0;
            double at = -1.0;
            for (double t = 0.0; t < 20000.0; t += dt) { if (s.Step(t, 3, still)) { ++n; if (at < 0.0) { at = t; } } }
            CHECK(n == 1);
            CHECK(at >= holsterbuzz::kHoldMs && at < holsterbuzz::kHoldMs + 2.0 * dt);
        }
        {   // swings: 150 ms through the zone every 500 ms, for 30 s
            Stay s;
            int n = 0;
            for (double t = 0.0; t < 30000.0; t += dt) {
                const double c = std::fmod(t, 500.0);
                const float p[3] = { static_cast<float>(c) * 0.003f, 0.0f, 0.0f };
                n += s.Step(t, c < 150.0 ? 1 : -1, p);
            }
            CHECK(n == 0);
        }
        {   // in the zone all the time, but always on the move (a wide magnet, a hand that works)
            Stay s;
            int n = 0;
            for (double t = 0.0; t < 30000.0; t += dt) {
                const float p[3] = { 0.15f * static_cast<float>(std::sin(t * 0.006)), 0.15f * static_cast<float>(std::cos(t * 0.006)), 0.0f };
                n += s.Step(t, 2, p);
            }
            CHECK(n == 0);
        }
        {   // it spoke, then the hand keeps leaving for under a second and coming back to rest: quiet
            Stay s;
            int n = 0;
            for (double t = 0.0; t < 30000.0; t += dt) { n += s.Step(t, std::fmod(t, 2000.0) < 1200.0 ? 4 : -1, still); }
            CHECK(n == 1);
        }
        {   // really away, then back: it speaks again; another zone speaks for itself
            Stay s;
            int n = 0;
            for (double t = 0.0; t < 1000.0; t += dt) { n += s.Step(t, 4, still); }
            for (double t = 1000.0; t < 3000.0; t += dt) { n += s.Step(t, -1, still); }
            CHECK(n == 1);
            for (double t = 3000.0; t < 4000.0; t += dt) { n += s.Step(t, 4, still); }
            CHECK(n == 2);
            for (double t = 4000.0; t < 5000.0; t += dt) { n += s.Step(t, 5, still); }
            CHECK(n == 3);
        }
    }
    {   // a flicker of the zone does not start the hold over
        Stay s;
        int n = 0;
        for (int i = 0; i < 40; ++i) { n += s.Step(i * 11.0, i % 7 == 3 ? -1 : 0, still); }
        CHECK(n == 1);
    }
    {
        Stay s;
        CHECK(!s.Step(0.0, 99, still));
        CHECK(!s.Step(1.0, -5, still));
    }
    std::printf("holsterbuzz_logic_test: %d checks, %d failed\n", g_n, g_bad);
    return g_bad ? 1 : 0;
}
