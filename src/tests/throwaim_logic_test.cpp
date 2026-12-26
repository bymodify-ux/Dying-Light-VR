// throwaim_logic_test.cpp - throwaim_logic.h: the aim help of a throw.
#include "../ovr2xr/throwaim_logic.h"
#include <cstdio>
using namespace throwaim;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static float Miss(V3 from, V3 v, const Target& t)     // fly it, step by step: how near it comes
{
    float best = 1e9f;
    V3 p = from;
    for (float s = 0.0f; s < 4.0f; s += 0.001f) {
        best = std::fmin(best, Len(Sub(p, Add(t.at, Mul(t.vel, s)))));
        p = Add(p, Mul(v, 0.001f));
        v.y -= kG * 0.001f;
    }
    return best;
}
int main()
{
    const V3 from = { 0, 1.4f, 0 };
    {   // a little wide and short of one at 10 m: it hits, as fast as it was thrown
        const Target t = { { 0.8f, 1.3f, -10.0f }, {} };
        const V3 v = { 0, 1.5f, -14.0f };
        const Aim a = Help(from, v, &t, 1);
        CHECK(a.i == 0 && Miss(from, a.v, t) < 0.05f && Miss(from, v, t) > 0.5f && std::fabs(Len(a.v) - Len(v)) < 0.01f && a.offDeg < kConeDeg);
    }
    {   // one that walks across
        const Target t = { { -0.5f, 1.3f, -12.0f }, { 1.2f, 0, 0 } };
        const Aim a = Help(from, { 0, 2.0f, -14.0f }, &t, 1);
        CHECK(a.i == 0 && Miss(from, a.v, t) < 0.08f);
    }
    {   // the nearer to the throw of two
        const Target t[2] = { { { 1.5f, 1.3f, -10 }, {} }, { { -0.3f, 1.3f, -10 }, {} } };
        CHECK(Help(from, { 0, 2.0f, -14.0f }, t, 2).i == 1);
    }
    {   // never: beside the cone, behind, too near, too far, a toss, out of reach
        const V3 v = { 0, 2.0f, -14.0f };
        const Target side = { { 5, 1.3f, -10 }, {} }, back = { { 0, 1.3f, 10 }, {} }, close1 = { { 0, 1.3f, -1 }, {} }, distant = { { 0, 1.3f, -40 }, {} }, ten = { { 0, 1.3f, -10 }, {} };
        CHECK(Help(from, v, &side, 1).i == -1 && Help(from, v, &back, 1).i == -1 && Help(from, v, &close1, 1).i == -1 && Help(from, v, &distant, 1).i == -1);
        CHECK(Help(from, { 0, 3.0f, -1.0f }, &ten, 1).i == -1 && Help(from, { 0, 1, -6 }, &ten, 1).i == -1);
        const Aim a = Help(from, v, &side, 1);
        CHECK(a.v.x == v.x && a.v.y == v.y && a.v.z == v.z);
    }
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
