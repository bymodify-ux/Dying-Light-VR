// propguard.h - F1: props that are part of the level stay put, and no prop floats (propguard_logic.h has the rules). Plugin side, game thread.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropAnchorSpiked;   // prop_anchor_spiked - a prop with a Spikes object inside it is fixed. DEFAULT ON
extern bool PropLiftGuard;      // prop_lift_guard    - a prop that rises by itself is held down, the third time put to rest. DEFAULT ON

// propindex: an object seen for the first time that is no prop - kept when it is a `Spikes`.
void PropGuardNoteObject(void* obj, int id);
// Is this prop part of the level? Decides (and logs [ANCHOR] once) while it is still frozen; remembers the answer. False with the setting off.
bool PropAnchored(void* obj);
// The rebar inside a prop's box: the Spikes objects, and the level's spots where the rebar is still a static mesh (obj = nullptr). Returns the
// count. Reads only; does not need the setting. (R0)
struct SpikeRef { void* obj; int id; const char* mesh; float pos[3]; };
int PropSpikesIn(void* obj, SpikeRef* out, int max);
// R2: the live Spikes objects within r of c (where they are now). Reads only; does not need the setting.
int PropSpikesNear(const float c[3], float r, SpikeRef* out, int max);
// What obj's body touches now, one entry per thing (what it passes through already is not in it). obj = null: the level, or a thing the game does not name.
struct Touched { void* obj; int id; bool anchored, moves; int contacts; char mesh[48]; };
int PropTouches(void* obj, int body, Touched* out, int cap);
bool PropMeshName(void* obj, char* out, int n);   // a model object's mesh, as the engine names it
// Is this spike also inside a prop other than `obj`?
bool PropSpikeShared(const SpikeRef& s, const void* obj);
// R1: put this prop back at `placed` (a world transform), at rest, and anchor it there. False = its physics would not stop, or no room.
bool PropGuardReturn(void* obj, int id, const char* mesh, const float placed[12]);
// our code wrote to this prop's body: propguard::Wrote bits, and how much upward speed it gave (m/s, 0 = none)
void PropGuardWrote(const void* obj, unsigned what, float upMps = 0.0f);
// a blast went off: props within r are excused for a second
void PropGuardBlast(const float p[3], float r);
// test 6 H2: what of the player's touched this prop within `ms` (propguard::Wrote bits, the touches only; 0 = nothing). names = their names, or "".
unsigned PropGuardTouchedWithin(const void* obj, unsigned ms, char* names = nullptr, int n = 0);
// test 6 H2: a blast (PropGuardBlast) within its radius of p in the last `ms`
bool PropGuardBlastNear(const float p[3], unsigned ms);
// test 6 H2: its world transform now (the one PropGuardPutBack takes)
bool PropGuardPose(void* obj, float W[12]);
// test 6 H2: put it back at `placed`, at rest - NOT anchored: the player may take it after. False = its physics would not stop, or the place was not written.
bool PropGuardPutBack(void* obj, int id, const float placed[12]);
// test 6 H2: its body's speed written by the body's own setter (the one PutToRest and the lift guard use). False = no body, no setter, or a fault.
bool PropGuardSetBodyVel(void* obj, const float v[3]);
// One update, after the index's own work.
void PropGuardTick(uintptr_t player);

}  // namespace dlvr
