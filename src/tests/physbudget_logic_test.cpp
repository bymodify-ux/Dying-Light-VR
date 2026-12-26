// physbudget_logic_test.cpp - PO3: the physics update's budget (physbudget_logic.h).
#include <cstdio>
#include "../ovr2xr/physbudget_logic.h"

using namespace pbudget;

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

int main()
{
    // ---- a scan waits while the update is over budget, but never more than kMaxWait updates in a row ----
    {
        int w = 0;
        CHECK(MayRun(500.0, w) && w == 0);
        CHECK(!MayRun(2500.0, w) && w == 1);
        CHECK(!MayRun(2500.0, w) && w == 2);
        CHECK(MayRun(2500.0, w) && w == 0);        // waited enough: it runs, over budget or not
        CHECK(!MayRun(2001.0, w) && w == 1);
        CHECK(MayRun(1999.0, w) && w == 0);        // under budget: runs and forgets the wait
        CHECK(MayRun(2000.0, w));                  // exactly the budget is not over it
    }
    // ---- an overrun is put down to the dearest part ----
    {
        const double parts[kParts] = { 10.0, 300.0, 2500.0, 40.0, 0.0, 120.0, 0.0, 0.0 };
        CHECK(Cause(parts, kParts) == 2);
        const double none[3] = { 0.0, 0.0, 0.0 };
        CHECK(Cause(none, 3) == -1);
        Minute m;
        CHECK(!EndUpdate(m, 1500.0, parts, kParts));
        CHECK(EndUpdate(m, 3000.0, parts, kParts));
        CHECK(m.updates == 2 && m.over == 1 && m.cause[2] == 1 && m.worstUs == 3000.0);
        const double imp[kParts] = { 0.0, 0.0, 100.0, 4000.0 };
        CHECK(EndUpdate(m, 4300.0, imp, kParts) && m.cause[3] == 1 && m.over == 2 && m.worstUs == 4300.0);
    }
    std::printf("physbudget_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
