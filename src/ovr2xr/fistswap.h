// fistswap.h - the weapon wheel's badges: FISTS (releasing the weapon wheel on it puts the game's own fists in the hand; trace
// docs/traces/20261202_1545_fists_badge.md; Jay 2026-12-02: "switch to the games fists, that way you can punch enemies", "added and
// shipped on" - no setting) and DROP (the game's own _ACTION_DROP_ITEM route - flat BACKSPACE; trace
// docs/traces/20261202_1640_wheel_pointer_drop.md, Jay: "An additional badge, for dropping the weapon that's in hand currently").
// Idea from thefreemike31's hold-to-wield handoff (none of its code); the routes are the game's own, read in OUR gamedll
// (ENGINE_ARCHITECTURE "Hiding the weapon ... the game's own pair", its FISTS and DROPPING addenda).
#pragma once

namespace dlvr {

// Pad thread (holster.cpp, weapons wheel only): the badges' state for the renderer - show = the weapons wheel is open and the game shows
// it; hot = which badge the pointer is on (wheel::kBadgeNone / kBadgeFists / kBadgeDrop).
void FistSwapPublishWheel(bool show, int hot);
// Pad thread: the weapons wheel was released on a badge and the game has committed its own (unchanged) slot - run that badge's action
// (wheel::kBadgeFists / kBadgeDrop) on the next local player update. Dropped if older than 1.5 s by then.
void FistSwapRequest(int kind);
// Render thread (overlay.cpp): draw the badges? (shown by the weapons wheel AND available: the SHA-pinned Steam build, single player,
// on foot, no scene). *hot = the badge pointed at.
bool FistSwapBadges(int* hot);
// Pad thread: may the badges take the pointer at all (same availability)? While false the weapons wheel behaves exactly as before.
bool FistSwapAvailable();
// Game thread, from boneblend.cpp HookTail after the game's player update. Idle: two volatile reads.
void FistSwapGameTick(void* vis);

}  // namespace dlvr
