// holsterbuzz_logic.h - when a holster may buzz (Jay after test 47: "my hands are passing near holsters all the time during swings, normal climbing
// movements, grabbing ... adjust it so it ignores repeated swipes of the zone, and is more optimal to a hold in the zone area"). One buzz once the hand
// is HELD in a zone; nothing on the way through, nothing again until it has really been away. The magnet and the zones do not ask this: it only says
// when the hand is told. Pure: no game, no clock. Unit-tested by src/tests/holsterbuzz_logic_test.cpp.
#pragma once

namespace holsterbuzz {

constexpr int    kZones = 12;
constexpr double kHoldMs = 350.0;     // the hand stays in the zone, and about where it is, this long
constexpr float  kStillM = 0.10f;     // "about where it is": a hand that swings through never manages that
constexpr double kGapMs = 80.0;       // a flicker at the zone's edge is not a way out
constexpr double kAwayMs = 1500.0;    // out of a zone this long, and it may speak again

class Stay {
public:
    Stay() { Reset(); }
    void Reset() { zone_ = -1; since_ = seen_ = 0.0; for (double& x : spoke_) { x = -1.0e12; } }

    // zone -1 = in none. p = the hand, in any frame that goes with the body. True = buzz now.
    bool Step(double ms, int zone, const float p[3])
    {
        if (zone < 0 || zone >= kZones) {
            if (zone_ >= 0 && ms - seen_ > kGapMs) { zone_ = -1; }
            return false;
        }
        // a zone that has spoken stays quiet for as long as the hand keeps coming back to it: the clock runs from the last time it was there
        const bool quiet = ms - spoke_[zone] < kAwayMs;
        if (quiet) { spoke_[zone] = ms; }
        const float d[3] = { p[0] - at_[0], p[1] - at_[1], p[2] - at_[2] };
        if (zone != zone_ || ms - seen_ > kGapMs || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kStillM * kStillM) {
            zone_ = zone;
            since_ = ms;
            for (int k = 0; k < 3; ++k) { at_[k] = p[k]; }
        }
        seen_ = ms;
        if (quiet || ms - since_ < kHoldMs) { return false; }
        spoke_[zone] = ms;
        return true;
    }

private:
    int    zone_ = -1;
    double since_ = 0.0, seen_ = 0.0;
    double spoke_[kZones];
    float  at_[3] = {};
};

}  // namespace holsterbuzz
