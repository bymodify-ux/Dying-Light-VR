// doorhand_logic.h - WEAPONS DH1 (round 19): doors by the handle. Pure: no game, no clock. Unit-tested by src/tests/doorhand_logic_test.cpp.
// What the played logs say (tests 7 and 16): a door's leaf hangs from its own local origin (x = 0 is the hinge line, y up, z through the leaf), and
// its parts NAME the handle: 'bone_handle' on the animated doors, 'handleoffsetinside0' / 'handleoffsetoutside0' (y 1.19, x 0.89 .. 1.11 on a
// 1.10 m leaf, z +-0.138) on the others. A door without either: the free edge at 1.0 m.
#pragma once
#include <cmath>
#include <cstring>

namespace doorhand {

constexpr float kHandleM = 0.20f;       // the hand's reach round the handle
constexpr float kBoxM = 0.12f;          // elsewhere: the rule before DH1 (the door's box, 0.7 - 1.5 m up, 0.25 m off its middle)
constexpr float kBoxLowM = 0.7f, kBoxHighM = 1.5f, kBoxOffM = 0.25f;
constexpr float kStoryDoorM = 0.50f;    // SD1: a door into a scene has no handle part, and the game must be offering it already
constexpr unsigned long long kUseTapMs = 150;   // SD1: how long the game's use button is held for it (a player's own press: 110 - 120 ms)
constexpr float kSayM = 0.40f;          // a press this near to a door says why it did nothing
constexpr int   kStateClosed = 2, kStateLocked = 10, kActionOpen = 6;

inline bool IsHandlePart(const char* n) { return n && (std::strcmp(n, "bone_handle") == 0 || std::strncmp(n, "handleoffset", 12) == 0); }

// a rigid 3x4 (rows, translation in [3] [7] [11])
inline void ToWorld(const float M[12], const float l[3], float w[3])
{
    for (int r = 0; r < 3; ++r) { w[r] = M[4 * r] * l[0] + M[4 * r + 1] * l[1] + M[4 * r + 2] * l[2] + M[4 * r + 3]; }
}
inline void ToLocal(const float M[12], const float w[3], float l[3])
{
    const float d[3] = { w[0] - M[3], w[1] - M[7], w[2] - M[11] };
    for (int c = 0; c < 3; ++c) { l[c] = M[c] * d[0] + M[4 + c] * d[1] + M[8 + c] * d[2]; }
}
inline float Dist(const float a[3], const float b[3])
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// The leaf in its own frame. Only a door-sized one is used (a gate or a hatch keeps the box rule).
struct Leaf {
    float lo[3] = {}, hi[3] = {};
    bool Ok() const
    {
        const float w = hi[0] - lo[0], h = hi[1] - lo[1], t = hi[2] - lo[2];
        return w >= 0.5f && w <= 2.5f && h >= 1.2f && h <= 4.0f && t >= 0.0f && t <= 0.6f;
    }
    bool FreeAtHi() const { return std::fabs(hi[0]) >= std::fabs(lo[0]); }   // the hinge is at x = 0
};

// No handle part: 8 cm in from the free edge, 1.0 m up, in the middle of the leaf's thickness.
inline void EdgeHandle(const Leaf& f, float out[3])
{
    out[0] = f.FreeAtHi() ? f.hi[0] - 0.08f : f.lo[0] + 0.08f;
    out[1] = f.lo[1] + 1.0f;
    out[2] = 0.5f * (f.lo[2] + f.hi[2]);
}

// The rule before DH1 for a hand away from the handle.
inline bool BoxRule(float up, float offMiddle, float boxM) { return up >= kBoxLowM && up <= kBoxHighM && offMiddle >= kBoxOffM && boxM <= kBoxM; }

// ONE light tick when an open, empty hand comes to rest at a handle, once per approach. A hand passing by is too fast, or not there long enough.
struct Approach {
    static constexpr float kSlowMps = 0.6f, kAwayM = 0.30f;
    static constexpr unsigned long long kStayMs = 80;
    bool said = false;
    unsigned long long since = 0;
    // m = the hand's distance to the handle (< 0 = no usable door), open = empty and not gripping
    bool Step(float m, float mps, bool open, unsigned long long now)
    {
        if (m < 0.0f || m > kAwayM) { said = false; since = 0; return false; }
        if (!open) { said = true; since = 0; return false; }   // it has gripped there: it knows
        if (m > kHandleM || mps > kSlowMps) { since = 0; return false; }
        if (!since) { since = now; }
        if (said || now - since < kStayMs) { return false; }
        said = true;
        return true;
    }
};

// Whose is a press at a door. Asked twice per pad poll: early (before the loot query and the grabs, after the holsters: only the press's first
// poll may be taken there) and late (every other owner has been asked: any poll up to kLateMs after the press - a grip that closed just before the
// hand arrived, or that the limb query held back, still counts). A claimed press is the door's until the hand opens.
struct Press {
    static constexpr unsigned long long kLateMs = 250;   // = heavy::kLatePressMs
    bool down = false, open = false, claim = false;
    unsigned long long at = 0;
    bool Step(bool isDown, bool owned, bool candidate, bool early, unsigned long long now)   // true once: the door has it now
    {
        const bool edge = isDown && !down;
        if (early || edge) { down = isDown; }
        if (!isDown) { down = open = claim = false; return false; }
        if (edge) { open = true; at = now; }
        if (open && now - at > kLateMs) { open = false; }
        if (claim || !open || owned || !candidate || (early && !edge)) { return false; }
        claim = true;
        open = false;
        return true;
    }
};

// An open hand (or the held weapon's) that goes INTO a closed door at the handle's half opens it. The hand has to have been clear of the leaf
// on the player's own side first, so a hand that has just shut the door, or that lies on it, does not.
struct Push {
    static constexpr float kArmM = 0.15f, kTouchM = 0.08f, kThroughM = -0.30f, kMps = 0.8f;
    static constexpr unsigned long long kSpanMs = 25, kStaleMs = 150;
    bool armed = false;
    float gapWas = 0.0f, ownWas = 0.0f, mps = 0.0f;
    unsigned long long at = 0;
    // can = the door is shut and would open, the hand is free for it and at the handle's half; gap = the hand in front of the leaf's face on the
    // player's side (m, < 0 = in it); own = the hand's place along the same line from the player's HEAD (its own movement, not the walk)
    bool Step(bool can, float gap, float own, unsigned long long now)
    {
        if (!can || gap < kThroughM) { *this = Push{}; return false; }
        if (!at || now - at > kStaleMs) { at = now; gapWas = gap; ownWas = own; mps = 0.0f; }
        else if (now - at >= kSpanMs) { mps = (ownWas - own) * 1000.0f / static_cast<float>(now - at); at = now; gapWas = gap; ownWas = own; }
        if (gap >= kArmM) { armed = true; }
        if (!armed || gap > kTouchM || mps < kMps) { return false; }
        armed = false;
        return true;
    }
};

// Where a hand is on the leaf: at the handle's half, not above or below it.
inline bool HandleHalf(const Leaf& f, const float l[3])
{
    const float mid = 0.5f * (f.lo[0] + f.hi[0]);
    const bool x = f.FreeAtHi() ? l[0] >= mid && l[0] <= f.hi[0] + 0.03f : l[0] <= mid && l[0] >= f.lo[0] - 0.03f;
    return x && l[1] >= f.lo[1] + 0.3f && l[1] <= f.lo[1] + 2.0f && l[1] <= f.hi[1];
}
// The hand in front of the leaf's face on the side the head is on; false = the head is in the leaf's own plane (no side).
inline bool FaceGap(const Leaf& f, float headZ, float handZ, float* gap)
{
    if (headZ > f.hi[2] + 0.05f) { *gap = handZ - f.hi[2]; return true; }
    if (headZ < f.lo[2] - 0.05f) { *gap = f.lo[2] - handZ; return true; }
    return false;
}

enum class Why { None, HandFull, Carries, Busy, Climbs, TooFar, Owned, Swings, Again, Locked, Refused, Unread };
inline const char* Text(Why w)
{
    switch (w) {
        case Why::HandFull: return "the hand holds a weapon";
        case Why::Carries:  return "the hand carries something";
        case Why::Busy:     return "a lid, an item, a fuse or a switch is under the hand";
        case Why::Climbs:   return "the hand is climbing";
        case Why::TooFar:   return "too far from the handle, and not on the leaf's edge";
        case Why::Owned:    return "another owner has this press (a holster, loot, a grab, a weapon in the other hand)";
        case Why::Swings:   return "the door is still swinging";
        case Why::Again:    return "the same door was used a moment ago";
        case Why::Locked:   return "locked (state 10): the game's prompt has the lockpick";
        case Why::Refused:  return "the game refuses it (CanExecute 0)";
        case Why::Unread:   return "*** its action did not read ***";
        default:            return "none";
    }
}

// The hold on the handle is let go of (drawing only) once the door has taken it out of reach.
inline bool HoldOver(float headToHandle, float handToHandle) { return headToHandle > 0.95f || handToHandle > 0.45f; }

}  // namespace doorhand
