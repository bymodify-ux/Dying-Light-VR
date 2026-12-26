// batmagnet_logic_test.cpp - batmagnet_logic.h: batting a tossed grenade.
#include "../ovr2xr/batmagnet_logic.h"
#include "../ovr2xr/weaponphys_logic.h"
#include "../ovr2xr/weaponphys_table.inc"
#include <cstdio>
#include <string>
using namespace batmag;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// A level swing from the right to the left, a weapon 0.8 m long, past a thing that falls; hz = updates a second. Returns the hits; *at = how far off the first.
static int Swing(float missUp, float mps, float hz, float* at)
{
    const float dt = 1.0f / hz, w = mps / 1.2f;      // the tip is 1.2 m from the shoulder
    V3 p = { 0.0f, 1.3f + missUp, -1.0f }, v = { 0, -1.0f, 0 };
    Line was{};
    bool have = false;
    int hits = 0;
    float a = -1.2f;
    for (int i = 0; i < 400 && a < 1.2f; ++i) {
        a += w * dt;
        const V3 dir = { -std::sin(a), 0.0f, -std::cos(a) };
        const Line now = { Add({ 0, 1.3f, 0 }, Mul(dir, 0.4f)), Add({ 0, 1.3f, 0 }, Mul(dir, 1.2f)) };
        const V3 p1 = { p.x, p.y, p.z };             // hangs still: the swing's own miss is what is tested
        Near n;
        if (have && !hits && Meets(was, now, p, p1, 0.15f, &n)) { ++hits; *at = n.d; }
        was = now;
        have = true;
    }
    (void)v;
    return hits;
}
int main()
{
    float at = 0.0f;
    for (const float hz : { 45.0f, 72.0f, 90.0f, 120.0f }) {
        for (const float mps : { 3.0f, 8.0f, 15.0f }) {
            CHECK(Swing(0.0f, mps, hz, &at) == 1 && at < 0.15f);
            CHECK(Swing(0.30f, mps, hz, &at) == 1 && at < 0.36f);      // a clear miss for the eye's ruler, a hit for the player
            CHECK(Swing(-0.35f, mps, hz, &at) == 1);
            CHECK(Swing(0.60f, mps, hz, &at) == 0);                    // a real miss stays one
        }
    }
    {   // not yet at its nearest: it waits; then it has passed: the hit
        Near n;
        const V3 p = { 0, 1.3f, 0 };
        const Line a = { { 0.6f, 1.6f, 0.4f }, { 0.6f, 1.6f, -0.4f } }, b = { { 0.2f, 1.6f, 0.4f }, { 0.2f, 1.6f, -0.4f } }, c = { { -0.2f, 1.6f, 0.4f }, { -0.2f, 1.6f, -0.4f } };
        CHECK(!Meets(a, b, p, p, 0.15f, &n) && n.d < kReachM);
        CHECK(Meets(b, c, p, p, 0.15f, &n) && std::fabs(n.d - 0.30f) < 0.01f && std::fabs(n.t - 0.5f) < 0.01f);
    }
    CHECK(Tossed({ 0.5f, 0.0f, 0.5f }) && Tossed({ 0, -6.0f, 0 }) && !Tossed({ 0, 3.0f, 0 }) && !Tossed({ 8.0f, 0, 0 }));
    CHECK(Forward({ -5, 0, 0 }, { 0, 0, -1 }) && Forward({ 0, -5, -1 }, { 0, 0, -1 }) && !Forward({ 0, 0, 5 }, { 0, 0, -1 }));   // across, down, drawn back
    CHECK(Leaves(3.0f) == kLeaveMps && Leaves(10.0f) == 16.0f && Leaves(30.0f) == kMostMps);
    // the families by the catalogue itself: every name here is one of its own, and what cuts thin or shoots is out
    int bats = 0, melee = 0;
    for (const auto& b : kWpBodies) {
        const bool is = Bats(b.family);
        bats += is;
        melee += b.cls == ::dlvr::weaponphys::kClsMelee;
        if (is) { CHECK(b.cls == ::dlvr::weaponphys::kClsMelee); }
        const std::string f = b.family;
        if (f.find("knife") != std::string::npos || f.find("sword") != std::string::npos || f.find("machete") != std::string::npos || f == "sickle" || f == "cleaver") { CHECK(!is); }
        if (f.find("bat_") == 0 || f.find("axe") == 0 || f.find("shovel") == 0 || f.find("sledge") == 0) { CHECK(is); }
    }
    CHECK(bats > 60 && bats < melee && !Bats(nullptr) && !Bats("") && !Bats("?"));
    std::printf(g_fail ? "batmagnet_logic_test: %d FAILED\n" : "batmagnet_logic_test: all passed (%d of %d melee bodies bat)\n", g_fail ? g_fail : bats, melee);
    return g_fail ? 1 : 0;
}
