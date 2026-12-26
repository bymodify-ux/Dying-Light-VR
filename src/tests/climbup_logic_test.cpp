// Portable tests for the climb-up carried by our motor (climbup_logic.h, climbing item 2d, trace 20261129_1945). The fake box world is the one of
// ledge_search_logic_test.cpp: a segment hits a box only where it ENTERS it.
#include "climbup_logic.h"

#include <cstdio>
#include <vector>

using namespace dlvr::climbing;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); } } while (0)
static bool Near(float a,float b,float e=0.0001f) { return std::fabs(a-b)<=e; }

struct Box { Vec3 lo, hi; };
struct FakeWorld {
    std::vector<Box> boxes;
    float longest = 0;
    bool operator()(Vec3 from, Vec3 to, RayHit& hit)
    {
        const Vec3 d = Sub(to,from);
        const float len = Length(d);
        if (len > longest) longest = len;
        hit = {};
        float bestT = 2.0f;
        int bestBox = -1;
        Vec3 bestN{};
        for (size_t b = 0; b < boxes.size(); ++b) {
            const float o[3] = { from.x, from.y, from.z }, v[3] = { d.x, d.y, d.z };
            const float lo[3] = { boxes[b].lo.x, boxes[b].lo.y, boxes[b].lo.z }, hi[3] = { boxes[b].hi.x, boxes[b].hi.y, boxes[b].hi.z };
            float tEnter = -1e9f, tExit = 1e9f;
            int axis = -1;
            float sign = 0;
            bool miss = false;
            for (int a = 0; a < 3 && !miss; ++a) {
                if (std::fabs(v[a]) < 1e-9f) {
                    if (o[a] < lo[a] || o[a] > hi[a]) miss = true;
                    continue;
                }
                float t0 = (lo[a] - o[a]) / v[a], t1 = (hi[a] - o[a]) / v[a];
                float s = -1.0f;
                if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; s = 1.0f; }
                if (t0 > tEnter) { tEnter = t0; axis = a; sign = s; }
                if (t1 < tExit) tExit = t1;
            }
            if (miss || axis < 0 || tEnter > tExit || tEnter < 0.0f || tEnter > 1.0f) continue;
            if (tEnter < bestT) {
                bestT = tEnter; bestBox = static_cast<int>(b);
                bestN = { axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f };
            }
        }
        if (bestBox < 0) return false;
        hit.hit = true; hit.staticSurface = true; hit.objectId = static_cast<uint64_t>(bestBox) + 1;
        hit.point = Add(from, Mul(d, bestT)); hit.normal = bestN; hit.rayFrom = from; hit.rayTo = to;
        return true;
    }
};
static FakeWorld Ledge()
{
    FakeWorld w;
    w.boxes.push_back({ { -2.0f, 0.0f, -2.0f }, { 2.0f, 2.0f, 0.0f } });   // top at y 2.0, face at z 0, into = (0, 0, -1)
    return w;
}
static const Vec3 kLip{ 0.0f, 2.0f, 0.0f }, kInto{ 0.0f, 0.0f, -1.0f };

static void stand_room()
{
    FakeWorld w = Ledge();
    CHECK(climbup::RoomOnTop(kLip, kInto, w) == climbup::Room::Stand);
    CHECK(w.longest <= 0.251f);
}
static void crouch_room_only()
{
    FakeWorld w = Ledge();
    w.boxes.push_back({ { -2.0f, 3.40f, -2.0f }, { 2.0f, 3.60f, 0.0f } });   // 1.40 m clear over the top
    CHECK(climbup::RoomOnTop(kLip, kInto, w) == climbup::Room::Crouch);
    CHECK(w.longest <= 0.251f);
}
static void no_room_keeps_hanging()
{
    FakeWorld w = Ledge();
    w.boxes.push_back({ { -2.0f, 2.60f, -2.0f }, { 2.0f, 2.80f, 0.0f } });   // 0.60 m clear
    CHECK(climbup::RoomOnTop(kLip, kInto, w) == climbup::Room::None);
    CHECK(w.longest <= 0.251f);
}
static void lift_then_over_then_done()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    CHECK(s.active && !s.overLip);
    CHECK(climbup::Tick(s, { 0, 1.00f, 0.30f }, { 0, 1.93f, 0.30f }, true, 50) == climbup::Verdict::Continue);
    CHECK(!s.overLip);
    CHECK(climbup::Tick(s, { 0, 2.06f, 0.30f }, { 0, 2.99f, 0.30f }, true, 100) == climbup::Verdict::Continue);
    CHECK(s.overLip);
    CHECK(climbup::Tick(s, { 0, 2.06f, -0.46f }, { 0, 2.99f, -0.46f }, true, 150) == climbup::Verdict::Done);
}
static void stall_falls_back()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    const Vec3 feet{ 0, 1.2f, 0.3f }, centre{ 0, 2.13f, 0.3f };
    CHECK(climbup::Tick(s, feet, centre, true, 0) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, feet, centre, true, 100) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, feet, centre, true, 300) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, feet, centre, true, 450) == climbup::Verdict::Stall);
}
static void not_commanded_no_stall()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    const Vec3 feet{ 0, 1.2f, 0.3f }, centre{ 0, 2.13f, 0.3f };
    CHECK(climbup::Tick(s, feet, centre, false, 0) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, feet, centre, false, 450) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, feet, centre, false, 900) == climbup::Verdict::Continue);
}
static void progress_resets_the_stall_clock()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    CHECK(climbup::Tick(s, { 0, 1.20f, 0.3f }, { 0, 2.13f, 0.3f }, true, 0) == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, { 0, 1.25f, 0.3f }, { 0, 2.18f, 0.3f }, true, 300) == climbup::Verdict::Continue);   // +5 cm
    CHECK(climbup::Tick(s, { 0, 1.25f, 0.3f }, { 0, 2.18f, 0.3f }, true, 650) == climbup::Verdict::Continue);   // 350 ms since
    CHECK(climbup::Tick(s, { 0, 1.25f, 0.3f }, { 0, 2.18f, 0.3f }, true, 720) == climbup::Verdict::Stall);
}
// trace 20261129_1945 (item 2d, Jay: "base it of X distance moved from the initial grab"): the start and the stall's choice.
static void starts_on_a_fixed_pull_from_the_grab()
{
    // trace 20261129_2010 (item 2f, Jay: "0.45"): the trigger is 0.45 m
    CHECK(!climbup::ShouldStart(0.44f, 1.0f, true, false));       // under 0.45 m: not yet
    CHECK(!climbup::ShouldStart(0.15f, 1.0f, true, false));       // the 2d trigger 0.15 no longer starts it
    CHECK(climbup::ShouldStart(0.45f, 1.0f, true, false));        // 0.45 m from the grab, facing the wall
    CHECK(!climbup::ShouldStart(0.50f, 0.20f, true, false));      // turned away (cos 70 = 0.342): no climb-up
    CHECK(climbup::ShouldStart(0.50f, NAN, true, false));         // facing unknown passes (as mantle FacingWall)
    CHECK(!climbup::ShouldStart(0.50f, 1.0f, false, false));      // no wall direction: the old path
    CHECK(!climbup::ShouldStart(0.50f, 1.0f, true, true));        // once per hold
    CHECK(!climbup::OldGestureMayRequest(true));                  // a wall our climb-up can take: the gesture sends nothing
    CHECK(climbup::OldGestureMayRequest(false));                  // no wall direction: the old request as before
}
static void stall_falls_back_only_in_the_finish_pose()
{
    CHECK(climbup::OnStall(true) == climbup::StallAction::Fallback);
    CHECK(climbup::OnStall(false) == climbup::StallAction::KeepHolding);
}

// trace 20261129_1945 (item 2d, the game's fast climb-up time 0.70 s): speed = path / 0.70, kept 1..4 m/s; the path = up to the feet
// 0.05 over the lip + in to the body centre 0.45 past the lip line.
static void lift_speed_from_the_path()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    // feet 1.45 m below the lip (lip 2.0, feet 0.55), body centre 0.30 m out (z +0.30): up 1.50 + in 0.75 = 2.25 m / 0.70 = 3.214 m/s
    CHECK(Near(climbup::LiftSpeed(s, { 0, 0.55f, 0.30f }, { 0, 1.48f, 0.30f }), 2.25f / 0.70f, 0.001f));
    // a 2.3 m lip, 0.30 m out: 2.35 + 0.75 = 3.10 m / 0.70 = 4.43 -> the 4.0 cap
    CHECK(Near(climbup::LiftSpeed(s, { 0, -0.30f, 0.30f }, { 0, 0.63f, 0.30f }), 4.0f));
    // already over the lip and on the top: path 0 -> the 1.0 floor
    CHECK(Near(climbup::LiftSpeed(s, { 0, 2.10f, -0.50f }, { 0, 3.03f, -0.50f }), 1.0f));
    // NaN positions: the floor, never NaN
    CHECK(Near(climbup::LiftSpeed(s, { NAN, NAN, NAN }, { NAN, NAN, NAN }), 1.0f));
}
static void lift_velocity_up_then_in()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    s.speedMps = 3.0f;
    Vec3 v = climbup::LiftVelocity(s, { 0, 1.00f, 0.30f });   // below the lip: straight up
    CHECK(Near(v.x, 0) && Near(v.y, 3.0f) && Near(v.z, 0));
    v = climbup::LiftVelocity(s, { 0, 2.06f, 0.30f });        // feet over the lip: along into (0, 0, -1)
    CHECK(Near(v.x, 0) && Near(v.y, 0) && Near(v.z, -3.0f));
    s.overLip = true;                                         // latched: in, even if the feet dip under the margin
    v = climbup::LiftVelocity(s, { 0, 2.03f, 0.10f });
    CHECK(Near(v.y, 0) && Near(v.z, -3.0f));
    climbup::State idle;
    CHECK(Near(Length(climbup::LiftVelocity(idle, { 0, 1.0f, 0 })), 0));   // not active: nothing
}
static void a_long_lift_is_a_stall()
{
    climbup::State s;
    climbup::Start(s, kLip, kInto, false, 0);
    float y = 0.5f;
    climbup::Verdict v = climbup::Verdict::Continue;
    uint64_t t = 0;
    for (; t < 1990; t += 10) { y += 0.0006f; v = climbup::Tick(s, { 0, y, 0.3f }, { 0, y + 0.93f, 0.3f }, true, t); }   // 6 cm/s crawl
    CHECK(v == climbup::Verdict::Continue);
    CHECK(climbup::Tick(s, { 0, y + 0.03f, 0.3f }, { 0, y + 0.96f, 0.3f }, true, 2000) == climbup::Verdict::Stall);
}

// test 51: a pole with a 0.22 m top - the lift ends over its middle from any side, never past it; an ordinary ledge keeps its 0.45 m
static void a_narrow_top_ends_over_its_middle()
{
    for (const float side : { -0.2f, 0.0f, 0.25f }) {
        climbup::State s;
        const Vec3 lip{ side * 0.3f, 10.0f, 0.1f }, mid{ 0, 10.0f, 0 };
        Vec3 feet{ side, 8.6f, 0.5f };
        climbup::Start(s, lip, { 0, 0, -1 }, false, 1000);
        climbup::SetMid(s, mid, feet);
        s.speedMps = climbup::LiftSpeed(s, feet, feet);
        climbup::Verdict v = climbup::Verdict::Continue;
        uint64_t t = 1000;
        for (; t < 4000 && v == climbup::Verdict::Continue; t += 11) {
            feet = Add(feet, Mul(climbup::LiftVelocity(s, feet), 0.011f));
            v = climbup::Tick(s, feet, feet, true, t);
            CHECK(feet.y > 10.1f || std::fabs(feet.x - side) < 1e-5f);   // straight up first
        }
        CHECK(v == climbup::Verdict::Done && t < 2300 && climbup::MidDist(s, feet) <= climbup::kMidDoneM && feet.y > 10.1f);
    }
}
// test 11: what the standing body meets on its way over the lip; lip (0, 2, 0), into -z
static void a_tight_place_is_seen()
{
    const Box wall{ { -2, 0, -0.2f }, { 2, 2, 0 } };
    FakeWorld open; open.boxes = { wall };
    CHECK(!climbup::BodyFit(kLip, kInto, open).tight);
    FakeWorld window; window.boxes = { wall, { { -2, 3.1f, -0.2f }, { 2, 4.5f, 0 } } };          // a window: the wall goes on 1.1 m over the sill
    climbup::Fit f = climbup::BodyFit(kLip, kInto, window);
    CHECK(f.tight && Near(f.clearM, 1.1f, 0.02f));
    CHECK(climbup::RoomOnTop(kLip, kInto, window) == climbup::Room::Stand);                      // the old single ray missed it
    FakeWorld awning; awning.boxes = { wall, { { -2, 3.5f, 0.2f }, { 2, 3.6f, 1.0f } } };        // a roof edge outside, over the climber
    CHECK(climbup::BodyFit(kLip, kInto, awning).tight);
    FakeWorld roof; roof.boxes = { wall, { { -2, 3.4f, -3 }, { 2, 3.5f, 1 } } };
    f = climbup::BodyFit(kLip, kInto, roof);
    CHECK(f.tight && f.clearM >= climbup::kCrouchRoomM && f.clearM < climbup::kStandRoomM);
    FakeWorld high; high.boxes = { wall, { { -2, 4.2f, -3 }, { 2, 4.3f, 1 } } };
    CHECK(!climbup::BodyFit(kLip, kInto, high).tight);
    CHECK(open.longest <= 0.2501f && window.longest <= 0.2501f);
}
static void the_game_is_asked_then_given_up()
{
    climbup::Native n;
    climbup::NativeStart(n, 5, kLip, kInto, true, 1000);
    CHECK(climbup::NativeTick(n, false, 1400) == climbup::Ask::Wait);
    CHECK(climbup::NativeTick(n, true, 1410) == climbup::Ask::Request);
    climbup::NativeDeclined(n, 1800);
    CHECK(climbup::NativeTick(n, true, 1900) == climbup::Ask::Wait);
    CHECK(climbup::NativeTick(n, true, 2060) == climbup::Ask::Request);
    climbup::NativeDeclined(n, 2400);
    CHECK(climbup::NativeTick(n, true, 2700) == climbup::Ask::GiveUp);
    climbup::NativeStart(n, 5, kLip, kInto, true, 1000);
    CHECK(climbup::NativeTick(n, false, 1500) == climbup::Ask::GiveUp);   // no ledge record at all: 0.5 s
    climbup::NativeStart(n, 5, kLip, kInto, false, 1000);                // no room for our lift: the game's climb is the only way up
    CHECK(climbup::NativeTick(n, false, 1500) == climbup::Ask::Wait);
    CHECK(climbup::NativeTick(n, true, 2450) == climbup::Ask::Request);   // a late record still climbs
    climbup::NativeStart(n, 5, kLip, kInto, false, 1000);
    CHECK(climbup::NativeTick(n, false, 3500) == climbup::Ask::GiveUp);
}
static void a_stalled_lift_goes_back()
{
    climbup::State s;
    Vec3 feet{ 0, 0.6f, 0.5f };
    climbup::Start(s, kLip, kInto, false, 0);
    climbup::SetBack(s, feet);
    s.speedMps = 2.0f;
    CHECK(s.canBack);
    feet = { 0, 2.1f, 0.1f };
    climbup::StartBack(s, 1000);
    uint64_t t = 1000;
    for (; t < 2500 && !climbup::BackDone(s, feet, t); t += 11) {
        const Vec3 v = climbup::LiftVelocity(s, feet);
        CHECK(v.y <= 0.0f && (feet.z > 0.44f || Near(v.y, 0.0f)));   // out from over the wall first, then down
        feet = Add(feet, Mul(v, 0.011f));
    }
    CHECK(feet.y < 0.7f && t < 1950);
}
int main()
{
    a_tight_place_is_seen();
    the_game_is_asked_then_given_up();
    a_stalled_lift_goes_back();
    a_narrow_top_ends_over_its_middle();
    starts_on_a_fixed_pull_from_the_grab();
    stall_falls_back_only_in_the_finish_pose();
    lift_speed_from_the_path();
    lift_velocity_up_then_in();
    a_long_lift_is_a_stall();
    stand_room();
    crouch_room_only();
    no_room_keeps_hanging();
    lift_then_over_then_done();
    stall_falls_back();
    not_commanded_no_stall();
    progress_resets_the_stall_clock();
    std::printf("climbup_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
