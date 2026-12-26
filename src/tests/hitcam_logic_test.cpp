// hitcam_logic_test.cpp - the [HITCAM] probe's arithmetic (hitcam_logic.h).
#include "../ovr2xr/hitcam_logic.h"

#include <cmath>
#include <cstdio>

using namespace dlvr::hitcam;

static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    const float cby = 0.0f, sby = 1.0f;   // the body turned 90 deg: tracking +x goes to world -z (as TrackingToWorld has it)
    // the player walks 1 m and the eye goes with the feet: nothing left
    CHECK(Len(Excess({ 0, 1.6f, 0 }, { 0, 0, 0 }, { 0, 1.7f, 0 }, { 1, 1.6f, 0 }, { 1, 0, 0 }, { 0, 1.7f, 0 }, 1.0f, 0.0f)) < 1e-5f);
    // the real head leans 0.1 m (tracking +x) and the eye follows it through the turned map: nothing left
    const V3 lean = TurnStep({ 0.1f, 0, 0 }, cby, sby);
    CHECK(std::fabs(lean.x) < 1e-6f && std::fabs(lean.z + 0.1f) < 1e-6f);
    CHECK(Len(Excess({ 0, 1.6f, 0 }, {}, { 0, 1.7f, 0 }, { lean.x, 1.6f, lean.z }, {}, { 0.1f, 1.7f, 0 }, cby, sby)) < 1e-5f);
    // the game's reaction throws the eye 6 cm back while the feet and the head stay: all of it is the jolt
    CHECK(std::fabs(Len(Excess({ 0, 1.6f, 0 }, {}, { 0, 1.7f, 0 }, { 0, 1.6f, 0.06f }, {}, { 0, 1.7f, 0 }, 1.0f, 0.0f)) - 0.06f) < 1e-5f);
    // yaw steps wrap
    CHECK(std::fabs(YawStepDeg(1.0f, 0.0f, 0.0f, 1.0f) - 90.0f) < 1e-3f);
    CHECK(std::fabs(YawStepDeg(std::cos(3.1f), std::sin(3.1f), std::cos(-3.1f), std::sin(-3.1f)) - (6.2831853f - 6.2f) * 57.29578f) < 1e-2f);
    // a stagger counts, a death, none and not-read do not
    CHECK(IsHitReaction(0) && IsHitReaction(1) && IsHitReaction(9) && IsHitReaction(20));
    CHECK(!IsHitReaction(-1) && !IsHitReaction(-99) && !IsHitReaction(10) && !IsHitReaction(19));
    // ---- S1c: drift or back-and-forth ----
    const auto near_ = [](float a, float b, float e) { return std::fabs(a - b) <= e; };
    static constexpr float kPi2 = 6.2831853f;
    const V3 w = TurnStep({ 0.1f, 0.2f, 0.3f }, 0.6f, 0.8f), bk = ToBody(w, 0.6f, 0.8f);
    CHECK(near_(bk.x, 0.1f, 1e-5f) && near_(bk.y, 0.2f, 1e-5f) && near_(bk.z, 0.3f, 1e-5f));
    const auto run = [](Splitter& s, float ms, auto at) { for (float t = 0.0f; t <= ms; t += 10.0f) { s.Step(at(t / 1000.0f), t > 0.0f ? 10.0f : 0.0f, 0.02f, 0.001f); } };
    {   // a steady pull of 200 mm in a second: all drift, no turn
        Splitter s;
        run(s, 1000.0f, [](float t) { return V3{ 0.2f * t, 0, 0 }; });
        const Split x = s.Take();
        CHECK(near_(x.ms, 1000.0f, 0.1f) && near_(x.driftM[0], 0.2f, 1e-4f) && x.backM[0] < 1e-4f && !x.turns[0] && x.swingMax[0] == 0.0f && x.Ran());
    }
    {   // a 5 Hz shake of 20 mm to each side: no drift, ten turns, 40 mm swings
        Splitter s;
        run(s, 1000.0f, [](float t) { return V3{ 0, 0.02f * std::sin(kPi2 * 5.0f * t), 0 }; });
        const Split x = s.Take();
        CHECK(x.driftM[1] < 1e-3f && near_(x.backM[1], 0.4f, 0.01f) && x.turns[1] == 10 && near_(x.swingMax[1], 0.04f, 0.001f) && x.Swing(1) > 0.03f && !x.turns[0]);
    }
    {   // both at once come apart
        Splitter s;
        run(s, 1000.0f, [](float t) { return V3{ 0, 0, 0.1f * t + 0.02f * std::sin(kPi2 * 5.0f * t) }; });
        const Split x = s.Take();
        CHECK(near_(x.driftM[2], 0.1f, 1e-3f) && x.backM[2] > 0.25f && x.turns[2] == 10);
    }
    {   // trembling under 3 mm is no turn; one knock out and back is one turn
        Splitter s, o;
        run(s, 1000.0f, [](float t) { return V3{ 0.001f * std::sin(kPi2 * 8.0f * t), 0, 0 }; });
        CHECK(!s.Take().turns[0]);
        run(o, 1000.0f, [](float t) { return V3{ t < 0.5f ? 0.1f * t : 0.1f * (1.0f - t), 0, 0 }; });
        const Split x = o.Take();
        CHECK(x.turns[0] == 1 && near_(x.swingMax[0], 0.05f, 0.002f) && near_(x.swingSum[0], 0.05f, 0.002f));
    }
    {   // a break: the jump over it is nothing; a piece taken in the middle of a pull goes on with nothing lost
        Splitter s;
        run(s, 100.0f, [](float) { return V3{ 0, 0, 0 }; });
        s.Break();
        run(s, 100.0f, [](float) { return V3{ 0.4f, 0, 0 }; });
        Split x = s.Take();
        CHECK(x.driftM[0] == 0.0f && x.backM[0] == 0.0f && !x.turns[0] && s.Ms() == 0.0f);
        Splitter p;
        p.Step({ 0, 0, 0 }, 0, 0, 0); p.Step({ 0.1f, 0, 0 }, 10, 0, 0);
        const Split first = p.Take();
        p.Step({ 0.2f, 0, 0 }, 10, 0, 0);
        x = p.Take();
        CHECK(near_(first.driftM[0], 0.1f, 1e-5f) && near_(x.driftM[0], 0.1f, 1e-5f));
    }
    {   // five calm seconds at most, the running ones apart
        Calm c;
        CHECK(c.Sum(false).ms == 0.0f && c.Sum(false).PerS(1.0f) == 0.0f);
        Split still, ran;
        still.ms = ran.ms = 1000.0f;
        ran.feetM = 4.0f;
        for (int i = 0; i < 7; ++i) { c.Put(still); }
        c.Put(ran); c.Put(ran);
        ran.ms = 16.0f;
        c.Put(ran);   // too short to count
        CHECK(c.Sum(false).ms == 5000.0f && c.Sum(true).ms == 2000.0f && near_(c.Sum(true).PerS(c.Sum(true).feetM), 4.0f, 1e-4f));
    }
    std::printf("hitcam: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
