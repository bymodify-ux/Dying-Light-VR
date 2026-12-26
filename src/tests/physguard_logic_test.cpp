// physguard_logic_test.cpp - PF3: dead pointers refused, counted and named by site (physguard_logic.h).
#include <cstdio>
#include <cstring>
#include "../ovr2xr/physguard_logic.h"

using namespace dlvr::physguard;

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

int main()
{
    // ---- every site has its own name; an unknown one is "?" and is not counted ----
    for (int s = 0; s < kSites; ++s) {
        CHECK(std::strcmp(SiteName(s), "?") != 0);
        for (int k = 0; k < s; ++k) { CHECK(std::strcmp(SiteName(s), SiteName(k)) != 0); }
    }
    CHECK(std::strcmp(SiteName(-1), "?") == 0 && std::strcmp(SiteName(kSites), "?") == 0);
    {
        Tally t;
        CHECK(!t.Note(-1) && !t.Note(kSites) && t.Total() == 0 && t.lines == 0);
    }
    // ---- each refusal is counted; the first kPerSiteMax of a site get a line, never more than kLinesMax in all ----
    {
        Tally t;
        unsigned said = 0;
        for (unsigned i = 0; i < kPerSiteMax + 5; ++i) { said += t.Note(kIndexRecord) ? 1u : 0u; }
        CHECK(said == kPerSiteMax);
        CHECK(t.n[kIndexRecord] == kPerSiteMax + 5 && t.Total() == kPerSiteMax + 5);
        CHECK(t.Note(kBlastFrozen));                 // a busy site does not silence another
        for (int s = 0; s < kSites; ++s) { for (int i = 0; i < 100; ++i) { t.Note(s); } }
        CHECK(t.lines <= kLinesMax);
        CHECK(!t.Note(kHoldKept));                   // the run's lines are spent
    }
    // ---- the minute's counts start again, the run's line cap does not ----
    {
        Tally t;
        for (int i = 0; i < 3; ++i) { t.Note(kImpaleCache); }
        t.Note(kHoldKept);
        CHECK(t.n[kImpaleCache] == 3 && t.n[kHoldKept] == 1 && t.Total() == 4);
        const unsigned lines = t.lines;
        t.EndMinute();
        CHECK(t.Total() == 0 && t.lines == lines && t.run[kImpaleCache] == 3);
    }
    std::printf("physguard_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
