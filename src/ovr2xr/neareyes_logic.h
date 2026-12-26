// neareyes_logic.h - when a model on the player's own body is hidden because the view would cut it open, and when it comes back. No engine, no Windows.
// UL1 (2026-12-19): hidden at 100 mm, back at 130 mm, with no time in between - looking down moves the collarbone lamp through that band, and it blinked
// (21 times in 60 s, 17 of them back within 0.5 s). Hiding stays immediate. Coming back needs the model clear for a while, longer when it keeps coming near.
#pragma once
#include <cmath>
#include <cstdint>

namespace neareyes {

constexpr float kHideM = 0.10f, kShowM = 0.13f;
constexpr uint64_t kClearMs = 400, kClearMaxMs = 1600;   // clear this long before it is drawn again; doubled each time it was hidden again within kAgainMs
constexpr uint64_t kAgainMs = 3000;
constexpr uint64_t kFreshMs = 300;       // not asked for this long (the lamp was in the hand): judged afresh
constexpr uint64_t kUnknownMs = 1000;    // no camera for a moment: it stays as it is; longer: drawn

struct State {
    bool off = false;
    bool seen = false, clear = false, shownOnce = false;
    uint64_t last = 0, known = 0, clearAt = 0, shownAt = 0, offAt = 0;
    uint64_t wait = kClearMs;
    int held = 0;   // how often it was clear and came near again before its time: each was a blink
};

// Every update. haveGap false = the view or the model could not be read. Returns: not drawn now.
inline bool Step(State& s, bool haveGap, float gap, uint64_t now)
{
    if (!s.seen || now - s.last > kFreshMs) { s = State{}; s.seen = true; s.known = now; }
    s.last = now;
    if (!haveGap || !std::isfinite(gap)) {
        if (now - s.known > kUnknownMs) { s.off = false; s.clear = false; }
        return s.off;
    }
    s.known = now;
    if (!s.off) {
        if (gap < kHideM) {
            const bool again = s.shownOnce && now - s.shownAt < kAgainMs;
            s.wait = !again ? kClearMs : s.wait * 2 > kClearMaxMs ? kClearMaxMs : s.wait * 2;
            s.off = true;
            s.clear = false;
            s.offAt = now;
            s.held = 0;
        }
        return s.off;
    }
    if (gap < kShowM) {
        if (s.clear) { ++s.held; }
        s.clear = false;
        return true;
    }
    if (!s.clear) { s.clear = true; s.clearAt = now; }
    if (now - s.clearAt >= s.wait) { s.off = false; s.clear = false; s.shownOnce = true; s.shownAt = now; }
    return s.off;
}

// UL2 (log only): why the distance jumps from one update to the next. The V1.2 log, 12:35:48, the player running: the lamp 97 <-> 165 mm and the hammer
// 206 <-> 97 mm in the same updates, for single frames. Each has its own State; what they share is the camera and the chest. The camera is the one last
// WRITTEN, the chest is this update's: while running the eye is a step behind the chest, and level with it in the updates that find a newer camera.
constexpr float kJumpM = 0.05f, kJumpNearM = 0.25f;
constexpr uint64_t kJumpMs = 100;
enum class Jump { None, CameraOld, CameraCaughtUp, BodyMoved };   // BodyMoved: the model moved and the camera with it, not alike (a turn, a pose)
struct Track { bool on = false; uint64_t at = 0; float gap = 0.0f, eye[3] = {}, pos[3] = {}; };
struct Moved { Jump why = Jump::None; float gapWas = 0.0f, eyeM = 0.0f, bodyM = 0.0f; uint64_t ms = 0; };

inline Moved Follow(Track& t, float gap, const float eye[3], const float pos[3], uint64_t now)
{
    Moved m;
    if (t.on && now - t.at <= kJumpMs) {
        float e = 0.0f, b = 0.0f;
        for (int k = 0; k < 3; ++k) { e += (eye[k] - t.eye[k]) * (eye[k] - t.eye[k]); b += (pos[k] - t.pos[k]) * (pos[k] - t.pos[k]); }
        m.eyeM = std::sqrt(e); m.bodyM = std::sqrt(b); m.gapWas = t.gap; m.ms = now - t.at;
        if (std::fabs(gap - t.gap) > kJumpM && std::fmin(gap, t.gap) < kJumpNearM) {
            m.why = m.eyeM < 0.001f ? Jump::CameraOld : m.eyeM > 1.5f * m.bodyM ? Jump::CameraCaughtUp : Jump::BodyMoved;
        }
    }
    t.on = true; t.at = now; t.gap = gap;
    for (int k = 0; k < 3; ++k) { t.eye[k] = eye[k]; t.pos[k] = pos[k]; }
    return m;
}

}  // namespace neareyes
