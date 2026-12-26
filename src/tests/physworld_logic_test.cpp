// physworld_logic_test.cpp - checks for physworld_logic.h (the remembered contact plane, test 28d's chatter).
#include "../ovr2xr/physworld_logic.h"
#include <cstdio>

using namespace physworld;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }

int main()
{
    const float skin = 0.012f;
    const unsigned hold = 150;
    const float floorP[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
    auto Tool = [](float y, float a[3], float b[3]) { a[0] = 0.0f; a[1] = y + 0.15f; a[2] = 0.0f; b[0] = 0.1f; b[1] = y; b[2] = 0.0f; };
    float a[3], b[3];

    // ---- no surface: nothing ----
    { Plane pl; Tool(0.05f, a, b); const PlaneOut o = PlaneStep(pl, false, floorP, up, a, b, 0, skin, hold);
      CHECK(!o.contact); CHECK(o.push == 0.0f); CHECK(!pl.on); }

    // ---- 28d's chatter: the fingertip 1 mm in, then 1 mm out with the ray missing, then in again - contact never drops and the push
    //      moves by 2 mm, not 12 ----
    { Plane pl; uint64_t t = 1000;
      Tool(-0.001f, a, b); PlaneOut o = PlaneStep(pl, true, floorP, up, a, b, t, skin, hold);
      CHECK(o.contact); CHECK(Near(o.push, 0.013f)); CHECK(Near(o.pen, 0.001f)); CHECK(Near(o.n[1], 1.0f));
      t += 11; Tool(0.001f, a, b); o = PlaneStep(pl, false, floorP, up, a, b, t, skin, hold);
      CHECK(o.contact); CHECK(Near(o.push, 0.011f)); CHECK(o.pen == 0.0f);
      t += 11; Tool(-0.001f, a, b); o = PlaneStep(pl, true, floorP, up, a, b, t, skin, hold);
      CHECK(o.contact); CHECK(Near(o.push, 0.013f));
      // lifted 5 mm with no ray: still inside the skin, still in contact
      t += 11; Tool(0.005f, a, b); o = PlaneStep(pl, false, floorP, up, a, b, t, skin, hold);
      CHECK(o.contact); CHECK(Near(o.push, 0.007f));
      // a whole skin clear: free
      t += 11; Tool(0.013f, a, b); o = PlaneStep(pl, false, floorP, up, a, b, t, skin, hold);
      CHECK(!o.contact); CHECK(!pl.on); CHECK(o.push == 0.0f); }

    // ---- the push is continuous across the surface (no 12 mm pop) ----
    { Plane pl; Tool(-0.0005f, a, b); PlaneOut o1 = PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      Tool(0.0005f, a, b); PlaneOut o2 = PlaneStep(pl, false, floorP, up, a, b, 5, skin, hold);
      CHECK(o1.contact && o2.contact); CHECK(std::fabs(o1.push - o2.push) < 0.0011f); }

    // ---- slid off the edge: the rays miss and the tool is clearly through the remembered plane -> free at once ----
    { Plane pl; Tool(-0.002f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      Tool(-0.03f, a, b); const PlaneOut o = PlaneStep(pl, false, floorP, up, a, b, 11, skin, hold);
      CHECK(!o.contact); CHECK(!pl.on); }
    // ... but a miss within the edge tolerance keeps it (one graze ray missing)
    { Plane pl; Tool(-0.002f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      Tool(-0.004f, a, b); const PlaneOut o = PlaneStep(pl, false, floorP, up, a, b, 11, skin, hold);
      CHECK(o.contact); CHECK(Near(o.pen, 0.004f)); }

    // ---- stale: no ray has seen the surface for longer than holdMs ----
    { Plane pl; Tool(-0.001f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      Tool(0.002f, a, b); CHECK(PlaneStep(pl, false, floorP, up, a, b, 150, skin, hold).contact);
      CHECK(!PlaneStep(pl, false, floorP, up, a, b, 151, skin, hold).contact); CHECK(!pl.on); }

    // ---- a hit refreshes the plane: a corner takes the new face's normal ----
    { Plane pl; Tool(-0.001f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      const float wallP[3] = { 0.2f, 0.0f, 0.0f }, wallN[3] = { -2.0f, 0.0f, 0.0f };   // not unit: normalised
      float a2[3] = { 0.1f, 0.05f, 0.0f }, b2[3] = { 0.21f, 0.05f, 0.0f };
      const PlaneOut o = PlaneStep(pl, true, wallP, wallN, a2, b2, 11, skin, hold);
      CHECK(o.contact); CHECK(Near(o.n[0], -1.0f)); CHECK(Near(o.pen, 0.01f)); CHECK(Near(o.push, 0.022f)); }

    // ---- the nearest end counts: the blade's tip in, the holder far out ----
    { Plane pl; float h[3] = { 0.0f, 0.5f, 0.0f }, tip[3] = { 0.0f, -0.05f, 0.0f };
      const PlaneOut o = PlaneStep(pl, true, floorP, up, h, tip, 0, skin, hold);
      CHECK(o.contact); CHECK(Near(o.pen, 0.05f)); CHECK(Near(o.push, 0.062f)); }

    // ---- bad input: a zero / NaN normal never starts a plane; a NaN tool ends one ----
    { Plane pl; const float zero[3] = { 0, 0, 0 }; Tool(-0.01f, a, b);
      CHECK(!PlaneStep(pl, true, floorP, zero, a, b, 0, skin, hold).contact); CHECK(!pl.on); }
    { Plane pl; Tool(-0.001f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      a[1] = NAN; b[1] = NAN; CHECK(!PlaneStep(pl, false, floorP, up, a, b, 5, skin, hold).contact); CHECK(!pl.on); }

    // ---- test 29: the probe from outside the surface ----
    { Plane pl; float f[3], t[3];
      Tool(0.0f, a, b); CHECK(!ProbeSegment(pl, a, b, f, t));           // no plane, no probe
      Tool(-0.08f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, hold);
      CHECK(ProbeSegment(pl, a, b, f, t));
      // the tip 80 mm under the floor: from 40 mm ABOVE the floor (not inside it) to 20 mm below the tip
      CHECK(Near(f[1], 0.04f) && Near(t[1], -0.10f) && Near(f[0], 0.1f) && Near(t[0], 0.1f));
      // in the skin band, 5 mm above: from 45 mm above the floor down to 20 mm under it
      Tool(0.005f, a, b); CHECK(ProbeSegment(pl, a, b, f, t));
      CHECK(Near(f[1], 0.045f) && Near(t[1], -0.02f));
      // a probe hit refreshes the plane: the deep tool stays held although the normal rays missed
      Tool(-0.08f, a, b); const PlaneOut o = PlaneStep(pl, true, floorP, up, a, b, 30, skin, hold);
      CHECK(o.contact && Near(o.pen, 0.08f)); }
    // a moving object's plane gets no memory (holdMs 0): a probe miss lets go at once, even inside the skin band
    { Plane pl; Tool(-0.001f, a, b); PlaneStep(pl, true, floorP, up, a, b, 0, skin, 0);
      Tool(0.004f, a, b); CHECK(!PlaneStep(pl, false, floorP, up, a, b, 11, skin, 0).contact); }


    // ---- the prop hold (test 31's spasm): a 1-D plant - the engine sees the force a frame (or two) late, its mass off by `ratio` ----
    {
        auto sim = [](int delay, float ratio, float vHand, bool oldSpring, unsigned* backoffs) {
            const float h = 1.0f / 60.0f;
            float px = 0.0f, pv = 0.0f, hx[8] = {}, hv[8] = {};
            physworld::HoldState st;
            physworld::HoldCfg cfg;
            float tgtPrev = 0.1f, worst = 0.0f;
            for (int k = 0; k < 240; ++k) {
                const float tgt = 0.1f + vHand * k * h, vt = (tgt - tgtPrev) / h;
                tgtPrev = tgt;
                for (int j = 7; j > 0; --j) { hx[j] = hx[j - 1]; hv[j] = hv[j - 1]; }
                hx[0] = px; hv[0] = pv;
                const float mx = hx[delay], mv = hv[delay];
                float a;
                if (oldSpring) {   // the old: 6 Hz on the COM difference, capped at 600 m/s^2
                    const float w = 6.2831853f * 6.0f, vb = (hx[delay] - hx[delay + 1]) / h;
                    a = w * w * (tgt - mx) - 2.0f * w * (vb - vt);
                    a = a > 600.0f ? 600.0f : (a < -600.0f ? -600.0f : a);
                } else {
                    const float x[3] = { tgt - mx, 0.0f, 0.0f }, v3[3] = { vt, 0.0f, 0.0f }, b3[3] = { mv, 0.0f, 0.0f };
                    a = physworld::HoldStep(st, cfg, x, v3, b3, 1.0f, h, 1.0f).f[0];
                }
                pv += ratio * a * h;
                px += pv * h;
                if (k >= 180) { const float e = std::fabs(tgt - px); if (e > worst) { worst = e; } }
            }
            if (backoffs) { *backoffs = st.backoffs; }
            return worst;
        };
        CHECK(sim(1, 1.0f, 0.0f, true, nullptr) > 0.2f);           // the old spring rings with one frame of delay (the spasm)
        CHECK(sim(0, 1.0f, 0.0f, false, nullptr) < 0.005f);
        CHECK(sim(1, 1.0f, 0.0f, false, nullptr) < 0.005f);
        CHECK(sim(2, 1.0f, 0.0f, false, nullptr) < 0.005f);
        CHECK(sim(2, 1.5f, 0.0f, false, nullptr) < 0.005f);
        CHECK(sim(1, 2.5f, 0.0f, false, nullptr) < 0.005f);
        CHECK(sim(1, 1.0f, 1.5f, false, nullptr) < 0.06f);         // walking with it: a frame or two of lag, no more
        unsigned bo = 0;
        CHECK(sim(2, 2.5f, 0.0f, false, &bo) < 0.02f && bo >= 1);  // past the margin: the guard backs the gain off and it settles
        // the weight is carried; two hands each carry half; the cap holds
        physworld::HoldState st;
        const physworld::HoldCfg cfg;
        const float z[3] = {};
        physworld::HoldOut o = physworld::HoldStep(st, cfg, z, z, z, 3.0f, 1.0f / 60.0f, 1.0f);
        CHECK(std::fabs(o.f[1] - 3.0f * 9.81f) < 0.01f);
        physworld::HoldState st2;
        o = physworld::HoldStep(st2, cfg, z, z, z, 3.0f, 1.0f / 60.0f, 0.5f);
        CHECK(std::fabs(o.f[1] - 1.5f * 9.81f) < 0.01f);
        physworld::HoldState st3;
        const float far[3] = { 0.5f, 0.0f, 0.0f }, fast[3] = { -5.0f, 0.0f, 0.0f };
        o = physworld::HoldStep(st3, cfg, far, z, fast, 10.0f, 1.0f / 60.0f, 1.0f);
        CHECK(std::sqrt(o.f[0] * o.f[0] + o.f[1] * o.f[1]) <= 2300.0f + 0.5f);
        CHECK(st3.peakErr > 0.49f && st3.peakRel > 4.9f);
    }
    std::printf("physworld_logic: %d/%d checks passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
