// leftgrip_logic.h - the LEFT hand's grip as the exact mirror image of the RIGHT hand's, for any item (test vest-27, Jay: "build a left
// grip that has the same functionality of the right grip ... works all the time, and at the same time the right hand is working").
//
// The engine places a held item by its Holder against a hand's handholder bone: the captured LEFT rel (item in the left hand bone's
// frame) and the RIGHT rel of the same item differ only by which handholder they hang from. So the right hand's hold of THIS item is
//     rel_R = HH_R o HH_L^-1 o rel_L                       (3x4 transforms in the hand bone frame)
// and, with the right hand bone's basis in its grip frame Hr (the drawn bone, cR^T drawnR), the item in the right GRIP frame is
//     Rot = Hr relR_R,   Pos = Hr (relT_R - HH_R.T)        (Pos from the right handholder, which sits on the grip)
// The left grip frame mirrors the right one across its X (OpenXR grip +X points to the user's right on both hands): S = diag(-1,1,1).
// A mirror is not a rotation, so the item is also mirrored across its own side axis (the item axis most along the grip's X) - the
// two reflections make a proper rotation: RotL = S Rot T, PosL = S Pos. Then, in the world: basis = cL RotL, position = the left
// handholder (achieved) + cL PosL. Independent of what the right hand holds - only the item and the right hand's rig.
#pragma once
#include <cmath>

namespace leftgrip {

// 3x3 helpers, row-major [3*r+c]
inline void Mul3(const float A[9], const float B[9], float o[9])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { o[3 * r + c] = A[3 * r] * B[c] + A[3 * r + 1] * B[3 + c] + A[3 * r + 2] * B[6 + c]; }
    }
}
inline void MulV(const float A[9], const float v[3], float o[3])
{
    for (int r = 0; r < 3; ++r) { o[r] = A[3 * r] * v[0] + A[3 * r + 1] * v[1] + A[3 * r + 2] * v[2]; }
}
inline void Tr3(const float A[9], float o[9])
{
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { o[3 * c + r] = A[3 * r + c]; } }
}
inline float Det3(const float A[9])
{
    return A[0] * (A[4] * A[8] - A[5] * A[7]) - A[1] * (A[3] * A[8] - A[5] * A[6]) + A[2] * (A[3] * A[7] - A[4] * A[6]);
}
// the rotation part of a row-major 3x4 (translation at [3], [7], [11])
inline void Rot34(const float M[12], float o[9])
{
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { o[3 * r + c] = M[4 * r + c]; } }
}

struct Mirror {
    float rot[9];   // the item's basis in the LEFT grip frame
    float pos[3];   // the item's root from the left handholder, in the LEFT grip frame
    int axis;       // the item axis mirrored (0 X, 1 Y, 2 Z)
};

// Hr: the right hand bone's basis in the right grip frame. hhR / hhL: the handholders' locals in their hand bones (3x4). relR / relT:
// the LEFT captured rel of the item. prevAxis: the axis this item used last (-1 none) - kept unless another is clearly better (the
// choice must not flip frame to frame). Returns false on a degenerate input.
inline bool MirrorGrip(const float Hr[9], const float hhR[12], const float hhL[12], const float relR[9], const float relT[3], int prevAxis,
                       Mirror& out)
{
    float RR[9], RL[9], RLt[9], K[9];
    Rot34(hhR, RR);
    Rot34(hhL, RL);
    Tr3(RL, RLt);
    Mul3(RR, RLt, K);   // HH_R.R HH_L.R^T
    float relRR[9];
    Mul3(K, relR, relRR);
    const float dL[3] = { relT[0] - hhL[3], relT[1] - hhL[7], relT[2] - hhL[11] };
    float dR[3];
    MulV(K, dL, dR);    // relT_R - HH_R.T
    float rot[9], pos[3];
    Mul3(Hr, relRR, rot);
    MulV(Hr, dR, pos);
    if (!(std::fabs(Det3(rot)) > 0.5f)) { return false; }
    // the side axis: the item column most along the grip's X (row 0); a held axis stays unless another beats it by 0.15
    int ax = 0;
    float best = -1.0f;
    for (int c = 0; c < 3; ++c) { const float v = std::fabs(rot[c]); if (v > best) { best = v; ax = c; } }
    if (prevAxis >= 0 && prevAxis <= 2 && prevAxis != ax && std::fabs(rot[prevAxis]) >= best - 0.15f) { ax = prevAxis; }
    for (int c = 0; c < 3; ++c) { rot[c] = -rot[c]; }                 // S: the grip's X row
    for (int r = 0; r < 3; ++r) { rot[3 * r + ax] = -rot[3 * r + ax]; }   // T: the item's side axis column
    for (int k = 0; k < 9; ++k) { out.rot[k] = rot[k]; }
    out.pos[0] = -pos[0];
    out.pos[1] = pos[1];
    out.pos[2] = pos[2];
    out.axis = ax;
    return true;
}

// Blended with 1.2 (2026-12-13): the item's hold in the RIGHT socket frame, P = [relR_R | relT_R - hhR.T] (1.2's left-wield input,
// boneblend's wieldL block), from its LEFT capture: P = K [relR_L | relT_L - hhL.T], K = HH_R.R HH_L.R^T. 1.2's mirror (wieldmirror.h)
// or Jay's approved left row (LidHandWieldMap) then makes the left hold from it. P is row-major 3x4.
inline void RightHoldOf(const float hhR[12], const float hhL[12], const float relR[9], const float relT[3], float P[12])
{
    float RR[9], RL[9], RLt[9], K[9], rr[9];
    Rot34(hhR, RR);
    Rot34(hhL, RL);
    Tr3(RL, RLt);
    Mul3(RR, RLt, K);
    Mul3(K, relR, rr);
    const float d[3] = { relT[0] - hhL[3], relT[1] - hhL[7], relT[2] - hhL[11] };
    float t[3];
    MulV(K, d, t);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { P[4 * r + c] = rr[3 * r + c]; }
        P[4 * r + 3] = t[r];
    }
}

// The game's right hold of a mesh, known before the right hand has ever held it (leftgrip_table.inc, generated; plan section 10 L1 (a)).
#include "leftgrip_table.inc"

inline bool SameName(const char* a, const char* b, int n)   // b's first n characters are exactly a (any case in b)
{
    int i = 0;
    for (; i < n && a[i]; ++i) {
        const char c = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] + 32) : b[i];
        if (a[i] != c) { return false; }
    }
    return i == n && a[i] == 0;
}
inline int RowOf(const char* mesh, int n)
{
    for (int i = 0; i < kHoldRowN; ++i) { if (SameName(kHoldRows[i].mesh, mesh, n)) { return kHoldRows[i].cls; } }
    return -1;
}
// mesh = the drawn item's mesh name ("wn_hammer_c_dm_a_hq.msh"): the name itself, then without "_hq", then without the wear stage.
inline int HoldClassOf(const char* mesh)
{
    if (!mesh) { return -1; }
    int n = 0;
    while (mesh[n] && mesh[n] != '.') { ++n; }
    int c = RowOf(mesh, n);
    if (c >= 0) { return c; }
    if (n > 3 && SameName("_hq", mesh + n - 3, 3)) { n -= 3; c = RowOf(mesh, n); }
    if (c < 0 && n > 5 && SameName("_dm_", mesh + n - 5, 4)) { c = RowOf(mesh, n - 5); }
    return c;
}
// No row: the set of the item's type. 12 = the knives; every other one-handed melee type is held as a stick. Guns (the game's own types: 18
// pistols and SMGs, 21 rifles, 24 shotguns, 37 crossbows): the set most of that type stand in, any other gun type (the mask 0x2501FC0000) as
// a pistol. A bow (35) is no gun here: -1, it keeps its own hold.
inline int HoldClassOfType(int type)
{
    switch (type) {
        case 12: return 1;
        case 21: return 5;
        case 24: return 7;
        case 37: return 9;
        default: return type >= 11 && type <= 17 ? 0 : (type >= 18 && type <= 23) || type == 32 || type == 34 ? 4 : -1;
    }
}

// The angle between the rotations of two 3x4 holds, degrees.
inline float HoldAngle(const float A[12], const float B[12])
{
    float tr = 0.0f;
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { tr += A[4 * r + c] * B[4 * r + c]; } }
    float cs = 0.5f * (tr - 1.0f);
    cs = cs > 1.0f ? 1.0f : (cs < -1.0f ? -1.0f : cs);
    return std::acos(cs) * 57.29578f;
}

// Which right hold the left hand mirrors: the table first (a stored grip can have been taken in the middle of an animation), then this
// mesh's stored right grip. Then, for melee, one of the same type before the type's set; for a gun the type's set first - another gun of the
// type can be held in another way (a pump and a double barrel, an SMG and a pistol). Capture = this hand's own, 85 to 106 deg off for
// every gun (test 46): no gun the game has gets there (plan section 13, M2).
enum class Source { Table, Stored, StoredType, TypeSet, Capture };
inline Source PickSource(bool gun, bool table, bool stored, bool storedType, bool typeSet)
{
    if (gun && !table && !stored && typeSet) { return Source::TypeSet; }
    return table ? Source::Table : stored ? Source::Stored : storedType ? Source::StoredType : typeSet ? Source::TypeSet : Source::Capture;
}

// L1 (e): how far the drawn LEFT hand is from the right one's mirror, and the turn that closes it. gR / gL = the two baked grip constants
// (the hand bone in its controller's grip frame). The mirror of the right one is S gR C: S = the grip frame's mirror (x), C = the bone's own
// (its y axis, wieldmirror_consts.inc kWmChh). Out: frac of the turn, in the LEFT grip frame, that carries gL onto it (pre-multiplied to gL).
// Returns the whole angle in degrees. At a half turn or on bad numbers: identity.
inline float LeftOntoMirror(const float gR[9], const float gL[9], float frac, float R[9])
{
    float m[9], q[9];
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { m[3 * r + c] = gR[3 * r + c] * ((r == 0) != (c == 1) ? -1.0f : 1.0f); } }
    for (int r = 0; r < 3; ++r) {   // q = m gL^T
        for (int c = 0; c < 3; ++c) { q[3 * r + c] = m[3 * r] * gL[3 * c] + m[3 * r + 1] * gL[3 * c + 1] + m[3 * r + 2] * gL[3 * c + 2]; }
    }
    for (int k = 0; k < 9; ++k) { R[k] = k % 4 == 0 ? 1.0f : 0.0f; }
    float a[3] = { q[7] - q[5], q[2] - q[6], q[3] - q[1] };
    const float s2 = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), full = std::atan2(0.5f * s2, 0.5f * (q[0] + q[4] + q[8] - 1.0f));
    if (!(s2 > 1e-4f) || !std::isfinite(full)) { return 0.0f; }
    for (float& x : a) { x /= s2; }
    const float ang = full * frac, c = std::cos(ang), s = std::sin(ang), t = 1.0f - c;
    R[0] = t * a[0] * a[0] + c;        R[1] = t * a[0] * a[1] - s * a[2]; R[2] = t * a[0] * a[2] + s * a[1];
    R[3] = t * a[0] * a[1] + s * a[2]; R[4] = t * a[1] * a[1] + c;        R[5] = t * a[1] * a[2] - s * a[0];
    R[6] = t * a[0] * a[2] - s * a[1]; R[7] = t * a[1] * a[2] + s * a[0]; R[8] = t * a[2] * a[2] + c;
    return full * 57.29578f;
}

}  // namespace leftgrip
