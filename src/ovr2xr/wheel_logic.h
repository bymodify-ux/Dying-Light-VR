#pragma once
// VR selection wheels - the pure logic (spec docs/superpowers/specs/2026-10-27-vr-selection-wheels-design.md, plan Task 2).
// Header-only, no Windows headers: the holster / bownock polls drive it, wheel_logic_test.cpp tests it.
//
// THE GAME SIDE (INV-640, our gamedll): a wheel opens on its SHOW button, becomes visible after 0.2 s held, commits the picked slot
// on the show button's RELEASE; a release under 0.2 s with no pick = the game's "select next" (the tap). The stick cursor
// accumulates and a pick is sticky - centring never clears it - so a centre release is turned into "steer back to the slot the
// player already has" (D11, TargetSlot).
//
// HoldMachine (one press of a holster grip / the quiver's R2):
//   release before holdMs - leadMs           -> Tap        (the caller sends its own short pulse, as before)
//   holdMs - leadMs reached, still held      -> Lead       (the caller holds the show button from here, so the game's own 0.2 s
//                                                           visibility lands at holdMs)
//   release after Lead, before holdMs        -> TapByGame  (the button was down < leadMs: the game does "select next" itself)
//   holdMs reached, still held               -> Open       (the caller starts steering the game's cursor)
//   release while open                       -> Confirm    (the caller steers to TargetSlot, then lets the button go)
//   Abort() while the button is down         -> Cancel on the next Update; a still-held grip then needs a fresh press edge.
namespace dlvr::wheel {

enum class Slot { None, Up, Right, Down, Left };
enum class Out { Nothing, Tap, Lead, TapByGame, Open, Confirm, Cancel };

class HoldMachine {
public:
    Out Update(bool held, unsigned long long nowMs, unsigned holdMs, unsigned leadMs)
    {
        if (aborted_) {
            const bool wasDown = phase_ != Phase::Idle;
            phase_ = Phase::Idle;
            aborted_ = false;
            waitRelease_ = held;
            if (wasDown) { return Out::Cancel; }
        }
        if (waitRelease_) {
            if (!held) { waitRelease_ = false; }
            return Out::Nothing;
        }
        const unsigned lead = leadMs < holdMs ? holdMs - leadMs : 0;
        switch (phase_) {
        case Phase::Idle:
            if (held) {
                phase_ = Phase::Pressed;
                startMs_ = nowMs;
            }
            return Out::Nothing;
        case Phase::Pressed:
            if (!held) {
                phase_ = Phase::Idle;
                return Out::Tap;
            }
            if (nowMs - startMs_ >= lead) {
                phase_ = Phase::Lead;
                return Out::Lead;
            }
            return Out::Nothing;
        case Phase::Lead:
            if (!held) {
                phase_ = Phase::Idle;
                return Out::TapByGame;
            }
            if (nowMs - startMs_ >= holdMs) {
                phase_ = Phase::Open;
                return Out::Open;
            }
            return Out::Nothing;
        case Phase::Open:
            if (!held) {
                phase_ = Phase::Idle;
                return Out::Confirm;
            }
            return Out::Nothing;
        }
        return Out::Nothing;
    }
    // Menu, pose loss, a second wheel: close it. The next Update returns Cancel (if the button was down) and drops the button.
    void Abort() { aborted_ = true; }
    bool Open() const { return phase_ == Phase::Open; }
    bool ButtonDown() const { return phase_ == Phase::Lead || phase_ == Phase::Open; }
    unsigned long long HeldMs(unsigned long long nowMs) const { return phase_ == Phase::Idle ? 0 : nowMs - startMs_; }

private:
    enum class Phase { Idle, Pressed, Lead, Open };
    Phase phase_ = Phase::Idle;
    unsigned long long startMs_ = 0;
    bool aborted_ = false;
    bool waitRelease_ = false;
};

// The hand's slot from its offset to the body centre (metres, dx right, dy up). Inside centreM = None; else the larger of |dx|,
// |dy| picks the axis (spec C1). A new reading becomes Committed() after kPolls consecutive polls; a lost pose = None at once.
class SlotPicker {
public:
    static constexpr int kPolls = 3;
    Slot Update(bool poseOk, float dx, float dy, float centreM)
    {
        if (!poseOk) {
            committed_ = Slot::None;
            cand_ = Slot::None;
            n_ = 0;
            return committed_;
        }
        const float ax = dx < 0 ? -dx : dx;
        const float ay = dy < 0 ? -dy : dy;
        Slot s = Slot::None;
        if (ax * ax + ay * ay > centreM * centreM) {
            s = ax >= ay ? (dx >= 0 ? Slot::Right : Slot::Left) : (dy >= 0 ? Slot::Up : Slot::Down);
        }
        if (s == cand_) {
            if (n_ < kPolls) { ++n_; }
        } else {
            cand_ = s;
            n_ = 1;
        }
        if (n_ >= kPolls) { committed_ = cand_; }
        return committed_;
    }
    Slot Committed() const { return committed_; }
    void Reset()
    {
        committed_ = cand_ = Slot::None;
        n_ = 0;
    }

private:
    Slot committed_ = Slot::None;
    Slot cand_ = Slot::None;
    int n_ = 0;
};

// Full deflection toward a slot, in the game's own slot directions (our gamedll sub_180511DA0: 0 up, 1 right, 2 down, 3 left).
inline void StickFor(Slot s, float& x, float& y)
{
    x = 0.0f;
    y = 0.0f;
    switch (s) {
    case Slot::Up: y = 1.0f; break;
    case Slot::Right: x = 1.0f; break;
    case Slot::Down: y = -1.0f; break;
    case Slot::Left: x = -1.0f; break;
    case Slot::None: break;
    }
}

// D11: steer to the hand's slot; at the centre, to the player's CURRENT slot (the game's index 0..3, read from PlayerDI by the
// caller - spec 6a). An unreadable current slot -> None (feed nothing; a centre release then commits whatever the cursor holds).
inline Slot TargetSlot(Slot hand, int currentSlot)
{
    if (hand != Slot::None) { return hand; }
    switch (currentSlot) {
    case 0: return Slot::Up;
    case 1: return Slot::Right;
    case 2: return Slot::Down;
    case 3: return Slot::Left;
    default: return Slot::None;
    }
}

inline const char* SlotName(Slot s)
{
    switch (s) {
    case Slot::Up: return "Up";
    case Slot::Right: return "Right";
    case Slot::Down: return "Down";
    case Slot::Left: return "Left";
    case Slot::None: break;
    }
    return "None";
}

// THE FISTS BADGE (trace docs/traces/20261202_1545_fists_badge.md; Jay 2026-12-02: "1B" + "B" = a round badge under the game's weapon
// wheel; releasing on it = the game's fists). Geometry in the game's UI canvas units, so it scales with the wheel on every headset:
// the wheel's crop is 1000 x 520 units of the 1280 x 720 canvas, centred on the wheel (uipanel_logic.h WheelRect); the wheel layout
// (our Data0.pak hud.xui:125119, HudWeaponSelection) puts the wheel centre at canvas (640, 360) and the bottom slot's lower edge 186
// units below it. Render B (backups/20261202_stow_marker_renders): radius 28 (32 while pointed at), centre 62 below that edge.
// Offsets are on the wheel's plane from its centre: +x right, +y up (uipanel::WheelFrame / holster.cpp WheelHandPlane).
// TWO BADGES, layout 1 (trace docs/traces/20261202_1640_wheel_pointer_drop.md; Jay 2026-12-02 "1", renders
// backups/20261202_wheel_badges_pointer): FISTS on the left, DROP on the right, mirrored about the wheel's centre line, 70 units each side.
constexpr float kFistsCropUnits = 1000.0f;   // the crop's width in canvas units (WheelRect: c.w * 1000 / 1280 of the 1280 canvas)
constexpr float kFistsBadgeDy   = -248.0f;   // the badges' centre below the wheel centre: -(186 + 62)
constexpr float kBadgeDx        = 70.0f;     // each badge's centre from the wheel's centre line (fists -70, drop +70)
constexpr float kFistsBadgeR    = 28.0f;     // at rest
constexpr float kFistsBadgeRHot = 32.0f;     // pointed at (+15 %)
constexpr float kFistsBadgeHitR = 36.0f;     // the hit circle (a little wider than the drawn badge; the bottom slot ends at -186; 2 x 36 < 140)
constexpr float kPointerDotR    = 6.0f;      // the pointer's hit dot (canvas units)
enum Badge { kBadgeNone = 0, kBadgeFists = 1, kBadgeDrop = 2 };
inline float BadgeDx(int which) { return which == kBadgeFists ? -kBadgeDx : kBadgeDx; }

// Metres per canvas unit, from the drawn crop's extents (extent[0] left, [1] right, in metres from the wheel centre). <= 0 = unusable.
inline float FistsBadgeUnit(const float extent[4])
{
    const float w = extent[1] - extent[0];
    return (w > 0.0f && w < 100.0f) ? w / kFistsCropUnits : 0.0f;   // NaN fails both tests
}

// The pointer's point on the wheel's plane (dx right, dy up, metres from the wheel centre): on which badge? kBadgeNone / kBadgeFists /
// kBadgeDrop. NaN -> none.
inline int BadgeAt(const float extent[4], float dx, float dy)
{
    const float u = FistsBadgeUnit(extent);
    if (!(u > 0.0f)) { return kBadgeNone; }
    for (int b = kBadgeFists; b <= kBadgeDrop; ++b) {
        const float x = dx / u - BadgeDx(b), y = dy / u - kFistsBadgeDy;
        if (x * x + y * y <= kFistsBadgeHitR * kFistsBadgeHitR) { return b; }
    }
    return kBadgeNone;
}

// THE POINTER (trace 20261202_1640): a ray (origin o, unit direction d) against the wheel's plane (centre c, unit right / up / normal
// toward the viewer). 1 = hit in front of the origin: *dx / *dy on the plane from the centre (metres), *t the distance along the ray;
// 0 = parallel / behind / non-finite. Used for the pick (holster.cpp) AND the drawn beam (overlay.cpp), so they cannot disagree.
inline int WheelRayHit(const float o[3], const float d[3], const float c[3], const float right[3], const float up[3],
                       const float normal[3], float* dx, float* dy, float* t)
{
    const float dn = d[0] * normal[0] + d[1] * normal[1] + d[2] * normal[2];   // < 0: toward the panel (its normal faces the viewer)
    if (!(dn < -1e-4f)) { return 0; }
    const float tt = ((c[0] - o[0]) * normal[0] + (c[1] - o[1]) * normal[1] + (c[2] - o[2]) * normal[2]) / dn;
    if (!(tt > 0.0f)) { return 0; }
    float q[3];
    for (int i = 0; i < 3; ++i) { q[i] = o[i] + tt * d[i] - c[i]; }
    *dx = q[0] * right[0] + q[1] * right[1] + q[2] * right[2];
    *dy = q[0] * up[0] + q[1] * up[1] + q[2] * up[2];
    *t = tt;
    return (*dx == *dx && *dy == *dy) ? 1 : 0;
}

}  // namespace dlvr::wheel
