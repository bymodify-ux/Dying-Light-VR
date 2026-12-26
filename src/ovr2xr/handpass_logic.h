// handpass_logic.h - a weapon from hand to hand, and the hold of a hand that keeps what it held (M3 + M4, 2026-12-16).
// Pure: no game, no clock. Unit-tested by src/tests/handpass_logic_test.cpp. mtx34 = 3x4 row-major, basis in the columns.
#pragma once
#include <cmath>
#include "heavyprop_logic.h"   // PressNow

namespace handpass {

constexpr float kZoneM = 0.20f, kZoneFastM = 0.30f;      // the empty hand to the weapon's line: still .. the hands moving past each other
constexpr float kZoneFrom = 0.5f, kZoneTo = 2.5f;        // m/s between the hands
constexpr float kOnItM = 0.12f;                          // a hand that close to the line has its hand on the weapon
constexpr float kGripM = 0.10f;                          // this near the trigger grip / main grip = that grip
constexpr float kGripZoneM = 0.16f;                      // the empty hand takes the free grip from here at least
constexpr float kPullOffM = 0.14f;                       // a pulling hand this far off the weapon takes it along
constexpr unsigned long long kLetGoMs = 500;             // a weapon just let go can still be taken
constexpr float kGripKeptGunM = 0.24f;                   // HP2: and the trigger grip of a gun the other hand keeps: it hangs off that hand's line
constexpr unsigned long long kKeepMs = 1200;             // after a hand-over the other hand's closed grip counts as a new press (its model comes up to 0.3 s later)
constexpr float kStaysM = 0.25f, kStaysOffM = 0.35f;     // HP2: and it takes the foregrip from here / this far off a left gun's bore: the gun has just turned in the other hand

inline float Zone(float relMps)
{
    const float t = (relMps - kZoneFrom) / (kZoneTo - kZoneFrom);
    return kZoneM + (kZoneFastM - kZoneM) * (!(t > 0.0f) ? 0.0f : t > 1.0f ? 1.0f : t);
}

constexpr unsigned long long kGuns = 0x2501FC0000ull;
inline bool Gun(int type) { return type >= 0 && type <= 37 && ((kGuns >> type) & 1ull); }
inline bool Melee(int type) { return type >= 11 && type <= 17; }
inline bool Passes(int type) { return Gun(type) || Melee(type); }        // never the bow, a tool or a throwable
inline bool TwoHanded(int type) { return (type >= 15 && type <= 17) || (Gun(type) && type != 18); }

enum class Press { None, Take, OnIt };   // Take = it changes hands now; OnIt = the hand is on it and has it when the other lets go

// The empty hand's press. line / grip = its distance to the weapon's line and to its free main grip; kept = the holding hand has it
// elsewhere than at the main grip; slides = the grab-anywhere slide takes this press (a melee weapon's body under the hand).
inline Press Decide(int type, bool kept, bool slides, float line, float grip, float zone)
{
    if (!Passes(type)) { return Press::None; }
    const float reach = Gun(type) ? kGripKeptGunM : kGripZoneM;
    if (kept && grip <= (zone > reach ? zone : reach)) { return Press::Take; }             // M6: the magnet's reach (picture 37)
    if (kept || TwoHanded(type)) { return line <= kOnItM ? Press::OnIt : Press::None; }   // two hands hold it: nothing is torn away
    if (slides) { return Press::OnIt; }
    return line <= zone ? Press::Take : Press::None;
}

// HP1 (test 15): the loot query holds nearly every fresh grip for one or two polls. A squeeze is judged at the first poll it is free, up to
// heavy::kLatePressMs after it began, with where the hand is then - or, moved off meanwhile, where it was during that wait. Each squeeze ends once.
enum class SqueezeEnd { None, Free, Owned, Opened };   // Owned = another layer kept it; Opened = let go while it was still owned
struct Squeeze { heavy::LatePress press; bool open = false; int best = 0; };
inline SqueezeEnd SqueezeStep(Squeeze& s, bool down, bool owned, int cand, unsigned long long now, int* took)
{
    if (down && !s.press.down) { s.open = true; s.best = 0; }
    if (s.open && down && cand) { s.best = cand; }
    const bool free_ = heavy::PressNow(s.press, down, owned, now);
    if (!s.open) { return SqueezeEnd::None; }
    if (free_) { s.open = false; *took = s.best; return SqueezeEnd::Free; }
    if (!down) { s.open = false; return SqueezeEnd::Opened; }
    if (!s.press.open) { s.open = false; return SqueezeEnd::Owned; }
    return SqueezeEnd::None;
}

inline float SegDist(const float p[3], const float a[3], const float b[3])
{
    float ab[3], l2 = 0.0f, t = 0.0f, d = 0.0f;
    for (int k = 0; k < 3; ++k) { ab[k] = b[k] - a[k]; l2 += ab[k] * ab[k]; t += (p[k] - a[k]) * ab[k]; }
    t = l2 > 1e-8f ? t / l2 : 0.0f;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    for (int k = 0; k < 3; ++k) { const float x = a[k] + ab[k] * t - p[k]; d += x * x; }
    return std::sqrt(d);
}

inline bool Ortho(const float m[12], float out[12])
{
    for (int c = 0; c < 3; ++c) {
        const float l = std::sqrt(m[c] * m[c] + m[4 + c] * m[4 + c] + m[8 + c] * m[8 + c]);
        if (!(l > 1e-4f) || !std::isfinite(l)) { return false; }
        for (int r = 0; r < 3; ++r) { out[4 * r + c] = m[4 * r + c] / l; }
    }
    for (int r = 0; r < 3; ++r) { out[4 * r + 3] = m[4 * r + 3]; if (!std::isfinite(m[4 * r + 3])) { return false; } }
    return true;
}
inline void Mul(const float a[12], const float b[12], float out[12])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[4 * r + c] = a[4 * r] * b[c] + a[4 * r + 1] * b[4 + c] + a[4 * r + 2] * b[8 + c] + (c == 3 ? a[4 * r + 3] : 0.0f);
        }
    }
}
// HP3: an empty hand on the other hand's weapon (weapon = its distance to it, < 0 = not on it) and at a chest / belt / vest slot too: the slot takes the
// press only when the hand is clearly nearer to it.
constexpr float kSlotNearerM = 0.04f;
inline bool KeepsPress(float weapon, float slot) { return weapon >= 0.0f && !(slot >= 0.0f && slot + kSlotNearerM < weapon); }

// HP2: is the hand that stays on it still at the foregrip? again = its closed grip counts as a press, off = to the foregrip (< 0 = not measured)
inline bool Stays(bool inZone, bool again, float off) { return inZone || (again && off >= 0.0f && off <= kStaysM); }

// The weapon in the hand's frame: rel = hand^-1 x weapon (both without scale). Place: hand x rel.
inline bool Keep(const float hand[12], const float weapon[12], float rel[12])
{
    float h[12], w[12];
    if (!Ortho(hand, h) || !Ortho(weapon, w)) { return false; }
    float inv[12];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { inv[4 * r + c] = h[4 * c + r]; }
        inv[4 * r + 3] = -(h[r] * h[3] + h[4 + r] * h[7] + h[8 + r] * h[11]);
    }
    Mul(inv, w, rel);
    return true;
}
inline bool Place(const float hand[12], const float rel[12], float weapon[12])
{
    float h[12];
    if (!Ortho(hand, h)) { return false; }
    Mul(h, rel, weapon);
    return true;
}

// HP4: at the let-go the other hand keeps the weapon where it holds it - a one-handed one only when that is clearly up its body, else at its main grip.
constexpr float kBodyHoldM = 0.25f;
inline bool KeepsBody(int type, float fromGrip) { return fromGrip > (TwoHanded(type) ? kGripM : kBodyHoldM) && fromGrip < 1.5f; }

// HP4: a weapon that comes to a hand's main grip gets there in kEaseS, from where it was drawn last. t = 0..1; from / to without scale.
constexpr float kEaseS = 0.15f, kEaseMaxM = 0.8f;
inline void Ease(const float from[12], const float to[12], float t, float out[12])
{
    t = !(t > 0.0f) ? 0.0f : t > 1.0f ? 1.0f : t;
    const float k = t * t * (3.0f - 2.0f * t);
    float d[9];   // to x from^T: the turn between them
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { d[3 * r + c] = to[4 * r] * from[4 * c] + to[4 * r + 1] * from[4 * c + 1] + to[4 * r + 2] * from[4 * c + 2]; } }
    float ax[3] = { d[7] - d[5], d[2] - d[6], d[3] - d[1] };
    const float s = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]), full = std::atan2(s, d[0] + d[4] + d[8] - 1.0f);
    if (s < 1e-4f) {   // no turn, or half a turn (no axis in the antisymmetric part): the ends' own, the place still eases
        const float* m = full > 1.0f && k < 0.5f ? from : to;
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { out[4 * r + c] = m[4 * r + c]; } }
    } else {
        for (float& x : ax) { x /= s; }
        const float a = full * k, co = std::cos(a), si = std::sin(a), v = 1.0f - co;
        const float R[9] = { v * ax[0] * ax[0] + co, v * ax[0] * ax[1] - si * ax[2], v * ax[0] * ax[2] + si * ax[1],
                             v * ax[0] * ax[1] + si * ax[2], v * ax[1] * ax[1] + co, v * ax[1] * ax[2] - si * ax[0],
                             v * ax[0] * ax[2] - si * ax[1], v * ax[1] * ax[2] + si * ax[0], v * ax[2] * ax[2] + co };
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { out[4 * r + c] = R[3 * r] * from[c] + R[3 * r + 1] * from[4 + c] + R[3 * r + 2] * from[8 + c]; } }
    }
    for (int r = 0; r < 3; ++r) { out[4 * r + 3] = from[4 * r + 3] + (to[4 * r + 3] - from[4 * r + 3]) * k; }
}

}  // namespace handpass
