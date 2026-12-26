// partcap_logic_test.cpp - partcap_logic.h: no part of a body leaves a shove of ours faster than 15 m/s, in slow motion neither.
#include "../ovr2xr/partcap_logic.h"
#include <cstdio>
using namespace partcap;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Is(float a, float b) { return std::fabs(a - b) < 1e-3f; }
int main()
{
    CHECK(Is(Share({}, { 10, 0, 0 }), 1.0f) && Is(Share({}, { 30, 0, 0 }), 0.5f) && Is(Share({ 10, 0, 0 }, { 10, 0, 0 }), 0.5f));
    CHECK(Is(Share({ -20, 0, 0 }, { 25, 0, 0 }), 1.0f));            // what flies in at 20 is stopped whole and sent back at 5
    CHECK(Is(Share({ 25, 0, 0 }, { 5, 0, 0 }), 0.0f));              // faster than the limit already: not faster still
    CHECK(Is(Share({ 25, 0, 0 }, { -5, 0, 0 }), 1.0f) && Is(Share({ 1, 2, 3 }, {}), 1.0f));
    CHECK(Share({}, { NAN, 0, 0 }) == 0.0f);
    for (int i = 0; i < 500; ++i) {
        const float f = static_cast<float>(i);
        const V3 v = { 14 * std::sin(f), 9 * std::cos(2 * f), 7 * std::sin(3 * f) }, d = { 30 * std::cos(f), 25 * std::sin(5 * f), 9.0f };
        const float k = Share(v, d);
        CHECK(k >= 0 && k <= 1 && Len(Add(v, Mul(d, k))) <= std::fmax(kMaxMps, Len(v)) + 1e-2f);
    }
    // slow motion: five shoves of 6 m/s between two physics steps. The speed reads 2 all the time
    Ledger l;
    int o = 0, p = 0;
    float sum = 2.0f;
    for (int i = 0; i < 5; ++i) { sum += 6.0f * Take(l, &o, 3, { 2, 0, 0 }, { 6, 0, 0 }, 100 + 40 * i); }
    CHECK(Is(sum, 15.0f));
    CHECK(Is(Take(l, &o, 4, { 2, 0, 0 }, { 6, 0, 0 }, 300), 1.0f) && Is(Take(l, &p, 3, { 2, 0, 0 }, { 6, 0, 0 }, 300), 1.0f));   // another part, another body
    CHECK(Is(Take(l, &o, 3, { 9, 0, 0 }, { 6, 0, 0 }, 320), 1.0f));   // the step came: 9 is what is true now
    CHECK(Is(Take(l, &o, 3, { 9, 0, 0 }, { 6, 0, 0 }, 340), 0.0f));
    CHECK(Is(Take(l, &o, 3, { 9, 0, 0 }, { 6, 0, 0 }, 1400), 1.0f));  // one that never showed is not held against it for ever
    for (int i = 0; i < 100; ++i) { Take(l, &o, i, {}, { 1, 0, 0 }, 2000 + i); }
    CHECK(Is(Take(l, &o, 99, {}, { 30, 0, 0 }, 2100), 14.0f / 30.0f));
    std::printf("partcap: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
