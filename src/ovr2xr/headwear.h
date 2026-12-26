// headwear.h - N3 / K4: a bucket goes over a head, a tyre onto the shoulders; a zombie's and the player's (headwear_logic.h has the rules). The prop keeps its
// physics: our joint holds it to the head, and it and that body pass through each other. A zombie that wears a bucket does not see the player. A pull takes it
// off. Plugin side, game thread, except the two at the end. Log: [HEAD].
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropOverHead;   // prop_over_head - DEFAULT ON (needs prop_open_real and prop_shape_fit to be more than a picture)
extern bool BlindProbe;     // blind_probe - B1 (2026-12-18): log only, [BLIND] who asks a bucketed zombie's "is the player hidden" question. DEFAULT ON

void HeadWearTick(uintptr_t player);                                      // player 0 = everything is let go
void HeadWearHeld(void* obj, int id, int body, float kg, const char* mesh);   // a hand took it (off a head too)
bool HeadWorn(const void* obj);                                           // it sits on a head now: nothing of ours strikes, kicks or pushes it
bool HeadWearPasses(const void* obj);                                     // the player's own head is let into it now

// any thread
bool HeadWearAtHand(int hand);   // 0 right, 1 left: the palm is on something a ZOMBIE wears: the grip is for that, not for the zombie
bool HeadWearAtOwn(int hand);    // the empty palm is on what the PLAYER wears: a grip there is for that, not for a holster
float HeadWearDark();            // 0..1: how much of the player's view a thing over the head takes

}  // namespace dlvr
