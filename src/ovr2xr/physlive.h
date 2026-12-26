// physlive.h - B5a (plan 9.3 item 3 / 9.4): a LOG-ONLY probe of what drives a living AI's body near the player's hands, before any live
// hold is built (B5b waits on this log). Plugin side, game thread. Reads only - nothing is written to the game.
// For each live AI within 2 m of a hand, and each live enemy a hand holds (bodygrab's BodyGrabHeldLiveAi - knocked down): does it have
// a ragdoll now, of what class, the CODEPhysicsRagdoll state / flags, its settings object's AnimSpeedInfluence (physbody.h
// BodyLiveRagdoll), its bodies (count, gravity on, mean speed) against its root's speed. One line when first seen and one on each change;
// while held, one every 2 s.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PhysLiveProbe;   // physics_live_probe - the [LIVE] probe (log only). DEFAULT ON

void LiveProbeTick(uintptr_t player);

}  // namespace dlvr
