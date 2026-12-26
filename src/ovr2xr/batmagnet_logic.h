// batmagnet_logic.h - a grenade tossed up is batted at the enemies (Jay 2026-12-17: "when I toss a grenade up into the air like a baseball, as it comes
// back down, I should be able to reliably connect my weapons to it ... just like the honing kick"; not knives, not thin blades). The swing is a line from the
// hand to the tip; it meets what hangs in the air where it passes it nearest. Pure; fistswap.cpp LiveTick runs it, tests/batmagnet_logic_test.cpp tests it.
#pragma once
#include <cmath>
#include <cstring>

#include "heavyprop_logic.h"

namespace batmag {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len;

constexpr float kReachM = 0.40f;                        // passing this near is a hit
constexpr float kSwingMps = 3.0f;                       // a swing, where it meets the thing: a weapon that is only carried past bats nothing
constexpr float kSideMps = 4.0f, kRiseMps = 1.5f;       // thrown, not tossed; still on its way up
constexpr float kGroundM = 0.35f;                       // this near over the ground it lies or rolls: the plain contact has it
constexpr float kLeaveMps = 14.0f, kMostMps = 20.0f;    // as a kick sends it (propkick_logic.h kAimedMps, kMaxMps)

// The weapon families (weaponphys_table.inc) with something to hit a ball with. Left out: knives, swords, machetes, sickles, saws, hooks, guns.
inline bool Bats(const char* family)
{
    static const char* const k[] = {
        "axe_bearded", "axe_double", "axe_felling", "axe_hatchet", "axe_onehand_war", "bat_alu", "bat_nailed", "bat_wood", "baton", "branch", "cane", "chicken_stick",
        "crowbar", "frying_pan", "gnome", "golf_club", "guitar", "hammer_claw", "hockey_stick", "mace", "mace_2h", "nightstick", "paddle", "pick", "pickaxe", "pipe",
        "pipe_fitting", "plank", "plank_nailed", "rake", "rebar", "rebar_bar", "saw_on_stick", "scepter", "shovel", "shovel_military", "signpost", "skullmace", "sledge",
        "sledge_spiked", "spiked_club", "warhammer_1h", "wrench", "wrench_blade" };
    for (const char* f : k) { if (family && std::strcmp(f, family) == 0) { return true; } }
    return false;
}

// Tossed up and hanging there or coming down.
inline bool Tossed(V3 v) { return v.x * v.x + v.z * v.z < kSideMps * kSideMps && v.y < kRiseMps; }

struct Line { V3 hand, tip; };
struct Near { float d = 1e9f, t = 0.0f, s = 0.0f; };    // how near; where along the weapon (0 hand, 1 tip); when between the two updates (1 = now)
inline Near At(V3 p, const Line& l)
{
    const V3 ab = Sub(l.tip, l.hand);
    const float l2 = Dot(ab, ab), t = l2 > 1e-6f ? std::fmax(0.0f, std::fmin(1.0f, Dot(Sub(p, l.hand), ab) / l2)) : 0.0f;
    return { Len(Sub(p, Add(l.hand, Mul(ab, t)))), t, 1.0f };
}
inline V3 Mix(V3 a, V3 b, float s) { return Add(a, Mul(Sub(b, a), s)); }

// One update: the weapon went from `was` to `now`, the thing from p0 to p1. True = this is the hit. Touching is a hit at once; passing within reach is one
// when the weapon has been at its nearest, so that the blow falls where the eye expects it.
inline bool Meets(const Line& was, const Line& now, V3 p0, V3 p1, float touchM, Near* out)
{
    constexpr int kSteps = 12;
    Near best;
    for (int i = 0; i <= kSteps; ++i) {
        const float s = static_cast<float>(i) / kSteps;
        Near n = At(Mix(p0, p1, s), { Mix(was.hand, now.hand, s), Mix(was.tip, now.tip, s) });
        n.s = s;
        if (n.d < best.d) { best = n; }
    }
    *out = best;
    return best.d <= touchM || (best.d <= kReachM && best.s < 1.0f);
}
// Forward or across, not the weapon being drawn back. look = the level way the player looks.
inline bool Forward(V3 contact, V3 look) { return Dot(contact, look) > -0.3f * Len(contact); }
inline float Leaves(float contactMps) { return std::fmax(kLeaveMps, std::fmin(kMostMps, 1.6f * contactMps)); }

}  // namespace batmag
