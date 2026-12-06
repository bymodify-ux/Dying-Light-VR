// Bounded native HangFromEdge -> physical-grip handover. Player-update tail only.
#pragma once
#include <cstdint>
namespace dlvr {
struct NativeClimbSurface {
    float first[3]{}, second[3]{}, normal[3]{};
    unsigned short flags=0xFFFF;
    unsigned ageMs=0;
    bool valid=false;
};
// Read the same retained edge segment fed by the native A-climb detector.
// This does not start traversal or extend its lifetime. Caller must still prove
// physical hand reach and a fresh collision contact at the selected point.
void NativeClimbSurfaceTick(); // Exact-signature passive tap installation; game owner only.
// trace 20261127_1530: the +B70110 ledge-search aim counters: steered, no hold published, other owner / co-op, degenerate, fault;
// trace 20261127_1545 adds [5] = steers aimed at the body-line point (the rest aimed at the anchor itself).
void NativeAimCounters(long long out[6]);
// trace 20261127_1630: the +BD4450 look-raise counters: raised, not needed (look already within 30 deg), fault.
void NativeLookCounters(long long out[3]);
NativeClimbSurface NativeClimbSurfaceQuery(uintptr_t player);
struct NativeLedgeSnapshot {
    uintptr_t player=0, edge=0, walk=0, body=0;
    int classification=-1, traversal=-1;
    float beganAt=0, settleDuration=0;
    bool active=false, stableHang=false;
};
// Read-only. Only stable native state 1 (HangFromEdge), local player, no departure
// impulse and either absent or verified free walking physics qualify.
// Existing walk bodies require gravity enabled. Other traversal states stay native.
NativeLedgeSnapshot NativeLedgeQuery(uintptr_t player);
enum class NativeLedgeStopResult { Refused, Stopped, Fault };
// Caller must hold a fresh, explicit empty-hand grip with revalidated static contact.
// Rechecks native identity/state, invokes the game's Stop once, and verifies inactive.
// No raw physics/controller writes. Caller waits for a freshly resolved walk body.
NativeLedgeStopResult NativeLedgeStopStableHang(const NativeLedgeSnapshot& expected);
}
