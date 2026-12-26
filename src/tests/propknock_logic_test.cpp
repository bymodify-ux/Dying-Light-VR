// propknock_logic_test.cpp - PX2's contact detector on small simulations: the solver steps at 50 Hz, the game reads at 60 / 90 / 120 Hz.
#include "../ovr2xr/propknock_logic.h"
#include <cstdio>
#include <random>
using namespace knock;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Count { int n = 0, sounds = 0; float top = 0.0f, first = 0.0f; };
// step(t, pos, vel): one solver step of 20 ms; read(t) = the hand's velocity, held = in a hand
template <class StepF, class WantF>
Count Run(float hz, float seconds, V3 pos, V3 vel, bool held, StepF step, WantF want)
{
    State s;
    Count c;
    V3 was = vel;
    double solver = 0.0;
    const float dt = 1.0f / hz;
    for (int i = 1; i * dt < seconds; ++i) {
        const double t = 100.0 + i * dt;
        while (solver + 0.02 <= i * dt) { solver += 0.02; step(static_cast<float>(solver), pos, vel); }
        const Hit h = Step(s, was, vel, dt, held, want(static_cast<float>(i * dt)), t);
        if (h.on) { ++c.n; if (c.n == 1) { c.first = h.mps; } c.top = std::fmax(c.top, h.mps); if (MaySound(s, t)) { ++c.sounds; } }
        was = vel;
    }
    return c;
}
const auto kNoHand = [](float) { return V3{}; };
void Ground(V3& p, V3& v, float e, float mu)
{
    v.y -= 9.81f * 0.02f;
    if (p.y + v.y * 0.02f < 0.0f) {
        const float drag = mu * 9.81f * 0.02f, l = std::sqrt(v.x * v.x + v.z * v.z), k = l > drag ? 1.0f - drag / l : 0.0f;
        v = { v.x * k, -v.y > 0.4f ? -e * v.y : 0.0f, v.z * k };
        p.y = 0.0f;
    }
    p = impact::Add(p, impact::Mul(v, 0.02f));
}

int main()
{
    for (const float hz : { 60.0f, 90.0f, 120.0f }) {
        // falling, never landing
        CHECK(Run(hz, 2.0f, { 0, 100, 0 }, {}, false, [](float, V3& p, V3& v) { Ground(p, v, 0, 0); }, kNoHand).n == 0);
        // dropped 2 m, bounces: the first at about 6.2 m/s, each of the others less, none lost in the gap at first
        Count c = Run(hz, 4.0f, { 0, 2, 0 }, {}, false, [](float, V3& p, V3& v) { Ground(p, v, 0.4f, 0.4f); }, kNoHand);
        CHECK(c.n >= 2 && c.n <= 4 && c.first > 5.5f && c.first < 6.6f && c.top == c.first && c.sounds >= 2);
        // thrown into a wall
        c = Run(hz, 0.6f, { 0, 50, 0 }, { 8, 0, 0 }, false, [](float, V3& p, V3& v) { Ground(p, v, 0, 0); if (p.x > 2.0f) { p.x = 2.0f; v.x = -0.3f * v.x; } }, kNoHand);
        CHECK(c.n == 1 && c.first > 7.0f && c.first < 8.2f);
        // rolls out on the ground with small bumps, and lies still with the solver's jitter
        std::mt19937 rng(7);
        std::normal_distribution<float> bump(0.0f, 0.12f), rest(0.0f, 0.08f);
        CHECK(Run(hz, 6.0f, {}, { 4, 0, 0 }, false, [&](float, V3& p, V3& v) { Ground(p, v, 0, 0.1f); v.y += std::fabs(bump(rng)); v.z += 0.3f * bump(rng); }, kNoHand).n == 0);
        CHECK(Run(hz, 6.0f, {}, {}, false, [&](float, V3&, V3& v) { v = { rest(rng), rest(rng), rest(rng) }; }, kNoHand).n == 0);
        // thrown, kicked or blown away: speed added is no knock
        CHECK(Run(hz, 0.5f, { 0, 50, 0 }, { 1, 0, 0 }, false, [](float t, V3& p, V3& v) { Ground(p, v, 0, 0); if (t > 0.19f && t < 0.21f) { v.x += 12.0f; } }, kNoHand).n == 0);

        // ---- in the hand: a stiff damped spring to the hand, as the joint hold (10 Hz, zeta 1.2), the hand swinging hard ----
        const float amp = 0.5f, w = 2.0f * 3.14159f * 1.6f;   // 1 m to and fro, 5 m/s at the middle, 50 m/s2 at the ends
        const auto handX = [&](float t) { return amp * std::sin(w * t); };
        const auto handV = [&](float t) { return amp * w * std::cos(w * t); };
        const auto held = [&](float wall) {
            return [=](float t, V3& p, V3& v) {
                const float hzS = 10.0f, ws = 2.0f * 3.14159f * hzS, h = 0.02f, x = handX(t) - p.x;
                const float a = (ws * ws * (x + h * handV(t) - h * v.x) + 2.4f * ws * (handV(t) - v.x)) / (1.0f + h * 2.4f * ws + h * h * ws * ws);
                v.x += h * a;
                if (p.x + v.x * h > wall) { v.x = 0.0f; p.x = wall; }
                p.x += v.x * h;
            };
        };
        std::normal_distribution<float> shake(0.0f, 0.12f);   // the hand's speed as it is read
        const auto want = [&](float t) { return V3{ handV(t) + shake(rng), shake(rng), shake(rng) }; };
        c = Run(hz, 5.0f, {}, { handV(0), 0, 0 }, true, held(9.0f), want);
        CHECK(c.n == 0);
        // the same swing with a wall in the middle of it: every swing knocks
        c = Run(hz, 5.0f, {}, { 0, 0, 0 }, true, held(0.15f), want);
        CHECK(c.sounds >= 5 && c.sounds <= 10 && c.top > 3.0f);
        // the hand stops dead in the air: the prop shoots on and comes back - silent
        c = Run(hz, 1.0f, {}, { 5, 0, 0 }, true, [&](float t, V3& p, V3& v) {
            const float ws = 60.0f, h = 0.02f, hv = t < 0.3f ? 5.0f : 0.0f, hx = t < 0.3f ? 5.0f * t : 1.5f;
            v.x += h * (ws * ws * (hx - p.x + h * hv - h * v.x) + 2.4f * ws * (hv - v.x)) / (1.0f + h * 2.4f * ws + h * h * ws * ws);
            p.x += v.x * h;
        }, [](float t) { return V3{ t < 0.3f ? 5.0f : 0.0f, 0, 0 }; });
        CHECK(c.n == 0);
    }
    {   // caught out of the air: the hand's doing
        State s;
        Step(s, { 6, 0, 0 }, { 6, 0, 0 }, 0.016f, false, {}, 10.0);
        CHECK(!Step(s, { 6, 0, 0 }, { 0, 0, 0 }, 0.016f, true, { 5, 0, 0 }, 10.016).on);
        CHECK(!Step(s, { NAN, 0, 0 }, { 0, 0, 0 }, 0.016f, true, {}, 11.0).on && !Step(s, { 5, 0, 0 }, {}, 0.0f, true, { 5, 0, 0 }, 11.1).on);
    }
    {   // bounces get quieter; a thing in the hand is quieter; the gap
        State s;
        CHECK(MaySound(s, 1.0) && !MaySound(s, 1.1));
        const float a = Vol(s);
        CHECK(MaySound(s, 1.2) && Vol(s) < a && a == 1.0f);
        for (int i = 0; i < 20; ++i) { MaySound(s, 2.0 + i); }
        CHECK(Vol(s) == 0.35f);
        State h;
        h.held = true;
        MaySound(h, 1.0);
        CHECK(Vol(h) < 1.0f);
    }
    {   // one toss of a brick = one noise, at its hardest contact; a ledge and then the street = two
        Loud l;
        int told = 0;
        float r = 0.0f;
        const auto until = [&](double from, double to) { for (double t = from; t < to; t += 0.016) { if (Due(l, t)) { r = l.best; Told(l, t); ++told; } } };
        NewFlight(l);
        Heard(l, 4.0f, {}, false, 1.0);
        until(1.0, 1.2);
        Heard(l, 7.0f, {}, false, 1.2);
        until(1.2, 1.5);
        Heard(l, 5.0f, {}, false, 1.5);
        Heard(l, 3.0f, {}, false, 1.7);
        until(1.7, 4.0);
        CHECK(told == 1 && r == 7.0f);
        Heard(l, 8.0f, {}, false, 4.0);
        until(4.0, 5.0);
        CHECK(told == 1);
        Heard(l, 25.0f, {}, true, 5.0);
        until(5.0, 6.0);
        CHECK(told == 2 && r == 25.0f);
        NewFlight(l);
        Heard(l, 0.2f, {}, false, 7.0);
        until(7.0, 8.0);
        CHECK(told == 2);
    }
    CHECK(IsLarge(16.0f, 6.0f, 10.0f) && !IsLarge(2.3f, 12.0f, 15.0f) && !IsLarge(20.0f, 0.5f, 9.0f));
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
