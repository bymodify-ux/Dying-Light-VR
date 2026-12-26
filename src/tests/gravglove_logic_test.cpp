// gravglove_logic_test.cpp - gravglove_logic.h
#include "../ovr2xr/gravglove_logic.h"
#include <cstdio>
#include <initializer_list>
using namespace glove;
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main()
{
    // the palm: identity pose = controller pointing to -Z. The left palm faces +X (to the right), the right palm -X
    const float I[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    CHECK(PalmWay(I, true).x > 0.99f && PalmWay(I, false).x < -0.99f);
    const float R[9] = { 0, 0, 1, 1, 0, 0, 0, 1, 0 };   // X axis = world up (the first column)
    CHECK(PalmWay(R, true).y > 0.99f && PalmWay(R, false).y < -0.99f);

    // the cone: a weapon at the feet a metre ahead, from a hand at 1 m, palm half down
    const V3 hand = { 0, 1.0f, 0 }, down = Norm({ 0, -1, -1 });
    CHECK(Score(hand, down, { 0, 0, -1 }, false) >= 0.0f && Score(hand, down, { 0.5f, 0, -1.2f }, false) >= 0.0f);
    CHECK(Score(hand, { 0, 0, 1 }, { 0, 0, -1 }, false) < 0.0f);            // the palm away from it
    CHECK(Score(hand, down, { 0, 0.8f, -0.2f }, false) < 0.0f);             // in reach: the hand takes it itself
    CHECK(Score(hand, { 0, 0, -1 }, { 0, 1, -8 }, false) < 0.0f && Score(hand, { 0, 0, -1 }, { 0, 1, -6 }, false) >= 0.0f);
    const V3 edge = { std::tan(28.0f / 57.29578f) * 5.0f, 1.0f, -5.0f };    // 28 degrees out at 5 m (the cone is 16 there): only while it glows
    CHECK(Score(hand, { 0, 0, -1 }, edge, false) < 0.0f && Score(hand, { 0, 0, -1 }, edge, true) >= 0.0f);
    CHECK(Score(hand, { 0, 0, -1 }, { 0.2f, 1, -3 }, false) < Score(hand, { 0, 0, -1 }, { 0.8f, 1, -3 }, false));
    // the aim: a palm facing straight down, the hand reaching forward and down from the eyes - the aim leans forward of the feet
    {
        const V3 a = AimWay({ 0, -1, 0 }, { 0, 1.7f, 0 }, { 0, 1.1f, -0.5f });
        CHECK(a.z < -0.25f && a.y < -0.7f && Len(a) > 0.99f && Len(a) < 1.01f);
    }
    // the arm hangs: 0.7 m below the eyes, 0.2 m out - rests; reaching out and down at the floor (0.5 m out) - works
    CHECK(ArmDown({ 0, 1.7f, 0 }, { 0.2f, 0.9f, 0 }) && !ArmDown({ 0, 1.7f, 0 }, { 0.1f, 1.0f, -0.5f }) && !ArmDown({ 0, 1.7f, 0 }, { 0.2f, 1.12f, 0 }));
    // held from afar: reaching on toward the thing at 1.4 m/s while the hand closes is no blow; a real straight at 2.5 m/s is
    CHECK(Judge({ 0, 0, -1.4f }, { 0, 0, -1.4f }, { 0, 0, 1 }, kHeldPunchMps, kHeldSwingMps) != Move::Punch &&
          Judge({ 0, 0, -2.5f }, { 0, 0, -2.5f }, { 0, 0, 1 }, kHeldPunchMps, kHeldSwingMps) == Move::Punch);
    // the magnet and the pile: a far thing never takes over; one in the pile does when it scores 3 better
    {
        const V3 pp[3] = { { 0, 0, -3 }, { 0.3f, 0, -3 }, { 3, 0, -3 } };
        const float s1[2] = { 5.0f, 9.0f }, s2[2] = { 5.0f, 7.0f }, s3[2] = { 5.0f, 1005.0f };
        CHECK(PileChoice(pp, s1, 2, 1) == 0 && PileChoice(pp, s2, 2, 1) == 1 && PileChoice(pp, s3, 2, 1) == 0 && PileChoice(pp, s1, 2, -1) == 0);
        const V3 pf[2] = { { 3, 0, -3 }, { 0, 0, -3 } };
        CHECK(PileChoice(pf, s3, 2, 1) == 1);   // the far thing scores better, what glows is held by the magnet only: it stays
    }
    // GV2b: the three switches of test 15 (2.36, 2.36, 3.66 m) are lost locks now; inside a pile it still switches; an unknown distance as before
    CHECK(FarSwitch(2.36f) && FarSwitch(3.66f) && FarSwitch(kPileM) && !FarSwitch(kPileM - 0.01f) && !FarSwitch(0.3f) && !FarSwitch(-1.0f));
    {   // ... and the new thing waits its own time: not at the look that lost the old one, nor 120 ms on, but at 150 (low) / 220 ms
        const unsigned long long lost = 5000;
        CHECK(lost - lost < DwellMs(true) && lost + 120 - lost < DwellMs(true) && ScanDue(150, true, true, 150) && 150 >= DwellMs(true) && 150 < DwellMs(false));
    }
    // GV3: the margin between the arm down and up
    {
        const V3 eye = { 0, 1.7f, 0 };
        CHECK(ArmDown(eye, { 0.3f, 0.95f, 0 }, true) && !ArmDown(eye, { 0.3f, 0.95f, 0 }, false) && ArmDown(eye, { 0.2f, 1.02f, 0 }, true) && !ArmDown(eye, { 0.2f, 1.08f, 0 }, true));
        CHECK(!ArmDown(eye, { 0.1f, 1.0f, -0.5f }, true));      // reaching out and down at the floor: up at once
        int flips = 0, one = 0;
        bool rests = false, was1 = false;
        for (int i = 0; i < 400; ++i) {                         // a hanging arm that swings 3 cm about the limit
            const V3 p = { 0.26f + 0.03f * std::sin(i * 0.7f), 0.9f, 0 };
            const bool d = ArmDown(eye, p, rests), d1 = ArmDown(eye, p);
            flips += d != rests; one += d1 != was1;
            rests = d; was1 = d1;
        }
        CHECK(flips == 1 && one > 50);
    }
    // GV3: an enemy beside, in front of the palm, at the hand. The hand at 1.1 m points down ahead at a weapon 1.3 m away on the floor
    {
        const V3 h = { 0.2f, 1.1f, -0.4f }, aim = Norm({ 0, -1.0f, -0.9f }), thing = { 0.2f, 0.0f, -1.3f };
        const float far_ = Len(Sub(thing, h));
        CHECK(Score(h, aim, thing, false) >= 0.0f);
        const V3 beside = { 1.0f, 1.2f, 0 }, behind = { 0, 1.2f, 0.9f };
        for (V3 foe : { beside, behind }) { CHECK(!HandAtFoe(h, foe) && !FoeFirst(h, aim, foe, far_) && !FoeEndsHold(h, aim, foe, 1.0f, far_)); }
        const V3 front = { 0.2f, 1.2f, -1.1f }, level = { 0, 0, -1 };
        CHECK(!HandAtFoe(h, front) && FoeFirst(h, level, front, 2.0f) && FoeEndsHold(h, level, front, 1.1f, 2.0f));   // the palm at him: his
        CHECK(!FoeFirst(h, aim, front, far_));                  // the palm down at the weapon by his feet: the weapon's
        CHECK(!FoeEndsHold(h, level, { 0.2f, 1.2f, -2.4f }, 2.4f, 3.0f));   // farther than 1.2 m: as before, the hold stays
        const V3 at = { 0.3f, 1.2f, -0.8f };
        CHECK(HandAtFoe(h, at) && FoeEndsHold(h, aim, at, 0.85f, far_));     // the hand at him, wherever the palm looks
        CHECK(HandAtFoe({ 0.3f, 1.75f, -0.6f }, at) && !HandAtFoe({ 0.3f, 2.3f, -0.6f }, at));
    }
    CHECK(FoeFirst(hand, { 0, 0, -1 }, { 0, 1, -2 }, 4.0f) && !FoeFirst(hand, { 0, 0, -1 }, { 0, 1, -5 }, 4.0f) && !FoeFirst(hand, { 0, 0, -1 }, { 2, 1, -1 }, 4.0f));

    // GV2: the wider cone is for things lower than the palm, and only to find them
    {
        const V3 ahead = { 0, 0, -1 }, aim = Norm({ 0, -1, -1 });
        const auto at = [&](float deg, float d) {   // deg off the aim, sideways: lower than the palm
            const float r = deg / 57.29578f;
            return Add(hand, Mul(Add(Mul(aim, std::cos(r)), { std::sin(r), 0, 0 }), d));
        };
        CHECK(Score(hand, aim, at(40, 1), false) >= 0.0f && Score(hand, aim, at(44, 1), false) < 0.0f);
        CHECK(Score(hand, aim, at(23, 4.5f), false) >= 0.0f && Score(hand, aim, at(26, 4.5f), false) < 0.0f);
        const V3 level = { std::sin(40 / 57.29578f), 1.0f, -std::cos(40 / 57.29578f) };
        CHECK(Score(hand, ahead, level, false) < 0.0f);                                        // at the palm's height: the old 34
        CHECK(Score(hand, aim, at(57, 1), true) >= 0.0f && Score(hand, aim, at(59, 1), true) < 0.0f);   // the magnet is the old one, 34 + 24
        CHECK(DwellMs(true) == 150 && DwellMs(false) == 220);
        CHECK(!ScanDue(0, true, true, 400) && !ScanDue(30, true, true, 149) && ScanDue(30, true, true, 150) && !ScanDue(30, true, false, 300) && !ScanDue(119, false, true, 300) && ScanDue(120, false, false, 0));
        // shown after: asked every 15 ms, found at 0 - the low one at 150, the other at the second round after 220
        for (bool low : { true, false }) {
            unsigned long long scan = 0, shown = 0;
            for (unsigned long long t = 15; !shown; t += 15) { if (ScanDue(t - scan, true, low, t)) { scan = t; if (t >= DwellMs(low)) { shown = t; } } }
            CHECK(shown == (low ? 150u : 240u));
        }
    }
    {   // five things in the cone, what glows is in by the magnet only: it stays in the list, and nothing outside its pile takes over
        int x[6];
        Cand b[4];
        int n = 0;
        Put(b, n, 4, &x[5], { &x[5], 1030.0f, { 5, 0, 0 } });
        for (int i = 0; i < 5; ++i) { Put(b, n, 4, &x[5], { &x[i], 20.0f - i, { 0.1f * i, 0, 0 } }); }
        CHECK(n == 4 && b[0].o == &x[4] && b[1].o == &x[3] && b[2].o == &x[2] && b[3].o == &x[5]);
        V3 p[4]; float sc[4];
        for (int i = 0; i < 4; ++i) { p[i] = b[i].p; sc[i] = b[i].s; }
        CHECK(PileChoice(p, sc, 4, 3) == 3);
        n = 0;
        for (int i = 0; i < 5; ++i) { Put(b, n, 4, &x[5], { &x[i], 1.0f + i, {} }); }
        CHECK(n == 4 && b[3].o == &x[3]);                                                      // not yet glowing things: the four best
        Put(b, n, 4, &x[5], { &x[5], 1030.0f, {} });                                           // what glows comes last: it goes in all the same
        CHECK(n == 4 && b[3].o == &x[5] && b[2].o == &x[2]);
    }
    // GV1: whose press
    CHECK(BeforeSatchel(true, false) && !BeforeSatchel(true, true) && !BeforeSatchel(false, false) && !BeforeSatchel(false, true));
    {
        PouchPress p;
        CHECK(!p.Step(false, false, -1) && p.Step(false, true, -1));                 // locked on, the hand open
        CHECK(p.Step(true, true, -1) && p.Step(true, false, -1) && p.Step(true, false, 18));   // its press: the lock runs out in the middle of the squeeze, still not the pouch's
        CHECK(!p.Step(false, false, -1) && !p.Step(true, false, -1));                // the next one is
        CHECK(!p.Step(true, true, -1) && !p.Step(true, true, -1) && p.Step(false, true, -1));  // began before the lock: the pouch's until the grip opens
        PouchPress g;
        CHECK(!g.Step(false, true, 18) && !g.Step(true, true, 18) && !g.Step(true, true, -1)); // a gun in the other hand: the pouch first
        CHECK(IsGun(18) && !IsGun(12) && !IsGun(-1) && !IsGun(40));
    }
    CHECK(Fresh(true, 1000, 1399) && !Fresh(true, 1000, 1400) && !Fresh(false, 1000, 1001));
    CHECK(EndWhy(0, true) != EndWhy(2, true) && EndWhy(2, true) != EndWhy(2, false) && EndWhy(0, false) && EndWhy(2, false));

    // yank or punch. The thing lies ahead (-Z), the player is at +Z from it
    const V3 back = { 0, 0, 1 };
    CHECK(Judge({ 0, 0, 1.5f }, { 0, 0, 1.2f }, back) == Move::Yank);        // the arm pulls
    CHECK(Judge({ 0, 1.2f, 0.6f }, { 0, 0.2f, 0.1f }, back) == Move::Yank);  // the wrist flicks up and back
    CHECK(Judge({ 0, 1.8f, 0.0f }, { 0, 1.5f, 0.0f }, back) == Move::Yank);  // straight up, from the floor
    CHECK(Judge({ 0, 0, -3 }, { 0, 0, -3 }, back) == Move::Punch);           // a straight
    CHECK(Judge({ 0, 3, -2 }, { 0, 3, -2 }, back) == Move::Punch);           // an uppercut
    CHECK(Judge({ 3, 0, 0.2f }, { 3, 0, 0.2f }, back) == Move::Punch);       // a hook
    CHECK(Judge({ 0.4f, 0.3f, 0.2f }, { 0.3f, 0.3f, 0.1f }, back) == Move::Still);

    // the flight reaches a hand that stands still, one that walks away and one that rises; asked 66 times a second
    for (float d : { 0.9f, 2.0f, 4.0f, 7.0f }) {
        for (V3 hv : { V3{}, V3{ 0, 0, 2.0f }, V3{ 1.0f, 0.8f, 0 } }) {
            V3 p = { 0, 0.05f, -d }, v, to = { 0, 1.1f, 0 };
            const float T = FlightS(Len(Sub(to, p))), dt = 1.0f / 66.0f;
            float t = 0.0f, near_ = 9.0f, fast = 0.0f, top = 0.0f;
            for (; LegAt(t, T) != Leg::Over; t += dt) {
                v = LegAt(t, T) == Leg::Arc ? ArcVel(p, to, T - t) : HangVel(p, to, hv);
                if (LegAt(t, T) == Leg::Arc) { fast = std::fmax(fast, Len(v)); v.y -= kG * dt; }
                p = Add(p, Mul(v, dt));
                to = Add(to, Mul(hv, dt));
                top = std::fmax(top, p.y);
                if (t > T) { near_ = std::fmin(near_, Len(Sub(p, to))); }
            }
            CHECK(near_ < 0.12f && Len(Sub(p, to)) < 0.12f && fast <= kTopMps + 0.01f && T <= 0.80f && top < 2.4f);
        }
    }

    // the catch (test 7): closed all the time = only right at the palm; opened and closed = within kCatchM, however early; far off = no
    Catch c;
    CHECK(!CatchStep(c, true, 0.3f, 1000) && CatchStep(c, true, 0.2f, 1015));
    c = Catch{};
    CHECK(!CatchStep(c, false, 2.0f, 1000) && !CatchStep(c, true, 0.6f, 1100) && CatchStep(c, true, 0.3f, 1300));
    c = Catch{};
    CHECK(!CatchStep(c, false, 2.0f, 1000) && !CatchStep(c, true, 2.0f, 1100) && CatchStep(c, true, 0.3f, 1600));   // closed early: still caught
    CHECK(!CatchStep(c, false, 0.2f, 1700) && CatchStep(c, true, 0.2f, 1750));   // tried again

    // the speed of the hand; a step turn is no yank
    Track k;
    for (int i = 0; i < 12; ++i) { k.Add_({ 0, 0, 1.5f * i * 0.015f }, i * 0.015); }
    CHECK(std::fabs(k.Vel().z - 1.5f) < 0.05f);
    k.Add_({ 1, 0, 0 }, 12 * 0.015);
    CHECK(Len(k.Vel()) < 0.01f);

    CHECK(Wanted(12, "wn_axe_a.msh") && Wanted(18, "wn_pistol_a.msh") && Wanted(25, "wn_grenade_c.msh") && !Wanted(40, "medkit.msh") && !Wanted(5, "wn_ammo_box.msh"));
    // GL1: the mag's and the loot's score
    CHECK(CandScore(3.0f, -1.0f) == 3.0f && CandScore(3.0f, 2.0f) == 3.0f);   // in the cone: as it is
    CHECK(CandScore(-1.0f, 2.0f) == 1002.0f);                                // by the magnet only: behind everything in the cone
    CHECK(CandScore(-1.0f, -1.0f) < 0.0f);
    CHECK(CandScore(0.0f, -1.0f) == 0.0f);
    CHECK(kTakeOverMs > 250);                                                 // longer than lidhand's flight
    // GL2: the loot's identity
    CHECK(SameLoot(-1, false, 0, false) && SameLoot(-1, true, 7, true));     // no id kept: the kind check alone, as before
    CHECK(SameLoot(7, true, 7, false));
    CHECK(!SameLoot(7, true, 8, false));                                       // freed and reused by another item
    CHECK(!SameLoot(7, true, 7, true));                                        // being destroyed
    CHECK(!SameLoot(7, false, 7, false));                                      // the read faulted: not proven the same
    // HP6: only a slot that holds something, inside its plain radius; the own shoulder reaches 5 cm further
    CHECK(AtFullSlot(0.10f, 0.13f, true) && !AtFullSlot(0.10f, 0.13f, false) && !AtFullSlot(0.15f, 0.13f, true) && !AtFullSlot(-1.0f, 0.13f, true));
    CHECK(SlotReachM(1, 0, 0.13f) > 0.17f && SlotReachM(0, 1, 0.13f) > 0.17f && SlotReachM(0, 0, 0.13f) == 0.13f && SlotReachM(2, 1, 0.13f) == 0.13f);
    // HP6: the failed check agrees with the score everywhere, and a thing at 6.7 m stays to the magnet's own 40 degrees though the search ball ends at 25
    {
        const V3 o = {}, w = { 0, 0, -1 };
        int bad = 0;
        for (float d = 0.1f; d < 9.0f; d += 0.13f) {
            for (float a = 0.0f; a < 180.0f; a += 1.7f) {
                const V3 p = { d * std::sin(a / 57.29578f), 0, -d * std::cos(a / 57.29578f) };
                bad += (MagnetFail(o, w, p) == Fail::None) != (Score(o, w, p, true) >= 0.0f);
            }
        }
        CHECK(bad == 0);
        const auto at = [](float d, float a) { return V3{ d * std::sin(a / 57.29578f), 0, -d * std::cos(a / 57.29578f) }; };
        const V3 mid = Mul(w, 3.4f), p = at(6.7f, 30.0f);
        CHECK(Len(Sub(p, mid)) > 3.9f && MagnetFail(o, w, p) == Fail::None);
        CHECK(MagnetFail(o, w, at(6.7f, 45.0f)) == Fail::Angle && MagnetFail(o, w, at(8.2f, 0.0f)) == Fail::Far && MagnetFail(o, w, at(0.3f, 0.0f)) == Fail::Near);
    }
    // HP6: a miss is waited out, up to kGapMs; never an enemy, a thing that is gone or one in reach. A press in the gap still counts.
    CHECK(GapKeeps(Fail::Angle, 0) && GapKeeps(Fail::Far, 240) && GapKeeps(Fail::Behind, 349) && !GapKeeps(Fail::Angle, 350));
    CHECK(!GapKeeps(Fail::Foe, 0) && !GapKeeps(Fail::Gone, 0) && !GapKeeps(Fail::Near, 0) && kGapMs < kCandMs);
    {   // looks every 120 ms: two that miss are bridged, the third ends it
        unsigned long long ok = 0;
        CHECK(GapKeeps(Fail::Angle, 120 - ok) && GapKeeps(Fail::Angle, 240 - ok) && !GapKeeps(Fail::Angle, 360 - ok));
    }
    std::printf("gravglove_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
