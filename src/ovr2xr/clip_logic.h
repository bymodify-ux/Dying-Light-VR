// clip_logic.h - "Record 10 s videos with B" (Jay 2026-12-17: clips for the mod's author and for YouTube). When a clip may start, which images go into it,
// and what part of the eye is seen. Pure; tests/clip_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstdint>

namespace clip {

constexpr double kClipS = 10.0;
constexpr uint64_t kPauseMs = 2000;          // after a clip, before B starts the next one
constexpr int kW = 1920, kH = 1080, kFps = 60;
constexpr int kHz = 48000;                   // the sound: 16 bit, stereo

// B starts a clip only when the last one is over, written, and kPauseMs ago.
struct Gate { bool busy = false, ran = false; uint64_t over = 0; };
enum class Say { Nothing, Started, Over };   // what the hand is told
inline bool Press(Gate& g, uint64_t now)     // true = start one
{
    if (g.busy || (g.ran && now - g.over < kPauseMs)) { return false; }
    g.busy = true;
    return true;
}
inline void Over(Gate& g, uint64_t now) { g.busy = false; g.ran = true; g.over = now; }

// Which of the game's images: at most kFps a second, and every one when the game draws about that many.
struct Pace { double next = 0.0; };
inline bool Take(Pace& p, double t)
{
    constexpr double step = 1.0 / kFps;
    if (t + 0.0015 < p.next) { return false; }
    p.next = std::fmax(p.next + step, t - step);
    return true;
}

struct Part { int x, y, w, h; };
// 16:9 out of the LEFT eye's image (its first half when both eyes share one): most of its width, a little under the horizon, so that the hands are in it.
inline Part PartOf(int imageW, int imageH)
{
    const int eyeW = imageW > imageH * 3 / 2 ? imageW / 2 : imageW;
    int w = eyeW * 9 / 10, h = w * 9 / 16;
    if (h > imageH) { h = imageH; w = h * 16 / 9; }
    w &= ~1; h &= ~1;
    int x = static_cast<int>(0.55f * eyeW) - w / 2, y = static_cast<int>(0.47f * imageH) - h / 2;
    x = x < 0 ? 0 : x + w > eyeW ? eyeW - w : x;
    y = y < 0 ? 0 : y + h > imageH ? imageH - h : y;
    return { x & ~1, y & ~1, w, h };
}

// Where a piece of sound goes. pos = samples written so far, at = the sample it belongs to, n = its length. First silence, then it without its first `skip`.
struct Put { int64_t silence = 0, skip = 0, n = 0; };
inline Put Place(int64_t pos, int64_t at, int64_t n, int64_t end)
{
    Put p;
    const int64_t gap = at - pos;
    if (pos == 0 && gap < 0) { p.skip = -gap < n ? -gap : n; }           // from before the first picture
    if (gap > kHz / 50) { p.silence = gap; }                              // less than 20 ms is only the clock's noise
    if (pos + p.silence > end) { p.silence = end > pos ? end - pos : 0; }
    p.n = n - p.skip;
    if (pos + p.silence + p.n > end) { p.n = end - pos - p.silence; }
    if (p.n < 0) { p.n = 0; }
    return p;
}

}  // namespace clip
