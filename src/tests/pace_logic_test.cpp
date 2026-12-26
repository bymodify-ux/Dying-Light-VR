// Tests for pace_logic.h - even and uneven pictures.
#include <cmath>
#include <cstdio>
#include "pace_logic.h"

using dlvr::pace::Minute;
static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

int main()
{
    Minute a;   // 90 Hz, held
    for (int i = 0; i < 900; ++i) { a.Add(11.11, 11.11); }
    CHECK(!a.Uneven() && a.held[0] == 900 && std::fabs(a.Fps() - 90.0) < 0.5 && std::fabs(a.Hz() - 90.0) < 0.5);
    Minute b;   // 90 Hz, every third picture late: 67 a second
    for (int i = 0; i < 900; ++i) { b.Add(i % 3 == 2 ? 22.22 : 11.11, i % 3 == 2 ? 22.22 : 11.11); }
    CHECK(b.Uneven() && b.held[1] == 300 && std::fabs(b.Fps() - 67.5) < 0.5 && std::fabs(b.Hz() - 90.0) < 0.5);
    Minute c;   // 45 a second, every picture twice: slow but even
    c.refreshMs = 11.11;
    for (int i = 0; i < 900; ++i) { c.Add(22.22, 22.22); }
    CHECK(!c.Uneven() && c.held[1] == 900);
    c.Next();
    CHECK(c.n == 0 && c.refreshMs == 11.11);
    Minute d;   // rubbish is left out
    d.Add(-1.0, 11.11); d.Add(11.11, 0.0); d.Add(5000.0, 11.11);
    CHECK(d.n == 0 && d.Fps() == 0.0 && d.Share(1) == 0.0);
    if (!g_fail) { std::printf("all pace tests passed\n"); }
    return g_fail ? 1 : 0;
}
