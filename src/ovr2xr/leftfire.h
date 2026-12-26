// Left-hand gun firing (test vest-20 research build). See leftfire.cpp.
#pragma once
#include <cstdint>

namespace dlvr {

extern int LeftFireMode;   // left_fire_mode: 0 off, 1 the akimbo fire entry (+DA6CD0), 2 the fire action (0x8B), 3 the trigger action (0xA1)

// Game thread (FistSwapGameTick), every update: `leftGun` = the left hand holds a gun. Reads the left trigger and drives the game's
// LEFT fire controller (PlayerDI + 0xC20, WeaponFireControllerLeft).
void LeftFireTick(uintptr_t player, bool leftGun);

extern bool LeftReloadTap;   // left_reload_tap (test vest-22): a D-pad-left tap reloads a gun in the left hand
void LeftReloadRequest();    // pad thread: one tap; LeftFireTick (game thread) starts the left controller's reload

}  // namespace dlvr
