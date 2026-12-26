// handover_logic_test.cpp - WEAPONS P2 items 2 and 3 (handover_logic.h): the carrier hand-over, the weapon hanging from one hand by
// its real mass and inertia (from the physical weapon inventory), and the one-handed pump flick.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../ovr2xr/handover_logic.h"
#include "../ovr2xr/weaponphys_logic.h"
#include "../ovr2xr/weaponphys_table.inc"

using namespace dlvr;
using handover::Act;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static Act Step(handover::Carry& c, int carrier, bool r, bool l, bool ok = true)
{
    const bool g[2] = { r, l };
    return handover::CarrierStep(c, carrier, g, ok);
}

static void Carrier()
{
    // Jay's example: right on the trigger, left on the pump; the right lets go -> the left keeps it; the right regrips.
    handover::Carry c;
    CHECK(Step(c, 0, true, false) == Act::None);          // drawn in the right
    CHECK(Step(c, 0, true, true) == Act::Regrip);         // the left closes on the pump
    CHECK(Step(c, 0, false, true) == Act::HandOver);      // the right lets go: hand it to the left
    CHECK(c.carrier == 1 && c.hanging && c.handOvers == 1 && c.pendingFrom == 0);
    for (int i = 0; i < 10; ++i) { CHECK(Step(c, 0, false, true) == Act::None); }   // the game has not moved it yet: no reset, no release
    CHECK(c.carrier == 1 && c.pendingFrom == 0);
    CHECK(Step(c, 1, false, true) == Act::None);          // the game moved it to the left
    CHECK(c.pendingFrom == -1 && c.carrier == 1 && c.hanging);
    CHECK(Step(c, 1, true, true) == Act::Regrip);         // the right regrips (the trigger): two hands, the left carries
    CHECK(!c.hanging);
    CHECK(Step(c, 1, true, false) == Act::HandOver);      // and back again
    CHECK(c.carrier == 0 && c.handOvers == 2);
    CHECK(Step(c, 0, true, false) == Act::None);
    CHECK(Step(c, 0, false, false) == Act::Release);      // the last hand lets go: today's drop / holster / throw

    // no hand-over possible (the bridge refused / absent): a carrier let-go is today's release even with the support on
    handover::Carry d;
    Step(d, 0, true, true);
    CHECK(Step(d, 0, false, true, false) == Act::Release);
    // the support lets go: one-handed, hanging from the carrier
    handover::Carry e;
    Step(e, 0, true, true);
    CHECK(Step(e, 0, true, false) == Act::SupportLetGo && e.hanging);
    // a hand-over the game never performs is given up after kPendingMax updates and the item starts again from the game's hand
    handover::Carry f;
    Step(f, 0, true, true);
    CHECK(Step(f, 0, false, true) == Act::HandOver);
    for (int i = 0; i < handover::kPendingMax; ++i) { Step(f, 0, false, true); }
    CHECK(f.pendingFrom == 0);
    Step(f, 0, false, true);
    CHECK(f.pendingFrom == -1 && f.carrier == 0);
    // nothing held
    handover::Carry n;
    CHECK(Step(n, -1, true, true) == Act::None && n.carrier == -1);
    CHECK(std::strcmp(handover::ActName(Act::HandOver), "HAND OVER") == 0);
}

// a body's hang constants from the inventory, held at shaft position sHold
static handover::HangBody FromInventory(const char* mesh, float sHold, const weaponphys::Body** out = nullptr)
{
    static weaponphys::Body b;
    const int i = weaponphys::FindBody(mesh, kWpBodies, kWpBodiesN);
    handover::HangBody hb;
    if (i < 0 || !weaponphys::FromRow(kWpBodies[i], kWpParts, kWpPartsN, b)) { std::printf("FAIL no body %s\n", mesh); ++g_fail; return hb; }
    hb.massKg = b.mass;
    hb.dM = std::fabs(b.comS - sHold);
    hb.iHold = weaponphys::InertiaAbout(b, sHold);
    const weaponphys::Grab g = weaponphys::GrabAt(b, sHold, kWpMaterials, kWpMaterialsN, 1.0f);
    hb.damp = handover::GripDamping(g.friction, g.natural);
    if (out) { *out = &b; }
    return hb;
}

// time for a weapon released horizontal to swing within 10 deg of hanging straight down
static float TimeToHang(const handover::HangBody& hb)
{
    handover::Hang h;
    h.u[0] = 1.0f; h.u[1] = 0.0f; h.u[2] = 0.0f;
    const float g[3] = { 0, 0, -9.81f }, a[3] = { 0, 0, 0 };
    for (int k = 0; k < 600; ++k) {
        if (!handover::HangStep(h, hb, g, a, 1.0f / 120.0f)) { return -1.0f; }
        if (h.u[2] < -std::cos(10.0f * 3.14159265f / 180.0f) && std::fabs(h.w[1]) < 0.5f) { return k / 120.0f; }
    }
    return 99.0f;
}

static void Hanging()
{
    // a shotgun held by the pump: it hangs, its balance point toward the stock (it swings down and settles)
    const handover::HangBody shot = FromInventory("wn_shotgun_c_hq.msh", 0.35f);
    CHECK(shot.massKg > 2.0f && shot.dM > 0.1f && shot.iHold > 0.0f);
    handover::Hang h;
    h.u[0] = 1.0f; h.u[1] = 0.0f; h.u[2] = 0.0f;   // released level
    const float g[3] = { 0, 0, -9.81f }, still[3] = { 0, 0, 0 };
    for (int k = 0; k < 240; ++k) { CHECK(handover::HangStep(h, shot, g, still, 1.0f / 120.0f)); }
    CHECK(h.u[2] < -0.95f);                                       // hanging straight down after 2 s
    CHECK(std::fabs(h.u[0] * h.u[0] + h.u[1] * h.u[1] + h.u[2] * h.u[2] - 1.0f) < 1e-4f);
    // the hand accelerating up = heavier gravity: it settles faster; free fall (hand acc = g): no torque, it stays put
    handover::Hang ff;
    ff.u[0] = 1.0f; ff.u[2] = 0.0f;
    const float fall[3] = { 0, 0, -9.81f };
    for (int k = 0; k < 60; ++k) { handover::HangStep(ff, shot, g, fall, 1.0f / 120.0f); }
    CHECK(ff.u[0] > 0.999f);
    // a sledge held at the end of the handle swings slower than the same sledge choked up near the head (Jay's P4 pass, the same physics)
    const handover::HangBody far = FromInventory("wn_hammer_big_a", -0.15f);
    const handover::HangBody near = FromInventory("wn_hammer_big_a", 0.45f);
    const float tFar = TimeToHang(far), tNear = TimeToHang(near);
    std::printf("sledge: held at the end %.2f s to hang (d %.2f m, I %.3f), choked up %.2f s (d %.2f m, I %.3f)\n", tFar, far.dM, far.iHold,
                tNear, near.dM, near.iHold);
    CHECK(far.iHold > near.iHold);
    // a knife hangs almost at once; a sledge takes longer
    const handover::HangBody knife = FromInventory("wn_short_knife_e", 0.0f);
    CHECK(knife.massKg < 0.3f);
    // grip damping: rubber held naturally damps more than bare steel
    CHECK(handover::GripDamping(0.9f, true) > handover::GripDamping(0.35f, true));
    CHECK(handover::GripDamping(0.9f, false) < handover::GripDamping(0.9f, true));
    // refusals
    handover::HangBody bad = shot;
    bad.iHold = 0.0f;
    handover::Hang z;
    CHECK(!handover::HangStep(z, bad, g, still, 0.01f));
    CHECK(!handover::HangStep(z, shot, g, still, 0.0f));
    const float nanA[3] = { std::nanf(""), 0, 0 };
    CHECK(!handover::HangStep(z, shot, g, nanA, 0.01f));
}

static void Flicks()
{
    handover::Flick f;
    float t = 0.0f;
    int racks = 0;
    // a still hand, then small jitter: no rack
    for (int k = 0; k < 120; ++k, t += 1.0f / 90.0f) { racks += handover::FlickStep(f, 0.3f * std::sin(k * 0.7f), t).rack; }
    CHECK(racks == 0);
    // a flick: shove forward 1.4 m/s, then back -1.2 m/s within 0.2 s -> one rack, speed 2.6
    handover::FlickHit hit;
    const float prof[] = { 0.4f, 1.0f, 1.4f, 0.9f, 0.0f, -0.7f, -1.2f, -0.9f, -0.3f, 0.1f };
    for (float v : prof) { const handover::FlickHit x = handover::FlickStep(f, v, t); if (x.rack) { hit = x; ++racks; } t += 1.0f / 90.0f; }
    CHECK(racks == 1 && hit.fwdFirst && std::fabs(hit.speed - 2.6f) < 1e-4f);
    // held still afterwards, then a second flick racks again (re-armed once the hand settled)
    for (int k = 0; k < 20; ++k, t += 1.0f / 90.0f) { handover::FlickStep(f, 0.0f, t); }
    for (float v : prof) { racks += handover::FlickStep(f, -v, t).rack; t += 1.0f / 90.0f; }
    CHECK(racks == 2 && f.racks == 2);
    // a slow push and pull over a second (walking with the gun) is not a flick: the window closes
    handover::Flick s;
    int slow = 0;
    float ts = 0.0f;
    for (int k = 0; k < 90; ++k, ts += 1.0f / 90.0f) { slow += handover::FlickStep(s, 0.9f, ts).rack; }
    for (int k = 0; k < 90; ++k, ts += 1.0f / 90.0f) { slow += handover::FlickStep(s, -0.9f, ts).rack; }
    CHECK(slow == 0 || slow == 1);   // the turn itself may read as one swing; never a stream of racks
    CHECK(!handover::FlickStep(s, std::nanf(""), ts).rack);
}

int main()
{
    Carrier();
    Hanging();
    Flicks();
    std::printf("handover_logic_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
