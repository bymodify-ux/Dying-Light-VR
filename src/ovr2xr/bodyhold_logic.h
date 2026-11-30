// bodyhold_logic.h - the climb body hold's records: is a pose-state record (or a latched reference made from one) still a sane
// TRS key, is it a STANDING one, and which pose the hold should freeze (pure, header-only; tests: tests/bodyhold_logic_test.cpp).
//
// Tester 2026-11-30 (hand climbing): "body poses after mantles are often bugged, especially after playing for a long time. Could be
// related to matrices getting corrupted, need to find a way to keep them working if that's the case." The run's log (02:10-03:08,
// 112 climb body holds) has three ways the climb's frozen body can come out wrong, none of them visible in the old lines:
//  1. The upper-body hold (AhThrArm, climb_hold_body) froze "the pose it has now" - the pose-state records on the arming tick. 17 of
//     the 112 grabs armed less than 1.5 s after the previous hold let go (hold #55 at 02:45:26.571: 0.14 s after CLIMB-UP #23 ended),
//     so the spine / neck / head stayed in the climb-up's or the jump's bent pose for the whole next hang and climb-up. The root hold
//     next to it always wrote a STANDING record; this hold never had one.
//  2. The root hold's reference (g_rtRef) is re-latched on EVERY still stand of the session with only its translation checked; one
//     latch with another rotation (a turn clip frozen by a pause, a still idle with the root turned) is then written into bip01 for
//     every later climb - the longer the session, the likelier. Its rotation and scale are now checked against the standing record.
//  3. A pose-state record is the engine's memory, not ours: a record that is no longer a unit quaternion, finite, scale ~1 (a freed or
//     reused allocation, a bad write) must never be latched as a reference, and a held one is put back instead of frozen as it is.
// Record layout (INV-283 / INV-657, proven on bip01 and the eyecamera): floats 0..2 translation, 4..7 rotation quaternion,
// 8..10 scale; 3 and 11 are not ours and never judged.
#pragma once

#include <cmath>

namespace dlvr { namespace bodyhold {

// ---- a TRS record's faults (0 = sane) ----
enum : unsigned {
    kRecOk        = 0,
    kRecNotFinite = 1u,   // a NaN / inf / absurd value in t, q or s
    kRecQuatNorm  = 2u,   // |q| not ~1 - not a rotation (or a half-written one)
    kRecScale     = 4u,   // a scale outside 0.9..1.1 - the player's skeleton is never scaled
    kRecTrans     = 8u,   // |t| over the cap - no bone of the player sits metres from its parent
};

constexpr float kQuatNormTol = 0.02f;   // |q|^2 within 1 +- this (the engine's own keys read 1.0000; the AhThrArm gate was 0.81..1.21)
constexpr float kScaleMin = 0.9f, kScaleMax = 1.1f;
constexpr float kTransCapM = 3.0f;      // RootIsKey's cap

inline bool Finite(float v) { return v == v && v > -1.0e6f && v < 1.0e6f; }

inline unsigned RecordFaults(const float* k)
{
    unsigned f = kRecOk;
    const int used[10] = { 0, 1, 2, 4, 5, 6, 7, 8, 9, 10 };
    for (int i = 0; i < 10; ++i) {
        if (!Finite(k[used[i]])) { return kRecNotFinite; }
    }
    const float qn = k[4] * k[4] + k[5] * k[5] + k[6] * k[6] + k[7] * k[7];
    if (qn < 1.0f - kQuatNormTol || qn > 1.0f + kQuatNormTol) { f |= kRecQuatNorm; }
    for (int i = 8; i <= 10; ++i) {
        if (k[i] < kScaleMin || k[i] > kScaleMax) { f |= kRecScale; break; }
    }
    if (std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]) > kTransCapM) { f |= kRecTrans; }
    return f;
}

// For the log: the first fault, in words.
inline const char* RecordFaultWhat(unsigned f)
{
    if (f & kRecNotFinite) { return "a value is not finite"; }
    if (f & kRecQuatNorm)  { return "the rotation is not a unit quaternion"; }
    if (f & kRecScale)     { return "the scale is not ~1"; }
    if (f & kRecTrans)     { return "the translation is metres off"; }
    return "sane";
}

// The angle between two rotations, degrees (q and -q are the same rotation). Inputs need not be exactly unit.
inline float QuatAngleDeg(const float* a, const float* b)
{
    const float na = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3]);
    const float nb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2] + b[3] * b[3]);
    if (!(na > 1e-6f) || !(nb > 1e-6f)) { return 180.0f; }
    float d = (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]) / (na * nb);
    if (d < 0.0f) { d = -d; }
    if (d > 1.0f) { d = 1.0f; }
    return 2.0f * std::acos(d) * 57.2957795f;
}

// Scales q back to unit length. False (q untouched) when it is not a rotation at all.
inline bool QuatNormalize(float* q)
{
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(n > 0.5f && n < 1.5f)) { return false; }
    for (int i = 0; i < 4; ++i) { q[i] /= n; }
    return true;
}

// ---- the root hold's reference (bip01) ----
constexpr float kRootRefMaxDeg = 2.0f;   // the standing record's rotation, every run 2026-11-27..30: (0 -0.7071 0 -0.7071) to 4 dp

enum RootRefVerdict { kRootRefOk = 0, kRootRefBadRecord, kRootRefOffT, kRootRefOffQ };

// A bip01 record may be (or stay) the root reference only if it is a sane key AND it is the standing one: t within tolT of refT and
// the rotation within kRootRefMaxDeg of refQ. The latch used to test t alone.
inline RootRefVerdict RootRefCheck(const float* k, const float refT[3], const float refQ[4], float tolT)
{
    if (RecordFaults(k) != kRecOk) { return kRootRefBadRecord; }
    const float dx = k[0] - refT[0], dy = k[1] - refT[1], dz = k[2] - refT[2];
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > tolT) { return kRootRefOffT; }
    if (QuatAngleDeg(k + 4, refQ) > kRootRefMaxDeg) { return kRootRefOffQ; }
    return kRootRefOk;
}

inline const char* RootRefWhat(RootRefVerdict v)
{
    switch (v) {
    case kRootRefOk:        return "standing";
    case kRootRefBadRecord: return "not a sane TRS key";
    case kRootRefOffT:      return "its translation is not the standing one";
    case kRootRefOffQ:      return "its rotation is not the standing one";
    }
    return "?";
}

// ---- the upper body's standing references (one per held slot) ----
// bip01 is exactly static in a standing idle (RootPaStep's 1e-4 test), the spine is not: the idle breathes it by about a degree over
// seconds. A slot counts as SETTLED while its record stays within kSettleDeg / kSettleM of the record that opened the window - an
// upper-body clip played standing (a swing, a throw, a reload) moves it tens of degrees inside the window and is never latched.
constexpr float kSettleDeg = 2.0f;
constexpr float kSettleM = 0.01f;
constexpr int   kSettleTicks = 20;   // ~0.3 s of bone-blend ticks at 72 fps

inline bool SlotSettled(const float* cur, const float* win0)
{
    if (RecordFaults(cur) != kRecOk || RecordFaults(win0) != kRecOk) { return false; }
    const float dx = cur[0] - win0[0], dy = cur[1] - win0[1], dz = cur[2] - win0[2];
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > kSettleM) { return false; }
    return QuatAngleDeg(cur + 4, win0 + 4) <= kSettleDeg;
}

// The climb hold's arm: write the slot's standing reference into its record instead of freezing the arm-time pose, when a sane
// reference is latched for this map and the arm-time rotation is more than kWriteStandingDeg off it (a pose already standing is left
// exactly as the engine has it). A bad arm-time record is always replaced when a reference exists.
constexpr float kWriteStandingDeg = 3.0f;

inline bool ShouldWriteStanding(bool haveRef, const float* ref12, const float* arm12, float* offDeg)
{
    *offDeg = 0.0f;
    if (!haveRef || RecordFaults(ref12) != kRecOk) { return false; }
    if (RecordFaults(arm12) != kRecOk) { *offDeg = 180.0f; return true; }
    *offDeg = QuatAngleDeg(arm12 + 4, ref12 + 4);
    return *offDeg > kWriteStandingDeg;
}

// ---- self-heal of a held record ----
enum HealAction { kHealNone = 0, kHealRenormalize, kHealRewrite };

// While a slot is held (its write-enable bit cleared, so the engine no longer refreshes the record), the record must stay what the hold
// put there. A record whose rotation only lost its unit length is renormalised; anything else wrong (not finite, scale, metres off,
// or a rotation too far from unit to trust) is rewritten from the held value.
inline HealAction HealHeldRecord(const float* k)
{
    const unsigned f = RecordFaults(k);
    if (f == kRecOk) { return kHealNone; }
    if (f == kRecQuatNorm) {
        const float qn = k[4] * k[4] + k[5] * k[5] + k[6] * k[6] + k[7] * k[7];
        if (qn > 0.81f && qn < 1.21f) { return kHealRenormalize; }
    }
    return kHealRewrite;
}

}  // namespace bodyhold
}  // namespace dlvr
