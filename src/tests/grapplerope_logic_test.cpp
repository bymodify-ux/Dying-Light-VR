// Standalone unit test for src/ovr2xr/grapplerope_logic.h - NOT part of the DLL build.
// grapple_rope_swing (trace docs/traces/20261202_1330_grapple_rope_swing.md): the leoamaro01 fork's test (PR #45 head 6e52cdb) minus its
// trigger-swap / hand cases (not ported - Jay: "we're not changing LT/RT"), plus the gates and RT's withhold (each made to miss).
// The pendulum keeps its energy and length, momentum is kept at the catch, the pull is an acceleration along the rope, the reel, the
// end rules, the throw wait. Exit code = number of failures.
#include "grapplerope_logic.h"

#include <cmath>
#include <cstdio>

using namespace dlvr::grapplerope;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

static bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

// The walk moves the body at exactly what it is sent (the fork's run 15 measurement in the air): feet += v dt.
struct Sim {
    Rope  r;
    float feet[3];
    StepOut last;
    void Step(float dt, float pull = 0.0f, bool grounded = false)
    {
        last = RopeStep(r, feet, dt, grounded, pull);
        for (int i = 0; i < 3; ++i) { feet[i] += last.v[i] * dt; }
    }
};

static const float kAnchor[3] = { 0.0f, 20.0f, 0.0f };

// Feet placed so the hands are at (x, y, z).
static Sim At(float x, float y, float z, const float v0[3])
{
    Sim s;
    s.feet[0] = x; s.feet[1] = y - kHandUpM; s.feet[2] = z;
    StartRope(s.r, kAnchor, s.feet, v0, 1000);
    return s;
}

static void pendulum_keeps_length_and_energy()
{
    // let go from level with the hook, 6 m out: at the bottom the speed is sqrt(2 g L) = 10.85 m/s
    const float v0[3] = {};
    Sim s = At(6.0f, 20.0f, 0.0f, v0);
    CHECK(Near(s.r.len, 6.0f, 1e-4f));
    float maxSpeed = 0.0f, maxStretch = 0.0f, minX = 1e9f;
    for (int i = 0; i < 90 * 3; ++i) {   // 3 s at 90 Hz: past the bottom and up the far side
        s.Step(1.0f / 90.0f);
        const float sp = Len3(s.last.v);
        if (sp > maxSpeed) { maxSpeed = sp; }
        if (s.last.dist - s.r.len > maxStretch) { maxStretch = s.last.dist - s.r.len; }
        if (s.feet[0] < minX) { minX = s.feet[0]; }
    }
    CHECK(maxSpeed > 0.85f * std::sqrt(2.0f * kGravity * 6.0f));
    CHECK(maxSpeed < 1.10f * std::sqrt(2.0f * kGravity * 6.0f));
    CHECK(maxStretch < 0.15f);           // the rope holds its length
    CHECK(minX < -3.0f);                 // it swung through to the far side
    CHECK(s.r.len > 5.5f);               // a taut swing is not reeled in
    CHECK(s.r.sawAir);
}

static void momentum_at_the_catch_is_kept()
{
    // caught right under the hook running sideways at 6 m/s: the swing rises about v^2 / 2g = 1.83 m
    const float v0[3] = { 6.0f, 0.0f, 0.0f };
    Sim s = At(0.0f, 12.0f, 0.0f, v0);
    float top = -1e9f;
    for (int i = 0; i < 90 * 2; ++i) {
        s.Step(1.0f / 90.0f);
        if (s.feet[1] + kHandUpM > top) { top = s.feet[1] + kHandUpM; }
    }
    CHECK(top - 12.0f > 1.4f);
    CHECK(top - 12.0f < 2.2f);
}

static void pull_closes_in_and_stops_at_its_speed()
{
    const float v0[3] = {};
    Sim s = At(0.0f, 10.0f, 0.0f, v0);   // hanging 10 m under the hook
    float maxClosing = 0.0f;
    for (int i = 0; i < 45; ++i) {   // 0.5 s
        s.Step(1.0f / 90.0f, 12.0f);
        if (s.last.closing > maxClosing) { maxClosing = s.last.closing; }
        CHECK(s.last.pulled || s.last.closing >= 11.9f);
    }
    CHECK(maxClosing <= 12.0f + 0.2f);     // never faster than the pull's speed
    CHECK(maxClosing > 6.0f);              // and it got going
    CHECK(s.r.len < 10.0f - 2.0f);         // the reel took the rope in behind it
    CHECK(s.last.dist < 8.0f);
}

static void pull_at_the_shipped_speed()
{
    // the compiled kPullMps (7.59): after a second of RT the body closes at that speed, not more
    const float v0[3] = {};
    Sim s = At(0.0f, 10.0f, 0.0f, v0);
    for (int i = 0; i < 90; ++i) { s.Step(1.0f / 90.0f, kPullMps); }
    CHECK(s.last.closing <= kPullMps + 0.2f);
    CHECK(s.last.closing > kPullMps - 1.5f);
}

// The across-the-rope speed RopeStep reports for its own rope direction (StepOut::across).
static float Across(const Sim& s) { return s.last.across; }

static void pull_keeps_the_swing_without_spin_up()
{
    // trace 20261202_1435 (GR2: the 1420 fade ate the swing - rope #12 11.96 -> 3.52 m/s; Jay: "Keep it, no spin-up"). Isolated from
    // gravity (grounded = true: a horizontal swing around a hook at hand height, 6 m out, 6 m/s across): any growth of the across speed
    // can only be the spin-up of a shortening rope. RT held 1 s: the across speed never grows past the 6 m/s it had at the press, and
    // after 0.2 s it is still all there (kept). CONTROL 2026-12-02 (scratch nofade, the cap removed): this must FAIL.
    const float v0[3] = { 0.0f, 0.0f, 6.0f };
    Sim s = At(6.0f, 20.0f, 0.0f, v0);
    float maxAcross = 0.0f;
    for (int i = 0; i < 90; ++i) {
        s.Step(1.0f / 90.0f, kPullMps, true);
        const float a = Across(s);
        if (a > maxAcross) { maxAcross = a; }
    }
    CHECK(maxAcross <= 6.0f + 0.05f);   // no spin-up
    CHECK(s.r.len < 6.0f - 1.0f);       // the reel took the rope in
    Sim k = At(6.0f, 20.0f, 0.0f, v0);
    for (int i = 0; i < 18; ++i) { k.Step(1.0f / 90.0f, kPullMps, true); }
    CHECK(Across(k) > 5.5f);            // the swing is kept (GR2's loss gone)
    // MISS: no pull - the swing is untouched as before
    const float vs[3] = { 5.0f, 0.0f, 0.0f };
    Sim f = At(0.0f, 10.0f, 0.0f, vs);
    for (int i = 0; i < 20; ++i) { f.Step(1.0f / 90.0f); }
    CHECK(f.last.v[0] > 4.0f);
}

static void pull_reaches_a_streetlight_instead_of_orbiting()
{
    // the hook at hand height 3 m to the side, moving up across the rope at 6 m/s, RT held: within 2 s the hands reach the arrival
    // distance (the rope lets go there). ⚠ CONTROL RUN 2026-12-02 (scratch/20261202_xhair_test/nofade): this case ALSO passes with the
    // fade removed - the pure model arrives either way, so it does NOT reproduce GR1's streetlight orbit (that rope was untraced; the
    // in-game cause is not established - candidate: the vertical reaching the body only through the lagging, up-only walk lift). A
    // regression check on arrival, not proof of the orbit fix.
    const float v0[3] = { 0.0f, 6.0f, 0.0f };
    Sim s = At(3.0f, 20.0f, 0.0f, v0);
    bool arrived = false;
    for (int i = 0; i < 180 && !arrived; ++i) {
        s.Step(1.0f / 90.0f, kPullMps);
        arrived = s.last.dist <= kArriveM;
    }
    CHECK(arrived);
}

static void vertical_runaway_is_reconciled()
{
    Rope r;
    r.on = true;
    r.v[1] = 30.0f;
    CHECK(!VertCheck(r, 30.0f, 0.0f));
    CHECK(!VertCheck(r, 30.0f, 0.0f));
    CHECK(VertCheck(r, 30.0f, 0.0f));          // three blocked calls: the rope's vy = what the body did
    CHECK(r.v[1] == 0.0f);
    r.v[1] = -5.3f;
    CHECK(!VertCheck(r, -5.3f, -5.2f));        // MISS: the body follows (GR1 rope #4's fall) - never changed
    CHECK(!VertCheck(r, -5.3f, -5.2f));
    CHECK(!VertCheck(r, -5.3f, -5.2f));
    CHECK(r.v[1] == -5.3f);
    CHECK(!VertCheck(r, 0.8f, 0.0f));          // MISS: under 1 m/s sent is never blocked
    r.v[1] = 8.0f;
    CHECK(!VertCheck(r, 8.0f, -1.0f));
    CHECK(!VertCheck(r, 8.0f, 6.0f));          // a free call breaks the run
    CHECK(!VertCheck(r, 8.0f, -1.0f));
    CHECK(!VertCheck(r, 8.0f, -1.0f));
    CHECK(VertCheck(r, 8.0f, -1.0f));          // opposite sign counts as blocked
}

static void yank_hands_back()
{
    CHECK(YankBack(1.0f, kYankMps));
    CHECK(YankBack(kPullOn, 3.0f));
    CHECK(!YankBack(kPullOn - 0.01f, 3.0f));   // MISS: RT not held
    CHECK(!YankBack(1.0f, kYankMps - 0.01f));  // MISS: too slow
    CHECK(!YankBack(1.0f, -3.0f));             // MISS: the hand moving AWAY from the head
    CHECK(Near(HandBackLimit(4.0f, 3.0f), 7.0f, 1e-6f));
    CHECK(Near(HandBackLimit(4.0f, 1.0e6f), 4.0f + kGameLimitS, 1e-6f));   // our own 1e6 is never handed back
    CHECK(Near(HandBackLimit(-1.0f, 0.0f), kGameLimitS, 1e-6f));
}

static void slack_is_reeled_in_never_below_the_minimum()
{
    // flying straight at the hook: slack all the way, the length follows the distance down to kMinLenM
    const float v0[3] = { -10.0f, 0.0f, 0.0f };
    Sim s = At(5.0f, 20.0f, 0.0f, v0);
    for (int i = 0; i < 40; ++i) {
        s.Step(1.0f / 90.0f);
        CHECK(s.r.len >= kMinLenM - 1e-5f);
        CHECK(s.r.len <= s.last.dist + 1e-3f || s.r.len == kMinLenM);
    }
    CHECK(s.r.len < 2.0f);
}

static void taut_rope_takes_the_outward_speed()
{
    const float v0[3] = { 8.0f, 0.0f, 0.0f };   // at full length, moving straight away
    Sim s = At(6.0f, 20.0f, 0.0f, v0);
    s.Step(1.0f / 90.0f);
    CHECK(s.last.closing > -0.5f);   // the outward 8 m/s is gone (only the stretch's small correction is left)
}

static void grounded_keeps_no_fall()
{
    const float v0[3] = { 0.0f, -3.0f, 0.0f };
    Sim s = At(3.0f, 15.0f, 0.0f, v0);
    s.Step(1.0f / 90.0f, 0.0f, true);
    CHECK(s.last.v[1] >= 0.0f);
    CHECK(!s.r.sawAir);
}

static void end_rules()
{
    Rope r;
    const float feet[3] = { 0.0f, 10.0f, 0.0f }, v0[3] = {};
    StartRope(r, kAnchor, feet, v0, 1000);
    // the fork's non-hold rules (kept, unused by the glue)
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1500) == kReNone);
    CHECK(RopeEndCheck(r, true, false, 8.0f, 1500) == kReJump);
    CHECK(RopeEndCheck(r, false, true, 8.0f, 1500) == kReNone);   // caught standing: a leash, not a landing
    r.sawAir = true;
    CHECK(RopeEndCheck(r, false, true, 8.0f, 1500) == kReLanded);
    CHECK(RopeEndCheck(r, false, false, kArriveM - 0.1f, 1500) == kReArrived);
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1000 + kMaxMs + 1) == kReTimeout);
    Rope off;
    CHECK(RopeEndCheck(off, true, true, 0.0f, 1500) == kReNone);
    // HOLD MODE (Jay "Hold to swing" - what the glue calls): only releasing LT lets go - not the jump, a landing or the time
    CHECK(RopeEndCheck(r, true, true, 8.0f, 1000 + kMaxMs + 1, true, true) == kReNone);
    CHECK(RopeEndCheck(r, false, false, kArriveM - 0.1f, 1500, true, true) == kReArrived);   // reaching the hook still lets go
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1500, true, false) == kReReleased);
    CHECK(RopeEndCheck(off, false, false, 8.0f, 1500, true, false) == kReNone);
    // the game's rope leaving its pull ends ours in either mode (the release still names itself first)
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1500, true, true, false) == kReGameEnded);
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1500, false, true, false) == kReGameEnded);
    CHECK(RopeEndCheck(r, false, false, 8.0f, 1500, true, false, false) == kReReleased);
    CHECK(RopeEndCheck(off, false, false, 8.0f, 1500, true, true, false) == kReNone);
}

static void rope_look()
{
    CHECK(!RopeTakesLook(true, true));    // ours, feature on: the view stays the headset's
    CHECK(RopeTakesLook(false, true));    // feature off: the game's view turn
    CHECK(RopeTakesLook(true, false));    // another player's rope: the game's
}

static void game_rope_kept_and_let_go_velocity()
{
    CHECK(KeepGameRopeOn(true, true, 3));
    CHECK(!KeepGameRopeOn(false, true, 3));   // not hold mode: the game's own rules
    CHECK(!KeepGameRopeOn(true, false, 3));   // no rope of ours
    CHECK(!KeepGameRopeOn(true, true, 0));    // the game's rope is not in its pull
    const float rope[3] = { 0.0f, 40.0f, 0.0f }, meas[3] = { 1.0f, -12.0f, 2.0f };
    float out[3];
    LetGoVelocity(kReGameEnded, rope, meas, true, out);   // the runaway +40 is not handed on, the feet's fall is
    CHECK(out[0] == 1.0f && out[1] == -12.0f && out[2] == 2.0f);
    LetGoVelocity(kReGameEnded, rope, meas, false, out);
    CHECK(out[1] == 40.0f);
    LetGoVelocity(kReReleased, rope, meas, true, out);    // a normal let go keeps the swing's own velocity
    CHECK(out[1] == 40.0f);
}

static void free_flight_after_letting_go()
{
    Rope r;
    r.on = false;
    r.v[0] = 8.0f; r.v[1] = 2.0f; r.v[2] = -1.0f;
    FreeStep(r, 0.1f, false);
    CHECK(Near(r.v[0], 8.0f, 1e-6f) && Near(r.v[2], -1.0f, 1e-6f));   // the sideways momentum is kept whole
    CHECK(Near(r.v[1], 2.0f - kGravity * 0.1f, 1e-5f));
    FreeStep(r, 1.0f, false);                                          // a hitch integrates as kMaxDtS
    CHECK(Near(r.v[1], 2.0f - kGravity * 0.2f, 1e-5f));
    r.v[1] = -4.0f;
    FreeStep(r, 0.01f, true);                                          // on the ground: no fall kept
    CHECK(r.v[1] == 0.0f);
}

static void wall_needs_a_run_of_calls()
{
    Rope r;
    r.on = true;
    r.v[0] = 6.0f; r.v[2] = 0.0f;
    const float sent[2] = { 6.0f, 0.0f }, blocked[2] = { 0.5f, 0.0f }, free_[2] = { 5.8f, 0.0f };
    CHECK(!WallCheck(r, sent, blocked));
    CHECK(!WallCheck(r, sent, free_));   // a free call breaks the run
    CHECK(!WallCheck(r, sent, blocked));
    CHECK(!WallCheck(r, sent, blocked));
    CHECK(WallCheck(r, sent, blocked));
    CHECK(Near(r.v[0], 0.5f, 1e-6f));
    const float slow[2] = { 0.8f, 0.0f };
    CHECK(!WallCheck(r, slow, blocked));   // under 1 m/s sent is never a wall
}

static void pull_speed_from_rt()
{
    CHECK(PullMps(true, 0.9f, kPullMps) == kPullMps);
    CHECK(PullMps(true, kPullOn, kPullMps) == kPullMps);           // exactly at the threshold: pulls
    CHECK(PullMps(true, kPullOn - 0.01f, kPullMps) == 0.0f);       // MISS: just under the threshold
    CHECK(PullMps(false, 1.0f, kPullMps) == 0.0f);                 // MISS: no rope -> no pull
    CHECK(PullMps(true, 1.0f, 0.0f) == 0.0f);                      // MISS: no pull speed
}

static void rt_withheld_only_on_a_rope()
{
    CHECK(WithholdRT(true));
    CHECK(!WithholdRT(false));   // MISS: no rope -> RT is the game's attack as always
}

static void gates()
{
    CHECK(RopeAllowed(true, true, 0, false));
    CHECK(!RopeAllowed(false, true, 0, false));   // MISS: the switch off
    CHECK(!RopeAllowed(true, false, 0, false));   // MISS: not the local player
    CHECK(!RopeAllowed(true, true, 1, false));    // MISS: a co-op peer (Jay: single-player only)
    CHECK(!RopeAllowed(true, true, 0, true));     // MISS: a climb holds the player
}

// A press with no target waits (L2 withheld) while held, up to holdMs; it reaches the game when a target appears.
static void fire_waits_for_a_target()
{
    // a target at the press: passes at once, never withheld
    FireBuf b;
    FireOut o = FireBufferStep(b, true, true, true, 1000, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeNone);
    o = FireBufferStep(b, true, true, false, 1010, kFireHoldMs);   // the target lost while held: still the game's press
    CHECK(!o.withhold);
    FireBufferStep(b, true, false, false, 1020, kFireHoldMs);
    // no target: waits, then fires when one appears
    o = FireBufferStep(b, true, true, false, 2000, kFireHoldMs);
    CHECK(o.withhold && o.event == kFeWaiting);
    o = FireBufferStep(b, true, true, false, 2200, kFireHoldMs);
    CHECK(o.withhold && o.event == kFeNone);
    o = FireBufferStep(b, true, true, true, 2300, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeFired && o.waitedMs == 300);
    o = FireBufferStep(b, true, true, true, 2310, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeNone);
    FireBufferStep(b, true, false, true, 2400, kFireHoldMs);
    // no target for the wait: handed on (the game's miss)
    o = FireBufferStep(b, true, true, false, 3000, kFireHoldMs);
    CHECK(o.withhold);
    o = FireBufferStep(b, true, true, false, 3000 + kFireHoldMs - 1, kFireHoldMs);
    CHECK(o.withhold);
    o = FireBufferStep(b, true, true, false, 3000 + kFireHoldMs, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeTimedOut);
    o = FireBufferStep(b, true, true, true, 3600, kFireHoldMs);    // a target after the timeout: no second press (still held)
    CHECK(!o.withhold && o.event == kFeNone);
    FireBufferStep(b, true, false, false, 3700, kFireHoldMs);
    // released while waiting: nothing reaches the game
    FireBufferStep(b, true, true, false, 4000, kFireHoldMs);
    o = FireBufferStep(b, true, false, false, 4100, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeReleased);
    // off (0 ms) or not eligible: every press passes
    o = FireBufferStep(b, true, true, false, 5000, 0);
    CHECK(!o.withhold);
    FireBufferStep(b, true, false, false, 5100, 0);
    o = FireBufferStep(b, false, true, false, 6000, kFireHoldMs);
    CHECK(!o.withhold);
    o = FireBufferStep(b, true, true, false, 6100, kFireHoldMs);   // eligible mid-press: not a new press, not withheld
    CHECK(!o.withhold);
    FireBufferStep(b, true, false, false, 6200, kFireHoldMs);
    // the hook put away (or a rope caught) while waiting: handed on
    FireBufferStep(b, true, true, false, 7000, kFireHoldMs);
    o = FireBufferStep(b, false, true, false, 7100, kFireHoldMs);
    CHECK(!o.withhold && o.event == kFeDropped);
}

static void enemy_on_the_hook_is_the_games()
{
    CHECK(RopeIsOurs(true, false));
    CHECK(!RopeIsOurs(true, true));
    CHECK(!RopeIsOurs(false, false));
    CHECK(!RopeIsOurs(false, true));
}

// Jay 2026-12-05 "A.": with infinite grapple range, a long hook that catches after LT was released goes into the game's own pull.
static void long_catch_after_release_auto_pulls()
{
    CHECK(AutoPullOnCatch(true, true, false));    // cheat on, the catch's first call, LT up -> the game's pull
    CHECK(!AutoPullOnCatch(true, true, true));    // LT still held at the catch -> the swing, as always
    CHECK(!AutoPullOnCatch(true, false, false));  // released LATER -> let go, as always
    CHECK(!AutoPullOnCatch(false, true, false));  // cheat off -> unchanged (let go)
}

int main()
{
    long_catch_after_release_auto_pulls();
    fire_waits_for_a_target();
    enemy_on_the_hook_is_the_games();
    pendulum_keeps_length_and_energy();
    momentum_at_the_catch_is_kept();
    pull_closes_in_and_stops_at_its_speed();
    pull_at_the_shipped_speed();
    pull_keeps_the_swing_without_spin_up();
    pull_reaches_a_streetlight_instead_of_orbiting();
    vertical_runaway_is_reconciled();
    yank_hands_back();
    slack_is_reeled_in_never_below_the_minimum();
    taut_rope_takes_the_outward_speed();
    grounded_keeps_no_fall();
    end_rules();
    game_rope_kept_and_let_go_velocity();
    rope_look();
    free_flight_after_letting_go();
    wall_needs_a_run_of_calls();
    pull_speed_from_rt();
    rt_withheld_only_on_a_rope();
    gates();
    std::printf("grapplerope_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
