// propopen.h - G4: an open container is open (plan 2026-12-15-one-sword-one-rifle-one-hold.md). The game gives a loose bucket ONE SOLID CYLINDER: nothing
// goes in, and it goes over nothing. On the loose copy that shape is replaced by a floor and walls (propopen_logic.h, out of PROPS' container_props.inc)
// on the same body: its mass, its inertia and everything of the game's stay as they are. A container with an open shape of its own is left alone.
// Plugin side, game thread, between physics steps. Log: [OPEN].
#pragma once
#include <cstdint>

#include "playerbody_logic.h"

namespace dlvr {

extern bool PropOpenReal;   // prop_open_real - G4. DEFAULT ON (what was opened stays open until its physics stops)

extern bool PropShapeFit;   // prop_shape_fit - N2: the fitting solids are asked everywhere, and go on the bodies of shape_props.inc's meshes. DEFAULT ON (off = as before)

extern bool PropBoxLimit;   // prop_box_limit - test 53: 240 boxes at most, far and resting props go back to their plain shape (propopen_logic.h). DEFAULT ON
extern bool PropSwapCalm;   // prop_swap_calm - test 5 H1: fitted boxes go in only where they stand no deeper in a neighbour than the plain shape did, and for 1 s after a swap a prop nothing of the player's touched goes no faster than 1 m/s sideways or up. DEFAULT ON
extern bool PileGuard;      // pile_guard - test 6 H2: a pile (frozen props standing 50 mm or more in each other) is woken by the player only - any other wake puts the member back where it was placed; a prop buried in the floor or the level is put back. DEFAULT ON

void PropOpenTick(uintptr_t player);
// obj is a loose container: open it now if it is not yet (the grip, right after it was woken). True = it is open.
bool PropOpenNow(void* obj);
// What fits obj, in `frame`: floor and walls, or its fitting boxes, whether its physics runs or sleeps, whether they are on its body yet or not.
// 0 = nothing does (or the caller's room is too small). ASK SolidsOf (playerbody.h), which knows the rest too.
int PropFitSolids(void* obj, const pbody::Pose& frame, pbody::Solid* out, int cap);
bool PropHasFit(const void* obj);   // is there such a shape for obj at all?
// The weapon in this hand is over an open container or in it: no holster is in the way there. A container that still sleeps is woken and opened.
bool PropOpenUnderWeapon(int hand);
bool PropOpenUnderNow(int hand);   // any thread: its last answer, while fistswap keeps asking
// The loose things that lie in obj now (any container of the table, opened by us or open by itself).
int PropOpenContents(void* obj, void** out, int cap);

}  // namespace dlvr
