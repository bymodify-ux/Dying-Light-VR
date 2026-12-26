// heldkeep.h - a held weapon stays in its hand while the other hand throws, drinks, heals or picks something up (2026-12-16, Jay: "Nothing
// should disappear my weapon unless I holster it or drop it"). The rule is heldkeep_logic.h. While a LEFT hand's throwable sits in the game's
// right hand slot, the weapon the right hand holds is drawn by a copy of its model. Game thread. Log: [KEEP]. Setting: held_keep.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool HeldKeepEnable;   // held_keep - DEFAULT ON

void HeldKeepOwn(int hand, uintptr_t item);                          // fistswap: an own selection put this in the hand (no weapon = empty)
void HeldKeepTick(uintptr_t player, void* vis, bool usable, unsigned long long userMs, bool stayEmpty);   // userMs: the last D-pad / wheel press. FistSwapGameTick, before anything reads the slots
uintptr_t HeldKeepExpect(int hand);                                  // the weapon the hand should hold, 0 = none
bool HeldKeepWaits(int hand, uintptr_t item);                        // the hand holds it, though its slot may say otherwise for now
bool HeldKeepHides(int hand, uintptr_t model);                       // this model is the game's copy of the other hand's item, over a held weapon
bool HeldKeepShows(int hand, uintptr_t model);                       // the kept weapon itself, during a throw: not to be hidden with it

}  // namespace dlvr
