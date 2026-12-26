// propindex_logic_test.cpp - the prop index's pure rules (propindex_logic.h).
#include <cstdio>
#include <initializer_list>
#include <cmath>
#include "../ovr2xr/propindex_logic.h"

using namespace propidx;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }

int main()
{
    // tiles: the player's own, then a ring of eight at kTileRing; together they cover kTileRing + kTileRadius
    float o[3];
    TileOffset(0, o);
    CHECK(o[0] == 0.0f && o[1] == 0.0f && o[2] == 0.0f);
    for (int k = 1; k <= 8; ++k) {
        TileOffset(k, o);
        CHECK(Near(std::sqrt(o[0] * o[0] + o[2] * o[2]), kTileRing, 1e-3f) && o[1] == 0.0f);
    }
    // the ring leaves no gap between neighbouring tiles at the ring (chord < 2 r)
    float a[3], b[3];
    TileOffset(1, a);
    TileOffset(2, b);
    CHECK(std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2])) < 2.0f * kTileRadius);
    // the centre tile reaches the ring tiles (no hole between)
    CHECK(kTileRing < 2.0f * kTileRadius);
    // cells
    CHECK(CellOf(0.0f) == 0 && CellOf(1.99f) == 0 && CellOf(2.0f) == 1 && CellOf(-0.01f) == -1);
    CHECK(CellKey(1, 2, 3) != CellKey(3, 2, 1) && CellKey(-1, 0, 0) != CellKey(1, 0, 0));
    CHECK(CellKey(-1, -1, -1) == CellKey(-1, -1, -1));
    // box distance: inside 0, outside the nearest face, closest point clamped
    const float mn[3] = { 0, 0, 0 }, mx[3] = { 1, 4, 1 };
    float c[3];
    const float pin[3] = { 0.5f, 2.0f, 0.5f };
    CHECK(BoxDist(pin, mn, mx, c) == 0.0f && c[1] == 2.0f);
    const float pside[3] = { 1.3f, 3.0f, 0.5f };   // beside a tall pole, 0.3 m off its side - near anywhere along it
    CHECK(Near(BoxDist(pside, mn, mx, c), 0.3f) && Near(c[0], 1.0f) && Near(c[1], 3.0f));
    const float pcorner[3] = { 2.0f, 5.0f, 1.0f };
    CHECK(Near(BoxDist(pcorner, mn, mx, c), std::sqrt(2.0f)));
    // classification
    CHECK(Classify(1, 4, true) == kRunning && Classify(1, 4, false) == kFrozen);
    CHECK(Classify(0, 4, true) == 0u && Classify(1, 2, true) == 0u && Classify(-1, 4, false) == 0u);
    // the frozen mass guess: a 0.6 x 0.9 x 0.6 drum ~ 97 kg; clamps
    const float dmn[3] = { 0, 0, 0 }, dmx[3] = { 0.6f, 0.9f, 0.6f };
    CHECK(Near(GuessMass(dmn, dmx), 0.324f * kFrozenDensity, 0.01f));
    const float tmx[3] = { 0.01f, 0.01f, 0.01f }, hmx[3] = { 10, 10, 10 };
    CHECK(GuessMass(dmn, tmx) == 1.0f && GuessMass(dmn, hmx) == 2000.0f);
    // prop boxes: a building chunk refused, a pole kept
    const float pole[3] = { 0.3f, 6.0f, 0.3f }, chunk[3] = { 30.0f, 8.0f, 30.0f };
    CHECK(PropBox(dmn, pole) && !PropBox(dmn, chunk));
    const float nan3[3] = { NAN, 0, 0 };
    CHECK(!PropBox(nan3, pole));
    {   // BK2: brick #3825 of test 15 - refused, asked again after a while, and a swap stays a swap
        SwapMemo m;
        CHECK(m.Ask(3825, 1000) == SwapAsk::Try && m.Note(3825, false, 1000) == 1);
        CHECK(m.Ask(3825, 1150) == SwapAsk::Waits && m.Ask(3825, 1000 + kSwapAgainMs - 1) == SwapAsk::Waits);
        CHECK(m.Ask(3825, 1000 + kSwapAgainMs) == SwapAsk::Try && m.Note(3825, false, 4000) == 2);
        CHECK(m.Ask(3826, 1150) == SwapAsk::Try);                     // the block beside it is its own question
        CHECK(m.Note(3825, true, 8000) == 2 && m.Ask(3825, 999999) == SwapAsk::Done);
        for (int i = 0; i < 63; ++i) { m.Note(i, false, 10000 + i); }   // full: the oldest refusal goes, never the swap
        m.Note(5000, false, 20000);
        CHECK(m.Ask(3825, 20001) == SwapAsk::Done && m.Ask(5000, 20001) == SwapAsk::Waits && !m.Find(0) && m.Find(1));
        for (int i = 0; i < 70; ++i) { m.Note(6000 + i, true, 30000 + i); }   // full of swaps: it still takes a new one
        CHECK(m.Ask(6069, 40000) == SwapAsk::Done);
        m.Clear();                                                    // another level: the ids mean other things
        CHECK(m.Ask(3825, 1000000) == SwapAsk::Try && m.Note(-1, false, 1) == 0 && !m.Find(-1));
        CHECK(RefusalTold(1) && RefusalTold(3) && !RefusalTold(4) && RefusalTold(10) && !RefusalTold(11));
    }
    {   // BK1: a 0.4 x 0.2 m block above; held(x) = is something still under this point of it
        const auto stands = [](auto held) {
            FootPt p[256];
            int k = 0;
            for (float x = -0.18f; x < 0.19f; x += 0.04f) { for (float z = -0.08f; z < 0.09f; z += 0.04f) { p[k].x = 10.0f + x; p[k].z = -5.0f + z; p[k].held = held(x, z); ++k; } }
            return StandsWithout(p, k);
        };
        CHECK(!stands([](float, float) { return false; }));                       // a straight stack: the one under it was all it had
        CHECK(!stands([](float x, float) { return x > 0.02f; }));                 // running bond, one of its two taken: its middle hangs over the hole
        CHECK(stands([](float x, float) { return x < -0.1f || x > 0.1f; }));      // three under it, the middle one taken: it bridges
        CHECK(stands([](float x, float) { return x > -0.06f; }));                 // more than half of it still lies on
        CHECK(!stands([](float x, float z) { return x > 0.1f && z > 0.0f; }));    // one corner
        CHECK(stands([](float x, float z) { return (x > 0.1f && z > 0.0f) || (x < -0.1f && z < 0.0f); }));   // two opposite corners
        CHECK(stands([](float, float) { return true; }) && StandsWithout(nullptr, 0));
        CHECK(StackEdge(0, 5) && StackEdge(5, kStackGrid - 1) && !StackEdge(5, 5));
    }
    // sorted insertion with a cap
    int idx[3];
    float dist[3];
    int n = 0;
    CHECK(InsertSorted(idx, dist, n, 3, 10, 0.5f));
    CHECK(InsertSorted(idx, dist, n, 3, 11, 0.2f));
    CHECK(InsertSorted(idx, dist, n, 3, 12, 0.9f));
    CHECK(n == 3 && idx[0] == 11 && idx[1] == 10 && idx[2] == 12);
    CHECK(!InsertSorted(idx, dist, n, 3, 13, 1.5f));            // full, farther than all
    CHECK(InsertSorted(idx, dist, n, 3, 14, 0.1f));             // pushes the farthest out
    CHECK(n == 3 && idx[0] == 14 && idx[1] == 11 && idx[2] == 10);
    // P16: which list, by the map
    CHECK(ListOf(2, false, false) == List::Ours && ListOf(2, true, true) == List::Ours);
    CHECK(ListOf(0, true, false) == List::Game && ListOf(0, false, false) == List::Game);
    CHECK(ListOf(1, true, true) == List::Game);                 // wasteland loads its own list
    CHECK(ListOf(1, true, false) == List::OtherMaps);           // the Slums do not (test 15's brick_a case)
    CHECK(ListOf(1, false, false) == List::Unknown && ListOf(-1, true, true) == List::Unknown);
    CHECK(ListText(List::OtherMaps)[0] == 'N' && ListText(List::Ours)[0] == 'O');
    for (int a : { 1, 0, -1, -2, kNoData3State }) { for (int b : { 1, 0, -1, -2, kNoData3State }) { CHECK((a == b) == (Data3Text(a) == Data3Text(b))); } }
    {
        Once<4> o;
        int x[6];
        CHECK(o.First(&x[0], 1) && !o.First(&x[0], 1) && o.First(&x[0], 2) && !o.First(&x[0], 2));   // the pointer again, another object
        for (int i = 1; i < 5; ++i) { CHECK(o.First(&x[i], i)); }
        CHECK(o.First(&x[0], 1));   // pushed out by four others: told again, never more than that
    }
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
