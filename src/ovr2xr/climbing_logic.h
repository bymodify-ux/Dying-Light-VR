// Physical ledge climbing decisions and kinematics only. World is Y-up, distances are metres.
// The adapter supplies real local front/top ray hits, fresh tracking samples, and native-state gates.
// It owns collision-resolved body movement, gravity, input arbitration and rendering the fixed anchors.
// No body-position target is integrated here: rejected/capped movement never becomes a later backlog.
#pragma once

#include <cmath>
#include <cstdint>

namespace dlvr {
namespace climbing {

struct Vec3 { float x = 0, y = 0, z = 0; };
inline Vec3 Add(Vec3 a, Vec3 b) { return { a.x+b.x, a.y+b.y, a.z+b.z }; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return { a.x-b.x, a.y-b.y, a.z-b.z }; }
inline Vec3 Mul(Vec3 a, float k) { return { a.x*k, a.y*k, a.z*k }; }
inline float Dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline float Length(Vec3 a) { return std::sqrt(Dot(a,a)); }
inline bool Finite(Vec3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
inline Vec3 Cross(Vec3 a,Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline Vec3 TrackingReferencePosition(Vec3 appPosition,Vec3 basePosition,Vec3 quaternionImaginary,float quaternionReal)
{
    return Add(basePosition,Add(appPosition,Mul(Cross(quaternionImaginary,
        Add(Cross(quaternionImaginary,appPosition),Mul(appPosition,quaternionReal))),2.0f)));
}

struct Config {
    float gripOn = 0.5f, gripOff = 0.3f;
    // 2026-11-27 (trace 20261127_1500, Jay "3 then"): handReachM 0.15 -> 0.25 (RUN CL3: 12 grabs never latched, the game's edge
    // 0.17-0.57 m from the hand). The gap this leaves between the drawn (pinned) hand and the controller is closed during the
    // player's own pull: over the first gapClosePullM of pull distance (0 disables). Starting values to tune, not measured.
    // trace 20261127_2215 W1 (Jay: "Go with .45, we'll lower it if need be - Every grab"): handReachM 0.25 -> 0.45 (RUN CL19: 18 of 36
    // misses had the game's edge 0.25-0.45 m from the hand). The gap now closes over max(gapClosePullM, the gap) of pull (W2).
    float handReachM = 0.45f, probeEdgeReachM = 0.25f;
    float gapClosePullM = 0.10f;
    // trace 20261127_1600b (Jay: "Go ahead"): while a pull's rise is refused (a roof overhead - RUN CL6's carport), the pull's vertical
    // part also carries the body horizontally out toward and past the held edge's line, at most swingMaxM per hold (0 disables).
    // trace 20261127_1655 (Jay: "Yes, build both"): 0.9 -> 1.1 (RUN CL8: up to 0.43 m under + 0.55 m clear), and the swing moves out
    // swingGain x the lift, so one stroke carries the body out. Starting values read off CL8, not measured.
    float swingMaxM = 1.1f, swingGain = 2.5f;
    // trace 20261127_1630: at most this much downward motion a hold to get under a lip; the swing stops this far past the edge line
    // (the game accepted 62 mantles with the feet 0.39-0.73 m out, RUN CL3-CL7).
    float swingDipMaxM = 0.35f, swingClearM = 0.55f;
    float maxFrontUp = 0.35f, minTopUp = 0.75f;
    float maxStretchM = 0.65f;
    float maxVerticalStretchM = 0.95f;
    float maxPoseAgeS = 0.10f, maxDtS = 0.10f;
    float maxHandSpeedMps = 12.0f, maxHandStepM = 0.35f;
    // 2026-11-27 (trace 20261127_1545, Jay "Yes, build all three"): 2.0 -> 4.0. RUN CL5: strong pulls (0.88-0.94 m) rose only
    // 0.15-0.24 m; the excess of a pull faster than the cap is discarded, never queued. A starting value, not measured.
    float maxBodySpeedMps = 4.0f, velocitySmoothS = 0.023f;
    // trace 20261127_1740 (Jay: "Yes, build both"): the swing's sideways part is capped on its own (RUN CL10: one cap on the whole
    // vector cut the lift to ~1.5 m/s under a 2.5x swing); the motion budget then carries up to maxTotalBodySpeedMps (> sqrt(4^2+4^2)).
    float maxSwingSpeedMps = 4.0f, maxTotalBodySpeedMps = 6.0f;
    // A sample failing ONLY the hand-speed term is skipped (RUN CL10: 0.09 m in one 6.9 ms sample); this many in a row release.
    int maxSpeedSkips = 6;
    // trace 20261127_1905 (Jay: "Pulling/Pushing then letting go would be optimal ... 2. Sounds good"): the physical launch. Letting go
    // of the LAST hold within launchWindowS of a pull / push of at least launchMinSpeedMps throws the body opposite the hand, 1:1
    // (launchGain), never downward, capped at launchMaxSpeedMps (sqrt(2 x 9.8 x 2.0) = a 2 m leap). Starting values, not measured.
    float launchMinSpeedMps = 1.5f, launchGain = 1.0f, launchMaxSpeedMps = 6.3f, launchWindowS = 0.15f;
    // test vest-25: VR Climbing's velocity history (velocityHistoryTime 0.2, launchDirectionFilter 60, maxLaunchMultiplier 1.15);
    // launchHistory false = the single fastest sample, as before.
    bool launchHistory = true; float launchHistoryS = 0.2f, launchHistoryCos = 0.5f, launchHistoryGain = 1.0f;
    // test vest-25 (Jay: "sometimes it would launch me backwards, instead of straight up onto a ledge when pull fast. It needs to launch
    // where I am looking, because I will always look to the next location I want to go"): launchAimLook - a push-off goes along the
    // HEAD's facing (never the free hand's reach, never mirrored off the wall: looking at the wall above meant a launch away from it),
    // and an up-jump carries launchUpForwardMps along the facing, so a fast pull-up lands ON the ledge. false = the earlier rules.
    bool launchAimLook = true; float launchUpForwardMps = 1.6f;
    // trace 20261127_2045 (RUN CL15; Jay: "Set it to say 1.25 for the push off opposed to 1:1"): an UP-JUMP is a hand moving within
    // ~45 deg of straight down (-peak.y >= launchUpMinFrac |peak|) - 1:1, never away from the held wall. Anything else is a PUSH-OFF:
    // launchPushGain x the hand speed along the head's facing. Starting values except the gain (Jay).
    // trace 20261204_1712 (Jay: "Horizontal = 1.45 x the hand speed, held between 4.5 and 7 m/s, plus a 1.4 m rise"): gain 1.25 -> 1.45,
    // launchPushHeightM 1.2 -> 1.4 (above the game's 1.2-1.3 jump-off height, by Jay's choice). Push-offs only; the pole jump keeps its own.
    // trace 20261127_2230 (RUN CL18; Jay "Yes"): the push-off takes the GAME's jump-off shape (ENGINE_ARCH §15 addendum: +DD5C00 /
    // +D38930 = 4.5 m/s horizontal + jump height 1.2-1.3; the wall-climb jump +D4D4D0 = 7.0 m/s): horizontal = launchPushGain x the
    // hand speed clamped to [launchPushMinMps, launchPushMaxMps] (Jay's option (a): the floor), vertical = sqrt(2 g launchPushHeightM).
    // The old 20 deg tilt (2.15 m/s up, height 0.24) landed in ~0.6 s. launchMaxSpeedMps now caps UP-JUMPS only.
    float launchPushGain = 1.45f, launchUpMinFrac = 0.7f;
    float launchPushMinMps = 4.5f, launchPushMaxMps = 7.0f, launchPushHeightM = 1.4f;
    // trace 20261127_2215 W4: a PUSH-OFF needs a hand peak of at least launchPushTriggerMps (RUN CL19: 1.87 / 2.50 m/s releases after
    // failed mantles became 6.6 m/s jump-offs). Up-jumps keep launchMinSpeedMps. A starting value.
    float launchPushTriggerMps = 3.0f;
    // trace 20261128_1300 R2: the free hand's head-to-hand reach must be at least this long sideways to aim a push-off (starting value).
    float launchAimReachMinM = 0.20f;
    float motionDeadzoneM = 0.0001f;
    // trace 20261129_2140 (climbing item 3): a pole / pipe / ladder surface hit may be this far from the hand (pole_logic.h kReachM, the
    // fork's climb_reach_m). A starting value.
    float poleReachM = 0.30f;
};

struct RayHit {
    bool hit = false, staticSurface = false;
    uint64_t objectId = 0; // Static collision identity for THIS face; adjacent ledge meshes can differ.
    Vec3 point{}, normal{};
    Vec3 rayFrom{}, rayTo{}; // Exact successful query, retained for world-fixed revalidation.
    // trace 20261129_1050 C2: the hit record's +0x3A flags (Cast), for the [CLIMBMISS] "support-not-static" count. Last, so every
    // positional initialiser of the members above is unchanged.
    unsigned short flags = 0;
};
struct LedgeCandidate {
    RayHit front{}, top{};
    uint64_t poseSequence = 0; // Both rays must have been made for this hand sample.
    bool nativeEdge=false, swept=false;
    bool narrowBar=false; // Local static contact with verified clearance on both sides of the bar.
    Vec3 edgeFirst{},edgeSecond{},queryHand{};
    uint64_t sweepFromSequence=0;
    double queryAtS=0; // Interpolated world-hand contact time for a bounded sweep, not an XR pose.
    // trace 20261127_2130 W1: a native edge's horizontal out-of-the-wall unit (the game's edge normal, flattened and negated). A native
    // candidate's front ray is the DOWNWARD support ray, so its normal is ~up and carries no wall direction. Zero = not known.
    Vec3 wallOut{};
    // trace 20261129_2140 (climbing item 3): a pipe / pole / ladder surface (the game's LadderDI collider): front.point = the hit, no
    // static-id test; poleOwner = the LadderDI object (identity only here), its kind (0 ladder, 1 pipe) and world extents' y range.
    bool pole = false;
    uint64_t poleOwner = 0;
    int poleKind = -1;
    float poleYLo = 0, poleYHi = 0;
    // trace 20261130_1120: a ladder grabbed by its box - its position / forward / world box, for the drawn hand (pole_logic.h
    // LadderDrawPoint). ladderGeom false = unread (the hand is drawn at the controller, as before).
    bool ladderGeom = false;
    Vec3 ladderTop{}, ladderFwd{}, ladderLo{}, ladderHi{};
};
struct HandInput {
    bool tracked = false, canAcquire = false, anchorValid = false, handAvailable = true;
    float squeeze = 0;
    Vec3 trackingPos{}, worldPos{};
    uint64_t poseSequence = 0;
    uint64_t acquirePress = 0; // Pad-arbitrated intent; geometry may arrive after its original squeeze edge.
    uint64_t transferredPress = 0; // One-shot, geometry-validated grip carried across native walk-body recreation.
    int64_t poseTimeNs = 0; // Monotonic XR display time; motion timing must not use quantized receipt milliseconds.
    double sampledAtS = 0; // Monotonic receipt time, not an XR predicted-display timestamp.
    LedgeCandidate ledge{};
};
struct Frame {
    bool enabled = false, allowed = false; // allowed excludes native edgegrab and other incompatible states.
    uint64_t playerGeneration = 0, spaceEpoch = 0;
    double nowS = 0;
    float dtS = 0, trackingToWorldYaw = 0;
    HandInput hand[2]{};
    // trace 20261127_1600b: the physics motor's own feedback - the last steps' commanded rise was refused (a roof overhead) - and the
    // walk body's world position. Default "not blocked / unknown": no swing.
    bool bodyBlockedUp = false, bodyPosValid = false;
    Vec3 bodyPos{};
    // trace 20261127_1630: the sideways motion is refused too (a lip below the roof), and the open side from climbing.cpp's rays.
    bool bodyBlockedSide = false, openDirValid = false;
    Vec3 openDir{};
    // trace 20261127_2045: the head's horizontal facing in the world (unit), for the push-off aim. Not valid = looking straight up / down.
    bool headForwardValid = false;
    Vec3 headForward{};
    // trace 20261128_1235 W1: each hand's controller POINTING direction in the world (the OpenXR aim pose's -Z), horizontal unit, for
    // the push-off aim (the free hand). Not valid = the hand not tracked, no aim pose, or pointing straight up / down.
    bool pointValid[2]{};
    Vec3 pointForward[2]{};   // trace 20261128_1300 R4: kept for the launch line only - the aim is the reach below
    // trace 20261128_1300 R1: each hand's horizontal direction FROM THE HEAD TO THE HAND in the world (unit) and its horizontal length.
    bool reachValid[2]{};
    Vec3 reachForward[2]{};
    float reachLenM[2]{};
    // trace 20261129_1945 (climbing item 2d): set by climbing.cpp only while a climb-up runs. climbUp = OUR motor carries the body at
    // liftVelocity (world m/s) instead of the pull, the Stretch release and the swing-out are suspended; climbUpKeepHolds = the feet are
    // over the lip, so a grip open no longer ends the hold (the lift finishes). Defaults = today's behaviour.
    bool climbUp = false;
    Vec3 liftVelocity{};
    bool climbUpKeepHolds = false;
    // trace 20261129_2140 (climbing item 3), set by climbing.cpp only with a pole hold active: poleSlide = a light grip slides - every pole
    // hold's anchor moves down poleSlideDownM this tick and the body moves at liftVelocity (Stretch suspended); poleJump = the jump button:
    // every hold ends and the launch is poleJumpVel (pole_logic.h kind poleJumpKind); poleDrop = the slide reached the bottom: every hold
    // ends, no launch.
    bool poleSlide = false;
    float poleSlideDownM = 0;
    bool poleJump = false;
    Vec3 poleJumpVel{};
    int poleJumpKind = 0;
    bool poleDrop = false;
    // trace 20261205_1815: turning around a pipe / pole - our motor carries the body round the pole at liftVelocity (as a slide does; the
    // slide's own down velocity is added by the caller). The Stretch release is NOT suspended by it (the anchors turn with the view).
    bool poleOrbit = false;
};
enum class ReleaseReason {
    None, GripOpened, Disabled, Blocked, ContextChanged, InvalidFrame,
    TrackingLost, StalePose, InvalidPose, TrackingJump, AnchorLost, Stretch, HandOccupied,
    PoleJump, PoleBottom   // trace 20261129_2140 (13 / 14 in the [CLIMB] grips line)
};
struct Hold {
    bool active = false;
    uint64_t objectId = 0, order = 0, poseSequence = 0;
    Vec3 anchor{}, lastTracking{};
    double sampledAtS = 0;
    int64_t poseTimeNs = 0;
    float gapStartM = 0, gapClosedM = 0; // |anchor - hand world| at the grab; extra body motion spent closing it so far.
    Vec3 edgeDir{}; // Horizontal unit direction along the held edge (trace 20261127_1545); zero when it is not known.
    // trace 20261127_1600b swing-out: direction locked at the hold's first blocked pull (body -> the edge line), active flag, spent.
    Vec3 swingDir{}; bool swingDirSet = false, swingActive = false; float swingSpentM = 0;
    float dipSpentM = 0; // trace 20261127_1630: downward motion spent getting under a lip
    int speedSkips = 0;  // trace 20261127_1740: consecutive samples skipped for the hand-speed term alone
    uint64_t skippedSequence = 0;
    Vec3 skipPos{}; int64_t skipTimeNs = 0; // trace 20261127_1750: the previous sample of a jump chain
    // trace 20261128_1350 T2: the hand's world position at the last accepted sample (and at the grab), and the world shift every settled
    // tracking jump left behind - subtracted in the Stretch test, as the grab offset is (CL22 13:07:30: a 0.447 m jump released it).
    Vec3 lastWorld{}, jumpOffset{};
    Vec3 peakVel{}; double peakAtS = 0;     // trace 20261127_1905: the fastest world hand velocity of the last launchWindowS
    // test vest-25 (VR Climbing's launch, reviewed): the last 10 drive velocities; peakVel becomes their speed-weighted average over
    // launchHistoryS within 60 deg of the fastest (outliers - a wrist flick, a tracking spike - dropped), x launchHistoryGain (VR Climbing caps at 1.15; ours stays 1:1, the launch caps below apply).
    Vec3 histV[10]{}; double histT[10]{}; int histN = 0, histAt = 0;
    Vec3 wallOut{};  // trace 20261127_2045: horizontal unit of the grab's front normal (out of the wall, toward the player); zero if not known
    Vec3 grabOffset{}; // trace 20261127_2215 W3: hand world - anchor at the grab (the part of it not yet closed is not "stretch")
    bool pole = false; // trace 20261129_2140: held on a pipe / pole / ladder surface (LedgeCandidate::pole)
};
// The held edge's horizontal direction from the accepted candidate (trace 20261127_1545): native segment second - first; two-ray
// front normal x top normal; a bar front normal x up. Zero when degenerate.
inline Vec3 LedgeEdgeDirection(const LedgeCandidate& c)
{
    Vec3 d{};
    if (c.nativeEdge) d = Sub(c.edgeSecond,c.edgeFirst);
    else if (c.narrowBar) d = Cross(c.front.normal,{0,1,0});
    else d = Cross(c.front.normal,c.top.normal);
    d.y = 0;
    const float len = Length(d);
    if (!Finite(d) || !std::isfinite(len) || len < 0.001f) return {};
    return Mul(d,1.0f/len);
}
struct State {
    bool initialized = false;
    uint64_t playerGeneration = 0, spaceEpoch = 0, nextOrder = 0;
    double lastNowS = 0;
    bool gripDown[2]{}, requireOpen[2]{ true, true };
    uint64_t consumedTransfer[2]{};
    uint64_t consumedAcquire[2]{};
    Hold hold[2]{};
    int activeHand = -1;
    Vec3 velocity{};
};
struct Out {
    bool active = false, entered = false, exited = false;
    int activeHand = -1;
    unsigned heldMask = 0, acquiredMask = 0, releasedMask = 0;
    Vec3 desiredVelocity{}, anchor[2]{}, edgeDir[2]{};
    unsigned swingStartedMask = 0, swingEndedMask = 0; // trace 20261127_1600b
    unsigned swingNoSideMask = 0;                      // trace 20261127_1630: blocked, but no open side known
    unsigned jumpSkippedMask = 0;                      // trace 20261127_1740: a speed-only sample skipped (jump[] holds its values)
    unsigned jumpRebasedMask = 0;                      // trace 20261127_1750: a jump chain settled; the hold re-based
    float jumpRebaseM[2]{}; int jumpChain[2]{};
    // trace 20261127_1905: the launch (the last hold let go after a fast pull / push). launchPeak = the hand's peak world velocity.
    bool launchValid = false; int launchHand = -1; Vec3 launchVel{}, launchPeak{};
    // trace 20261127_2045 / 2230: 1 = up-jump (straight up), 2 = push-off along the head, 3 = push-off straight out from the wall
    // (head into the wall / not valid), 4 = push-off along the hand (no wall direction known);
    // launchAwayRemovedMps = the up-jump's away-from-the-wall speed removed.
    // trace 20261128_1235 W3 / 20261128_1300 R3: 5 = along the free hand's reach (head -> hand); 6 = the head's facing mirrored off the
    // wall (it pointed into it); 7 = the free hand's reach mirrored off the wall. launchAimHand = the free hand that aimed it, -1 = the head / none (W4).
    int launchKind = 0; float launchAwayRemovedMps = 0; int launchAimHand = -1;
    Vec3 launchAnchor{}, launchWallOut{}; // trace 20261127_2100: the released hold's anchor and wall-out (for the body-to-wall probe)
    float swingSpent[2]{}, dipSpent[2]{};
    float motionDtS = 0; // XR pose interval; long game stalls propagate here to discard catch-up budgets.
    ReleaseReason releaseReason[2]{ ReleaseReason::None, ReleaseReason::None };
    // trace 20261127_1705: the values the TrackingJump test used at a TrackingJump release (log only).
    struct JumpInfo { float travel = 0, sampleDt = 0; bool sequenceBack = false, timeNotAdvancing = false, overStep = false,
        overSpeed = false; uint64_t sequenceStep = 0; } jump[2]{};
    // trace 20261127_2215 W3: at a Stretch release (log only) - the separation's horizontal / vertical (after the offset share and the
    // vertical scale), the limit it passed, the grab offset's unclosed length that was subtracted.
    struct StretchInfo { float horizontal = 0, vertical = 0, limit = 0, offsetLeftM = 0; } stretch[2]{};
    // trace 20261128_1350 T1-T3: the launch came from a Stretch release; a Stretch test held during a tracking jump (the separation it
    // saw, 0 = none); and, when the last hold ended but nothing launched, why (1 peak under launchMinSpeedMps, 2 peak older than
    // launchWindowS, 3 push-off under launchPushTriggerMps, 4 a Stretch up-jump refused, 5 no direction).
    bool launchFromStretch = false;
    float stretchHeld[2]{}, stretchJumpM[2]{};
    struct NoLaunch { int hand = -1; float peak = 0, ageS = 0; int why = 0; bool fromStretch = false; } noLaunch{};
    // trace 20261129_2000 (item 2e): desiredVelocity is a climb-up lift velocity, to be applied on EVERY physics step (PhysicsStepVelocity),
    // not a distance budget - RUN CL29: publishes ~121 / s, physics ~50 / s, a replaced budget delivered 41 % of the lift.
    bool lifting = false;
};

// Physics may step more often than the game publishes poses. This finite displacement budget is
// consumed once across those steps; attempted motion is spent even when the native collision solver rejects it.
struct MotionBudget { Vec3 remaining{}; uint64_t poseSequence=0; int owner=-1; };
inline MotionBudget MakeMotionBudget(Vec3 velocity,float dt,float maxSpeed=Config{}.maxBodySpeedMps)
{
    if (!Finite(velocity) || !std::isfinite(dt) || dt<=0 || dt>0.05f || !std::isfinite(maxSpeed) || maxSpeed<=0) return {};
    const float speed=Length(velocity);
    if (!std::isfinite(speed)) return {};
    if (speed>maxSpeed) velocity=Mul(velocity,maxSpeed/speed); // Discard excess, never queue it.
    return {Mul(velocity,dt)};
}
// Visual jobs may publish the same XR pose repeatedly before physics has consumed its request.
// A duplicate must neither erase that remaining request nor refill an already consumed request.
// trace 20261201_1900: the most a budget may hold, in seconds of maxTotalBodySpeedMps - the stall rule's own 0.05 s (no catch-up lurch).
constexpr float kPendingMaxS = 0.05f;
inline void PublishMotionBudget(MotionBudget& budget,int owner,uint64_t sequence,Vec3 velocity,float dt)
{
    if (owner<0 || owner>1 || !sequence) { budget={}; return; }
    if (budget.owner==owner && budget.poseSequence==sequence) return;
    const float maxTotal=Config{}.maxTotalBodySpeedMps;
    const MotionBudget fresh=MakeMotionBudget(velocity,dt,maxTotal); // trace 20261127_1740: Step caps the parts; this is the sum's cap
    // trace 20261201_1900: a NEW pose of the SAME owner ADDS its displacement to what physics has not spent yet. Poses publish at the game's
    // rate (CL37: 126-143 / s), physics steps ~50 / s, so replacing it here delivered only the last pose's share of a pull (~35-40 %).
    // A fresh ZERO (a stopped pose, or a stall MakeMotionBudget refuses) still clears; an owner change starts from the fresh pose only.
    Vec3 remaining=fresh.remaining;
    if (budget.owner==owner && Length(fresh.remaining)>0.0f && Finite(budget.remaining)) {
        const Vec3 sum=Add(budget.remaining,fresh.remaining);
        const float len=Length(sum), cap=maxTotal*kPendingMaxS;
        if (std::isfinite(len)) remaining=len>cap?Mul(sum,cap/len):sum;
    }
    budget.remaining=remaining; budget.owner=owner; budget.poseSequence=sequence;
}
inline Vec3 ConsumeMotionBudget(MotionBudget& budget,float dt,float maxSpeed=Config{}.maxBodySpeedMps)
{
    if (!Finite(budget.remaining) || !std::isfinite(dt) || dt<=0 || dt>0.05f || !std::isfinite(maxSpeed) || maxSpeed<=0) {
        budget={}; return {};
    }
    const float distance=Length(budget.remaining),limit=maxSpeed*dt;
    if (!std::isfinite(distance)) { budget={}; return {}; }
    const Vec3 consumed=distance>limit?Mul(budget.remaining,limit/distance):budget.remaining;
    budget.remaining=Sub(budget.remaining,consumed);
    return Mul(consumed,1.0f/dt);
}
// trace 20261129_2000 (item 2e): the velocity one walk physics step applies. A climb-up lift (lift) is a VELOCITY, held on every step while
// its command is fresh (the caller's test) - a per-publish distance budget, replaced at each publish, lost 59 % of it when publishes ran at
// ~121 / s and physics at ~50 / s (RUN CL29). Everything else spends the budget exactly as before.
inline Vec3 PhysicsStepVelocity(MotionBudget& budget,bool lift,Vec3 liftVel,float dt)
{
    if (!lift) return ConsumeMotionBudget(budget,dt,Config{}.maxTotalBodySpeedMps);
    budget={};
    const float speed=Length(liftVel), maxSpeed=Config{}.maxBodySpeedMps;
    if (!Finite(liftVel) || !std::isfinite(speed) || !std::isfinite(dt) || dt<=0 || dt>0.05f) return {};
    return speed>maxSpeed ? Mul(liftVel,maxSpeed/speed) : liftVel;
}
struct GravityLease { uintptr_t full=0,body=0; int previous=1; bool armed=false; };
enum class RestoreAction { None, RestoreOwned, OwnerChanged };
// Deliberately independent of feature enable, input freshness and active-grip flags: cancellation must
// still restore gravity on the next owning native step. Another body's step must never restore this lease.
inline RestoreAction GravityRestoreForStep(const GravityLease& lease,uintptr_t steppedFull,uintptr_t currentBody)
{
    if (!lease.armed || lease.full!=steppedFull) return RestoreAction::None;
    return currentBody==lease.body && currentBody ? RestoreAction::RestoreOwned : RestoreAction::OwnerChanged;
}
// trace 20261222_2015: the motor is about to step `steppedFull`. A lease armed for ANOTHER walk object moves aside. One already set aside
// whose object no longer owns its body was destroyed by the game's walk swap (it never steps again), so the new one replaces it; one that
// still owns its body keeps its restore (Fault).
enum class StrandAction { None, Move, ReplaceGone, Fault };
inline StrandAction StrandLease(const GravityLease& restore,const GravityLease& stranded,uintptr_t steppedFull,bool strandedStillOwned)
{
    if (!restore.armed || restore.full==steppedFull) return StrandAction::None;
    if (!stranded.armed) return StrandAction::Move;
    return strandedStillOwned ? StrandAction::Fault : StrandAction::ReplaceGone;
}

inline bool ValidConfig(const Config& c)
{
    return std::isfinite(c.gripOn) && std::isfinite(c.gripOff) && c.gripOff >= 0 && c.gripOn <= 1 && c.gripOn > c.gripOff &&
        std::isfinite(c.handReachM) && c.handReachM > 0 && std::isfinite(c.probeEdgeReachM) && c.probeEdgeReachM > 0 &&
        std::isfinite(c.maxFrontUp) && c.maxFrontUp >= 0 && c.maxFrontUp < 1 &&
        std::isfinite(c.minTopUp) && c.minTopUp > 0 && c.minTopUp <= 1 &&
        std::isfinite(c.maxStretchM) && c.maxStretchM >= c.handReachM &&
        std::isfinite(c.maxVerticalStretchM) && c.maxVerticalStretchM >= c.maxStretchM &&
        std::isfinite(c.maxPoseAgeS) && c.maxPoseAgeS > 0 && std::isfinite(c.maxDtS) && c.maxDtS > 0 &&
        std::isfinite(c.maxHandSpeedMps) && c.maxHandSpeedMps > 0 && std::isfinite(c.maxHandStepM) && c.maxHandStepM > 0 &&
        std::isfinite(c.maxBodySpeedMps) && c.maxBodySpeedMps > 0 &&
        std::isfinite(c.maxSwingSpeedMps) && c.maxSwingSpeedMps > 0 &&
        std::isfinite(c.maxTotalBodySpeedMps) && c.maxTotalBodySpeedMps >= c.maxBodySpeedMps && c.maxSpeedSkips >= 0 &&
        std::isfinite(c.launchMinSpeedMps) && c.launchMinSpeedMps > 0 && std::isfinite(c.launchGain) && c.launchGain >= 0 &&
        std::isfinite(c.launchMaxSpeedMps) && c.launchMaxSpeedMps > 0 && std::isfinite(c.launchWindowS) && c.launchWindowS > 0 &&
        std::isfinite(c.launchPushGain) && c.launchPushGain >= 0 &&
        std::isfinite(c.launchPushMinMps) && c.launchPushMinMps > 0 && std::isfinite(c.launchPushMaxMps) &&
        c.launchPushMaxMps >= c.launchPushMinMps && std::isfinite(c.launchPushHeightM) && c.launchPushHeightM > 0 &&
        c.launchPushHeightM <= 2.0f && std::isfinite(c.launchPushTriggerMps) && c.launchPushTriggerMps >= c.launchMinSpeedMps &&
        std::isfinite(c.launchAimReachMinM) && c.launchAimReachMinM >= 0 &&
        std::isfinite(c.launchUpMinFrac) && c.launchUpMinFrac > 0 &&
        c.launchUpMinFrac <= 1 &&
        std::isfinite(c.velocitySmoothS) && c.velocitySmoothS >= 0 &&
        std::isfinite(c.motionDeadzoneM) && c.motionDeadzoneM >= 0 &&
        std::isfinite(c.gapClosePullM) && c.gapClosePullM >= 0 &&
        std::isfinite(c.swingMaxM) && c.swingMaxM >= 0 && std::isfinite(c.swingGain) && c.swingGain > 0 &&
        std::isfinite(c.swingDipMaxM) && c.swingDipMaxM >= 0 && std::isfinite(c.swingClearM) && c.swingClearM > 0;
}

// Closest point to the hand on the intersection of the two local contact planes.
// This establishes a nearby ledge contact, NOT capsule clearance or a mantle destination.
inline bool ValidateLedge(const LedgeCandidate& c, const HandInput& h, const Config& cfg, Vec3& anchor)
{
    anchor = {};
    if (!Finite(h.worldPos) || !std::isfinite(h.sampledAtS)) return false;
    Vec3 hand=h.worldPos;
    if (c.swept) {
        if (!c.sweepFromSequence || c.sweepFromSequence>=h.poseSequence || !Finite(c.queryHand) ||
            !std::isfinite(c.queryAtS) || c.queryAtS>h.sampledAtS || h.sampledAtS-c.queryAtS>0.05 ||
            Length(Sub(c.queryHand,h.worldPos))>0.35f) return false;
        hand=c.queryHand;
    }
    if (c.pole) {   // trace 20261129_2140: the climbable's own surface point, near the hand; no static-id / shape test
        if (!ValidConfig(cfg) || !std::isfinite(cfg.poleReachM) || cfg.poleReachM <= 0 || !c.poseSequence ||
            c.poseSequence != h.poseSequence || !c.front.hit || !c.poleOwner || !Finite(c.front.point)) return false;
        anchor = c.front.point;
        return Length(Sub(anchor, hand)) <= cfg.poleReachM;
    }
    if (c.narrowBar) {
        if (!ValidConfig(cfg) || !c.poseSequence || c.poseSequence != h.poseSequence ||
            !c.front.hit || !c.front.staticSurface || !c.front.objectId || !Finite(c.front.point) ||
            !Finite(c.front.normal) || std::fabs(Length(c.front.normal) - 1.0f) > 0.05f ||
            std::fabs(c.front.normal.y) > cfg.maxFrontUp || Dot(c.front.normal, Sub(hand, c.front.point)) < -0.02f) {
            return false;
        }
        anchor = c.front.point;
        return Length(Sub(anchor, hand)) <= cfg.handReachM;
    }
    if (c.nativeEdge) {
        if (!ValidConfig(cfg) || !Finite(hand) || !c.poseSequence || c.poseSequence!=h.poseSequence ||
            !c.front.hit || !c.front.staticSurface || !c.front.objectId || !Finite(c.front.point) ||
            !Finite(c.front.normal) || std::fabs(Length(c.front.normal)-1.0f)>0.05f ||
            !Finite(c.edgeFirst) || !Finite(c.edgeSecond)) return false;
        const Vec3 edge=Sub(c.edgeSecond,c.edgeFirst);
        const float length2=Dot(edge,edge);
        if (!std::isfinite(length2) || length2<0.0001f || length2>2500) return false;
        float t=Dot(Sub(hand,c.edgeFirst),edge)/length2;
        t=t<0?0:t>1?1:t;
        anchor=Add(c.edgeFirst,Mul(edge,t));
        return Length(Sub(anchor,hand))<=cfg.handReachM && Length(Sub(anchor,c.front.point))<=0.06f;
    }
    if (!ValidConfig(cfg) || !Finite(h.worldPos) || c.poseSequence == 0 || c.poseSequence != h.poseSequence ||
        !c.front.hit || !c.top.hit || !c.front.staticSurface || !c.top.staticSurface ||
        !c.front.objectId || !c.top.objectId ||
        !Finite(c.front.point) || !Finite(c.top.point) || !Finite(c.front.normal) || !Finite(c.top.normal)) return false;
    const float fn = Length(c.front.normal), tn = Length(c.top.normal);
    // Ray normals should already be unit length; tolerate numeric noise, not arbitrary vectors.
    if (std::fabs(fn-1.0f) > 0.05f || std::fabs(tn-1.0f) > 0.05f) return false;
    const Vec3 f = Mul(c.front.normal,1.0f/fn), t = Mul(c.top.normal,1.0f/tn);
    if (std::fabs(f.y) > cfg.maxFrontUp || t.y < cfg.minTopUp) return false;
    const float d = Dot(f,t), denom = 1-d*d;
    if (denom < 0.25f) return false;
    const float a = Dot(f,Sub(hand,c.front.point)), b = Dot(t,Sub(hand,c.top.point));
    // Do not acquire through the back of the front face.
    if (a < -0.02f) return false;
    const Vec3 edge = Sub(Sub(hand,Mul(f,(a-d*b)/denom)),Mul(t,(b-d*a)/denom));
    if (!Finite(edge) || Length(Sub(edge,hand)) > cfg.handReachM ||
        Length(Sub(edge,c.front.point)) > cfg.probeEdgeReachM || Length(Sub(edge,c.top.point)) > cfg.probeEdgeReachM) return false;
    anchor = edge;
    return true;
}

inline bool SameContact(const RayHit& original,const RayHit& current)
{
    return current.hit && current.staticSurface && original.objectId && current.objectId==original.objectId &&
        Finite(current.point) && Finite(current.normal) && Dot(current.normal,original.normal)>0.85f &&
        Length(Sub(current.point,original.point))<0.03f;
}

inline ReleaseReason PoseProblem(const HandInput& h, const Frame& f, const Config& c)
{
    if (!h.tracked) return ReleaseReason::TrackingLost;
    if (!Finite(h.trackingPos) || !Finite(h.worldPos) || !std::isfinite(h.squeeze) || h.squeeze < 0 || h.squeeze > 1 ||
        !h.poseSequence || h.poseTimeNs <= 0 || !std::isfinite(h.sampledAtS)) return ReleaseReason::InvalidPose;
    const double age = f.nowS-h.sampledAtS;
    return age < -0.00001 || age > c.maxPoseAgeS ? ReleaseReason::StalePose : ReleaseReason::None;
}

inline void Release(State& s, Out& o, int hand, ReleaseReason reason, bool requireOpen)
{
    if (s.hold[hand].active) {
        o.releasedMask |= 1u << hand;
        o.releaseReason[hand] = reason;
    }
    s.hold[hand] = {};
    if (requireOpen) s.requireOpen[hand] = true;
}

inline Out Step(State& s, const Frame& f, const Config& c = Config{})
{
    Out out{};
    const bool wasActive = s.hold[0].active || s.hold[1].active;
    const int oldOwner = s.activeHand;
    ReleaseReason global = ReleaseReason::None;
    if (!ValidConfig(c) || !std::isfinite(f.nowS) || !std::isfinite(f.dtS) || f.dtS <= 0 || f.dtS > c.maxDtS ||
        !std::isfinite(f.trackingToWorldYaw) || !f.playerGeneration ||
        (s.initialized && f.nowS < s.lastNowS)) global = ReleaseReason::InvalidFrame;
    else if (!f.enabled) global = ReleaseReason::Disabled;
    else if (!f.allowed) global = ReleaseReason::Blocked;
    else if (s.initialized && (s.playerGeneration != f.playerGeneration || s.spaceEpoch != f.spaceEpoch))
        global = ReleaseReason::ContextChanged;

    s.initialized = true;
    s.playerGeneration = f.playerGeneration;
    s.spaceEpoch = f.spaceEpoch;
    s.lastNowS = std::isfinite(f.nowS) ? f.nowS : 0;
    if (global != ReleaseReason::None) {
        for (int i=0;i<2;++i) Release(s,out,i,global,true);
        s.activeHand = -1;
        s.velocity = {};
        out.exited = wasActive;
        return out;
    }
    // trace 20261129_2140 (climbing item 3): the pole jump / the slide's bottom - with a pole hold active every hold ends (the grips must
    // open before a new grab); a jump also launches (kind 8 straight up / 9 along the look, the caller's velocity).
    if ((f.poleJump || f.poleDrop) && ((s.hold[0].active && s.hold[0].pole) || (s.hold[1].active && s.hold[1].pole))) {
        const int hand = oldOwner >= 0 && s.hold[oldOwner].active ? oldOwner : (s.hold[0].active ? 0 : 1);
        const Vec3 anchor = s.hold[hand].anchor;
        for (int i=0;i<2;++i) Release(s,out,i,f.poleJump ? ReleaseReason::PoleJump : ReleaseReason::PoleBottom,true);
        s.activeHand = -1;
        s.velocity = {};
        out.exited = wasActive;
        if (f.poleJump && Finite(f.poleJumpVel) && Length(f.poleJumpVel) > 0.001f) {
            out.launchValid = true; out.launchHand = hand; out.launchVel = f.poleJumpVel; out.launchKind = f.poleJumpKind;
            out.launchAnchor = anchor;
        }
        return out;
    }

    Vec3 delta[2]{};
    bool fresh[2]{};
    float poseDt[2]{};
    Vec3 releasePeak[2]{}; double releasePeakAt[2]{}; bool openedHand[2]{}; // trace 20261127_1905
    Vec3 releaseWall[2]{}; // trace 20261127_2045: the released hold's wallOut
    Vec3 releaseAnchor[2]{}; // trace 20261127_2100: the released hold's anchor (probe)
    bool stretchHand[2]{};   // trace 20261128_1350 T1: this hand's let-go was a fast Stretch release
    for (int i=0;i<2;++i) {
        const HandInput& h = f.hand[i];
        const ReleaseReason bad = PoseProblem(h,f,c);
        if (bad != ReleaseReason::None) { Release(s,out,i,bad,true); continue; }
        const bool wasDown = s.gripDown[i];
        const bool down = wasDown ? h.squeeze > c.gripOff : h.squeeze >= c.gripOn;
        s.gripDown[i] = down;
        if (h.squeeze <= c.gripOff) s.requireOpen[i] = false;
        // trace 20261129_1945: over the lip a let-go no longer ends a climb-up's hold - the hand falls through to the normal hold path.
        if (!down && !(f.climbUpKeepHolds && s.hold[i].active)) {
            if (s.hold[i].active) {
                releasePeak[i] = s.hold[i].peakVel; releasePeakAt[i] = s.hold[i].peakAtS; openedHand[i] = true;
                releaseWall[i] = s.hold[i].wallOut; releaseAnchor[i] = s.hold[i].anchor;
            }
            Release(s,out,i,ReleaseReason::GripOpened,false); continue;
        }
        const bool transferred=h.transferredPress && h.transferredPress>s.consumedTransfer[i];
        if (transferred) s.consumedTransfer[i]=h.transferredPress;
        const bool intent=h.acquirePress && h.acquirePress>s.consumedAcquire[i];

        Hold& hold = s.hold[i];
        // The pad can observe a full open and a new press between two game
        // updates. This fresh token must acquire new geometry.
        if (hold.active && intent) Release(s,out,i,ReleaseReason::GripOpened,false);
        if (hold.active) {
            if (!h.handAvailable) { Release(s,out,i,ReleaseReason::HandOccupied,true); continue; }
            if (!h.anchorValid) { Release(s,out,i,ReleaseReason::AnchorLost,true); continue; }
            // trace 20261129_2140: a light-grip slide moves a pole hold's anchor down with the body (the drawn hand slides with it)
            if (f.poleSlide && hold.pole && std::isfinite(f.poleSlideDownM) && f.poleSlideDownM > 0) hold.anchor.y -= f.poleSlideDownM;
            // trace 20261128_1350 T2: the jump test's own condition (below), taken FIRST - a sample inside a tracking-jump chain, or one
            // that starts one, is not arm stretch (CL22 13:07:30: three skipped samples 0.158 / 0.306 / 0.447 m, then a Stretch release).
            const double preDt = h.poseTimeNs > hold.poseTimeNs ? static_cast<double>(h.poseTimeNs-hold.poseTimeNs)*1.0e-9 : 0;
            const float preTravel = Length(Sub(h.trackingPos,hold.lastTracking));
            const bool jumping = hold.speedSkips > 0 || (h.poseSequence > hold.poseSequence && preDt > 0 &&
                std::isfinite(preTravel) && preTravel > c.maxHandSpeedMps*preDt);
            Vec3 separation=Sub(Sub(h.worldPos,hold.anchor),hold.jumpOffset);   // T2: minus what settled jumps left behind
            // trace 20261127_2215 W3: a grab up to handReachM away starts the hold already that far from the anchor; the part of that
            // offset the gap close has not yet taken up is not arm stretch (RUN CL19: 4 Stretch drops 0.6-1.3 s after falling catches).
            const float offsetLeft = hold.gapStartM > 0.0005f ?
                std::fmax(0.0f,1.0f-hold.gapClosedM/hold.gapStartM) : 0.0f;
            separation=Sub(separation,Mul(hold.grabOffset,offsetLeft));
            // Allow the vertical recovery stroke without increasing sideways reach.
            separation.y*=c.maxStretchM/c.maxVerticalStretchM;
            // trace 20261127_1705: the swing / dip moved the BODY (and both controllers' world positions) away from the anchors - RUN
            // CL9's Stretch releases 67 / 89 ms after a swing start. That displacement (either hold's, it moves one body) is allowed on
            // top of the arm-length limit; a hand that moves away on its own still releases at maxStretchM.
            float bodySwing = 0;
            for (int k=0;k<2;++k) if (s.hold[k].active)
                bodySwing = std::fmax(bodySwing,s.hold[k].swingSpentM+s.hold[k].dipSpentM);
            // trace 20261129_1945: the lift moves the hand off its anchor; trace 20261129_2140: so does a slide's first tick
            if (!f.climbUp && !f.poleSlide && Length(separation)>c.maxStretchM+bodySwing) {
                if (jumping) {
                    out.stretchHeld[i] = Length(separation);   // T2: held - the jump test below decides (re-base, skip or release)
                } else {
                    out.stretch[i] = { Length(Vec3{separation.x,0,separation.z}), separation.y, c.maxStretchM+bodySwing,
                        Length(hold.grabOffset)*offsetLeft };
                    out.stretchJumpM[i] = Length(hold.jumpOffset);
                    // trace 20261128_1350 T1 (Jay: "I was extending my arm to push"): a Stretch release of a hand moving at push-off speed
                    // is a let-go for the launch, as a grip open is (CL22 13:07:07 / 13:07:11 dropped instead of launching).
                    if (f.nowS-hold.peakAtS <= c.launchWindowS && Length(hold.peakVel) >= c.launchPushTriggerMps) {
                        releasePeak[i] = hold.peakVel; releasePeakAt[i] = hold.peakAtS; openedHand[i] = true; stretchHand[i] = true;
                        releaseWall[i] = hold.wallOut; releaseAnchor[i] = hold.anchor;
                    }
                    Release(s,out,i,ReleaseReason::Stretch,true); continue;
                }
            }
            if (h.poseSequence == hold.poseSequence) continue; // No repeated motion at a faster physics tick rate.
            if (hold.speedSkips > 0 && h.poseSequence == hold.skippedSequence) continue; // The same skipped sample again: not counted twice.
            const double sampleDt = h.poseTimeNs > hold.poseTimeNs ?
                static_cast<double>(h.poseTimeNs-hold.poseTimeNs)*1.0e-9 : 0;
            delta[i] = Sub(h.trackingPos,hold.lastTracking);
            const float travel = Length(delta[i]);
            // trace 20261127_1740 / 1750: a tracking JUMP (RUN CL11: the hand position ran 0.23-0.52 m in 14-36 ms, 12-25 m/s, and stayed
            // there - a re-localisation, not a pull). Any sample over the hand-speed term with the sequence and time advancing - including
            // one over the 0.35 m step - starts or continues a chain: no motion. While a chain runs, each sample is compared with the
            // PREVIOUS chain sample; once that per-sample motion is under maxHandSpeedMps the jump has SETTLED and the hold re-bases to
            // it (the jump never becomes body motion). Still jumping after maxSpeedSkips samples = a real loss: release.
            const bool advancing = h.poseSequence > hold.poseSequence && sampleDt > 0 && std::isfinite(travel);
            if (advancing && hold.speedSkips > 0) {
                const double chainDt = h.poseTimeNs > hold.skipTimeNs ? static_cast<double>(h.poseTimeNs-hold.skipTimeNs)*1.0e-9 : 0;
                const float chainStep = Length(Sub(h.trackingPos,hold.skipPos));
                if (chainDt > 0 && std::isfinite(chainStep) && chainStep <= c.maxHandSpeedMps*chainDt) {
                    out.jumpRebasedMask |= 1u << i;
                    out.jumpRebaseM[i] = travel; out.jumpChain[i] = hold.speedSkips;
                    hold.speedSkips = 0;
                    // trace 20261128_1350 T2: the world shift the settled jump left is not arm stretch either.
                    if (Finite(h.worldPos) && Finite(hold.lastWorld)) {
                        const Vec3 shift = Sub(h.worldPos,hold.lastWorld);
                        if (Finite(shift)) hold.jumpOffset = Add(hold.jumpOffset,shift);
                    }
                    hold.lastWorld = h.worldPos;
                    hold.lastTracking = h.trackingPos; hold.poseSequence = h.poseSequence;
                    hold.sampledAtS = h.sampledAtS; hold.poseTimeNs = h.poseTimeNs;
                    continue;
                }
            }
            if (advancing && travel > c.maxHandSpeedMps*sampleDt && hold.speedSkips < c.maxSpeedSkips) {
                ++hold.speedSkips; hold.skippedSequence = h.poseSequence;
                hold.skipPos = h.trackingPos; hold.skipTimeNs = h.poseTimeNs;
                out.jumpSkippedMask |= 1u << i;
                out.jump[i] = { travel, static_cast<float>(sampleDt), false, false, travel > c.maxHandStepM, true,
                    h.poseSequence-hold.poseSequence };
                continue;
            }
            if (h.poseSequence < hold.poseSequence || sampleDt <= 0 || !std::isfinite(travel) ||
                travel > c.maxHandStepM || travel > c.maxHandSpeedMps*sampleDt) {
                // [CLIMBJUMP] (trace 20261127_1705): exactly what this test saw, for the release line. Behaviour unchanged.
                out.jump[i] = { travel, static_cast<float>(sampleDt), h.poseSequence < hold.poseSequence, sampleDt <= 0,
                    std::isfinite(travel) && travel > c.maxHandStepM,
                    std::isfinite(travel) && travel > c.maxHandSpeedMps*sampleDt, h.poseSequence-hold.poseSequence };
                Release(s,out,i,ReleaseReason::TrackingJump,true); continue;
            }
            fresh[i] = true;
            hold.speedSkips = 0;
            poseDt[i] = static_cast<float>(sampleDt);
            {   // trace 20261127_1905: keep the fastest world hand velocity of the last launchWindowS (y not clamped).
                const float sy0 = std::sin(f.trackingToWorldYaw), cy0 = std::cos(f.trackingToWorldYaw);
                const float inv = static_cast<float>(1.0/sampleDt);
                // trace 20261127_2100 W1: the DRIVE velocity - y clamped to <= 0, the motor's lifted-hand rule (:427) - so an arm thrown
                // up to reach for the next hold (RUN CL16: 7 of 8 "push-offs") never becomes the launch.
                const Vec3 v = { (delta[i].x*cy0+delta[i].z*sy0)*inv, std::fmin(delta[i].y,0.0f)*inv, (-delta[i].x*sy0+delta[i].z*cy0)*inv };
                if (c.launchHistory && Finite(v)) {
                    hold.histV[hold.histAt] = v; hold.histT[hold.histAt] = h.sampledAtS;
                    hold.histAt = (hold.histAt+1)%10; if (hold.histN < 10) ++hold.histN;
                    int fast = -1; float fastL = 0;
                    for (int k = 0; k < hold.histN; ++k) {
                        if (h.sampledAtS-hold.histT[k] > c.launchHistoryS) continue;
                        const float l = Length(hold.histV[k]);
                        if (l > fastL) { fastL = l; fast = k; }
                    }
                    if (fast >= 0 && fastL > 1e-4f) {
                        const Vec3 dom = Mul(hold.histV[fast],1.0f/fastL);
                        Vec3 sum{}; float wsum = 0; double newest = 0;
                        for (int k = 0; k < hold.histN; ++k) {
                            if (h.sampledAtS-hold.histT[k] > c.launchHistoryS) continue;
                            const float l = Length(hold.histV[k]);
                            if (l < 0.5f || Dot(hold.histV[k],dom) < c.launchHistoryCos*l) continue;   // a still hand adds nothing
                            sum = Add(sum,Mul(hold.histV[k],l)); wsum += l;
                            if (hold.histT[k] > newest) newest = hold.histT[k];
                        }
                        // stamped with the newest MOVING sample: a pull, then a still hold, then the let-go is not a launch
                        if (wsum > 0) { hold.peakVel = Mul(sum,c.launchHistoryGain/wsum); hold.peakAtS = newest; }
                    }
                } else if (Finite(v) && (h.sampledAtS-hold.peakAtS > c.launchWindowS || Length(v) > Length(hold.peakVel))) {
                    hold.peakVel = v; hold.peakAtS = h.sampledAtS;
                }
            }
            // Lifting a controller to reach again must never drive the body down.
            delta[i].y=std::fmin(delta[i].y,0.0f);
            hold.lastWorld = h.worldPos;   // trace 20261128_1350 T2
            hold.lastTracking = h.trackingPos;
            hold.poseSequence = h.poseSequence;
            hold.sampledAtS = h.sampledAtS;
            hold.poseTimeNs = h.poseTimeNs;
        } else if (((!wasDown && !s.requireOpen[i]) || transferred || intent) && h.canAcquire && h.handAvailable) {
            Vec3 anchor{};
            if (ValidateLedge(h.ledge,h,c,anchor)) {
                if (intent) s.consumedAcquire[i]=h.acquirePress;
                hold.histN = 0; hold.histAt = 0;   // test vest-25: a new hold starts a fresh launch history
                hold.active = true;
                hold.objectId = h.ledge.front.objectId;
                hold.anchor = anchor;
                hold.lastTracking = h.trackingPos;
                hold.poseSequence = h.poseSequence;
                hold.sampledAtS = h.sampledAtS;
                hold.poseTimeNs = h.poseTimeNs;
                const float gap = Length(Sub(anchor,h.worldPos));
                hold.gapStartM = std::isfinite(gap) ? gap : 0.0f;
                hold.grabOffset = std::isfinite(gap) ? Sub(h.worldPos,anchor) : Vec3{};   // trace 20261127_2215 W3
                hold.lastWorld = h.worldPos; hold.jumpOffset = {};   // trace 20261128_1350 T2
                hold.gapClosedM = 0;
                hold.pole = h.ledge.pole;   // trace 20261129_2140
                hold.edgeDir = hold.pole ? Vec3{} : LedgeEdgeDirection(h.ledge);
                {   // trace 20261127_2045: the wall's outward horizontal (ValidateLedge keeps the hand on the normal's side).
                    // trace 20261127_2130 W2: a native edge supplies its own (its front normal is the support ray's, ~up).
                    // trace 20261129_2140: a pole has no wall - zero (no climb-up, no swing, no wall mirror, no body turn).
                    Vec3 n = Length(h.ledge.wallOut) > 0.5f ? h.ledge.wallOut : h.ledge.front.normal; n.y = 0;
                    const float nl = Length(n);
                    hold.wallOut = (!hold.pole && std::isfinite(nl) && nl > 0.2f) ? Mul(n,1.0f/nl) : Vec3{};
                }
                hold.order = ++s.nextOrder;
                out.acquiredMask |= 1u << i;
            }
        }
    }

    s.activeHand = -1;
    for (int i=0;i<2;++i) if (s.hold[i].active) {
        out.heldMask |= 1u << i;
        out.anchor[i] = s.hold[i].anchor;
        out.edgeDir[i] = s.hold[i].edgeDir;
        if (s.activeHand < 0 || s.hold[i].order > s.hold[s.activeHand].order) s.activeHand = i;
    }
    // trace 20261127_1905: the launch - the LAST hold let go (GripOpened) within launchWindowS of a pull / push of at least
    // launchMinSpeedMps: the body is thrown opposite that hand's peak velocity, never downward, capped.
    if (!out.heldMask && wasActive) {
        int best = -1;
        int noWhy = 0;   // trace 20261128_1350 T3
        for (int i=0;i<2;++i) if (openedHand[i] && f.nowS-releasePeakAt[i] <= c.launchWindowS &&
            Length(releasePeak[i]) >= c.launchMinSpeedMps && (best < 0 || Length(releasePeak[i]) > Length(releasePeak[best]))) best = i;
        if (best >= 0) {
            // trace 20261127_2045: up-jump (the hand moved within ~45 deg of straight down) or push-off.
            const Vec3 peak = releasePeak[best];
            const float peakLen = Length(peak);
            const Vec3 wall = releaseWall[best];
            Vec3 l{};
            int kind = 0; float awayRemoved = 0;
            if (-peak.y >= c.launchUpMinFrac*peakLen) {
                // trace 20261127_2230 W2: STRAIGHT UP, every horizontal part dropped - the into-the-wall part too (RUN CL18 21:33:24: an
                // into-the-wall up-jump was shoved away and its rise halved; CL17's purely vertical ones flew clean). Capped here only.
                kind = 1;
                const Vec3 full = Mul(peak,-c.launchGain);
                l = { 0, std::fmin(std::fmax(full.y,0.0f),c.launchMaxSpeedMps), 0 };
                awayRemoved = Length(Vec3{full.x,0,full.z});
                if (c.launchAimLook && f.headForwardValid && Finite(f.headForward)) {
                    Vec3 fw = f.headForward; fw.y = 0;
                    const float fl = Length(fw);
                    if (std::isfinite(fl) && fl > 0.5f) { l.x = fw.x/fl*c.launchUpForwardMps; l.z = fw.z/fl*c.launchUpForwardMps; }
                }
                if (stretchHand[best]) { kind = 0; l = {}; noWhy = 4; }   // trace 20261128_1350 T1: a Stretch launches push-offs only
            } else {
                // trace 20261127_2230 W2: 2 = along the head (facing away from / along the wall); 3 = straight out from the wall (the head
                // faces INTO it - CL18 21:33:53 "along the hand" went into the wall and died); 4 = along the hand (no wall direction, or no
                // valid head with no wall direction).
                Vec3 dir{};
                const bool headOk = f.headForwardValid && Finite(f.headForward) && Length(f.headForward) > 0.5f;
                const bool wallOk = Finite(wall) && Length(Vec3{wall.x,0,wall.z}) > 0.5f;
                // trace 20261128_1235 W3 (Jay: "make the aim based off the free hand ... Go with pointing"): the aim is the FREE hand's
                // pointing - the other hand, already free (it did not let go in this Step) - else the head's facing. An aim into the
                // wall is MIRRORED off it (Jay: "do the mirror"): the into-the-wall part flipped out, the along-the-wall part kept.
                // trace 20261128_1300 R3 (Jay: "You may have been right on the other method of aiming opposed to controller" -> "Yes"):
                // the free hand's REACH (head -> hand, horizontal) aims, not its pointing; under launchAimReachMinM the head does.
                const int other = 1 - best;
                const bool pointOk = !c.launchAimLook && !openedHand[other] && !(out.releasedMask & (1u << other)) && f.reachValid[other] &&
                    Finite(f.reachForward[other]) && Length(f.reachForward[other]) > 0.5f &&
                    std::isfinite(f.reachLenM[other]) && f.reachLenM[other] >= c.launchAimReachMinM;
                if (pointOk || headOk) {
                    Vec3 aim = pointOk ? f.reachForward[other] : f.headForward; aim.y = 0;
                    const float d = aim.x*wall.x + aim.z*wall.z;
                    if (!wallOk || d >= 0 || c.launchAimLook) { dir = aim; kind = pointOk ? 5 : 2; }
                    else {
                        const Vec3 w = Mul(Vec3{wall.x,0,wall.z},1.0f/Length(Vec3{wall.x,0,wall.z}));
                        const float dw = aim.x*w.x + aim.z*w.z;
                        dir = { aim.x - 2.0f*dw*w.x, 0, aim.z - 2.0f*dw*w.z };
                        kind = pointOk ? 7 : 6;
                    }
                    if (pointOk) out.launchAimHand = other;
                }
                else if (wallOk) { dir = wall; kind = 3; }
                else {
                    Vec3 h = Mul(peak,-1.0f); h.y = 0;
                    const float hl = Length(h);
                    if (std::isfinite(hl) && hl > 0.001f) { dir = Mul(h,1.0f/hl); kind = 4; }
                }
                if (!kind) noWhy = 5;   // trace 20261128_1350 T3: no direction
                if (kind && peakLen < c.launchPushTriggerMps) { kind = 0; out.launchAimHand = -1; noWhy = 3; }   // trace 20261127_2215 W4: a soft release drops
                if (kind) {
                    dir.y = 0;
                    const float dl = Length(dir);
                    dir = Mul(dir,1.0f/dl);
                    const float speed = std::fmin(std::fmax(c.launchPushGain*peakLen,c.launchPushMinMps),c.launchPushMaxMps);
                    const float up = std::sqrt(2.0f*9.8f*c.launchPushHeightM);
                    l = { dir.x*speed, up, dir.z*speed };
                }
            }
            if (kind && Finite(l) && Length(l) > 0.001f) {
                out.launchValid = true; out.launchHand = best; out.launchVel = l; out.launchPeak = peak;
                out.launchKind = kind; out.launchAwayRemovedMps = awayRemoved;
                out.launchAnchor = releaseAnchor[best]; out.launchWallOut = wall;   // trace 20261127_2100 W3
                out.launchFromStretch = stretchHand[best];                        // trace 20261128_1350 T1
            }
        }
        // trace 20261128_1350 T3: the last hold let go (a grip open or a fast Stretch) and nothing launched - say why.
        if (!out.launchValid) {
            int nh = best;
            if (nh < 0) for (int i=0;i<2;++i) if (openedHand[i] && (nh < 0 || Length(releasePeak[i]) > Length(releasePeak[nh]))) nh = i;
            if (nh >= 0) {
                const float pk = Length(releasePeak[nh]);
                const float age = static_cast<float>(f.nowS-releasePeakAt[nh]);
                const int why = best >= 0 ? (noWhy ? noWhy : 5) : (age > c.launchWindowS ? 2 : 1);
                out.noLaunch = { nh, pk, age, why, stretchHand[nh] };
            }
        }
    }
    // A freshly anchored or idle hand has no movement sample to contribute.
    // Let the other still-gripped hand finish its current stroke.
    if (out.heldMask==3) {
        const int other=1-s.activeHand;
        if (!fresh[0] && !fresh[1] && oldOwner>=0)
            s.activeHand=oldOwner;
        else if (fresh[other] && Length(delta[other])>c.motionDeadzoneM &&
            (!fresh[s.activeHand] || Length(delta[s.activeHand])<=c.motionDeadzoneM))
            s.activeHand=other;
    }
    out.active = s.activeHand >= 0;
    out.activeHand = s.activeHand;
    out.entered = !wasActive && out.active;
    out.exited = wasActive && !out.active;
    // Drop the previous owner's smoothing on handoff. Each surviving hand
    // already has a current reference and can contribute this sample.
    if (!out.active || s.activeHand!=oldOwner || (out.acquiredMask&(1u<<s.activeHand))) s.velocity={};
    if (!out.active) return out;
    // trace 20261129_1945 (climbing item 2d): during a climb-up OUR motor alone carries the body - the pull, the gap close and the swing are
    // not used, and a still hand does not stop it. dt = the fresh sample's interval, else the frame's (Publish refills once per sequence).
    // trace 20261129_2140: a pole slide moves the body the same way (liftVelocity straight down); trace 20261205_1815: so does a pole turn
    if (f.climbUp || f.poleSlide || f.poleOrbit) {
        const float liftDt = fresh[s.activeHand] && poseDt[s.activeHand] > 0 ? poseDt[s.activeHand] : f.dtS;
        Vec3 v = f.liftVelocity;
        const float speed = Length(v);
        if (!Finite(v) || !std::isfinite(speed) || speed <= 0 || !std::isfinite(liftDt) || liftDt <= 0) { s.velocity={}; return out; }
        if (speed > c.maxBodySpeedMps) v = Mul(v,c.maxBodySpeedMps/speed);
        out.motionDtS = f.dtS>0.05f ? f.dtS : liftDt;
        out.desiredVelocity = s.velocity = v;
        out.lifting = true;   // trace 20261129_2000: the physics step applies v itself (PhysicsStepVelocity)
        return out;
    }
    // No NEW request on duplicate jobs, but preserve smoothing history until a fresh pose says stop.
    if (!fresh[s.activeHand]) return out;
    if (Length(delta[s.activeHand]) <= c.motionDeadzoneM) { s.velocity={}; return out; }

    const Vec3 pull = Mul(delta[s.activeHand],-1.0f);
    const float sy = std::sin(f.trackingToWorldYaw), cy = std::cos(f.trackingToWorldYaw);
    const Vec3 pulled = { pull.x*cy+pull.z*sy, pull.y, -pull.x*sy+pull.z*cy };
    // Close the grab gap (anchor = the pinned drawn hand, worldPos = the controller) only while the player pulls: the body moves a
    // little further than the pull until the two meet. The gap is MEASURED each tick; per tick at most gapStart * pull / gapClosePull,
    // never past the measured gap, never more than gapStart in total over the hold, and never turning the pull into a descent.
    Vec3 world = pulled;
    Hold& owner = s.hold[s.activeHand];
    const float pullDistance = Length(pulled);
    if (c.gapClosePullM > 0 && owner.gapStartM > 0.0005f && owner.gapClosedM < owner.gapStartM && std::isfinite(pullDistance)) {
        const Vec3 gap = Sub(owner.anchor,f.hand[s.activeHand].worldPos);
        const float gapNow = Length(gap);
        if (std::isfinite(gapNow) && gapNow > 0.0005f) {
            // trace 20261127_2215 W2: over max(gapClosePullM, the gap) of pull - a 0.45 m gap no longer closes 4.5x faster than the pull.
            const float closeOver = std::fmax(c.gapClosePullM,owner.gapStartM);
            const float step = std::fmin(std::fmin(owner.gapStartM*pullDistance/closeOver,gapNow),
                                         owner.gapStartM-owner.gapClosedM);
            Vec3 extra = Mul(gap,step/gapNow);
            if (extra.y < -pulled.y) extra.y = -pulled.y;
            if (Finite(extra)) {
                world = Add(pulled,extra);
                owner.gapClosedM += Length(extra);
            }
        }
    }
    // Swing out from under an overhead block (trace 20261127_1600b, reworked 20261127_1630): only while the motor reports the rise
    // refused, the hold knows its edge direction and the pull lifts. The direction is the OPEN side found by climbing.cpp's rays
    // (Frame::openDir), LOCKED at the hold's first swing; no ray result = no swing (CL7's "toward the line" guess flipped). While the
    // sideways motion is ALSO refused (a lip hanging below the roof), the swing step is matched by a downward step (at most swingDipMaxM
    // a hold). trace 20261127_1655: the outward step is swingGain x the lift (one stroke carries the body out; CL8 needed 0.6-1.0 m),
    // the dip stays tied to the lift itself; a swing STARTS only while the rise is refused but, once active, CONTINUES until the body
    // centre is swingClearM past the edge line (the game's accept band 0.39-0.73) or the cap is spent - no stop / restart on the
    // first realised rise (CL8's flicker).
    const unsigned ownerBit = 1u << s.activeHand;
    Vec3 swingVec{}; // trace 20261127_1740: the swing / dip motion, capped on its own below
    bool cleared = false;
    if (owner.swingDirSet && f.bodyPosValid && Finite(f.bodyPos)) {
        Vec3 past = Sub(f.bodyPos,owner.anchor); past.y = 0;
        cleared = Dot(past,owner.swingDir) >= c.swingClearM;
    }
    if (owner.swingActive && (cleared || owner.swingSpentM >= c.swingMaxM)) { owner.swingActive = false; out.swingEndedMask |= ownerBit; }
    if (c.swingMaxM > 0 && (f.bodyBlockedUp || owner.swingActive) && !cleared && f.bodyPosValid && Finite(f.bodyPos) && pulled.y > 0 &&
        owner.swingSpentM < c.swingMaxM && Length(owner.edgeDir) > 0.5f) {
        if (!owner.swingDirSet && f.openDirValid && Finite(f.openDir)) {
            Vec3 d = f.openDir; d.y = 0;
            const float len = Length(d);
            if (std::isfinite(len) && len > 0.5f) { owner.swingDir = Mul(d,1.0f/len); owner.swingDirSet = true; }
        }
        if (owner.swingDirSet) {
            if (!owner.swingActive) { owner.swingActive = true; out.swingStartedMask |= ownerBit; }
            const float step = std::fmin(pulled.y*c.swingGain,c.swingMaxM-owner.swingSpentM);
            if (std::isfinite(step) && step > 0) {
                swingVec = Add(swingVec,Mul(owner.swingDir,step)); owner.swingSpentM += step;
                if (f.bodyBlockedSide && owner.dipSpentM < c.swingDipMaxM) {
                    const float dip = std::fmin(pulled.y,c.swingDipMaxM-owner.dipSpentM);
                    swingVec.y -= dip; owner.dipSpentM += dip;
                }
            }
        } else {
            out.swingNoSideMask |= ownerBit;
        }
    }
    out.swingSpent[s.activeHand] = owner.swingSpentM;
    out.dipSpent[s.activeHand] = owner.dipSpentM;
    // trace 20261127_1740: the hand-following part (pull + gap) and the swing part are capped SEPARATELY (maxBodySpeedMps /
    // maxSwingSpeedMps), then added - one cap on the sum cut the lift to ~1.5 m/s under a 2.5x swing (RUN CL10).
    const float handDist = Length(world), swingDist = Length(swingVec);
    if (!std::isfinite(handDist) || !std::isfinite(swingDist) || handDist+swingDist <= c.motionDeadzoneM) { s.velocity={}; return out; }
    const float motionDt=poseDt[s.activeHand];
    out.motionDtS=f.dtS>0.05f?f.dtS:motionDt;
    Vec3 combined{};
    if (handDist > 0) combined = Mul(world,std::fmin(c.maxBodySpeedMps,handDist/motionDt)/handDist);
    if (swingDist > 0) combined = Add(combined,Mul(swingVec,std::fmin(c.maxSwingSpeedMps,swingDist/motionDt)/swingDist));
    const float speed = Length(combined);
    if (!std::isfinite(speed) || speed <= 0) { s.velocity={}; return out; }
    const Vec3 direction = Mul(combined,1.0f/speed);
    const Vec3 wanted = combined;
    const float alpha = c.velocitySmoothS > 0 ? 1.0f-std::exp(-motionDt/c.velocitySmoothS) : 1.0f;
    const Vec3 smooth = Add(s.velocity,Mul(Sub(wanted,s.velocity),alpha));
    // No sideways history, overshoot or delayed reversal. Starts are smoothed; stops are immediate.
    const float along = std::fmax(0.0f,std::fmin(speed,Dot(smooth,direction)));
    out.desiredVelocity = s.velocity = Mul(direction,along);
    return out;
}

// ===== trace 20261210_1104 (Jay: "Yes, build the detour"): the game's falling wind loop while a climbing hand holds =====
// OUR gamedll +C8A560 (= Mac PlayerVis::UpdateFalling, ENGINE_ARCHITECTURE 11f) starts player_jump_down_wind_loop.wav 2.0 s after the
// feet last counted as grounded; a physical hold keeps the walk "in the air" with no game controller to excuse it. While climbing
// owns a hand (ownedMask: controller bits left=1 / right=2, the handover included) on the vis's OWN player, the adapter runs the
// game's own "not falling" branch instead of the function.
inline bool FallWindSilenced(unsigned ownedMask, uintptr_t visPlayer, uintptr_t heldPlayer)
{
    return (ownedMask & 3u) != 0 && visPlayer != 0 && visPlayer == heldPlayer;
}
// The four PlayerVis fields the branch touches: +11276 the "falling stretch running" byte, +11280 the wind loop's handle, +11284 the
// second sound's handle (id 45, [UNKNOWN] which sound).
struct FallWindFields { unsigned char started = 0; int wind = 0; int other = 0; };
// +C8A560 :41-51, in its order: started = 0; stop the wind when > 0; wind = 0; stop + zero the other only when > 0 AND the jump type
// (MoveController +448) != 4. stop(handle) = IGSObject::StopSound(vis, handle, 0.0). Returns how many handles were stopped.
template<class StopFn> inline int FallWindStop(FallWindFields& f, int jumpType, StopFn stop)
{
    int stopped = 0;
    const int wind = f.wind;
    f.started = 0;
    if (wind > 0) { stop(wind); ++stopped; }
    const int other = f.other;
    f.wind = 0;
    if (other > 0 && jumpType != 4) { stop(other); ++stopped; f.other = 0; }
    return stopped;
}

} // namespace climbing
} // namespace dlvr
