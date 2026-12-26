// Portable tests for the body-as-a-weapon rules (Round B of the physics combat plan). No engine is exercised.
#include "bodycombat_logic.h"

#include <cstdio>

using namespace dlvr::bodycombat;
using dlvr::impact::V3;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 0.001f) { return std::fabs(a - b) <= e; }

static StrikeIn S(Limb l, Region r, float into, float horiz, float h = 1.0f, bool heavy = false)
{
    StrikeIn s;
    s.limb = l; s.region = r; s.approachMps = into; s.horizMps = horiz; s.heightM = h; s.heavy = heavy;
    return s;
}

static void bones_map_to_regions()
{
    CHECK(RegionOfBone(0) == Region::Torso);
    CHECK(RegionOfBone(2) == Region::Torso);
    CHECK(RegionOfBone(3) == Region::Head);
    CHECK(RegionOfBone(4) == Region::Arm);
    CHECK(RegionOfBone(9) == Region::Arm);
    CHECK(RegionOfBone(10) == Region::Thigh);
    CHECK(RegionOfBone(13) == Region::Calf);
    CHECK(RegionOfBone(-1) == Region::Torso);
    CHECK(PartOfRegion(Region::Calf) == dlvr::impact::Part::Limb);
    CHECK(PartOfRegion(Region::Head) == dlvr::impact::Part::Head);
}

static void slow_touch_does_nothing()
{
    const StrikeConfig c;
    CHECK(ClassifyStrike(c, S(Limb::Forearm, Region::Head, 1.0f, 1.0f)).reaction == Reaction::None);
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Arm, 2.0f, 2.0f)).reaction == Reaction::None);
}

static void parts_react_differently()
{
    const StrikeConfig c;
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Head, 4.0f, 3.0f)).reaction == Reaction::Flinch);
    CHECK(ClassifyStrike(c, S(Limb::Forearm, Region::Arm, 3.0f, 3.0f)).reaction == Reaction::Deflect);
    CHECK(ClassifyStrike(c, S(Limb::Forearm, Region::Torso, 4.0f, 4.0f)).reaction == Reaction::Stagger);
    CHECK(ClassifyStrike(c, S(Limb::Forearm, Region::Torso, 3.0f, 3.0f)).reaction == Reaction::Flinch);
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Torso, 6.0f, 6.0f)).reaction == Reaction::None);   // the shove's
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Torso, 4.0f, 4.0f)).reaction == Reaction::Stagger);
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Torso, 6.0f, 6.0f)).reaction == Reaction::KnockDown);
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Thigh, 3.0f, 1.0f, 0.8f)).reaction == Reaction::Stagger);
}

static void sweeps_take_the_legs_low_and_sideways()
{
    const StrikeConfig c;
    // a foot through the calf, sideways: barely "into" it but fast across
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Calf, 0.5f, 3.0f, 0.3f)).reaction == Reaction::Sweep);
    CHECK(ClassifyStrike(c, S(Limb::Shin, Region::Calf, 0.5f, 3.0f, 0.4f)).reaction == Reaction::Sweep);
    // a hand reaching low does it too
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Calf, 1.0f, 2.8f, 0.4f)).reaction == Reaction::Sweep);
    // too slow across
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Calf, 0.5f, 2.0f, 0.3f)).reaction != Reaction::Sweep);
    // a thigh above the knee is not a sweep
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Thigh, 0.5f, 3.0f, 0.9f)).reaction != Reaction::Sweep);
    // a thigh hit low down is
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Thigh, 0.5f, 3.0f, 0.6f)).reaction == Reaction::Sweep);
    const StrikeOut o = ClassifyStrike(c, S(Limb::Foot, Region::Calf, 0.5f, 3.0f, 0.3f));
    CHECK(Near(o.speed, 3.0f));
    CHECK(Near(o.massKg, c.footKg));
}

static void heavy_enemies_need_more_and_never_fall()
{
    const StrikeConfig c;
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Calf, 0.5f, 3.0f, 0.3f, true)).reaction == Reaction::None);   // 3 < 2.5 x 1.8
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Calf, 0.5f, 5.0f, 0.3f, true)).reaction == Reaction::Stagger);
    CHECK(ClassifyStrike(c, S(Limb::Foot, Region::Torso, 9.0f, 9.0f, 1.0f, true)).reaction == Reaction::Stagger);
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Head, 4.0f, 4.0f, 1.6f, true)).reaction == Reaction::None);   // 4 < 4.5
    CHECK(ClassifyStrike(c, S(Limb::Hand, Region::Head, 5.0f, 5.0f, 1.6f, true)).reaction == Reaction::Flinch);
}

static void strike_damage_uses_the_impact_core()
{
    const StrikeConfig c;
    const dlvr::impact::Config base;
    const dlvr::impact::Config k = StrikeImpactConfig(base, c, false);
    dlvr::impact::Hit h;
    h.mass = c.handKg; h.speed = 7.0f; h.player = true; h.part = dlvr::impact::Part::Head;
    const dlvr::impact::Result r = dlvr::impact::Evaluate(k, h);   // 36.75 J
    CHECK(r.counts);
    CHECK(Near(r.damage, (36.75f - 8.0f) * base.scale * base.headMul));
    CHECK(r.knock == dlvr::impact::Knock::None);   // reactions are the strike's
    h.speed = 3.0f;                                 // 6.75 J: under the floor
    CHECK(Evaluate(k, h).damage == 0.0f);
    const dlvr::impact::Config kh = StrikeImpactConfig(base, c, true);
    h.speed = 4.0f;                                 // heavy: 4 < 4.5
    CHECK(!Evaluate(kh, h).counts);
}

static void grip_leverage()
{
    const GripConfig c;
    // holding still: nothing
    CHECK(GripLeverage(c, { 0.05f, 0, 0 }, { 0.2f, 0, 0 }, Region::Arm, false).action == GripAction::None);
    // dragged sideways
    GripOut o = GripLeverage(c, { 0.3f, 0, 0 }, { 1.5f, 0, 0 }, Region::Arm, false);
    CHECK(o.action == GripAction::Stumble);
    CHECK(Near(o.dir.x, 1.0f) && Near(o.dir.z, 0.0f));
    // far but still: no
    CHECK(GripLeverage(c, { 0.3f, 0, 0 }, { 0.2f, 0, 0 }, Region::Torso, false).action == GripAction::None);
    // pulled down hard by the head
    CHECK(GripLeverage(c, { 0.05f, -0.3f, 0 }, { 0, -2.0f, 0 }, Region::Head, false).action == GripAction::ThrowDown);
    // a calf is not thrown down by pulling down
    CHECK(GripLeverage(c, { 0.05f, -0.3f, 0 }, { 0, -2.0f, 0 }, Region::Calf, false).action != GripAction::ThrowDown);
    // a heavy one is never thrown down, and needs more pull
    CHECK(GripLeverage(c, { 0.05f, -0.4f, 0 }, { 0, -3.0f, 0 }, Region::Head, true).action != GripAction::ThrowDown);
    CHECK(GripLeverage(c, { 0.3f, 0, 0 }, { 1.5f, 0, 0 }, Region::Arm, true).action == GripAction::None);
    CHECK(GripLeverage(c, { 0.4f, 0, 0 }, { 1.7f, 0, 0 }, Region::Arm, true).action == GripAction::Stumble);
    // straight up / down pull with no horizontal part: no stumble direction
    CHECK(GripLeverage(c, { 0, 0.4f, 0 }, { 0, 2.0f, 0 }, Region::Torso, false).action == GripAction::None);
}

static void escape_grip()
{
    EscapeGrip e;
    CHECK(!e.Update(false, true, { 0, 0, 0 }, 0, 0.2f, 0.8f));
    CHECK(!e.Update(true, false, { 0, 0, 0 }, 0, 0.2f, 0.8f));     // gripping air: not armed
    CHECK(!e.Update(true, true, { 0, 0, 0 }, 0, 0.2f, 0.8f));      // closed on the zombie: armed
    CHECK(!e.Update(true, false, { 0.1f, 0, 0 }, 1.0f, 0.2f, 0.8f));
    CHECK(!e.Update(true, false, { 0.25f, 0, 0 }, 0.5f, 0.2f, 0.8f));   // far but slow
    CHECK(e.Update(true, false, { 0.3f, 0, 0 }, 1.2f, 0.2f, 0.8f));     // wrenched away
    CHECK(!e.Update(true, true, { 0.6f, 0, 0 }, 1.2f, 0.2f, 0.8f));     // once per grip
    CHECK(!e.Update(false, false, { 0, 0, 0 }, 0, 0.2f, 0.8f));
    CHECK(!e.Update(true, true, { 0, 0, 0 }, 0, 0.2f, 0.8f));           // re-armed by a new grip
    CHECK(e.Update(true, true, { 0, -0.25f, 0 }, 1.0f, 0.2f, 0.8f));
}

static void tracking_to_world()
{
    // yaw 0: a straight offset
    V3 w = TrackingToWorld({ 10, 2, 5 }, 1.0f, 0.0f, { 0, 1.7f, 0 }, { 0.2f, 0.1f, -0.3f });
    CHECK(Near(w.x, 10.2f) && Near(w.y, 0.4f) && Near(w.z, 4.7f));
    // yaw 90 deg: (x, z) -> (z, -x)
    w = TrackingToWorld({ 0, 0, 0 }, 0.0f, 1.0f, { 0, 0, 0 }, { 1, 0, 0 });
    CHECK(Near(w.x, 0.0f) && Near(w.z, -1.0f));
    w = TrackingToWorld({ 0, 0, 0 }, 0.0f, 1.0f, { 0, 0, 0 }, { 0, 0, 1 });
    CHECK(Near(w.x, 1.0f) && Near(w.z, 0.0f));
}

int main()
{
    bones_map_to_regions();
    slow_touch_does_nothing();
    parts_react_differently();
    sweeps_take_the_legs_low_and_sideways();
    heavy_enemies_need_more_and_never_fall();
    strike_damage_uses_the_impact_core();
    grip_leverage();
    escape_grip();
    tracking_to_world();
    std::printf("%s %d checks, %d failures\n", failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
