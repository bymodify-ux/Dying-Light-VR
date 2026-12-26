// physrebar_logic_test.cpp - checks for physrebar_logic.h (R0 / R1: a prop and its rebar as one thing).
#include "../ovr2xr/physrebar_logic.h"
#include <cstdio>

using namespace rebar;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    // a barrel turned 90 deg about y at (10, 5, 2) and its inverse; a rebar 0.3 m along the barrel's own x, 0.2 up
    const float B[12] = { 0, 0, 1, 10, 0, 1, 0, 5, -1, 0, 0, 2 };
    const float I[12] = { 0, 0, -1, 2, 0, 1, 0, -5, 1, 0, 0, -10 };
    const float one[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    float m[12];
    Mul(I, B, m);
    CHECK(Apart(m, one).m < 1e-6f && Apart(m, one).turn < 1e-6f);
    const float R[12] = { 1, 0, 0, 0.3f, 0, 1, 0, 0.2f, 0, 0, 1, 0 };
    float S[12], back[12];
    Mul(B, R, S);
    CHECK(std::fabs(S[3] - 10.0f) < 1e-5f && std::fabs(S[7] - 5.2f) < 1e-5f && std::fabs(S[11] - 1.7f) < 1e-5f);
    Mul(I, S, back);
    CHECK(Apart(back, R).m < 1e-5f && Apart(back, R).turn < 1e-5f);
    // carried rigidly: the barrel tips about z, the relative transform stays
    const float T[12] = { 0, -1, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0 }, Ti[12] = { 0, 1, 0, 0, -1, 0, 0, 1, 0, 0, 1, 0 };
    float B2[12], S2[12], I2[12];
    Mul(T, B, B2);
    Mul(T, S, S2);
    Mul(I, Ti, I2);
    Mul(I2, S2, back);
    CHECK(Apart(back, R).m < 1e-5f && Apart(back, R).turn < 1e-5f);
    // left behind: the difference shows
    Mul(I2, S, back);
    CHECK(Apart(back, R).m > 0.5f);
    const float bad[12] = { NAN, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    CHECK(Apart(bad, one).m > 1e8f);
    Mul(B, R, S2);
    CHECK(Apart(S, S2).m == 0.0f);   // out may be a fresh buffer or an input: no aliasing trouble
    // R1: all of the rebar or none
    {
        Bar ok; ok.object = ok.alive = true;
        Bar b[8] = { ok, ok, ok, ok, ok, ok, ok, ok };
        CHECK(MayCarry(b, 0) == Why::Nothing);
        CHECK(MayCarry(b, 2) == Why::Ok && MayCarry(b, kMaxRebar) == Why::Ok && MayCarry(b, kMaxRebar + 1) == Why::TooMany);
        b[1].object = false; CHECK(MayCarry(b, 2) == Why::Static && MayCarry(b, 1) == Why::Ok); b[1] = ok;
        b[1].alive = false;  CHECK(MayCarry(b, 2) == Why::Gone);   b[1] = ok;
        b[0].parent = true;  CHECK(MayCarry(b, 2) == Why::Parent); b[0] = ok;
        b[0].runs = true;    CHECK(MayCarry(b, 2) == Why::Runs);   b[0] = ok;
        b[1].shared = true;  CHECK(MayCarry(b, 2) == Why::Shared);
        CHECK(WhyName(Why::Shared)[0] == 'a');
    }
    // still in it: 1 cm is, 3 cm or a 5 deg turn is not
    {
        float n[12];
        for (int k = 0; k < 12; ++k) { n[k] = R[k]; }
        n[3] += 0.01f; CHECK(StillIn(R, n));
        n[3] += 0.02f; CHECK(!StillIn(R, n));
        const float t[12] = { 0.9962f, -0.0872f, 0, 0.3f, 0.0872f, 0.9962f, 0, 0.2f, 0, 0, 1, 0 };
        CHECK(!StillIn(R, t));
    }
    // home again only when one is lost and nobody is near either place
    CHECK(MayReturn(true, 40.0f, 35.0f) && !MayReturn(false, 40.0f, 35.0f));
    CHECK(!MayReturn(true, 10.0f, 35.0f) && !MayReturn(true, 40.0f, 10.0f) && !MayReturn(true, 1e9f, NAN));
    std::printf("physrebar_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
