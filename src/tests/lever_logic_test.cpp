// lever_logic_test.cpp - checks for lever_logic.h (P2: the lodged weapon levers the prop).
#include "../ovr2xr/lever_logic.h"
#include <cstdio>
#include <initializer_list>

using namespace lever;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-3f) { return std::fabs(a - b) <= e; }

int main()
{
    const Cfg c;
    const float E[3] = { 0, 1, 0 }, G[3] = { 0, 1, -0.6f }, still[3] = { 0, 0, 0 };
    {   // nothing asked, nothing given
        const Push p = Pull(c, E, G, G, still, 50.0f, 1);
        CHECK(p.ok && Near(p.pullN, 0) && Near(p.torqueNm, 0) && !p.capped);
    }
    {   // a small sideways pull: the force at the grip itself, its torque = force x arm
        const float h[3] = { 0.05f, 1, -0.6f };
        const Push p = Pull(c, E, G, h, still, 50.0f, 1);
        CHECK(Near(p.pullN, 130.0f, 0.1f) && Near(p.torqueNm, 78.0f, 0.1f) && Near(p.at[2], -0.6f) && !p.capped);
    }
    {   // a hard one: the hand's cap, then the wrist's: the push moves toward the entry, the force stays
        const float h[3] = { 0.5f, 1, -0.6f };
        const Push p = Pull(c, E, G, h, still, 50.0f, 1), q = Pull(c, E, G, h, still, 50.0f, 2);
        CHECK(Near(p.pullN, 420.0f, 0.1f) && Near(p.wantNm, 252.0f, 0.2f) && Near(p.torqueNm, 120.0f, 0.1f) && p.capped);
        float r[3], t[3];
        for (int i = 0; i < 3; ++i) { r[i] = p.at[i] - E[i]; }
        Cross(r, p.f, t);
        CHECK(Near(Len(t), 120.0f, 0.1f));
        CHECK(Near(q.pullN, 840.0f, 0.2f) && Near(q.torqueNm, 240.0f, 0.2f));   // two hands add
        const float a[3] = { 0, 1, -1.1f };                                      // straight back along the blade: no torque
        CHECK(Near(Pull(c, E, G, a, still, 50.0f, 1).wantNm, 0.0f, 0.01f));
    }
    {   // stable on a light prop: a 1 kg body under an 11 ms update settles on the hand
        float x = 0.0f, v = 0.0f, peak = 0.0f;
        for (int i = 0; i < 400; ++i) {
            const float g[3] = { x, 0, 0 }, h[3] = { 0.2f, 0, 0 }, rel[3] = { v, 0, 0 };
            const Push p = Pull(c, g, g, h, rel, 1.0f, 1);
            v += p.f[0] / 1.0f * 0.011f;
            x += v * 0.011f;
            peak = std::fmax(peak, x);
        }
        CHECK(Near(x, 0.2f, 0.002f) && std::fabs(v) < 0.01f && peak < 0.26f);
    }
    {   // the twist
        const float a = 0.5f, I[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, Z[9] = { std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1 };
        float e[3];
        RotError(I, Z, e);
        CHECK(Near(e[0], 0) && Near(e[1], 0) && Near(e[2], a));
        RotError(Z, Z, e);
        CHECK(Near(Len(e), 0));
        for (const float* er : { still, static_cast<const float*>(E) }) {
            const Couple k = Twist(c, er, still, 1.0f, 1);
            if (er == still) { CHECK(!k.ok); continue; }
            float t[3];
            Cross(k.arm, k.f, t);
            CHECK(k.ok && Near(2.0f * t[1], k.nm, 0.01f) && Near(t[0], 0, 0.01f) && Near(t[2], 0, 0.01f) && Near(k.nm, c.twistMaxNm, 0.01f));
        }
        const float ex[3] = { 0.2f, 0, 0 };
        const Couple k = Twist(c, ex, still, 1.0f, 1);
        float t[3];
        Cross(k.arm, k.f, t);
        CHECK(k.ok && Near(2.0f * t[0], 5.0f, 0.01f));
    }
    {   // the snap-out: only past the torque, and only when held
        Snap s;
        CHECK(!Snapped(s, 1000, 90.0f, 100.0f) && !Snapped(s, 1010, 110.0f, 100.0f) && !Snapped(s, 1100, 110.0f, 100.0f) && Snapped(s, 1160, 110.0f, 100.0f));
        s = Snap{};
        CHECK(!Snapped(s, 1000, 110.0f, 100.0f) && !Snapped(s, 1100, 50.0f, 100.0f) && !Snapped(s, 1200, 110.0f, 100.0f) && !Snapped(s, 1300, 110.0f, 100.0f));
        CHECK(!Snapped(s, 9999, 500.0f, 0.0f));
    }
    std::printf("lever_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
