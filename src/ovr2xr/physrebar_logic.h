// physrebar_logic.h - R0 / R1's pure part (unit-tested: src/tests/physrebar_logic_test.cpp): rigid transforms between a spiked prop and its
// rebar, and the rule that says whether the spikes may go with the prop. Matrices are the engine's: row-major 3x4, column 3 = position.
#pragma once
#include <cmath>

namespace rebar {

// out = A * B
inline void Mul(const float A[12], const float B[12], float out[12])
{
    float r[12];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j) {
            r[4 * i + j] = A[4 * i] * B[j] + A[4 * i + 1] * B[4 + j] + A[4 * i + 2] * B[8 + j] + (j == 3 ? A[4 * i + 3] : 0.0f);
        }
    }
    for (int k = 0; k < 12; ++k) { out[k] = r[k]; }
}
// How far two transforms are apart: metres between the origins, and the largest difference of any axis component.
struct Off { float m; float turn; };
inline Off Apart(const float a[12], const float b[12])
{
    float d = 0.0f, t = 0.0f;
    for (int k = 0; k < 12; ++k) {
        const float e = a[k] - b[k];
        if (!std::isfinite(e)) { return { 1e9f, 1e9f }; }
        if (k % 4 == 3) { d += e * e; } else if (std::fabs(e) > t) { t = std::fabs(e); }
    }
    return { std::sqrt(d), t };
}

constexpr float kRebarKg = 8.0f;        // pursuit_rebar_a, 1.00 x 0.77 x 0.54 m of bent bar (MAIN's estimate)
constexpr float kLooseM = 0.02f;         // a carried rebar this far from its recorded place (or turned kLooseTurn) has come loose
constexpr float kLooseTurn = 0.05f;
constexpr int kMaxRebar = 6;

// May the spikes go with the prop? Every one of them must, or none does (the prop stays anchored).
enum class Why { Ok, Nothing, TooMany, Static, Gone, Parent, Runs, Shared };
inline const char* WhyName(Why w)
{
    static const char* const n[] = { "ok", "no rebar in it", "too many rebars", "a rebar is still a static mesh", "a rebar is gone", "a rebar hangs off something already",
                                     "a rebar has running physics of its own", "a rebar stands in another prop too" };
    return n[static_cast<int>(w)];
}
struct Bar { bool object = false, alive = false, parent = false, runs = false, shared = false; };
inline Why MayCarry(const Bar* b, int n)
{
    if (n <= 0) { return Why::Nothing; }
    if (n > kMaxRebar) { return Why::TooMany; }
    for (int i = 0; i < n; ++i) {
        if (!b[i].object) { return Why::Static; }
        if (!b[i].alive) { return Why::Gone; }
        if (b[i].parent) { return Why::Parent; }
        if (b[i].runs) { return Why::Runs; }
        if (b[i].shared) { return Why::Shared; }
    }
    return Why::Ok;
}
// The game throws a Spikes object away when it likes and later makes a new one WHERE THE LEVEL PLACED IT (test 41: two different objects at
// one spot, six minutes apart). A prop that lost a rebar that way goes back to its own placed pose - both return together - but only where
// nobody sees it: the player is far from where it lies and from where it goes.
constexpr float kUnseenM = 30.0f;
inline bool MayReturn(bool lostOne, float toProp, float toPlace) { return lostOne && toProp > kUnseenM && toPlace > kUnseenM; }
// Is a carried rebar still where it belongs (both relative to the prop)?
inline bool StillIn(const float rel[12], const float now[12])
{
    const Off o = Apart(rel, now);
    return o.m <= kLooseM && o.turn <= kLooseTurn;
}

}  // namespace rebar
