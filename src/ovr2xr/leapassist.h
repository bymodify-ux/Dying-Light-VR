// leapassist.h - leap_help: landing help on the level designers' own leap points (the tall poles, Old Town's hotel signs and street lamps).
// Rules: leapassist_logic.h. Single player only.
#pragma once
#include <cstdint>

namespace dlvr {
extern bool LeapHelp;   // leap_help

// decalseat.cpp, the engine's static-object load (any thread): the placed pieces of this map. self = the engine's CSimpleObjects, its instance array
// filled (48 bytes each), not handed to any reader yet. Reads only.
void LeapHarvest(void* self, const unsigned char* instances, unsigned count);
// boneblend.cpp walklook::Hook, the player's walk call (game thread): true = send `out` instead of `in`.
bool LeapWalk(uintptr_t player, const float in[3], float out[3], bool moveCtl);
// The player is in the air with no hand on a hold (known while leap_help is on).
bool LeapInAir();
// climbing.cpp: in the air, a point a closing hand should search from - a step of the way to a leap point near it. step 0..2. false = none that far.
bool LeapHandPoint(uintptr_t player, const float hand[3], int step, float out[3]);
// climbing.cpp: the held edge is a leap point's top - its middle. false = an ordinary ledge.
bool LeapTopMiddle(const float lip[3], float mid[3]);
// climbing.cpp: a climb-up ended there - the body is held on the middle for a moment, as after a landing.
void LeapOnTop(const float mid[3]);
}  // namespace dlvr
