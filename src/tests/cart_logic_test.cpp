// cart_logic_test.cpp - R5: the cart's six rows in a little solver. Does it roll, hold sideways, steer at the handle, go down a hill, fall off an edge?
#include <cstdio>
#include "../ovr2xr/cart_logic.h"
#include "rowsim.h"

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace cart;

constexpr float kMid = 0.55f;   // the middle of its mass above the wheels' feet
static Wheels Make()
{
    Wheels w;
    w.on = true;
    w.foot[0] = { -0.32f, -kMid, -0.416f };
    w.foot[1] = { 0.32f, -kMid, -0.416f };
    w.foot[2] = { -0.20f, -kMid, 0.417f };
    w.foot[3] = { 0.20f, -kMid, 0.417f };
    w.roll = { 0, 0, 1 };
    w.side = { 1, 0, 0 };
    w.up = { 0, 1, 0 };
    return w;
}
// the ground: a plane through `at` with normal n, which ends at z = edge
static void Look(Wheels& w, const Body& b, V3 n, float edge)
{
    for (int k = 0; k < kWheels; ++k) {
        const V3 p = Add(b.pos, Rot(b.q, w.foot[k]));
        w.ground[k] = p.z < edge;
        w.n[k] = n;
        w.at[k] = Sub(p, Mul(n, Dot(p, n)));
    }
    w.still = Len(b.v) < 0.05f;
}
static void Go(Wheels& w, Body& b, int steps, V3 n, float edge, V3 at, V3 force, bool bodyFrame = true)
{
    for (int i = 0; i < steps; ++i) {
        Look(w, b, n, edge);
        Row r[6];
        cart::Rows(w, b, 0.02f, r);
        rowsim::Push(b, Add(b.pos, Rot(b.q, at)), bodyFrame ? Rot(b.q, force) : force);
        const rowsim::Set st = { r, nullptr, 6 };
        rowsim::Step(b, nullptr, &st, 1);
    }
}

int main()
{
    const V3 up = { 0, 1, 0 }, bar = { 0, 1.046f - kMid, -0.642f };
    const auto fresh = [] { return rowsim::Box({ 0, kMid + kRideM, 0 }, 26.6f, { 0.65f, 1.0f, 1.15f }); };
    Wheels w = Make();
    // it stands, a finger's width up, still
    Body b = fresh();
    Go(w, b, 150, up, 99.0f, {}, {});
    CHECK(std::fabs(b.pos.y - kMid - kRideM) < 0.008f && Len(b.v) < 0.005f && Rot(b.q, up).y > 0.9999f);
    // 40 N at the bar, along it: it rolls away, straight
    Body f = b;
    Go(w, f, 100, up, 99.0f, bar, { 0, 0, 40.0f });
    CHECK(f.v.z > 2.0f && std::fabs(f.v.x) < 0.05f && std::fabs(f.pos.x) < 0.05f);
    // let go: it rolls on for metres
    const float z0 = f.pos.z;
    Go(w, f, 150, up, 99.0f, {}, {});
    CHECK(f.pos.z - z0 > 4.0f && f.v.z > 1.5f);
    // the same 40 N sideways on its rear axle: it does not go
    Body s = b;
    Go(w, s, 100, up, 99.0f, { 0, -kMid, -0.416f }, { 40.0f, 0, 0 });
    CHECK(std::fabs(s.pos.x) < 0.05f);
    // sideways at the bar while it rolls: it turns (the front goes the other way), it does not slide off sideways
    Body t = b;
    Go(w, t, 50, up, 99.0f, bar, { 0, 0, 40.0f });
    Go(w, t, 50, up, 99.0f, bar, { 25.0f, 0, 20.0f });
    const V3 ahead = Rot(t.q, { 0, 0, 1 }), side = Rot(t.q, { 1, 0, 0 });
    CHECK(ahead.x < -0.15f);
    CHECK(std::fabs(Dot(rowsim::VelAt(t, Add(t.pos, Rot(t.q, { 0, -kMid, -0.416f }))), side)) < 0.15f);
    // a hill of 8 degrees: by itself it goes down, and faster; one of 2 degrees: it stays where it stands
    {
        const float a = 8.0f / 57.3f;
        const V3 n = { 0, std::cos(a), std::sin(a) };   // falls toward +z
        Body h = fresh();
        h.q = hold::Exp({ a, 0, 0 });
        h.pos = Mul(n, kMid + kRideM);
        Go(w, h, 100, n, 99.0f, {}, {});
        CHECK(h.v.z > 1.5f && h.pos.y < 0.4f && std::fabs(Dot(Rot(h.q, up), n)) > 0.995f);
        const float c = 2.0f / 57.3f;
        const V3 m = { 0, std::cos(c), std::sin(c) };
        Body q = fresh();
        q.q = hold::Exp({ c, 0, 0 });
        q.pos = Mul(m, kMid + kRideM);
        Go(w, q, 150, m, 99.0f, {}, {});
        CHECK(std::fabs(q.pos.z - m.z * (kMid + kRideM)) < 0.05f);
    }
    // pushed over an edge: the front wheels hang, the nose goes down, it falls
    {
        Body e = fresh();
        Go(w, e, 60, up, 0.6f, bar, { 0, 0, 40.0f });
        Go(w, e, 60, up, 0.6f, {}, {});
        CHECK(e.pos.y < kMid - 0.3f && Rot(e.q, { 0, 0, 1 }).y < -0.2f);
    }
    // off the ground, on its side, unreadable: no rows
    {
        Row r[6];
        Body x = fresh();
        Wheels o = Make();
        CHECK(!cart::Rows(o, x, 0.02f, r));
        Look(o, x, up, 99.0f);
        CHECK(cart::Rows(o, x, 0.02f, r) && r[0].lo == 0.0f && r[0].hi > 0.0f && r[4].hi > 100.0f && r[5].hi < 14.0f);
        x.q = hold::Exp({ 0, 0, 1.4f });
        CHECK(!cart::Rows(o, x, 0.02f, r));
        x = fresh();
        x.pos.y += 0.2f;
        for (int k = 0; k < kWheels; ++k) { o.at[k].y = 0.0f; }
        CHECK(cart::Rows(o, x, 0.02f, r) && r[0].hi == 0.0f && r[4].hi == 0.0f);
        x.pos.x = NAN;
        CHECK(!cart::Rows(o, x, 0.02f, r));
    }
    // a hand that bobs does not lift it; one that means it does
    CHECK(LiftN(0.05f, 420.0f) == kBobN && LiftN(0.30f, 420.0f) == 420.0f);
    // the load: taken along, softly; what flies through the basket is left alone
    {
        const V3 c = CarryForce({ 0, 0, 0 }, { 0, 0, 1.4f }, 10.0f);
        CHECK(c.z > 50.0f && c.z <= 0.6f * 98.2f && c.x == 0.0f);
        CHECK(Len(CarryForce({ 0, 0, 0 }, { 0, 0, 5.0f }, 10.0f)) == 0.0f && Len(CarryForce({ 1, 0, 0 }, { 1, 0, 0 }, 10.0f)) == 0.0f);
        float v = 0.0f;   // a step of the basket to walking speed: reached without passing it
        for (int i = 0; i < 50; ++i) { v += CarryForce({ 0, 0, v }, { 0, 0, 1.4f }, 10.0f).z * 0.02f / 10.0f; CHECK(v <= 1.4001f); }
        CHECK(v > 1.3f);
    }
    std::printf("cart_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
