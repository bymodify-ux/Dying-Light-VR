#include "handstop_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace handstop;
static int g_n = 0, g_bad = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_bad; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
static Solid Blade() { Solid w; w.n = 2; w.a[0][1] = -0.1f; w.b[0][1] = 0.15f; w.r[0] = 0.015f; w.a[1][1] = 0.15f; w.b[1][1] = 0.80f; w.r[1] = 0.02f; return w; }
static float Gap(const Solid& w, const float p[3], const float q[3]) { float d[3], g = 9; for (int i = 0; i < w.n; ++i) { g = std::fmin(g, SegSeg(p, q, w.a[i], w.b[i], d) - w.r[i]); } return g; }
int main()
{
    const Solid w = Blade();
    for (float sx : { 1.0f, -1.0f }) for (float ang : { 0.0f, 0.7f, 1.4f }) for (float v : { 0.2f, 1.0f, 4.0f }) {
        State s; float sh[3]; bool crossed = false, gave = false, acted = false;
        for (float x = 0.3f; x > -0.4f; x -= v * 0.011f) {        // an open hand moved across the blade
            const float p[3] = { sx * x, 0.45f, -0.05f * std::cos(ang) }, t[3] = { p[0], p[1] + 0.1f * std::sin(ang), p[2] + 0.1f * std::cos(ang) };
            Step(s, w, p, t, true, 0.011f, sh);
            const float p2[3] = { p[0] + sh[0], p[1] + sh[1], p[2] + sh[2] }, t2[3] = { t[0] + sh[0], t[1] + sh[1], t[2] + sh[2] };
            acted = acted || std::fabs(sh[0]) > 0.01f;
            if (s.through) { gave = true; }
            if (!gave) { CHECK(Gap(w, p2, t2) > kHandR - 0.004f); if (sx * p2[0] < -0.01f) { crossed = true; } }
            CHECK(std::isfinite(Dot(sh, sh)) && std::sqrt(Dot(sh, sh)) <= kGiveUpM + 0.001f);
        }
        CHECK(acted && !crossed && gave);                          // stopped, on its side, and let go of once it is well past
        CHECK(!s.through && std::fabs(sh[0]) < 1e-6f);             // clear: solid again, nothing moves it
    }
    {   // a closed hand is not moved; opened on the blade it eases out and does not jump
        State s; float sh[3], was = 0.0f; const float p[3] = { 0.005f, 0.4f, -0.03f }, t[3] = { 0.005f, 0.4f, 0.07f };
        for (int i = 0; i < 20; ++i) { Step(s, w, p, t, false, 0.011f, sh); CHECK(Dot(sh, sh) < 1e-9f); }
        for (int i = 0; i < 20; ++i) { Step(s, w, p, t, true, 0.011f, sh); const float l = std::sqrt(Dot(sh, sh)); CHECK(l - was < 0.008f && l >= was - 1e-5f); was = l; }
        const float p2[3] = { p[0] + sh[0], p[1] + sh[1], p[2] + sh[2] }, t2[3] = { t[0] + sh[0], t[1] + sh[1], t[2] + sh[2] };
        CHECK(Gap(w, p2, t2) > kHandR - 0.004f);
    }
    {   // picture 24: the palm 15 cm beside the shaft is brought onto it, its place along the shaft stays; one that lies on it is left alone
        float p[3] = { -0.05f, 0.30f, -0.145f }; CHECK(OnIt(w, p, 0.02f)); CHECK(std::fabs(p[1] - 0.30f) < 1e-4f && std::sqrt(p[0] * p[0] + p[2] * p[2]) < 0.041f);
        float q[3] = { 0.02f, 0.30f, 0.0f }; CHECK(!OnIt(w, q, 0.02f) && q[0] == 0.02f);
        Solid none; float o[3] = { 1, 1, 1 }, sh[3]; State s; CHECK(!OnIt(none, o, 0.02f) && !Step(s, none, o, o, true, 0.01f, sh) && Dot(sh, sh) == 0.0f);
        const float bad[3] = { NAN, 0, 0 }; CHECK(!Step(s, w, bad, o, true, 0.01f, sh) && Dot(sh, sh) == 0.0f);
    }
    std::printf("handstop_logic: %d checks, %d failed\n", g_n, g_bad);
    return g_bad != 0;
}
