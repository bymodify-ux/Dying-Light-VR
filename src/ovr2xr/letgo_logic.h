// letgo_logic.h - a hand, or the weapon in it, does not strike what THAT hand let go of for 300 ms (plan section 10, L1 (b)).
// Test 45: 17 of 25 [BAT] hits were the hand still moving through the item it had just thrown, 13-79 ms after the let-go: the throw
// was turned and cut from 14.4 to 11.7 m/s. The OTHER hand may strike it at once (a toss up, a swing of the other hand's weapon).
// obj = the dropped item where the mod made the drop; 0 where the game did (its throw, its drop): then any loose item of the same type
// counts, for the same 300 ms. Pure - tested by src/tests/letgo_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstdint>

namespace letgo {

constexpr unsigned long long kQuietMs = 300;

struct Rec { uintptr_t obj = 0; int type = -1; unsigned long long at = 0; bool on = false; };

struct Hand {
    Rec r[4];

    // A drop the mod made is noted with its object; the same let-go seen again by the empty hand (obj 0, within the quiet) adds nothing.
    void Note(uintptr_t obj, int type, unsigned long long now)
    {
        int s = 0;
        for (int i = 0; i < 4; ++i) {
            if (!obj && r[i].on && r[i].obj && r[i].type == type && now - r[i].at < kQuietMs) { return; }
            if (obj && r[i].on && r[i].obj == obj) { s = i; break; }
            if (!r[i].on) { if (r[s].on) { s = i; } }
            else if (r[s].on && r[i].at < r[s].at) { s = i; }
        }
        r[s] = Rec{ obj, type, now, true };
    }
    bool Quiet(uintptr_t obj, int type, unsigned long long now) const
    {
        for (const Rec& x : r) {
            if (!x.on || now - x.at >= kQuietMs) { continue; }
            if (x.obj ? x.obj == obj : (type >= 0 && x.type == type)) { return true; }
        }
        return false;
    }
};

// L1 (c): the pose a weapon is let go in. The game's world item is placed by its ROOT; what the hand draws is the item's HOLDER. rel = the
// root in the right socket frame (Jay's carry row), hold = the Holder in that frame (leftgrip_table.inc): root in Holder = hold^-1 rel, the
// same for both hands. Test 45: the item was put at the hand's socket instead, turned by the whole hold (90 deg for a one-hander).
inline void RootFromHolder(const float holder[12], const float hold[12], const float rel[12], float W[12])
{
    float k[12];   // hold^-1 x rel
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            k[4 * r + c] = 0.0f;
            for (int i = 0; i < 3; ++i) { k[4 * r + c] += hold[4 * i + r] * (rel[4 * i + c] - (c == 3 ? hold[4 * i + 3] : 0.0f)); }
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            W[4 * r + c] = c == 3 ? holder[4 * r + 3] : 0.0f;
            for (int i = 0; i < 3; ++i) { W[4 * r + c] += holder[4 * r + i] * k[4 * i + c]; }
        }
    }
}

// The wrist's spin (rad/s, world) that turned rotation A into B (3x3 row-major, basis in the columns) in dt seconds; at most maxRad.
inline bool Spin(const float A[9], const float B[9], float dt, float maxRad, float w[3])
{
    w[0] = w[1] = w[2] = 0.0f;
    if (!(dt > 0.005f)) { return false; }
    float R[9];   // B x A^T
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { R[3 * r + c] = B[3 * r] * A[3 * c] + B[3 * r + 1] * A[3 * c + 1] + B[3 * r + 2] * A[3 * c + 2]; }
    }
    const float v[3] = { R[7] - R[5], R[2] - R[6], R[3] - R[1] };
    const float s = 0.5f * std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), c = 0.5f * (R[0] + R[4] + R[8] - 1.0f);
    if (!(s > 1e-4f) || !std::isfinite(c)) { return std::isfinite(s); }   // no turn (or half a turn in one span: not a wrist)
    const float rate = std::fmin(std::atan2(s, c) / dt, maxRad);
    for (int k = 0; k < 3; ++k) { w[k] = v[k] / (2.0f * s) * rate; }
    return true;
}

}  // namespace letgo
