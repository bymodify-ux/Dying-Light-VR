// parry.h - the physical block and parry (Jay after test vest-14): "We will use a physical block, our weapons meet the enemy weapon or
// arm during their swing, on human enemies only. A plain parry can drastically reduce damage, and a well timed one cancels damage and
// staggers the enemy. If we are bare handed, yes we can turn it into the body grab code. Blocks and parrys should cost stamina and
// weapon durability if the weapon is hit."
//
// HOW: the game thread tick (ParryTick, after the push) measures each hand's weapon (a capsule along the drawn holder's Y; bare hand =
// a sphere) against the arms of every HUMAN enemy hand collision tracks (handcoll.cpp, HandCollisionHumanArms) plus a guess of the
// enemy's weapon beyond its hand (along its forearm). A contact is remembered per enemy: when it started, how fast the weapon tip was
// moving then, and when it was last seen. The player's damage entry (gamedll +BA56D0, the function Bad Blood's own parry hooks - its
// byte pattern resolves uniquely in our gamedll; none of its code is used) is detoured: a melee hit from a HumanAI whose arm / weapon
// met ours within parry_block_window is a BLOCK (damage x parry_block_damage), and one whose contact STARTED within
// parry_perfect_window with the tip moving is a PARRY (the hit is cancelled and the enemy staggered by the game's own body bump).
// Both cost stamina ([PlayerDI+4936]+16). Weapon durability: the field is not known yet - a log-only probe looks for it ([PARRY-DURA]).
#pragma once

namespace dlvr {

extern bool  ParryEnable;          // parry_enable - master. DEFAULT ON.
extern float ParryBlockDamage;     // parry_block_damage - the share of a blocked hit's damage still taken (0.25)
extern float ParryBlockWindow;     // parry_block_window - a contact this recent (s) before the hit blocks it (0.40)
extern float ParryPerfectWindow;   // parry_perfect_window - a contact that STARTED this recently (s) is a parry (0.20)
extern float ParryStaminaCost;     // parry_stamina_cost - share of full stamina a block costs; a parry costs half (0.12)
extern float ParryReachM;          // parry_reach_m - extra contact margin, metres (0.05)

// Once gamedll is mapped (ovr2xr.cpp's install poll): the damage detour. One-shot; logs the result once.
void ParryInstall();
// Game thread, once per local player update (boneblend.cpp HookTail, after PushGrabTick). Off: one bool test.
void ParryTick();

}  // namespace dlvr
