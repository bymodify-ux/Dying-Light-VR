// playerbody.h - H1: the player's own body, solid (plan 2026-12-15-one-sword-one-rifle-one-hold.md section 7). Head, chest, hips, two thighs, following the
// headset and the holsters' body frame. It stops the TARGET of a hand that holds a prop (physhold.cpp) and softly turns back loose props and ragdoll
// parts that fly in. It never makes a force on the player. An empty hand, a weapon hand, the vest and the holsters do not know about it.
// Plugin side, game thread. Log: [PBODY]. Rules: playerbody_logic.h.
#pragma once
#include <cstdint>

#include "bodygrab.h"          // BodyGrabHitbox
#include "playerbody_logic.h"

namespace dlvr {

extern bool PlayerBodySolid;   // player_body_solid - DEFAULT ON
extern bool PlayerBackstop;    // player_backstop - K3: the prop itself rests on the body, and what is inside comes out. DEFAULT ON (needs player_body_solid)
extern bool PropLimbReal;      // prop_limb_real - DEFAULT ON (off = the engine's 3 kg for every limb, and the whole boxes, air included)
extern bool HitCamProbe;       // hitcam_probe - S1 (local test 4): log only, [HITCAM] one line a hit reaction. DEFAULT ON

// FOR WEAPONS, READ ONLY: the shapes of this update, in the world. part = pbody::Part (head, chest, hips, right thigh, left thigh). Returns how many:
// 5, or 0 while the body is not known (no tracking yet, or the switch is off). Valid after PlayerBodyTick, the first call in PhysWorldTick.
struct PlayerShape { float a[3], b[3], r; int part; };
int PlayerBodyShapes(PlayerShape out[5]);

void PlayerBodyTick(uintptr_t player);

// ---- for the hold ----
struct PlayerBodyNow { pbody::Cap cap[pbody::kParts]; int n = 0; pbody::V3 chest, vel, fwd; float yaw = 0.0f; };   // yaw = the world's turn under the player
const PlayerBodyNow& PlayerBodyGet();
// N2: THE ONE ANSWER TO "what solids is this prop": a severed limb's boxes, a container's floor and walls, the fitting boxes of shape_props.inc, else the
// prop's plain box or cylinder. Hands, weapons, the palm, the player's body, the kick and the prop's own collision all use it. In `frame`; have room for
// pbody::kSolidsMax. Returns how many (0 = not known). what = its name for the log.
int SolidsOf(void* obj, const pbody::Pose& frame, pbody::Solid* out, int cap, const char** what = nullptr);
pbody::Solid SolidOfHitbox(const BodyGrabHitbox& x);   // one measured hitbox, in the world
// A severed limb's body gets its real weight (limb_weights.inc) when it is taken. Returns what it weighs now (kg), 0 = no row, or it could not be set.
float LimbWeigh(void* obj, int body);

}  // namespace dlvr
