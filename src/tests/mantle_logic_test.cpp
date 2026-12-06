// Offline gesture policy only: no native handoff or headset acceptance claimed.
#include "mantle_logic.h"

#include <cstdio>
#include <limits>
#include <string>

using namespace dlvr::mantle;
static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Fixture {
    Gate gate;
    Input in;
    Fixture()
    {
        in.enabled = in.allowed = in.tracked = in.contactValid = in.targetMatches = true;
        in.context = 1;
        in.nowMs = 1000;
        in.bodyRiseM = kMinBodyRiseM;
        in.pullDownM = kMinPullDownM;
        in.handBelowHeadM = kMinHandBelowHeadM;
        in.headAboveEdgeM = kMinHeadAboveEdgeM;
    }
    bool Tick(std::uint64_t dt = 20) { in.nowMs += dt; return gate.Step(in); }
    void Open()
    {
        in.allGripsOpen = true; in.holding = false;
        CHECK(!Tick());
        in.allGripsOpen = false;
    }
    void Start()
    {
        Open(); in.holding = true;
        CHECK(!Tick());
    }
};

static void deliberate_pull_and_one_request()
{
    Fixture f;
    f.in.holding = true; // Starting a session with held grips cannot request.
    for (int i = 0; i < 10; ++i) { CHECK(!f.Tick()); }
    f.Start();
    CHECK(!f.Tick(kQualifyMs - 1));
    CHECK(f.Tick(1)); // All four thresholds are inclusive; the full dwell qualifies.
    for (int i = 0; i < 10; ++i) { CHECK(!f.Tick()); }
    f.in.holding = false; CHECK(!f.Tick());
    f.in.holding = true; CHECK(!f.Tick(kQualifyMs)); // Losing/reacquiring a hold is not opening.
    f.Start(); CHECK(f.Tick(kQualifyMs));
}

static void independent_thresholds_and_continuity()
{
    float Input::* const metrics[] = { &Input::bodyRiseM, &Input::pullDownM,
        &Input::handBelowHeadM, &Input::headAboveEdgeM };
    for (auto metric : metrics) {
        Fixture f;
        const float threshold = f.in.*metric;
        f.in.*metric = threshold - 0.001f;
        f.Start();
        for (int i = 0; i < 6; ++i) { CHECK(!f.Tick()); }
        f.in.*metric = threshold; CHECK(!f.Tick());
        CHECK(!f.Tick(kQualifyMs - 20));
        f.in.*metric = threshold - 0.001f; CHECK(!f.Tick(1));
        f.in.*metric = threshold; CHECK(!f.Tick(1));
        CHECK(!f.Tick(kQualifyMs - 1)); CHECK(f.Tick(1));
    }
    Fixture shimmy;
    shimmy.in.bodyRiseM = 0; shimmy.in.pullDownM = 0;
    shimmy.Start();
    for (int i = 0; i < 20; ++i) { CHECK(!shimmy.Tick()); }
}

static void cancellations_require_open()
{
    bool Input::* const gates[] = { &Input::enabled, &Input::allowed, &Input::tracked,
        &Input::contactValid };
    for (auto field : gates) {
        Fixture f; f.Start(); CHECK(!f.Tick(kQualifyMs - 20));
        f.in.*field = false; CHECK(!f.Tick());
        f.in.*field = true;
        for (int i = 0; i < 6; ++i) { CHECK(!f.Tick()); }
        f.Start(); CHECK(f.Tick(kQualifyMs));
    }
    Fixture context;
    context.Start(); CHECK(!context.Tick(kQualifyMs - 20));
    ++context.in.context; CHECK(!context.Tick());
    for (int i = 0; i < 6; ++i) { CHECK(!context.Tick()); }
    context.Start(); CHECK(context.Tick(kQualifyMs));
    Fixture explicitCancel;
    explicitCancel.Start(); explicitCancel.gate.Cancel();
    for (int i = 0; i < 6; ++i) { CHECK(!explicitCancel.Tick()); }
    explicitCancel.Start(); CHECK(explicitCancel.Tick(kQualifyMs));
}

static void native_target_can_arrive_late()
{
    Fixture late;
    late.in.targetMatches = false;
    late.Start();
    for (int i = 0; i < 10; ++i) { CHECK(!late.Tick()); }
    late.in.targetMatches = true; CHECK(!late.Tick());
    CHECK(!late.Tick(kQualifyMs - 1)); CHECK(late.Tick(1));

    Fixture lost;
    lost.Start(); CHECK(!lost.Tick(kQualifyMs - 20));
    lost.in.targetMatches = false; CHECK(!lost.Tick(20));
    lost.in.targetMatches = true; CHECK(!lost.Tick(20));
    CHECK(!lost.Tick(kQualifyMs - 1)); CHECK(lost.Tick(1));

    Fixture stale;
    stale.Start(); CHECK(!stale.Tick(kQualifyMs - 20));
    stale.in.targetMatches = false; CHECK(!stale.Tick(1000));
    stale.in.targetMatches = true; CHECK(!stale.Tick(1000));
    CHECK(!stale.Tick(kQualifyMs - 1)); CHECK(stale.Tick(1));

    Fixture invalid;
    invalid.Start(); invalid.in.targetMatches = false;
    invalid.in.pullDownM = (std::numeric_limits<float>::quiet_NaN)();
    CHECK(!invalid.Tick()); // Missing target never masks terminal invalid geometry.
    invalid.in.targetMatches = true; invalid.in.pullDownM = kMinPullDownM;
    CHECK(!invalid.Tick()); CHECK(!invalid.Tick(kQualifyMs));
    invalid.Start(); CHECK(invalid.Tick(kQualifyMs));
}

static void low_crest_deliberate_pull()
{
    Fixture lowCrest;
    lowCrest.in.headAboveEdgeM = 0.123f; // Recorded near-lip pull which missed the old gate.
    lowCrest.in.bodyRiseM = 0.172f;
    lowCrest.Start(); CHECK(lowCrest.Tick(kQualifyMs));
    const float tooLow[] = { kMinHeadAboveEdgeM - 0.001f, -0.40f, -0.50f }; // trace 20261127_1530: -0.20 is inside the -0.35 gate
    for (float height : tooLow) {
        Fixture f; f.in.headAboveEdgeM = height;
        f.Start();
        for (int i = 0; i < 6; ++i) { CHECK(!f.Tick()); }
    }
}

static void finite_bounded_metrics()
{
    float Input::* const metrics[] = { &Input::bodyRiseM, &Input::pullDownM,
        &Input::handBelowHeadM, &Input::headAboveEdgeM };
    const float bad[] = { (std::numeric_limits<float>::quiet_NaN)(),
        (std::numeric_limits<float>::infinity)(), -(std::numeric_limits<float>::infinity)(),
        kMaxMetricMagnitudeM + 0.001f, -kMaxMetricMagnitudeM - 0.001f };
    for (auto metric : metrics) {
        for (float value : bad) {
            Fixture f; const float original = f.in.*metric;
            f.Start(); f.in.*metric = value; CHECK(!f.Tick(kQualifyMs));
            f.in.*metric = original; CHECK(!f.Tick()); CHECK(!f.Tick(kQualifyMs));
            f.Start(); CHECK(f.Tick(kQualifyMs));
        }
    }
    Fixture maximum;
    maximum.in.bodyRiseM = maximum.in.pullDownM = maximum.in.handBelowHeadM =
        maximum.in.headAboveEdgeM = kMaxMetricMagnitudeM;
    maximum.Start(); CHECK(maximum.Tick(kQualifyMs));
}

static void clock_and_observation_order()
{
    Fixture rollback; rollback.Start(); CHECK(!rollback.Tick(kQualifyMs - 20));
    rollback.in.nowMs -= 1; CHECK(!rollback.gate.Step(rollback.in));
    CHECK(!rollback.Tick(kQualifyMs)); rollback.Start(); CHECK(rollback.Tick(kQualifyMs));

    Fixture duplicate; duplicate.Start();
    for (int i = 0; i < 100; ++i) { CHECK(!duplicate.Tick(0)); }
    CHECK(!duplicate.Tick(kQualifyMs - 1)); CHECK(duplicate.Tick(1));

    Fixture gap; gap.Start();
    CHECK(!gap.Tick(kMaxObservationGapMs + 1)); // No qualification across a long pause.
    CHECK(!gap.Tick(kQualifyMs - 1)); CHECK(gap.Tick(1));
    Fixture exactGap; exactGap.Start(); CHECK(exactGap.Tick(kMaxObservationGapMs));

    Fixture preacquire; preacquire.Open();
    preacquire.in.contactValid = preacquire.in.targetMatches = false;
    for (int i = 0; i < 6; ++i) { CHECK(!preacquire.Tick()); }
    preacquire.in.holding = preacquire.in.contactValid = preacquire.in.targetMatches = true;
    CHECK(!preacquire.Tick()); CHECK(preacquire.Tick(kQualifyMs));

    Fixture interruptedHold; interruptedHold.Start(); CHECK(!interruptedHold.Tick(kQualifyMs - 20));
    interruptedHold.in.holding = false; CHECK(!interruptedHold.Tick(20));
    interruptedHold.in.holding = true; CHECK(!interruptedHold.Tick(20));
    CHECK(!interruptedHold.Tick(kQualifyMs - 1)); CHECK(interruptedHold.Tick(1));

    Fixture contradiction; contradiction.Start();
    contradiction.in.allGripsOpen = true; CHECK(!contradiction.Tick(kQualifyMs));
    contradiction.in.allGripsOpen = false; CHECK(!contradiction.Tick(kQualifyMs));
    contradiction.Start(); CHECK(contradiction.Tick(kQualifyMs));

    Fixture noContactOpen;
    noContactOpen.in.enabled = noContactOpen.in.allowed = noContactOpen.in.tracked = false;
    noContactOpen.in.contactValid = noContactOpen.in.targetMatches = false;
    noContactOpen.Open(); // Physical open is an input observation, not a ledge query.
    noContactOpen.in.enabled = noContactOpen.in.allowed = noContactOpen.in.tracked = true;
    noContactOpen.in.holding = noContactOpen.in.contactValid = noContactOpen.in.targetMatches = true;
    CHECK(!noContactOpen.Tick()); CHECK(noContactOpen.Tick(kQualifyMs));

    Fixture nearLimit;
    nearLimit.in.nowMs = (std::numeric_limits<std::uint64_t>::max)() - 200;
    nearLimit.Start(); CHECK(nearLimit.Tick(kQualifyMs));
    nearLimit.in.nowMs = 0; nearLimit.in.allGripsOpen = true; nearLimit.in.holding = false;
    CHECK(!nearLimit.gate.Step(nearLimit.in)); // Wrapped clock/open sample is rejected.
    nearLimit.in.allGripsOpen = false; nearLimit.in.holding = true;
    CHECK(!nearLimit.Tick(kQualifyMs));
    nearLimit.Start(); CHECK(nearLimit.Tick(kQualifyMs));
}

// trace 20261127_2130 W3: no request while the head faces away from the held wall; turning back qualifies on the same grip cycle.
static void facing_away_refuses()
{
    Fixture f;
    f.in.headWallDot = kMinHeadWallDot - 0.01f;
    f.Start();
    for (int i = 0; i < 10; ++i) { CHECK(!f.Tick(kQualifyMs)); }
    f.in.headWallDot = kMinHeadWallDot; // inclusive
    CHECK(!f.Tick()); CHECK(f.Tick(kQualifyMs));

    Fixture unknown;
    unknown.in.headWallDot = std::numeric_limits<float>::quiet_NaN(); // not known = no gate
    unknown.Start(); CHECK(unknown.Tick(kQualifyMs));

    Fixture d;
    CHECK(FacingWall(d.in) && InFinishPose(d.in)); // the default (1) faces the wall
    d.in.headWallDot = -1.0f; CHECK(!FacingWall(d.in)); CHECK(!InFinishPose(d.in));
}

// trace 20261127_2215 W7: the gate records WHY it disarmed (log only); an already-disarmed gate does not overwrite the reason.
static void cancel_reasons_are_recorded()
{
    Fixture f; f.in.headWallDot = -1.0f; // hold, not finishing
    f.Start(); CHECK(f.gate.Armed());
    f.in.contactValid = false; CHECK(!f.Tick());
    CHECK(!f.gate.Armed() && f.gate.LastCancel() == CancelReason::Contact);
    f.in.allowed = false; CHECK(!f.Tick());
    CHECK(f.gate.LastCancel() == CancelReason::Contact); // already disarmed: kept
    Fixture n; n.in.headWallDot = -1.0f; n.Start(); n.in.allowed = false; CHECK(!n.Tick());
    CHECK(n.gate.LastCancel() == CancelReason::NotAllowed);
    Fixture t; t.in.headWallDot = -1.0f; t.Start(); t.in.tracked = false; CHECK(!t.Tick());
    CHECK(t.gate.LastCancel() == CancelReason::NotTracked);
    Fixture r; r.Start(); CHECK(r.Tick(kQualifyMs)); CHECK(r.gate.LastCancel() == CancelReason::Requested);
    Fixture e; e.Start(); e.gate.Cancel(); CHECK(e.gate.LastCancel() == CancelReason::External);
    CHECK(std::string(CancelReasonName(CancelReason::NotAllowed)).find("not allowed") == 0);
}

int main()
{
    cancel_reasons_are_recorded();
    facing_away_refuses();
    deliberate_pull_and_one_request();
    independent_thresholds_and_continuity();
    cancellations_require_open();
    native_target_can_arrive_late();
    low_crest_deliberate_pull();
    finite_bounded_metrics();
    clock_and_observation_order();
    std::printf("mantle_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
