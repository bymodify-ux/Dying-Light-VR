// Standalone unit test for src_beta/src/ovr2xr/cheats_logic.h - NOT part of the DLL build.
// The Cheats tab's pure decisions (plan docs/superpowers/plans/2026-12-04-cheats-tab.md): the co-op gate, the kick boxes,
// the apply / restore step, and each row's own pure part. Exit code = number of failures.
#include "cheats_logic.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace dlvr::cheats;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

static bool Same(Applied a, Applied b) { return a.on == b.on && a.restored == b.restored; }

// Jay: "Kick won't be a slider. 4 boxes, 1x, 10x, 100x, 1000"
static void kick_boxes()
{
    static_assert(kKickBoxCount == 4, "four kick boxes");
    CHECK(KickMultiplier(0) == 1.0f);
    CHECK(KickMultiplier(1) == 10.0f);
    CHECK(KickMultiplier(2) == 100.0f);
    CHECK(KickMultiplier(3) == 1000.0f);
    CHECK(std::strcmp(KickLabel(0), "1x") == 0);
    CHECK(std::strcmp(KickLabel(3), "1000x") == 0);
}

// Review Focus 3: a hand-edited index never indexes past the table.
static void KickClamp()
{
    CHECK(KickIndexClamp(-1) == 0);
    CHECK(KickIndexClamp(7) == 3);
    CHECK(KickIndexClamp(2) == 2);
    CHECK(KickMultiplier(9) == 1000.0f);
    CHECK(std::strcmp(KickLabel(-5), "1x") == 0);
}

// Review Focus 2: the session test's -1 (unreadable) counts as co-op.
static void UnreadableIsCoop()
{
    CHECK(!CheatsAllowed(-1));
    CHECK(!CheatsAllowed(0));
    CHECK(CheatsAllowed(1));
}

// Review Focus 1: entering co-op with a cheat on restores on that step.
static void RestoreOnCoop()
{
    CHECK(Same(Step({ true, false }, true, false), { false, true }));
    CHECK(Same(Step({ false, false }, true, false), { false, false }));
    CHECK(Same(Step({ false, false }, true, true), { true, false }));
    CHECK(Same(Step({ true, false }, false, true), { false, true }));
    CHECK(Same(Step({ true, false }, true, true), { true, false }));
}

// B0: re-write a var-backed value only when the game changed it (bit compare; NaN live = changed).
static void ReassertCases()
{
    CHECK(Reassert(1.0f, 0.0f));
    CHECK(!Reassert(0.0f, 0.0f));
    CHECK(Reassert(NAN, 0.0f));
    CHECK(!Reassert(1000.0f, 1000.0f));
}

// B1: top up only when below a real maximum.
static void TopUp()
{
    CHECK(NeedsTopUp(50.0f, 100.0f));
    CHECK(!NeedsTopUp(100.0f, 100.0f));
    CHECK(!NeedsTopUp(5.0f, 0.0f));
    CHECK(!NeedsTopUp(NAN, 100.0f));
    CHECK(!NeedsTopUp(50.0f, NAN));
}

// B4: the five ITriggerLock vtables (Steam RVAs) -> the m_UnlimitedLockpicks byte offset; anything else refuses.
static void LockOffsets()
{
    CHECK(LockFlagOffset(0x165F558) == 288);
    CHECK(LockFlagOffset(0x164B488) == 288);
    CHECK(LockFlagOffset(0x165A8C8) == 120);
    CHECK(LockFlagOffset(0x165CF18) == 120);
    CHECK(LockFlagOffset(0x166DEB0) == 432);
    CHECK(LockFlagOffset(0) == -1);
    CHECK(LockFlagOffset(0x1702C80) == -1);
    static_assert(kLockVtableCount == 5, "five lock vtables");
}

// B5: hidden = (active && the local player) || the game's own answer - all 8 combinations.
static void Hidden()
{
    for (int m = 0; m < 8; ++m) {
        const bool a = (m & 1) != 0, l = (m & 2) != 0, o = (m & 4) != 0;
        CHECK(HiddenAnswer(a, l, o) == ((a && l) || o));
    }
    CHECK(HiddenAnswer(true, true, false));
    CHECK(!HiddenAnswer(true, false, false));
}

// RUN CH3 fix (trace 20261205_1400): a player variable held at its original x a multiplier (the kick damage vars 446 / 450 x the box;
// the rope speed var 87 x kGrappleSpeedMul). Called only with a positive multiplier (cheats.cpp VarRowTick; trace 20261205_1510).
static void VarScale()
{
    CHECK(ScaledVar(1.0f, KickMultiplier(3)) == 1000.0f);
    CHECK(ScaledVar(1.5f, KickMultiplier(1)) == 15.0f);
    CHECK(ScaledVar(14.0f, kGrappleSpeedMul) == 42.0f);
}

// RUN CH4 fix (trace 20261205_1430), from the reference mod's +A6070: the kick force x the box; every kick kind, the dropkick
// included (RUN CH6, trace 20261205_1540).
static void KickForce()
{
    CHECK(KickForceScaled(40.0f, 1000.0f) == 40000.0f);
    CHECK(KickForceScaled(2.0f, 10.0f) == 20.0f);       // air kick
    CHECK(KickForceScaled(1.75f, 1000.0f) == 1750.0f);  // RUN CH6, Jay: "Dropkick ... using stock values" - scaled too
    // The shoulder charge (ram): the game passes -1 = use the item's default force; scaled x the box either way.
    CHECK(RamForce(-1.0f, 30.0f, 10.0f) == 300.0f);
    CHECK(RamForce(12.0f, 30.0f, 10.0f) == 120.0f);
    CHECK(RamForce(-1.0f, 30.0f, 0.0f) == -1.0f);           // no multiplier: the game's own (-1 kept)
    CHECK(KickForceScaled(40.0f, 0.0f) == 40.0f);
    CHECK(KickForceScaled(40.0f, -2.0f) == 40.0f);
}

// The mod's +A78C0: a variable's value = (mul + 1) x base + add.
static void VarValue()
{
    CHECK(VarRecompute(1.0f, 0.0f, 0.0f) == 1.0f);
    CHECK(VarRecompute(1000.0f, 0.0f, 0.0f) == 1000.0f);
    CHECK(VarRecompute(2.0f, 0.5f, 1.0f) == 4.5f);
    // RUN CH5 (trace 20261205_1510): the base that makes the recompute land on the target - air kick 2 (base 1, add 1) x 1000 = 2000.
    CHECK(VarRecompute(VarBaseFor(2000.0f, 1.0f, 0.0f), 1.0f, 0.0f) == 2000.0f);
    CHECK(VarBaseFor(2000.0f, 1.0f, 0.0f) == 1999.0f);
    CHECK(VarBaseFor(45.0f, 0.0f, 0.5f) == 30.0f);              // a skill mul of 0.5: base 30 -> value 45
    CHECK(VarBaseFor(0.0f, 0.5f, 0.0f) == -0.5f);              // the cooldown's 0 with an add
    CHECK(VarBaseFor(1000.0f, 0.0f, -1.0f) == 1000.0f);        // mul + 1 == 0: no base can reach it - the target
}

// The mod's +A2ED0: save the native deadline early in the throw; on a long throw expire FLT_MAX once past it + 0.1 s.
static void Launch()
{
    const float kMax = 3.4028235e38f;
    LaunchTrack t{};
    float w = LaunchStep(t, 0.02f, 0.6f, true);              // early: arm with the native 0.6 s
    CHECK(w < 0.0f && t.armed && t.native == 0.6f);
    w = LaunchStep(t, 0.40f, kMax, true);                     // waiting, not yet past 0.7
    CHECK(w < 0.0f);
    w = LaunchStep(t, 0.71f, kMax, true);                     // past: expire now
    CHECK(w == 0.71f && t.fired);
    w = LaunchStep(t, 0.80f, kMax, true);                     // once only
    CHECK(w < 0.0f);
    LaunchTrack s{};
    LaunchStep(s, 0.02f, 0.6f, false);
    CHECK(LaunchStep(s, 0.9f, kMax, false) < 0.0f);           // a short throw: the game's own
    LaunchTrack u{};
    CHECK(LaunchStep(u, 0.9f, kMax, true) < 0.0f);            // never armed (no native deadline seen): nothing
    LaunchTrack v{};
    LaunchStep(v, 0.02f, 5.0f, true);                         // a native deadline out of 0.05..2.0: not armed
    CHECK(!v.armed);
    LaunchTrack x{};
    LaunchStep(x, 0.02f, 0.6f, true);
    CHECK(LaunchStep(x, 0.9f, 1.5f, true) < 0.0f);           // a finite deadline: the game is still timing it
}

// B6 / B7 / B8 / B11: Jay's numbers (2026-12-05: "1,000,000, 200k").
static void Constants()
{
    static_assert(kInfiniteDurabilityMul == 1000000.0f, "Jay: 1,000,000");
    static_assert(kCashPerPress == 200000, "Jay: 200k");
    static_assert(kGrappleRange == 1000.0f, "proposed range");
    static_assert(kGrappleSpeedMul == 3.0f, "proposed speed (Tier D)");
    CHECK(std::fabs(kLowGravityScale - 1.0f / 6.0f) < 1e-6f);
}

// RUN CH1 fix: the pull is kept alive only while it is still closing on the hook (Jay: "there's a cutoff timer").
static void GrapplePull()
{
    PullTrack t{ -1.0f, 0.0f };
    t = TrackPull(t, 900.0f, 0.016f);                 // first sample: the best so far
    CHECK(t.best == 900.0f && t.sinceBest == 0.0f);
    CHECK(PullProgressing(t));
    t = TrackPull(t, 899.9f, 0.5f);                   // 0.1 m: not yet progress
    CHECK(t.best == 900.0f && std::fabs(t.sinceBest - 0.5f) < 1e-6f);
    CHECK(PullProgressing(t));
    t = TrackPull(t, 899.7f, 0.1f);                   // 0.3 m closer: progress, clock reset
    CHECK(t.best == 899.7f && t.sinceBest == 0.0f);
    t = TrackPull(t, 899.7f, 0.6f);
    t = TrackPull(t, 899.7f, 0.5f);                   // stalled 1.1 s: a wall
    CHECK(!PullProgressing(t));
    CHECK(HeldPullLimit(2.5f, 3.0f, true) == 3.5f);   // closing: in-pull + 1 s
    CHECK(HeldPullLimit(0.5f, 3.0f, true) == 3.0f);   // never lowers
    CHECK(HeldPullLimit(1.0e6f, 1.0e6f, true) == 1.0e6f + kGrappleGraceS);
    CHECK(HeldPullLimit(9.0f, 3.0f, false) == 3.0f);  // stalled: the game's own limit
}

// RUN CH1 fix: Jay: "it's restoring the 'ammo in reserve' not the actual mag amount" - +DA181D `ff ca` (dec edx) -> `66 90`.
static void MagSite()
{
    CHECK(MagSiteState(0xFF, 0xCA) == 0);
    CHECK(MagSiteState(0x66, 0x90) == 1);
    CHECK(MagSiteState(0x90, 0x90) == -1);
    CHECK(MagSiteState(0xFF, 0xC9) == -1);
}

int main()
{
    GrapplePull();
    MagSite();
    VarScale();
    KickForce();
    VarValue();
    Launch();
    kick_boxes();
    KickClamp();
    UnreadableIsCoop();
    RestoreOnCoop();
    ReassertCases();
    TopUp();
    LockOffsets();
    Hidden();
    Constants();
    std::printf("cheats_logic: %d failure(s)\n", g_fail);
    return g_fail;
}
