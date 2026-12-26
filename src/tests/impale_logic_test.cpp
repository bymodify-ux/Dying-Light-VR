// impale_logic_test.cpp - R2 / R3 / R4's pure part, and the rows run in a little solver: does a thing really stay on a spike?
#include <cstdio>
#include "../ovr2xr/impale_logic.h"
#include "rowsim.h"

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace impale;
using rowsim::Box;

// a box of `kg` whose hole is at its bottom middle, on a bar in the world that points up along `axis`
static Spit Up(V3 tip, V3 axis, float in)
{
    Spit s;
    s.on = true;
    s.hole = { 0.0f, -0.15f, 0.0f };
    s.way = { 0.0f, 1.0f, 0.0f };
    s.tip = tip;
    s.axis = axis;
    s.holdN = 40.0f;
    s.holdNPerM = 1000.0f;
    s.inN = 100.0f;
    s.maxM = 0.30f;
    (void)in;
    return s;
}
static void Run(Body& a, Body* b, Spit& s, int steps, V3 pull = {}, bool gb = false)
{
    for (int i = 0; i < steps; ++i) {
        Row r[6];
        V3 o[6];
        Rows(s, a, b, 0.02f, r, o);
        rowsim::Push(a, a.pos, pull);
        const rowsim::Set st = { r, o, 6 };
        rowsim::Step(a, b, &st, 1, true, gb);
        Seat(s, Depth(s, a, b));
    }
}

int main()
{
    const V3 up = { 0, 1, 0 };
    // ---- a 10 kg crate that came down on a point standing up ----
    {
        Spit s0 = Up({ 0, 1, 0 }, up, 0);
        Body a = Box({ 0, 1.15f - 0.10f, 0 }, 10.0f, { 0.3f, 0.3f, 0.3f });   // 10 cm in
        CHECK(std::fabs(Depth(s0, a, nullptr) - 0.10f) < 1e-4f);
        CHECK(std::fabs(PullN(s0, 0.10f) - 140.0f) < 0.01f);
        Run(a, nullptr, s0, 100);
        CHECK(std::fabs(Depth(s0, a, nullptr) - 0.10f) < 0.01f);               // 98 N of weight against 240: it sits
        CHECK(Len(a.v) < 0.01f);
        Body light = a;
        Run(a, nullptr, s0, 50, { 0, 98.1f + 100.0f, 0 });                     // 100 N up along the bar: it stays
        CHECK(std::fabs(Depth(s0, a, nullptr) - 0.10f) < 0.01f);
        Run(a, nullptr, s0, 50, { 0, 98.1f + 200.0f, 0 });                     // 200 N: off it comes, and nothing holds it then
        CHECK(Depth(s0, a, nullptr) < 0.0f);
        Run(light, nullptr, s0, 100, { 300.0f, 98.1f, 0 });                    // 300 N sideways: not off, not through the bar
        CHECK(Depth(s0, light, nullptr) > 0.05f && Len(Sub(Add(light.pos, Rot(light.q, s0.hole)), V3{ 0, 0.9f, 0 })) < 0.06f);
    }
    // ---- its energy still drives it: 4 m/s, worth 20 cm ----
    {
        Spit s = Up({ 0, 1, 0 }, up, 0);
        s.goM = 0.20f;
        s.goMps = 4.0f;
        Body a = Box({ 0, 1.15f - 0.008f, 0 }, 10.0f, { 0.3f, 0.3f, 0.3f });   // stopped on the tip by the engine
        Run(a, nullptr, s, 12);
        CHECK(std::fabs(Depth(s, a, nullptr) - 0.20f) < 0.02f);
        s.goMps = 0.0f;
        Run(a, nullptr, s, 100);
        CHECK(std::fabs(Depth(s, a, nullptr) - 0.20f) < 0.02f);
        // never past the bar's own length
        Run(a, nullptr, s, 100, { 0, -2000.0f, 0 });
        CHECK(Depth(s, a, nullptr) < s.maxM + 0.03f);
    }
    // ---- a 12 kg part of a body on a bar that points sideways: it hangs there; on one that points down it slides off ----
    {
        Spit s = Up({ 0, 1, 0 }, { 0, 0, 1 }, 0);
        s.hole = { 0, 0, -0.1f };
        s.way = { 0, 0, 1 };
        Body a = Box({ 0, 1.0f, 0.1f - 0.15f }, 12.0f, { 0.3f, 0.3f, 0.2f });   // 15 cm in
        CHECK(std::fabs(Depth(s, a, nullptr) - 0.15f) < 1e-4f);
        Run(a, nullptr, s, 250);
        CHECK(Depth(s, a, nullptr) > 0.10f && a.pos.y > 0.93f);
        Spit d = Up({ 0, 1, 0 }, { 0, -1, 0 }, 0);
        d.hole = { 0, 0.15f, 0 };
        d.way = { 0, -1, 0 };
        d.holdNPerM = 100.0f;
        Body h = Box({ 0, 0.95f, 0 }, 40.0f, { 0.3f, 0.3f, 0.3f });             // hangs under it, 10 cm in, 392 N against 50
        CHECK(std::fabs(Depth(d, h, nullptr) - 0.10f) < 1e-4f);
        Run(h, nullptr, d, 60);
        CHECK(Depth(d, h, nullptr) < 0.0f);
    }
    // ---- carried: the crate on the barrel's own spike goes with the barrel, and both feel it ----
    {
        Spit s = Up({ 0, 0.5f, 0 }, up, 0);   // in the barrel's frame now
        s.carried = true;
        Body barrel = Box({ 0, 1, 0 }, 20.0f, { 0.6f, 0.9f, 0.6f });
        Body a = Box({ 0, 1.5f + 0.15f - 0.12f, 0 }, 10.0f, { 0.3f, 0.3f, 0.3f });
        CHECK(std::fabs(Depth(s, a, &barrel) - 0.12f) < 1e-4f);
        const float p0 = 0.0f;
        barrel.v = { 3, 0, 0 };
        for (int i = 0; i < 50; ++i) {
            Row r[6];
            V3 o[6];
            CHECK(Rows(s, a, &barrel, 0.02f, r, o));
            const rowsim::Set st = { r, o, 6 };
            rowsim::Step(a, &barrel, &st, 1, false, false);
            Seat(s, Depth(s, a, &barrel));
        }
        CHECK(std::fabs(a.v.x * 10.0f + barrel.v.x * 20.0f - 60.0f - p0) < 0.5f);   // no momentum from nowhere
        CHECK(std::fabs(Depth(s, a, &barrel) - 0.12f) < 0.03f);
        CHECK(Len(Sub(rowsim::VelAt(a, a.pos), rowsim::VelAt(barrel, a.pos))) < 0.2f);
    }
    // ---- a barrel that rolls at 2 m/s (7 rad/s) with a 3 kg thing on its side: it goes round with it for 3 seconds ----
    {
        Spit s = Up({ 0, 0.5f, 0 }, up, 0);
        s.carried = true;
        Body barrel = Box({ 0, 1, 0 }, 25.0f, { 0.6f, 0.6f, 0.9f });
        barrel.w = { 0, 0, 7 };
        Body a = Box({ 0, 1.5f + 0.15f - 0.12f, 0 }, 3.0f, { 0.3f, 0.3f, 0.3f });
        a.v = rowsim::VelAt(barrel, a.pos);
        a.w = barrel.w;
        float least = 1.0f;
        for (int i = 0; i < 150; ++i) {
            Row r[6];
            V3 o[6];
            Rows(s, a, &barrel, 0.02f, r, o);
            const rowsim::Set st = { r, o, 6 };
            rowsim::Step(a, &barrel, &st, 1, false, false);
            Seat(s, Depth(s, a, &barrel));
            least = std::fmin(least, Depth(s, a, &barrel));
        }
        CHECK(least > 0.09f);
        CHECK(barrel.w.z > 3.0f && barrel.w.z < 8.0f);
    }
    // ---- test 48's barrel: 28 kg, 37 cm deep. Our joint alone carries its weight; a bar of ANOTHER bundle a few cm inside it makes thousands of newtons ----
    {
        const V3 u = Norm({ 0.93f, 0.249f, 0.38f }), side = Norm(Cross(u, { 0, 1, 0 }));
        float at[2] = {};
        for (int k = 0; k < 2; ++k) {
            const float over = k ? 0.05f : 0.0f;
            Body a = Box(V3{}, 28.0f, { 0.58f, 0.89f, 0.58f });
            const V3 hole = Mul(Norm(Sub(u, Mul(V3{ 0, 1, 0 }, u.y))), -0.29f);
            Spit s;
            s.on = true;
            s.tip = { 0, 1, 0 };
            s.axis = u;
            s.hole = hole;
            s.way = u;
            s.holdN = 110.0f; s.holdNPerM = 1830.0f; s.inN = 60.0f;
            s.maxM = s.goM = 0.368f;
            s.goMps = 2.9f;
            s.turnNm = 200.0f;
            a.pos = Sub(Sub(s.tip, Mul(u, 0.01f)), hole);
            float sum = 0.0f;
            for (int i = 0; i < 300; ++i) {
                Row r[6], c[6];
                V3 o[6];
                Rows(s, a, nullptr, 0.02f, r, o);
                hold::NoRows(c);
                const V3 H = Add(a.pos, Rot(a.q, s.hole));
                const float in = over - Dot(Sub(H, s.tip), side);
                if (over > 0.0f && in > 0.0f) {   // the engine's contact: it pushes a fifth of the way out a step, with any force
                    c[0].l = side;
                    c[0].a = Cross(Mul(side, -0.25f), side);
                    c[0].c = 0.2f * in / 0.02f;
                    c[0].cfm = 1e-5f;
                    c[0].hi = 1e9f;
                }
                const rowsim::Set st[2] = { { r, o, 6 }, { c, nullptr, 1 } };
                float f[64];
                rowsim::Step(a, nullptr, st, 2, true, true, f);
                if (i == 12) { s.goMps = 0.0f; }
                Seat(s, Depth(s, a, nullptr));
                if (i >= 200) { sum += Len(Add(Add(Mul(r[0].l, f[0]), Mul(r[1].l, f[1])), Mul(r[2].l, f[2]))); }
            }
            at[k] = sum / 100.0f;
        }
        std::printf("test 48's barrel (%.0f N) on its bar: %.0f N by itself, %.0f N with another bundle's bar 5 cm in it\n", 28.0f * 9.81f, at[0], at[1]);
        CHECK(std::fabs(at[0] - 275.0f) < 10.0f && at[1] > 2500.0f);
        Strain n;
        CHECK(!Strained(n, at[0], 28.0f, 1000) && !Strained(n, at[0] + 600.0f, 28.0f, 2000));           // its weight, two hands at it: nothing to look for
        CHECK(!Strained(n, at[1], 28.0f, 3000) && Strained(n, at[1], 28.0f, 3300) && !Strained(n, at[0], 28.0f, 3400) && !Strained(n, at[1], 28.0f, 3500));
    }
    // ---- nothing is asked when anything is wrong ----
    {
        Row r[6];
        V3 o[6];
        Spit s = Up({ 0, 1, 0 }, up, 0);
        Body a = Box({ 0, 1.3f, 0 }, 10.0f, { 0.3f, 0.3f, 0.3f });
        CHECK(!Rows(s, a, nullptr, 0.02f, r, o) && r[2].hi == 0.0f);   // the point is out of it
        a.pos = { NAN, 1, 0 };
        CHECK(!Rows(s, a, nullptr, 0.02f, r, o));
        a = Box({ 0, 1.05f, 0 }, 10.0f, { 0.3f, 0.3f, 0.3f });
        s.axis = { 0, 0, 0 };
        CHECK(!Rows(s, a, nullptr, 0.02f, r, o));
        s = Up({ 0, 1, 0 }, up, 0);
        s.on = false;
        CHECK(!Rows(s, a, nullptr, 0.02f, r, o));
    }
    // ---- how fast it came ----
    {
        Memory m;
        const V3 ax = { 0, 1, 0 };
        Note(m, { { 0, -5, 0 }, {}, {} }, 1.000);
        Note(m, { { 0, -0.1f, 0 }, {}, {} }, 1.005);                  // too soon after: not kept
        CHECK(std::fabs(Came(m, { {}, {}, {} }, {}, ax, 1.02).y + 5.0f) < 1e-5f);
        Note(m, { {}, {}, {} }, 1.03);
        CHECK(std::fabs(Came(m, { {}, {}, {} }, {}, ax, 1.04).y + 5.0f) < 1e-5f);
        CHECK(std::fabs(Came(m, { {}, {}, {} }, {}, ax, 1.12).y) < 1e-5f);   // long ago
        const V3 rim = At({ {}, { 0, 0, 2 }, {} }, { 0.5f, 0, 0 });      // a rolling barrel's rim moves though its middle stands
        CHECK(std::fabs(rim.y - 1.0f) < 1e-5f);
        CHECK(std::fabs(BlowKg(10.0f, 0.0f) - 10.0f) < 1e-5f && std::fabs(BlowKg(10.0f, 10.0f) - 5.0f) < 1e-5f);
    }
    // ---- PO1: the skip refuses only what Fastest would have refused ----
    {
        unsigned s = 12345u;
        const auto rnd = [&s](float lo, float hi) { s = s * 1664525u + 1013904223u; return lo + (hi - lo) * static_cast<float>(s >> 8) / 16777216.0f; };
        const auto rv = [&rnd](float m) { return V3{ rnd(-m, m), rnd(-m, m), rnd(-m, m) }; };
        int skipped = 0, wrong = 0;
        for (int i = 0; i < 20000; ++i) {
            const float m = i % 3 == 0 ? 0.3f : 0.05f;        // mostly still things, some that move
            Memory k;
            const double t = 2.0;
            Note(k, { rv(m), rv(m), rv(1.0f) }, t - 0.05);
            Note(k, { rv(m), rv(m), rv(1.0f) }, t - 0.025);
            const Motion now = { rv(m), rv(m), rv(1.0f) }, carrier = { rv(m), rv(m), rv(1.0f) };
            const V3 T = rv(1.0f), u = Norm(rv(1.0f));
            const bool moves = i % 2 == 0;
            const float cMps = moves ? Len(At(carrier, T)) : 0.0f;
            if (!TooSlow(cMps, FastestAt(k, now, T, t), 0.4f)) { continue; }
            ++skipped;
            const V3 v = Sub(moves ? At(carrier, T) : V3{}, Came(k, now, T, u, t));
            if (Dot(v, u) > 0.4f) { ++wrong; }
        }
        CHECK(skipped > 1000);
        CHECK(wrong == 0);
        Memory k;
        Note(k, { { 0, -3, 0 }, {}, {} }, 1.0);              // it fell fast 40 ms ago and the engine stopped it: not still
        CHECK(!TooSlow(0.0f, FastestAt(k, { {}, {}, {} }, {}, 1.04), 0.4f));
        CHECK(TooSlow(0.0f, FastestAt(k, { {}, {}, {} }, {}, 1.2), 0.4f));   // long ago: still
        CHECK(TooSlow(0.2f, 0.2f, 0.4f) && !TooSlow(0.25f, 0.2f, 0.4f));
        CHECK(NextTurn(0, 3, 8, true) == 3 && NextTurn(6, 3, 8, true) == 1 && NextTurn(5, 3, 8, false) == 0 && NextTurn(2, 0, 8, true) == 0 && NextTurn(1, 1, 0, true) == 0);
    }
    // ---- R4: two hands, and only two ----
    {
        const bool two[2] = { true, true }, one[2] = { true, false };
        const float far_[2] = { 0.3f, 0.3f }, near_[2] = { 0.02f, 0.02f }, in[2] = { -0.3f, 0.3f };
        CHECK(PullForceN(far_, one, 420.0f) < kOutN && PullForceN(far_, two, 420.0f) > kOutN && PullForceN(near_, two, 420.0f) < kOutN && PullForceN(in, two, 420.0f) < kOutN);
        Pull p;
        for (int i = 0; i < 400; ++i) { CHECK(!PullStep(p, 420.0f, false, 0.01f)); }
        int n = 0;
        while (!PullStep(p, 840.0f, true, 0.01f) && n < 500) { ++n; }
        CHECK(n > 50 && n < 70);
        p = Pull{};
        for (int i = 0; i < 50; ++i) { PullStep(p, 840.0f, true, 0.01f); }
        for (int i = 0; i < 30; ++i) { PullStep(p, 100.0f, true, 0.01f); }   // let up: it sits again
        CHECK(p.u < 0.01f);
        CHECK(std::fabs(Along({ 0, 0, 0 }, { 0, 2, 0 }, { 1, 0.5f, 0 }) - 0.25f) < 1e-5f && Along({ 0, 0, 0 }, { 0, 2, 0 }, { 0, 5, 0 }) == 1.0f);
    }
    std::printf("impale_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
