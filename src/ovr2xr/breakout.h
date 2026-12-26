// Physical breakout - shove a grabbing zombie off with both hands (spec docs/superpowers/specs/2026-10-24-physical-breakout-design.md).
#pragma once

namespace dlvr {

extern bool  BreakoutPhysical;        // breakout_physical - master. DEFAULT ON (was OFF, Tier C).
extern float BreakoutShoveSpeedMps;   // breakout_shove_speed_mps - the speed each hand must reach for a shove

void BreakoutPoll();                   // scePad poll thread: the shove detector
void BreakoutTick(void* playerVis);    // player-update tail (boneblend.cpp HookTail, game thread): the game call
bool BreakoutPlayerGrabbed();          // true while the game holds the player in a grab (melee throw guard)
void BreakoutInjectShove(const char* why);   // Round B: a grip wrench on the grabbing zombie counts as one shove (any thread)
bool BreakoutMeleeGateClosed();        // true while grabbed AND past the grab's first 500 ms AND not yet won (phase 6-8) - the swing hit gate
// rig_finisher_standdown (trace 20261206_2106): the player's finisher grab (types 7 / 8 Drop Attack, 10 Stun Kill, 11 / 12 Takedown).
void FinisherGrabTick(void* playerVis, bool on);   // player-update tail (HookTail, game thread), beside BreakoutTick
bool FinisherGrabActive();             // a finisher grab stamped within 250 ms
int  FinisherGrabType();               // its grab type, -1 = none

}  // namespace dlvr
