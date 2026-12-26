#pragma once
// switchhand.h - the lever and the safe-zone switch by hand (spec docs/superpowers/specs/2026-12-09-lever-and-safezone-switch-by-hand-
// design.md, APPROVED; plan docs/superpowers/plans/2026-12-09-lever-and-safezone-switch-by-hand.md Tasks 5-6; trace
// docs/traces/20261209_1435_switch_hand.md). Rides the lid_by_hand switch (no key of its own); the flip point is lid_open_frac. The
// decisions are switchhand_logic.h (tests/switchhand_logic_test.cpp).

namespace dlvr {

extern bool SwitchUseByHand;   // switch_use_by_hand - DEFAULT ON: a grip inside a switch that has no handle (the school keys' wardrobe) runs the game's own use

// HUD thread, from looting.cpp's NearbyHook beside FuseHandOnNearby (every call): offers the gathered PhysicalSwitchDI /
// PhysicalSwitchDayTime objects to the game thread and returns true when the game's current pick is a switch this feature is READY
// on and that the game would offer now (Publishable) -> the caller applies the game's own null pick. Otherwise false: the game's
// prompt and press stay.
bool SwitchHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount);

// Game thread, in LidHandTick right after FuseHandTick: identify, re-validate, the hands, the handle's writes, the flip. padOwned[side] =
// an earlier poller owns that grip's press (lidhand's g_padOwned); owns[side] = that hand already holds a lid / an item / a fuse.
// side 0 = right, 1 = left.
void SwitchHandTick(const bool padOwned[2], const bool owns[2]);

// side 0 = right, 1 = left. Holding = the hand holds a switch handle (until it lets go, also after its flip). Busy = holding, or the
// hand is within reach of a handle it could take (the grip's bumper withheld, the climb grab / hip holster yield - the lids' rules).
bool SwitchHandHolding(int side);
bool SwitchHandBusy(int side);

// Any thread (the rig solve, boneblend SolveArmIk - trace 20261209_1530, Jay SW1 option "A"; trace 20261209_1605 the fist point): while
// hand `side` (0 = right, 1 = left) holds a switch handle, the handle point in world the hand's FIST point is pinned to (PinTarget: the
// lever's knob line at that hand's spot) and that fist point as an offset from the handholder in the hand's own frame (kFistOffset) -
// the caller adds it to the hand point it places. The wrist keeps its tracked rotation. False when not held, stale (> kPinFreshMs since
// the game tick published it) or lid_by_hand is 0.
bool SwitchHandPin(int side, float worldGrip[3], float handOffset[3]);

// Any thread (the rig solve - trace 20261209_1625, the LEVER HOLD): while hand `side` holds a switch whose row has a posed hold (the
// lever), that hand's bone origin (pos) and rotation (rot, 3x3 row-major, basis in the COLUMNS) in world - Jay's pose carried by the
// handle (the zipline grip's form, climbing.cpp ClimbZipHand). SwitchHandPin is false for that hand then. False otherwise / stale.
bool SwitchHandPose(int side, float pos[3], float rot[9]);

}  // namespace dlvr
