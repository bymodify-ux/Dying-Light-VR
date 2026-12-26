// physbody_logic.h - P1: the PHYSICS side of the body contract. One adapter over the two inventories the other departments keep:
//   WEAPONS' weaponphys (weaponphys_logic.h + weaponphys_table.inc): a weapon mesh -> its body of parts along the shaft;
//   PROPS'   propphys   (propphys_logic.h   + propphys_table.inc):   a prop mesh -> its family, real mass and parts in its box.
// physdmg / impact ask HERE what struck (the part, its material, cut / pierce / blunt, keenness) and how much mass is behind the
// contact - never the tables directly, so a table change is one place. Pure: no Windows, no logging, no globals.
// Tests: src/tests/physbody_logic_test.cpp (against the real generated tables).
//
// THE MASS RULE (P1, decided 2026-12-13 on test 29's evidence): the catalogue body WINS when it knows the mesh. The engine's weights are
// game-scale (a machete 0.29 kg, a knife 0.20) while the catalogue's are real (0.55, 0.20-0.45) and its parts' masses add up to them -
// mixing the two would make one weapon "heavy" only because its number came from the other scale. WEAPONS decides the 8 weapons whose
// engine and catalogue weights differ more than 2x (rebar 1.4 vs 6.5 kg) in their own table; the engine weight is logged beside it.
#pragma once
#include <cmath>
#include "physdmg_logic.h"
#include "weaponphys_logic.h"
#include "propphys_logic.h"

namespace physbody {

namespace wp = ::dlvr::weaponphys;
namespace pp = ::dlvr::propphys;

// ---- weapons ----
struct WeaponTables {
    const wp::BodyRow* body; unsigned nBody;
    const wp::PartRow* part; unsigned nPart;
    const wp::MaterialRow* mat; unsigned nMat;
};

// The composed body of a (twohand::NormMesh-normalised) weapon mesh. false = the catalogue does not know it.
inline bool WeaponBody(const WeaponTables& t, const char* normMesh, wp::Body& out)
{
    const int i = wp::FindBody(normMesh, t.body, t.nBody);
    return i >= 0 && wp::FromRow(t.body[i], t.part, t.nPart, out);
}

// Where a point of the weapon (its Holder frame) sits on the body: s along the shaft, radial out from it.
inline void ShaftCoords(const float shaft[3], const float p[3], float* s, float* radial)
{
    float a[3];
    physdmg::Unit(shaft, a);
    const float d = physdmg::Dot(p, a);
    const float r[3] = { p[0] - a[0] * d, p[1] - a[1] * d, p[2] - a[2] * d };
    *s = d;
    *radial = physdmg::Len(r);
}

// Test 28d / 29: 10 of 22 bladed weapons built NO edge - their oh_ boxes are hit volumes thicker than the 12 mm plate test, so the blade
// read as a blunt face. blade[i] = true where the catalogue's part at box i's centre has an edge: BuildProfile then treats it as a plate.
// Returns how many boxes were marked.
inline int BladeBoxes(const wp::Body& b, const float shaft[3], const physdmg::Box* boxes, int nb, bool* blade)
{
    int n = 0;
    for (int i = 0; i < nb; ++i) {
        float s, r;
        ShaftCoords(shaft, boxes[i].c, &s, &r);
        const int part = wp::PartAt(b, s, r);
        blade[i] = part >= 0 && b.p[part].edge != wp::kEdgeNone && b.p[part].edge != wp::kEdgeChain;
        n += blade[i] ? 1 : 0;
    }
    return n;
}

// The contact as the catalogue sees it. featType / align = the box profile's leading feature and how square-on it moves (physdmg::Strike).
struct WeaponHit {
    int part = -1;
    const char* partName = "";
    const char* mat = "";
    int role = 0, mode = wp::kModeBlunt, surface = 0;
    float keen = 0.0f, hardness = 0.0f;
    float s = 0.0f, radial = 0.0f;
    float mEff = 0.0f;                  // the weapon's effective mass at the contact + the arm behind the grip
    int type = physdmg::kBlunt;         // the mode as physdmg's damage kind
};
inline int ModeToFeat(int mode)
{
    return mode == wp::kModeCut || mode == wp::kModeTear ? physdmg::kEdge : mode == wp::kModePierce ? physdmg::kPoint : physdmg::kBlunt;
}
inline WeaponHit WeaponContact(const wp::Body& b, const WeaponTables& t, const float shaft[3], const float p[3], float gripS, int featType,
                               float align, float armKg, float condition01)
{
    WeaponHit h;
    ShaftCoords(shaft, p, &h.s, &h.radial);
    h.part = wp::PartAt(b, h.s, h.radial);
    if (h.part < 0) { return h; }
    // the same leading rules StrikeOf uses: an edge cuts from 60 deg on, a point pierces from 45 deg
    const bool edgeLeading = featType == physdmg::kEdge && align >= 0.5f;
    const bool pointLeading = featType == physdmg::kPoint && align >= 0.7f;
    const wp::Contact c = wp::ContactAt(b, h.part, t.mat, t.nMat, condition01, edgeLeading, pointLeading);
    const wp::Part& q = b.p[h.part];
    h.partName = q.name ? q.name : "";
    h.role = q.role;
    h.mat = q.mat >= 0 && static_cast<unsigned>(q.mat) < t.nMat ? t.mat[q.mat].name : "?";
    h.mode = c.mode;
    h.surface = c.surface;
    h.keen = c.keen;
    h.hardness = c.hardness;
    // the weapon as a free body struck here (weaponphys), PLUS the arm driving the grip - the convention P0's damage curve was fitted to
    // (its reference: 0.15 kg of a machete at the tip + the 1.0 kg arm). weaponphys's own arm term models the arm as a rigid point at the
    // grip, which a blow far out barely feels (+0.01 kg at a machete tip) - the muscles behind the swing are the physics tab's share.
    h.mEff = wp::EffectiveMass(b, gripS, h.s, h.radial, 0.0f) + (armKg > 0.0f ? armKg : 0.0f);
    h.type = ModeToFeat(c.mode);
    return h;
}

// The profile's mass properties from the body (physdmg's EffMass works about the Holder origin along the shaft).
inline void MassToProfile(const wp::Body& b, physdmg::Profile& pr)
{
    pr.mass = b.mass;
    pr.comS = b.comS;
    pr.iOrigin = b.iCom + b.mass * b.comS * b.comS;
    pr.massMeasured = true;
    pr.massSrc = physdmg::kMassCatalogue;
}

// ---- props ----
struct PropTables { pp::Table t; };
struct PropPart {
    int family = -1, part = -1;
    const char* family_ = "";
    const char* partName = "";
    const char* mat = "";
    int surface = 0;
    float hardness = 0.0f;
    bool sharp = false, pierceable = false;
    float kg = 0.0f;
};
// The part of a prop at a point of its local box (mn / mx = the box, p = the point in the same frame).
inline PropPart PropPartAt(const pp::Table& t, const char* rawMesh, const float mn[3], const float mx[3], const float p[3])
{
    PropPart r;
    const pp::Lookup lk = pp::Find(t, rawMesh);
    if (lk.family < 0 || lk.family >= t.nFam) { return r; }
    const pp::FamilyRow& f = t.fam[lk.family];
    r.family = lk.family;
    r.family_ = f.key;
    r.kg = pp::KgFor(f, mn, mx);
    r.part = pp::PartAt(t, f, mn, mx, p);
    if (r.part < 0 || r.part >= t.nPart) { return r; }
    const pp::PartRow& q = t.part[r.part];
    r.partName = q.name;
    r.sharp = pp::PartCutsHand(q);
    r.pierceable = (q.flags & pp::kPF_pierceable) != 0;
    if (q.mat >= 0 && q.mat < t.nMat) {
        r.mat = t.mat[q.mat].name;
        r.surface = t.mat[q.mat].surface;
        r.hardness = t.mat[q.mat].hardness;
    }
    return r;
}

}  // namespace physbody
