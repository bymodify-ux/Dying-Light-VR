// weaponflight.h - F2: one flight for every weapon and item that flies, thrown by either hand or kicked (weaponflight_logic.h). Swept with its
// real shape between two updates. One hit for each enemy and flight: the damage of its energy, the x-ray, then it sticks (point first, or an axe's bit)
// or comes off. The game's own throw (the right hand's) has a hit of its own: only the x-ray is added. Plugin side, game thread. Log: [FLIGHT].
#pragma once
#include <cstdint>

namespace dlvr {

extern bool WeaponFlight;   // weapon_flight (physsettings.inc) - DEFAULT ON; off = the old rule, a thrown blade sticks and nothing else

// obj flies from now on. by = xray::By (kThrown, kKicked); gameHits = the game's own throw; aimed: 1 / 0, -1 = not told here. False = not followed.
bool WeaponFlightNote(void* obj, int by, bool gameHits, int aimed);
void WeaponFlightTick(uintptr_t player);

}  // namespace dlvr
