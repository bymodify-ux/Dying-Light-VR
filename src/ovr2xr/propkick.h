// propkick.h - K1 (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 10): the game's kick, dropkick and slide, and a real foot with a tracker on it,
// hit props, items, live charges and what already lies on the ground as a ragdoll. The game's own hit on enemies is untouched: one that stands is never
// pushed here. Plugin side, game thread. Log: [KICK]. Rules: propkick_logic.h.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropKick;   // prop_kick - DEFAULT ON (off = no kick of ours at all; heavy_kick off = foot trackers kick nothing)
extern bool KickMagnet; // kick_magnet - N1: a kick takes the best thing in a zone before the feet, also out of the air. DEFAULT ON (needs prop_kick)

extern bool BatMagnet;  // bat_magnet - a swung bat, axe, shovel, hammer takes a tossed throwable out of the air and sends it as a kick does. DEFAULT ON
extern bool KickWakeFrozen;   // kick_wake_frozen - local test 4: a frozen item is woken (StartPhysics) before a kick takes or sends it. DEFAULT ON
extern bool KickWindow;   // kick_window - test 5 K2: a throwable or weapon let go of without a throw is the kick target for 2 s within 2.5 m of the feet, below the knees. DEFAULT ON
// The kick's own aim for whatever else sends something off (fistswap.cpp, the bat): from this point at this speed, at whoever the player looks at. out = the
// velocity, *said = what it aims at. from = null: only looks round (call it as the thing comes into reach: the enemies are led) and answers the level look.
bool KickAimFrom(uintptr_t player, const float* from, float mps, float* out, char* said, int n);

void PropKickTick(uintptr_t player);          // before the player's run is looked at
bool PropKickedJust(const void* obj);         // within the last 0.7 s: the body that follows the leg does not hit it a second time

}  // namespace dlvr
