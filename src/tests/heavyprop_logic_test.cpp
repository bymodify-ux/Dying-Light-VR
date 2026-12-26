// heavyprop_logic_test.cpp - checks for heavyprop_logic.h (Round C).
#include "../ovr2xr/heavyprop_logic.h"
#include <cstdio>

using namespace heavy;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }

int main()
{
    // ---- shapes ----
    { const float s[3] = { 0.58f, 0.88f, 0.58f }; const Shape h = ClassifyShape(s);   // a standing 50 gal drum
      CHECK(h.kind == Kind::Round); CHECK(h.axis == 1); CHECK(Near(h.radius, 0.29f)); CHECK(Near(h.length, 0.88f)); }
    { const float s[3] = { 0.4f, 0.4f, 1.3f }; const Shape h = ClassifyShape(s);      // a tank modelled lying along z
      CHECK(h.kind == Kind::Round); CHECK(h.axis == 2); CHECK(Near(h.radius, 0.2f)); }
    { const float s[3] = { 1.2f, 0.35f, 0.36f }; const Shape h = ClassifyShape(s);    // along x
      CHECK(h.kind == Kind::Round); CHECK(h.axis == 0); }
    { const float s[3] = { 0.3f, 0.32f, 0.31f }; const Shape h = ClassifyShape(s);    // a bucket: all alike -> up axis
      CHECK(h.kind == Kind::Round); CHECK(h.axis == 1); }
    { const float s[3] = { 0.45f, 3.0f, 0.08f }; const Shape h = ClassifyShape(s);    // a ladder: nothing alike
      CHECK(h.kind == Kind::Box); CHECK(Near(h.length, 3.0f)); }
    { const float s[3] = { 0.04f, 0.04f, 0.5f }; const Shape h = ClassifyShape(s);    // a pipe 4 cm across: too thin to roll
      CHECK(h.kind == Kind::Box); }
    { const float s[3] = { 0.0f, 1.0f, 1.0f }; CHECK(ClassifyShape(s).kind == Kind::Box); }
    { const float s[3] = { NAN, 1.0f, 1.0f }; CHECK(ClassifyShape(s).kind == Kind::Box); }

    // ---- names ----
    CHECK(NameSaysRound("barrel_oil_red_a") == 1); CHECK(NameSaysRound("Propane_Tank_Big") == 1); CHECK(NameSaysRound("gas_canister") == 1);
    CHECK(NameSaysRound("wooden_crate_02") == 0); CHECK(NameSaysRound("box_cardboard") == 0); CHECK(NameSaysRound("rock_03") == -1);
    CHECK(NameSaysRound("") == -1); CHECK(NameSaysRound(nullptr) == -1);
    { const float s[3] = { 0.5f, 0.5f, 0.8f }; const Shape h = ClassifyShape(s);
      CHECK(Rollable(h, "barrel_a")); CHECK(!Rollable(h, "crate_big")); CHECK(!Rollable(h, "rock_03")); CHECK(Rollable(h, "")); }
    { const float s[3] = { 0.45f, 3.0f, 0.08f }; CHECK(!Rollable(ClassifyShape(s), "barrel")); }

    // ---- the point grip ----
    GripConfig gc;
    { const GripForce g = PointGrip(gc, { 0.0f, 0.05f, 0.0f }, {}, 40.0f);   // 5 cm up: 130 N up
      CHECK(!g.slipped); CHECK(Near(g.f.y, 130.0f, 0.5f)); CHECK(!g.capped); CHECK(g.load > 0.3f && g.load < 0.32f); }
    { const GripForce g = PointGrip(gc, { 0.0f, 0.3f, 0.0f }, {}, 200.0f);   // far: capped at the hand's strength
      CHECK(g.capped); CHECK(Near(Len(g.f), gc.handCapN, 0.5f)); CHECK(Near(g.load, 1.0f)); }
    { const GripForce g = PointGrip(gc, { 0.0f, 0.0f, 0.5f }, {}, 30.0f); CHECK(g.slipped); }
    { const GripForce g = PointGrip(gc, {}, { 0.0f, 0.0f, 1.0f }, 30.0f);      // the point moving away: damped back
      CHECK(g.f.z < 0.0f); }
    { const GripForce a = PointGrip(gc, {}, { 0.0f, 0.0f, 1.0f }, 60.0f), b = PointGrip(gc, {}, { 0.0f, 0.0f, 1.0f }, 600.0f);
      CHECK(Near(a.f.z, b.f.z));   }  // the damper's mass is capped
    { const GripForce g = PointGrip(gc, { NAN, 0.0f, 0.0f }, {}, 30.0f); CHECK(g.slipped); }
    { const GripForce g = PointGrip(gc, {}, {}, 0.0f); CHECK(g.slipped); }
    // sag: a 40 kg end on one hand settles where k x = m g / 2 (196 N) -> 7.5 cm
    { const float load = 40.0f * 9.81f * 0.5f; CHECK(Near(load / gc.stiffness, 0.0755f, 0.001f)); CHECK(load < gc.handCapN); }

    // ---- rolling ----
    RollConfig rc;
    const V3 axX = { 1.0f, 0.0f, 0.0f };   // lying along x: a +x spin carries it along x cross up = +z
    { RollState s{ {}, { 4.0f, 0.0f, 0.0f } };   // spinning in place on the ground (r 0.3): starts to travel along +z
      const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f);
      CHECK(r.rolling); CHECK(r.v.z > 0.0f); CHECK(r.w.x < 4.0f); CHECK(Near(r.v.x, 0.0f)); CHECK(Near(r.v.y, 0.0f)); }
    { RollState s{ { 0.0f, 0.0f, 2.0f }, {} };   // sliding across its axis: starts to spin +x
      const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f);
      CHECK(r.rolling); CHECK(r.w.x > 0.0f); CHECK(r.v.z < 2.0f); }
    { RollState s{ { 0.0f, 0.0f, 1.2f }, { 4.0f, 0.0f, 0.0f } };   // already rolling without slip (1.2 = 4 x 0.3): only slowed
      const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f);
      CHECK(r.rolling); CHECK(r.v.z < 1.2f && r.v.z > 1.19f); CHECK(Near(r.speed, 1.2f - rc.resistance * 9.81f * 0.011f, 1e-3f)); }
    { RollState s{ { 0.0f, 0.0f, -1.2f }, { 4.0f, 0.0f, 0.0f } };   // standing upright (axis = up): not rolling
      const RollResult r = Roll(rc, s, { 0.0f, 1.0f, 0.0f }, 0.3f, 0.011f); CHECK(!r.rolling); CHECK(Near(r.v.z, -1.2f)); }
    { RollState s{ { 0.0f, 0.0f, -1.0f }, {} };   // tilted 20 deg: still rolls
      const RollResult r = Roll(rc, s, Norm({ 0.94f, 0.342f, 0.0f }), 0.3f, 0.011f); CHECK(r.rolling); }
    { RollState s{ { 0.0f, 0.0f, -1.0f }, {} };   // tilted 45: no
      CHECK(!Roll(rc, s, Norm({ 1.0f, 1.0f, 0.0f }), 0.3f, 0.011f).rolling); }
    { RollState s{ { 0.01f, 0.0f, 0.01f }, { 0.01f, 0.0f, 0.0f } };   // at rest: left alone
      CHECK(!Roll(rc, s, axX, 0.3f, 0.011f).rolling); }
    { RollState s{ { 3.0f, 0.0f, 0.0f }, {} };   // sliding ALONG its axis: not rolling motion, untouched along x
      const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f); CHECK(Near(r.v.x, 3.0f)); }
    { // repeated updates converge to no-slip and keep slowing on the flat
      RollState s{ { 0.0f, 0.0f, 2.0f }, {} };
      for (int i = 0; i < 200; ++i) { const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f); s.v = r.v; s.w = r.w; }
      CHECK(Near(s.v.z, s.w.x * 0.3f, 0.02f)); CHECK(s.v.z < 2.0f * 1.0f / 1.5f); CHECK(s.v.z > 0.3f); }
    { // with no push it eventually stops (resistance)
      RollState s{ { 0.0f, 0.0f, 0.5f }, { 0.5f / 0.3f, 0.0f, 0.0f } };
      bool stopped = false;
      for (int i = 0; i < 3000 && !stopped; ++i) { const RollResult r = Roll(rc, s, axX, 0.3f, 0.011f); if (!r.rolling) { stopped = true; } s.v = r.v; s.w = r.w; }
      CHECK(stopped); }
    { RollState s{ { NAN, 0.0f, 0.0f }, {} }; CHECK(!Roll(rc, s, axX, 0.3f, 0.011f).rolling); }
    { RollState s{ { 0.0f, 0.0f, -1.0f }, {} }; CHECK(!Roll(rc, s, axX, 0.0f, 0.011f).rolling); CHECK(!Roll(rc, s, axX, 0.3f, 0.0f).rolling); }

    // ---- rolling through ----
    CHECK(Near(RollThroughKeep(200.0f, 70.0f, true), 200.0f / 217.5f));    // a felled zombie: keeps 92 %
    CHECK(Near(RollThroughKeep(200.0f, 70.0f, false), 200.0f / 270.0f));   // a standing one: 74 %
    CHECK(RollThroughKeep(200.0f, 150.0f, false) < 0.6f);                   // a large enemy stops it more
    CHECK(RollThroughKeep(10.0f, 70.0f, false) < 0.15f);                    // a bucket bounces off
    CHECK(Near(RollThroughKeep(0.0f, 70.0f, true), 0.0f));

    // ---- holds ----
    CHECK(HoldFor(12.0f, 20.0f, 420.0f) == Hold::Light);
    CHECK(HoldFor(45.0f, 20.0f, 420.0f) == Hold::Point);
    CHECK(HoldFor(170.0f, 20.0f, 420.0f) == Hold::Point);          // 834 N per end: two hands hold an end
    CHECK(HoldFor(200.0f, 20.0f, 420.0f) == Hold::TooHeavyToLift); // the oil drum
    CHECK(HoldFor(0.0f, 20.0f, 420.0f) == Hold::Point);

    // ---- Round D: weight ----
    CHECK(WeightClassOfType(-1) == 0); CHECK(WeightClassOfType(11) == 1); CHECK(WeightClassOfType(13) == 2);
    CHECK(WeightClassOfType(15) == 3); CHECK(WeightClassOfType(16) == 4); CHECK(WeightClassOfType(17) == 4); CHECK(WeightClassOfType(99) == 2);
    CHECK(ToolMassKg(16) > ToolMassKg(13)); CHECK(ToolMassKg(13) > ToolMassKg(11));
    {   // a 200 kg drum: a knife barely moves it, the rebar-concrete a little, a thrown 9 kg propane tank more
        const float knife = StrikeDv(ToolMassKg(11), 200.0f, 6.0f), sledge = StrikeDv(ToolMassKg(16), 200.0f, 6.0f), tank = StrikeDv(9.0f, 200.0f, 8.0f);
        CHECK(knife < 0.05f); CHECK(sledge > 0.2f && sledge < 0.3f); CHECK(tank > sledge); CHECK(tank < 0.5f);
        // a can (0.5 kg) hit by a hand flies off faster than the hand (restitution)
        CHECK(StrikeDv(1.5f, 0.5f, 3.0f) > 2.5f);
    }
    CHECK(StrikeImpulse(0.0f, 10.0f, 3.0f) == 0.0f); CHECK(StrikeImpulse(1.0f, 10.0f, -3.0f) == 0.0f); CHECK(StrikeImpulse(1.0f, 10.0f, NAN) == 0.0f);
    {   // swept ball vs box
        const float mn[3] = { 0.0f, 0.0f, 0.0f }, mx[3] = { 1.0f, 1.0f, 1.0f };
        float t = -1.0f; V3 p;
        CHECK(SweepBox({ -1.0f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f }, 0.1f, mn, mx, &t, &p)); CHECK(Near(t, 0.9f / 1.5f, 1e-3f)); CHECK(Near(p.x, 0.0f, 1e-3f));
        CHECK(!SweepBox({ -1.0f, 2.0f, 0.5f }, { 0.5f, 2.0f, 0.5f }, 0.1f, mn, mx, &t, &p));   // passes above
        CHECK(SweepBox({ -1.0f, 1.05f, 0.5f }, { 0.5f, 1.05f, 0.5f }, 0.1f, mn, mx, &t, &p));  // grazes the top within r
        CHECK(SweepBox({ 0.5f, 0.5f, 0.5f }, { 0.6f, 0.5f, 0.5f }, 0.1f, mn, mx, &t, &p)); CHECK(Near(t, 0.0f));   // already inside
        CHECK(!SweepBox({ -1.0f, 0.5f, 0.5f }, { -0.5f, 0.5f, 0.5f }, 0.1f, mn, mx, &t, &p));  // stops short
    }
    {   // a blast at (0, 1, 0) throwing three bodies outward
        const V3 c = { 0.0f, 1.0f, 0.0f };
        const V3 pos[4] = { { 2.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 3.0f }, { -1.5f, 1.5f, -1.5f }, { 5.0f, 0.0f, 0.0f } };
        V3 dv[4];
        for (int i = 0; i < 3; ++i) { dv[i] = Mul(Norm(Sub(pos[i], c)), 8.0f); }
        dv[3] = { 0.0f, 0.0f, 1.0f };   // a body that barely moved: ignored
        const float m[4] = { 5.0f, 10.0f, 20.0f, 50.0f };
        const Blast b = FindBlast(pos, dv, m, 4);
        CHECK(b.found); CHECK(b.n == 3); CHECK(Near(b.centre.x, 0.0f, 0.02f)); CHECK(Near(b.centre.y, 1.0f, 0.02f)); CHECK(Near(b.centre.z, 0.0f, 0.02f));
        CHECK(Near(b.impulse, (5.0f + 10.0f + 20.0f) * 8.0f / 3.0f, 0.1f));
        CHECK(BlastImpulseAt(b, b.meanDist) > 0.99f * b.impulse && BlastImpulseAt(b, b.meanDist) < 1.01f * b.impulse);
        CHECK(BlastImpulseAt(b, 2.0f * b.meanDist) < 0.3f * b.impulse);
        CHECK(Near(BlastImpulseAt(b, 0.05f), 3.0f * b.impulse, 0.01f));
        CHECK(BlastImpulseAt(b, 9.0f) == 0.0f);
    }
    {   // two bodies thrown the same way (a swing through two props): parallel lines - no blast
        const V3 pos[2] = { { 0.0f, 1.0f, 0.0f }, { 0.5f, 1.0f, 0.0f } }, dv[2] = { { 0.0f, 0.0f, 6.0f }, { 0.0f, 0.0f, 6.0f } };
        const float m[2] = { 5.0f, 5.0f };
        CHECK(!FindBlast(pos, dv, m, 2).found);
    }
    {   // bodies flying TOWARD a point (an implosion / a pull): no blast
        const V3 pos[2] = { { 2.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 2.0f } }, dv[2] = { { -6.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -6.0f } };
        const float m[2] = { 5.0f, 5.0f };
        CHECK(!FindBlast(pos, dv, m, 2).found);
    }
    {   const V3 pos[1] = { { 1.0f, 1.0f, 0.0f } }, dv[1] = { { 8.0f, 0.0f, 0.0f } }; const float m[1] = { 5.0f };
        CHECK(!FindBlast(pos, dv, m, 1).found); }

    // ---- contact with the object's shape ----
    {
        const float mn[3] = { -0.3f, 0.0f, -0.3f }, mx[3] = { 0.3f, 0.9f, 0.3f };   // a standing drum, r 0.3, axis y
        V3 cp, n;
        float d = LocalContact(mn, mx, true, 1, { 0.5f, 0.45f, 0.0f }, &cp, &n);   // beside it
        CHECK(Near(d, 0.2f)); CHECK(Near(cp.x, 0.3f)); CHECK(Near(n.x, 1.0f));
        d = LocalContact(mn, mx, true, 1, { 0.25f, 0.45f, 0.25f }, &cp, &n);       // beside a box corner but OUTSIDE the cylinder
        CHECK(d > 0.0f); CHECK(Near(d, std::sqrt(0.125f) - 0.3f, 1e-3f));
        d = LocalContact(mn, mx, true, 1, { 0.25f, 0.45f, 0.0f }, &cp, &n);        // 5 cm into the side
        CHECK(Near(d, -0.05f)); CHECK(Near(n.x, 1.0f));
        d = LocalContact(mn, mx, true, 1, { 0.0f, 0.88f, 0.0f }, &cp, &n);         // just under the lid
        CHECK(Near(d, -0.02f)); CHECK(Near(n.y, 1.0f));
        d = LocalContact(mn, mx, true, 1, { 0.0f, 1.2f, 0.5f }, &cp, &n);          // above and beyond the rim
        CHECK(Near(cp.y, 0.9f)); CHECK(Near(cp.z, 0.3f)); CHECK(Near(d, std::sqrt(0.09f + 0.04f), 1e-3f));
        d = LocalContact(mn, mx, false, -1, { 0.25f, 0.45f, 0.25f }, &cp, &n);     // as a box: inside, 5 cm from two sides
        CHECK(Near(d, -0.05f));
        d = LocalContact(mn, mx, false, -1, { 0.0f, -0.1f, 0.0f }, &cp, &n);       // under the box
        CHECK(Near(d, 0.1f)); CHECK(Near(n.y, -1.0f));
        // a weapon head (capsule r 0.06) swung level into the drum's top third: 3 cm in
        const CapsuleContact c = CapsuleVsShape(mn, mx, true, 1, { 0.6f, 0.7f, -0.2f }, { 0.33f, 0.7f, 0.0f }, 0.06f);
        CHECK(Near(c.pen, 0.03f, 1e-3f)); CHECK(Near(c.t, 1.0f)); CHECK(c.normal.x > 0.99f);
        const CapsuleContact miss = CapsuleVsShape(mn, mx, true, 1, { 0.6f, 0.7f, -0.2f }, { 0.6f, 0.7f, 0.2f }, 0.06f);
        CHECK(miss.pen < 0.0f);
    }

    // ---- a squeeze another layer holds back for a moment (test 43: the bucket that could not be taken again) ----
    {
        LatePress p;
        CHECK(!PressNow(p, false, false, 1000));
        CHECK(PressNow(p, true, false, 1010));      // free at once: taken at once, and only once
        CHECK(!PressNow(p, true, false, 1020));
        CHECK(!PressNow(p, false, false, 1030));
        CHECK(!PressNow(p, true, true, 2000));      // the limb search holds it back ...
        CHECK(!PressNow(p, true, true, 2100));
        CHECK(PressNow(p, true, false, 2150));      // ... and gives it up: the press still counts
        CHECK(!PressNow(p, true, false, 2160));
        CHECK(!PressNow(p, false, false, 2200));
        CHECK(!PressNow(p, true, true, 3000));      // a holster keeps it: never a prop's
        CHECK(!PressNow(p, true, false, 3300));
        CHECK(!PressNow(p, false, false, 3400));
        CHECK(!PressNow(p, true, true, 4000));      // opened while held back: nothing
        CHECK(!PressNow(p, false, false, 4050));
        CHECK(!PressNow(p, false, false, 4060));
    }

    // ---- grab-anywhere ----
    CHECK(Near(RegripSlide(0.10f, -0.15f, 0.60f), 0.10f));     // pull it 10 cm: it slides 10 cm
    CHECK(Near(RegripSlide(-1.0f, -0.15f, 0.60f), -0.56f));    // pulled back hard: the hand ends 4 cm from the far (head) end
    CHECK(Near(RegripSlide(1.0f, -0.15f, 0.60f), 0.11f));      // pulled forward hard: the hand ends 4 cm from the butt
    CHECK(Near(RegripSlide(0.2f, 0.0f, 0.05f), 0.0f));         // no room on a tiny item
    CHECK(Near(RegripSlide(NAN, -0.15f, 0.6f), 0.0f));

    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_n, g_fail);
    return g_fail ? 1 : 0;
}
