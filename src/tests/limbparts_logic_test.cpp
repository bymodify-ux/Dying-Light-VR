// limbparts_logic_test.cpp - limbparts_logic.h: a limb's weight, and that it is held and hits only where it is drawn.
#include "../ovr2xr/limbparts_logic.h"
#include <cstdio>
using namespace limb;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static float Far(V3 a, V3 b) { return heavy::Len(heavy::Sub(a, b)); }

int main()
{
    CHECK(Find("zombie_woman_upperlegl.msh") && Find("zombie_woman_upperlegl.msh")->kg == 5.96f && Find("Zombie_Man_A_handL")->kg == 0.47f);
    CHECK(!Find("zombie_head_part_02.msh") && !Find("bucket_b.msh") && !Find(nullptr) && !Find(""));
    for (const LimbRow& r : kLimbs) {   // every row's weight is the sum of its parts, and its piece is known
        float kg = 0.0f;
        for (const LimbPart& p : kLimbParts) { if (!std::strcmp(p.piece, r.piece)) { kg += r.woman ? p.womanKg : p.manKg; } }
        CHECK(std::fabs(kg - r.kg) < 0.06f);
    }
    // a leg standing along y: thigh 0.42 (y 0.43 .. 0.85), calf 0.43 (0 .. 0.43), foot in front of its lower end; in every turn
    for (int turn = 0; turn < 8; ++turn) {
        const Q t = hold::Exp({ 0.7f * turn, -0.4f * turn, 1.1f * turn });
        const auto put = [&](Box b) { b.c = heavy::Add(hold::Rot(t, b.c), { 3, 1, -2 }); b.q = hold::MulQ(t, b.q); return b; };
        Box leg[3] = { put({ { 0, 0.64f, 0 }, Q{}, { 0.08f, 0.21f, 0.08f } }), put({ { 0, 0.215f, 0 }, Q{}, { 0.065f, 0.215f, 0.065f } }),
                       put({ { 0, -0.03f, 0.08f }, Q{}, { 0.05f, 0.04f, 0.13f } }) };
        const V3 knee = heavy::Add(hold::Rot(t, { 0, 0.43f, 0 }), { 3, 1, -2 }), hip = heavy::Add(hold::Rot(t, { 0, 0.85f, 0 }), { 3, 1, -2 });
        const Box was = leg[0];
        CHECK(Trim(leg, 3, "upperleg") == 0);
        CHECK(std::fabs(2.0f * leg[0].half.y - 0.33f * 0.42f) < 1e-3f);
        CHECK(std::fabs(Far(leg[0].c, knee) - 0.5f * 0.33f * 0.42f) < 1e-3f && Far(leg[0].c, hip) > 0.3f && Far(was.c, leg[0].c) > 0.1f);   // what is left is at the knee
        Box two[2] = { put({ { 0, 0.64f, 0 }, Q{}, { 0.08f, 0.21f, 0.08f } }), put({ { 0, 0.215f, 0 }, Q{}, { 0.065f, 0.215f, 0.065f } }) };
        CHECK(Trim(two, 2, "upperleg") == 0);   // no box for the foot: the thicker of two that are as long
        Box arm[2] = { put({ { 0, 0, 0 }, Q{}, { 0.13f, 0.045f, 0.05f } }), put({ { 0.27f, 0, 0 }, Q{}, { 0.145f, 0.05f, 0.055f } }) };
        CHECK(Trim(arm, 2, "upperarm") == 1 && std::fabs(arm[1].half.x - 0.33f * 0.145f) < 1e-3f);
    }
    Box one[1] = { { { 0, 0, 0 }, Q{}, { 0.1f, 0.2f, 0.1f } } };
    CHECK(Trim(one, 1, "foot") == -1 && one[0].half.y == 0.2f);       // cannot be told: left as it is
    Box fore[2] = { { { 0, 0, 0 }, Q{}, { 0.13f, 0.045f, 0.05f } }, { { 0.2f, 0, 0 }, Q{}, { 0.09f, 0.02f, 0.05f } } };
    CHECK(Trim(fore, 2, "lowerarm") == -1 && Trim(fore, 2, "head") == -1);   // nothing cut off
    // ---- limb_boxes.inc: every limb, turned, scaled, its bodies off their bones; the ragdoll has a box for bones that are not drawn
    for (const LimbRow& r : kLimbs) {
        const char* const* names = BonesOf(r.piece);
        CHECK((names == nullptr) == !std::strcmp(r.piece, "head"));
        for (int turn = 0; turn < 4; ++turn) {
            const float scale = turn & 1 ? 1.1f : 1.0f, mirror = turn & 2 ? -1.0f : 1.0f;
            const Q t = hold::Exp({ 0.7f * turn, -0.4f * turn, 1.1f * turn });
            const V3 x = hold::Rot(t, { 1, 0, 0 }), y = hold::Rot(t, { 0, 1, 0 }), z = heavy::Mul(hold::Rot(t, { 0, 0, 1 }), mirror);
            // the tip is bone 0: the chain runs down from bone 2, each joint at the end of the one before
            BoneNow bone[3];
            Box b[3];
            const int nb = names ? 3 : 1;
            float at = 0.0f;
            int want = 0;
            for (int k = nb - 1; k >= 0; --k) {
                const char* nm = names ? names[k] : "head";
                const float half = !names ? 0.1f : k == 0 ? (names[0][0] == 'h' ? 0.044f : 0.091f) : names[0][0] == 'h' ? 0.135f : 0.21f;
                const V3 p = heavy::Add({ 3, 1, -2 }, heavy::Mul(x, at * scale));
                const float W[12] = { x.x * scale, y.x * scale, z.x * scale, p.x, x.y * scale, y.y * scale, z.y * scale, p.y, x.z * scale, y.z * scale, z.z * scale, p.z };
                const LimbBox* row = BoxRow(r.mesh, nm);
                bone[k] = BoneFrom(W, nm, row ? V3{ row->boneC[0], row->boneC[1], row->boneC[2] } : V3{ half, 0, 0 }, row);
                CHECK(std::fabs(bone[k].scale - scale) < 1e-3f);
                b[nb - 1 - k] = { heavy::Add(bone[k].mid, { 0.03f, -0.03f, 0.02f }), t, { 0.05f, 0.05f, half } };
                at += 2.0f * half;
                want += row ? 1 : 0;
            }
            const int left = Drawn(b, nb, bone, nb);
            CHECK(want >= 1 && left == want);
            for (int i = 0; i < left; ++i) {   // each is the box of a drawn bone, where that is drawn
                bool found = false;
                for (int k = 0; k < nb; ++k) {
                    if (!bone[k].row) { continue; }
                    found = found || (Far(b[i].c, heavy::Add(bone[k].mid, bone[k].off)) < 0.048f && std::fabs(b[i].half.x - scale * bone[k].row->half[0]) < 1e-4f);
                }
                CHECK(found);
            }
        }
    }
    {   // a body far from every bone: nothing is claimed, nothing is changed
        const float W[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        BoneNow hand = BoneFrom(W, "hand", { 0.044f, 0, 0 }, BoxRow("survivor_a_handl", "hand"));
        Box far1[1] = { { { 1, 0, 0 }, Q{}, { 0.1f, 0.1f, 0.1f } } };
        CHECK(Drawn(far1, 1, &hand, 1) == 0 && far1[0].c.x == 1.0f && Drawn(far1, 1, &hand, 0) == 0);
        Box two[2] = { { { 0.04f, 0, 0 }, Q{}, { 0.1f, 0.1f, 0.1f } }, { { 0.06f, 0, 0 }, Q{}, { 0.1f, 0.1f, 0.1f } } };   // two shapes on one bone: one box
        CHECK(Drawn(two, 2, &hand, 1) == 1);
    }
    std::printf("limbparts_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
