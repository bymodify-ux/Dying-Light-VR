// physskel.h - J3: the skeleton census (physskel.cpp). Each AI with a ragdoll near `centre` is matched once to its archetype
// (skeleton_logic.h) and logged `[SKELETON] ...`. Game thread, from physworld's tick. Log only.
#pragma once
#include <cstdint>

namespace dlvr {
void SkeletonCensusTick(uintptr_t player, const float centre[3]);
}
