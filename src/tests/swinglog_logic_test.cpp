// swinglog_logic.h: which per-swing detail lines are news, and the minute summary of the rest.
#include <cstdio>
#include <cstring>
#include "../ovr2xr/swinglog_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace swinglog;
int main()
{
    // a path: news only with nothing recorded or a tracking loss
    CHECK(PathNews(0, 0) && PathNews(-1, 0) && PathNews(12, 1) && !PathNews(12, 0));
    // the armed line: the first, a new reach, never a wobble under 1 cm
    Armed a;
    CHECK(a.News(0.120f));
    CHECK(!a.News(0.120f) && !a.News(0.125f) && !a.News(0.111f));
    CHECK(a.News(1.655f) && !a.News(1.655f));
    CHECK(a.News(0.120f));
    CHECK(a.News(NAN) && a.News(0.120f));
    // the minute: the first call starts the clock; nothing to say = never due
    Minute m;
    CHECK(!m.Due(1000));
    CHECK(!m.Due(70000));   // a minute, but nothing counted
    m.Path(12, 0.40f);
    m.Path(8, 0.55f);
    m.Ud(10, 40.0, 90.0f);
    m.Ud(20, 60.0, 120.0f);
    m.Ud(0, 0.0, 0.0f);
    m.Arm(0.30f);
    m.Arm(0.55f);
    CHECK(m.Count() == 7);
    CHECK(!m.Due(60999));
    CHECK(m.Due(61000));
    char s[512];
    const int w = m.Take(61000, s, sizeof(s));
    CHECK(w > 0);
    CHECK(std::strstr(s, "SUMMARY 60 s") == s);
    CHECK(std::strstr(s, "candidate paths 2, 20 segment(s)") != nullptr && std::strstr(s, "largest share 0.55") != nullptr);
    CHECK(std::strstr(s, "U-d agreement 2 swing(s) mean 50.0 deg max 120.0 deg, 1 not measured") != nullptr);
    CHECK(std::strstr(s, "armed again at the same reach 2, ray 0.300..0.550 m") != nullptr);
    // taken: empty again, the clock from then
    CHECK(m.Count() == 0 && m.since == 61000 && !m.Due(200000));
    m.Arm(0.3f);
    CHECK(!m.Due(120999) && m.Due(121000));
    char t[8];
    m.Take(121000, t, sizeof(t));
    CHECK(std::strlen(t) == 7);   // cut, never past the end
    std::printf("swinglog_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
