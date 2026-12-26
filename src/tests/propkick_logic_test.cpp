// propkick_logic_test.cpp - K1: what the leg meets, how fast it hits, where the thing goes.
#include "../ovr2xr/propkick_logic.h"
#include "../ovr2xr/throwaim_logic.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace kick;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// a kick forward (-z), the foot at height y, sp m/s, seen at `hz`: does it meet the box, and what does the thing do?
static bool Fly(float hz, float sp, const pbody::Solid& s, Touch* out)
{
    const float dt = 1.0f / hz;
    Leg was;
    for (int i = 0; i < 400; ++i) {
        const float z = 0.6f - sp * dt * i;
        const Leg l = { { 0.1f, 0.55f, z + 0.35f }, { 0.1f, 0.30f, z }, { 0.1f, 0.34f, z - 0.15f } };
        if (i) { const Touch t = Sweep(was, l, dt, &s, 1); if (t.on) { *out = t; return true; } }
        was = l;
        if (z < -4.0f) { break; }
    }
    return false;
}

int main()
{
    // ---- the states ----
    CHECK(!On(-99) && !On(-1) && !On(0) && On(1) && On(11) && !On(12));
    CHECK(Kg(kStand) == 10.0f && Kg(kAir) == 10.0f && Kg(kDrop) == 25.0f && Kg(kSlideLoop) == 25.0f && Kg(0) == 10.0f);
    CHECK(NewBlow(-1, kStand) && !NewBlow(kStand, kMedium) && !NewBlow(kSlideBegin, kSlideLoop) && NewBlow(kSlideLoop, kSlideKick) && !NewBlow(kSlideKick, kSlideEnd) && !NewBlow(kStand, -1));
    CHECK(Speed(kStand, false, 3.0f) == 6.0f && Speed(kStand, false, 9.0f) == 9.0f && Speed(kStand, false, 0.5f) == 0.0f);
    CHECK(Speed(kDropUp, false, 2.0f) == 0.0f && Speed(kSlideLoop, false, 7.0f) == 7.0f && Speed(0, true, 2.0f) == 0.0f && Speed(0, true, 4.0f) == 4.0f);
    CHECK(Speed(kStand, false, NAN) == 0.0f && Speed(kStand, false, 500.0f) == 0.0f);

    // ---- a thin board and a can, at every headset rate and speed: the foot never goes through ----
    for (float hz : { 45.0f, 72.0f, 90.0f, 120.0f }) {
        for (float sp : { 2.0f, 6.0f, 12.0f, 18.0f }) {
            pbody::Solid board, can;
            board.c = { 0.0f, 0.4f, -0.5f};
            board.half = { 0.4f, 0.4f, 0.01f };
            can.c = { 0.12f, 0.33f, -0.7f };
            can.half = { 0.033f, 0.06f, 0.033f };
            can.round = true;
            Touch t;
            CHECK(Fly(hz, sp, board, &t) && std::fabs(Len(t.vel) - sp) < 0.05f * sp && std::fabs(Into(t, board.c) - sp) < 0.1f * sp);
            CHECK(std::fabs(t.at.z + 0.49f) < 0.12f);
            CHECK(Fly(hz, sp, can, &t) && Into(t, can.c) > 0.6f * sp);
        }
    }
    {   // beside it, over it: nothing
        pbody::Solid s;
        s.c = { 0.6f, 0.3f, -0.5f };
        s.half = { 0.2f, 0.2f, 0.2f };
        Touch t;
        CHECK(!Fly(90.0f, 8.0f, s, &t));
        s.c = { 0.1f, 0.05f, -0.5f };
        s.half = { 0.2f, 0.05f, 0.2f };
        CHECK(!Fly(90.0f, 8.0f, s, &t));
        // a turned box is met as it is turned
        s.c = { 0.55f, 0.3f, -0.5f };
        s.half = { 0.5f, 0.2f, 0.02f };
        CHECK(Fly(90.0f, 8.0f, s, &t));
        s.q = { 0.0f, std::sin(0.785398f), 0.0f, std::cos(0.785398f) };
        CHECK(!Fly(90.0f, 8.0f, s, &t));
    }
    {   // the foot coming back out of a thing kicks nothing
        pbody::Solid s;
        s.c = { 0.1f, 0.3f, -0.5f };
        s.half = { 0.2f, 0.2f, 0.2f };
        const Leg in = { { 0.1f, 0.5f, 0.0f }, { 0.1f, 0.3f, -0.20f }, { 0.1f, 0.3f, -0.28f } }, back = { { 0.1f, 0.5f, 0.1f }, { 0.1f, 0.3f, -0.15f }, { 0.1f, 0.3f, -0.25f } };
        const Touch t = Sweep(in, back, 0.011f, &s, 1);
        CHECK(t.on && Into(t, s.c) <= 0.0f);
    }

    // ---- the blow ----
    CHECK(LeaveMps(10, 0.3f, 8) > 9.0f && LeaveMps(10, 0.3f, 8) < 10.0f);
    CHECK(LeaveMps(25, 0.1f, 40) == kMaxMps);
    CHECK(LeaveMps(10, 86, 8) < 1.1f && LeaveMps(25, 86, 8) > 2.0f && LeaveMps(25, 86, 8) < 2.5f);
    for (float M = 0.2f; M < 200.0f; M *= 1.7f) { CHECK(LeaveMps(10, M, 8) >= LeaveMps(10, M * 1.7f, 8) && LeaveMps(25, M, 8) >= LeaveMps(10, M, 8)); }

    // ---- the way ----
    const V3 ahead = { 0, 0, -1 };
    {
        V3 w = BallWay({ 0.5f, 1.0f, -8.0f }, ahead);
        CHECK(std::fabs(Len(w) - 1.0f) < 1e-4f && w.z < -0.97f && w.x > 0.0f && std::fabs(std::asin(w.y) * 57.3f - kLowDeg) < 0.2f);
        w = BallWay({ 0.0f, 9.0f, -2.0f }, ahead);              // swinging up: 40 degrees at most
        CHECK(std::fabs(std::asin(w.y) * 57.3f - kHighDeg) < 0.2f && w.z < -0.7f);
        w = BallWay({ 8.0f, 0.0f, 0.0f }, ahead);               // the animation swings sideways: the player faces ahead
        CHECK(w.z < -0.98f);
        w = BallWay({ 0.0f, 0.0f, 5.0f }, ahead);
        CHECK(w.z < -0.98f);
        w = BallWay({ 6.0f, -3.0f, 0.0f }, {});                 // the facing not known: where the foot goes, and never into the ground
        CHECK(w.x > 0.98f && w.y > 0.1f);
        w = BallWay({}, {});
        CHECK(std::fabs(Len(w) - 1.0f) < 1e-3f);
    }
    {   // a can kicked a little wide of an enemy 8 m away: it goes to the chest, as fast as it left
        const V3 from = { 0.1f, 0.1f, -0.7f };
        const float v = LeaveMps(10, 0.3f, 10);
        const throwaim::Target en = { { 0.9f, 1.2f, -8.7f }, {} };
        const V3 out = Mul(BallWay({ 0.3f, 3.0f, -9.0f }, ahead), v);
        const throwaim::Aim a = throwaim::Help(from, out, &en, 1);
        CHECK(a.i == 0 && std::fabs(Len(a.v) - v) < 0.01f);
    }

    // ---- once a blow ----
    Hits h;
    int x = 0, y = 0;
    CHECK(!Had(h, &x, 1000, 1000, 400));
    Note(h, &x, 1010);
    CHECK(Had(h, &x, 1000, 5000, 0) && !Had(h, &y, 1000, 5000, 0));
    CHECK(!Had(h, &x, 6000, 6000, 400) && Had(h, &x, 1300, 1300, 400));
    CHECK(Had(h, &x, kNoBlow, 1300, 400) && !Had(h, &x, kNoBlow, 1500, 400));

    // the numbers of the report: a sword (2.5 kg of arm and blade at 8 m/s) and a kick (10 kg at 8 m/s; 25 kg the dropkick), before and after the 20 ms
    std::printf("%6s %22s %22s %22s %10s\n", "kg", "sword old -> new m/s", "tracker kick old->new", "game kick old -> new", "dropkick");
    for (float M : { 5.0f, 20.0f, 86.0f }) {
        const float J = heavy::StrikeImpulse(2.5f, M, 8.0f), old = std::fmin(J / 0.011f, 9000.0f) * 0.02f / M, kOld = std::fmin(8.0f * 8.0f / 0.011f, 3000.0f) * 0.02f / M;
        std::printf("%6.0f %12.2f -> %6.2f %12.2f -> %6.2f %12.2f -> %6.2f %10.2f\n", M, old, J / M, kOld, LeaveMps(10, M, 8), 0.0f, LeaveMps(10, M, 8), LeaveMps(25, M, 8));
    }
    // ---- N1: the magnet ----
    {
        const V3 feet = { 5.0f, 1.0f, -3.0f }, front = { 0.0f, 0.0f, -1.0f };
        const auto at = [&](float a, float s, float u) { return V3{ feet.x + s, feet.y + u, feet.z - a }; };
        const InZone z = Zone(feet, front, at(0.6f, 0.3f, 0.2f));
        CHECK(z.on && std::fabs(z.ahead - 0.6f) < 1e-4f && std::fabs(z.side - 0.3f) < 1e-4f && std::fabs(z.up - 0.2f) < 1e-4f);
        CHECK(Zone(feet, front, at(0.89f, -0.49f, 0.89f)).on && Zone(feet, front, at(0.01f, 0.0f, 0.0f)).on);
        CHECK(!Zone(feet, front, at(-0.05f, 0.0f, 0.1f)).on && !Zone(feet, front, at(0.95f, 0.0f, 0.1f)).on && !Zone(feet, front, at(0.5f, 0.55f, 0.1f)).on);
        CHECK(!Zone(feet, front, at(0.5f, 0.0f, 0.95f)).on && !Zone(feet, front, at(0.5f, 0.0f, -0.3f)).on && !Zone(feet, {}, at(0.5f, 0.0f, 0.1f)).on);
        CHECK(Zone(feet, { 1.0f, 0.4f, 0.0f }, { feet.x + 0.5f, feet.y, feet.z + 0.3f }).side > 0.29f);   // facing +x, the right is +z
        // a wide crate whose middle is 1.2 m away: its near edge is in the zone
        const float mn[3] = { 4.6f, 1.0f, -4.7f }, mx[3] = { 5.4f, 1.6f, -3.7f };
        CHECK(Zone(feet, front, NearPoint(feet, front, mn, mx)).on);
        // a live charge far off wins over a weapon near by, the weapon over a prop; of two alike the nearer
        CHECK(Better({ kCharge, 0.8f }, { kItem, 0.1f }) && Better({ kItem, 0.8f }, { kProp, 0.1f }) && Better({ kProp, 0.2f }, { kProp, 0.3f }) && !Better({ kProp, 0.3f }, { kCharge, 0.8f }));
        // from everywhere in the zone, lying, falling or thrown up, at every headset rate: an item is at the foot in time, and then leaves
        for (float hz : { 45.0f, 72.0f, 90.0f, 120.0f }) {
            int late = 0, n = 0;
            for (float a = 0.0f; a <= 0.9f; a += 0.15f) {
                for (float s = -0.5f; s <= 0.5f; s += 0.25f) {
                    for (float u = 0.0f; u <= 0.9f; u += 0.3f) {
                        V3 p = at(a, s, u), v = { 0.0f, u > 0.5f ? 3.0f : -4.0f, 0.0f };
                        const Spot sp;
                        const V3 meet = at(sp.ahead, 0.0f, sp.up);
                        float t = 0.0f;
                        while (PullStep(Len(Sub(p, meet)), 1e9f, true, static_cast<uint64_t>(t * 1000.0f)) == Pull::Wait && t < 1.0f) {
                            v = PullVel(p, meet, kPullS - t);
                            v.y -= 9.81f / hz;
                            p = Add(p, Mul(v, 1.0f / hz));
                            t += 1.0f / hz;
                        }
                        ++n;
                        late += t > 0.15f || Len(Sub(p, meet)) > 0.25f;
                    }
                }
            }
            if (late) { std::printf("%.0f Hz: %d of %d not at the foot in time\n", hz, late, n); }
            CHECK(late == 0);
        }
        // a prop gets ONE push: the fall on the way is counted in
        {
            V3 p = at(0.2f, 0.4f, 0.05f), v = PullVel(p, at(0.75f, 0.0f, 0.45f), kPullS);
            for (int i = 0; i < 90; ++i) { v.y -= 9.81f * 0.001f; p = Add(p, Mul(v, 0.001f)); }
            CHECK(Len(Sub(p, at(0.75f, 0.0f, 0.45f))) < 0.02f && Len(PullVel(at(-3.0f, 0.0f, 0.0f), at(3.0f, 0.0f, 0.0f), 0.05f)) < kPullMaxMps + 0.01f);
        }
        CHECK(PullStep(0.05f, 1e9f, false, 10) == Pull::Wait && PullStep(0.9f, 1e9f, true, kPullLateMs) == Pull::Go && PullStep(0.9f, 0.1f, true, 5) == Pull::Go);
        CHECK(SpotOf(2.0f, -1.0f).ahead == 1.0f && SpotOf(2.0f, -1.0f).up == 0.2f && SpotOf(0.1f, 3.0f).ahead == 0.5f && SpotOf(0.1f, 3.0f).up == 0.9f);
        // weapons and throwables: the wide zone, and still at the foot in time from its far corners
        CHECK(Zone(feet, front, at(1.35f, -0.8f, 1.35f), true).on && Zone(feet, front, at(-0.15f, 0.0f, 0.1f), true).on && !Zone(feet, front, at(1.35f, -0.8f, 1.35f)).on);
        CHECK(!Zone(feet, front, at(1.5f, 0.0f, 0.5f), true).on && !Zone(feet, front, at(0.5f, 1.3f, 0.5f), true).on && !Zone(feet, front, at(0.5f, 0.9f, 0.5f), true, -1).on && !Zone(feet, front, at(0.5f, 0.0f, 1.5f), true).on);
        // local test 4: the kicking foot's own side reaches 1.25 m and 0.45 m behind (a petard 0.34 m behind, 1.19 m to the side), the other side stays 0.85 m
        CHECK(Zone(feet, front, at(-0.34f, 1.19f, 0.05f), true, +1).on && !Zone(feet, front, at(-0.34f, 1.19f, 0.05f), true, -1).on && Zone(feet, front, at(-0.34f, 1.19f, 0.05f), true).on);
        CHECK(Zone(feet, front, at(0.93f, -1.14f, 0.01f), true, -1).on && !Zone(feet, front, at(0.93f, -1.14f, 0.01f), true, +1).on && !Zone(feet, front, at(0.09f, -1.67f, 0.05f), true, -1).on);
        CHECK(!Zone(feet, front, at(-0.5f, 0.3f, 0.0f), true, +1).on && !Zone(feet, front, at(-0.05f, 1.0f, 0.1f), false, +1).on);
        CHECK(std::strcmp(WhyOut(Zone(feet, front, at(0.5f, -1.0f, 0.1f), true, +1), true, +1), "too far to the side") == 0 && std::strcmp(WhyOut(Zone(feet, front, at(0.5f, -1.0f, 0.1f), true, -1), true, -1), "in the zone") == 0);
        for (float hz : { 45.0f, 90.0f }) {
            for (float a : { -0.2f, 0.6f, 1.4f }) for (float s : { -0.85f, 0.0f, 0.85f }) for (float u : { 0.0f, 0.7f, 1.4f }) {
                V3 p = at(a, s, u), v;
                const Spot sp;
                const V3 meet = at(sp.ahead, 0.0f, sp.up);
                float t = 0.0f;
                while (PullStep(Len(Sub(p, meet)), 1e9f, true, static_cast<uint64_t>(t * 1000.0f)) == Pull::Wait && t < 1.0f) {
                    v = PullVel(p, meet, kPullS - t);
                    v.y -= 9.81f / hz;
                    p = Add(p, Mul(v, 1.0f / hz));
                    t += 1.0f / hz;
                }
                CHECK(t <= 0.19f && Len(Sub(p, meet)) < 0.35f);
            }
        }
        // a charge with nobody to aim at: ahead, hardly up, never back
        const V3 w = ChargeWay({ 3.0f, 2.0f, -3.0f });
        CHECK(std::fabs(Len(w) - 1.0f) < 1e-3f && w.y > 0.0f && w.y < 0.1f && w.x > 0.69f && w.z < -0.69f && ChargeWay({}).z < -0.9f);
        // where the player looks: level, also with the eyes on the thing at the feet, and never turned round
        CHECK(Dot(LevelLook({ 0.0f, -0.5f, -0.87f }, { 0.0f, 0.87f, -0.5f }), front) > 0.999f && Dot(LevelLook({ 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }), front) > 0.999f);
        CHECK(Dot(LevelLook({ 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }), front) > 0.999f && Len(LevelLook({}, {})) < 0.5f);
        // whom: the one nearest to the middle of the look, of two alike the nearer, nobody behind, beside or out of reach
        const auto man = [&](float deg, float m) { return AimScore(feet, front, { feet.x + m * std::sin(deg / 57.29578f), feet.y, feet.z - m * std::cos(deg / 57.29578f) }); };
        CHECK(man(0, 6) >= 0 && man(40, 3) >= 0 && man(5, 6) < man(30, 2) && man(10, 3) < man(-10, 9) && man(50, 3) < 0 && man(180, 3) < 0 && man(0, 0.4f) < 0 && man(0, 30) < 0);
        // the wider cone: an enemy 16 degrees to the side is out of the throw's, in the kick's
        throwaim::Target e;
        e.at = { std::sin(16.0f / 57.29578f) * 6.0f, 0.4f, -std::cos(16.0f / 57.29578f) * 6.0f };
        const V3 v = Mul(BallWay({ 0.0f, 0.0f, -6.0f }, front), 14.0f);
        CHECK(throwaim::Help({}, v, &e, 1).i < 0 && throwaim::Help({}, v, &e, 1, kWideConeDeg).i == 0);
    }

    {   // public test 2: a grenade that lay on the ground, nobody to aim at, left at 20 m/s with 1.7 up and skimmed the ground
        const V3 flat = Mul(ChargeWay({ 0.0f, 0.0f, -1.0f }), 20.0f), up = Mul(ChargeWay({ 0.0f, 0.0f, -1.0f }, kGroundLoftDeg), 20.0f);
        CHECK(flat.y < 2.0f && up.y > 6.8f && up.y < 6.9f && std::fabs(Len(up) - 20.0f) < 0.01f);
        const V3 l = Loft({ 19.5f, 1.7f, 4.1f }, kGroundLoftDeg), same = Loft({ 3.0f, 6.0f, -11.0f }, kGroundLoftDeg);
        CHECK(std::fabs(Len(l) - Len(V3{ 19.5f, 1.7f, 4.1f })) < 0.01f && l.y >= 0.34f * Len(l) - 0.01f && std::fabs(l.x / l.z - 19.5f / 4.1f) < 0.01f);
        CHECK(same.x == 3.0f && same.y == 6.0f && same.z == -11.0f);
        // a falling thing, 1.5 m up ahead of the feet at 4.7 m/s down, 100 ms into the kick: by the foot's fastest moment it is 0.98 m up, in the zone; now it is not
        const V3 feet = {}, face = { 0.0f, 0.0f, 1.0f }, p = { 0.0f, 1.5f, 0.8f }, v = { 0.0f, -4.7f, 0.0f };
        CHECK(TimeLeft(100) > 0.099f && TimeLeft(100) < 0.101f && TimeLeft(250) == 0.0f && TimeLeft(0) == 0.2f);
        const V3 q = Ahead(p, v, TimeLeft(100));
        CHECK(!Zone(feet, face, p, true).on && Zone(feet, face, q, true).on && std::fabs(q.y - 0.98f) < 0.01f);
        CHECK(std::strcmp(WhyOut(Zone(feet, face, p, true), true), "too high") == 0 && std::strcmp(WhyOut(Zone(feet, face, { 0.0f, 0.3f, -0.5f }, true), true), "behind the feet") == 0);
        CHECK(std::strcmp(WhyOut(Zone(feet, face, { 1.3f, 0.3f, 0.5f }, true), true), "too far to the side") == 0 && std::strcmp(WhyOut(Zone(feet, face, { 0.0f, 0.3f, 2.0f }, true), true), "too far ahead") == 0);
    }
    {   // test 5 K2: the window - the misses of test 5 are inside it (-1.09 ahead / 1.46 to the side = 1.83 m flat; 1.31 to the side), "1.63 up" is not
        CHECK(LetGoOpens(0.0f) && LetGoOpens(4.9f) && !LetGoOpens(5.0f) && !LetGoOpens(12.0f));
        CHECK(NewAtHand(1.5f, 0.3f) && !NewAtHand(0.1f, 0.3f) && !NewAtHand(1.5f, 0.8f) && !NewAtHand(7.0f, 0.2f));
        CHECK(InWindow(0, 1.83f, 0.0f) && InWindow(1999, 1.31f, 0.1f) && InWindow(500, 0.65f, -0.2f));
        CHECK(!InWindow(2001, 0.5f, 0.0f) && !InWindow(100, 2.6f, 0.0f) && !InWindow(100, 0.5f, 1.63f) && !InWindow(100, 0.5f, -0.5f));
        // K2b: up to the waist - the hip capsule's top if it is sensible, else 1.0 m
        CHECK(InWindow(100, 0.5f, 0.9f) && !InWindow(100, 0.5f, 1.05f) && InWindow(100, 0.5f, 1.05f, Waist(true, 1.1f)));
        CHECK(Waist(true, 1.1f) == 1.1f && Waist(false, 1.1f) == kWaistM && Waist(true, 0.3f) == kWaistM && Waist(true, 2.0f) == kWaistM);
        const V3 flat = ChargeWay({ 0.0f, 0.0f, 1.0f }, kWindowFlatDeg);
        CHECK(flat.y > 0.0f && flat.y < 0.06f && flat.z > 0.99f);   // forward, never up
        // what slowed it: one update took most (the axe: 20 -> 8.2 within 78 ms), or a steady loss
        const unsigned short ms1[4] = { 16, 32, 48, 64 };
        const float step[4] = { 19.9f, 19.8f, 8.3f, 8.2f }, drag[4] = { 17.0f, 14.5f, 12.3f, 10.4f }, kept[4] = { 19.9f, 19.8f, 19.8f, 19.7f };
        unsigned at = 0;
        float from = 0.0f, to = 0.0f;
        CHECK(SlowOf(ms1, step, 4, 20.0f, &at, &from, &to) == kSlowStep && at == 48 && std::fabs(from - 19.8f) < 1e-4f && std::fabs(to - 8.3f) < 1e-4f);
        CHECK(SlowOf(ms1, drag, 4, 20.0f, &at, &from, &to) == kSlowSteady);
        CHECK(SlowOf(ms1, kept, 4, 20.0f, &at, &from, &to) == kSlowNone && SlowOf(ms1, step, 0, 20.0f, &at, &from, &to) == kSlowNone);
    }
    std::printf("propkick: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
