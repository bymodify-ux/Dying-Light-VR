// physrebar.h - the rebar in a barrel (PHYSICS, plan section 11): R0 the [REBAR] probe (log only), R1 the rebar goes with its barrel.
// Plugin side, game thread.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PhysRebarProbe;   // physics_rebar_probe - [REBAR]: each spiked prop near the player and its rebar. DEFAULT ON

extern bool PropSpikedLoose;   // prop_spiked_loose - a spiked prop moves and takes its rebar along. DEFAULT OFF until proven in the headset

struct SpikeRef;   // propguard.h
// R1: hang every rebar in `sp` off this prop, at the place it has now. All of them or none (false = leave the prop anchored; the reason is
// logged once per prop and reason).
bool RebarCarry(void* obj, int id, const char* mesh, const SpikeRef* sp, int n);
// Does this prop carry its rebar? (also after the setting went off: what hangs together stays together until the level drops it)
bool RebarCarried(void* obj);
// R2: the prop that carries this rebar, or null.
void* RebarCarrierOf(const void* spike, int* id);
// R4: this rebar bundle leaves its prop for good: off the prop, and put far under the level. It is NOT destroyed - the game would show the static
// mesh again at the level's place. False = the engine did not move it (nothing has changed then).
bool RebarTakeOut(void* spike, int id);
// what the carried rebar adds to its weight (kg)
float RebarCarriedKg(void* obj, int id);
// This prop's physics never touches `other` (a game object), or does again (IPhysics slots 61 / 63). 1 = done, 2 = its physics is not running (the
// list went with it), 0 = not the function that was read, -1 = a fault. The list dies with the prop's physics: say it again from time to time.
int PhysTouch(void* prop, void* other, bool touch);
// N3: puts obj there by the engine's SetWorldXform. Read 2026-12-16 for a body that runs (engine of 2026-11-29): +13C8C0 writes the object's matrix and
// tells its physics (+3CAE80 for a single body), which marks itself "moved from outside" (+0xB3) and takes the object's matrix over at its next update
// (+3A7140). The engine's own path, not a write into the body. The speed stays. False = no such export / a fault.
bool PropPlaceAt(void* obj, const float W[12]);
void RebarCarryTick(uintptr_t player);
// One update (propguard's tick). Reads only.
void RebarProbeTick(uintptr_t player);

}  // namespace dlvr
