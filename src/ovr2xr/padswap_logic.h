// "Swap Sticks & Buttons" (swap_sticks_buttons; trace docs/traces/20261220_2010_swap_sticks_buttons.md), pure: for left-handed players the
// thumbsticks, their clicks and A/B - X/Y trade controllers. controllers.cpp PadSwapPoll steps the latch; its three getters answer with
// OtherHand / OtherButton; the Controls tab mirrors what it shows and takes (bindcapture_logic.h). Grips and triggers are not part of it.
// Unit test: src_beta/src/tests/padswap_logic_test.cpp.
#pragma once

#include <cstring>

namespace dlvr {
namespace padswap {

constexpr float kIdleStick = 0.30f;   // below this on both axes a stick counts as let go (the mod menu's own idle test)

// The physical controls, index 0 = left / A, as controllers.h's Hand and FaceButton. An inactive control is passed as 0 / false.
struct Controls {
    float stickX[2] = {}, stickY[2] = {};
    bool click[2] = {};
    bool button[4] = {};
};

inline bool Idle(const Controls& c, float idleStick = kIdleStick)
{
    for (int h = 0; h < 2; ++h) {
        if (c.click[h]) { return false; }
        if (c.stickX[h] >= idleStick || c.stickX[h] <= -idleStick || c.stickY[h] >= idleStick || c.stickY[h] <= -idleStick) { return false; }
    }
    for (bool b : c.button) {
        if (b) { return false; }
    }
    return true;
}

struct Latch {
    bool swapped = false;
};

// One poll. The mapping changes only while every control is let go, so a stick or button held through the change keeps its meaning.
inline bool Step(Latch& s, bool want, bool idle)
{
    if (want != s.swapped && idle) { s.swapped = want; }
    return s.swapped;
}

inline int OtherHand(int hand) { return hand ^ 1; }
inline int OtherButton(int button) { return button ^ 2; }   // A 0 <-> X 2, B 1 <-> Y 3

// The game's pad input (binds::gen::kInputs) the same physical control drives with the swap the other way; anything else unchanged.
inline const char* MirrorInput(const char* in)
{
    static const char* const kPairs[][2] = {
        { "EJoy__BUTTON_A", "EJoy__BUTTON_X" },
        { "EJoy__BUTTON_B", "EJoy__BUTTON_Y" },
        { "EJoy__BUTTON_LEFTTHUMB", "EJoy__BUTTON_RIGHTTHUMB" },
        { "EJoy__AXIS_X", "EJoy__AXIS_RX" },
        { "EJoy__AXIS_Y", "EJoy__AXIS_RY" },
    };
    for (const auto& p : kPairs) {
        if (std::strcmp(in, p[0]) == 0) { return p[1]; }
        if (std::strcmp(in, p[1]) == 0) { return p[0]; }
    }
    return in;
}

}  // namespace padswap
}  // namespace dlvr
