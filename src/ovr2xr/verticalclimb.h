#pragma once

namespace dlvr {

struct VerticalClimbPadState {
    bool mounted = false;
    unsigned held = 0;
    unsigned consumed = 0;
    float up = 0;
};

void VerticalClimbGameTick(void* visual);
VerticalClimbPadState VerticalClimbPoll(bool blocked, unsigned assignedGripMask);

} // namespace dlvr
