// propsound_logic_test.cpp - propsound_logic.h
#include "../ovr2xr/propsound_logic.h"
#include <cstdio>
using namespace propsound;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    {   // forty hits in one update: four sounds; the next window sounds again
        Gate g;
        int n = 0;
        for (int i = 0; i < 40; ++i) { n += g.Sound(1000); }
        CHECK(n == kPerWindow && !g.Sound(1099) && g.Sound(1100));
    }
    {   // noises keep their gap and take no sound's turn
        Gate g;
        CHECK(g.Noise(1000) && !g.Noise(1399) && g.Noise(1400) && g.Sound(1400));
    }
    {
        const float ok[3] = { 1, 2, 3 }, bad[3] = { 1, NAN, 3 };
        CHECK(Finite3(ok) && !Finite3(bad) && !Finite3(nullptr));
        CHECK(Clamp(2.0f, 0.0f, 1.0f) == 1.0f && Clamp(NAN, 0.0f, 1.0f) == 0.0f && Clamp(-1.0f, 0.0f, 1.0f) == 0.0f);
    }
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
