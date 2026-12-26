// packroom_logic.h: what the backpack counts, with test 17's full pack.
#include <cstdio>
#include "../ovr2xr/packroom_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace packroom;

// the game's own test: +BD18CA cvttss2si, sub used, cmp 1
static bool GameTakes(float size, int used) { return static_cast<int>(size) - used >= 1; }

int main()
{
    Carried c[kMaxCarried];
    CHECK(OnBody(c, kMaxCarried) == 0);                       // empty holsters
    c[0] = { 0x1000, -1, -1 };
    c[1] = { 0x2000, -1, -1 };
    c[2] = { 0x3000, -1, 0 };                                 // in a quick slot: the game does not count it, nor do we
    c[3] = { 0x4000, 2, -1 };
    c[4] = { 0x2000, -1, -1 };                                // the same weapon, also in the hand: once
    CHECK(OnBody(c, kMaxCarried) == 2);
    CHECK(OnBody(c, 1) == 1 && OnBody(c, 0) == 0);

    CHECK(!GameTakes(12.0f, 12));                             // full: refused as the game does
    CHECK(GameTakes(PackSize(12.0f, 2, false), 12));          // two of the 12 hang on the body: room for two
    CHECK(GameTakes(PackSize(12.0f, 2, false), 13));
    CHECK(!GameTakes(PackSize(12.0f, 2, false), 14));         // 12 in the pack itself: full
    CHECK(!GameTakes(PackSize(12.0f, 0, false), 12));         // nothing on the body: the game's own limit, unchanged
    CHECK(GameTakes(PackSize(12.0f, 0, true), 12));           // by hand: always
    CHECK(GameTakes(PackSize(12.0f, 0, true), 400));
    CHECK(PackSize(12.0f, -1, false) == 12.0f);

    // into the satchel: 12 in the pack + the one in the hand = full; 11 + the one = the last place
    CHECK(!FitsIn(12.0f, 13, 1, true));
    CHECK(FitsIn(12.0f, 12, 1, true));
    CHECK(!FitsIn(12.0f, 17, 5, true) && FitsIn(12.0f, 16, 5, true));   // four more on the body change nothing
    CHECK(FitsIn(12.0f, 17, 5, false));                       // it has a quick slot: it takes no place
    CHECK(FitsIn(0.0f, 40, 0, true) && FitsIn(12.0f, -1, 0, true));     // unread: never in the way

    std::printf("packroom_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
