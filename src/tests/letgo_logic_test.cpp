// letgo_logic.h: the hand that threw it passes through it, the other hand strikes it.
#include <cstdio>
#include "../ovr2xr/letgo_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
int main()
{
    using letgo::Hand;
    Hand h[2];
    CHECK(!h[0].Quiet(0x100, 13, 1000));
    h[1].Note(0x100, 13, 1000);
    CHECK(h[1].Quiet(0x100, 13, 1013) && h[1].Quiet(0x100, 13, 1079));   // test 45's 13-79 ms
    CHECK(!h[0].Quiet(0x100, 13, 1013));                                  // the other hand bats it
    CHECK(!h[1].Quiet(0x200, 13, 1013));                                  // another item of the type is still struck: the object is known
    CHECK(h[1].Quiet(0x100, 13, 1299) && !h[1].Quiet(0x100, 13, 1300));
    h[1].Note(0, 13, 1020);                                               // the empty hand seen after the mod's own drop: nothing new
    CHECK(!h[1].Quiet(0x200, 13, 1030));
    h[0].Note(0, 13, 2000);                                               // the game's throw: the object is not known
    CHECK(h[0].Quiet(0x300, 13, 2050) && !h[0].Quiet(0x300, 14, 2050) && !h[0].Quiet(0x300, -1, 2050));
    h[0].Note(0x400, 25, 2000); h[0].Note(0x401, 25, 2010); h[0].Note(0x402, 25, 2020);
    CHECK(h[0].Quiet(0x300, 13, 2050) && h[0].Quiet(0x400, 25, 2050) && h[0].Quiet(0x401, 25, 2050) && h[0].Quiet(0x402, 25, 2050));
    h[0].Note(0x403, 25, 2030);                                           // full: the oldest goes
    CHECK(h[0].Quiet(0x403, 25, 2050) && h[0].Quiet(0x402, 25, 2050));
    h[0].Note(0x402, 25, 2200);                                           // the same item again: its time is renewed
    CHECK(h[0].Quiet(0x402, 25, 2490));
    {   // the pose: hold 90 deg about Y, the root turned 10 deg about the shaft's side in the holder; a hand anywhere
        const float c10 = 0.98480775f, s10 = 0.17364818f;
        const float hold[12] = { 0,0,1,0.1f, 0,1,0,0.02f, -1,0,0,-0.03f };
        const float k[12] = { 1,0,0,0.01f, 0,c10,-s10,0.02f, 0,s10,c10,0.03f };     // the root in the Holder
        float rel[12], W[12], want[12];
        const auto mul = [](const float* a, const float* b, float* o) {
            for (int r = 0; r < 3; ++r) { for (int c = 0; c < 4; ++c) {
                o[4 * r + c] = a[4 * r] * b[c] + a[4 * r + 1] * b[4 + c] + a[4 * r + 2] * b[8 + c] + (c == 3 ? a[4 * r + 3] : 0.0f); } }
        };
        mul(hold, k, rel);
        const float H[12] = { 0,-1,0,5, 1,0,0,6, 0,0,1,7 };
        letgo::RootFromHolder(H, hold, rel, W);
        mul(H, k, want);
        for (int i = 0; i < 12; ++i) { CHECK(std::fabs(W[i] - want[i]) < 1e-5f); }
        const float I[9] = { 1,0,0, 0,1,0, 0,0,1 }, Z[9] = { c10,-s10,0, s10,c10,0, 0,0,1 };
        float w[3];
        CHECK(letgo::Spin(I, Z, 0.02f, 25.0f, w) && std::fabs(w[2] - 8.7266f) < 1e-2f && std::fabs(w[0]) < 1e-4f);   // 10 deg in 20 ms, +Z
        CHECK(letgo::Spin(I, Z, 0.005001f, 25.0f, w) && std::fabs(w[2] - 25.0f) < 1e-3f);
        CHECK(letgo::Spin(I, I, 0.02f, 25.0f, w) && w[0] == 0.0f && !letgo::Spin(I, Z, 0.0f, 25.0f, w));
    }
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_n, g_fail);
    return g_fail ? 1 : 0;
}
