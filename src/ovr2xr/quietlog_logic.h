// quietlog_logic.h - WEAPONS WP3 (round 17): lines that repeat without news are counted and said at most once a minute (at the next quiet event
// a minute or more after the last summary).
// Pure: no game, no clock. Unit-tested by src/tests/quietlog_logic_test.cpp.
#pragma once

namespace quietlog {

constexpr unsigned long long kMinuteMs = 60000;

template <int N>
struct Quiet {
    unsigned long long since = 0;
    long n[N] = {};
    void Count(int k) { if (k >= 0 && k < N) { ++n[k]; } }
    long Total() const { long t = 0; for (long x : n) { t += x; } return t; }
    // A minute since the last summary and something counted. The first call only starts the clock.
    bool Due(unsigned long long now)
    {
        if (!since) { since = now; return false; }
        return now - since >= kMinuteMs && Total() > 0;
    }
    void Reset(unsigned long long now) { for (long& x : n) { x = 0; } since = now; }
};

// [TWOHAND] PRESS: a press refused while the other hand holds no two-handed weapon is no news (test 15: 112 of 442 lines, every one "right
// item NONE"). A grab, the reload's press and a press refused with a weapon in hand are (that is the arbitration, worth a line each).
inline bool TwoHandPressNews(bool grab, bool byReload, bool noTwoHandedWeapon) { return grab || byReload || !noTwoHandedWeapon; }

// WP5 (round 17b). [HOLSTER-L] ENTER / EXIT of a left zone (test 15: 920 of 1557 lines, a hand swinging past the hip): counted for the window
// line; an EXIT because the pose was lost is news (a line of its own), and so is an ENTER with the grip already held (holster.cpp tests that). The window line: once a minute (was every 10 s) and only with news.
constexpr unsigned long long kHolsterWindowMs = 60000;
inline bool HolsterEdgeNews(bool exit, bool poseOk) { return exit && !poseOk; }

// [FINGERTRACK] per-hand window (test 15: 5244 lines, one a second per hand): once a minute, and at once when the hand's touch inputs go live or
// drop out. liveSaid: -1 = nothing said yet.
constexpr unsigned long long kFingerWindowMs = 60000;
inline bool FingerWindowDue(unsigned long long now, unsigned long long start, bool live, int liveSaid)
{
    return liveSaid < 0 || (live ? 1 : 0) != liveSaid || now - start >= kFingerWindowMs;
}

}  // namespace quietlog
