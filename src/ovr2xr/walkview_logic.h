// walkview_logic.h - walk_view_steady: the view does not ride the walk / strafe pose (pure, header-only; tests:
// tests/walkview_logic_test.cpp).
//
// Tester 2026-11-28: "When walking sideways the character changes pose and the view shifts a bit, which is uncomfortable in
// multiplayer, can we make it so that the view doesn't shift without disabling the pose and having it not look weird in
// multiplayer?". The game's camera base (the player camera's +4112, body-local - the frame turns with the look yaw only) follows the
// animated head; the strafe pose moves it. The pose is left alone (other players see it); only OUR view is moved back: while on foot
// and standing (not crouched, not climbing, no attack, not held by a zombie) the camera base is pulled to the one remembered while
// STANDING STILL. Standing still the two match, so the share can stay on through starts and stops without a jump. A gap over kMaxM
// is a deliberate animation (a slide, a landing roll the duck does not flag): the share lets go quickly instead of fighting it.
#pragma once

#include <cmath>

namespace dlvr { namespace walkview {

constexpr float              kStillMps   = 0.15f;  // the body origin slower than this (measured over >= 100 ms) ...
constexpr unsigned long long kStillMs    = 400;    // ... with the stick idle, this long = standing still: the reference refreshes
constexpr float              kMaxM       = 0.25f;  // a gap larger than this is a deliberate animation: let through
constexpr float              kEaseInS    = 0.25f;  // the share's ease in / out (s for 0 -> 1)
constexpr float              kEaseOutS   = 0.10f;

struct In {
    bool  enabled = false;
    bool  onFoot = false;     // the controller group is an on-foot one (or unknown with nothing else saying otherwise)
    bool  crouched = false;   // the game's duck > 0 (a B crouch, physical crouch, a slide the game flags)
    bool  busy = false;       // climbing (and its tail), a hand-climb hang / rigid view, an attack, held by a zombie
    bool  stickIdle = true;
    float base[3] = {};       // the game's camera base, body-local
    float origin[3] = {};     // the body origin, world (for the speed)
    unsigned long long now = 0;
};

struct State {
    bool  have = false;       // a standing reference exists
    float ref[3] = {};
    bool  havePos = false;
    float lastPos[3] = {};
    unsigned long long lastPosMs = 0, stillSinceMs = 0, lastMs = 0;
    bool  slow = false;
    float k = 0.0f;           // the share applied (0 = the game's base, 1 = the standing one)
};

struct Out {
    float shift[3] = {};      // body-local, added to the camera base (and the hand anchor)
    float gap[3] = {};        // ref - base (0 when there is no reference)
    float k = 0.0f;
    bool  eligible = false;   // enabled, on foot, not crouched, not busy
    bool  still = false;      // standing still (the reference refreshed this call)
    bool  tooFar = false;     // the gap is over kMaxM
};

inline Out Step(State& s, const In& in)
{
    Out o;
    // speed of the origin, sampled every >= 100 ms
    if (!s.havePos || in.now - s.lastPosMs >= 100) {
        if (s.havePos && in.now > s.lastPosMs) {
            const float dx = in.origin[0] - s.lastPos[0], dy = in.origin[1] - s.lastPos[1], dz = in.origin[2] - s.lastPos[2];
            const float dt = static_cast<float>(in.now - s.lastPosMs) / 1000.0f;
            s.slow = std::sqrt(dx * dx + dy * dy + dz * dz) / dt < kStillMps;
        }
        for (int i = 0; i < 3; ++i) { s.lastPos[i] = in.origin[i]; }
        s.lastPosMs = in.now;
        s.havePos = true;
    }
    if (s.slow && in.stickIdle) { if (!s.stillSinceMs) { s.stillSinceMs = in.now ? in.now : 1; } }
    else { s.stillSinceMs = 0; }
    o.eligible = in.enabled && in.onFoot && !in.crouched && !in.busy;
    o.still = o.eligible && s.stillSinceMs && in.now - s.stillSinceMs >= kStillMs;
    if (o.still) {
        for (int i = 0; i < 3; ++i) { s.ref[i] = in.base[i]; }
        s.have = true;
    }
    if (s.have) {
        for (int i = 0; i < 3; ++i) { o.gap[i] = s.ref[i] - in.base[i]; }
    }
    const float g = std::sqrt(o.gap[0] * o.gap[0] + o.gap[1] * o.gap[1] + o.gap[2] * o.gap[2]);
    o.tooFar = !(g <= kMaxM);
    const float target = (o.eligible && s.have && !o.tooFar) ? 1.0f : 0.0f;
    float dt = s.lastMs && in.now > s.lastMs ? static_cast<float>(in.now - s.lastMs) / 1000.0f : 0.0f;
    if (dt > 0.1f) { dt = 0.1f; }
    s.lastMs = in.now;
    if (!in.enabled) { s.k = 0.0f; }
    else if (s.k < target) { s.k += dt / kEaseInS; if (s.k > target) { s.k = target; } }
    else if (s.k > target) { s.k -= dt / kEaseOutS; if (s.k < target) { s.k = target; } }
    o.k = s.k;
    for (int i = 0; i < 3; ++i) { o.shift[i] = s.k * o.gap[i]; }
    return o;
}

}}  // namespace dlvr::walkview
