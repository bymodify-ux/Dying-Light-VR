// pilelayer_logic.h - is a placed prop BURIED in its pile? (PROPS PL1; Jay 2026-12-23: "OPEN = nothing rests on it and a hand can reach it; BURIED =
// everything else"). Pure lookup in the GENERATED pile_layers.inc (tools/propphys/gen_pilelayers.py, from the map files). tests/pilelayer_logic_test.cpp.
//   Buried(level, mesh, pos) - level = ILevel::GetLevelName, pos = the object's own origin WHERE THE MAP PLACED IT (ask once, while it is still frozen
// there, and keep the answer). False for anything unknown: another map, a moved prop, a spawned one. The table says how the map starts; when what lay
// on a prop leaves, freeing it is the caller's.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "propphys_logic.h"   // NormMesh

namespace pilelayer {

struct Row { uint16_t x, y, z, mesh; };
struct Map { const char* level; float org[3]; const Row* rows; int n; };
#include "pile_layers.inc"
constexpr float kStepM = 0.02f;   // = STEP
constexpr int kNear = 2;          // = NEAR: found again within 4 cm

inline uint16_t MeshHash(const char* norm)
{
    uint32_t h = 2166136261u;
    for (; *norm; ++norm) { h = (h ^ static_cast<unsigned char>(*norm)) * 16777619u; }
    return static_cast<uint16_t>(h ^ (h >> 16));
}

inline bool Buried(const char* level, const char* mesh, const float pos[3])
{
    char n[96];
    if (!level || !pos || !::dlvr::propphys::NormMesh(mesh, n, sizeof(n))) { return false; }
    const Map* m = nullptr;
    for (const Map& k : kMaps) { if (!std::strcmp(k.level, level)) { m = &k; } }
    if (!m) { return false; }
    int q[3];
    for (int a = 0; a < 3; ++a) {
        const float v = std::floor((pos[a] - m->org[a]) / kStepM + 0.5f);
        if (!(v >= 0.0f && v <= 65535.0f)) { return false; }   // NaN too
        q[a] = static_cast<int>(v);
    }
    int lo = 0, hi = m->n;
    while (lo < hi) { const int mid = (lo + hi) / 2; if (m->rows[mid].x < q[0] - kNear) { lo = mid + 1; } else { hi = mid; } }
    const uint16_t h = MeshHash(n);
    for (; lo < m->n && m->rows[lo].x <= q[0] + kNear; ++lo) {
        const Row& r = m->rows[lo];
        if (r.mesh == h && std::abs(r.y - q[1]) <= kNear && std::abs(r.z - q[2]) <= kNear) { return true; }
    }
    return false;
}

}  // namespace pilelayer
