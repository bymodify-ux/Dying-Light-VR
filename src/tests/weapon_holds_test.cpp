// weapon_holds_test.cpp - the DATA of the left hand's holds (plan section 13, M2): leftgrip_table.inc, lid_item_poses.inc, the guns' list.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "../ovr2xr/leftgrip_logic.h"
#include "../ovr2xr/wieldmirror.h"

#include "../ovr2xr/gun_family_fingers.inc"
#include "../ovr2xr/lid_item_poses.inc"

using namespace leftgrip;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

// EVERY weapon's approved left row is the mirror image of its right one - as the item's root, and as the Holder, which the wield, the carry
// and the let-go go through (LidHandWieldMap: left row x right row^-1 x the hold). Test 46: 11 knife rows were 180 deg off.
static void LeftRowsAreMirrors()
{
    int rows = 0;
    float worst = 0.0f, worstMm = 0.0f;
    for (const LidPoseRow& L : kLidPoses) {
        const int cls = HoldClassOf(L.mesh);
        if (cls < 0) { continue; }   // loot, boxes: their left hold is Jay's own
        ++rows;
        float Pr[12], Pl[12], Ri[12], T[12], X[12], want[12];
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) { Pr[4 * r + c] = L.relR[0][3 * r + c]; Pl[4 * r + c] = L.relR[1][3 * r + c]; }
            Pr[4 * r + 3] = L.relT[0][r];
            Pl[4 * r + 3] = L.relT[1][r];
        }
        dlvr::wm::Hold(Pr, 0, want);
        const float a = HoldAngle(Pl, want);
        dlvr::wm::InvOrtho34(Pr, Ri);
        dlvr::wm::Mul34(Pl, Ri, T);
        dlvr::wm::Mul34(T, kHoldClass[cls], X);
        dlvr::wm::Hold(kHoldClass[cls], 0, want);
        const float b = HoldAngle(X, want);
        if (!(a < 10.0f && b < 10.0f)) { std::printf("%s: left row %.1f deg, its Holder %.1f deg from the mirror\n", L.mesh, a, b); }
        CHECK(a < 10.0f && b < 10.0f);
        worst = std::fmax(worst, std::fmax(a, b));
        for (int r = 0; r < 3; ++r) { worstMm = std::fmax(worstMm, 1000.0f * std::fabs(X[4 * r + 3] - want[4 * r + 3])); }
    }
    std::printf("%d weapon rows: worst %.2f deg, %.2f mm from the mirror\n", rows, worst, worstMm);
    CHECK(rows == 169);
}

// a hold for every gun: each mesh gets a table hold, also as its "_hq" mesh; its side axis is the one a left gun is mirrored on (kWmAxis); the
// pump is as the headset measured it (test 46). The capture is for no gun.
static void EveryGunHasAHold()
{
    const float I12[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
    for (const GunMeshFam& G : kGunMeshFam) {
        const int cls = HoldClassOf(G.mesh);
        CHECK(cls >= 4);
        char hq[96];
        std::snprintf(hq, sizeof(hq), "%s_hq.msh", G.mesh);
        CHECK(HoldClassOf(hq) == cls);
    }
    for (const char* m : { "dlc_wn_crossbow_a_hq.msh", "dlc_wn_crossbow_a_upgrade_a.msh", "wn_crossbow_f_hq.msh" }) { CHECK(HoldClassOf(m) == 9); }
    for (int c = 4; c < kHoldClassN; ++c) { CHECK(dlvr::wm::Axis(kHoldClass[c]) == kWmAxis); }
    CHECK(std::fabs(HoldAngle(kHoldClass[HoldClassOf("wn_shotgun_b_hq.msh")], I12) - 103.3f) < 0.1f);
    CHECK(std::fabs(HoldAngle(kHoldClass[HoldClassOf("wn_shotgun_c_hq.msh")], I12) - 103.3f) < 0.1f);
    CHECK(HoldAngle(kHoldClass[HoldClassOf("wn_shotgun_a")], kHoldClass[HoldClassOf("wn_shotgun_b")]) > 10.0f);   // a pump is not held as a double barrel
    for (int type : { 18, 19, 20, 21, 22, 23, 24, 32, 34, 37 }) {
        for (int k = 0; k < 8; ++k) { CHECK(PickSource(true, (k & 1) != 0, (k & 2) != 0, (k & 4) != 0, HoldClassOfType(type) >= 0) != Source::Capture); }
    }
    CHECK(HoldClassOfType(35) == -1 && HoldClassOfType(-1) == -1);   // a bow keeps its own
}

int main()
{
    LeftRowsAreMirrors();
    EveryGunHasAHold();
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail;
}
