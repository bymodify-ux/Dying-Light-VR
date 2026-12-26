// throwpose_logic.h + throwable_poses.inc: every throwable of the armory (dlvr_armory_items.log, 2026-12-19) has a finger pose, or is on the list of
// those that keep the game's own hold - and the firecracker's hand is closed.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../ovr2xr/throwpose_logic.h"
#include "../ovr2xr/throwable_poses.inc"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s (%s)\n", __LINE__, #x, g_who); } } while (0)
static const char* g_who = "";
static int Row(const char* m) { return throwpose::RowFor(m, kThrowPoses, kThrowPoseCount); }
static float Bend(int row, int pin)   // how far a pin is turned from the open rest hand, degrees
{
    float tr = 0.0f;
    for (int k = 0; k < 9; ++k) { tr += kThrowPoses[row].pin[pin][k] * kThrowPinRest[pin][k]; }
    return std::acos(std::fmax(-1.0f, std::fmin(1.0f, 0.5f * (tr - 1.0f)))) * 57.29578f;
}

int main()
{
    for (const char* m : { "bottle_e_explosive.msh", "cola_can_use.msh", "item_acid_a_th.msh", "item_burning_a_th.msh", "item_freeze_a_th.msh", "smoke_granade_static.msh",
                           "watermelon_a.msh", "wn_bomb_b.msh", "wn_dynamite_a.msh", "wn_grenade_a.msh", "wn_petard_a.msh", "wn_shuriken_a.msh", "wn_shuriken_b.msh",
                           "wn_snowball_a.msh", "wn_throwing_axe_a.msh", "wn_throwing_axe_b.msh", "wn_throwing_axe_c.msh", "wn_throwing_knife_a.msh", "wn_throwing_knife_b.msh" }) {
        g_who = m;
        const int r = Row(m);
        CHECK(r >= 0);
        if (r < 0) { continue; }
        float sum = 0.0f;
        for (int p = 1; p < kThrowPinCount; ++p) { sum += Bend(r, p); }
        CHECK(sum > 150.0f);             // a hand closed on something, not the open rest
    }
    for (const char* m : { "armored_rock.msh", "flare_a.msh", "loot_ok_bottle_d.msh", "spit_grenade_blob.msh", "wand_fire_freeze.msh", "radio_switch.msh", "weapon_fists.msh" }) {
        g_who = m;
        CHECK(Row(m) == -1);             // no pose yet: give it one in Blender, then move it up
    }
    g_who = "the firecracker";
    const int f = Row("data/meshes/WN_PETARD_A.msh");
    CHECK(f >= 0 && f == Row("wn_petard_a"));
    for (int p : { 5, 6, 7, 8, 9, 10, 11, 12, 13 }) { CHECK(Bend(f, p) > 10.0f); }   // index, middle, ring: every joint
    CHECK(Row("wn_grenade_a_hq.msh") != Row("wn_grenade_a.msh") && Row("wn_shuriken_a.msh") == Row("wn_shuriken_a_hq.msh"));
    CHECK(Row("") == -2 && Row(nullptr) == -2 && Row("wn_petard") == -1);
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
