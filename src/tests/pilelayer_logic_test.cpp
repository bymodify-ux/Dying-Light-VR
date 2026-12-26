// pilelayer_logic_test.cpp - pilelayer_logic.h over the generated pile_layers.inc
#include "../ovr2xr/pilelayer_logic.h"
#include <chrono>
#include <cmath>
#include <cstdio>
using namespace pilelayer;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    size_t bytes = 0;
    for (const Map& m : kMaps) {
        CHECK(m.n > 0);
        for (int i = 1; i < m.n; ++i) { CHECK(m.rows[i - 1].x <= m.rows[i].x); }
        bytes += sizeof(Row) * static_cast<size_t>(m.n);
    }
    // the hash is the generator's: fnv16("tire_a"), and tyres are in the Slums' table
    const uint16_t tyre = MeshHash("tire_a");
    const Map& s = kMaps[0];
    int tyres = 0, found = 0, moved = 0, other = 0;
    for (int i = 0; i < s.n; ++i) {
        if (s.rows[i].mesh != tyre) { continue; }
        ++tyres;
        const float at[3] = { s.org[0] + s.rows[i].x * kStepM + 0.004f, s.org[1] + s.rows[i].y * kStepM - 0.004f, s.org[2] + s.rows[i].z * kStepM };
        const float up[3] = { at[0], at[1] + 400.0f, at[2] };
        found += Buried("slums", "Tire_A.msh", at);
        moved += Buried("slums", "tire_a", up);
        other += Buried("slums", "no_such_mesh", at) + Buried("old_town", "tire_a", up) + Buried("wasteland", "tire_a", at);
    }
    CHECK(tyres > 100 && found == tyres && moved == 0 && other == 0);
    const float nan[3] = { NAN, 0, 0 }, far[3] = { 1e9f, 0, 0 };
    CHECK(!Buried("slums", "tire_a", nan) && !Buried("slums", "tire_a", far) && !Buried(nullptr, "tire_a", far) && !Buried("slums", nullptr, far) && !Buried("slums", "tire_a", nullptr));
    // the cost, printed: every row asked for by its own place
    const auto t0 = std::chrono::steady_clock::now();
    int n = 0, sink = 0;
    for (int r = 0; r < 20; ++r) {
        for (int i = 0; i < s.n; ++i, ++n) {
            const float at[3] = { s.org[0] + s.rows[i].x * kStepM, s.org[1] + s.rows[i].y * kStepM, s.org[2] + s.rows[i].z * kStepM };
            sink += Buried("slums", "tire_a", at);
        }
    }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / n;
    std::printf("%zu bytes, %d buried tyres in the Slums, %.3f us a lookup (unoptimised build; %d)\n", bytes, tyres, us, sink);
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
