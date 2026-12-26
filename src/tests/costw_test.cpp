// costw_logic.h (the [COST-W] line) and wbody::ShapeIndex: the same shape as the old walk through the list, and how much sooner.
#include <chrono>
#include <cstdio>
#include <cstring>
#include "../ovr2xr/costw_logic.h"
#include "../ovr2xr/weaponbody_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

struct Name { int id, bone, k; float pad[17]; };   // the size of weaponbody.cpp's Seen
static Name g_l[320];
static wbody::ShapeIndex<320> g_ix;
static bool Same(const Name& a, const Name& b) { return a.id == b.id && a.bone == b.bone && a.k == b.k; }
static int Walk(const Name& w, int n) { for (int i = 0; i < n; ++i) { if (Same(g_l[i], w)) { return i; } } return -1; }
static int Find(const Name& w) { for (int i = g_ix.First(w.id, w.bone, w.k); i >= 0; i = g_ix.next[i]) { if (Same(g_l[i], w)) { return i; } } return -1; }
static unsigned g_seed = 7;
static int Rnd(int n) { g_seed = g_seed * 1664525u + 1013904223u; return static_cast<int>((g_seed >> 8) % static_cast<unsigned>(n)); }

int main()
{
    costw::Row r[3] = { { "Small", 10, 1000, 300 }, { "Never", 0, 0, 0 }, { "Big", 2, 50000, 40000 } };
    char s[200];
    CHECK(costw::Line(r, 3, 1.0e7, s, sizeof(s)) == 2);
    CHECK(!std::strcmp(s, " | Big 2 x 2500.0 us (worst 4000) | Small 10 x 10.0 us (worst 30)"));
    CHECK(costw::Line(r, 3, 1.0e7, s, 40) == 1 && !std::strcmp(s, " | Big 2 x 2500.0 us (worst 4000)"));   // whole rows only
    CHECK(costw::Line(r, 3, 1.0e7, s, 5) == 0 && !s[0]);

    // random lists, the same name twice in many of them
    for (int t = 0; t < 400; ++t) {
        const int n = Rnd(321);
        g_ix.Clear();
        for (int i = 0; i < n; ++i) { g_l[i] = Name{ Rnd(6) * 977, Rnd(20), Rnd(3), {} }; g_ix.Put(i, g_l[i].id, g_l[i].bone, g_l[i].k); }
        bool same = true;
        for (int q = 0; q < 400; ++q) { const Name w = { Rnd(7) * 977, Rnd(21), Rnd(3), {} }; same = same && Walk(w, n) == Find(w); }
        CHECK(same);
    }
    // one update: every shape looks itself up in the last update's list
    for (int bodies = 1; bodies <= 16; bodies *= 2) {
        const int n = bodies * 20;
        long long sum[2] = {};
        double us[2] = {};
        for (int way = 0; way < 2; ++way) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int rep = 0; rep < 2000; ++rep) {
                if (way) { g_ix.Clear(); }
                for (int i = 0; i < n; ++i) { if (!way || rep == 0) { g_l[i].id = 1000 + i / 20 * 37; g_l[i].bone = i % 20; g_l[i].k = 0; } if (way) { g_ix.Put(i, g_l[i].id, g_l[i].bone, 0); } }
                for (int i = 0; i < n; ++i) { sum[way] += way ? Find(g_l[i]) : Walk(g_l[i], n); }
            }
            us[way] = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000.0;
        }
        CHECK(sum[0] == sum[1]);
        std::printf("%2d bodies, %3d shapes: the walk %.1f us an update, the index %.1f us\n", bodies, n, us[0], us[1]);
    }
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
