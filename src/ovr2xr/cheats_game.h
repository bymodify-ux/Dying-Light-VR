// CHEATS - the shared game accessors (plan docs/superpowers/plans/2026-12-04-cheats-tab.md Task B0; trace
// docs/traces/20261205_1145_cheats_rows.md). Every address goes through dlvr::buildrva::Gd(); every read / write is SEH-guarded and
// answers false / 0 / nullptr instead of faulting. Game thread only (CheatsTick), except GameBase.
#pragma once

#include <cstdint>

namespace dlvr {
namespace cheatgame {

uintptr_t GameBase();   // gamedll base (GetModuleHandle, cached by the loader); 0 when not loaded

// [[[gd+1C16348]+1344]+184] -> +88, gated on +80 (= the game's own sub_180443530(qword_181C16348)); 0 when any link is null.
uintptr_t LocalPlayer();

// The player variable's value float: owner = player+3672, or [gd+1C122C8] when byte player+80 is set and vt[+2504](player) answers
// 0 (the rule climbing.cpp MpVar uses); table = [owner+208]; var = [[table] + idx*8]; value at var+8. nullptr when unresolved.
float* VarSlot(uintptr_t player, int idx);

uintptr_t DefensiveController(uintptr_t player);   // [player+3160]
uintptr_t RopeController(uintptr_t player);        // [player+3200]
uintptr_t LockpickController(uintptr_t player);    // [player+3192]

// Guarded memory access. false = the address faulted (nothing written).
bool ReadPtr(uintptr_t addr, uintptr_t& out);
bool ReadU8(uintptr_t addr, unsigned char& out);
bool ReadF32(uintptr_t addr, float& out);
bool WriteU8(uintptr_t addr, unsigned char v);
bool WriteF32(uintptr_t addr, float v);

}  // namespace cheatgame
}  // namespace dlvr
