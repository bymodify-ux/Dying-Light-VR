// Standalone unit test for src_beta/src/ovr2xr/padswap_logic.h - NOT part of the DLL build (trace
// docs/traces/20261220_2010_swap_sticks_buttons.md). The sticks, clicks and face buttons change controller only while all of them are let
// go, and every mirror is its own inverse. Exit = failures.
#include "padswap_logic.h"

#include <cstdio>
#include <cstring>

using namespace dlvr::padswap;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

// The scenario with the stick threshold as a parameter (the CONTROL runs it at 2.0 = a stick never counts as held).
static int Scenario(float idleStick, bool verbose)
{
    int fails = 0;
    auto expect = [&](bool c, const char* what) {
        if (!c) {
            ++fails;
            if (verbose) { std::printf("  (idle %.2f) %s\n", idleStick, what); }
        }
    };
    const Controls none;
    {   // wanted, nothing held -> on at once; not wanted -> off at once
        Latch s;
        expect(Step(s, true, Idle(none, idleStick)), "wanted, idle -> on");
        expect(!Step(s, false, Idle(none, idleStick)), "not wanted, idle -> off");
    }
    {   // a menu opens while the RIGHT stick is still pushed (walking): the mapping stays until it is let go
        Latch s;
        Step(s, true, true);
        Controls c;
        c.stickY[1] = 0.9f;
        expect(Step(s, false, Idle(c, idleStick)), "menu up, stick pushed -> still on");
        c.stickY[1] = 0.1f;
        expect(!Step(s, false, Idle(c, idleStick)), "stick back near the centre -> off");
    }
    {   // the same the other way round, the left stick sideways (turning), negative
        Latch s;
        Controls c;
        c.stickX[0] = -0.8f;
        expect(!Step(s, true, Idle(c, idleStick)), "wanted, left stick pushed -> still off");
    }
    {   // a face button or a click held blocks the change too
        Latch s;
        Controls c;
        c.button[2] = true;
        expect(!Step(s, true, Idle(c, idleStick)), "wanted, X held -> still off");
        c.button[2] = false;
        c.click[1] = true;
        expect(!Step(s, true, Idle(c, idleStick)), "wanted, right click held -> still off");
        c.click[1] = false;
        expect(Step(s, true, Idle(c, idleStick)), "all let go -> on");
    }
    return fails;
}

int main()
{
    CHECK(Scenario(kIdleStick, true) == 0);
    // CONTROL: with the threshold at 2.0 no stick ever counts as held - exactly the two held-stick expectations must fail.
    const int c = Scenario(2.0f, false);
    std::printf("padswap: CONTROL (idle 2.0) failed %d expectation(s), want 2\n", c);
    CHECK(c == 2);

    // hands and buttons: A 0 <-> X 2, B 1 <-> Y 3
    CHECK(OtherHand(0) == 1 && OtherHand(1) == 0);
    CHECK(OtherButton(0) == 2 && OtherButton(1) == 3 && OtherButton(2) == 0 && OtherButton(3) == 1);

    // the game's pad inputs: mirrored pairs, each its own inverse; grips, triggers, the menu button and the D-pad stay
    const char* const pairs[][2] = {
        { "EJoy__BUTTON_A", "EJoy__BUTTON_X" },                 { "EJoy__BUTTON_B", "EJoy__BUTTON_Y" },
        { "EJoy__BUTTON_LEFTTHUMB", "EJoy__BUTTON_RIGHTTHUMB" }, { "EJoy__AXIS_X", "EJoy__AXIS_RX" },
        { "EJoy__AXIS_Y", "EJoy__AXIS_RY" },
    };
    for (const auto& p : pairs) {
        CHECK(std::strcmp(MirrorInput(p[0]), p[1]) == 0);
        CHECK(std::strcmp(MirrorInput(p[1]), p[0]) == 0);
    }
    const char* const kSame[] = { "EJoy__BUTTON_LEFTSHOULDER", "EJoy__BUTTON_RIGHTSHOULDER", "EJoy__AXIS_LEFTTRIGGER",
                                  "EJoy__AXIS_RIGHTTRIGGER", "EJoy__BUTTON_TOUCHPAD", "EJoy__BUTTON_DPADUP", "EJoy__BUTTON_16" };
    for (const char* same : kSame) {
        CHECK(std::strcmp(MirrorInput(same), same) == 0);
    }

    std::printf("padswap_logic_test: %d failure(s)\n", g_fail);
    return g_fail;
}
