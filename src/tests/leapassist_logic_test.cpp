// leapassist_logic_test.cpp - leapassist_logic.h: which jumps are helped, and a simulated flight onto a 0.22 m pole top
#include "../ovr2xr/leapassist_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace leap;
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// a body in the air at 90 Hz whose speed follows the one sent; returns how far from the middle it comes down, and the biggest help used
static float Fly(const Perch& p, V3 feet, V3 v, bool* helped, float* most)
{
    const float dt = 1.0f / 90;
    bool on = false;
    const V3 v0 = v;
    *helped = false;
    *most = 0;
    for (int i = 0; i < 400; ++i) {
        const Aim a = AimAt(p, feet, v, on);
        on = a.ok;
        if (a.ok) {
            *helped = true;
            const V3 s = Steer(a, feet, v, dt);
            v.x = s.x; v.z = s.z;
            const float c = LenH(Sub(v, v0));
            if (c > *most) { *most = c; }
        }
        v.y -= kGravity * dt;
        const float y = feet.y;
        feet = Add(feet, Mul(v, dt));
        if (v.y < 0 && y >= p.a.y && feet.y <= p.a.y) { return LenH(Sub(feet, NearestH(p, feet))); }
        if (feet.y < p.a.y - 5) { break; }
    }
    return 99.0f;
}
int main()
{
    CHECK(KindOf("pole_climb_a.msh") == 0 && KindOf("Data/Meshes/POLE_climb_a.msh") == 0 && KindOf("ot_jump_lamp_b") == 2);
    CHECK(KindOf("ot_jump_lamp_b_dam.msh") == 3 && KindOf("pole_climb_ab.msh") < 0 && KindOf("slums_swing_a.msh") < 0 && KindOf("") < 0 && KindOf(nullptr) < 0);

    const float I[4] = { 0, 0, 0, 1 }, T[4] = { 0.38f, 0, 0, 0.92f }, Y90[4] = { 0, 0.7071f, 0, 0.7071f };
    Perch p, q;
    CHECK(Place(0, { 0, 10, 0 }, { 1, 1, 1 }, I, &p) && std::fabs(p.a.y - 10.2f) < 1e-4f && p.down == 11.0f);
    CHECK(!Place(0, { 0, 10, 0 }, { 1, 1, 1 }, T, &q) && !Place(0, { 0, 10, 0 }, { 0.1f, 1, 1 }, I, &q) && !Place(9, {}, { 1, 1, 1 }, I, &q));
    CHECK(Place(1, { 5, 0, 5 }, { 1, 1, 1 }, Y90, &q) && std::fabs(q.b.x - 6.7f) < 0.01f && std::fabs(q.b.z - 5) < 0.01f);   // its +Z turned to +X
    CHECK(std::fabs(NearestH(q, { 6.3f, 9, 5.5f }).x - 6.3f) < 0.01f);

    CHECK(FallTime(0, 0, 1) < 0);                               // never gets up there
    CHECK(std::fabs(FallTime(4.905f, 0, 0) - 1.0f) < 1e-3f);
    CHECK(std::fabs(FallTime(0, 5, 0) - 2 * 5 / kGravity) < 1e-3f);

    bool h; float c;
    // the run off a roof 1 m above the pole: exactly right, too fast (over it), a bit short, to one side
    const float y = p.a.y + 1.0f, t = FallTime(y, 4, p.a.y);
    const V3 from = { 0, y, -5 };
    const float right = 5 / t;
    for (const float k : { 0.8f, 1.0f, 1.3f, 1.5f }) {
        CHECK(Fly(p, from, { 0, 4, right * k }, &h, &c) < 0.09f);
        CHECK(h && c <= kMaxChangeMps * 1.4f);
    }
    CHECK(Fly(p, from, { 0.6f, 4, right * 1.1f }, &h, &c) < 0.09f && h);
    // not meant for it: far past, away from it, well to the side, far too short
    Fly(p, from, { 0, 4, right * 3.0f }, &h, &c); CHECK(!h);
    Fly(p, from, { 0, 4, -4 }, &h, &c); CHECK(!h);
    Fly(p, from, { 3.5f, 4, 3 }, &h, &c); CHECK(!h);
    CHECK(!AimAt(p, from, { 0, 4, right * 0.5f }, false).ok);
    // let go at the pole's own top: up beside it, then drawn over the middle
    CHECK(Fly(p, { 0.45f, p.a.y - 0.5f, 0 }, { 0, 4.5f, 0 }, &h, &c) < 0.09f && h);
    // ... a small hop that never gets above the top is left alone
    CHECK(!AimAt(p, { 0.45f, p.a.y - 1.5f, 0 }, { 0, 2, 0 }, false).ok);
    // below the top nothing pushes into the pole
    { const Aim a = AimAt(p, { 0.5f, p.a.y - 0.3f, 0 }, { 0, 4, 0 }, true); const V3 s = Steer(a, { 0.5f, p.a.y - 0.3f, 0 }, { 0, 4, 0 }, 0.011f); CHECK(a.ok && LenH(s) < 1e-4f); }

    CHECK(Landed({ 0.1f, p.a.y + 0.02f, 0 }, p.a, false) && !Landed({ 0.1f, p.a.y, 0 }, p.a, true) && !Landed({ 1, p.a.y, 0 }, p.a, false));
    CHECK(LenH(Settle({ 0.3f, 0, 0 }, {})) <= kSettleMps + 1e-4f && Settle({ 0.3f, 0, 0 }, {}).x < 0 && LenH(Settle({ 0.01f, 0, 0 }, {})) == 0);

    // the hands: the shaft at the hand's height, the sign's line, out of reach
    CHECK(std::fabs(HoldPoint(p, { 0.4f, 8, 0 }).y - 8) < 1e-4f && HandNear(p, { 0.4f, 8, 0 }) && !HandNear(p, { 0.6f, 8, 0 }));
    CHECK(HandNear(p, { 0.1f, p.a.y + 0.2f, 0 }) && !HandNear(p, { 0, p.a.y + 0.8f, 0 }) && HandNear(q, { 6.4f, 0.1f, 5 }) && !HandNear(q, { 6.4f, -0.6f, 5 }));
    V3 m;
    CHECK(TopOf(p, { 0.1f, p.a.y, 0 }, &m) && m.x == 0 && !TopOf(p, { 0.1f, p.a.y - 1, 0 }, &m) && !TopOf(p, { 1, p.a.y, 0 }, &m));
    std::printf("leapassist_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
