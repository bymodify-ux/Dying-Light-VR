// CHEATS - the Cheats tab's game side (plan docs/superpowers/plans/2026-12-04-cheats-tab.md; spec
// docs/superpowers/specs/2026-12-04-cheats-tab-design.md). Single-player only: every cheat acts only while the session reads
// single player, and puts back what it changed when switched off or when co-op starts.
#pragma once

namespace dlvr {

extern int CheatKickMult;   // cheat_kick_mult: 0..3 = 1x / 10x / 100x / 1000x (cheats_logic.h KickMultiplier)
extern bool CheatGodMode;              // cheat_god_mode
extern bool CheatUnlimitedAmmo;        // cheat_unlimited_ammo
extern bool CheatInfiniteDurability;   // cheat_infinite_durability
extern bool CheatUnlimitedFuel;        // cheat_unlimited_fuel
extern bool CheatUnlimitedLockpicks;   // cheat_unlimited_lockpicks
extern bool CheatInvisible;            // cheat_invisible
extern bool CheatGrappleRange;         // cheat_grapple_range
extern bool CheatGrappleNoCooldown;    // cheat_grapple_no_cooldown
extern bool CheatLowGravity;           // cheat_low_gravity

// Single player read from the game's session (cheats.cpp CheatSessionSolo, file-local): false in co-op or when unreadable.
bool CheatsAllowedNow();

// The cash button (menu thread): queues one $200,000 gift; CheatsTick makes the game call on the game thread.
void CheatCashPress();

// Every cheat row, once per game update (game thread; boneblend.cpp playertail::HookTail, whatever diag_bone_blend_probe says).
void CheatsTick();

// The infinite grapple range row is APPLIED (ON, single player, the variable written) - grapplerope's long-catch auto-pull
// (trace 20261205_1300). Not the raw menu value: in co-op the row is greyed and this stays false.
bool CheatGrappleRangeActive();

}  // namespace dlvr
