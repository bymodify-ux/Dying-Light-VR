// gun_hulls.h - every gun as a few boxes (gun_hulls_table.inc, tools/weaponphys/gun_hulls.py): the shape a held gun stops on walls and
// bodies with (weaponbody.cpp). The fine 5 mm boxes (gun_shapes.h) stay the left hand's. Include once per file that needs the table.
#pragma once
#include <cctype>
#include <cstring>

struct GunHullBox { float lo[3], hi[3]; const char* part; };   // the gun's model frame; part = a geometry node (nullptr: always solid)
namespace dlvr { struct GunHull { const char* mesh; const char* frame; int first, n; }; using ::GunHullBox; }
using dlvr::GunHull;
#include "gun_hulls_table.inc"

namespace dlvr {
inline const GunHull* FindGunHull(const char* normMesh)   // lower case, no .msh / _hq (twohand::NormMesh)
{
    for (int i = 0; normMesh && i < kGunHullsN; ++i) { if (!std::strcmp(kGunHulls[i].mesh, normMesh)) { return &kGunHulls[i]; } }
    return nullptr;
}
}  // namespace dlvr
