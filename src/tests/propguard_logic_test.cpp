// propguard_logic_test.cpp - checks for propguard_logic.h (F1: anchored props, the lift guard).
#include "../ovr2xr/propguard_logic.h"
#include <cstdio>

using namespace propguard;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// `secs` of motion at 20 Hz: height, vertical speed and energy as functions of time; counts the acts
struct Run { int hold = 0, rest = 0; };
template <class Y, class V, class E>
static Run Sim(Lift& l, float secs, Y y, V vy, E en, bool contact = true, bool touched = false)
{
    Run r;
    for (int i = 0; i <= static_cast<int>(secs * 20.0f); ++i) {
        const float t = i * 0.05f;
        Sample s;
        s.ms = 1000 + static_cast<uint64_t>(i) * 50;
        s.y = y(t);
        s.vy = vy(t);
        s.energy = en(t);
        s.contact = contact;
        s.touched = touched;
        const Act a = Step(l, s);
        if (a == Act::Hold) { ++r.hold; } else if (a == Act::Rest) { ++r.rest; }
    }
    return r;
}

int main()
{
    // ---- an anchored prop the game keeps starting: 60 ms apart = pinned at the 4th, 2 s apart = never ----
    {
        Restarts r;
        CHECK(!NeedsJoint(r, 1000) && !NeedsJoint(r, 1060) && !NeedsJoint(r, 1120) && NeedsJoint(r, 1180));
        Restarts s;
        for (int k = 0; k < 10; ++k) { CHECK(!NeedsJoint(s, 1000 + 2000ull * k)); }
        CHECK(!NeedsJoint(s, 19050) && s.n == 2);
    }
    // ---- the oriented box: a drum turned 90 deg about z (local x = world y), centre (10, 5, 0) ----
    {
        const float I[12] = { 0, 1, 0, -5, -1, 0, 0, 10, 0, 0, 1, 0 };   // R^T (p - t)
        const float mn[3] = { -0.45f, -0.65f, -0.45f }, mx[3] = { 0.45f, 0.65f, 0.45f };
        const float in[3] = { 10.6f, 5.0f, 0.0f };     // 0.6 along the drum's own length: inside
        const float above[3] = { 10.0f, 5.6f, 0.0f };  // 0.6 across it: outside (an unrotated box would call it inside)
        const float edge[3] = { 10.0f, 5.49f, 0.0f };  // 4 cm out: within the margin
        float o = 0;
        CHECK(InBox(I, mn, mx, in, kSpikeMarginM, &o) && o == 0.0f);
        CHECK(!InBox(I, mn, mx, above, kSpikeMarginM, &o) && std::fabs(o - 0.15f) < 1e-4f);
        CHECK(InBox(I, mn, mx, edge, kSpikeMarginM));
        const float flat[3] = { 0, 0, 0 };
        CHECK(!InBox(I, flat, flat, in, kSpikeMarginM));   // no box read: never anchored
    }
    CHECK(MayAnchor(true, false, false));
    CHECK(!MayAnchor(false, false, false));   // running: thrown onto a spike, not placed there
    CHECK(!MayAnchor(true, true, false));     // it ran before (the guard put it to rest on a spike)
    CHECK(!MayAnchor(true, false, true));     // a weapon
    auto zero = [](float) { return 0.0f; };
    // ---- floating up at 0.3 m/s in contact: held down after ~250 ms, at rest by the third time ----
    {
        Lift l;
        const Run r = Sim(l, 1.2f, [](float t) { return 0.3f * t; }, [](float) { return 0.3f; }, [](float) { return 0.045f; });
        CHECK(r.hold >= 2 && r.rest >= 1);
    }
    // creeping at 0.1 m/s: under the speed limit, caught by the 0.30 m total
    {
        Lift l;
        const Run r = Sim(l, 3.5f, [](float t) { return 0.1f * t; }, [](float) { return 0.1f; }, zero);
        CHECK(r.hold == 1 && r.rest == 0 && l.rose >= 0.30f);
    }
    // standing still, and sinking
    { Lift l; const Run r = Sim(l, 5.0f, zero, zero, zero); CHECK(r.hold == 0 && r.rest == 0); }
    { Lift l; const Run r = Sim(l, 3.0f, [](float t) { return -0.2f * t; }, [](float) { return -0.2f; }, zero); CHECK(r.hold == 0); }
    // ---- a drum rolling up a ramp pays with its speed: 3 m/s, slowing; all its energy (k = 0.5) goes into height ----
    {
        Lift l;
        auto y = [](float t) { const float v = 3.0f - 2.0f * t; return (9.0f - v * v) * 0.75f / 9.81f; };
        auto e = [](float t) { const float v = 3.0f - 2.0f * t; return 0.75f * v * v; };
        const Run r = Sim(l, 1.4f, y, [](float) { return 0.5f; }, e);
        CHECK(r.hold == 0 && r.rest == 0);
    }
    // ---- touched, or out of contact: never ----
    { Lift l; const Run r = Sim(l, 2.0f, [](float t) { return 0.5f * t; }, [](float) { return 0.5f; }, zero, true, true); CHECK(r.hold == 0); }
    { Lift l; const Run r = Sim(l, 2.0f, [](float t) { return 0.5f * t; }, [](float) { return 0.5f; }, zero, false); CHECK(r.hold == 0); }
    // a contact that flickers (every fourth sample) still counts
    {
        Lift l;
        int hold = 0;
        for (int i = 0; i < 30; ++i) {
            Sample s;
            s.ms = 1000 + static_cast<uint64_t>(i) * 50;
            s.y = 0.02f * static_cast<float>(i);
            s.vy = 0.4f;
            s.contact = i % 4 == 0;
            if (Step(l, s) != Act::None) { ++hold; }
        }
        CHECK(hold >= 1);
    }
    // a touch forgives earlier lifts
    {
        Lift l;
        l.times = 2;
        Sample s;
        s.ms = 1000;
        s.touched = true;
        s.contact = true;
        Step(l, s);
        CHECK(l.times == 0);
    }
    // energy: 2 m/s rolling without slip (r 0.45) = 1.5 x the linear half
    {
        const float v[3] = { 2, 0, 0 }, w[3] = { 0, 0, 2.0f / 0.45f };
        CHECK(std::fabs(Energy(v, w, 0.45f) - 3.0f) < 1e-3f);
    }
    CHECK(!(kTouches & kRoll) && !(kTouches & kMass) && (kTouches & kGrip));
    CHECK(WroteName(0)[0] == 'H' && WroteName(99)[0] == '?');
    // test 6 H2: the player's body and a zombie's ride are touches (the lift guard), but no wake of a pile by the player
    CHECK((kTouches & kBody) && (kTouches & kRide) && !(kPlayersOwn & kBody) && !(kPlayersOwn & kRide) && (kPlayersOwn & kGrip) && (kPlayersOwn & kKick) && (kPlayersOwn & kShove) && !(kPlayersOwn & kMass));
    CHECK(WroteName(10)[0] == 't' && WroteName(11)[0] == 'a' && WroteName(12)[0] == '?' && kWroteN == 12);
    std::printf("propguard_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
