// uvlamp_logic.h - the UV lamp on the collarbone: whether a trigger pull near it takes it, and what L2 / R2 the game gets around a take. No engine.
#pragma once
#include <cmath>

namespace uvlamp {

// ---- how the lamp sits in the fist (UL4, 2026-12-21; UL3 had it crosswise) ----
// Read off Jay's five pictures of test 15 against the drawn palm in their .txt: the hand's holder has the FINGERS along +X, the BACK of the hand along
// +Z, and the thumb's side along +Y on the right hand, -Y on the left. UL3 leaned the lens toward +Z, out through the back of the hand: 90 degrees off
// the fingers at any angle. deg = how far the lens leans from the thumb's side (0, a knife) to the fingers (90, straight ahead).
constexpr float kTiltDeg = 55.0f;
inline void InFist(float m[12], bool left, float deg)   // a row-major 3x4 in the holder, the lens along its Z
{
    const float a = deg * 0.01745329f, c = left ? -std::cos(a) : std::cos(a), s = std::sin(a);
    const float t[12] = { -c, 0, s, 0,
                           s, 0, c, 0,
                           0, 1, 0, 0 };
    for (int k = 0; k < 12; ++k) { m[k] = t[k]; }
}
inline float AngleDeg(const float a[3], const float b[3])
{
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    const float l = std::sqrt((a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) * (b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
    if (!(l > 1e-6f)) { return -1.0f; }
    const float q = d / l;
    return std::acos(q < -1.0f ? -1.0f : q > 1.0f ? 1.0f : q) * 57.29578f;
}

// ---- the beam out of the lamp (UL3) ----
// What the game's beam function (+D1EDB0) hands out: where the light is, which way it shines, and the cone that burns: its tip 1 m behind, its start, its way.
struct Beam { float pos[3], dir[3], back[3], from[3], way[3]; };
constexpr float kLensM = 0.10f;      // from the mesh's middle (14 cm long) to just before the lens: the lamp is not in its own light
constexpr float kFarM = 2.0f;        // the game's own light is farther than this from the hand: not this player's
constexpr unsigned long long kPoseMs = 150;   // an older pose of the lamp is none
// W = the drawn lamp's world matrix, its lens along +Z (flip: -Z). false = no beam from it: the game's stays.
inline bool FromLamp(const float W[12], bool flip, Beam* b)
{
    const float s = flip ? -1.0f : 1.0f;
    const float d[3] = { W[2] * s, W[6] * s, W[10] * s }, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(l > 0.5f && l < 2.0f)) { return false; }
    for (int k = 0; k < 3; ++k) {
        b->dir[k] = b->way[k] = d[k] / l;
        b->pos[k] = b->from[k] = W[k * 4 + 3] + b->dir[k] * kLensM;
        b->back[k] = b->from[k] - b->dir[k];
        if (!std::isfinite(b->pos[k])) { return false; }
    }
    return true;
}
inline bool Near(const float a[3], const float b[3])
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z < kFarM * kFarM;   // NaN = no
}

// ---- the take (UL1b, 2026-12-19) ----
// 12:35:51.998: the left hand pulled the trigger beside the lamp and nothing happened; half a second and 2 cm of movement later 0.101 m took it (reach
// 0.11). So the LEFT hand has a ring of kForgiveM round the reach, in which anything else the hand could mean goes first. The right hand has none: its
// trigger is the punch.
constexpr float kForgiveM = 0.03f;
constexpr float kNearMissM = 0.25f;   // a pull this near that took nothing is logged

struct Pull {
    bool left = false;
    float lampM = -1.0f;              // the hand to the lamp, < 0 = not read
    float reachM = 0.11f;
    bool temple = false;              // the hand is at the temple: the trigger is the headlamp
    bool gripDown = false;            // it is gripping already (a shoulder weapon, a vest item)
    float slotM = -1.0f;              // the nearest vest slot, < 0 = none
    bool inSlot = false;              // ... and the hand is in it
    bool blocked = false, empty = true, busy = false, lampFree = true;
};
enum class Take { Yes, TooFar, Temple, Gripping, VestSlot, Menu, NotEmpty, Busy, OtherHand };

inline Take Decide(const Pull& p)
{
    if (!(p.lampM >= 0.0f) || p.lampM > p.reachM + (p.left ? kForgiveM : 0.0f)) { return Take::TooFar; }
    if (p.lampM > p.reachM) {
        if (p.temple) { return Take::Temple; }
        if (p.gripDown) { return Take::Gripping; }
        if (p.inSlot && p.slotM >= 0.0f && p.slotM < p.lampM) { return Take::VestSlot; }
    }
    return p.blocked ? Take::Menu : !p.empty ? Take::NotEmpty : p.busy ? Take::Busy : !p.lampFree ? Take::OtherHand : Take::Yes;
}
inline const char* Why(Take t)
{
    switch (t) {
    case Take::Yes: return "TAKEN";
    case Take::TooFar: return "not taken - out of reach";
    case Take::Temple: return "not taken - at the temple (the headlamp)";
    case Take::Gripping: return "not taken - the hand is gripping";
    case Take::VestSlot: return "not taken - a vest slot is nearer";
    case Take::Menu: return "not taken - blocked (an in-game menu)";
    case Take::NotEmpty: return "not taken - the hand holds a weapon / an item";
    case Take::Busy: return "not taken - the hand is busy with a vest item";
    default: return "not taken - the other hand holds the lamp";
    }
}

// ---- the pad: what L2 and R2 the game gets (VestPadL2Final, every poll) ----
// The trigger that took the lamp is L2 while it is pulled and the lamp is the quick item. After the let-go L2 is held off until it reads released.
// UL1d: and the bumper too while the lamp is STILL the quick item (0.4 - 0.6 s in every take of 2026-12-19): it would light a lamp nobody holds in
// place of the grapple. A bumper held through that becomes the grapple when the hook is back. At most kBackMs: a player without a hook keeps his L2.
constexpr unsigned long long kBackMs = 1000;
constexpr int kReleased = 30;
struct Pad { bool muteL2 = false, muteR2 = false; };
struct PadIn {
    bool wantR = false, wantL = false;   // the trigger holds the lamp
    bool lit = false;                    // the lamp is the quick item, in a hand
    bool menu = false;
    unsigned long long now = 0, letGoAt = 0;   // letGoAt 0 = none, or the hook is back
    int l2 = 0, r2 = 0;
};
struct PadOut { int l2, r2; bool waits; };   // waits: L2 was pulled and held off for the hook
inline PadOut PadStep(Pad& s, const PadIn& in)
{
    PadOut o{ in.l2, in.r2, false };
    if ((in.wantR || in.wantL) && !in.menu) {
        o.l2 = in.lit ? 255 : 0;
        if (in.wantR) { o.r2 = 0; s.muteR2 = true; }
        s.muteL2 = true;
        return o;
    }
    if (s.muteL2) { if (in.menu || in.l2 < kReleased) { s.muteL2 = false; } else { o.l2 = 0; } }
    if (s.muteR2) { if (in.menu || in.r2 < kReleased) { s.muteR2 = false; } else { o.r2 = 0; } }
    if (!in.menu && in.letGoAt && in.now - in.letGoAt < kBackMs && o.l2 >= kReleased) { o.l2 = 0; o.waits = true; }
    return o;
}

}  // namespace uvlamp
