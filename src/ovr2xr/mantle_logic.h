// Portable deliberate pull gate. Emits intent only; never calls a native motor.
#pragma once

#include <cmath>
#include <cstdint>

namespace dlvr { namespace mantle {

constexpr float kMinBodyRiseM = 0.15f;
constexpr float kMinPullDownM = 0.25f;
// 2026-11-27 (trace 20261127_1500, Jay "Sure"): 0.52 -> 0.30. RUN CL3: every refused pull peaked 0.258-0.452 with all other terms
// passing; the climbs that worked sat at 0.53-0.59 (a seated player's lap limits this). A starting value to tune, not measured.
constexpr float kMinHandBelowHeadM = 0.30f;
// A collar-height lip can already block the walk capsule. Once the hand has
// pulled down toward the hip, let the native evaluator decide clearance.
// 2026-11-27 (trace 20261127_1530, Jay "Yes, build both"): -0.12 -> -0.35. RUN CL4 15:06:01: full pulls from a low hang refused at
// head -0.285 / -0.255. The game's own start check (from the feet, ENGINE_ARCH §10f / §12) decides; a decline keeps the hold.
constexpr float kMinHeadAboveEdgeM = -0.35f;
// trace 20261127_2130 W3 (plan W2, Jay "Yes"): no request while the HEAD faces away from the held wall - RUN CL17's 4 drops: the
// gesture passed while Jay was turned 135-182 deg away, the game never started the climb and the body fell out of reach. headWallDot =
// cos(angle between the head's horizontal facing and into-the-wall); NAN = not known (no gate). cos 70 deg - a starting value.
constexpr float kMinHeadWallDot = 0.342f;
constexpr float kMaxMetricMagnitudeM = 4.0f;
constexpr std::uint64_t kQualifyMs = 50;
constexpr std::uint64_t kMaxObservationGapMs = 100;
constexpr std::uint64_t kRestoreWaitMs = 350;
constexpr std::uint64_t kPadWaitMs = 150;
constexpr std::uint64_t kNativeJumpHoldMs = 300;
constexpr std::uint64_t kNativeAcceptWaitMs = 340;
constexpr std::uint64_t kOtherHandWaitMs = 200;

inline bool TargetAvailableForHandoff(bool observed, bool matches, bool jumpDelivered)
{
    // Gravity restoration can temporarily invalidate the retained edge sample.
    // A newly observed different target always takes precedence over that grace.
    return matches || (jumpDelivered && !observed);
}

struct Input {
    bool enabled = false, allowed = false, holding = false, allGripsOpen = false;
    bool tracked = false, contactValid = false, targetMatches = false;
    std::uint64_t context = 0, nowMs = 0;
    float bodyRiseM = 0, pullDownM = 0, handBelowHeadM = 0, headAboveEdgeM = 0;
    float headWallDot = 1.0f; // trace 20261127_2130 W3: 1 = facing the wall; NAN = not known (passes)
    int hand = -1;
};

inline bool FacingWall(const Input& in)
{
    return !(in.headWallDot < kMinHeadWallDot);   // NAN compares false -> passes
}

inline bool InFinishPose(const Input& in)
{
    return in.bodyRiseM >= kMinBodyRiseM && in.pullDownM >= kMinPullDownM &&
        in.handBelowHeadM >= kMinHandBelowHeadM && in.headAboveEdgeM >= kMinHeadAboveEdgeM && FacingWall(in);
}

// Single writer. Keep the same Gate across menu, tracking and context changes.
// allGripsOpen must describe valid RAW physical inputs, never masked squeezes.
// tracked includes fresh coherent poses. contactValid means a current static
// ledge; targetMatches confirms that the native mantle would use that ledge.
// bodyRiseM/pullDownM are relative to acquisition, in stable world/tracking space.
// Feed open observations even when no climb is active. Cancel and requests spend
// the entire grip cycle; only another actual open observation can rearm it.
// trace 20261127_2215 W7: why the gate last disarmed (log only - [CLIMBGATE]; behaviour unchanged).
enum class CancelReason { None, Context, Backwards, OpenWhileHolding, Disabled, NotAllowed, NotTracked, Contact, Metrics, Requested, External };
inline const char* CancelReasonName(CancelReason r)
{
    switch (r) {
    case CancelReason::Context: return "context changed";
    case CancelReason::Backwards: return "clock backwards";
    case CancelReason::OpenWhileHolding: return "all grips open while holding";
    case CancelReason::Disabled: return "climbing disabled";
    case CancelReason::NotAllowed: return "not allowed (native state / handover / snapshot mismatch)";
    case CancelReason::NotTracked: return "hand not tracked";
    case CancelReason::Contact: return "contact not valid";
    case CancelReason::Metrics: return "a metric out of range";
    case CancelReason::Requested: return "request made";
    case CancelReason::External: return "external (mantle ended)";
    default: return "none";
    }
}

class Gate {
public:
    bool Step(const Input& in)
    {
        const bool backwards = observed_ && in.nowMs < lastMs_;
        const bool changed = observed_ && in.context != context_;
        const bool gap = observed_ && !backwards && in.nowMs - lastMs_ > kMaxObservationGapMs;
        observed_ = true;
        lastMs_ = in.nowMs;
        context_ = in.context;
        if (changed) { Cancel(CancelReason::Context); }
        if (backwards || (in.allGripsOpen && in.holding)) {
            Cancel(backwards ? CancelReason::Backwards : CancelReason::OpenWhileHolding);
            return false;
        }
        if (in.allGripsOpen) {
            armed_ = true;
            qualifying_ = false;
            return false;
        }
        if (!in.enabled || !in.allowed || !in.tracked) {
            Cancel(!in.enabled ? CancelReason::Disabled : !in.allowed ? CancelReason::NotAllowed : CancelReason::NotTracked);
            return false;
        }
        // A press may precede acquisition. Do not spend an otherwise armed
        // cycle merely because no physical hold has been established yet.
        if (!in.holding) {
            qualifying_ = false;
            return false;
        }
        if (!in.contactValid || !MetricsValid(in)) {
            Cancel(!in.contactValid ? CancelReason::Contact : CancelReason::Metrics);
            return false;
        }
        if (!armed_) { return false; }
        if (gap || qualifiedHand_ != in.hand) { qualifying_ = false; }
        // The native candidate may appear only after a valid physical pull has
        // raised the body. An absent/different target resets dwell, not the grip
        // cycle; a later matching candidate must qualify for the full dwell.
        if (!in.targetMatches || !InFinishPose(in)) {
            qualifying_ = false;
            return false;
        }
        if (!qualifying_) {
            qualifying_ = true;
            qualifiedSinceMs_ = in.nowMs;
            qualifiedHand_ = in.hand;
            return false;
        }
        if (in.nowMs - qualifiedSinceMs_ < kQualifyMs) { return false; }
        Cancel(CancelReason::Requested);
        return true;
    }

    void Cancel(CancelReason why = CancelReason::External)
    {
        if (armed_) { lastCancel_ = why; }
        armed_ = false;
        qualifying_ = false;
    }
    bool Armed() const { return armed_; }
    CancelReason LastCancel() const { return lastCancel_; }

private:
    static bool MetricValid(float value)
    {
        return std::isfinite(value) && std::fabs(value) <= kMaxMetricMagnitudeM;
    }
    static bool MetricsValid(const Input& in)
    {
        return MetricValid(in.bodyRiseM) && MetricValid(in.pullDownM) &&
            MetricValid(in.handBelowHeadM) && MetricValid(in.headAboveEdgeM);
    }
    bool observed_ = false, armed_ = false, qualifying_ = false;
    CancelReason lastCancel_ = CancelReason::None;
    int qualifiedHand_ = -1;
    std::uint64_t context_ = 0, lastMs_ = 0, qualifiedSinceMs_ = 0;
};

} } // namespace dlvr::mantle
