// piecemass_logic.h - W2: what a FROZEN broken piece ('crate_destr_a#24') weighs. Its physics does not run, so the engine has no weight to read, and the
// prop index's guess for anything frozen (300 kg a cubic metre of its box) made crate_destr_a#01 108 kg. Running, the engine weighs a piece by its box
// times the density the game's own preset gives the whole: 50 for that crate, and four pieces of the session of 2026-12-19 read 49 to 58.
// Pure; propindex.cpp asks, tests/piecemass_logic_test.cpp runs this. Nothing is written into the engine: a piece that runs keeps the engine's weight.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstring>

#include "propphys_logic.h"

namespace dlvr {
namespace piecemass {

constexpr float kDensity = 50.0f;      // a whole nothing is known of: what most of the game's breakable presets have
constexpr float kMinDensity = 1.0f;    // a preset below it means "not set" (0, and the 0.01 of the concrete block)
constexpr float kMinKg = 0.1f;

// The wholes whose preset has no density: the size of their box (docs/world-list), to share the inventory's weight out by volume.
struct Whole { const char* mesh; float x, y, z; };
inline const Whole* WholeOf(const char* parent)
{
    static const Whole k[] = {
        { "arena_pillar_a_dest", 0.76f, 4.24f, 0.76f }, { "barricade_concrete_block_a", 0.68f, 1.13f, 2.00f }, { "concrete_tube", 1.74f, 1.74f, 1.27f },
        { "dlc_wl_chipboard_a", 2.00f, 1.15f, 0.04f }, { "intr_office_wall_aa", 0.08f, 1.23f, 0.84f }, { "museum_wase_a", 0.44f, 0.24f, 0.43f },
        { "museum_wase_b", 0.39f, 0.38f, 0.39f }, { "museum_wase_c", 0.31f, 0.67f, 0.31f }, { "ot_barrier_c", 2.60f, 0.85f, 0.20f },
        { "ot_pillar_office", 0.83f, 3.27f, 0.83f }, { "roof_cor_0303_ot_t_historic_barrier", 3.29f, 0.85f, 3.31f },
        { "roof_cut_0303_ot_t_historic_barrier", 3.30f, 0.85f, 3.30f }, { "roof_str_0303_ot_t_historic_barrier", 3.31f, 0.85f, 0.20f },
        { "water_dispenser_a", 0.40f, 1.21f, 0.38f },
    };
    for (const Whole& w : k) { if (!std::strcmp(w.mesh, parent)) { return &w; } }
    return nullptr;
}

// 'Crate_Destr_A#24.msh' -> 'crate_destr_a'. False = no piece.
inline bool ParentOf(const char* rawMesh, char* out, size_t n)
{
    if (!propphys::NormMesh(rawMesh, out, n)) { return false; }
    char* at = std::strchr(out, '#');
    if (!at || at == out) { return false; }
    *at = 0;
    return true;
}

// What the engine gave the pieces of a whole that ran: the last one's density counts for the others.
struct Seen {
    static constexpr int kN = 32;
    struct Row { char mesh[64]; float density; } r[kN] = {};
    int n = 0, at = 0;
    const Row* Of(const char* parent) const
    {
        for (int i = 0; i < n; ++i) { if (!std::strcmp(r[i].mesh, parent)) { return &r[i]; } }
        return nullptr;
    }
    void Note(const char* parent, float kg, float vol)
    {
        const float d = vol >= 0.005f ? kg / vol : 0.0f;   // a splinter's box says little
        if (!(d >= kMinDensity && d <= 3000.0f)) { return; }
        Row* row = const_cast<Row*>(Of(parent));
        if (!row) {
            row = &r[at];
            at = (at + 1) % kN;
            if (n < kN) { ++n; }
            std::snprintf(row->mesh, sizeof(row->mesh), "%s", parent);
        }
        row->density = d;
    }
};

struct Out { float kg = 0.0f; const char* how = ""; };
inline Out Guess(const propphys::Table& t, const Seen& seen, const char* parent, const float mn[3], const float mx[3])
{
    Out o;
    const float vol = propphys::BoxVolume(mn, mx);
    const propphys::Lookup l = propphys::Find(t, parent);
    const Whole* w = WholeOf(parent);
    float share = 0.0f, whole = 0.0f;
    if (w && l.family >= 0) {
        const float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { w->x, w->y, w->z };
        whole = propphys::KgFor(t.fam[l.family], a, b);
        share = whole * vol / (w->x * w->y * w->z);
    }
    if (const Seen::Row* s = seen.Of(parent)) { o = { s->density * vol, "as the engine weighed another piece of it" }; }
    else if (l.preset >= 0 && t.preset[l.preset].density >= kMinDensity) { o = { t.preset[l.preset].density * vol, "the game's own density for it" }; }
    else if (share > 0.0f) { o = { share, "its share of the whole" }; }
    else { o = { kDensity * vol, "the usual density of the game's pieces" }; }
    if (whole > 0.0f && o.kg > whole) { o.kg = whole; }
    if (o.kg < kMinKg) { o.kg = kMinKg; }
    return o;
}

}  // namespace piecemass
}  // namespace dlvr
