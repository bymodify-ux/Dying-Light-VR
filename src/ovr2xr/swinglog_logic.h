// swinglog_logic.h - WEAPONS WP3 (round 17): the per-swing [SWING] detail lines that are news, and one summary a minute of the rest.
// Test 15: [SWING] was 3986 lines / 1.6 MB in 45 minutes - five a swing. FIRE and END stay one each a swing (what the swing did); the candidate
// path (0 of 770 had a tracking loss), the U-d blade / velocity agreement (a convention check, median 51 deg - never a per-swing finding) and the
// "armed in the game | reach" line (the same reach 168 times) go into the summary unless they carry news. Pure: no game, no clock.
// Unit-tested by src/tests/swinglog_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstdio>

namespace swinglog {

// A candidate path is news when nothing was recorded or a segment lost position tracking.
inline bool PathNews(int segTotal, int notTracked) { return segTotal <= 0 || notTracked > 0; }

// The armed line is news when the reach changed (another weapon, the fists) - not for a ray that wobbles with the pose.
constexpr float kReachNewsM = 0.01f;
struct Armed {
    float reach = -1.0f;
    bool News(float r)
    {
        const bool n = !std::isfinite(r) || !(reach >= 0.0f) || std::fabs(r - reach) > kReachNewsM;
        if (n) { reach = r; }
        return n;
    }
};

constexpr unsigned long long kMinuteMs = 60000;
struct Minute {
    unsigned long long since = 0;
    long paths = 0, segs = 0;
    float shareMax = 0.0f;
    long ud = 0, udNone = 0;
    double udMeanSum = 0.0;
    float udMax = 0.0f;
    long armed = 0;
    float rayMin = 0.0f, rayMax = 0.0f;

    void Path(int segTotal, float largestShare)
    {
        ++paths;
        segs += segTotal > 0 ? segTotal : 0;
        if (largestShare > shareMax) { shareMax = largestShare; }
    }
    void Ud(int n, double meanDeg, float maxDeg)
    {
        if (n <= 0) { ++udNone; return; }
        ++ud;
        udMeanSum += meanDeg;
        if (maxDeg > udMax) { udMax = maxDeg; }
    }
    void Arm(float ray)
    {
        if (!armed || ray < rayMin) { rayMin = ray; }
        if (!armed || ray > rayMax) { rayMax = ray; }
        ++armed;
    }
    long Count() const { return paths + ud + udNone + armed; }
    // Time for the summary: a minute since the last one and something to say. The first call only starts the clock.
    bool Due(unsigned long long now)
    {
        if (!since) { since = now; return false; }
        return now - since >= kMinuteMs && Count() > 0;
    }
    // The summary's text (after the tag); then the minute starts again from now.
    int Take(unsigned long long now, char* out, int size)
    {
        const double secs = since && now > since ? static_cast<double>(now - since) / 1000.0 : 0.0;
        const int w = std::snprintf(out, static_cast<size_t>(size),
            "SUMMARY %.0f s (the per-swing detail that was no news) | candidate paths %ld, %ld segment(s), all position-tracked, largest share "
            "%.2f | U-d agreement %ld swing(s) mean %.1f deg max %.1f deg, %ld not measured | armed again at the same reach %ld, ray %.3f..%.3f m",
            secs, paths, segs, static_cast<double>(shareMax), ud, ud ? udMeanSum / static_cast<double>(ud) : 0.0, static_cast<double>(udMax),
            udNone, armed, static_cast<double>(armed ? rayMin : 0.0f), static_cast<double>(armed ? rayMax : 0.0f));
        *this = Minute{};
        since = now;
        return w;
    }
};

}  // namespace swinglog
