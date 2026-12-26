// leftgrip_logic_test.cpp - the left grip mirror (leftgrip_logic.h).
#include <initializer_list>
#include <cstdio>
#include <cmath>
#include "../ovr2xr/leftgrip_logic.h"

using namespace leftgrip;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }

static void RotAxis(const float ax[3], float deg, float o[9])
{
    const float a = deg * 0.01745329f, c = std::cos(a), s = std::sin(a), t = 1 - c;
    const float n = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    const float x = ax[0] / n, y = ax[1] / n, z = ax[2] / n;
    const float m[9] = { t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x,
                         t * x * z - s * y, t * y * z + s * x, t * z * z + c };
    for (int k = 0; k < 9; ++k) { o[k] = m[k]; }
}
static void To34(const float R[9], const float T[3], float o[12])
{
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { o[4 * r + c] = R[3 * r + c]; } o[4 * r + 3] = T[r]; }
}

int main()
{
    const float ax1[3] = { 0.267f, 0.535f, 0.802f }, ax2[3] = { -0.6f, 0.0f, 0.8f }, ax3[3] = { 0.0f, 1.0f, 0.0f };
    float Hr[9], hhRr[9], hhLr[9], relR[9];
    RotAxis(ax1, 77.0f, Hr);
    RotAxis(ax2, 30.0f, hhRr);
    RotAxis(ax3, -50.0f, hhLr);
    RotAxis(ax1, 120.0f, relR);
    const float hhRt[3] = { 0.09f, 0.02f, -0.03f }, hhLt[3] = { 0.095f, -0.01f, -0.02f }, relT[3] = { 0.12f, 0.05f, 0.01f };
    float hhR[12], hhL[12];
    To34(hhRr, hhRt, hhR);
    To34(hhLr, hhLt, hhL);
    Mirror m{};
    CHECK(MirrorGrip(Hr, hhR, hhL, relR, relT, -1, m));
    // a proper rotation, orthonormal
    CHECK(Near(Det3(m.rot), 1.0f, 1e-3f));
    float mt[9], I[9];
    Tr3(m.rot, mt);
    Mul3(m.rot, mt, I);
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { CHECK(Near(I[3 * r + c], r == c ? 1.0f : 0.0f, 1e-3f)); } }
    // the right hold in the right grip frame, by hand: Rot = Hr HH_R HH_L^T relR, Pos = Hr HH_R HH_L^T (relT - hhL.T)
    float K[9], L1[9], rot[9], hlT[9];
    Tr3(hhLr, hlT);
    Mul3(hhRr, hlT, K);
    Mul3(K, relR, L1);
    Mul3(Hr, L1, rot);
    const float d[3] = { relT[0] - hhLt[0], relT[1] - hhLt[1], relT[2] - hhLt[2] };
    float kd[3], pos[3];
    MulV(K, d, kd);
    MulV(Hr, kd, pos);
    // the mirror: position x negated, y z kept; basis = S rot T
    CHECK(Near(m.pos[0], -pos[0]) && Near(m.pos[1], pos[1]) && Near(m.pos[2], pos[2]));
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const float s = (r == 0 ? -1.0f : 1.0f) * (c == m.axis ? -1.0f : 1.0f);
            CHECK(Near(m.rot[3 * r + c], s * rot[3 * r + c]));
        }
    }
    // the item's long axis keeps pointing the same way forward / up (only the side flips): the non-mirrored columns' y and z
    for (int c = 0; c < 3; ++c) {
        if (c == m.axis) { continue; }
        CHECK(Near(m.rot[3 + c], rot[3 + c]) && Near(m.rot[6 + c], rot[6 + c]));
    }
    // the same item seen again: the same axis (no flip)
    Mirror m2{};
    CHECK(MirrorGrip(Hr, hhR, hhL, relR, relT, m.axis, m2) && m2.axis == m.axis);
    // a held axis is kept when another is only slightly better
    const int other = (m.axis + 1) % 3;
    Mirror m3{};
    CHECK(MirrorGrip(Hr, hhR, hhL, relR, relT, other, m3));
    CHECK(m3.axis == other || std::fabs(rot[m3.axis]) - std::fabs(rot[other]) > 0.15f);
    // identical handholders and identity rig: the left item is the right item reflected - its root mirrored across the grip's X
    float I3[9] = { 1,0,0, 0,1,0, 0,0,1 }, hh0[12];
    const float z3[3] = { 0, 0, 0 };
    To34(I3, z3, hh0);
    const float t2[3] = { 0.1f, 0.2f, 0.3f };
    Mirror m4{};
    CHECK(MirrorGrip(I3, hh0, hh0, I3, t2, -1, m4));
    CHECK(Near(m4.pos[0], -0.1f) && Near(m4.pos[1], 0.2f) && Near(m4.pos[2], 0.3f));
    CHECK(Near(Det3(m4.rot), 1.0f));
    // RightHoldOf: the same item hangs from either handholder the same way - identical handholders give P = [relR | relT - hh.T]
    {
        float P[12];
        RightHoldOf(hhL, hhL, relR, relT, P);
        bool same = true;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) { same = same && Near(P[4 * r + c], relR[3 * r + c]); }
            same = same && Near(P[4 * r + 3], relT[r] - hhLt[r]);
        }
        CHECK(same);
        // and the right hold's rotation agrees with MirrorGrip's (before its mirror): Hr x P.R == S^-1 rot T^-1
        RightHoldOf(hhR, hhL, relR, relT, P);
        float PR[9], HP[9];
        Rot34(P, PR);
        Mul3(Hr, PR, HP);
        for (int k = 0; k < 9; ++k) { CHECK(Near(HP[k], rot[k])); }
        float HPt[3];
        const float pt[3] = { P[3], P[7], P[11] };
        MulV(Hr, pt, HPt);
        CHECK(Near(HPt[0], pos[0]) && Near(HPt[1], pos[1]) && Near(HPt[2], pos[2]));
    }
    // the hold table (L1 (a)): what the headset measured (90.1 / 103.0 / 85.6 deg from the hand bone's frame) and how names are found
    {
        const float I12[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
        CHECK(std::fabs(HoldAngle(kHoldClass[HoldClassOf("wn_hammer_c_hq.msh")], I12) - 90.1f) < 0.2f);
        CHECK(std::fabs(HoldAngle(kHoldClass[HoldClassOf("wn_pistol_a_hq.msh")], I12) - 103.0f) < 0.2f);
        CHECK(std::fabs(HoldAngle(kHoldClass[HoldClassOf("wn_rifle_a_hq.msh")], I12) - 85.6f) < 0.2f);
        CHECK(HoldClassOf("wn_hammer_c_dm_a_hq.msh") == 0 && HoldClassOf("WN_HAMMER_C.msh") == 0);
        CHECK(HoldClassOf("wn_long_knife_a_hq.msh") == 1 && HoldClassOf("wn_pistol_d_hq.msh") == 4);
        CHECK(HoldClassOf("wn_hammer") == -1 && HoldClassOf("") == -1 && HoldClassOf(nullptr) == -1);
        // the 21 left draws of test 45: every mesh is in the table
        for (const char* mn : { "wn_hammer_c_hq.msh", "wn_hammer_c_dm_a_hq.msh", "wn_long_knife_a_hq.msh", "wn_machete_e_hq.msh", "wn_cleaver_d_hq.msh",
                               "wn_cleaver_a_hq.msh", "wn_short_axe_d_hq.msh", "wn_sickle_d_hq.msh", "wn_log_a_hq.msh", "wn_hammer_a_hq.msh",
                               "wn_pick_a_hq.msh", "wn_batton_a_hq.msh", "wn_pipe_b_hq.msh", "wn_branch_a_hq.msh", "wn_hammer_d_hq.msh",
                               "wn_pick_b_hq.msh", "wn_pick_c_hq.msh", "wn_log_d_hq.msh", "wn_pick_d_hq.msh", "wn_pipe_intro_hq.msh" }) {
            CHECK(HoldClassOf(mn) >= 0);
        }
        for (int i = 0; i < kHoldRowN; ++i) { CHECK(HoldClassOf(kHoldRows[i].mesh) == kHoldRows[i].cls); }
        for (const auto& H : kHoldClass) { float R9[9]; Rot34(H, R9); CHECK(std::fabs(Det3(R9) - 1.0f) < 1e-3f); }
        CHECK(HoldClassOfType(12) == 1 && HoldClassOfType(13) == 0 && HoldClassOfType(18) == 4 && HoldClassOfType(21) == 5 && HoldClassOfType(24) == 7 && HoldClassOfType(37) == 9);
        CHECK(PickSource(false, true, true, true, true) == Source::Table && PickSource(false, false, true, true, true) == Source::Stored);
        CHECK(PickSource(false, false, false, true, true) == Source::StoredType && PickSource(false, false, false, false, true) == Source::TypeSet);
        CHECK(PickSource(true, true, true, true, true) == Source::Table && PickSource(true, false, true, true, true) == Source::Stored);
        CHECK(PickSource(true, false, false, true, true) == Source::TypeSet && PickSource(true, false, false, true, false) == Source::StoredType);
        CHECK(PickSource(true, false, false, false, false) == Source::Capture);
    }
    // L1 (e): the two baked constants (boneblend.cpp kGripBaked): the whole turn, and gL turned by it IS the right one's mirror
    {
        const float gR[9] = { +0.105576f,-0.977430f,-0.182993f, -0.679423f,-0.205274f,+0.704449f, -0.726112f,+0.049957f,-0.685760f };
        const float gL[9] = { +0.328000f,-0.930516f,-0.162968f, -0.786322f,-0.364533f,+0.498814f, -0.523561f,-0.035465f,-0.851251f };
        float Rm[9], g[9];
        const float deg = LeftOntoMirror(gR, gL, 1.0f, Rm);
        Mul3(Rm, gL, g);
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { CHECK(std::fabs(g[3 * r + c] - gR[3 * r + c] * ((r == 0) != (c == 1) ? -1.0f : 1.0f)) < 2e-3f); } }
        std::printf("the drawn left hand is %.1f deg from the right one's mirror\n", deg);
        CHECK(deg > 28.0f && deg < 40.0f && std::fabs(Det3(Rm) - 1.0f) < 1e-3f);
        LeftOntoMirror(gR, gL, 0.0f, Rm);
        CHECK(std::fabs(Rm[0] - 1.0f) < 1e-6f && std::fabs(Rm[1]) < 1e-6f);
        float mir[9];   // a left hand that is the mirror already: nothing to turn
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { mir[3 * r + c] = gR[3 * r + c] * ((r == 0) != (c == 1) ? -1.0f : 1.0f); } }
        CHECK(LeftOntoMirror(gR, mir, 1.0f, Rm) < 0.1f);
    }
    // degenerate input refused
    float Z[9] = {};
    Mirror m5{};
    CHECK(!MirrorGrip(Z, hhR, hhL, relR, relT, -1, m5));
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
