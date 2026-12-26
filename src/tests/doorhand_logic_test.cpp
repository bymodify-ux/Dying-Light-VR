// doorhand_logic.h: the handle's place, the one tick, whose press it is, the push - with test 16's doors.
#include <cstdio>
#include "../ovr2xr/doorhand_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace doorhand;
int main()
{
    CHECK(IsHandlePart("bone_handle") && IsHandlePart("handleoffsetinside0") && IsHandlePart("handleoffsetoutside002"));
    CHECK(!IsHandlePart("dooroffsetoutside0") && !IsHandlePart("doorsoffsetinside0") && !IsHandlePart("hook") && !IsHandlePart(nullptr));
    // slums_door_b_open as logged (16:16:54): xform rows, the outside handle at (0.920, 1.189, -0.138)
    const float M[12] = { -1, 0, 0, 372.669f, 0, 1, 0, 128.477f, 0, 0, -1, 49.933f };
    const float l[3] = { 0.920f, 1.189f, -0.138f };
    float w[3], b[3];
    ToWorld(M, l, w);
    CHECK(std::fabs(w[0] - 371.749f) < 0.001f && std::fabs(w[1] - 129.666f) < 0.001f && std::fabs(w[2] - 50.071f) < 0.001f);
    ToLocal(M, w, b);
    CHECK(Dist(b, l) < 0.0001f);
    Leaf f;
    f.lo[0] = 0.0f; f.lo[1] = 0.0f; f.lo[2] = -0.063f; f.hi[0] = 1.100f; f.hi[1] = 2.300f; f.hi[2] = 0.029f;
    CHECK(f.Ok() && f.FreeAtHi());
    float e[3];
    EdgeHandle(f, e);
    CHECK(std::fabs(e[0] - 1.02f) < 0.001f && std::fabs(e[1] - 1.0f) < 0.001f);
    Leaf m = f;   // hung the other way round
    m.lo[0] = -1.1f; m.hi[0] = 0.0f;
    EdgeHandle(m, e);
    CHECK(!m.FreeAtHi() && std::fabs(e[0] + 1.02f) < 0.001f);
    CHECK(!Leaf{}.Ok());
    CHECK(BoxRule(1.0f, 0.4f, 0.10f) && !BoxRule(1.6f, 0.4f, 0.1f) && !BoxRule(1.0f, 0.2f, 0.1f) && !BoxRule(1.0f, 0.4f, 0.13f));
    {   // the tick: once per approach, never for a hand passing by
        Approach a; int ticks = 0; unsigned long long now = 1000;
        for (int i = 0; i < 100; ++i, now += 10) { ticks += a.Step(0.15f, 0.2f, true, now); }
        CHECK(ticks == 1);
        for (int i = 0; i < 20; ++i, now += 10) { ticks += a.Step(0.25f, 0.2f, true, now); }   // still near: the same approach
        for (int i = 0; i < 20; ++i, now += 10) { ticks += a.Step(0.10f, 0.2f, true, now); }
        CHECK(ticks == 1);
        for (int i = 0; i < 5; ++i, now += 10) { ticks += a.Step(0.50f, 0.2f, true, now); }
        for (int i = 0; i < 20; ++i, now += 10) { ticks += a.Step(0.10f, 0.2f, true, now); }
        CHECK(ticks == 2);
        Approach p; ticks = 0;
        for (int i = 0; i < 40; ++i, now += 10) { ticks += p.Step(0.10f, 1.5f, true, now); }   // fast
        for (int i = 0; i < 5; ++i, now += 10) { ticks += p.Step(0.10f, 0.3f, true, now); }     // slow for 50 ms
        ticks += p.Step(-1.0f, 0.3f, true, now);
        CHECK(ticks == 0);
        for (int i = 0; i < 20; ++i, now += 10) { ticks += p.Step(0.10f, 0.0f, false, now); }   // gripping
        for (int i = 0; i < 20; ++i, now += 10) { ticks += p.Step(0.10f, 0.0f, true, now); }    // lets go of the handle: no tick after the fact
        CHECK(ticks == 0);
    }
    {   // one poll = early, then late with the later owners known
        const auto poll = [](Press& p, bool down, bool ownE, bool ownL, bool cand, unsigned long long t) {
            const bool a = p.Step(down, ownE, cand, true, t);
            const bool z = p.Step(down, ownL || p.claim, cand, false, t);
            return a || z;
        };
        Press p;
        CHECK(!poll(p, false, false, false, true, 1000));
        CHECK(poll(p, true, false, true, true, 1010) && p.claim);           // at the handle: taken early, the loot query never gets it
        CHECK(!poll(p, true, false, false, true, 1020) && p.claim);         // once
        CHECK(!poll(p, false, false, false, true, 1030) && !p.claim);
        CHECK(!poll(p, true, true, true, true, 2000) && !p.claim);          // a holster has it
        CHECK(!poll(p, true, true, true, true, 2300) && !poll(p, true, false, false, true, 2310));   // and it is not given back later
        CHECK(!poll(p, false, false, false, false, 2320));
        CHECK(!poll(p, true, false, true, false, 3000));                    // pressed before the hand arrived, the limb query waits
        CHECK(!poll(p, true, false, true, true, 3100));
        CHECK(poll(p, true, false, false, true, 3150) && p.claim);          // free again, at the handle: it counts
        CHECK(!poll(p, false, false, false, false, 3200));
        CHECK(!poll(p, true, false, false, false, 4000) && !poll(p, true, false, false, true, 4260));   // 260 ms: too late
        CHECK(!poll(p, false, false, false, false, 4270));
        CHECK(!poll(p, true, false, false, false, 5000) && !poll(p, true, false, true, true, 5100));    // a prop took it meanwhile
    }
    {   // the push: 10 ms ticks, the hand from 0.30 m in front of the leaf into it
        const auto shove = [](Push& p, float mps, float walk, float from, float to, unsigned long long& now) {
            bool hit = false;
            float gap = from, own = 0.5f;
            for (; gap > to; now += 10) { hit = p.Step(true, gap, own, now) || hit; gap -= (mps + walk) * 0.01f; own -= mps * 0.01f; }
            return hit;
        };
        unsigned long long now = 1000;
        Push p;
        CHECK(shove(p, 1.2f, 0.0f, 0.30f, -0.05f, now));
        CHECK(!shove(p, 1.2f, 0.0f, 0.05f, -0.05f, now));      // not again before it has been clear of the leaf
        Push slow, walk, rest;
        CHECK(!shove(slow, 0.5f, 0.0f, 0.30f, -0.05f, now));
        CHECK(!shove(walk, 0.0f, 1.8f, 0.30f, -0.05f, now));   // walked up to it, the hand still: no
        CHECK(!shove(rest, 0.3f, 0.0f, 0.30f, 0.04f, now));    // laid on it, then a shove
        CHECK(shove(rest, 1.0f, 0.0f, 0.04f, -0.10f, now));
        Push off;
        CHECK(!off.Step(false, 0.3f, 0.5f, now) && !off.armed);
    }
    float gap = 0.0f;
    CHECK(FaceGap(f, 0.8f, 0.129f, &gap) && std::fabs(gap - 0.10f) < 0.001f);
    CHECK(FaceGap(f, -0.8f, -0.163f, &gap) && std::fabs(gap - 0.10f) < 0.001f);
    CHECK(!FaceGap(f, 0.0f, 0.2f, &gap));
    const float at[3] = { 0.9f, 1.2f, 0.1f }, hinge[3] = { 0.2f, 1.2f, 0.1f }, high[3] = { 0.9f, 2.2f, 0.1f };
    CHECK(HandleHalf(f, at) && !HandleHalf(f, hinge) && !HandleHalf(f, high));
    CHECK(!HoldOver(0.6f, 0.2f) && HoldOver(1.0f, 0.2f) && HoldOver(0.6f, 0.5f));
    std::printf("doorhand_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
