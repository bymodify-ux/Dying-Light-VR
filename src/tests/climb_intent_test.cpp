// Standalone policy tests. No adapter, native physics, or headset behavior is exercised.
#include "climb_intent_logic.h"
#include "loot_grip_arbitration.h"

#include <cstdio>
#include <cstdint>
#include <limits>

namespace {
using dlvr::climbintent::Machine;
int checks = 0;
int failures = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #expr); } } while (false)

void first_observation_needs_open()
{
    Machine m;
    CHECK(!m.Owned() && m.Token(0) == 0);
    m.Observe(true, true, false, 10, 1);
    CHECK(!m.TryClaim(true, false, 10));
    m.Observe(true, true, false, 20, 1);
    CHECK(!m.TryClaim(true, false, 20));
    CHECK(!m.Owned());
    m.Observe(true, false, false, 30, 1);
    m.Observe(true, true, false, 40, 1);
    CHECK(m.TryClaim(true, false, 40));
    CHECK(m.Owned() && m.Token(40) != 0);
}

void early_and_late_share_one_cycle()
{
    Machine early;
    early.Observe(true, false, false, 0, 1);
    early.Observe(true, true, false, 10, 1);
    CHECK(early.TryClaim(true, false, 10));
    const auto id = early.Token(10);
    CHECK(id != 0);
    CHECK(early.TryClaim(true, false, 11));
    CHECK(early.Token(11) == id);
    // An established owner is not revoked by an accidental competing proposal.
    CHECK(early.TryClaim(true, true, 11));
    CHECK(early.Owned() && early.Token(11) == id);

    Machine late;
    late.Observe(true, false, false, 0, 1);
    late.Observe(true, true, false, 10, 1);
    CHECK(!late.TryClaim(false, false, 10));
    CHECK(!late.Owned() && late.Token(10) == 0);
    CHECK(late.TryClaim(true, false, 15));
    CHECK(late.Owned() && late.Token(15) != 0);
    // Geometry is deliberately absent from the policy: contact can arrive later.
    late.Observe(true, true, false, 100, 1);
    CHECK(late.Token(100) != 0);
}

void contextual_owner_cannot_be_stolen()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 10, 1);
    CHECK(!m.TryClaim(true, true, 10));
    CHECK(!m.TryClaim(true, false, 10));
    CHECK(!m.Owned() && m.Token(10) == 0);
    m.Observe(true, true, false, 20, 1);
    CHECK(!m.TryClaim(true, false, 20));
    m.Observe(true, false, false, 30, 1);
    m.Observe(true, true, false, 40, 1);
    CHECK(m.TryClaim(true, false, 40));

    Machine missed;
    missed.Observe(true, false, false, 0, 1);
    missed.Observe(true, true, false, 10, 1);
    CHECK(!missed.TryClaim(false, false, 10));
    missed.Observe(true, true, false, 11, 1);
    CHECK(!missed.TryClaim(true, false, 11)); // Late means same poll, not a later held sample.
    CHECK(!missed.Owned());
    missed.Observe(true, false, false, 12, 1);
    CHECK(!missed.TryClaim(true, true, 12)); // Another owner's release edge is not a new refusal.
    missed.Observe(true, true, false, 13, 1);
    CHECK(missed.TryClaim(true, false, 13));
}

void timeout_owns_until_release()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 100, 1);
    CHECK(m.TryClaim(true, false, 125));
    const auto id = m.Token(125);
    CHECK(id != 0);
    CHECK(m.PressedAt() == 100); // Sweep starts at the raw press, not the later claim.
    CHECK(m.Token(449) == id);
    CHECK(m.Token(450) == 0); // 350ms from press, not claim.
    CHECK(m.Owned());
    m.Observe(true, true, false, 700, 1);
    CHECK(m.TryClaim(true, false, 700)); // Still this cycle's owner, not a new intent.
    CHECK(m.Owned() && m.Token(700) == 0);
    m.Observe(true, false, false, 710, 1);
    CHECK(m.Owned() && m.Token(710) == 0); // Consume the release edge too.
    CHECK(m.TryClaim(false, true, 710)); // Late finalization preserves that release ownership.
    m.Observe(true, false, false, 720, 1);
    CHECK(!m.Owned());

    Machine slowClaim;
    slowClaim.Observe(true, false, false, 0, 1);
    slowClaim.Observe(true, true, false, 100, 1);
    CHECK(!slowClaim.TryClaim(true, false, 450));
    CHECK(!slowClaim.Owned() && slowClaim.Token(450) == 0);
}

void consumed_or_old_tokens_never_regrab()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 10, 1);
    CHECK(m.TryClaim(true, false, 10));
    const auto first = m.Token(10);
    m.Consume(0); m.Consume(first + 1);
    CHECK(m.Token(11) == first);
    m.Consume(first);
    CHECK(m.Owned() && m.Token(11) == 0);
    m.Observe(true, true, false, 20, 1);
    CHECK(m.TryClaim(true, false, 20));
    CHECK(m.Token(20) == 0); // Lost anchor cannot rearm this grip.
    m.Observe(true, false, false, 30, 1);
    CHECK(m.Owned());
    m.Observe(true, true, false, 40, 1);
    CHECK(!m.Owned());
    CHECK(m.TryClaim(true, false, 40));
    const auto second = m.Token(40);
    CHECK(second > first);
    m.Consume(first);
    CHECK(m.Token(41) == second); // Stale game-thread acknowledgement cannot eat the next cycle.
}

void cancellations_require_real_release()
{
    for (int reason = 0; reason < 4; ++reason) {
        Machine m;
        m.Observe(true, false, false, 10, 1);
        m.Observe(true, true, false, 20, 1);
        CHECK(m.TryClaim(true, false, 20));
        const auto first = m.Token(20);
        switch (reason) {
        case 0: m.Observe(false, false, false, 30, 1); break; // Invalid input is not release.
        case 1: m.Observe(true, true, true, 30, 1); break; // Menu or disabled mode.
        case 2: m.Observe(true, true, false, 30, 2); break; // Player/world/origin change.
        default: m.Observe(true, true, false, 19, 1); break; // Clock reversal.
        }
        CHECK(m.Owned() && m.Token(30) == 0);
        const std::uint64_t context = reason == 2 ? 2u : 1u;
        m.Observe(true, true, false, 40, context);
        CHECK(m.TryClaim(true, false, 40));
        CHECK(m.Owned() && m.Token(40) == 0);
        m.Observe(true, false, false, 50, context);
        CHECK(m.Owned());
        m.Observe(true, true, false, 60, context);
        CHECK(m.TryClaim(true, false, 60));
        CHECK(m.Token(60) > first); // Resetting context never resets token numbering.
    }

    Machine unclaimed;
    unclaimed.Observe(true, false, false, 0, 1);
    unclaimed.Observe(true, true, true, 10, 1);
    CHECK(!unclaimed.TryClaim(true, false, 10));
    unclaimed.Observe(true, true, false, 20, 1);
    CHECK(!unclaimed.TryClaim(true, false, 20));
    CHECK(!unclaimed.Owned()); // Cancellation cannot invent ownership of someone else's cycle.
}

void open_during_blocking_is_a_real_release()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 10, 1);
    CHECK(m.TryClaim(true, false, 10));
    m.Observe(true, false, true, 20, 2);
    CHECK(m.Owned() && m.Token(20) == 0);
    m.Observe(true, false, true, 30, 2);
    CHECK(!m.Owned());
    m.Observe(true, true, false, 40, 2);
    CHECK(m.TryClaim(true, false, 40));
}

void boundary_times_and_independent_hands()
{
    Machine left, right;
    left.Observe(true, false, false, 0, 0);
    right.Observe(true, false, false, 0, 0);
    left.Observe(true, true, false, 1, 0);
    right.Observe(true, true, false, 1, 0);
    CHECK(left.TryClaim(true, false, 1));
    CHECK(!right.TryClaim(true, true, 1));
    CHECK(left.Owned() && !right.Owned());
    CHECK(left.Token(0) == 0); // Future-dated observation is never acquisition evidence.
    CHECK(left.Token(1) != 0);
    CHECK(left.Token(350) != 0);
    CHECK(left.Token(351) == 0);

    Machine nearWrap;
    const auto max = (std::numeric_limits<std::uint64_t>::max)();
    nearWrap.Observe(true, false, false, max - 20, 1);
    nearWrap.Observe(true, true, false, max - 10, 1);
    CHECK(nearWrap.TryClaim(true, false, max - 10));
    CHECK(nearWrap.Token(max) != 0); // No deadline-addition overflow.
    nearWrap.Observe(true, true, false, 1, 1);
    CHECK(nearWrap.Owned() && nearWrap.Token(1) == 0);
}

void direct_cancel_disarms_between_pad_observations()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 10, 1);
    CHECK(m.TryClaim(true, false, 10));
    m.Cancel();
    CHECK(m.Owned() && m.Token(11) == 0 && m.Token(12) == 0);
    m.Observe(true, true, false, 20, 1);
    CHECK(m.Owned() && m.Token(20) == 0);
    m.Observe(true, false, false, 30, 1);
    m.Observe(true, true, false, 40, 1);
    CHECK(m.TryClaim(true, false, 40) && m.Token(40) != 0);
}

// Same early/late order as ClimbPadPoll -> LootPoll -> ClimbPadFinalize. The
// actual loot decision and production query observer run here, not a fake mask.
struct LootAndClimb {
    Machine climb;
    looting::HandMachine loot;
    dlvr::climbintent::LootQueryReservation query;
    looting::Params params;
    looting::Input input;
    looting::Output output;
    bool contact = false, handAvailable = true, handMapped = true;
    bool blocked = false, valid = true, otherOwned = false;
    std::uint64_t context = 1;

    LootAndClimb() { params.dragEnabled = true; params.lateArmS = 0.15; input.limbPending = true; }
    void Poll(std::uint64_t now, bool down)
    {
        climb.Observe(valid, down, blocked, now, context);
        if (!climb.Waiting() && contact) climb.TryClaim(handAvailable, otherOwned, now);
        else if (otherOwned) climb.TryClaim(false, true, now);
        input.gripDown = down && !climb.Owned();
        input.gripOwnedElsewhere = otherOwned;
        input.blocked = blocked;
        input.nowS = static_cast<double>(now) * 0.001;
        output = loot.Step(input, params);
        query.Observe(input, params, output, handMapped);
        const bool actualOwner = otherOwned || (output.withholdGrip && !query.Pending());
        if (query.Pending() && !actualOwner) climb.Defer(handAvailable, now);
        else climb.TryClaim(handAvailable, actualOwner, now);
    }
};

void real_loot_query_can_decline_the_same_press()
{
    for (int result = 0; result < 2; ++result) {
        LootAndClimb f;
        f.Poll(0, false); f.Poll(10, true);
        CHECK(f.output.state == looting::State::Waiting && f.query.Pending());
        CHECK(f.climb.Waiting() && !f.climb.Owned() && f.climb.Token(10) == 0);
        f.contact = true;
        f.Poll(30, true);
        CHECK(f.climb.Waiting() && !f.climb.Owned()); // Contact cannot steal the pending query.
        f.input.limbPending = false;
        f.input.bodyDist = result == 0 ? -1.0f : 0.5f;
        f.Poll(60, true);
        CHECK(f.output.noArm && f.output.state == looting::State::Idle && !f.query.Pending());
        CHECK(f.climb.Owned() && f.climb.Token(60) != 0 && f.climb.PressedAt() == 10);
        CHECK(f.climb.Token(359) != 0 && f.climb.Token(360) == 0);
    }
}

void real_loot_owner_or_spent_cycle_cannot_be_stolen()
{
    for (int drag = 0; drag < 2; ++drag) {
        LootAndClimb f;
        f.params.dragEnabled = drag != 0;
        f.Poll(0, false); f.Poll(10, true);
        f.contact = true; f.input.limbPending = false; f.input.bodyDist = 0.1f;
        f.input.onTorso = drag == 0;
        f.Poll(40, true);
        CHECK(f.output.state == (drag ? looting::State::Dragging : looting::State::Settling));
        CHECK(!f.query.Pending() && !f.climb.Waiting() && !f.climb.Owned());
        f.input.bodyDist = -1.0f;
        f.Poll(50, true);
        CHECK(f.output.state == (drag ? looting::State::Idle : looting::State::Spent));
        CHECK(!f.output.withholdGrip && !f.climb.Owned() && f.climb.Token(50) == 0);
        f.Poll(60, true); CHECK(!f.climb.Owned());
        f.contact = false; f.Poll(70, false); f.input.limbPending = true; f.Poll(80, true);
        CHECK(f.climb.Waiting());
        f.input.limbPending = false; f.Poll(100, true);
        CHECK(f.climb.Owned() && f.climb.Token(100) != 0);
    }
}

void loot_timeout_is_not_an_explicit_no_owner_result()
{
    LootAndClimb f;
    f.Poll(0, false); f.Poll(10, true);
    f.contact = true; f.Poll(170, true); // Native limb query still pending beyond loot's 150ms timeout.
    CHECK(f.output.state == looting::State::Idle && f.output.noArm && !f.output.withholdGrip);
    CHECK(f.query.Pending() && f.climb.Waiting() && !f.climb.Owned());
    f.input.limbPending = false; f.Poll(180, true);
    CHECK(!f.output.noArm && f.query.Pending() && !f.climb.Owned()); // No fresh decision after Idle.
    f.Poll(360, true);
    CHECK(!f.climb.Waiting() && !f.climb.Owned() && f.climb.Token(360) == 0);
    f.Poll(370, true); CHECK(!f.climb.Owned());
    f.Poll(380, false); CHECK(!f.query.Pending());
    f.Poll(390, true); CHECK(f.climb.Owned());

    LootAndClimb unmapped;
    unmapped.Poll(0, false); unmapped.Poll(10, true);
    unmapped.input.limbPending = false; unmapped.handMapped = false; unmapped.Poll(20, true);
    CHECK(unmapped.query.Pending() && !unmapped.climb.Owned());
    unmapped.handMapped = true; unmapped.Poll(30, true);
    CHECK(unmapped.query.Pending() && !unmapped.climb.Owned());
}

void deferred_cancellation_needs_a_new_physical_cycle()
{
    for (int reason = 0; reason < 6; ++reason) {
        LootAndClimb f;
        f.Poll(0, false); f.Poll(10, true);
        CHECK(f.climb.Waiting());
        switch (reason) {
        case 0: f.valid = false; break;
        case 1: f.blocked = true; break;
        case 2: ++f.context; break;
        case 3: f.otherOwned = true; break; // Holster/reload/push-grab reservation.
        case 4: f.handAvailable = false; break;
        default: f.climb.Cancel(); break; // Cancellation between pad callbacks.
        }
        f.Poll(20, true);
        CHECK(!f.climb.Waiting() && !f.climb.Owned());
        f.valid = f.handAvailable = true; f.blocked = f.otherOwned = false;
        f.input.limbPending = false; f.Poll(30, true);
        CHECK(!f.climb.Owned() && f.climb.Token(30) == 0);
        f.Poll(40, false); f.Poll(50, true);
        CHECK(f.climb.Owned() && f.climb.Token(50) != 0);
    }
}
// trace 20261127_2215 W5: a launch flight keeps a LIVE token alive until the release; an expired one is never revived; the flight's end
// returns the normal window; a release ends it.
void flight_keeps_a_live_token()
{
    Machine m;
    m.Observe(true, false, false, 0, 1);
    m.Observe(true, true, false, 100, 1);
    CHECK(m.TryClaim(true, false, 100));
    const auto id = m.Token(100);
    CHECK(id != 0);
    m.UpdateFlight(true, 200);
    CHECK(m.Token(2000) == id);              // far past 350 ms, still live in the flight
    m.UpdateFlight(false, 2100);
    CHECK(m.Token(2100) == 0);               // the flight ended: the 350 ms window applies again (expired)
    m.UpdateFlight(true, 2200);
    CHECK(m.Token(2200) == 0);               // not revived

    Machine r;
    r.Observe(true, false, false, 0, 1);
    r.Observe(true, true, false, 10, 1);
    CHECK(r.TryClaim(true, false, 10));
    r.UpdateFlight(true, 20);
    r.Observe(true, false, false, 900, 1);   // grip opened
    r.UpdateFlight(true, 910);
    CHECK(r.Token(910) == 0);
    r.Observe(true, true, false, 920, 1);    // a fresh press in the flight claims and lives on
    CHECK(r.TryClaim(true, false, 920));
    r.UpdateFlight(true, 930);
    CHECK(r.Token(1900) != 0);

    Machine late;                            // a press already expired when the flight starts is not revived
    late.Observe(true, false, false, 0, 1);
    late.Observe(true, true, false, 10, 1);
    CHECK(late.TryClaim(true, false, 10));
    late.UpdateFlight(true, 500);
    CHECK(late.Token(500) == 0);
}
} // namespace

int main()
{
    flight_keeps_a_live_token();
    first_observation_needs_open();
    early_and_late_share_one_cycle();
    contextual_owner_cannot_be_stolen();
    timeout_owns_until_release();
    consumed_or_old_tokens_never_regrab();
    cancellations_require_real_release();
    open_during_blocking_is_a_real_release();
    boundary_times_and_independent_hands();
    direct_cancel_disarms_between_pad_observations();
    real_loot_query_can_decline_the_same_press();
    real_loot_owner_or_spent_cycle_cannot_be_stolen();
    loot_timeout_is_not_an_explicit_no_owner_result();
    deferred_cancellation_needs_a_new_physical_cycle();
    std::printf("climb_intent_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
