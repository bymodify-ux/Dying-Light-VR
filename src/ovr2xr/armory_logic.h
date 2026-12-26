// armory_logic.h - where things hang on the armory's racks and how they fly in. Pure: no game, no clock. Unit-tested by src/tests/armory_logic_test.cpp.
// A WALL is seen from the front: x to the right, y up from the floor, back = away from the viewer. A weapon's origin is its grip and its blade goes up.
#pragma once
#include <cmath>
#include <cstring>

namespace armory {

// MELEE (Jay after test 47: they overlap; spread them out vertically, and angle them "instead of creating a large vertical space"). Everything leans the
// same way by tan = colW / (2 * rowH): a blade then passes exactly midway between the grips of the row above, and the first thing in its own line is
// two rows up and one column on.
struct Grid { int rows; float colW, rowH, topY, lean, stepBack; };

inline Grid Melee(bool big)
{
    Grid g = big ? Grid{ 3, 0.62f, 0.60f, 1.60f, 0.0f, 0.10f } : Grid{ 3, 0.50f, 0.57f, 1.66f, 0.0f, 0.08f };
    g.lean = std::atan2(g.colW, 2.0f * g.rowH);
    return g;
}
// Everything else hangs as it always did.
inline Grid Plain(bool wide) { return Grid{ 4, wide ? 0.55f : 0.35f, 0.40f, 1.80f, 0.0f, 0.0f }; }

inline int Cols(const Grid& g, int n) { return (n + g.rows - 1) / g.rows; }

struct Spot { float x, y, back; };
inline Spot At(const Grid& g, int i)   // x from the first column; a higher row hangs a little further back
{
    const int row = i % g.rows;
    return { static_cast<float>(i / g.rows) * g.colW, g.topY - g.rowH * static_cast<float>(row), g.stepBack * static_cast<float>(g.rows - 1 - row) };
}

// Physics fork test 11 (Jay: the firecracker "explodes like a grenade"): BloodGranade 29, FreezingGrenade 454 and PoisonGrenade 1012 are
// leftovers of the game's scripts (ItemType_Grenade, ExplodeDelay 0.6 - 1.2 s, damage 100) that borrow the firecracker's model. The list
// keeps one item per model, the lowest ID, so they hid the real firecracker (Throwable_Decoy, 1048: 14 s of noise, no damage).
inline bool FakeFirecracker(const char* lowerName)
{
    const char* const kNames[] = { "bloodgranade", "freezinggrenade", "poisongrenade" };
    for (const char* n : kNames) { if (std::strcmp(n, lowerName) == 0) { return true; } }
    return false;
}
inline bool FakeFirecrackerId(int id) { return id == 29 || id == 454 || id == 1012; }
constexpr int kFirecrackerId = 1048;
// The plain item comes first for a model that several share.
inline int ModelRank(const char* lowerName) { return std::strcmp("throwable_decoy", lowerName) == 0 ? 0 : 1; }
// Ten of every explosive and throwable (Jay after test 48): one is taken, the next comes.
constexpr int kThrowStock = 10;
constexpr float kNextFromM = 2.5f, kNextS = 0.35f;

// The way in: from far ahead, fast, braking hard. u = 0 at the start .. 1 there. Returns the part of the way still to go.
inline float ToGo(float u)
{
    if (!(u > 0.0f)) { return 1.0f; }
    if (u >= 1.0f) { return 0.0f; }
    const float r = 1.0f - u;
    return r * r * r * r;
}

// From a point to the line the rack stands on (flat, x and z).
inline float Away(const float p[3], const float a[3], const float b[3])
{
    const float dx = b[0] - a[0], dz = b[2] - a[2], l2 = dx * dx + dz * dz;
    float t = l2 > 1e-6f ? ((p[0] - a[0]) * dx + (p[2] - a[2]) * dz) / l2 : 0.0f;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    const float ex = p[0] - a[0] - dx * t, ez = p[2] - a[2] - dz * t;
    return std::sqrt(ex * ex + ez * ez);
}

}  // namespace armory
