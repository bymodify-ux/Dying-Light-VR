// shot_logic.h - the B button while "Take pictures with B" is on (Jay 2026-12-16: pictures of what looks wrong, for us to look at). Pure;
// tests/shot_logic_test.cpp. B has a job of its own with a gun reloaded by hand (the magazine) and with a charge in the right hand (light it): there a
// short press does that job, when it is let go, and holding it takes the picture. Everywhere else the press takes it.
#pragma once
#include <cstdint>

namespace shot {

constexpr uint64_t kHoldMs = 500;

struct Button { bool was = false, pending = false, live = false; uint64_t at = 0; };
struct Out { bool job = false, picture = false; };

// allowed = on foot, no menu. hasJob = B has its own job now. A press that began where it was not allowed (a B that closed a menu) does nothing.
inline Out Step(Button& b, bool allowed, bool down, bool hasJob, uint64_t now)
{
    Out o;
    if (!allowed) { b.pending = b.live = false; b.was = down; return o; }
    if (down && !b.was) {
        b.live = true;
        b.at = now;
        b.pending = hasJob;
        o.picture = !hasJob;
    } else if (down && b.live && b.pending && now - b.at >= kHoldMs) {
        b.pending = false;
        o.picture = true;
    } else if (!down) {
        o.job = b.live && b.pending;
        b.live = b.pending = false;
    }
    b.was = down;
    return o;
}

// THE OTHER BUTTONS (Jay 2026-12-17: "let's provide several buttons to choose from, default to B"). B keeps its own path above. capture_button's
// values, append only. One the controllers do not have = B.
enum Pick { kPickB = 0, kPickY, kPickLeftStick, kPickRightStick, kPickRightBumper, kPickRightPad, kPickCount };

// What the button is for without the picture. None: the press takes it. Tap: a short press is its job (sent when it is let go), held 0.5 s = the
// picture. Hold: holding it is its job (Y repairs), a short press = the picture.
enum class Own { None, Tap, Hold };
constexpr uint64_t kPassMs = 300, kPulseMs = 100;

struct Filter { bool was = false, live = false, pending = false, passing = false; Own own = Own::None; uint64_t at = 0, pulseEnd = 0; };
struct Pass { bool send = false, picture = false; };   // send = the rest of the mod and the game see it pressed

inline Pass StepOther(Filter& f, bool allowed, bool down, Own own, uint64_t now)
{
    Pass o;
    if (!allowed) { f = Filter{}; f.was = down; o.send = down; return o; }
    if (down && !f.was) {
        f.live = true;
        f.passing = false;
        f.own = own;
        f.at = now;
        f.pulseEnd = 0;
        f.pending = own != Own::None;
        o.picture = own == Own::None;
    } else if (down && f.live && f.pending) {
        if (f.own == Own::Tap && now - f.at >= kHoldMs) { f.pending = false; o.picture = true; }
        if (f.own == Own::Hold && now - f.at >= kPassMs) { f.pending = false; f.passing = true; }
    } else if (!down && f.live) {
        if (f.pending && f.own == Own::Tap) { f.pulseEnd = now + kPulseMs; }
        if (f.pending && f.own == Own::Hold) { o.picture = true; }
        f.live = f.pending = f.passing = false;
    }
    f.was = down;
    o.send = now < f.pulseEnd || (down && (!f.live || f.passing));
    return o;
}

}  // namespace shot
