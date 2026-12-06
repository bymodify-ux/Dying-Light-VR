// grapple_rope_swing - the grappling hook as a rope you swing on, + the throw wait (the leoamaro01 fork's items 3 + 4, Jay's
// decisions 2026-12-02). Design docs/superpowers/specs/2026-12-02-grapple-rope-swing-design.md; trace
// docs/traces/20261202_1330_grapple_rope_swing.md. Pure decisions: grapplerope_logic.h.
#pragma once

#include <cstdint>

namespace dlvr {

extern bool GrappleRopeSwing;   // grapple_rope_swing - the one switch (ships ON: RUN GR3 GOOD, Jay "Ship ON")

// The RopeLocomotionController fields read / written by grapplerope.cpp AND cheats.cpp (one copy - trace 20261205_1510).
constexpr uintptr_t kRopeStateOff  = 0x48;        // its state: 2 attaching, 3 connected / the pull (INV-273 STATES)
constexpr uintptr_t kRopeTimeOff   = 0x60;        // +96  time in the pull (gr27 :260)
constexpr uintptr_t kRopeLimitOff  = 0x64;        // +100 its limit - the pull ends when time >= limit (gr27 :239-240 / :260)
constexpr uintptr_t kRopeHookOff   = 0x88;        // +136 the stored target = the hook point (INV-267)
constexpr int       kRopeStatePull = 3;

// The player walk call (boneblend.cpp walklook::Hook, game thread): true = `out` is the velocity to send instead of `in` (our rope
// holds the player, or the body flies free on the rope's last velocity). moveCtl = MoveController is the active IMoveController.
bool GrappleRopeWalk(uintptr_t player, const float in[3], float out[3], bool moveCtl);

// The pad chain (ovr2xr.cpp, pad thread): RT (p[0x09]) withheld while a rope holds; LT (p[0x08]) held back while the throw wait waits.
void GrappleRopePadByte(unsigned char* p);

}  // namespace dlvr
