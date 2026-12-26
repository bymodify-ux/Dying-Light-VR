// packroom_logic.h - MAIN BP1 (round 20): the weapons on the body do not count against the backpack, and a hand may always take a weapon.
// Pure: no game, no clock. Unit-tested by src/tests/packroom_logic_test.cpp.
// The game's rule (gamedll +BD1460, the inventory owner's "may this be added"): used = the weapons that sit in none of its own quick slots
// (item words +0x110 and +0x112 both negative); refused when size - used < 1. It knows nothing of our holsters. Both places that read the size
// (that test, and the inventory screen's "used / size") get it through PackSize below; the game's count itself is not touched.
#pragma once
#include <cstdint>

namespace packroom {

constexpr int kMaxCarried = 10;        // 8 holsters + 2 hands
constexpr float kByHandM = 100000.0f;  // a take by hand: the size is no reason to refuse it

struct Carried {
    std::uintptr_t item = 0;
    short quickA = 0, quickB = 0;      // the item's two quick-slot words
};

inline bool Counts(short quickA, short quickB) { return quickA < 0 && quickB < 0; }

// How many of the weapons on the body the game counts as backpack weapons: each once, a weapon in a game quick slot not at all.
inline int OnBody(const Carried* c, int n)
{
    int count = 0;
    for (int i = 0; i < n; ++i) {
        if (!c[i].item || !Counts(c[i].quickA, c[i].quickB)) { continue; }
        bool seen = false;
        for (int k = 0; k < i && !seen; ++k) { seen = c[k].item == c[i].item; }
        if (!seen) { ++count; }
    }
    return count;
}

inline float PackSize(float size, int onBody, bool byHand)
{
    return size + static_cast<float>(onBody < 0 ? 0 : onBody) + (byHand ? kByHandM : 0.0f);
}

// May the weapon in the hand go INTO the backpack? used and onBody both still include it. An unread size or count never refuses.
inline bool FitsIn(float size, int used, int onBody, bool heldCounts)
{
    if (size <= 0.0f || used < 0 || !heldCounts) { return true; }
    return static_cast<int>(size) - (used - onBody) >= 1;
}

}  // namespace packroom
