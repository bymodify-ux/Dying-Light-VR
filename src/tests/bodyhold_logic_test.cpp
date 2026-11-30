// bodyhold_logic_test.cpp - tests for ovr2xr/bodyhold_logic.h (the climb body hold's record checks, 2026-11-30).
#include "bodyhold_logic.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

using namespace dlvr::bodyhold;

// The standing bip01 record every run latched (INV-657 / round 15): t (0 0.9331 0.0256), q (0 -0.7071 0 -0.7071), s 1.
static const float kRefT[3] = { 0.0f, 0.9331f, 0.0256f };
static const float kRefQ[4] = { 0.0f, -0.70710678f, 0.0f, -0.70710678f };

static void StandingRoot(float* k)
{
    const float r[12] = { 0.0f, 0.9331f, 0.0256f, 0.0f, 0.0f, -0.70710678f, 0.0f, -0.70710678f, 1.0f, 1.0f, 1.0f, 0.0f };
    std::memcpy(k, r, sizeof(r));
}

// q = rotation of `deg` about Y, composed onto the standing q (enough to move it by `deg`).
static void TurnY(float* k, float deg)
{
    const float h = deg * 0.5f / 57.2957795f;
    const float c = std::cos(h), s = std::sin(h);
    const float a[4] = { k[4], k[5], k[6], k[7] };   // (x y z w)
    const float b[4] = { 0.0f, s, 0.0f, c };
    k[4] = b[3] * a[0] + b[0] * a[3] + b[1] * a[2] - b[2] * a[1];
    k[5] = b[3] * a[1] - b[0] * a[2] + b[1] * a[3] + b[2] * a[0];
    k[6] = b[3] * a[2] + b[0] * a[1] - b[1] * a[0] + b[2] * a[3];
    k[7] = b[3] * a[3] - b[0] * a[0] - b[1] * a[1] - b[2] * a[2];
}

static void sane_record_has_no_fault()
{
    float k[12];
    StandingRoot(k);
    CHECK(RecordFaults(k) == kRecOk);
    CHECK(std::strcmp(RecordFaultWhat(RecordFaults(k)), "sane") == 0);
    k[3] = 12345.0f; k[11] = -999.0f;   // floats 3 and 11 are not ours: never judged
    CHECK(RecordFaults(k) == kRecOk);
}

static void each_fault_is_named()
{
    float k[12];
    StandingRoot(k);
    k[5] = std::nanf("");
    CHECK(RecordFaults(k) == kRecNotFinite);
    StandingRoot(k);
    k[1] = 1.0e9f;
    CHECK(RecordFaults(k) == kRecNotFinite);
    StandingRoot(k);
    k[4] = 0.3f;   // |q|^2 = 1.09
    CHECK(RecordFaults(k) == kRecQuatNorm);
    StandingRoot(k);
    k[9] = 1.3f;
    CHECK(RecordFaults(k) == kRecScale);
    StandingRoot(k);
    k[0] = 5.0f;
    CHECK(RecordFaults(k) == kRecTrans);
    CHECK(std::strstr(RecordFaultWhat(kRecQuatNorm | kRecScale), "quaternion") != nullptr);
}

static void quat_angle_is_sign_free()
{
    const float a[4] = { 0.0f, -0.70710678f, 0.0f, -0.70710678f };
    const float b[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
    CHECK(QuatAngleDeg(a, b) < 0.01f);
    float k[12];
    StandingRoot(k);
    TurnY(k, 30.0f);
    CHECK(std::fabs(QuatAngleDeg(k + 4, a) - 30.0f) < 0.05f);
    const float z[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    CHECK(QuatAngleDeg(z, a) == 180.0f);
}

static void normalize_rescues_only_rotations()
{
    float q[4] = { 0.0f, -0.8f, 0.0f, -0.8f };
    CHECK(QuatNormalize(q));
    CHECK(std::fabs(q[1] * q[1] + q[3] * q[3] - 1.0f) < 1e-5f);
    float z[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    CHECK(!QuatNormalize(z));
    CHECK(z[0] == 0.0f && z[3] == 0.0f);
}

// The latch used to take any still bip01 record with the standing t. A frozen turn clip (same t, root turned 20 deg) must be refused.
static void root_ref_needs_the_standing_rotation()
{
    float k[12];
    StandingRoot(k);
    CHECK(RootRefCheck(k, kRefT, kRefQ, 0.001f) == kRootRefOk);
    TurnY(k, 1.0f);
    CHECK(RootRefCheck(k, kRefT, kRefQ, 0.001f) == kRootRefOk);
    StandingRoot(k);
    TurnY(k, 20.0f);
    CHECK(RootRefCheck(k, kRefT, kRefQ, 0.001f) == kRootRefOffQ);
    CHECK(std::strstr(RootRefWhat(kRootRefOffQ), "rotation") != nullptr);
    StandingRoot(k);
    k[1] -= 0.05f;   // crouched
    CHECK(RootRefCheck(k, kRefT, kRefQ, 0.001f) == kRootRefOffT);
    StandingRoot(k);
    k[8] = 0.5f;
    CHECK(RootRefCheck(k, kRefT, kRefQ, 0.001f) == kRootRefBadRecord);
}

// The standing idle breathes the spine ~1 deg: settled. A swing / throw played standing moves it tens of degrees: not settled.
static void slot_settles_through_breathing_not_through_a_swing()
{
    float w0[12], cur[12];
    StandingRoot(w0);
    StandingRoot(cur);
    CHECK(SlotSettled(cur, w0));
    cur[3] = 7.0f;   // not ours
    CHECK(SlotSettled(cur, w0));
    TurnY(cur, 1.5f);
    CHECK(SlotSettled(cur, w0));
    StandingRoot(cur);
    TurnY(cur, 12.0f);
    CHECK(!SlotSettled(cur, w0));
    StandingRoot(cur);
    cur[2] += 0.02f;   // 2 cm
    CHECK(!SlotSettled(cur, w0));
    StandingRoot(cur);
    cur[9] = 0.0f;     // a broken record never settles
    CHECK(!SlotSettled(cur, w0));
}

// Hold #55 (02:45:26.571) armed 0.14 s after a climb-up: the arm-time spine is the climb-up's bent pose. With a standing reference the
// hold writes it; an already standing pose (under 3 deg) is left as the engine has it; no reference = held as found (the old way).
static void climb_arm_writes_the_standing_pose()
{
    float ref[12], arm[12], off = -1.0f;
    StandingRoot(ref);
    StandingRoot(arm);
    TurnY(arm, 25.0f);
    CHECK(ShouldWriteStanding(true, ref, arm, &off));
    CHECK(std::fabs(off - 25.0f) < 0.1f);
    StandingRoot(arm);
    TurnY(arm, 2.0f);
    CHECK(!ShouldWriteStanding(true, ref, arm, &off));
    CHECK(off > 1.9f && off < 2.1f);
    StandingRoot(arm);
    TurnY(arm, 25.0f);
    CHECK(!ShouldWriteStanding(false, ref, arm, &off));
    CHECK(off == 0.0f);
    // a broken reference is never written
    ref[6] = std::nanf("");
    CHECK(!ShouldWriteStanding(true, ref, arm, &off));
    // a broken arm-time record is always replaced by a good reference
    StandingRoot(ref);
    arm[8] = 4.0f;
    CHECK(ShouldWriteStanding(true, ref, arm, &off));
    CHECK(off == 180.0f);
}

static void held_record_heal_actions()
{
    float k[12];
    StandingRoot(k);
    CHECK(HealHeldRecord(k) == kHealNone);
    k[5] = -0.75f;   // |q|^2 = 1.06: still a rotation, lost its length
    CHECK(HealHeldRecord(k) == kHealRenormalize);
    StandingRoot(k);
    k[5] = -1.2f;    // |q|^2 = 1.94: not trusted
    CHECK(HealHeldRecord(k) == kHealRewrite);
    StandingRoot(k);
    k[0] = std::nanf("");
    CHECK(HealHeldRecord(k) == kHealRewrite);
    StandingRoot(k);
    k[10] = 0.2f;
    CHECK(HealHeldRecord(k) == kHealRewrite);
}

int main()
{
    sane_record_has_no_fault();
    each_fault_is_named();
    quat_angle_is_sign_free();
    normalize_rescues_only_rotations();
    root_ref_needs_the_standing_rotation();
    slot_settles_through_breathing_not_through_a_swing();
    climb_arm_writes_the_standing_pose();
    held_record_heal_actions();
    std::printf("bodyhold_logic_test: %s (%d failure(s))\n", g_fail ? "FAILED" : "ok", g_fail);
    return g_fail;
}
