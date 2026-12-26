// piecemass_logic_test.cpp - W2: what a frozen broken piece weighs (piecemass_logic.h over the generated propphys_table.inc).
#include <initializer_list>
#include "../ovr2xr/piecemass_logic.h"
#include "../ovr2xr/propindex_logic.h"
#include "../ovr2xr/propphys_table.inc"

using namespace dlvr;
#define N(a) static_cast<int>(sizeof(a) / sizeof((a)[0]))
static const propphys::Table KPP = { kPpMaterials, N(kPpMaterials), kPpParts, N(kPpParts), kPpFamilies, N(kPpFamilies), kPpTokens, N(kPpTokens), kPpPresets, N(kPpPresets), kPpMeshes, N(kPpMeshes) };
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static float Was(float x, float y, float z) { const float a[3] = {}, b[3] = { x, y, z }; return propidx::GuessMass(a, b); }
static float Now(const piecemass::Seen& s, const char* mesh, float x, float y, float z, const char** how = nullptr)
{
    char p[96];
    if (!piecemass::ParentOf(mesh, p, sizeof(p))) { return -1.0f; }
    const float a[3] = {}, b[3] = { x, y, z };
    const piecemass::Out o = piecemass::Guess(KPP, s, p, a, b);
    if (how) { *how = o.how; }
    return o.kg;
}

int main()
{
    piecemass::Seen none;
    // the pieces of the brief, their boxes from the session's log and the world list: before -> after
    struct Row { const char* mesh; float x, y, z, lo, hi; };
    const Row rows[] = {
        { "crate_destr_a#01.msh", 0.83f, 0.46f, 0.93f, 15.0f, 20.0f }, { "crate_destr_a#24.msh", 0.76f, 0.13f, 0.94f, 4.0f, 5.5f },
        { "crate_destr_a#25.msh", 0.22f, 1.04f, 0.31f, 3.0f, 4.2f }, { "crate_destr_a#12.msh", 0.78f, 0.28f, 0.05f, 0.4f, 0.7f },
        { "ot_pillar_office#09.msh", 0.30f, 0.85f, 0.30f, 8.0f, 12.0f }, { "ot_pillar_office#04.msh", 0.55f, 0.81f, 0.21f, 10.0f, 15.0f },
        { "ot_pillar_office#01.msh", 0.83f, 3.23f, 0.83f, 280.0f, 300.0f }, { "intr_office_wall_aa#04.msh", 0.02f, 0.48f, 0.44f, 0.6f, 1.5f },
        { "intr_office_wall_aa#01.msh", 0.08f, 1.23f, 0.84f, 15.0f, 20.0f }, { "ot_barrier_c#03", 0.94f, 0.76f, 0.17f, 3.0f, 5.0f },
    };
    for (const Row& r : rows) {
        const char* how = "";
        const float was = Was(r.x, r.y, r.z), now = Now(none, r.mesh, r.x, r.y, r.z, &how);
        std::printf("%-28s %6.1f -> %5.1f kg (%s)\n", r.mesh, was, now, how);
        CHECK(now >= r.lo && now <= r.hi && now <= was);
    }
    // the engine's own weights of the session, pieces that ran: the rule comes within a quarter of them
    const struct { const char* mesh; float x, y, z, kg; } ran[] = {
        { "crate_destr_a#17", 0.22f, 1.16f, 0.32f, 4.0f }, { "crate_destr_a#16", 0.57f, 0.06f, 0.90f, 1.6f },
        { "crate_destr_a#10", 0.04f, 0.19f, 0.90f, 0.4f }, { "crate_destr_a#18", 0.25f, 1.01f, 0.27f, 3.4f },
        { "crate_b#03", 0.91f, 0.19f, 0.48f, 4.2f }, { "crate_b#02", 0.42f, 0.19f, 0.28f, 1.1f },
    };
    for (const auto& r : ran) { const float k = Now(none, r.mesh, r.x, r.y, r.z); CHECK(std::fabs(k - r.kg) <= 0.25f * r.kg); }
    // once a piece of a whole has run, its brothers go by the engine (an older session had every piece at half the weight)
    piecemass::Seen s;
    s.Note("crate_destr_a", 2.1f, 0.22f * 1.16f * 0.32f);
    CHECK(std::fabs(Now(s, "crate_destr_a#24", 0.76f, 0.13f, 0.94f) - 2.4f) < 0.15f && std::fabs(Now(s, "crate_destr_a#01", 0.83f, 0.46f, 0.93f) - 9.2f) < 0.3f);
    CHECK(Now(s, "crate_b#03", 0.91f, 0.19f, 0.48f) > 4.0f);             // another whole: not touched
    s.Note("crate_b", 0.3f, 0.001f); s.Note("crate_b", 0.0f, 0.1f); s.Note("crate_b", 1e6f, 0.1f);
    CHECK(!s.Of("crate_b") && s.n == 1);
    for (int i = 0; i < 40; ++i) { char n[16]; std::snprintf(n, sizeof(n), "w%d", i); s.Note(n, 1.0f, 0.1f); }
    CHECK(s.n == piecemass::Seen::kN && !s.Of("w0") && s.Of("w39"));
    // never more than the whole, never nothing; a whole nobody knows
    s = piecemass::Seen{};
    s.Note("ot_barrier_c", 100.0f, 0.1f);
    CHECK(std::fabs(Now(s, "ot_barrier_c#01", 2.61f, 0.90f, 0.38f) - 15.0f) < 0.1f);
    CHECK(Now(none, "crate_destr_a#21", 0.001f, 0.001f, 0.001f) == piecemass::kMinKg);
    CHECK(std::fabs(Now(none, "qqq_zzz#03", 1.0f, 1.0f, 0.1f) - 5.0f) < 0.01f);
    // only pieces
    char p[96];
    CHECK(!piecemass::ParentOf("crate_destr_a.msh", p, sizeof(p)) && !piecemass::ParentOf("barrel_a", p, sizeof(p)) && !piecemass::ParentOf("#01", p, sizeof(p)) && !piecemass::ParentOf("", p, sizeof(p)));
    CHECK(piecemass::ParentOf("Crate_Destr_A#24.MSH", p, sizeof(p)) && !std::strcmp(p, "crate_destr_a"));
    // every whole of the share list is in the inventory, with a weight
    for (const char* w : { "arena_pillar_a_dest", "barricade_concrete_block_a", "concrete_tube", "dlc_wl_chipboard_a", "intr_office_wall_aa", "museum_wase_a", "museum_wase_b", "museum_wase_c",
                           "ot_barrier_c", "ot_pillar_office", "roof_cor_0303_ot_t_historic_barrier", "roof_cut_0303_ot_t_historic_barrier", "roof_str_0303_ot_t_historic_barrier", "water_dispenser_a" }) {
        const propphys::Lookup l = propphys::Find(KPP, w);
        CHECK(piecemass::WholeOf(w) && l.mesh >= 0 && l.family >= 0);
    }
    std::printf("piecemass_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
