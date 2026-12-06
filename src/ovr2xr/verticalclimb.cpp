#include "verticalclimb.h"

// trace 20261129_2140 (climbing item 3, Jay: "Go ahead" to the dependency report of 2026-11-29 (256)): RETIRED. Pipes, poles and ladders
// are grabbed anywhere and held by OUR motor (climbing.cpp [CLIMBPOLE], pole_logic.h); the game's own ladder start is refused there. This
// file used to mount the game's ladder controller from a grip (the Use dispatch +B9B930) and push CLIMB_UP on the left stick while
// mounted; nothing of that runs now. The two calls stay (boneblend.cpp's game tick, ovr2xr.cpp's pad poll) so neither file needs a
// change beyond the stick block; both return at once. The old body: backups/20261129_214000_pre_climb_item3_poles.

namespace dlvr {

void VerticalClimbGameTick(void*)
{
}

VerticalClimbPadState VerticalClimbPoll(bool, unsigned)
{
    return VerticalClimbPadState{};
}

} // namespace dlvr
