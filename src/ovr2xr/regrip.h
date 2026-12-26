// regrip.h - grab the weapon anywhere (Round D; Jay: "I want the auto equip to hit the grips every time. But I then want freedom to
// grab the weapon anywhere and still use it to it's full effect").
// Equipping lands on the authored grip, as before. Then the OTHER, empty hand squeezes anywhere on the melee weapon's body (its
// physical body, heavyprop.cpp's weapon parts) and pulls: the weapon slides through the holding hand along its own long axis with the
// pulling hand (choke up, hold it by the head, push a drum with the far end). Letting go keeps the new hold; the hit, reach and body
// all follow the weapon (nothing scales the damage). Re-equipping returns to the authored grip. A press the two-handed melee grip or
// the off hand's shaft grip claims stays theirs (they run first). Melee only (types 11..17) - never a gun or a bow.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool WeaponRegrip;   // weapon_regrip

void RegripTick(uintptr_t player);                                              // game thread, after HeavyPropTick
void RegripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);   // pad thread, after the heavy hold's poll
// boneblend's item placement, every update for each hand's item: the slide (m) along the item-frame axis uItem. False = none.
bool RegripOffset(int hand, uintptr_t item, float* slide, float uItem[3]);
bool RegripHandBusy(int hand);   // this (empty) hand is pulling a weapon through the other

// Any thread (handpass.cpp). What the hand does with its weapon: 1 = it is at a holster, the satchel or a vest spot (or that is not known), 2 = the
// other hand holds the weapon too, 4 = it holds it elsewhere than at the main grip.
int WeaponHandHold(int hand);
bool RegripClaimed(int hand);    // any thread: this (empty) hand's grip is the slide's, from the poll that took it
bool RegripNear(int hand);       // any thread: this (empty) hand is on the body of the other hand's melee weapon - its grip slides it

}  // namespace dlvr
