// gripfirst_logic_test.cpp - gripfirst_logic.h
#include "../ovr2xr/gripfirst_logic.h"
#include <cstdio>
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    gripfirst::Press p;
    CHECK(!p.Step(false, true));                          // near it with an open hand
    CHECK(p.Step(true, true) && p.Step(true, true));      // closed on it
    CHECK(p.Step(true, false) && p.Step(true, false));    // it came off, the hand goes past the shoulder
    CHECK(!p.Step(false, false) && !p.Step(true, false)); // the next press is the holster's
    CHECK(!p.Step(true, true));                           // a hand already closed that comes to it takes nothing
    std::printf("gripfirst: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
