// quietlog_logic.h: repeated lines counted and said once a minute; which [TWOHAND] presses are news.
#include <cstdio>
#include "../ovr2xr/quietlog_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace quietlog;
int main()
{
    Quiet<2> q;
    CHECK(q.Total() == 0 && !q.Due(5000));   // starts the clock
    CHECK(!q.Due(70000));                    // a minute, nothing counted
    q.Count(0); q.Count(1); q.Count(1); q.Count(2); q.Count(-1);   // out of range: ignored
    CHECK(q.Total() == 3 && q.n[0] == 1 && q.n[1] == 2);
    CHECK(q.Due(70000));
    q.Reset(70000);
    CHECK(q.Total() == 0 && q.since == 70000);
    q.Count(0);
    CHECK(!q.Due(129999) && q.Due(130000));
    // the twohand rule
    CHECK(TwoHandPressNews(true, false, true));    // a grab
    CHECK(TwoHandPressNews(false, true, true));    // the reload's press
    CHECK(TwoHandPressNews(false, false, false));  // refused with a weapon in hand
    CHECK(!TwoHandPressNews(false, false, true));  // refused, no two-handed weapon: quiet
    // holster edges: only an exit with the pose lost is a line
    CHECK(HolsterEdgeNews(true, false) && !HolsterEdgeNews(true, true) && !HolsterEdgeNews(false, false) && !HolsterEdgeNews(false, true));
    // finger window: the first, a live flip either way, a minute
    CHECK(FingerWindowDue(1000, 1000, true, -1));
    CHECK(!FingerWindowDue(30000, 1000, true, 1) && FingerWindowDue(30000, 1000, false, 1) && FingerWindowDue(30000, 1000, true, 0));
    CHECK(!FingerWindowDue(60999, 1000, true, 1) && FingerWindowDue(61000, 1000, true, 1));
    std::printf("quietlog_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
