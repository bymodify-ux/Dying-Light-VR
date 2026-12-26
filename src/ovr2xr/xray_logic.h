// xray_logic.h - when a hit of ours gets the game's bone-breaking x-ray, and when it also gets the short slow motion (Jay 2026-12-16: "more bone
// cracking xrays with the fist", "kicking a weapon makes it act like a thrown weapon, with a honing xray attack"). Pure; tests/xray_logic_test.cpp.
#pragma once
#include <cstdint>

namespace xray {

enum By { kFist = 0, kThrown = 1, kKicked = 2, kBlast = 3, kProp = 4, kSwung = 5, kDrop = 6, kByN = 7 };   // what hit the enemy. kBlast = a live
    // charge that touches it, before it goes off; kProp = a prop thrown or kicked, kSwung = a prop held and swung, kDrop = a prop that fell on it
constexpr float kFistMps = 4.0f;              // a real punch. A tap or a slap shows no bones
constexpr float kFlyMps = 5.0f;               // what flies in
constexpr uint64_t kFlyGapMs = 250;           // between two x-rays of what flies in
// Punches: how often is the player's choice (fist_xray_rate). Test 46 had one gap of 0.7 s: 70 of 75 hard punches showed it, and its sound wore thin.
// The same 75 punches with these gaps: 24, 35, 49, 75.
enum Often { kOff = 0, kLess = 1, kOften = 2, kMore = 3, kAlways = 4, kOftenN = 5 };
constexpr uint64_t kFistGapMs[kOftenN] = { 0, 12000, 5000, 2000, 0 };
constexpr uint64_t kFistSlowGapMs = 3000, kFlySlowGapMs = 1500;   // the slow motion is rarer: a combo must not run in slow motion all the time

// Props show it by CHANCE (Jay 2026-12-25: "the xray slow motion chance to props that we pick up and throw or use as weapons. If I drop a crate [...]
// off a building, it should have a chance"). In percent: lo at the lowest speed that counts, hi at `full` and above. A fall of 2 m = 6.3 m/s, 10 m = 14.
struct Chance { float from, full; int lo, hi; };
constexpr Chance kPropChance = { 5.0f, 12.0f, 25, 55 }, kSwungChance = { 4.0f, 8.0f, 15, 35 }, kDropChance = { 6.0f, 14.0f, 40, 90 };
inline const Chance* ChanceOf(int by) { return by == kProp ? &kPropChance : by == kSwung ? &kSwungChance : by == kDrop ? &kDropChance : nullptr; }
inline int Percent(int by, float mps)
{
    const Chance* c = ChanceOf(by);
    if (!c) { return 100; }
    if (!(mps >= c->from)) { return 0; }
    const float k = mps >= c->full ? 1.0f : (mps - c->from) / (c->full - c->from);
    return c->lo + static_cast<int>(k * static_cast<float>(c->hi - c->lo) + 0.5f);
}

struct State { uint64_t shown = 0, slowed = 0, fist = 0; };   // the last one of any kind, the last slow motion, the last punch's
struct Out { bool show = false, slow = false; const char* why = ""; };

// roll = 0..99, asked only for props
inline Out Decide(State& s, int by, float mps, uint64_t now, int often = kOften, int roll = 0)
{
    Out o;
    if (by < 0 || by >= kByN) { o.why = "unknown kind"; return o; }
    const bool fist = by == kFist;
    if (!(mps >= (fist ? kFistMps : by == kBlast ? 0.0f : ChanceOf(by) ? ChanceOf(by)->from : kFlyMps))) { o.why = "too slow"; return o; }
    if (fist) {
        if (often <= kOff) { o.why = "switched off"; return o; }
        if (often < kAlways && s.fist && now - s.fist < kFistGapMs[often]) { o.why = "too soon after the last"; return o; }
        s.fist = now;
    } else if (s.shown && now - s.shown < kFlyGapMs) { o.why = "too soon after the last"; return o; }
    if (ChanceOf(by) && roll >= Percent(by, mps)) { o.why = "the dice said no"; return o; }
    o.show = true;
    o.slow = !s.slowed || now - s.slowed >= (fist ? kFistSlowGapMs : kFlySlowGapMs);
    s.shown = now;
    if (o.slow) { s.slowed = now; }
    return o;
}

}  // namespace xray
