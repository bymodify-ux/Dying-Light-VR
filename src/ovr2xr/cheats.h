// CHEATS - the Cheats tab's game side (plan docs/superpowers/plans/2026-12-04-cheats-tab.md; spec
// docs/superpowers/specs/2026-12-04-cheats-tab-design.md). Single-player only: every cheat acts only while the session reads
// single player, and puts back what it changed when switched off or when co-op starts.
#pragma once

namespace dlvr {

extern int CheatKickMult;   // cheat_kick_mult: 0..3 = 1x / 10x / 100x / 1000x (cheats_logic.h KickMultiplier)
extern bool CheatGodMode;              // cheat_god_mode
extern bool CheatBottomlessMag;        // cheat_bottomless_mag (Jay 2026-12-18): the magazine never empties, no reload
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

// PHYSICS S3 (plan 7.3): the player hurt by a sharp tip met too fast - health lowered by `amount` through the game's own SetHealth (the
// god-mode row's call, same vtable checks), never below 1 (a tip hurts; it does not kill through this path). Game thread. False + *why
// when refused (no player / the vtables not as verified / a fault / god mode on). before / after: health around the call.
bool CheatsHurtPlayer(float amount, float* before, float* after, const char** why);

// PHYSICS N3: this AI sees no player (a bucket over its head) until blind = false, through the invisible cheat's question (PlayerDI slot 289).
// Single player only. False = not possible (co-op, the hook was refused, 8 are blind already). The caller ends it when the AI is gone. Game thread.
bool CheatBlindAi(void* ai, bool blind);
// PHYSICS B1 probe (log only): the counts of who asked the question (PlayerDI slot 289) since the last call, keys as blindprobe_logic.h
// makes them; probe = also count the AIs without a bucket while one is blind. Returns how many were written (up to max); *lost = the
// questions that found no slot. Game thread.
long CheatHiddenCallers(bool probe, unsigned long long* key, long* n, long max, long* lost);

}  // namespace dlvr
