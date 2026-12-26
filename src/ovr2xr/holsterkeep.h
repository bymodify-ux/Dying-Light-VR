// holsterkeep.h - the holsters survive a load, a death and a restart (Jay, test 41: "persistant holsters. Every load or death resets
// holsters"). fistswap.cpp (weapon slots) and vest.cpp (vest slots) report what they hold; this writes dlvr\holsters.txt when it changes
// and gives the last session's rows back. Game thread only.
#pragma once
#include "holsterkeep_logic.h"

namespace dlvr {

extern bool HolstersPersist;   // holsters_persist - the file; off = the holsters are still put back after a death / load, not after a restart

const holsterkeep::Data& HolsterKeepLoaded();                      // last session's rows (read once; empty when off or no file)
void HolsterKeepWeapon(int slot, const holsterkeep::Weapon& w);    // id -1 = the slot is free
void HolsterKeepVest(int slot, const holsterkeep::Vest& v);
void HolsterKeepTick();                                            // writes at most once a second, only when something changed

}  // namespace dlvr
