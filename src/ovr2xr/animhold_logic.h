// animhold_logic.h - ANIMHOLD's proof identity: when the player's animation job data counts as a NEW one that has to be proven again
// (pure, header-only; tests: tests/animhold_logic_test.cpp).
//
// Tester 2026-11-29 (hand climbing, live run 15:18): "after a certain time every single hang had my body in front of me, like 20cm in
// front of my camera. Dropping out of a hang fixes it, but as soon as I hang again, it happens again". The log: an outfit change at
// 15:21:15 ([PLAYERLIVE] TRIPPED - OUTFIT CHANGE, the model re-captured) kept the persistent E's map at the SAME address, so ANIMHOLD
// never re-observed it - but the job data's matrix array (E+0x1938, the observer's identity for "the player's own d7380 call") had
// moved. From then on the player's own calls read as "another character on this map" (~72 a second, one per frame), the proof was
// REFUSED (THE MAP IS SHARED) for the rest of the session, and with it every hold that needs the proof - the climb's root hold
// (climb_hold_body) among them, so the hang clip carried the body ~20 cm ahead of the rigid view's camera. Rule: any of the three
// pointers the proof keys on changing (the map, the pose state, the matrix array) starts a new observation, as a moved map always did.
#pragma once

#include <cstdint>

namespace dlvr { namespace animhold {

enum : unsigned {
    kIdSame = 0,
    kIdMap  = 1u,   // persistent E+0x1908 - the map the holds write
    kIdTrs  = 2u,   // persistent E+0x1920 - the pose state the holds read
    kIdMats = 4u,   // persistent E+0x1938 - the matrix array: how the observer tells the player's own d7380 call from others
};

// The pointers read now against the ones the current observation was started with. Returns kIdSame or the kId* bits that changed;
// any bit = observe again from zero (the counters of the old observation describe other memory).
inline unsigned IdentityChanged(uintptr_t map, uintptr_t trs, uintptr_t mats, uintptr_t obsMap, uintptr_t obsTrs, uintptr_t obsMats)
{
    unsigned c = kIdSame;
    if (map != obsMap)   { c |= kIdMap; }
    if (trs != obsTrs)   { c |= kIdTrs; }
    if (mats != obsMats) { c |= kIdMats; }
    return c;
}

// For the log: what changed, in words.
inline const char* IdentityWhat(unsigned c)
{
    if (c & kIdMap) { return "the map moved (a level load or respawn)"; }
    if (c & kIdMats) {
        return (c & kIdTrs) ? "the same map, a new matrix array and pose state (the model re-captured - an outfit change)"
                            : "the same map, a new matrix array (the model re-captured - an outfit change)";
    }
    if (c & kIdTrs) { return "the same map, a new pose state"; }
    return "nothing changed";
}

}  // namespace animhold
}  // namespace dlvr
