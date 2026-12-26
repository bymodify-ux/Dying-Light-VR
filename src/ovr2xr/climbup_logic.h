// Climbing item 2 (spec 2026-11-29-hand-climbing-combined-design §6.2, REDIRECTED; trace 20261129_1945 = item 2d): the climb-up WITHOUT
// the game's climb. The grabbing hand pulled a fixed distance down from its grab point starts it; then OUR motor carries the body up until
// the feet are over the lip and in over the top, in a fixed time whatever the height - the player's own pull is not used (D-413: a gain on
// the pull was sized to one play posture's stroke). Pure; tested against a fake box world (tests/climbup_logic_test.cpp). Every value
// below is a STARTING VALUE to tune in a run, not a measurement, except kLiftDurationS (measured, see there).
#pragma once

#include "climbing_logic.h"
#include "ledge_search_logic.h"   // CastChain

#include <cmath>
#include <cstdint>

namespace dlvr {
namespace climbing {
namespace climbup {

constexpr float kOverLipFeetM = 0.05f;      // the feet this far above the lip = over it (the lift turns in)
constexpr float kOnTopInM = 0.45f;          // the body centre this far past the lip line = on the top (walk radius 0.40 + 0.05)
constexpr float kStallMinM = 0.02f;         // less progress than this ...
constexpr uint64_t kStallMs = 400;          // ... for this long while the motor is commanded = a stall
constexpr float kLandingInM = 0.50f;        // the room test's column, this far in from the lip
constexpr float kRoomFromM = 0.05f;         // ... from this far above the lip
constexpr float kStandRoomM = 1.90f;        // standing room above the lip (the 1.86 m walk body)
constexpr float kCrouchRoomM = 1.20f;       // crouch room (NOT established what the crouched walk body measures)
constexpr float kFeetBelowCentreM = 0.93f;  // the walk body centre above the feet (CL3: 0.931)

// trace 20261129_1945 (Jay: "base it of X distance moved from the initial grab"): the trigger is the hand's drop since the GRAB, in
// tracking space (climbing.cpp MeasureMantlePull: g_pullStart is latched at the grab) - the same distance seated or standing.
// trace 20261129_2010 (item 2f; RUN CL30, Jay: "It should be longer" -> "The trigger" -> "0.45"): 0.15 -> 0.45 m.
constexpr float kStartPullM = 0.45f;
constexpr float kStartMinHeadWallDot = 0.342f;   // cos 70, the same facing test as mantle_logic kMinHeadWallDot
inline bool ShouldStart(float pullDownM, float headWallDot, bool haveWall, bool triedThisHold)
{
    return haveWall && !triedThisHold && pullDownM >= kStartPullM && !(headWallDot < kStartMinHeadWallDot);
}
// trace 20261129_2010 (item 2f, Jay: "Yes"): on a hold with a wall direction our climb-up owns the climb - the old climb-up gesture no
// longer sends the game's jump press there (at a 0.45 m trigger it would usually pass first); it stays as the STALL fallback. A hold with
// no wall direction (our climb-up cannot start) keeps the old request.
inline bool OldGestureMayRequest(bool haveWall) { return !haveWall; }

// trace 20261129_1945 (Jay: "We want to skip the games animation"; "I'd prefer we didn't use the slow one"): the lift takes the game's
// FAST climb-up time - JumpIn180 state 8 -> walk 0.698-0.709 s (11 of 21 native climbs, RUNS CL26-CL28, FINDINGS-CLIMBUP-BYPASS point 10).
// The speed is set once at the start from the path length; the floor keeps a short path from crawling, the cap = Config maxBodySpeedMps.
constexpr float kLiftDurationS = 0.70f;
constexpr float kLiftMinMps = 1.0f, kLiftMaxMps = 4.0f;
constexpr uint64_t kMaxLiftMs = 2000;   // a lift still running after this = a stall (slow progress that never trips kStallMs)

// A stall falls back to the game's jump-press climb-up only when the old gesture would pass right now (the game's start gates expect
// that pose); otherwise the climb-up ends and the hold continues 1:1 - the old gesture may still request later.
enum class StallAction { Fallback, KeepHolding };
inline StallAction OnStall(bool gesturePasses) { return gesturePasses ? StallAction::Fallback : StallAction::KeepHolding; }

enum class Room { Stand, Crouch, None };

// lip = the held edge point; into = horizontal unit into the wall (= -wallOut). One column straight up over the landing spot.
template <class CastFn>
inline Room RoomOnTop(Vec3 lip, Vec3 into, CastFn&& cast)
{
    Vec3 from = Add(lip, Mul(into, kLandingInM));
    from.y = lip.y + kRoomFromM;
    Vec3 to = from;
    to.y = lip.y + kStandRoomM;
    RayHit hit{};
    if (!CastChain(from, to, cast, hit)) return Room::Stand;
    return hit.point.y >= lip.y + kCrouchRoomM ? Room::Crouch : Room::None;
}

// Physics fork test 11 (Jay: windows and ledges under a roof take several tries; "bring back the old parkour animations"): one ray 0.5 m in
// missed a roof edge, a lintel or an awning in the body's way, so the standing body rose into it and hung there (test 10: two stalls, one NO
// ROOM in nine climbs). Every place the standing body passes is looked at: up over four columns from outside the wall to the landing, and in
// at three heights. Anything there = tight: the GAME climbs it (its own traversal crouches), our lift does not try.
constexpr float kFitColumnM[4] = { -0.45f, 0.0f, 0.15f, 0.50f };
constexpr float kFitHeightM[3] = { 1.0f, 1.45f, 1.80f };
constexpr float kFitFromM = 0.10f, kFitOutM = 0.45f, kFitInM = 0.85f;
struct Fit { bool tight = false; float clearM = kStandRoomM; };
template <class CastFn>
inline Fit BodyFit(Vec3 lip, Vec3 into, CastFn&& cast)
{
    Fit f{};
    into.y = 0.0f;
    const float l = Length(into);
    if (!(l > 1e-4f)) return f;
    into = Mul(into, 1.0f / l);
    RayHit hit{};
    for (const float in : kFitColumnM) {
        Vec3 from = Add(lip, Mul(into, in)), to = from;
        from.y = lip.y + kFitFromM; to.y = lip.y + kStandRoomM;
        if (CastChain(from, to, cast, hit)) { f.tight = true; f.clearM = std::fmin(f.clearM, hit.point.y - lip.y); }
    }
    for (const float up : kFitHeightM) {
        Vec3 from = Sub(lip, Mul(into, kFitOutM)), to = Add(lip, Mul(into, kFitInM));
        from.y = to.y = lip.y + up;
        if (CastChain(from, to, cast, hit)) { f.tight = true; f.clearM = std::fmin(f.clearM, up); }
    }
    return f;
}

// The hand-over to the game's climb: asked when the game's own ledge record is the held edge, kNativeTries times; no record within
// kNativeWaitMs, or every try declined = our crouched lift (crouch room) or keep hanging. With no lift to fall back on it is asked for
// kNativeOnlyMs: test 16, a window: given up after 0.5 s, and the record was there 0.3 s after the next pull.
constexpr int kNativeTries = 2;
constexpr uint64_t kNativeWaitMs = 500, kNativeAgainMs = 250, kNativeOnlyMs = 2500;
struct Native {
    bool on = false, crouchRoom = false;
    uint64_t order = 0, sinceMs = 0, nextMs = 0;
    int tries = 0;
    Vec3 lip{}, into{};
};
enum class Ask { Wait, Request, GiveUp };
inline void NativeStart(Native& n, uint64_t order, Vec3 lip, Vec3 into, bool crouchRoom, uint64_t nowMs)
{
    n = {};
    n.on = true; n.order = order; n.lip = lip; n.into = into; n.crouchRoom = crouchRoom; n.sinceMs = nowMs;
}
// target = the game's ledge record is the held edge now. A Request counts as a try; nowMs after a declined one restarts the wait.
inline Ask NativeTick(Native& n, bool target, uint64_t nowMs)
{
    if (!n.on) return Ask::Wait;
    if (n.tries >= kNativeTries) return Ask::GiveUp;
    if (nowMs < n.nextMs) return Ask::Wait;
    if (target) { ++n.tries; return Ask::Request; }
    return nowMs - n.sinceMs >= (n.crouchRoom ? kNativeWaitMs : kNativeOnlyMs) ? Ask::GiveUp : Ask::Wait;
}
inline void NativeDeclined(Native& n, uint64_t nowMs) { n.sinceMs = nowMs; n.nextMs = nowMs + kNativeAgainMs; }

struct State {
    bool active = false;
    Vec3 lip{}, into{};
    bool overLip = false, crouch = false;
    uint64_t startMs = 0, progressMs = 0;
    float progressM = -1e9f;
    bool haveBaseline = false;
    float speedMps = 0.0f;   // trace 20261129_1945: set at the start (LiftSpeed), used for the whole lift
    // test 51: the lip belongs to a narrow leap point (a pole's 0.22 m top) - the lift ends over its MIDDLE, not kOnTopInM past the edge (over the far side).
    bool haveMid = false;
    Vec3 mid{};
    float midFrom = 0.0f;   // how far the body was from it at the start (the progress)
    // test 11: a stalled lift goes back the way it came (out, then down to where it began), then the game is asked.
    bool canBack = false, back = false;
    float fromFeetY = 0.0f, fromPast = 0.0f;
    uint64_t backMs = 0;
};
constexpr float kBackMps = 2.0f, kBackNearM = 0.05f;
constexpr uint64_t kBackMaxMs = 900;
constexpr float kMidOverLipM = 0.12f;   // a narrow top: the feet this far over it before the body goes in (what hangs on the pole is in the way)
constexpr float kMidDoneM = 0.06f;      // ... and this close to the middle = on it
inline float OverLip(const State& s) { return s.haveMid ? kMidOverLipM : kOverLipFeetM; }
inline float MidDist(const State& s, Vec3 p) { const float x = s.mid.x - p.x, z = s.mid.z - p.z; return std::sqrt(x * x + z * z); }
enum class Verdict { Continue, Done, Stall };
inline float PastLip(const State& s, Vec3 bodyCentre);
// Call after Start; feet = the body's place then.
inline void SetBack(State& s, Vec3 feet) { s.canBack = !s.haveMid; s.fromFeetY = feet.y; s.fromPast = PastLip(s, feet); }
inline void StartBack(State& s, uint64_t nowMs) { s.back = true; s.backMs = nowMs; s.overLip = false; }
inline bool BackDone(const State& s, Vec3 feet, uint64_t nowMs)
{
    return s.back && (feet.y <= s.fromFeetY + kBackNearM || nowMs - s.backMs >= kBackMaxMs);
}

inline void Start(State& s, Vec3 lip, Vec3 into, bool crouch, uint64_t nowMs)
{
    s = {};
    s.active = true;
    s.lip = lip;
    s.into = into; s.into.y = 0.0f;
    const float l = Length(s.into);
    if (l > 1e-4f) s.into = Mul(s.into, 1.0f / l);
    s.crouch = crouch;
    s.startMs = s.progressMs = nowMs;
}

// A narrow top: call after Start, before LiftSpeed.
inline void SetMid(State& s, Vec3 mid, Vec3 bodyCentre)
{
    s.haveMid = true;
    s.mid = mid;
    const float x = mid.x - bodyCentre.x, z = mid.z - bodyCentre.z;
    s.midFrom = std::sqrt(x * x + z * z);
}
// The body's signed horizontal distance past the lip line, along into (negative = still out from the wall).
inline float PastLip(const State& s, Vec3 bodyCentre)
{
    Vec3 past = Sub(bodyCentre, s.lip); past.y = 0.0f;
    return Dot(past, s.into);
}

// trace 20261129_1945: the path = up until the feet are over the lip, then in until the body centre is on the top; its length over
// kLiftDurationS, clamped kLiftMinMps..kLiftMaxMps. Call after Start (it reads s.lip / s.into).
inline float LiftSpeed(const State& s, Vec3 feet, Vec3 bodyCentre)
{
    float up = s.lip.y + OverLip(s) - feet.y;
    if (!(up > 0.0f)) up = 0.0f;
    float in = s.haveMid ? MidDist(s, bodyCentre) : kOnTopInM - PastLip(s, bodyCentre);
    if (!(in > 0.0f)) in = 0.0f;
    const float v = (up + in) / kLiftDurationS;
    if (!std::isfinite(v)) return kLiftMinMps;
    return v < kLiftMinMps ? kLiftMinMps : (v > kLiftMaxMps ? kLiftMaxMps : v);
}

// trace 20261129_1945: the motor's velocity this tick - straight up until the feet are over the lip, then along into. World m/s.
inline Vec3 LiftVelocity(const State& s, Vec3 feet)
{
    if (!s.active || !(s.speedMps > 0.0f) || !std::isfinite(s.speedMps)) return {};
    if (s.back) {
        if (PastLip(s, feet) > s.fromPast + kBackNearM) return Mul(s.into, -kBackMps);
        return { 0.0f, -kBackMps, 0.0f };
    }
    if (!s.overLip && feet.y < s.lip.y + OverLip(s)) return { 0.0f, s.speedMps, 0.0f };
    if (s.haveMid) {
        const float d = MidDist(s, feet);
        if (d < 0.01f) return {};
        const float v = d * 10.0f < s.speedMps ? d * 10.0f : s.speedMps;   // slower as it gets there
        return { (s.mid.x - feet.x) / d * v, 0.0f, (s.mid.z - feet.z) / d * v };
    }
    return Mul(s.into, s.speedMps);
}

// feet / bodyCentre = world. commanded = the motor was asked to move the body this tick (a stall only counts while it is).
inline Verdict Tick(State& s, Vec3 feet, Vec3 bodyCentre, bool commanded, uint64_t nowMs)
{
    if (!s.active) return Verdict::Continue;
    if (feet.y >= s.lip.y + OverLip(s)) s.overLip = true;
    const float in = s.haveMid ? s.midFrom - MidDist(s, bodyCentre) : PastLip(s, bodyCentre);
    if (s.overLip && (s.haveMid ? MidDist(s, bodyCentre) <= kMidDoneM : in >= kOnTopInM)) return Verdict::Done;
    if (nowMs - s.startMs >= kMaxLiftMs) return Verdict::Stall;   // trace 20261129_1945: the lift never crawls on
    const float rise = feet.y - s.lip.y;
    const float progress = rise + (in > 0.0f ? in : 0.0f);   // up, then in past the lip line
    if (!s.haveBaseline || progress >= s.progressM + kStallMinM) {
        s.haveBaseline = true;
        s.progressM = progress;
        s.progressMs = nowMs;
        return Verdict::Continue;
    }
    if (!commanded) { s.progressMs = nowMs; return Verdict::Continue; }   // the clock only runs while the motor is commanded
    return nowMs - s.progressMs >= kStallMs ? Verdict::Stall : Verdict::Continue;
}

}  // namespace climbup
}  // namespace climbing
}  // namespace dlvr
