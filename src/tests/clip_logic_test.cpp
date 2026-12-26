// clip_logic_test.cpp - clip_logic.h
#include "../ovr2xr/clip_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace clip;
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    // B hammered all the time: one clip, then 2 s nothing, then the next
    Gate g;
    int started = 0;
    uint64_t over = 0, second = 0;
    for (uint64_t t = 100; t < 30000; t += 100) {
        if (started && g.busy && over == 0 && t >= 10400) { Over(g, t); over = t; }
        if (Press(g, t)) { ++started; if (started == 2) { second = t; } }
    }
    CHECK(started == 2 && second - over == kPauseMs);
    // how many pictures a 10 s clip gets, by what the game draws a second
    for (double hz : { 30.0, 45.0, 60.0, 61.2, 66.0, 72.0, 90.0, 120.0 }) {
        Pace p;
        int n = 0;
        for (int i = 0; i < static_cast<int>(hz * 10); ++i) { n += Take(p, i / hz + (i % 3 - 1) * 0.0008); }
        const double want = hz < 60.0 ? hz * 10 : 600.0;
        std::printf("%.1f a second: %d pictures\n", hz, n);
        CHECK(n >= want * 0.97 && n <= want * 1.02);
    }
    // the part of the picture: 16:9, even, inside the left eye
    for (auto s : { Part{ 0, 0, 4960, 2480 }, Part{ 0, 0, 2480, 2480 }, Part{ 0, 0, 4000, 2200 }, Part{ 0, 0, 2016, 2240 }, Part{ 0, 0, 6000, 1500 } }) {
        const Part p = PartOf(s.w, s.h);
        const int eye = s.w > s.h * 3 / 2 ? s.w / 2 : s.w;
        CHECK(p.x >= 0 && p.y >= 0 && p.x + p.w <= eye && p.y + p.h <= s.h && !((p.x | p.y | p.w | p.h) & 1) && std::fabs(static_cast<float>(p.w) / p.h - 16.0f / 9.0f) < 0.01f);
    }
    // the sound: no gap, no overlap, never past the end, from before the first picture cut off
    const int64_t end = 10 * kHz;
    CHECK(Place(0, -1000, 480, end).n == 0 && Place(0, -100, 480, end).skip == 100 && Place(0, -100, 480, end).n == 380);
    CHECK(Place(4800, 4810, 480, end).silence == 0 && Place(4800, 4700, 480, end).n == 480 && Place(4800, 9600, 480, end).silence == 4800);
    CHECK(Place(end - 100, end - 100, 480, end).n == 100 && Place(end, end + 50, 480, end).n == 0);
    const Put far_ = Place(end - 100, end + 5000, 480, end);
    CHECK(far_.silence == 100 && far_.n == 0);
    std::printf("clip_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
