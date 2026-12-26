// propguard_logic.h - F1's pure rules (unit-tested: src/tests/propguard_logic_test.cpp).
//
// ANCHORED PROPS (Jay, test 40: the street's barrels with rebar through them rolled away from their spikes): a prop the level placed with a
// `Spikes` object inside it is part of the level. Inside = the spike's origin within the prop's ORIENTED box (its inverse world transform
// and local extents), a few cm of margin.
//
// THE LIFT GUARD (test 40: a white barrel beside leaning wood floated up): a running prop that gains height while it touches something and
// nobody touches it. "Gains" is energy, not only height: a drum rolling up a ramp or a pole tipping over an edge rises too, but pays for it
// with its speed. A prop that rises AND keeps its speed is being fed by something - that is the fault this catches.
#pragma once
#include <cmath>
#include <cstdint>

namespace propguard {

constexpr float kSpikeMarginM = 0.05f;
constexpr float kSameSpotM = 0.10f;     // a Spikes object met this near a level spot is that spot's rebar
constexpr float kLiftMps = 0.15f;        // rising faster than this ...
constexpr unsigned kLiftMs = 250;        // ... for this long
constexpr float kLiftTotalM = 0.30f;     // or this much in all
constexpr unsigned kTouchMs = 1000;      // a touch (ours, an actor's, a blast's) excuses a rise for this long
constexpr unsigned kContactMs = 300;     // "in contact" survives a gap this short (a jittering prop loses its contacts between steps)
constexpr float kFedShare = 0.6f;        // the share of g x rise that must be NEW energy
constexpr int kLiftsToRest = 3;
constexpr float kG = 9.81f;

// I: row-major 3x4 inverse world transform. Is the world point p inside the local box grown by margin (local units)?
inline bool InBox(const float I[12], const float mn[3], const float mx[3], const float p[3], float margin, float* outside = nullptr)
{
    float d2 = 0.0f;
    for (int r = 0; r < 3; ++r) {
        const float l = I[4 * r] * p[0] + I[4 * r + 1] * p[1] + I[4 * r + 2] * p[2] + I[4 * r + 3];
        if (!std::isfinite(l) || !(mx[r] > mn[r])) { if (outside) { *outside = 1e9f; } return false; }
        const float o = l < mn[r] ? mn[r] - l : (l > mx[r] ? l - mx[r] : 0.0f);
        d2 += o * o;
    }
    const float d = std::sqrt(d2);
    if (outside) { *outside = d; }
    return d <= margin;
}

// May this prop BECOME anchored now? Only one the level placed: still frozen and never seen running by us. (A barrel thrown onto a spike
// trap also has a spike inside its box - it stays loose.)
inline bool MayAnchor(bool frozen, bool everRan, bool weapon) { return frozen && !everRan && !weapon; }

// The game starts an anchored prop's physics again and again while something presses on it (test 41: a tire, every 60 ms, 1-6 cm each time).
// Stopping it each time is a visible shake: the kStartsToJoint-th start within a second of the one before is held by a joint instead.
constexpr unsigned kRestartGapMs = 1000;
constexpr int kStartsToJoint = 4;
struct Restarts { uint64_t last = 0; int n = 0; };
inline bool NeedsJoint(Restarts& r, uint64_t nowMs)   // call at each start; true = stop fighting, pin it
{
    r.n = r.last && nowMs - r.last < kRestartGapMs ? r.n + 1 : 1;
    r.last = nowMs;
    return r.n >= kStartsToJoint;
}

enum class Act { None, Hold, Rest };   // Hold = take out the upward speed, Rest = the third time: put it to rest

struct Sample {
    uint64_t ms = 0;
    float y = 0.0f, vy = 0.0f;      // the body's centre height and vertical speed
    float energy = 0.0f;            // kinetic energy per kg (m^2/s^2), linear + spin
    bool contact = false;
    bool touched = false;           // ours, an actor's or a blast's within kTouchMs, or a lift carries it
};
struct Lift {
    bool on = false;
    uint64_t t0 = 0, upMs = 0, contactMs = 0, lastMs = 0;
    float y0 = 0.0f, e0 = 0.0f;
    int times = 0;                  // triggers since the last touch
    float rose = 0.0f, secs = 0.0f; // of the last trigger
};
// Kinetic energy per kg: linear + a hoop-ish spin (k = 0.5) about radius r.
inline float Energy(const float v[3], const float w[3], float r)
{
    const float v2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], w2 = w[0] * w[0] + w[1] * w[1] + w[2] * w[2];
    return 0.5f * v2 + 0.25f * r * r * w2;
}
inline void Rebase(Lift& l, const Sample& s)
{
    l.on = true;
    l.t0 = s.ms;
    l.y0 = s.y;
    l.e0 = s.energy;
    l.upMs = 0;
}
inline Act Step(Lift& l, const Sample& s)
{
    if (!std::isfinite(s.y) || !std::isfinite(s.vy) || !std::isfinite(s.energy)) { l = Lift{}; return Act::None; }
    const bool gap = l.lastMs && s.ms - l.lastMs > 500;   // not sampled for a while: what happened meanwhile is unknown
    l.lastMs = s.ms;
    if (s.contact) { l.contactMs = s.ms; }
    if (s.touched) { l.times = 0; }
    const bool inContact = l.contactMs && s.ms - l.contactMs <= kContactMs;
    if (!l.on || gap || s.touched || !inContact || s.y <= l.y0) { Rebase(l, s); return Act::None; }
    if (s.vy > kLiftMps) { if (!l.upMs) { l.upMs = s.ms; } } else { l.upMs = 0; }
    const float rose = s.y - l.y0;
    const bool fast = l.upMs && s.ms - l.upMs >= kLiftMs;
    if (!fast && rose < kLiftTotalM) { return Act::None; }
    if (s.energy + kG * rose - l.e0 < kFedShare * kG * rose) { return Act::None; }   // it pays for the height with its speed
    l.rose = rose;
    l.secs = (s.ms - l.t0) / 1000.0f;
    ++l.times;
    Rebase(l, s);
    if (l.times >= kLiftsToRest) { l.times = 0; return Act::Rest; }
    return Act::Hold;
}

// What our own code did to a body lately (the [LIFT] line must prove or rule us out).
enum Wrote : unsigned {
    kRoll = 1u, kGrip = 2u, kBlow = 4u, kPress = 8u, kShove = 16u, kLightHold = 32u, kKick = 64u, kMass = 128u, kRollThrough = 256u, kLever = 512u,
    kBody = 1024u, kRide = 2048u,   // test 6 H2: the player's body walking into it (playerbody), a prop riding a zombie (impact) - shoves, told apart
};
constexpr int kWroteN = 12;
constexpr unsigned kTouches = kGrip | kBlow | kPress | kShove | kLightHold | kKick | kRollThrough | kLever | kBody | kRide;   // kRoll and kMass are suspects, not touches
// test 6 H2: what of these the player's hands, weapons, kicks and throws did - a pile is woken by these only (not by walking into it, not by a zombie)
constexpr unsigned kPlayersOwn = kTouches & ~(kBody | kRide);
inline const char* WroteName(int bit)
{
    static const char* const n[] = { "HeavyRoll", "a grip", "a blow", "a press", "a shove", "the light hold", "a kick", "SetMass", "roll-through", "a lever", "the player's body", "a ride on a zombie" };
    return bit >= 0 && bit < kWroteN ? n[bit] : "?";
}

}  // namespace propguard
