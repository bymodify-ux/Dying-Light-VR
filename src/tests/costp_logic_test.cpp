// costp_logic_test.cpp - costp_logic.h (PERF-P): the sums, the order, and a line that is never cut in an entry.
#include "../ovr2xr/costp_logic.h"
#include <cmath>
#include <cstring>
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    static const char* const a = "scan", * const b = "hold", * const c = "never";
    costp::Table t;
    const int ia = t.Of(a), ib = t.Of(b), ic = t.Of(c);
    CHECK(ia == 0 && ib == 1 && ic == 2 && t.Of(a) == 0 && t.n == 3);
    t.Add(ia, 10.0); t.Add(ia, 30.0); t.Add(ib, 100.0);
    t.Add(-1, 5.0); t.Add(99, 5.0); t.Add(ib, -1.0); t.Add(ib, std::nan(""));
    CHECK(t.s[ia].calls == 2 && t.s[ia].sumUs == 40.0 && t.s[ia].worstUs == 30.0 && t.s[ib].calls == 1);
    char out[512];
    CHECK(t.Text(out, sizeof(out), 10) == 2);
    CHECK(!std::strcmp(out, "hold 1 x 100.0 us (worst 100) = 10.0, scan 2 x 20.0 us (worst 30) = 4.0"));
    char small_[50];
    CHECK(t.Text(small_, sizeof(small_), 10) == 1 && !std::strcmp(small_, "hold 1 x 100.0 us (worst 100) = 10.0"));
    CHECK(t.Text(out, sizeof(out), 0) == 2);   // no update: no division by nothing
    t.Clear();
    CHECK(t.n == 3 && t.Of(b) == ib && t.Text(out, sizeof(out), 10) == 0 && !out[0]);
    static char names[40][8];
    costp::Table f;
    int full = 0;
    for (int i = 0; i < 40; ++i) { std::snprintf(names[i], sizeof(names[i]), "n%d", i); full += f.Of(names[i]) < 0; }
    CHECK(f.n == costp::kMax && full == 40 - costp::kMax);
    std::printf("costp_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
