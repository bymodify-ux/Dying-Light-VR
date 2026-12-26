// propsound_pick_test.cpp - propsound_pick.h over the generated propsound_table.inc
#include "../ovr2xr/propsound_pick.h"
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace propsound;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Is(const char* mesh, const char* cls) { return std::strcmp(kPsClasses[ClassOf(mesh)].name, cls) == 0; }
static bool Listed(const char* n) { for (const char* s : kPsSamples) { if (s == n || !std::strcmp(s, n)) { return true; } } return false; }

int main()
{
    // the table: sorted, every index inside, every class with a choice of samples
    for (int i = 1; i < Count(kPsMeshes); ++i) { CHECK(std::strcmp(kPsMeshes[i - 1].name, kPsMeshes[i].name) < 0); }
    for (const NameRow& r : kPsMeshes) { CHECK(r.cls >= 0 && r.cls < Count(kPsClasses)); }
    for (const NameRow& r : kPsTokens) { CHECK(r.cls >= 0 && r.cls < Count(kPsClasses)); }
    for (const SetRow& s : kPsSets) { CHECK(s.n >= 2 && s.first >= 0 && s.first + s.n <= Count(kPsSamples)); }
    for (const ClassRow& c : kPsClasses) { for (int s : c.set) { CHECK(s >= 0 && s < Count(kPsSets)); } }

    // Jay's own examples
    CHECK(Is("barrel_a", "metal_barrel") && Is("data/x/Barrel_A.msh", "metal_barrel") && Is("brick_a", "stone") && Is("tire_a", "tyre"));
    // names no table has: the tokens, then a material word, then the thud
    CHECK(Is("new_bucket_metal_zz", "metal_bucket") && Is("zz_qq_steel", "sheet_metal") && Is("zz_qq_wooden", "wooden_crate") && Is("zz_qq", "default"));
    CHECK(Is(nullptr, "default") && Is("", "default"));

    // every mesh, every way of hitting: a name of the table, never the same twice running, sane numbers
    PickState st;
    unsigned roll = 1;
    for (const NameRow& r : kPsMeshes) {
        for (int by = 0; by < 3; ++by) {
            const char* last = nullptr;
            for (int i = 0; i < 6; ++i) {
                Pick p{};
                roll = roll * 1664525u + 1013904223u;
                CHECK(PropSoundPick(r.name, by, 6.0f, 10.0f, roll, &p, &st) || !std::strcmp(kPsClasses[r.cls].name, "paper"));
                if (!p.name) { continue; }
                CHECK(Listed(p.name) && p.name != last);
                CHECK(p.vol > 0.0f && p.vol <= 1.0f && p.pitch > 0.7f && p.pitch < 1.25f && p.minM >= 1.5f && p.minM <= 6.0f);
                last = p.name;
            }
        }
    }
    {   // every variant of a set comes up
        PickState s2;
        const SetRow& s = kPsSets[kPsClasses[ClassOf("barrel_a")].set[0]];
        bool seen[16] = {};
        for (unsigned i = 0; i < 200; ++i) { Pick p{}; PropSoundPick("barrel_a", 0, 5, 20, i * 7919u, &p, &s2); for (int k = 0; k < s.n; ++k) { seen[k] |= p.name == kPsSamples[s.first + k]; } }
        for (int k = 0; k < s.n; ++k) { CHECK(seen[k]); }
    }
    // heavier or faster: never quieter, never higher, never heard less far
    for (int c = 0; c < Count(kPsClasses); ++c) {
        const char* mesh = nullptr;
        for (const NameRow& r : kPsMeshes) { if (r.cls == c) { mesh = r.name; break; } }
        if (!mesh) { continue; }
        for (int by = 0; by < 3; ++by) {
            for (float kg = 0.1f; kg < 400.0f; kg *= 1.7f) {
                for (float v = 0.2f; v < 25.0f; v += 0.6f) {
                    Pick a{}, f{}, h{};
                    PropSoundPick(mesh, by, v, kg, 5, &a); PropSoundPick(mesh, by, v + 0.6f, kg, 5, &f); PropSoundPick(mesh, by, v, kg * 1.7f, 5, &h);
                    CHECK(f.vol >= a.vol - 1e-6f && h.vol >= a.vol - 1e-6f);
                    if (a.name) { CHECK(f.pitch <= a.pitch + 1e-6f && h.pitch <= a.pitch + 1e-6f); }
                    CHECK(PropNoiseM(mesh, v + 0.6f, kg) >= PropNoiseM(mesh, v, kg) && PropNoiseM(mesh, v, kg * 1.7f) >= PropNoiseM(mesh, v, kg));
                }
            }
        }
    }
    // against flesh softer than against the ground, rolling softer still; a thump for a barrel, none for a carton
    Pick w{}, f{}, r{}, t{};
    CHECK(PropSoundPick("barrel_a", 0, 7, 20, 3, &w) && PropSoundPick("barrel_a", 1, 7, 20, 3, &f) && PropSoundPick("barrel_a", 2, 7, 20, 3, &r));
    CHECK(w.vol > f.vol && f.vol > r.vol);
    CHECK(PropFleshPick("barrel_a", 7, 20, 3, &t) && Listed(t.name) && !PropFleshPick("newspaper_a", 7, 20, 3, &t) && !PropFleshPick("barrel_a", 1, 20, 3, &t));
    // set down, not a number, nowhere to write: silent
    CHECK(!PropSoundPick("barrel_a", 0, 0.5f, 20, 3, &w) && !PropSoundPick("barrel_a", 0, NAN, 20, 3, &w) && !PropSoundPick("barrel_a", 0, 5, 20, 3, nullptr));
    CHECK(PropNoiseM("barrel_a", NAN, 20) == 0.0f && PropNoiseM("barrel_a", 8, NAN) == 0.0f);

    // what the enemies hear: a throw about 10 m, a roof 25-30 m, paper and a slow touch nothing
    const float thrown = PropNoiseM("barrel_a", 6, 20), roof = PropNoiseM("barrel_a", 14, 20), block = PropNoiseM("concrete_block_a", 14, 16);
    CHECK(thrown >= 8.0f && thrown <= 13.0f && roof >= 25.0f && roof <= 30.0f && block >= 25.0f && block <= 30.0f);
    CHECK(PropNoiseM("barrel_a", 2, 20) == 0.0f && PropNoiseM("newspaper_a", 14, 20) == 0.0f && PropNoiseM("cardboard_a", 14, 5) == 0.0f);
    std::printf("barrel thrown %.1f m, off a roof %.1f m, block off a roof %.1f m\n", thrown, roof, block);
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
