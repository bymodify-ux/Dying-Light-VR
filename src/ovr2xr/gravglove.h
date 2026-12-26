// gravglove.h - gravity gloves (Jay 2026-12-17): an open, empty hand whose palm points at a weapon lying about makes it glow; the grip takes hold of it from
// afar; a yank or a flick of the wrist sends it flying to that hand; the hand opens and closes again to catch it. Either hand. Rules: gravglove_logic.h.
// Never in the way of the fists: a fast hand, a hand at an enemy or an enemy in front of the palm lets nothing glow, and a blow lets go of it at once.
// Setting: gravity_gloves. Log: [GLOVE].
#pragma once
#include <cstdint>

namespace dlvr {

extern bool GravityGloves;   // gravity_gloves - DEFAULT ON

void GravGloveTick(uintptr_t player);                                                        // game thread, RegripTick
void GravGlovePoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);   // pad thread, RegripPoll
bool GravGloveHandOn(int hand);             // any thread: this closed hand has hold of a thing from afar - no fist
bool GravGloveHas(const void* obj);         // game thread: it is on its way to a hand: nothing else strikes it
bool GravGlovePointed(int hand);            // any thread: this open, empty hand has locked on to something: the satchel leaves it the press (GV1)
bool GravGloveHasGrip(int hand);            // any thread: its lock is fresh, or its hold / flight / still closed grip runs: what the poll withholds the grip for
bool GravGloveMagPointed(int hand);         // any thread: this open hand points at the dropped mag (public test 2 W2) - its press is the glove's

// THE LOOT PULL (Jay 2026-12-23: "Yes let's add the pull loot items", after upstream 1.2.5's gloves): items in an open chest or trunk
// and placed pickups (medkits, parts on a shelf - lidhand's Chest / Spawner kinds) are pointed at, held and yanked like a weapon; the
// yank hands them to lidhand's take (LidHandGloveTake, upstream's path) which flies them into the hand. Weapons and other DroppedItems
// keep their physics flight. Candidates: the game's own nearby gather (looting.cpp, HUD thread), at most every 100 ms.
extern bool GravityGloveLoot;   // gravity_glove_loot - DEFAULT ON (needs gravity_gloves and lid_by_hand)
bool GravGloveLootDue();        // HUD thread: true at most once per 100 ms while the loot pull can run - the caller then gathers
void GravGloveLootNearby(void* player, void* const* data, unsigned count, const char* noListWhy);   // HUD thread: that gather's list

// The arc (Jay 2026-12-18: "an arc of light that shows the weapon the gravity gloves are aimed at ... in the heat of combat, it's very difficult
// to see the weapon flash"): the palm and the thing, in the RENDERED view's right / up / back frame (m), as the grapple icon gets its target.
// state 1 = pointed at (it glows), 2 = held from afar, 3 = on its way. Written on the game thread, read on the submit thread (overlay.cpp).
extern bool GravityGloveArc;   // gravity_glove_arc - DEFAULT ON
extern bool GravityGloveHalo;  // gravity_glove_halo - DEFAULT ON: a light halo around the thing instead of its skin's flash (Jay 2026-12-18)
struct GloveArc { float palm[3] = {}, thing[3] = {}; int state = 0; };
bool GravGloveArcRead(int hand, GloveArc& out);   // false = nothing to draw for this hand, or older than 150 ms

}  // namespace dlvr
