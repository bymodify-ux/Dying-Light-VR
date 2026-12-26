// heldpose_logic_test.cpp - M1: a blade's tip read between the engine's update and our placement is the DRAWN one, in either hand, scaled items too.
#include "../ovr2xr/heldpose_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace heldpose;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void Rot(float ax, float ay, float az, float ang, const float p[3], float s, float o[12])
{
    const float l = std::sqrt(ax * ax + ay * ay + az * az), x = ax / l, y = ay / l, z = az / l, c = std::cos(ang), n = std::sin(ang), t = 1 - c;
    const float m[9] = { t * x * x + c, t * x * y - n * z, t * x * z + n * y, t * x * y + n * z, t * y * y + c, t * y * z - n * x, t * x * z - n * y, t * y * z + n * x, t * z * z + c };
    for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) { o[4 * r + k] = m[3 * r + k] * s; } o[4 * r + 3] = p[r]; }
}
static void Mul(const float A[12], const float B[12], float o[12])
{
    for (int r = 0; r < 3; ++r) { for (int q = 0; q < 4; ++q) { o[4 * r + q] = A[4 * r] * B[q] + A[4 * r + 1] * B[4 + q] + A[4 * r + 2] * B[8 + q] + (q == 3 ? A[4 * r + 3] : 0.0f); } }
}
int main()
{
    const float at[3] = { 103.2f, 1.4f, -55.0f }, at2[3] = { 103.25f, 1.38f, -55.02f }, tipAt[3] = { 0.0f, 0.7f, 0.02f };
    for (float s : { 1.0f, 0.85f, 1.3f }) {
        for (float off : { 0.0f, 1.5708f, 1.79f, 3.1416f }) {
            float drawn[12], now[12], local[12], elemNow[12], want[12], got[12], deg = 0, mm = 0;
            Rot(0.3f, 1.0f, -0.2f, 0.9f, at, s, drawn);
            float turn[12];
            const float zero[3] = {};
            Rot(1.0f, 0.1f, 0.0f, off, zero, 1.0f, turn);
            Mul(drawn, turn, now);
            now[3] = at2[0]; now[7] = at2[1]; now[11] = at2[2];
            Rot(0.0f, 1.0f, 0.0f, 0.4f, tipAt, 1.0f, local);
            Mul(now, local, elemNow);
            Mul(drawn, local, want);
            CHECK(Rebase(drawn, now, elemNow, got));
            float e = 0;
            for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(got[k] - want[k])); }
            CHECK(e < 2e-4f);
            Apart(drawn, now, &deg, &mm);
            CHECK(std::fabs(deg - off * 57.29578f) < 0.1f && std::fabs(mm - 57.4f) < 0.5f);
        }
    }
    const float flat[12] = {};
    float o[12];
    CHECK(!Rebase(flat, flat, flat, o));
    std::printf("heldpose: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
