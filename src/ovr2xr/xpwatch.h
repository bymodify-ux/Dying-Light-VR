// XP WATCH (item XP1, 2026-12-19) - who does the game credit for a kill, and which skill tree gets how much? (log)
// XP2 (2026-12-20): a kill by a dropped prop / a concrete block also pays the game's own ENVIRONMENT KILL (Agility).
#pragma once

namespace dlvr {

void XpWatchTick();                   // game thread; installs the two detours once a player exists, then one bool test
void XpWatchNoteOurHit(void* enemy);  // just BEFORE a hit of ours goes to the game (pushgrab.cpp PushGrabImpactHit)

void XpNoteEnvHit(void* enemy, const char* how);   // XP2: just before a hit that makes this death an environment kill; how: a literal

}  // namespace dlvr
