// impale.h - R2: a loose prop or a dead body that comes down on a rebar point stays on it; R3: a rebar barrel that the player set moving runs its
// points into the living (impale_logic.h; plan 2026-12-15-spiked-props-and-carts.md). Plugin side, game thread. Log: [IMPALE].
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropImpale;         // prop_impale - R2. DEFAULT ON (off: what is on a spike comes off it)
extern bool PropImpaleLiving;   // prop_impale_living - R3. DEFAULT ON (needs prop_spiked_loose: only a spike that moves with its prop does it)

void ImpaleTick(uintptr_t player);
bool ImpaleHolds(const void* obj);         // obj is on a spike now
void ImpaleSpikeGone(const void* spike);   // R4: this spike is about to be taken away - what is on it comes free

// One bar of a rebar bundle, in the world now. tip + the unit way it points; freeM = how far it stands out of its prop.
struct BarNow { void* spike = nullptr; int id = -1, row = -1; float tip[3] = {}, axis[3] = {}; float freeM = 0.0f, sideM = 0.0f; };
// The bars of the live bundles within r of p (at most max, whole bundles). Reads only.
int ImpaleBarsNear(const float p[3], float r, BarNow* out, int max);

}  // namespace dlvr
