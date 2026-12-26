// propphys_logic.h - THE PHYSICAL PROP INVENTORY's pure lookup and maths (charter docs/plans/2026-12-13-props-department-charter.md).
// No Windows, no logging, no globals, no allocation. The data is GENERATED: propphys_table.inc (tools/propphys/gen_propphys.py), which
// is included after this header where the table is needed. tests/propphys_logic_test.cpp.
//
// A prop is a FAMILY (barrel, propane tank, CRT TV ...) with its real mass as found (contents included), where the weight sits, and its
// PARTS (shell, lid, handle, contents ...), each with a material (the same vocabulary as the weapons inventory, weaponphys_logic.h - a
// barrel's steel and a pipe's steel are one steel) and a region of the prop's local box. A mesh finds its family by its exact name
// (every prop mesh the game ships / play met is listed) or, for a mesh the generator never saw, by whole name tokens, most specific first.
//
// ==== THE API (frozen at kPropPhysApi = 1, plan P1; after the freeze, changes are ADDITIONS only) ====
// UNITS: kg, metres, seconds, N s, kg m^2. THE LOCAL FRAME: the prop's own axes as the engine gives its local extents (GetExtentsLocal on the
// control object; y is up when the prop stands as placed). mn / mx = that local box (m). Positions inside a prop given as FRACTIONS are
// 0..1 of the box on each axis (0.5, 0.5, 0.5 = its middle; y 0 = its bottom). Every function is pure and thread-safe.
//   NormMesh(raw, out, n)            -> false = the name does not fit / is empty
//   Find(table, rawMesh)              -> Lookup; family -1 = NOT FOUND (no row, no token); piece = a broken piece ('#' in the name)
//   NeverProp / KeepsEngineMass / WritesRealMass(table, lookup, cls)  -> bool
//   KgFor(family, mn, mx)             -> kg, the family's real mass scaled by the box volume (x0.4..x2.5)
//   ComLocal / ComOffset(family, mn, mx, out[3])  -> the centre of mass in the local frame / from the box middle (m)
//   InertiaLocal(table, family, kg, mn, mx, out[3]) -> the principal moments about the centre of mass along the local axes (kg m^2)
//   EffectiveMass(kg, inertia, com, p, n) -> kg the prop "feels" like when struck at local point p along local direction n
//   PartAt(table, family, mn, mx, p)  -> a kPpParts index, -1 = the family has no parts
//   ContactAt(table, family, kg, mn, mx, p) -> Contact; part -1 = NOT FOUND (no parts)
//   HandleNear(table, family, mn, mx, p, maxM, at) -> a part index, -1 = no handle within maxM
//   TipAngleRad(family, mn, mx, axis) -> radians it leans before it falls over
//   HoldFor(family, kg)               -> propcat::Hold (OneHand / TwoHands / PushOnly)
//   Summarize(table, family, kg, mn, mx) -> Summary (everything PHYSICS reads about one prop); family -1 = box-only numbers
//   BlastOf(table, family) / BlastWakeImpulse(blast, d) -> the game's blast numbers / N s at d metres
// P2 ADDITIONS (still kPropPhysApi 1 - nothing above changed):
//   ThrownWeapon(table, cls)          -> bool, the game's thrown weapon in flight (Grenade ...): never a prop
//   LootContainer(table, cls)         -> bool (P3), loot a body drops (BodyContainer): never a prop
//   DynObjFind(table, mesh, skin, &otherSkin) -> a kPpDynObjs index for this static mesh + skin, -1 = the game never swaps it
//   StackedKg(base box, others, n, out of the ones resting on it) -> kg resting on a prop (stacks of stacks, world boxes, y up)
//   WeighedDown(ownKg, stackedKg)     -> bool, the climbing rule: a loaded prop is a climbing hold again
//   ActorShove(actor box, actor velocity, actorKg, prop box, propKg) -> Shove (an AI walking into a frozen prop)
#pragma once
#include <cmath>
#include <cstddef>
#include <cstring>
#include "propcatalog_logic.h"   // ThrowSpeedCap, HoldOf, HasToken's rule (the fallback for names nothing here knows)

namespace dlvr {
namespace propphys {

constexpr int kPropPhysApi = 1;   // bump only with a NEW function / field (additions); PHYSICS may check it

// ---- the generated rows ----
struct MaterialRow { const char* name; float density, hardness, edgeMax, retention, restitution, friction; int surface; int brittle; };
struct PartRow { const char* name; int role, mat; float mn[3], mx[3]; float share; unsigned flags; };
struct FamilyRow {
    const char* key; const char* label;
    int cls; float kg; int fill; float contentsKg; int contentsMat; int shape; int rollAxis;   // rollAxis 0 none, 1 x, 2 y, 3 z
    float com[3]; float refVol; int part0, partN; unsigned flags; int confidence;
};
struct TokenRow { const char* token; int family; };
struct PresetRow { const char* name; float density, mass; int chunks; int joint; };
struct MeshRow { const char* mesh; int family; int preset; int seen; int maps; };
struct BlastRow { int family; const char* preset; float rangeM, ratio; };   // the game's explodingobject.pre numbers
// the game's static -> physics swap list (dynamic_objects_settings*.scr): skin "" = any; reason bits kDyn*; scope 0 every level, 1 extras
struct DynObjRow { const char* mesh; const char* skin; const char* cls; unsigned reason; int scope; };
enum : unsigned {
    kDynShot = 1u << 0, kDynPlayer = 1u << 1, kDynVehicle = 1u << 2, kDynEnvTarget = 1u << 3, kDynMelee = 1u << 4, kDynExplosion = 1u << 5,
    kDynAi = 1u << 7, kDynArmored = 1u << 8, kDynSpawn = 1u << 9,
};

// flags (prop and part) - the order of FLAGS in propphys_data.py
enum : unsigned {
    kPF_handle = 1u << 0, kPF_pierceable = 1u << 1, kPF_hazard = 1u << 2, kPF_breakable = 1u << 3, kPF_flammable = 1u << 4,
    kPF_explosive = 1u << 5, kPF_leaks = 1u << 6, kPF_conductive = 1u << 7, kPF_rolls = 1u << 8, kPF_stackable = 1u << 9,
    kPF_sharp = 1u << 10, kPF_keep_engine_mass = 1u << 11,
};
// classes - CLASSES in propphys_data.py
enum Cls : int { kLoose = 0, kCarry = 1, kHeavy = 2, kFixed = 3, kBreakable = 4, kVehiclePart = 5 };
inline const char* ClsName(int c)
{
    static const char* const k[] = { "loose", "carry", "heavy", "fixed", "breakable", "vehicle_part" };
    return c >= 0 && c < 6 ? k[c] : "?";
}
inline const char* ConfidenceName(int c)
{
    static const char* const k[] = { "measured", "catalogue", "estimate" };
    return c >= 0 && c < 3 ? k[c] : "?";
}

struct ClassPinRow { const char* mesh; const char* cls; int family; };   // this mesh placed as this class is another family (the red barrel)

// the whole table, as the generated arrays give it
struct Table {
    const MaterialRow* mat; int nMat;
    const PartRow* part; int nPart;
    const FamilyRow* fam; int nFam;
    const TokenRow* tok; int nTok;
    const PresetRow* preset; int nPreset;
    const MeshRow* mesh; int nMesh;
    const char* const* neverCls = nullptr; int nNeverCls = 0;   // never props: a class starting with one of these (doors)
    const char* const* neverWord = nullptr; int nNeverWord = 0; // ... or a mesh name holding one of these words
    const char* const* keepCls = nullptr; int nKeepCls = 0;     // classes whose engine mass is kept (ExplodingObject)
    const BlastRow* blast = nullptr; int nBlast = 0;            // the families that explode, with the game's blast numbers
    const char* const* thrownCls = nullptr; int nThrownCls = 0; // P2: the game's thrown weapons in flight (exact class) - never props
    const DynObjRow* dyn = nullptr; int nDyn = 0;               // P2: the game's static -> physics swaps, sorted by mesh (+ ours, scope 2)
    const char* const* lootCls = nullptr; int nLootCls = 0;     // P3: loot a body drops (exact class) - never props
    const ClassPinRow* classPin = nullptr; int nClassPin = 0;   // mesh + class -> family (its real mass is written)
};

// ---- names ----
// a mesh name as the table keys it: lower case, no folder, no ".msh". false = it does not fit (n bytes incl. the terminator).
inline bool NormMesh(const char* in, char* out, size_t n)
{
    if (!in || !out || n < 2) { return false; }
    const char* s = in;
    for (const char* p = in; *p; ++p) { if (*p == '/' || *p == '\\') { s = p + 1; } }
    size_t len = std::strlen(s);
    while (len >= 4 && (s[len - 4] == '.') && (s[len - 3] | 32) == 'm' && (s[len - 2] | 32) == 's' && (s[len - 1] | 32) == 'h') { len -= 4; }
    if (len == 0 || len + 1 > n) { return false; }
    for (size_t i = 0; i < len; ++i) { out[i] = propcat::Lower(s[i]); }
    out[len] = 0;
    return true;
}

// ---- lookup ----
// the exact row of a (normalised) mesh name: binary search over the sorted mesh rows. -1 = not listed.
inline int MeshIndex(const Table& t, const char* norm)
{
    int lo = 0, hi = t.nMesh - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const int c = std::strcmp(t.mesh[mid].mesh, norm);
        if (c == 0) { return mid; }
        if (c < 0) { lo = mid + 1; } else { hi = mid - 1; }
    }
    return -1;
}

// the family by tokens alone (the first token in the table's order that the name holds). -1 = none.
inline int FamilyByTokens(const Table& t, const char* norm)
{
    for (int i = 0; i < t.nTok; ++i) {
        if (propcat::HasToken(norm, t.tok[i].token)) { return t.tok[i].family; }
    }
    return -1;
}

// a BROKEN PIECE of a breakable ('crate_destr_a#05', a ChunkObject the game spawns when it smashes): never the whole family
inline bool IsPiece(const char* norm) { return norm && std::strchr(norm, '#') != nullptr; }

inline bool StartsWith(const char* s, const char* pre) { return s && pre && std::strncmp(s, pre, std::strlen(pre)) == 0; }
// a door (test 29: DoorDI 'anim_slums_door_d_2') is no prop: by its game class, or a NEVER word in its mesh name
inline bool NeverProp(const Table& t, const char* cls, const char* rawMesh)
{
    for (int i = 0; i < t.nNeverCls; ++i) { if (StartsWith(cls, t.neverCls[i])) { return true; } }
    char n[96];
    if (!NormMesh(rawMesh, n, sizeof(n))) { return false; }
    for (int i = 0; i < t.nNeverWord; ++i) { if (propcat::HasToken(n, t.neverWord[i])) { return true; } }
    return false;
}
// P2 (test 30: a grenade, a stick of dynamite and a smoke grenade showed as UNLISTED props): the game's own thrown weapon in flight
inline bool ThrownWeapon(const Table& t, const char* cls)
{
    for (int i = 0; i < t.nThrownCls; ++i) { if (cls && std::strcmp(cls, t.thrownCls[i]) == 0) { return true; } }
    return false;
}
// P3 (test 31: 'drugs.msh' BodyContainer): loot a body drops is no prop
inline bool LootContainer(const Table& t, const char* cls)
{
    for (int i = 0; i < t.nLootCls; ++i) { if (cls && std::strcmp(cls, t.lootCls[i]) == 0) { return true; } }
    return false;
}
// P2: the game's swap row for a static mesh + skin (any case, with or without ".msh"); -1 = none for this skin. *otherSkin = a row for
// the same mesh under another skin (-1 none) - a bucket listed for skin "Dynamic" stays static where it was placed with "Default".
// extras: the map loads its own list (kPpDynExtraLevels). There a matching scope 1 row beats one of ours: our line for that mesh is not loaded there
// (brick_a: ours takes no touch, The Following's own does).
inline int DynObjFind(const Table& t, const char* rawMesh, const char* skin, int* otherSkin = nullptr, bool extras = false)
{
    if (otherSkin) { *otherSkin = -1; }
    char n[96], sk[48];
    if (!t.dyn || !NormMesh(rawMesh, n, sizeof(n))) { return -1; }
    size_t k = 0;
    for (; skin && skin[k] && k + 1 < sizeof(sk); ++k) { sk[k] = propcat::Lower(skin[k]); }
    sk[k] = 0;
    int lo = 0, hi = t.nDyn;
    while (lo < hi) { const int mid = (lo + hi) / 2; if (std::strcmp(t.dyn[mid].mesh, n) < 0) { lo = mid + 1; } else { hi = mid; } }
    int any = -1, own = -1, exact = -1;
    for (int i = lo; i < t.nDyn && std::strcmp(t.dyn[i].mesh, n) == 0; ++i) {
        const bool same = std::strcmp(t.dyn[i].skin, sk) == 0, anySkin = !t.dyn[i].skin[0];
        if (same && exact < 0) { exact = i; }
        if (anySkin) { any = i; }
        if (extras && t.dyn[i].scope == 1 && (same || anySkin) && (own < 0 || same)) { own = i; }
        if (!same && !anySkin && otherSkin && *otherSkin < 0 && exact < 0) { *otherSkin = i; }
    }
    if (exact >= 0 && !(own >= 0 && t.dyn[exact].scope == 2)) { return exact; }
    return own >= 0 ? own : any;
}

// the game tunes this class's mass itself (ExplodingObject: it carries, throws and launches them): keep the engine's mass
inline bool KeepsEngineMass(const Table& t, const char* cls)
{
    for (int i = 0; i < t.nKeepCls; ++i) { if (cls && std::strcmp(cls, t.keepCls[i]) == 0) { return true; } }
    return false;
}

struct Lookup {
    bool piece = false;   // a broken piece: the family is its whole's, the mass must stay the engine's (or a share)
    int family = -1;
    int mesh = -1;      // the exact row (-1 = the name was not listed: matched by tokens, or unknown)
    int preset = -1;    // the game's own preset for it (-1 = none)
    bool byTokens = false;
    bool classPinned = false;   // ApplyClassPin chose the family: its real mass is written whatever the class keeps
};
// a raw mesh name (as GetMeshName gives it) -> its family. Match once per mesh and cache (charter rule 3).
inline Lookup Find(const Table& t, const char* rawMesh)
{
    Lookup r;
    char n[96];
    if (!NormMesh(rawMesh, n, sizeof(n))) { return r; }
    r.piece = IsPiece(n);
    r.mesh = MeshIndex(t, n);
    if (r.mesh >= 0) {
        r.family = t.mesh[r.mesh].family;
        r.preset = t.mesh[r.mesh].preset;
        if (r.family >= 0) { return r; }
    }
    r.family = FamilyByTokens(t, n);
    r.byTokens = r.family >= 0;
    return r;
}

// the object's class can make the mesh another thing: barrel_a placed as ExplodingObject is the full red barrel, not an empty drum
inline void ApplyClassPin(const Table& t, const char* rawMesh, const char* cls, Lookup& l)
{
    char n[96];
    bool named = false;
    for (int i = 0; i < t.nClassPin; ++i) {
        if (!cls || std::strcmp(t.classPin[i].cls, cls) != 0) { continue; }
        if (!named && !NormMesh(rawMesh, n, sizeof(n))) { return; }
        named = true;
        if (std::strcmp(t.classPin[i].mesh, n) == 0) { l.family = t.classPin[i].family; l.byTokens = false; l.classPinned = true; return; }
    }
}

// ---- the prop's numbers ----
inline float BoxVolume(const float mn[3], const float mx[3]) { return std::fabs((mx[0] - mn[0]) * (mx[1] - mn[1]) * (mx[2] - mn[2])); }

// its real mass for this mesh's size: the family's kg, scaled by the box volume against the real one's (x0.4..x2.5) when the family
// has a reference volume - a bigger or smaller mesh of the kind is still that kind
inline float KgFor(const FamilyRow& f, const float mn[3], const float mx[3])
{
    float kg = f.kg;
    const float v = BoxVolume(mn, mx);
    if (f.refVol > 0.0f && v > 1e-6f) {
        float k = v / f.refVol;
        k = k < 0.4f ? 0.4f : (k > 2.5f ? 2.5f : k);
        kg *= k;
    }
    return kg;
}

// the centre of mass in the local frame (a point inside the box) and its offset from the box's middle
inline void ComLocal(const FamilyRow& f, const float mn[3], const float mx[3], float out[3])
{
    for (int k = 0; k < 3; ++k) { out[k] = mn[k] + f.com[k] * (mx[k] - mn[k]); }
}
inline void ComOffset(const FamilyRow& f, const float mn[3], const float mx[3], float out[3])
{
    for (int k = 0; k < 3; ++k) { out[k] = (f.com[k] - 0.5f) * (mx[k] - mn[k]); }
}

// the height of the centre of mass above the base, over the base's half-width along `axis` (0 x, 2 z): how easily it tips. A prop tips
// when it leans past atan(halfWidth / height) - a sign on its post goes over at a few degrees, a cinder block hardly at all.
inline float TipAngleRad(const FamilyRow& f, const float mn[3], const float mx[3], int axis)
{
    const float h = f.com[1] * (mx[1] - mn[1]);
    const float w = (axis == 2 ? (mx[2] - mn[2]) : (mx[0] - mn[0]));
    const float c = (axis == 2 ? f.com[2] : f.com[0]);
    const float half = std::fmin(c, 1.0f - c) * w;   // to the nearer edge of the base
    if (!(h > 1e-4f)) { return 1.5707963f; }
    return std::atan2(half, h);
}

// ---- parts ----
// the part whose region holds the local point p (the smallest such region: a handle inside the shell's box wins); else the part whose
// region is nearest. -1 = the family has no parts.
inline int PartAt(const Table& t, const FamilyRow& f, const float mn[3], const float mx[3], const float p[3], float* distOut = nullptr)
{
    int best = -1;
    float bestD = 1e30f, bestVol = 1e30f;
    for (int i = 0; i < f.partN; ++i) {
        const PartRow& pr = t.part[f.part0 + i];
        float d2 = 0.0f, vol = 1.0f;
        for (int k = 0; k < 3; ++k) {
            const float a = mn[k] + pr.mn[k] * (mx[k] - mn[k]);
            const float b = mn[k] + pr.mx[k] * (mx[k] - mn[k]);
            const float c = p[k] < a ? a : (p[k] > b ? b : p[k]);
            d2 += (p[k] - c) * (p[k] - c);
            vol *= std::fmax(b - a, 1e-4f);
        }
        const float d = std::sqrt(d2);
        if (d < bestD - 1e-6f || (std::fabs(d - bestD) <= 1e-6f && vol < bestVol)) { best = i; bestD = d; bestVol = vol; }
    }
    if (distOut) { *distOut = bestD; }
    return best < 0 ? -1 : f.part0 + best;
}

// the HANDLE part nearest the local point p within maxM (a jerry can's handle, a propane tank's collar, a sign's post): its index and
// the point on it nearest p. -1 = none in reach - the grip holds where the hand is.
inline int HandleNear(const Table& t, const FamilyRow& f, const float mn[3], const float mx[3], const float p[3], float maxM, float at[3])
{
    int best = -1;
    float bestD = maxM;
    for (int i = 0; i < f.partN; ++i) {
        const PartRow& pr = t.part[f.part0 + i];
        if (!(pr.flags & kPF_handle)) { continue; }
        float c[3], d2 = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const float a = mn[k] + pr.mn[k] * (mx[k] - mn[k]);
            const float b = mn[k] + pr.mx[k] * (mx[k] - mn[k]);
            c[k] = p[k] < a ? a : (p[k] > b ? b : p[k]);
            d2 += (p[k] - c[k]) * (p[k] - c[k]);
        }
        const float d = std::sqrt(d2);
        if (d <= bestD) { bestD = d; best = f.part0 + i; if (at) { at[0] = c[0]; at[1] = c[1]; at[2] = c[2]; } }
    }
    return best;
}

// a hazard part (nails, broken glass, a spike, a torn sheet edge) under the hand: a bare hand gets cut (the damage is PHYSICS')
inline bool PartCutsHand(const PartRow& p) { return (p.flags & (kPF_hazard | kPF_sharp)) != 0; }

// ---- blasts ----
inline const BlastRow* BlastOf(const Table& t, int family)
{
    for (int i = 0; i < t.nBlast; ++i) { if (t.blast[i].family == family) { return &t.blast[i]; } }
    return nullptr;
}
// The momentum (N s) a blast gives a sleeping prop d metres from its centre: kBlastImpulseNs x the game's physics effect ratio, falling to 0
// at the game's blast range ((1 - d / range)^2). kBlastImpulseNs is OUR estimate (~): a red barrel (x1.5) throws a 20 kg crate 2 m away
// at ~5 m/s (100 N s). The engine itself pushes the bodies already running.
constexpr float kBlastImpulseNs = 120.0f;
inline float BlastWakeImpulse(const BlastRow& b, float d)
{
    if (!(d >= 0.0f) || !(b.rangeM > 0.0f) || d >= b.rangeM) { return 0.0f; }
    const float k = 1.0f - d / b.rangeM;
    return kBlastImpulseNs * b.ratio * k * k;
}

// ---- P1: what PHYSICS reads ----
// role of a part (ROLES in propphys_data.py; the test checks the names)
enum Role : int { kRShell, kRLid, kRBase, kRHandle, kRLeg, kRSeat, kRBack, kRTop, kRPanel, kRScreen, kRWheel, kRSpike, kRNail, kRContents,
                  kRPost, kRSign, kRFrame, kRDoor, kRBody, kRValve, kRCap, kRDrawer, kRShade, kRCable, kRoleCount };
inline const char* RoleName(int r)
{
    static const char* const n[] = { "shell", "lid", "base", "handle", "leg", "seat", "back", "top", "panel", "screen", "wheel", "spike",
                                     "nail", "contents", "post", "sign", "frame", "door", "body", "valve", "cap", "drawer", "shade", "cable" };
    return r >= 0 && r < kRoleCount ? n[r] : "?";
}

// The principal moments of inertia about the centre of mass (ComLocal), along the local axes (kg m^2). Each part is a solid box of its
// region carrying its share of kg, moved to the centre of mass by the parallel-axis rule. A family with no parts: one solid box.
// (A round part counted as its box overstates its moment by ~15% - an estimate, like the masses marked ~.)
inline void InertiaLocal(const Table& t, const FamilyRow* f, float kg, const float mn[3], const float mx[3], float out[3])
{
    float com[3], ext[3];
    for (int k = 0; k < 3; ++k) { ext[k] = mx[k] - mn[k]; com[k] = mn[k] + (f ? f->com[k] : 0.5f) * ext[k]; }
    out[0] = out[1] = out[2] = 0.0f;
    const int n = f ? f->partN : 0;
    for (int i = 0; i < (n > 0 ? n : 1); ++i) {
        float a[3] = { 0, 0, 0 }, b[3] = { 1, 1, 1 }, m = kg;
        if (n > 0) {
            const PartRow& pr = t.part[f->part0 + i];
            for (int k = 0; k < 3; ++k) { a[k] = pr.mn[k]; b[k] = pr.mx[k]; }
            m = kg * pr.share;
        }
        float d[3], c[3];
        for (int k = 0; k < 3; ++k) { d[k] = (b[k] - a[k]) * ext[k]; c[k] = mn[k] + 0.5f * (a[k] + b[k]) * ext[k] - com[k]; }
        out[0] += m * ((d[1] * d[1] + d[2] * d[2]) / 12.0f + c[1] * c[1] + c[2] * c[2]);
        out[1] += m * ((d[0] * d[0] + d[2] * d[2]) / 12.0f + c[0] * c[0] + c[2] * c[2]);
        out[2] += m * ((d[0] * d[0] + d[1] * d[1]) / 12.0f + c[0] * c[0] + c[1] * c[1]);
    }
    for (int k = 0; k < 3; ++k) { if (!(out[k] > 1e-6f)) { out[k] = 1e-6f; } }
}

// The prop's EFFECTIVE MASS at a contact (the weapons' EffectiveMass for props): a free rigid body struck at local point p along unit
// direction n gives 1 / m_eff = 1 / m + sum_k (r x n)_k^2 / I_k, r = p - com. Struck through its centre of mass it is the whole mass;
// struck at the end of a sign's post, far less. n zero = through the centre (the whole mass).
inline float EffectiveMass(float kg, const float inertia[3], const float com[3], const float p[3], const float n[3])
{
    if (!(kg > 0.0f)) { return 0.0f; }
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f)) { return kg; }
    const float u[3] = { n[0] / nl, n[1] / nl, n[2] / nl };
    const float r[3] = { p[0] - com[0], p[1] - com[1], p[2] - com[2] };
    const float c[3] = { r[1] * u[2] - r[2] * u[1], r[2] * u[0] - r[0] * u[2], r[0] * u[1] - r[1] * u[0] };
    float inv = 1.0f / kg;
    for (int k = 0; k < 3; ++k) { inv += c[k] * c[k] / (inertia[k] > 1e-6f ? inertia[k] : 1e-6f); }
    return 1.0f / inv;
}

// What a contact on the prop hits: the part (same field names as weaponphys::Contact where they mean the same thing), its material's
// numbers and flags, and its share of the mass. The struck surface is never the CONTENTS (the liquid inside a drum is behind its shell)
// unless the family has nothing else. part -1 = the family has no parts (NOT FOUND).
struct Contact {
    int part = -1, role = -1, mat = -1, surface = 0;
    float hardness = 0, restitution = 0, friction = 0, partMass = 0, share = 0;
    float dist = 0;          // the point's distance outside the part's region (m; 0 = on / in it)
    bool brittle = false;
    unsigned flags = 0;      // the part's kPF_* (pierceable, hazard, handle, breakable, sharp ...) OR the prop's own
};
inline Contact ContactAt(const Table& t, const FamilyRow& f, float kg, const float mn[3], const float mx[3], const float p[3])
{
    Contact c;
    int best = -1;
    float bestD = 1e30f, bestVol = 1e30f;
    for (int pass = 0; pass < 2 && best < 0; ++pass) {   // pass 0 skips the contents
        for (int i = 0; i < f.partN; ++i) {
            const PartRow& pr = t.part[f.part0 + i];
            if (pass == 0 && pr.role == kRContents) { continue; }
            float d2 = 0.0f, vol = 1.0f;
            for (int k = 0; k < 3; ++k) {
                const float a = mn[k] + pr.mn[k] * (mx[k] - mn[k]), b = mn[k] + pr.mx[k] * (mx[k] - mn[k]);
                const float q = p[k] < a ? a : (p[k] > b ? b : p[k]);
                d2 += (p[k] - q) * (p[k] - q);
                vol *= std::fmax(b - a, 1e-4f);
            }
            const float d = std::sqrt(d2);
            if (d < bestD - 1e-6f || (std::fabs(d - bestD) <= 1e-6f && vol < bestVol)) { best = f.part0 + i; bestD = d; bestVol = vol; }
        }
    }
    if (best < 0) { return c; }
    const PartRow& pr = t.part[best];
    c.part = best;
    c.role = pr.role;
    c.mat = pr.mat;
    c.share = pr.share;
    c.partMass = pr.share * kg;
    c.dist = bestD;
    c.flags = pr.flags | (f.flags & (kPF_breakable | kPF_explosive | kPF_flammable | kPF_conductive));
    if (pr.mat >= 0 && pr.mat < t.nMat) {
        const MaterialRow& m = t.mat[pr.mat];
        c.surface = m.surface;
        c.hardness = m.hardness;
        c.restitution = m.restitution;
        c.friction = m.friction;
        c.brittle = m.brittle != 0;
    }
    return c;
}

// ---- handling ----
// how it can be held: the class when it says so (fixed / heavy never lifted), else from the mass (propcat::HoldOf: one hand <= 25 kg,
// two <= 60). A prop with a handle part is one-hand carryable up to 30 kg (a packed suitcase, a full jerry can by its handle).
inline propcat::Hold HoldFor(const FamilyRow& f, float kg)
{
    if (f.cls == kFixed || f.cls == kHeavy) { return propcat::Hold::PushOnly; }
    if ((f.flags & kPF_handle) && kg <= 30.0f) { return propcat::Hold::OneHand; }
    return propcat::HoldOf(kg);
}
inline bool Movable(const FamilyRow& f) { return f.cls != kFixed; }

// EVERYTHING PHYSICS READS about one prop, in one call. family -1 (NOT FOUND): kg as given, a solid box, held by its mass alone.
struct Summary {
    int api = kPropPhysApi;
    int family = -1;
    float kg = 0;
    float com[3] = {};        // local (m)
    float inertia[3] = {};    // about com, local axes (kg m^2)
    int hold = 0;             // propcat::Hold: 0 one hand, 1 two hands, 2 push / tip only
    float throwOne = 0, throwTwo = 0;   // the fastest a person throws it (m/s), one / two hands (propcat::ThrowSpeedCap)
    int cls = kLoose;         // Cls
    unsigned flags = 0;       // the family's kPF_*
    int confidence = 2;       // 0 measured, 1 catalogue, 2 estimate
};
inline Summary Summarize(const Table& t, int family, float kg, const float mn[3], const float mx[3])
{
    Summary s;
    const FamilyRow* f = (family >= 0 && family < t.nFam) ? &t.fam[family] : nullptr;
    s.family = f ? family : -1;
    s.kg = kg;
    for (int k = 0; k < 3; ++k) { s.com[k] = mn[k] + (f ? f->com[k] : 0.5f) * (mx[k] - mn[k]); }
    InertiaLocal(t, f, kg, mn, mx, s.inertia);
    s.hold = static_cast<int>(f ? HoldFor(*f, kg) : propcat::HoldOf(kg));
    s.throwOne = propcat::ThrowSpeedCap(kg, false);
    s.throwTwo = propcat::ThrowSpeedCap(kg, true);
    if (f) { s.cls = f->cls; s.flags = f->flags; s.confidence = f->confidence; }
    return s;
}
// the engine's body gets the family's real mass: movable and not flagged keep_engine_mass (plan P0.3)
inline bool WritesRealMass(const FamilyRow& f) { return Movable(f) && !(f.flags & kPF_keep_engine_mass); }
// the whole decision for one object: its family writes a real mass, it is not a broken piece, and its class keeps no engine mass
inline bool WritesRealMass(const Table& t, const Lookup& l, const char* cls)
{
    return l.family >= 0 && !l.piece && (l.classPinned || !KeepsEngineMass(t, cls)) && WritesRealMass(t.fam[l.family]);
}

// ==== P2: stacked props, the climbing rule, actors pushing props ====
// World boxes, y up (the engine's world frame). A box rests ON another when its bottom is within kStackGap of the other's top and their
// footprints (x, z) overlap by at least kStackOverlap of the smaller one's. Stacks of stacks count: up to 4 levels above the base.
struct WBox { float mn[3], mx[3]; float kg; };
constexpr float kStackGap = 0.06f;
constexpr float kStackOverlap = 0.3f;
inline bool RestsOn(const WBox& top, const WBox& base)
{
    if (std::fabs(top.mn[1] - base.mx[1]) > kStackGap) { return false; }
    const float ox = std::fmin(top.mx[0], base.mx[0]) - std::fmax(top.mn[0], base.mn[0]);
    const float oz = std::fmin(top.mx[2], base.mx[2]) - std::fmax(top.mn[2], base.mn[2]);
    if (!(ox > 0.0f) || !(oz > 0.0f)) { return false; }
    const float aT = (top.mx[0] - top.mn[0]) * (top.mx[2] - top.mn[2]), aB = (base.mx[0] - base.mn[0]) * (base.mx[2] - base.mn[2]);
    const float small = std::fmin(aT, aB);
    return small > 0.0f && ox * oz >= kStackOverlap * small;
}
// kg resting on `base` (directly or on something that rests on it). `others` must not hold the base itself. *count = how many props.
inline float StackedKg(const WBox& base, const WBox* others, int n, int* count = nullptr)
{
    constexpr int kMax = 32;
    bool on[kMax] = {};
    if (n > kMax) { n = kMax; }
    float kg = 0.0f;
    int c = 0;
    // level 1 rests on the base; each later level rests on something already counted
    for (int level = 0; level < 4; ++level) {
        bool grew = false;
        for (int i = 0; i < n; ++i) {
            if (on[i] || !(others[i].kg > 0.0f)) { continue; }
            bool rests = level == 0 && RestsOn(others[i], base);
            for (int j = 0; j < n && !rests && level > 0; ++j) { rests = on[j] && RestsOn(others[i], others[j]); }
            if (rests) { on[i] = true; kg += others[i].kg; ++c; grew = true; }
        }
        if (!grew) { break; }
    }
    if (count) { *count = c; }
    return kg;
}
// THE CLIMBING RULE (test 30, MAIN: "weighed down = climbable"): a hand on a movable prop yields the climb (HeavyPropHandOnProp) unless the
// prop is held down - what rests on it weighs more than twice the prop itself, or the prop and its load together pass 80 kg with at least
// 10 kg on top (a crate under a crate is a step; a can on a crate is not).
constexpr float kWeighedRatio = 2.0f;
constexpr float kWeighedTotalKg = 80.0f;
constexpr float kWeighedMinLoadKg = 10.0f;
inline bool WeighedDown(float ownKg, float stackedKg)
{
    if (!(stackedKg > 0.0f) || !(ownKg > 0.0f)) { return false; }
    if (stackedKg > kWeighedRatio * ownKg) { return true; }
    return stackedKg >= kWeighedMinLoadKg && ownKg + stackedKg > kWeighedTotalKg;
}

// AN ACTOR WALKS INTO A FROZEN PROP (test 30, MAIN: "zombies and NPCs must push props"): its box overlaps the prop's (kShoveSkin), it moves
// at >= kShoveMinMps across the ground, and toward the prop (the cosine of its heading to the prop's centre >= kShoveMinCos). The actor is
// driven (it keeps walking), so the impulse is the plain inelastic one of the two masses (restitution 0) along its heading, flat.
struct Shove { bool push = false; float dir[3] = {}; float speed = 0.0f; float impulse = 0.0f; float at[3] = {}; };
constexpr float kShoveSkin = 0.05f;
constexpr float kShoveMinMps = 0.4f;
constexpr float kShoveMinCos = 0.3f;
constexpr float kShoveMaxMps = 6.0f;   // P3 (test 31: a zombie "at 11.18 m/s" - a teleport or a ragdoll): faster than a run is no walk
inline Shove ActorShove(const WBox& actor, const float v[3], float actorKg, const WBox& prop, float propKg)
{
    Shove s;
    if (!(actorKg > 0.0f) || !(propKg > 0.0f) || !v || !std::isfinite(v[0]) || !std::isfinite(v[2])) { return s; }
    for (int k = 0; k < 3; ++k) {
        if (actor.mx[k] + kShoveSkin < prop.mn[k] || actor.mn[k] - kShoveSkin > prop.mx[k]) { return s; }
    }
    const float sp = std::sqrt(v[0] * v[0] + v[2] * v[2]);
    if (!(sp >= kShoveMinMps) || sp > kShoveMaxMps) { return s; }
    const float ac[2] = { 0.5f * (actor.mn[0] + actor.mx[0]), 0.5f * (actor.mn[2] + actor.mx[2]) };
    const float pc[2] = { 0.5f * (prop.mn[0] + prop.mx[0]), 0.5f * (prop.mn[2] + prop.mx[2]) };
    const float to[2] = { pc[0] - ac[0], pc[1] - ac[1] };
    const float tl = std::sqrt(to[0] * to[0] + to[1] * to[1]);
    const float d[2] = { v[0] / sp, v[2] / sp };
    if (tl > 1e-4f && (d[0] * to[0] + d[1] * to[1]) / tl < kShoveMinCos) { return s; }
    s.push = true;
    s.dir[0] = d[0]; s.dir[1] = 0.0f; s.dir[2] = d[1];
    s.speed = sp;
    s.impulse = actorKg * propKg / (actorKg + propKg) * sp;
    // where the actor meets the prop: the prop's box point nearest the actor's centre, at the prop's lower third (a body's legs / hips)
    s.at[0] = std::fmin(std::fmax(ac[0], prop.mn[0]), prop.mx[0]);
    s.at[2] = std::fmin(std::fmax(ac[1], prop.mn[2]), prop.mx[2]);
    s.at[1] = prop.mn[1] + 0.33f * (prop.mx[1] - prop.mn[1]);
    return s;
}

}  // namespace propphys
}  // namespace dlvr
