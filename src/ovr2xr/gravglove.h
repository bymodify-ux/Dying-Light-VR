// gravglove.h - gravity gloves, PICKUPS ONLY (spec docs/superpowers/specs/2026-12-21-gravity-gloves-design.md, plan
// docs/superpowers/plans/2026-12-21-gravity-gloves.md Task 7, trace docs/traces/20261221_1420_gravity_gloves.md). Point an open, steady,
// empty hand's palm at an item up to the game's own gather range (~2.6 m): it shows the game's own `_hl` highlight skin (when the mesh has
// one) and the controller buzzes; squeeze to lock, pull toward you and it flies to the hand (lidhand's take and placement), open the grip
// to cancel. Only lidhand's item kinds (chest items, dropped items, placed spawners) - never props, bodies, canisters (Jay 2026-12-21:
// "I don't agree with it being able to grab other objects"). The decision is gravglove_logic.h (unit-tested).
#pragma once

namespace dlvr {

extern bool GravityGloves;   // gravity_gloves - the feature (needs lid_by_hand: the take and the flight are lidhand's)

// HUD thread (looting.cpp NearbyHook, both HUD callers): true at most once per 100 ms while gravity_gloves and lid_by_hand are on - the
// caller then runs the gloves' gather. Off: one bool test. COST: one interlocked compare-exchange.
bool GravGloveGatherDue();
// HUD thread, right after that gather: classify (lidhand's rule, carriables dropped) and publish the candidates for GravGloveTick.
// data == nullptr -> no list this time; noListWhy names the reason (logged once).
void GravGloveOnNearby(void* player, void* const* data, unsigned count, const char* noListWhy);
// Game thread, from LidHandTick after the catch and BEFORE the hands (so a pull's take runs in the same tick). gravity_gloves=0 -> one
// bool test (a lit item's skin is restored first if it was switched off live).
void GravGloveTick();
// Any thread: hand `side` (0 RIGHT, 1 LEFT) shows / locks / flies a target - LidHandPoll withholds that hand's bumper while its grip is
// down. COST: one volatile load.
bool GravGloveOwns(int side);

}  // namespace dlvr
