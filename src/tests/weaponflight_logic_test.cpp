// weaponflight_logic_test.cpp - F2: how long a flight lasts, the sweep between two updates, the mass behind a blow of a free thing, how it comes off.
#include "../ovr2xr/weaponflight_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace wflight;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void Pose(float z, float turn, float H[12])   // at z, turned about x by `turn`
{
    const float c = std::cos(turn), s = std::sin(turn);
    const float m[12] = { 1, 0, 0, 0, 0, c, -s, 1.5f, 0, s, c, z };
    for (int i = 0; i < 12; ++i) { H[i] = m[i]; }
}

int main()
{
    // a toss up of 6 m/s is slow at its top and still flies; one that lies still ends; 4 s are the most
    {
        Life l; l.at = 1000;
        bool ended = false;
        for (int ms = 0; ms < 1300; ms += 11) { ended = ended || LifeStep(l, std::fabs(6.0f - 9.81f * ms / 1000.0f), 1000 + ms) != End::No; }
        CHECK(!ended);
        Life r; r.at = 1000;
        int at = 0;
        for (int ms = 0; ms < 3000 && !at; ms += 11) { if (LifeStep(r, 0.1f, 1000 + ms) == End::Slow) { at = ms; } }
        CHECK(at > 900 && at < 1100);                                  // the grace, then 0.7 s
        Life o; o.at = 1000;
        CHECK(LifeStep(o, 10.0f, 5000) == End::No && LifeStep(o, 10.0f, 5001) == End::Old);
    }
    // swept: at 20 m/s and at 30 and 120 updates a second nothing thicker than a step is jumped over
    for (float hz : { 30.0f, 72.0f, 120.0f }) {
        float A[12], B[12], H[12];
        Pose(0.0f, 0.0f, A);
        Pose(-20.0f / hz, 18.0f / hz, B);                              // and it spins at 18 rad/s
        const int n = Steps(A, B, 0.6f);
        const float tip[3] = { 0, 0.6f, 0 };
        float was[3], now[3], most = 0.0f;
        At(A, tip, was);
        for (int i = 1; i <= n; ++i) {
            Mix(A, B, static_cast<float>(i) / n, H);
            At(H, tip, now);
            const float d[3] = { now[0] - was[0], now[1] - was[1], now[2] - was[2] };
            most = std::fmax(most, Len(d));
            for (int k = 0; k < 3; ++k) { was[k] = now[k]; }
            for (int c = 0; c < 3; ++c) { CHECK(std::fabs(H[c] * H[c] + H[4 + c] * H[4 + c] + H[8 + c] * H[8 + c] - 1.0f) < 1e-4f); }
        }
        std::printf("%3.0f Hz: %d steps, the tip at most %.3f m a step\n", hz, n, most);
        CHECK(most < 0.065f);
        At(B, tip, now);
        CHECK(std::fabs(now[2] - was[2]) < 1e-5f);                     // it ends where it is
    }
    // the speed of a point: the middle's, and the turn's
    {
        float A[12], B[12], v[3];
        const float dt = 0.011f, mid[3] = { 0, 0.2f, 0 }, vel[3] = { 0, 0, -10.0f }, tip[3] = { 0, 0.7f, 0 };
        Pose(0.0f, 0.0f, A);
        Pose(-10.0f * dt, 10.0f * dt, B);
        PointVel(A, B, dt, mid, vel, mid, v);
        CHECK(std::fabs(v[2] + 10.0f) < 1e-3f && std::fabs(v[1]) < 1e-3f);
        PointVel(A, B, dt, mid, vel, tip, v);
        CHECK(std::fabs(v[2] + 5.0f) < 0.1f);                          // 0.5 m off it at 10 rad/s, against the flight
    }
    // the mass behind it: all at its middle, less at its end; never more than it has
    {
        physdmg::Profile p;
        p.mass = 1.2f; p.comS = 0.35f; p.iOrigin = 1.2f * 0.35f * 0.35f + 0.05f;
        const float I = ComInertia(p);
        CHECK(std::fabs(I - 0.05f) < 1e-5f && FreeKg(1.2f, I, 0.0f) > 1.199f && FreeKg(1.2f, I, 0.4f) < 0.35f && FreeKg(1.2f, 0.0f, 0.4f) == 1.2f && FreeKg(0.0f, I, 0.0f) == 0.0f);
    }
    // it comes off: away from the skin, slower
    {
        const float v[3] = { 2.0f, 0.0f, -10.0f }, n[3] = { 0, 0, 1 };
        float o[3];
        BounceOff(v, n, o);
        CHECK(o[2] > 2.0f && o[2] < 3.0f && o[0] > 1.0f && Len(o) < 0.4f * Len(v));
        const float away[3] = { 0, 0, 3.0f };
        BounceOff(away, n, o);
        CHECK(o[2] == 3.0f);
        float M[12], d[3], b[3];
        Pose(1.0f, 0.7f, M);
        Turn(M, v, d);
        Back(M, d, b);
        CHECK(std::fabs(b[0] - v[0]) + std::fabs(b[1] - v[1]) + std::fabs(b[2] - v[2]) < 1e-4f);
    }
    // F3: a live charge keeps its place on a body that walks at 1.5 m/s, at 30 and at 120 updates a second
    for (float hz : { 30.0f, 120.0f }) {
        const float dt = 1.0f / hz;
        float at[3] = { 0.1f, 1.2f, 0.0f }, was[3] = { 0, 1.2f, 0 }, off = 0.0f;
        for (int i = 1; i * dt < 0.5f; ++i) {
            const float now[3] = { 0, 1.2f, 1.5f * i * dt };
            float v[3];
            ClingVel(at, was, now, dt, v);
            for (int k = 0; k < 3; ++k) { at[k] += v[k] * dt; was[k] = now[k]; }
            const float d[3] = { at[0] - now[0], at[1] - now[1], at[2] - now[2] };
            off = Len(d);
        }
        CHECK(off < 0.09f);
    }
    {
        const float a[3] = { 0, 0, 0 }, b[3] = { 5, 0, 0 };
        float v[3];
        ClingVel(a, b, b, 0.01f, v);
        CHECK(std::fabs(Len(v) - kClingMaxMps) < 1e-3f);
        CHECK(!Shorten(2.4f) && Shorten(2.6f));
    }
    std::printf("weaponflight: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
