// Motion-controller pose tracking, on our own OpenXR action set.
//
// The base game predates Touch-style controllers entirely (2015) and has no
// concept of a hand-tracked aim source to redirect into - LibOVR's own
// ovr_GetInputState()/hand poses are stubbed to report "no controllers" (see
// ovr2xr.cpp). This is us adding controller awareness from scratch, so the
// aim-redirection hook (see CLAUDE.md's "The full chain, traced to an actual
// engine raycast" section) has a real pose to read.
#pragma once

#include <openxr/openxr.h>

#include "fingertrack_logic.h"   // ft::Inputs / ft::Weights (finger tracking, 2026-11-11)

namespace dlvr {

enum Hand { kLeftHand = 0, kRightHand = 1 };

enum ControllerProfile {
    kControllerProfileUnknown = 0,
    kControllerProfileSimple,
    kControllerProfileTouch,
    kControllerProfileIndex,
    kControllerProfileFrame,
};

enum DpadDirection { kDpadUp = 0, kDpadDown, kDpadLeft, kDpadRight };

bool ControllersAddExtension(const char** exts, uint32_t* count, uint32_t cap);
// Round B (physics combat plan): foot-role trackers (XR_HTCX_vive_tracker_interaction). Requested only when listed. foot 0 = right,
// 1 = left; app space, as located beside the hands; false = none / not tracked / older than 200 ms.
extern bool FootTrackers;   // foot_trackers
bool FootTrackAddExtension(const char** exts, uint32_t* count, uint32_t cap);
bool GetFootTrackerPose(int foot, XrPosef& out);
ControllerProfile GetControllerProfile(Hand hand);

// Creates the action set, the aim-pose action (with left/right subaction
// paths), suggests bindings for the generic khr/simple_controller profile
// (universal fallback) and oculus/touch_controller (what Virtual Desktop and
// Quest present as), attaches the action set to the session, and creates the
// two action spaces. Call once, right after appSpace exists - mirrors where
// xrCreateReferenceSpace() is called for it in EnsureSession().
bool ControllersInit(XrInstance instance, XrSession session, XrSpace appSpace);

// xrSyncActions() is a frame-boundary call, like xrWaitFrame/xrBeginFrame -
// call this once per frame, right after xrBeginFrame succeeds, on whichever
// thread owns the frame boundary (BeginFrameIfNeeded in ovr2xr.cpp).
void ControllersSync(XrSession session);

// Locating a space does not block and is safe from any thread, same as
// LocateViews() for the head - call this wherever the view pose is located,
// with the same predicted display time and app space, so the controller pose
// is predicted for the same instant as the frame being built.
struct ControllerGripSample;
void ControllersLocate(XrTime predictedDisplayTime, XrSpace appSpace, ControllerGripSample* exactGripPair = nullptr);

// hand is kLeftHand/kRightHand. False if this hand has never been reported
// active (space create failed, or the runtime has never located it) - the
// output pose is left untouched in that case, not zeroed, so a caller that
// ignores the return value does not get a snap-to-origin.
bool GetControllerPose(Hand hand, XrPosef& outPose);
bool ControllerPoseValid(Hand hand);

// THE GRIP POSE - a SECOND, DIFFERENT pose for the same physical controller.
// Added 2026-09-10 for the rig; the aim pose above is unchanged and still the
// right thing for aiming.
//
// OpenXR reports two standard poses per hand and they are not interchangeable:
//   aim  - the POINTING RAY. Deliberately angled off the hand and tuned PER
//          CONTROLLER MODEL so pointing feels natural. Correct for shooting.
//   grip - ANATOMY. Origin at the palm centroid, orientation tied to how the
//          hand wraps the grip. Correct for placing a virtual hand.
//
// Why the rig needs this specifically: the fixed rotation from controller frame
// to hand-bone frame is only a UNIVERSAL constant if the controller frame is
// itself anatomy-defined. Fed by `aim`, that constant silently absorbs each
// controller's pointing-ray tilt - which differs between Touch, Index and Vive
// BY DESIGN - so no single baked value can be correct for every user, and the
// grip ends up needing per-user calibration. Fed by `grip`, it is one constant
// for everyone. That is the whole reason this exists.
//
// NOT TO BE CONFUSED WITH GetControllerSqueeze() BELOW. OpenXR overloads the
// word: the physical grip BUTTON is `input/squeeze/value` (a float, mapped to
// Sony's L1/R1 bits in dlvr_FilterScePad), while this is `input/grip/pose` (a
// transform, no button semantics at all). They are separate subpaths and do
// not interact.
//
// Same contract as GetControllerPose: false, output untouched, if the space
// was never created or the runtime has never located it. Callers that need a
// pose no matter what should fall back to the aim pose rather than an identity.
bool GetControllerGripPose(Hand hand, XrPosef& outPose);
bool ControllerGripPoseValid(Hand hand);
// A coherent RAW grip sample for physical interactions that must reject lost/stale tracking.
// Unlike the legacy pose getters, every locate outcome is published, including failure.
struct ControllerGripSample {
    XrPosef pose{};
    XrSpaceLocationFlags flags = 0;
    XrTime displayTime = 0;
    XrSpace appSpace = XR_NULL_HANDLE;
    unsigned long long receiptMs = 0;   // GetTickCount64: local monotonic time, not XrTime
    unsigned long long sequence = 0;    // advances only for a newer display time / changed app space
    bool located = false;              // locate succeeded; caller must also require VALID + TRACKED flags
};
// False only for a bad hand (output untouched). A real hand always copies the whole sample, even reset/invalid.
// Repeated displayTime/appSpace does not refresh receiptMs or sequence; older times are published invalid.
bool GetControllerGripSample(Hand hand, ControllerGripSample& outSample);
// One complete interaction observation. Poses remain in appSpace for existing camera/holster mapping;
// appSpaceInReference converts them to the stable LOCAL/STAGE reference for physical movement deltas.
// originEpoch changes for real tracking-origin resets, never routine roomscale/bleed space recreation.
struct ControllerTrackingFrame {
    XrPosef headPose{};
    XrViewStateFlags headFlags = 0;
    ControllerGripSample grip[2]{};
    XrPosef appSpaceInReference{};
    float appBaseYawRadians = 0.0f;
    XrTime displayTime = 0;
    XrSpace appSpace = XR_NULL_HANDLE;
    unsigned long long originEpoch = 0, receiptMs = 0, sequence = 0;
    bool headLocated = false, allowed = false;
};
// Publish only after head location, using the exact pair returned by the same ControllersLocate call.
// Caller supplies flags/allowed; failed, mismatched or backwards observations are explicitly invalidated.
void ControllersPublishTrackingFrame(const XrPosef& head, XrViewStateFlags headFlags,
    const ControllerGripSample* exactGripPair, XrTime displayTime, XrSpace appSpace,
    const XrPosef& appSpaceInReference, float appBaseYawRadians, unsigned long long originEpoch, bool allowed);
// Copies invalid observations too; false only before publication/reset. Duplicate display time + origin
// never refreshes sequence/receipt, including when the application merely recreated its appSpace handle.
bool GetControllerTrackingFrame(ControllerTrackingFrame& outFrame);
void ControllersInvalidateTrackingFrame();
// Real session/recenter transition: allocate a process-unique origin token and invalidate the old frame.
// Routine roomscale appSpace replacement must retain its token and must NOT call this function.
unsigned long long ControllersNewTrackingOrigin();
// The grip's raw XrSpaceLocationFlags from the latest locate (valid or not), -1 = never located / bad hand.
// Diagnostic only - read separately from the pose, so it can belong to a different locate than a pose read beside it.
long ControllerGripFlags(Hand hand);
// The hand's grip action space itself (XR_NULL_HANDLE = never created / bad hand) - for a composition layer the runtime holds on
// the controller (the wrist HUD quads, wristquad.cpp). Made at session start, destroyed at session teardown.
XrSpace ControllerGripSpace(Hand hand);

// HAND STEADINESS (VR Comfort tab, SPEC-VR-COMFORT-2026-09-30 §6, C1). The same two poses through a 1-euro filter
// (steady_logic.h): tremor and tracking noise removed while the hand is still, almost no lag on a deliberate move.
// Filtered once per frame by the writer, published under the SAME seqlock as the raw pose, so a steady read is exactly
// as consistent as a raw one. With comfort_hand_steady=0 the steady copy IS the raw pose.
// USE THEM ONLY WHERE A STEADY HAND IS WANTED - the rig's hand input (the drawn gun, and so the shot under
// fire_aim_from_barrel, the reticle and the grapple-from-gun) and the controller-aim shot paths. NEVER for anything
// that measures speed: the swing detector and the holster read the raw getters above.
bool GetControllerPoseSteady(Hand hand, XrPosef& outPose);
bool GetControllerGripPoseSteady(Hand hand, XrPosef& outPose);
// THE POINTER POSE (trace docs/traces/20261202_1700_left_aim_mirror.md; Jay: the left hand's pointer / grapple aim "is pointing in a NW
// direction from the hand, unlike the right hands"): RIGHT = GetControllerPose / GetControllerPoseSteady unchanged; LEFT = its runtime aim
// with the sideways lean (yaw in the left grip's frame) removed, pitch and origin kept. ONLY for the selection-wheel pointer and the
// grapple's hand aim; every other reader keeps the runtime's aim. Same contract: false = no pose.
bool GetControllerPointerPose(Hand hand, XrPosef& outPose);
bool GetControllerPointerPoseSteady(Hand hand, XrPosef& outPose);
extern bool ComfortHandSteady;          // comfort_hand_steady
extern int  ComfortHandSteadyStrength;  // comfort_hand_steady_strength 0-100
extern int  ComfortHandSteadyResponse;  // comfort_hand_steady_response 0-100
#if defined(DLVR_BETA_LEAN)   // compiled out of BETA (docs/BETA_CENSUS.md): constant false, the gated code is dropped
inline constexpr bool DiagSteady = false;
#else
extern bool DiagSteady;                 // diag_steady - the [STEADY] per-second windows
#endif
extern bool IndexGripForce;             // index_grip_force - Valve Index grips from squeeze/force (1) or squeeze/value (0)
#if defined(DLVR_BETA_LEAN)   // compiled out of BETA (docs/BETA_CENSUS.md): constant false, the gated code is dropped
inline constexpr bool DiagCtlInput = false;
#else
extern bool DiagCtlInput;               // diag_ctl_input - the 2 s per-hand controller input lines
#endif
// The VERY slight melee copies (comfort_melee_steady, 0 = OFF = raw): the max-response filter, ~2 mm / ~1 deg at swing
// speed. Read by the rig while the right hand holds melee; the swing DETECTOR still reads the raw getters.
bool GetControllerPoseMelee(Hand hand, XrPosef& outPose);
bool GetControllerGripPoseMelee(Hand hand, XrPosef& outPose);
extern int  ComfortMeleeSteady;         // comfort_melee_steady 0-100
// The controller grip offset (rig_hand_offset_{r,l}_{fwd,up,right}_cm, -10..10, default 0; trace 20261116_1750_grip_offset_sliders):
// every grip / aim getter above returns the SHIFTED position. RigHandOffsetLocalM = the offset in the grip frame (m; x right, y up,
// z = -forward) for anything placed IN the raw grip space (wristquad's quads); false = all zero.
extern float RigHandOffsetRFwdCm, RigHandOffsetRUpCm, RigHandOffsetRRightCm;
extern float RigHandOffsetLFwdCm, RigHandOffsetLUpCm, RigHandOffsetLRightCm;
bool RigHandOffsetLocalM(Hand hand, float out[3]);   // + the live per-weapon record (weaponoffset.h), trace 20261209_1048
// The grip pose minus the per-weapon part (the settings offset kept): the arm calibration's sampler reads this.
bool GetControllerGripPoseBase(Hand hand, XrPosef& outPose);

// Analog trigger pull, 0..1. False (outValue untouched) if the action isn't
// active for this hand - e.g. no controller bound yet. Backed by the same
// action set as the pose above; read after ControllersSync() each frame.
bool GetControllerTrigger(Hand hand, float& outValue);

// Thumbstick, -1..1 per axis (OpenXR's own Vector2f convention: +x right,
// +y forward/up). False (outputs untouched) if the action isn't active for
// this hand. Added 2026-09-02 for left-stick movement / right-stick smooth
// turning (see dlvr_FilterScePad in ovr2xr.cpp) - same action set, read the
// same way as the trigger above.
bool GetControllerStick(Hand hand, float& outX, float& outY);

// Thumbstick click (L3/R3 equivalent). False (outPressed untouched) if the
// action isn't active for this hand. Confirmed 2026-09-02: left thumbstick
// click is genuinely Dying Light's sprint binding (Sony's standard L3 bit,
// 0x2, in the scePad buttons mask - see dlvr_FilterScePad). Right hand (R3)
// added 2026-09-03 - same action, same accessor, just a second bound path.
bool GetControllerStickClick(Hand hand, bool& outPressed);

// Analog grip/squeeze pull, 0..1 - same shape and contract as the trigger
// above (backed by the same action set, read after ControllersSync()).
// Touch's squeeze is analog-only (no boolean click sub-path exists on the
// real oculus/touch_controller profile), so callers that want a discrete
// press should threshold this themselves, the same way `vr_sprint`'s stick
// click already comes in as a clean boolean instead. Added 2026-09-03 for
// the still-unbound grip buttons - see dlvr_FilterScePad for where this
// lands in the scePad buttons mask.
// VALVE INDEX (2026-10-14): on an Index hand the value is conditioned - squeeze/force (or squeeze/value with
// index_grip_force=0) through a 0.5 on / 0.3 off hysteresis, reported >= 0.5 while pressed and < 0.5 while not, so
// a caller's own 0.5 threshold sees the hysteresis. Every other profile: the runtime's value, unchanged.
bool GetControllerSqueeze(Hand hand, float& outValue);
// The original squeeze getter, bypassing interaction ownership only. Index conditioning is preserved.
bool GetControllerSqueezeRaw(Hand hand, float& outValue);
// Temporarily release selected squeeze inputs to legacy interaction consumers on THIS thread only.
// Bits are (1u << Hand). Nested scopes combine masks, then restore the previous mask on destruction.
// Raw reads and finger tracking are untouched. A masked active hand still returns true, with value 0.
class ControllerGripInputScope {
public:
    explicit ControllerGripInputScope(unsigned mask) noexcept;
    ~ControllerGripInputScope() noexcept;
    ControllerGripInputScope(const ControllerGripInputScope&) = delete;
    ControllerGripInputScope& operator=(const ControllerGripInputScope&) = delete;
private:
    unsigned previousMask_;
};

// FINGER TRACKING (2026-11-11, spec 2026-11-11-controller-finger-tracking-design). h is a Hand (kLeftHand 0 / kRightHand 1 -
// NOTE the rig's side index is the other way round, 0 = right). Inputs: this frame's trigger touch, any-thumb touch and the raw
// squeeze/value; returns false (out->active false) unless the hand's touch actions and squeeze are all live. Weights: the eased
// index / thumb / lower weights (0 OPEN .. 1 CLOSED), computed once per frame in ControllersSync; returns whether the inputs are
// live (the weights ease to 0 while they are not). FingerTrackBoundProfile: the profile whose suggestion accepted the touch paths,
// or nullptr.
bool GetControllerFingerInputs(int h, ft::Inputs* out);
bool GetControllerFingerWeights(int h, ft::Weights* out);
const char* FingerTrackBoundProfile();
extern bool  FingerTrack;        // finger_track - write the tracked fingers on an empty hand
extern bool  FingerTrackHeld;    // finger_track_held - and on a hand holding an item (boneblend.cpp)
extern float FingerTrackEaseMs;  // finger_track_ease_ms
extern float FingerTrackFistAt;  // finger_track_fist_at

// Left controller's menu button. Not a Hand-parameterized action like the
// pair above - Touch's menu/click input only exists on the LEFT controller
// at all (the right controller's system button is reserved by the runtime,
// never exposed to an app), so there is no right-hand equivalent to ask
// for. False (outPressed untouched) if the action isn't active. Added
// 2026-09-03, previously flagged as "not bound to anything yet" in
// CLAUDE.md.
// VALVE INDEX (2026-10-14): the left trackpad press (trackpad/force through the 0.5 on / 0.3 off hysteresis).
bool GetControllerMenuButton(bool& outPressed);

// True while the LEFT hand's active interaction profile is valve/index_controller (LogActiveInteractionProfiles, frame thread; a
// bool, read on the pad-poll thread at most one frame stale). The SteamVR X + Y chord (menuchord_logic.h) skips Index, whose menu
// is the left trackpad press. 2026-11-18.
bool ControllerLeftIsIndexProfile();

// Face buttons - not symmetric across hands like the stick/trigger above, so
// a single enum rather than a Hand parameter: A/B are the right Touch
// controller's pair, X/Y the left's, matching Touch's real physical layout.
// Bound to touch_controller only (khr/simple_controller has no face buttons
// at all, same reasoning as thumbstick above). False (outPressed untouched)
// if the action isn't active. See dlvr_FilterScePad for where these land in
// the scePad buttons mask (Sony's Cross/Circle/Square/Triangle bits, the
// same "genre convention" bet already confirmed correct for L3/R2).
enum FaceButton { kButtonA = 0, kButtonB = 1, kButtonX = 2, kButtonY = 3 };
bool GetControllerButton(FaceButton button, bool& outPressed);
bool GetControllerDpad(DpadDirection direction, bool& outPressed);
// The Steam Frame controller's bumper (test vest-18). false = not bound / not active on this controller (Touch, Index, a refusal).
bool GetControllerBumper(Hand hand, bool& outPressed);
// A firm press on the Valve Index's RIGHT trackpad (the left one is the menu button). false = no such controller in the right hand.
bool GetControllerRightTrackpad(bool& outPressed);

// SWAP STICKS & BUTTONS (2026-12-20, trace docs/traces/20261220_2010_swap_sticks_buttons.md; padswap_logic.h): for left-handed players.
// While PadSwapped() the three getters above (stick, stick click, face button) answer for the OTHER controller, so "left stick" means the
// MOVE stick and "right stick" the TURN stick for every caller. Grips, triggers, the menu button and finger tracking are not part of it.
// PadSwapPoll: the pad poll only, once per poll; offHere = a menu that keeps the normal layout is up. The mapping changes only while every
// stick, click and face button is let go. COST: a few cached reads per poll; one volatile load per getter call.
extern bool SwapSticksButtons;   // swap_sticks_buttons
void PadSwapPoll(bool offHere);
bool PadSwapped();               // the mapping in force now

// Bumped by one every time the right trigger crosses the fire threshold - a
// burst-boundary marker, not a captured direction (an earlier version also
// pre-captured a pose here; removed, see CLAUDE.md's aim-redirection
// section - capturing at the raw trigger-crossing instant risked catching
// the hand still mid-motion into the aim, before it had actually settled).
// 0 before the first ever crossing. A consumer that wants ONE shot's whole
// burst of hits to use the SAME frozen direction - captured fresh at the
// first hit of the burst, not re-read on every hit, which can drift mid-
// burst if the burst runs long enough in real time (confirmed happening in
// practice 2026-09-02) - should remember the generation it last saw and only
// treat a change as "a new shot has begun", not on every hit or a timer.
long GetAimTriggerGeneration();

// ===== [POSEMISS] - B-1 of docs/PROPOSAL-FIX-SHAKE-AND-SNAP-2026-09-24.md =====
// A "miss" is one frame where xrLocateSpace returned WITHOUT both the position and
// orientation valid bits, so GetControllerPose returns false, SolveArmIk returns
// early (boneblend.cpp:6909) and the rig keeps writing LAST frame's rotations.
// `bouts` counts dropout EVENTS, `maxRun` the longest one in frames: 600 one-frame
// misses and one 600-frame miss are different defects and a total cannot separate
// them. Counted unconditionally; only the LOG line is gated on diag_pose_miss.
struct PoseMissStats {
    long long frames   = 0;   // frames located, this session, this hand
    long long misses   = 0;   // frames the aim pose was NOT valid
    long long bouts    = 0;   // dropout events (transitions into a miss)
    long      maxRun   = 0;   // longest consecutive miss run, frames
    long      nowRun   = 0;   // consecutive misses right now (0 = tracking)
    long long gripMiss = 0;   // same for the grip pose
};
bool GetPoseMissStats(int hand, PoseMissStats& out);

// ===== HAPTICS - docs/SPEC-SHOULDER-HOLSTER-2026-09-29.md §3 =====
// Queue ONE vibration pulse on this hand. It is applied by the NEXT ControllersSync() on the frame thread
// (<= 1 frame late), never from the caller's thread, so xrApplyHapticFeedback always runs on the same
// thread as xrSyncActions and no OpenXR call is made from the scePad poll. A newer pulse replaces one still
// pending. amplitude 0..1 (clamped), durationMs >= 1 (clamped). False, nothing queued, if the vibration
// action was never created.
bool PulseController(Hand hand, float amplitude, int durationMs);

// The GAME's rumble (spec 2026-10-25-game-rumble-to-touch-haptics-design): the stronger of the pad's two motors, 0..1 (0 = stop).
// Applied to BOTH hands by every ControllersSync while non-zero, where no pulse of ours is pending. Any thread.
void SetGameRumble(float amplitude);

// What ControllersSync got back from the pulses it applied this session: ok / fail counts and the last
// XrResult (0 = none applied yet). A pulse the runtime silently ignores reads as ok - the result code is
// the only thing this can see. False if hand is out of range.
bool GetHapticStats(Hand hand, long& outOk, long& outFail, int& outLastResult);

void ControllersShutdown();

}  // namespace dlvr
