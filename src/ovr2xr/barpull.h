// barpull.h - R4: two hands pull a rebar out of its barrel, and it becomes the game's own rebar weapon (impale_logic.h PullStep;
// plan 2026-12-15-spiked-props-and-carts.md). Plugin side. Hand index 0 RIGHT, 1 LEFT. Log: [REBAR-PULL].
//   The bars on a barrel are ONE rigid mesh in the game: what comes out is the whole bundle, and one bare bar is in the hand.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool RebarPull;   // rebar_pull - R4. DEFAULT ON

void BarPullTick(uintptr_t player);                  // game thread
bool BarPullHandActive(int hand);                    // any thread: this hand holds a bar
bool BarPullNear(int hand);                          // any thread: this hand is on a bar it could take
bool BarPullPoll(int hand, bool press, bool down);   // pad thread, HeavyPropGripPoll: true = the bar has this squeeze
bool BarPullPin(int hand, float pos[3], float rot[9]);   // the drawn hand stays on the bar

}  // namespace dlvr
