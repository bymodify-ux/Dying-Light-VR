// gripfirst_logic.h - N4: a grip that closes on the bucket over the player's own head is the bucket's, not a holster's. Pure.
#pragma once

namespace gripfirst {

// Asked at every poll, more than once too. Decided as the grip closes and kept until it opens: the bucket is off the head long before that, and the press
// must not look like a new one to the shoulder it passes.
struct Press {
    bool down = false, theirs = false;
    bool Step(bool isDown, bool atThing)
    {
        if (!isDown) { down = theirs = false; }
        else if (!down) { down = true; theirs = atThing; }
        return theirs;
    }
};

}  // namespace gripfirst
