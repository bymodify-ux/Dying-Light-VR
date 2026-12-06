// The grappling hook as a ROPE you swing on, + the throw wait (grapple_rope_swing; design
// docs/superpowers/specs/2026-12-02-grapple-rope-swing-design.md; trace docs/traces/20261202_1330_grapple_rope_swing.md).
// Ported from the leoamaro01 fork's grapplerope_logic.h (PR #45 head 6e52cdb, its P7 / design §8.21), trimmed to Jay's decisions
// (2026-12-02): the triggers are NOT swapped (LT = the game's throw and the hold, RT = the pull while a rope holds), always hold mode,
// one switch with the pull speed and the wait compiled in. Pure decisions, no game reads: grapplerope.cpp feeds them the feet, the
// walk's own "in the air" flag and the triggers, and sends the velocity they return to the walk.
// Tests: tests/grapplerope_logic_test.cpp.
//
// The model: the hook is a fixed anchor; the rope runs from it to the hands (the feet + kHandUpM). The body keeps its own velocity
// (gravity integrated here while the walk says it is in the air). Each update:
//   - RT (the pull) pushes the body toward the anchor - an ACCELERATION along the rope, never a set velocity: the speed across the
//     rope (the swing) is untouched, and the pull stops adding once the body closes in at kPullMps;
//   - a rope shorter than its length is slack: the length is taken in to the distance (never below kMinLenM);
//   - a taut rope removes the body's speed AWAY from the anchor (an inelastic rope) and pulls a body found past the length back
//     at kStretchK per second of the excess.
// Nothing here starts or ends the rope by itself except RopeEndCheck's verdict, which the glue acts on.
#pragma once

#include <cmath>

namespace dlvr {
namespace grapplerope {

constexpr float kGravity  = 9.81f;
constexpr float kHandUpM  = 1.3f;     // where the rope meets the body: about the hands' height above the feet
constexpr float kMinLenM  = 1.0f;     // the reel never takes the rope shorter than this
constexpr float kStretchK = 6.0f;     // 1/s: a body past the rope's length is pulled back at (excess x this)
constexpr float kMaxMps   = 40.0f;    // the body's speed on the rope is capped here (a safety net, not a feel)
constexpr float kPullRampS = 0.4f;    // the pull reaches its full closing speed in about this long
constexpr float kArriveM  = 1.2f;     // the hands this close to the hook: the rope lets go (the body is there)
constexpr unsigned long long kMaxMs = 120000;   // a safety net: no rope lasts longer (not used in hold mode - the trigger ends it)
constexpr float kMaxDtS   = 0.1f;     // a longer gap between walk calls (a hitch) integrates as this much
// Jay 2026-12-02 "We'll make it a switch for now": the fork's tuned values, compiled in.
constexpr float kPullMps  = 7.59f;    // RT's pull: the closing speed it adds up to (the fork's grapple_pull_mps 1.1 value)
constexpr unsigned kFireHoldMs = 500; // the throw wait (the fork's grapple_fire_hold_ms default)
constexpr float kHoldOff  = 0.3f;     // LT held at or above this = on the rope (the game threw at past half); under = let go
constexpr float kPullOn   = 0.5f;     // RT at or above this = pulling
// trace 20261202_1420 (RUN GR1 fixes):
constexpr float kFloorM   = 0.15f;    // a floor hit within this below the feet = grounded (the down-ray; Jay: "Down-ray")
constexpr float kYankMps  = 1.5f;     // the right hand closing on the head this fast with RT held = hand the rope back to the game's
                                      // pull (Jay: "Right (RT hand)"); climbing's verified flick minimum (climbing_logic.h:60), a tuning value
constexpr float kGameLimitS = 3.0f;   // the game's pull limit for a human when it could not be read (INV-273: +D7A320 case 3)

struct Rope {
    bool               on = false;
    float              anchor[3] = {};   // the hook (world)
    float              len = 0.0f;       // the rope's length now (m)
    float              len0 = 0.0f;      // ...when it caught (for the log)
    float              v[3] = {};        // the body's velocity (world, m/s)
    unsigned long long t0 = 0;
    bool               sawAir = false;   // the walk said "in the air" at least once on this rope
    int                wallCalls = 0;    // calls in a row the body moved far less than it was sent sideways (a wall)
    int                vertCalls = 0;    // ... vertically (VertCheck)
    float              acrossCap = -1.0f;// the across-the-rope speed when this RT press began (-1 = not pulling) - trace 20261202_1435
};

inline float Len3(const float a[3]) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// The rope's end on the body.
inline void HandPoint(const float feet[3], float p[3])
{
    p[0] = feet[0];
    p[1] = feet[1] + kHandUpM;
    p[2] = feet[2];
}

// The hook caught: the rope's length is the distance at that moment, the body keeps the velocity it had (v0, measured).
inline void StartRope(Rope& r, const float anchor[3], const float feet[3], const float v0[3], unsigned long long nowMs)
{
    r = Rope{};
    r.on = true;
    for (int i = 0; i < 3; ++i) {
        r.anchor[i] = anchor[i];
        r.v[i] = std::isfinite(v0[i]) ? v0[i] : 0.0f;
    }
    float p[3];
    HandPoint(feet, p);
    const float d[3] = { p[0] - anchor[0], p[1] - anchor[1], p[2] - anchor[2] };
    r.len = Len3(d);
    if (r.len < kMinLenM) { r.len = kMinLenM; }
    r.len0 = r.len;
    r.t0 = nowMs;
}

struct StepOut {
    float v[3] = {};      // the velocity to send (world, m/s)
    float dist = 0.0f;    // hands to hook
    bool  taut = false;   // the rope is at its length
    float closing = 0.0f; // the body's speed toward the hook after the step (m/s; negative = moving away)
    bool  pulled = false; // the pull added speed this step
    float across = 0.0f;  // the speed across the rope after the step, against this step's rope direction (trace 20261202_1435)
};

// One walk call. dt = the real time since the last call (s); grounded = the walk says the body is on the ground (no gravity, no
// downward speed kept); pullMps > 0 = RT pulls, toward this closing speed.
inline StepOut RopeStep(Rope& r, const float feet[3], float dt, bool grounded, float pullMps)
{
    StepOut o;
    if (!(dt >= 0.0f)) { dt = 0.0f; }
    if (dt > kMaxDtS) { dt = kMaxDtS; }
    if (grounded) {
        if (r.v[1] < 0.0f) { r.v[1] = 0.0f; }
    } else {
        r.sawAir = true;
        r.v[1] -= kGravity * dt;
    }
    float p[3];
    HandPoint(feet, p);
    float n[3] = { p[0] - r.anchor[0], p[1] - r.anchor[1], p[2] - r.anchor[2] };   // anchor -> hands
    const float dist = Len3(n);
    if (dist > 1e-4f) {
        for (int i = 0; i < 3; ++i) { n[i] /= dist; }
    } else {
        n[0] = 0.0f; n[1] = -1.0f; n[2] = 0.0f;
    }
    if (pullMps > 0.0f) {
        const float away = r.v[0] * n[0] + r.v[1] * n[1] + r.v[2] * n[2];   // + = away from the hook
        const float room = away + pullMps;                                   // how far below the closing cap the body is
        if (room > 0.0f) {
            float dv = pullMps / kPullRampS * dt;
            if (dv > room) { dv = room; }
            for (int i = 0; i < 3; ++i) { r.v[i] -= n[i] * dv; }
            o.pulled = dv > 0.0f;
        }
        // trace 20261202_1435 (replaces 20261202_1420's fade - GR2: it ate the swing, Jay: "Keep it, no spin-up"): while pulling, the
        // across-the-rope part (any plane) is capped at what it was on the first pulling step of this press - kept, never grown as the
        // rope shortens (the spin-up that can wrap the body around a hook)
        const float along = r.v[0] * n[0] + r.v[1] * n[1] + r.v[2] * n[2];
        float across[3];
        for (int i = 0; i < 3; ++i) { across[i] = r.v[i] - along * n[i]; }
        const float a = Len3(across);
        if (r.acrossCap < 0.0f) { r.acrossCap = a; }
        if (a > r.acrossCap && a > 1e-6f) {
            const float k = r.acrossCap / a;
            for (int i = 0; i < 3; ++i) { r.v[i] = along * n[i] + across[i] * k; }
        }
    } else {
        r.acrossCap = -1.0f;   // RT up: the next press captures afresh
    }
    if (dist < r.len) { r.len = dist > kMinLenM ? dist : kMinLenM; }   // slack: the reel takes it in
    o.taut = dist >= r.len - 1e-3f;
    if (o.taut) {   // at its length (not only past it): moving outward now would stretch it on this step
        const float away = r.v[0] * n[0] + r.v[1] * n[1] + r.v[2] * n[2];
        if (away > 0.0f) { for (int i = 0; i < 3; ++i) { r.v[i] -= n[i] * away; } }
    }
    if (dist > r.len) {
        const float back = (dist - r.len) * kStretchK;
        for (int i = 0; i < 3; ++i) { r.v[i] -= n[i] * back; }
    }
    const float s = Len3(r.v);
    if (s > kMaxMps) { for (int i = 0; i < 3; ++i) { r.v[i] *= kMaxMps / s; } }
    for (int i = 0; i < 3; ++i) { o.v[i] = r.v[i]; }
    o.dist = dist;
    o.closing = -(r.v[0] * n[0] + r.v[1] * n[1] + r.v[2] * n[2]);
    {
        const float al = -o.closing;
        const float ac[3] = { r.v[0] - al * n[0], r.v[1] - al * n[1], r.v[2] - al * n[2] };
        o.across = Len3(ac);
    }
    return o;
}

// A WALL: the walk moves the body at what it is sent unless something stops it. When the body moved far less sideways than it was
// sent (under half, at more than 1 m/s sent) on kWallCalls calls in a row, the rope's sideways velocity becomes what the body really
// did. sentH / measH = (x, z) m/s. True = the rope's velocity was changed.
constexpr int kWallCalls = 3;
inline bool WallCheck(Rope& r, const float sentH[2], const float measH[2])
{
    const float sl = std::sqrt(sentH[0] * sentH[0] + sentH[1] * sentH[1]);
    const float ml = std::sqrt(measH[0] * measH[0] + measH[1] * measH[1]);
    if (!(sl > 1.0f) || !(ml < 0.5f * sl)) { r.wallCalls = 0; return false; }
    if (++r.wallCalls < kWallCalls) { return false; }
    r.v[0] = measH[0];
    r.v[2] = measH[1];
    r.wallCalls = 0;
    return true;
}

// trace 20261202_1420 (RUN GR1 rope #3: our vy wound up to 40 m/s while the feet measured ~0 - blocked): the same rule as WallCheck,
// vertical - when the body moved under half the vertical speed sent (|sent| > 1 m/s) on kWallCalls calls in a row, the rope's vertical
// speed becomes what the body did. Uses its own counter (r.vertCalls). True = changed.
inline bool VertCheck(Rope& r, float sentVy, float measVy)
{
    const float sl = std::fabs(sentVy);
    const bool blocked = sl > 1.0f && (measVy * sentVy < 0.0f || std::fabs(measVy) < 0.5f * sl);
    if (!blocked) { r.vertCalls = 0; return false; }
    if (++r.vertCalls < kWallCalls) { return false; }
    r.v[1] = measVy;
    r.vertCalls = 0;
    return true;
}

// trace 20261202_1420 (Jay: "holding RT and yanking your hand" -> "Right (RT hand)"): hand the rope back to the game's own pull.
// rt = the right trigger; closingMps = how fast the right hand closes on the head (m/s, + = toward it).
inline bool YankBack(float rt, float closingMps)
{
    return rt >= kPullOn && closingMps >= kYankMps;
}

// Jay 2026-12-05 "A." (trace 20261205_1300): with infinite grapple range a long hook can fly for seconds and catch after LT was
// released - the swing would let go at once. Then (and only on the catch's first call) the rope goes into the game's own pull instead.
inline bool AutoPullOnCatch(bool cheatRange, bool firstCall, bool ltHeld)
{
    return cheatRange && firstCall && !ltHeld;
}

// The game's pull limit to give back at the hand-back: its full time from now (the time in the pull + the limit it had).
inline float HandBackLimit(float timeInPull, float gameLimit)
{
    const float lim = gameLimit > 0.0f && gameLimit < 1000.0f ? gameLimit : kGameLimitS;
    return (timeInPull >= 0.0f && timeInPull < 1.0e5f ? timeInPull : 0.0f) + lim;
}

enum RopeEnd : int { kReNone = 0, kReJump, kReLanded, kReArrived, kReTimeout, kReReleased, kReGameEnded, kReCount };

// Whether the rope lets go this call. jumpEdge = the jump button was pressed this call; grounded as in RopeStep; dist = hands to
// hook. holdMode (always true from the glue - Jay "Hold to swing"): LT IS the rope - it lets go when LT is released (holdHeld false),
// when the hands reach the hook, or when the game's rope left its pull first (gameHolds false, the net) - nothing else: no jump,
// landing or time out. The non-hold rules are the fork's, kept for its tests, never used by the glue.
inline int RopeEndCheck(const Rope& r, bool jumpEdge, bool grounded, float dist, unsigned long long nowMs, bool holdMode = false,
                        bool holdHeld = true, bool gameHolds = true)
{
    if (!r.on) { return kReNone; }
    if (holdMode && !holdHeld) { return kReReleased; }
    if (!gameHolds) { return kReGameEnded; }
    if (holdMode) { return dist <= kArriveM ? kReArrived : kReNone; }
    if (jumpEdge) { return kReJump; }
    if (grounded && r.sawAir) { return kReLanded; }
    if (dist <= kArriveM) { return kReArrived; }
    if (nowMs - r.t0 > kMaxMs) { return kReTimeout; }
    return kReNone;
}

// Whether the game's pull is kept from taking its end block (gamedll +D79AD1, grapplerope.cpp kEndJccRva) - the exit it takes on
// reaching the hook, on a contact against the pull, and on its time limit (ENGINE_ARCHITECTURE: gr4 / gr27 +D78C80). Only while a
// hold-mode rope holds and the game's rope is in its pull.
inline bool KeepGameRopeOn(bool holdMode, bool ropeOn, int gameState)
{
    return holdMode && ropeOn && gameState == 3;
}

// Whether the rope's own look interface is offered to the look selector (grapplerope.cpp RopeLookHook). featureOn = our swing holds
// the rope; localRope = the local player's rope controller. Jay 2026-12-02 (view): "Go ahead" - the rope does not take the look.
inline bool RopeTakesLook(bool featureOn, bool localRope)
{
    return !(featureOn && localRope);
}

// The velocity handed on when the rope lets go. Normally the rope's own. When the game's rope ended first the body was no longer
// following ours, so what the feet really did is handed on instead.
inline void LetGoVelocity(int end, const float ropeV[3], const float measV[3], bool haveMeas, float out[3])
{
    const bool meas = end == kReGameEnded && haveMeas;
    for (int i = 0; i < 3; ++i) { out[i] = meas ? measV[i] : ropeV[i]; }
}

// After letting go the game's rope controller keeps the player for an update or more. Until the walk is MoveController's again (at
// most kFreeMaxMs), the body flies free on the rope's last velocity: gravity in the air, no rope.
constexpr unsigned long long kFreeMaxMs = 600;
inline void FreeStep(Rope& r, float dt, bool grounded)
{
    if (!(dt >= 0.0f)) { dt = 0.0f; }
    if (dt > kMaxDtS) { dt = kMaxDtS; }
    if (grounded) {
        if (r.v[1] < 0.0f) { r.v[1] = 0.0f; }
    } else {
        r.v[1] -= kGravity * dt;
    }
}

// The pull this call: RT past the threshold with a pull speed set. 0 = no pull.
inline float PullMps(bool pullOn, float trigger, float pullMps, float threshold = kPullOn)
{
    return pullOn && trigger >= threshold && pullMps > 0.0f ? pullMps : 0.0f;
}

// Jay 2026-12-02 ("we'll have the RT for the pull"): while a rope holds, RT is the pull and must not also reach the game (no attack
// mid-swing). Outside a rope RT is the game's as always.
inline bool WithholdRT(bool ropeOn)
{
    return ropeOn;
}

// The rope is ours only on a pull with no character on the hook (an enemy hooked = the game's own pull, which hits it on arrival -
// gr4 +D78C80 :617-661) and with the feature on.
inline bool RopeIsOurs(bool ropeSwingOn, bool hookOnCharacter)
{
    return ropeSwingOn && !hookOnCharacter;
}

// Every gate for taking a rope (Jay 2026-12-02, co-op: single-player only - climbing's gate). featureOn = grapple_rope_swing; local =
// the walk call's player is the local player; coopPeers = CoopNetPeers' count; climbHolds = our climbing holds the player.
inline bool RopeAllowed(bool featureOn, bool local, int coopPeers, bool climbHolds)
{
    return featureOn && local && coopPeers == 0 && !climbHolds;
}

// THE THROW WAIT. The game throws on the press of its L2 and only when the rope controller holds a usable target at that moment: a
// press with nothing to hook does nothing. So a press with no target is kept from the game (its L2 reads 0) while LT is held, and
// handed to it - a fresh press - the moment a target appears; after holdMs with none it is handed on anyway (the game's own miss).
enum FireEvent { kFeNone, kFeWaiting, kFeFired, kFeTimedOut, kFeReleased, kFeDropped };
struct FireBuf {
    int                st = 0;      // 0 idle, 1 waiting for a target, 2 passing (the press is the game's until released)
    unsigned long long t0 = 0;      // the press that is waiting (ms)
};
struct FireOut {
    bool               withhold = false;   // the game's L2 reads 0 this poll
    int                event = kFeNone;    // what changed (log)
    unsigned long long waitedMs = 0;       // with kFeFired / kFeTimedOut / kFeReleased / kFeDropped: how long the press waited
};
// eligible = the hook is the selected item, no rope holds, the target is readable; holdMs 0 = off (every press passes at once).
inline FireOut FireBufferStep(FireBuf& b, bool eligible, bool pressed, bool target, unsigned long long nowMs, unsigned holdMs)
{
    FireOut o;
    const unsigned long long waited = b.st == 1 && nowMs > b.t0 ? nowMs - b.t0 : 0;
    if (b.st == 1) {
        if (!pressed) {
            b.st = 0;
            o.event = kFeReleased;
        } else if (!eligible || holdMs == 0) {
            b.st = 2;
            o.event = kFeDropped;
        } else if (target) {
            b.st = 2;
            o.event = kFeFired;
        } else if (waited >= holdMs) {
            b.st = 2;
            o.event = kFeTimedOut;
        } else {
            o.withhold = true;
        }
        o.waitedMs = waited;
        return o;
    }
    if (!pressed) {
        b.st = 0;
        return o;
    }
    if (b.st == 0) {   // a new press
        if (eligible && holdMs > 0 && !target) {
            b.st = 1;
            b.t0 = nowMs;
            o.withhold = true;
            o.event = kFeWaiting;
        } else {
            b.st = 2;
        }
    }
    return o;
}
// A pad trigger byte at or above this is a press (low: the game must not see a press begin before it is held back).
constexpr unsigned char kFirePressByte = 8;

}  // namespace grapplerope
}  // namespace dlvr
