// padlayout_logic_test.cpp - common/padlayout_logic.h
#include "../common/padlayout_logic.h"
#include <cstdio>
using namespace padlayout;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    CHECK(Resolve(kAuto, kProfileFrame, kProfileFrame, kAuto) == kFrame);
    CHECK(Resolve(kAuto, kProfileIndex, kProfileIndex, kAuto) == kIndex);
    CHECK(Resolve(kAuto, kProfileTouch, kProfileTouch, kAuto) == kTouch);
    CHECK(Resolve(kAuto, kProfileUnknown, kProfileUnknown, kAuto) == kTouch);    // nothing seen yet
    CHECK(Resolve(kAuto, kProfileUnknown, kProfileIndex, kAuto) == kIndex);      // only the right one is awake
    CHECK(Resolve(kAuto, kProfileUnknown, kProfileUnknown, kFrame) == kFrame);   // both fell asleep
    CHECK(Resolve(kAuto, kProfileTouch, kProfileTouch, kFrame) == kTouch);       // other controllers were picked up
    CHECK(Resolve(kIndex, kProfileTouch, kProfileTouch, kTouch) == kIndex);      // by hand
    CHECK(Resolve(99, kProfileTouch, kProfileTouch, kAuto) == kTouch);           // a broken settings line
    CHECK(GrappleOnBumper(kFrame, true) && !GrappleOnBumper(kFrame, false) && !GrappleOnBumper(kTouch, true) && !GrappleOnBumper(kIndex, false));
    CHECK(!LeftJobOnY(kFrame, true) && LeftJobOnY(kFrame, false) && LeftJobOnY(kTouch, false) && LeftJobOnY(kIndex, false));
    CHECK(FromHeadset("Valve", "Steam Frame").layout == kFrame && FromHeadset("Valve", "Steam Frame").sure);
    CHECK(FromHeadset("Valve", "Deckard MP").layout == kFrame && FromHeadset("Valve", "Deckard MP").sure);
    CHECK(FromHeadset("Valve", "Index").layout == kIndex && FromHeadset("Oculus", "Oculus Quest2").layout == kTouch);
    CHECK(FromHeadset("Bigscreen", "Beyond").layout == kIndex && !FromHeadset("Bigscreen", "Beyond").sure);
    CHECK(FromHeadset("Pimax", "Pimax Crystal").layout == kTouch && !FromHeadset("Pimax", "Pimax Crystal").sure && !FromHeadset("", "").sure);
    for (int l = kTouch; l < kCount; ++l) { CHECK(FromWord(Word(l)) == l); }
    CHECK(FromWord("what") == kAuto);
    Pull u;
    CHECK(StepPull(u, 0.8f, false) == 0.8f && StepPull(u, 1.0f, true) == 1.0f);        // free at the start: the rope keeps it
    CHECK(StepPull(u, 0.0f, true) == 0.0f && StepPull(u, 0.7f, true) == 0.0f);         // busy at the start
    CHECK(StepPull(u, 1.0f, false) == 0.0f && StepPull(u, 0.0f, false) == 0.0f && StepPull(u, 0.6f, false) == 0.6f);   // until it is let go
    {   // test 53: a weapon in the left hand
        Pull p;
        CHECK(StepPull(p, 1.0f, false, true) == 0.0f && StepPull(p, 1.0f, false, false) == 0.0f);           // a shot, the gun leaves the hand: no grapple
        CHECK(StepPull(p, 0.2f, false, false) == 0.0f && StepPull(p, 0.9f, false, false) == 0.0f);          // not even half let go
        CHECK(StepPull(p, 0.0f, false, false) == 0.0f && StepPull(p, 0.9f, false, false) == 0.9f);          // let go: the rope's again
        CHECK(StepPull(p, 0.9f, false, true) == 0.9f);                                                      // a gun arrives in a pull: still the rope's
        GunPull g;
        CHECK(!StepGunPull(g, false, 0.9f) && !StepGunPull(g, true, 0.9f) && !StepGunPull(g, true, 0.5f));  // .. and no shot
        CHECK(StepGunPull(g, true, 0.2f) && StepGunPull(g, true, 1.0f) && !StepGunPull(g, false, 1.0f));
        CHECK(StepPull(p, 0.2f, false, true) == 0.0f && StepPull(p, 1.0f, false, true) == 0.0f);            // the next one is the gun's
        Pull q;
        GunPull h;
        CHECK(StepPull(q, 0.15f, false, false) == 0.15f && !StepGunPull(h, false, 0.15f));                  // a finger resting on it
        CHECK(StepPull(q, 0.15f, false, true) == 0.0f && StepGunPull(h, true, 0.15f));                      // is the gun's at once
        for (int from = 0; from <= 10; ++from) {   // never both, whenever the gun comes or goes
            for (int to = from; to <= 10; ++to) {
                Pull a;
                GunPull b;
                for (int i = 0; i <= 10; ++i) {
                    const float t = i < 5 ? 0.25f * i : 1.25f - 0.25f * (i - 4);
                    const bool gun = i >= from && i < to;
                    const float f = t > 1.0f ? 1.0f : t < 0.0f ? 0.0f : t;
                    const bool rope = StepPull(a, f, false, gun) > 0.0f, shot = StepGunPull(b, gun, f) && f > 0.6f;
                    CHECK(!(rope && shot));
                }
            }
        }
    }
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
