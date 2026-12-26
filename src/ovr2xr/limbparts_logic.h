// limbparts_logic.h - a severed limb's real weight and the part of it that is drawn (plan 2026-12-15-one-sword-one-rifle-one-hold.md, section 8).
// limb_weights.inc (PROPS) says what each limb mesh weighs, and that its CUT bone's box keeps the whole bone's length while only drawnShare of it is
// drawn: the far end of that box is air. Pure; playerbody.cpp feeds it, tests/limbparts_logic_test.cpp runs it.
#pragma once
#include <cctype>
#include <cstring>

#include "physhold_logic.h"

namespace limb {

using heavy::V3;
using hold::Q;

#include "limb_weights.inc"
#include "limb_boxes.inc"

struct Box { V3 c; Q q; V3 half; };

// "zombie_man_a_footr.msh" -> its row; null = no weight is known (bones, bits of a burst head)
inline const LimbRow* Find(const char* mesh)
{
    if (!mesh) { return nullptr; }
    size_t n = std::strlen(mesh);
    if (n > 4 && mesh[n - 4] == '.') { n -= 4; }
    for (const LimbRow& r : kLimbs) {
        if (std::strlen(r.mesh) != n) { continue; }
        size_t i = 0;
        while (i < n && std::tolower(static_cast<unsigned char>(mesh[i])) == std::tolower(static_cast<unsigned char>(r.mesh[i]))) { ++i; }
        if (i == n) { return &r; }
    }
    return nullptr;
}
// the share of the cut bone that is drawn (1 = this piece has no cut bone), and how long the ragdoll's box of that bone is
inline float CutShare(const char* piece, float* boneM)
{
    *boneM = 0.0f;
    for (const LimbPart& p : kLimbParts) {
        if (std::strcmp(p.piece, piece) != 0 || p.drawnShare >= 1.0f) { continue; }
        *boneM = std::strcmp(p.bone, "upperarm") == 0 ? 0.29f : std::strcmp(p.bone, "thigh") == 0 ? 0.42f : 0.43f;
        return p.drawnShare;
    }
    return 1.0f;
}
inline int LongAxis(V3 h) { return h.x >= h.y && h.x >= h.z ? 0 : h.y >= h.z ? 1 : 2; }
inline float At(V3 v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }

// Which box is the cut bone's: at an end of the limb (never the one in the middle of three), about as long as that bone, the thickest of those.
// -1 = cannot be told (a single box).
inline int CutBox(const Box* b, int n, float boneM)
{
    if (n < 2 || !(boneM > 0.0f)) { return -1; }
    int mid = -1;
    if (n > 2) {
        float best = 1e9f;
        for (int i = 0; i < n; ++i) {
            float most = 0.0f;
            for (int j = 0; j < n; ++j) { most = std::fmax(most, heavy::Len(heavy::Sub(b[i].c, b[j].c))); }
            if (most < best) { best = most; mid = i; }
        }
    }
    int cut = -1;
    float thick = 0.0f;
    for (int i = 0; i < n; ++i) {
        const int a = LongAxis(b[i].half);
        const float len = 2.0f * At(b[i].half, a), t = At(b[i].half, (a + 1) % 3) + At(b[i].half, (a + 2) % 3);
        if (i != mid && std::fabs(len - boneM) <= 0.30f * boneM && t > thick) { thick = t; cut = i; }
    }
    return cut;
}
// The drawn boxes: the cut bone's keeps only the share next to the joint. Returns the index of the trimmed box, -1 = none.
inline int Trim(Box* b, int n, const char* piece)
{
    float bone = 0.0f;
    const float share = CutShare(piece, &bone);
    const int k = share < 1.0f ? CutBox(b, n, bone) : -1;
    if (k < 0) { return -1; }
    int next = -1;
    float best = 1e9f;
    for (int i = 0; i < n; ++i) { const float d = heavy::Len(heavy::Sub(b[i].c, b[k].c)); if (i != k && d < best) { best = d; next = i; } }
    const int a = LongAxis(b[k].half);
    const float half = At(b[k].half, a);
    const V3 ax = hold::Rot(b[k].q, { a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f });
    const float to = heavy::Dot(heavy::Sub(b[next].c, b[k].c), ax) >= 0.0f ? 1.0f : -1.0f;
    b[k].c = heavy::Add(b[k].c, heavy::Mul(ax, to * half * (1.0f - share)));
    (a == 0 ? b[k].half.x : a == 1 ? b[k].half.y : b[k].half.z) = half * share;
    return k;
}

// ---- limb_boxes.inc: what is drawn of each bone ----
// the bones a limb can have, tip first; null = a head
inline const char* const* BonesOf(const char* piece)
{
    static const char* const kArm[3] = { "hand", "forearm", "upperarm" };
    static const char* const kLeg[3] = { "foot", "calf", "thigh" };
    if (std::strcmp(piece, "head") == 0) { return nullptr; }
    return std::strstr(piece, "leg") || std::strcmp(piece, "foot") == 0 ? kLeg : kArm;
}
inline const LimbBox* BoxRow(const char* mesh, const char* bone)
{
    for (const LimbBox& b : kLimbBoxes) { if (std::strcmp(b.mesh, mesh) == 0 && std::strcmp(b.bone, bone) == 0) { return &b; } }
    return nullptr;
}
struct BoneNow {
    const LimbBox* row = nullptr;   // null = this bone is not drawn
    const char* name = "";
    V3 mid{};                       // the middle of the bone's box, world
    V3 off{};                       // from there to the middle of what is drawn, world
    Q  q{};
    float scale = 1.0f;
};
// W = the bone's matrix (3 x 4, by rows; a big zombie's is 1.1 times as long); c = its box's middle in its own frame
inline BoneNow BoneFrom(const float W[12], const char* name, V3 c, const LimbBox* row)
{
    BoneNow b;
    b.row = row;
    b.name = name;
    const auto dir = [&](V3 v) { return V3{ W[0] * v.x + W[1] * v.y + W[2] * v.z, W[4] * v.x + W[5] * v.y + W[6] * v.z, W[8] * v.x + W[9] * v.y + W[10] * v.z }; };
    b.mid = heavy::Add(dir(c), { W[3], W[7], W[11] });
    if (row) { b.off = dir({ row->c[0] - row->boneC[0], row->c[1] - row->boneC[1], row->c[2] - row->boneC[2] }); }
    V3 x = dir({ 1, 0, 0 }), y = dir({ 0, 1, 0 });
    b.scale = heavy::Len(x);
    x = heavy::Norm(x);
    y = heavy::Norm(y);
    const V3 z = { x.y * y.z - x.z * y.y, x.z * y.x - x.x * y.z, x.x * y.y - x.y * y.x };   // a mirrored bone too: a box is the same both ways round
    const float R[9] = { x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z };
    b.q = hold::FromR(R);
    return b;
}
// The ragdoll's boxes (world) -> the drawn ones, in place: each box belongs to the bone it lies at, gets that bone's drawn box, or goes when the bone is not
// drawn. Returns how many are left; 0 = it cannot be told, nothing is changed.
constexpr float kMatchM = 0.20f;   // how far a body may be from its bone as drawn: a moving one is up to 15 cm ahead of it (test 46, [BODYMAP])
inline int Drawn(Box* b, int n, const BoneNow* bone, int nb)
{
    if (n < 1 || n > 8 || nb < 1 || nb > 3) { return 0; }
    int of[8] = {}, best[8] = {};
    float least = 1e9f;
    int all = 1;
    for (int i = 0; i < n; ++i) { all *= nb; }
    for (int k = 0; k < all; ++k) {   // 3 boxes: 27 ways; more boxes than bones: some share one
        float sum = 0.0f;
        unsigned used = 0;
        bool ok = true;
        for (int i = 0, r = k; i < n && ok; ++i, r /= nb) {
            of[i] = r % nb;
            const float d = heavy::Len(heavy::Sub(b[i].c, bone[of[i]].mid));
            ok = d <= kMatchM && !(n <= nb && (used >> of[i] & 1u));
            used |= 1u << of[i];
            sum += d * d;
        }
        if (ok && sum < least) { least = sum; for (int i = 0; i < n; ++i) { best[i] = of[i]; } }
    }
    if (least > 1e8f) { return 0; }
    Box out[8];
    int m = 0;
    unsigned done = 0;
    for (int i = 0; i < n; ++i) {
        const BoneNow& k = bone[best[i]];
        if (!k.row || (done >> best[i] & 1u)) { continue; }
        done |= 1u << best[i];
        out[m++] = { heavy::Add(b[i].c, k.off), k.q, heavy::Mul({ k.row->half[0], k.row->half[1], k.row->half[2] }, k.scale) };
    }
    for (int i = 0; i < m; ++i) { b[i] = out[i]; }
    return m;
}

}  // namespace limb
