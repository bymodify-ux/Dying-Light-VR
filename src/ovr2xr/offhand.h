// Off-hand shaft grip (two-hand test 4, Jay 2026-12-11: "either hand can act as primary, allow us to attach our free hand to the weapon
// and act as a full two handed feature"). The RIGHT hand-led two-handed grip is twohand.cpp (the left hand onto the right weapon);
// this is its mirror for a LEFT-held two-handed melee weapon: the empty right hand grips its shaft. The right hand is drawn on the
// shaft through the hand pin boneblend already has for the buggy wheel (BuggyPinMode kPinShaft: the palm's grip centre on the shaft
// point, the hand's rotation the controller's, the wheel-grip finger curl), R1 is withheld while it holds, and the left weapon then
// strikes with full damage (swing.cpp).
#pragma once

namespace dlvr {

extern bool OffHandGrip;   // off_hand_grip - DEFAULT ON

// Game thread, every frame (swing.cpp LeftReadWorld): eligible = the left hand holds a two-handed melee weapon and the right hand is
// empty; holder34 = that weapon's "Holder" world (3x4, row-major, translation in [3] [7] [11]); rightGrip = the right grip's world point.
// Test 32 plan P2.3: leftMelee = the left hand holds ANY melee weapon (then a line once per second names eligible yes/no and why);
// why = the refusal (null when eligible); mesh = its normalised mesh name (may be null); shaftLocal = the inventory's shaft direction in
// the Holder frame (bladeline row dir), null = the measured default.
void OffHandFeed(bool eligible, const float holder34[12], bool haveRight, const float rightGrip[3], bool leftMelee = false,
                 const char* why = nullptr, const char* mesh = nullptr, const float* shaftLocal = nullptr);
// boneblend ItemCtlPlace, hand 1, a two-handed left weapon: the world it was just DRAWN at (w = 3x4 as above; may carry scale).
// Preferred over the swing feed's read, which can be the engine's own (pre-placement) pose - test two-hand-5's "flashing".
void OffHandFeedPlaced(const float w[12]);
// Pad thread, once per poll, after the holsters (holsterOwnsR = a right holster took the press). True = the right grip is the shaft
// grip this poll - not R1.
bool OffHandPoll(bool vrGripOn, bool holsterOwnsR);
// The right hand holds the left weapon's shaft (lock-free).
bool OffHandGripping();
// boneblend's hand pin for side 0 while gripping: pos = the shaft point (world), mode = kPinShaft. False otherwise.
bool OffHandPin(int side, float pos[3], float rot[9], int* mode);

}  // namespace dlvr
