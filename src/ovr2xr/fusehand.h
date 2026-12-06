#pragma once
// fusehand.h - the safe-zone fuse panel by hand (spec docs/superpowers/specs/2026-12-04-fuse-panel-by-hand-design.md, APPROVED;
// plan docs/superpowers/plans/2026-12-04-fuse-panel-by-hand.md Tasks 5-6; trace docs/traces/20261204_1118_fuse_hand.md). Rides the
// lid_by_hand switch (no key of its own). The decisions are fusehand_logic.h (tests/fusehand_logic_test.cpp).

namespace dlvr {

// HUD thread, from looting.cpp's NearbyHook beside LidHandOnNearby (every call): offers the gathered PhysicalSwitchDIs to the game
// thread and returns true when the game's current pick is a fuse panel this feature is READY on and that is OFF -> the caller applies
// the game's own null pick. Not ready (refused row / bone / export / a faulted write) or ON -> false: the game's prompt and press stay.
bool FuseHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount);

// Game thread, FIRST in LidHandTick: the far search, the fuses' writes, the hands, the TurnOn. padOwned[side] = an earlier poller owns
// that grip's press (lidhand's g_padOwned); lidOwns[side] = lidhand's own lid / item is in that hand. side 0 = right, 1 = left.
void FuseHandTick(const bool padOwned[2], const bool lidOwns[2]);

// side 0 = right, 1 = left (lidhand's sides). Holding = the hand owns a fuse (held or turning it in a socket). Busy = holding, or the
// hand is within reach of a fuse it could take (the grip's bumper is withheld, the climb grab / hip holster yield - the lids' rules).
bool FuseHandHolding(int side);
bool FuseHandBusy(int side);

}  // namespace dlvr
