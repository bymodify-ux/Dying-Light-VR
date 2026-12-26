// bodydrag_logic_test.cpp - checks for bodydrag_logic.h (B4: the whole-ragdoll drag).
#include "../ovr2xr/bodydrag_logic.h"
#include <cstdio>
#include <initializer_list>

using namespace bodydrag;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-3f) { return std::fabs(a - b) <= e; }

// PX3: a limb (8.2 kg) on the rest of the body (82 kg, lying on the ground) by a stiff joint; the hand closes `lead` off its skin and walks at `mps`. The solver
// steps at 50 Hz and adds up what the updates give. Returns the limb's hardest jerk from `from` seconds on.
struct Drag { float jerk = 0.0f, gap = 9.0f; };
static Drag DragIt(float hz, float lead, float mps, bool old, float from)
{
    float x[2] = {}, v[2] = {}, F[2] = {}, was = 0.0f, acc = 0.0f, prevX = 0.0f;
    const float m[2] = { 8.2f, 82.0f }, h = 0.02f, dt = 1.0f / hz;
    Drag o;
    Cfg c;
    if (old) { c.grabShare = 0.5f; c.grabDamp = 1.0e6f; }   // the damping by the spring's share, as it was
    for (int n = 0; n * dt < 3.0f; ++n) {
        const float t = n * dt, hand = lead + mps * t;
        if (n) {
            const Body b[2] = { { m[0], {}, { v[0], 0, 0 } }, { m[1], {}, { v[1], 0, 0 } } };
            const float pt[3] = { x[0], 0, 0 }, pv[3] = { (x[0] - prevX) / dt, 0, 0 }, to[3] = { hand - (old ? 0.0f : lead * ComeIn(t)), 0, 0 }, hv[3] = { mps, 0, 0 };
            const Out d = Drive(b, 2, 0, pt, pv, to, hv, c);
            for (int i = 0; i < 2; ++i) { F[i] += d.f[i][0] * (old ? 1.0f : ShareOf(dt)); }
        }
        prevX = x[0];
        for (acc += dt; acc >= h; acc -= h) {
            const float J = 9000.0f * (x[1] - x[0]) + 160.0f * (v[1] - v[0]), most = 300.0f * h / m[1], rub = std::fmax(-most, std::fmin(most, v[1]));
            v[0] += h * (F[0] + J) / m[0];
            v[1] += h * (F[1] - J) / m[1] - rub;
            for (int i = 0; i < 2; ++i) { x[i] += h * v[i]; F[i] = 0.0f; }
            if (t >= from) { o.jerk = std::fmax(o.jerk, std::fabs(v[0] - was) / h); }
            was = v[0];
        }
        o.gap = std::fabs(hand - x[0]);
    }
    return o;
}

int main()
{
    for (const float hz : { 60.0f, 72.0f, 90.0f }) {
        for (const float lead : { 0.08f, 0.20f }) {
            const Drag was = DragIt(hz, lead, 0.0f, true, 1.5f), is = DragIt(hz, lead, 0.0f, false, 1.5f), walkWas = DragIt(hz, lead, 0.6f, true, 0.0f), walk = DragIt(hz, lead, 0.6f, false, 0.0f);
            std::printf("  %.0f Hz, %.0f cm: held still %.0f -> %.0f m/s2 | dragged %.0f -> %.0f m/s2, the gap at the end %.0f -> %.0f cm\n", hz, lead * 100, was.jerk, is.jerk, walkWas.jerk, walk.jerk, walkWas.gap * 100, walk.gap * 100);
            CHECK(is.jerk < 10.0f && is.jerk < 0.2f * was.jerk);
            CHECK(walk.jerk < 0.8f * walkWas.jerk && walk.gap < 0.15f);
        }
    }
    {   // the damping: the whole pull is the same, the light limb's part no more than its mass can take
        Body b2[2] = { { 8.2f, {}, {} }, { 82.0f, {}, {} } };
        const float o3[3] = {}, hv[3] = { 0.1f, 0, 0 };
        Cfg c2;
        const Out d = Drive(b2, 2, 0, o3, o3, o3, hv, c2);
        CHECK(!d.capped && Near(d.mag, 90.2f * 2.0f * 6.2831853f * c2.hz * 0.1f, 0.5f));
        CHECK(d.f[0][0] / 8.2f * 0.02f <= 0.1f);
        CHECK(ComeIn(0.0f) == 1.0f && ComeIn(1.0f) < 0.01f && Near(ShareOf(1.0f / 60.0f), 1.0f));
    }
    // the biter: 14 bodies, 90 kg (test 35's masses)
    const float mk[14] = { 8.2f, 8.2f, 8.2f, 5.5f, 8.2f, 8.2f, 5.5f, 2.7f, 8.2f, 8.2f, 5.5f, 2.7f, 5.5f, 5.5f };
    Body b[14] = {};
    float M = 0.0f;
    for (int i = 0; i < 14; ++i) { b[i].m = mk[i]; M += mk[i]; }
    const float z[3] = { 0, 0, 0 };
    Cfg c;
    // a small error (2 cm, at rest): under the cap, the whole mass x w^2 x e, half on the grabbed body
    {
        const float hand[3] = { 0.02f, 0, 0 };
        const Out o = Drive(b, 14, 6, z, z, hand, z, c);
        const float w = 6.2831853f * c.hz, want = M * w * w * 0.02f;
        CHECK(Near(o.massKg, M));
        CHECK(!o.capped && Near(o.wantN, want, 0.5f));
        CHECK(Near(o.mag, want, 0.5f));
        CHECK(Near(o.f[6][0], want * c.grabShare, 0.5f));
        CHECK(o.f[0][0] > o.f[7][0]);   // the rest by mass: 8.2 kg pulled harder than 2.7 kg
        CHECK(o.f[6][1] == 0.0f && o.f[6][2] == 0.0f);
    }
    // test 36's trail (0.6 m): the PD asks for far more than an arm has - capped at maxN, total = maxN
    {
        const float hand[3] = { 0.6f, 0, 0 };
        const Out o = Drive(b, 14, 4, z, z, hand, z, c);   // an upper arm (8.2 kg: its 350 N share is under its own 492 N cap)
        CHECK(o.capped && o.wantN > c.maxN);
        CHECK(Near(o.mag, c.maxN, 1.0f));
        CHECK(o.mag > 654.0f);   // more than the old spring's whole cap on one body
        // no body above its own cap
        for (int i = 0; i < 14; ++i) { CHECK(Len(o.f[i]) <= b[i].m * c.bodyMaxAccel + 1e-3f); }
    }
    // the grabbed light body (a hand, 2.7 kg): its own cap holds it (2.7 x 60 = 162 N), the rest still pulls
    {
        const float hand[3] = { 0.6f, 0, 0 };
        const Out o = Drive(b, 14, 7, z, z, hand, z, c);
        CHECK(Near(Len(o.f[7]), 2.7f * c.bodyMaxAccel, 0.01f));
        CHECK(o.mag < c.maxN);
    }
    // damping: no error, the hand moving away at 1 m/s -> a pull along the motion
    {
        const float hv[3] = { 0, 0, 1.0f };
        const Out o = Drive(b, 14, 6, z, z, z, hv, c);
        CHECK(o.total[2] > 0.0f && Near(o.total[0], 0.0f));
    }
    // the hold breaks past breakM: no force
    {
        const float hand[3] = { 1.0f, 0, 0 };
        const Out o = Drive(b, 14, 6, z, z, hand, z, c);
        CHECK(o.broken && o.mag == 0.0f && Near(o.errM, 1.0f));
    }
    // unknown grabbed body: all by mass; nothing / bad input
    {
        const float hand[3] = { 0.01f, 0, 0 };
        const Out o = Drive(b, 14, -1, z, z, hand, z, c);
        CHECK(Near(o.f[0][0] / 8.2f, o.f[7][0] / 2.7f, 1e-3f));
        CHECK(Drive(nullptr, 0, 0, z, z, hand, z, c).mag == 0.0f);
        Body none[2] = {};
        CHECK(Drive(none, 2, 0, z, z, hand, z, c).mag == 0.0f);
        Body one[1] = { { 3.0f, { 0, 0, 0 }, { 0, 0, 0 } } };
        const Out o1 = Drive(one, 1, 0, z, z, hand, z, c);   // a single body (a severed limb) takes it all
        const float w = 6.2831853f * c.hz;
        CHECK(Near(o1.f[0][0], 3.0f * w * w * 0.01f, 0.01f));
    }
    std::printf("bodydrag_logic: %d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
