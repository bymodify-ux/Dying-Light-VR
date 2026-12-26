// pace_logic.h - pure: how evenly the pictures reach the headset ([PACE], one line a minute).
// Test 16: a 90 Hz headset, 48-81 pictures a second. Some pictures were shown for one refresh and some for two, which is seen as a jerky world
// however smooth the game's own movement is. A lower refresh rate the game can hold is even again. Tested in tests/pace_logic_test.cpp.
#pragma once

namespace dlvr {
namespace pace {

struct Minute {
    unsigned n = 0, held[4] = {};   // pictures shown for 1, 2, 3, 4 or more refreshes
    unsigned changes = 0;           // how often that number changed from one picture to the next
    int last = 0;
    double refreshMs = 0.0;         // the shortest period the runtime gave: the headset's own (it also reports twice that when it halves the rate)
    double ms = 0.0;
    // one submitted picture: the time between two predicted display times, the runtime's period now
    void Add(double displayStepMs, double periodMs)
    {
        if (!(periodMs > 1.0) || !(displayStepMs > 0.0) || displayStepMs > 1000.0) { return; }
        if (refreshMs <= 0.0 || periodMs < refreshMs) { refreshMs = periodMs; }
        const int k = static_cast<int>(displayStepMs / refreshMs + 0.5);
        const int h = k < 1 ? 1 : (k > 4 ? 4 : k);
        ++n;
        ms += displayStepMs;
        ++held[h - 1];
        if (last && h != last) { ++changes; }
        last = h;
    }
    double Fps() const { return ms > 0.0 ? 1000.0 * n / ms : 0.0; }
    double Hz() const { return refreshMs > 0.0 ? 1000.0 / refreshMs : 0.0; }
    double Share(int refreshes) const { return n ? 100.0 * held[refreshes - 1] / n : 0.0; }
    // Uneven: more than one change in ten pictures.
    bool Uneven() const { return n >= 60 && changes * 10 > n; }
    void Next() { const double keep = refreshMs; *this = Minute{}; refreshMs = keep; }
};

}  // namespace pace
}  // namespace dlvr
