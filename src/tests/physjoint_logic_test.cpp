// physjoint_logic_test.cpp - checks for physjoint_logic.h (J0: the slot check, break flags, teardown verdicts, the spike gestures).
#include "../ovr2xr/physjoint_logic.h"
#include <cstdio>

using namespace physjoint;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    // ---- the thunk decode: the real bytes of slot 23 and 24 (engine +3AF020 / +3AF010) ----
    {
        const unsigned char s23[12] = { 0x48, 0x81, 0xC1, 0x00, 0xF9, 0xFF, 0xFF, 0xE9, 0x84, 0xC3, 0xFE, 0xFF };
        const unsigned char s24[12] = { 0x48, 0x81, 0xC1, 0x00, 0xF9, 0xFF, 0xFF, 0xE9, 0x34, 0xC4, 0xFE, 0xFF };
        int32_t adj = 0;
        uint64_t tgt = 0;
        CHECK(DecodeThunk(s23, 0x1803AF020ull, &adj, &tgt));
        CHECK(adj == -0x700);
        CHECK(tgt == 0x18039B3B0ull);
        CHECK(DecodeThunk(s24, 0x1803AF010ull, &adj, &tgt));
        CHECK(tgt == 0x18039B450ull);
        unsigned char bad[12];
        std::memcpy(bad, s24, 12);
        bad[7] = 0xE8;   // a call, not a jmp
        CHECK(!DecodeThunk(bad, 0x1803AF010ull, &adj, &tgt));
        const unsigned char getter[12] = { 0x8B, 0x81, 0x00, 0xFB, 0xFF, 0xFF, 0xC3, 0, 0, 0, 0, 0 };   // mov eax,[rcx-0x500]; ret (slot 31)
        CHECK(!DecodeThunk(getter, 0x1803AEFA0ull, &adj, &tgt));
    }
    // ---- the create body still uses the owner list (the first 0x60 bytes of CreateBall +39B450) ----
    {
        const unsigned char body[] = { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x41, 0x50, 0x4c, 0x8d, 0x05, 0xb3,
                                       0x0e, 0x67, 0x00, 0x48, 0x8b, 0xd9, 0x48, 0x8b, 0x88, 0xb8, 0x02, 0x00, 0x00, 0xe8, 0x6c, 0x84, 0xfe, 0xff,
                                       0x48, 0x8b, 0xf8, 0x48, 0x89, 0x58, 0x18, 0x8b, 0x8b, 0x18, 0x02, 0x00, 0x00, 0x8b, 0x93, 0x1c, 0x02, 0x00,
                                       0x00, 0x48, 0x8b, 0x8b, 0x10, 0x02, 0x00, 0x00 };
        CHECK(BodyUsesOwnerList(body, sizeof(body)));
        CHECK(!BodyUsesOwnerList(body, 40));   // cut before both reads
    }
    // ---- slots and names ----
    CHECK(CreateSlot(Type::Ball) == 24 && CreateSlot(Type::Fixed) == 29 && CreateSlot(Type::AMotor) == 30);
    CHECK(CreateSlot(Type::Contact) == -1);
    // ---- break modes ----
    CHECK(BreakMode(false, true, false) == kB1Force);
    CHECK(BreakMode(true, true, true) == (kB1Force | kB2Force | kB1Torque | kB2Torque));
    CHECK((BreakMode(false, true, true) & (kB2Force | kB2Torque)) == 0);   // the world has no body 2 to check
    CHECK((BreakMode(true, false, false) & kBroken) == 0);
    CHECK(SpikeBreakForceN(1.0f) == 200.0f);
    CHECK(SpikeBreakForceN(30.0f) > 1170.0f && SpikeBreakForceN(30.0f) < 1180.0f);

    // ---- teardown verdicts ----
    {
        Facts f; Why w;
        CHECK(Decide(f, &w) == Verdict::Forget && w == Why::OwnerGone);
        f.ownerAlive = true;
        CHECK(Decide(f, &w) == Verdict::Forget && w == Why::PhysicsReplaced);
        f.physicsSame = true;
        CHECK(Decide(f, &w) == Verdict::Forget && w == Why::NotInList);
        f.inOwnerList = true;
        CHECK(Decide(f, &w) == Verdict::Keep);
        f.hasOther = true;
        CHECK(Decide(f, &w) == Verdict::Destroy && w == Why::OtherGone);
        f.otherAlive = true;
        CHECK(Decide(f, &w) == Verdict::Keep);
        f.broken = true;
        CHECK(Decide(f, &w) == Verdict::Destroy && w == Why::Broken);
        f.broken = false;
        f.lifetimeMs = 1000; f.ageMs = 999;
        CHECK(Decide(f, &w) == Verdict::Keep);
        f.ageMs = 1000;
        CHECK(Decide(f, &w) == Verdict::Destroy && w == Why::Expired);
        f.lifetimeMs = 0; f.purposeOver = true;
        CHECK(Decide(f, &w) == Verdict::Destroy && w == Why::PurposeOver);
        // a dead owner beats everything: never call into it
        f.ownerAlive = false; f.broken = true;
        CHECK(Decide(f, &w) == Verdict::Forget);
    }

    // ---- the spike gestures ----
    int crate = 0, carton = 0;
    const void* A = &crate;
    const void* B = &carton;
    {   // A: two different props, 1 s -> one fire; held on -> no second fire; change -> re-armed
        SpikeState s; SpikeIn in;
        in.held[0] = A; in.held[1] = B; in.handSpeed[0] = 2.0f; in.handSpeed[1] = 2.0f;   // A ignores speed
        in.nowMs = 1000; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.nowMs = 1500; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.nowMs = 2000; SpikeOut o = SpikeStep(s, in);
        CHECK(o.g == Gesture::PairA && o.a == A && o.b == B);
        in.nowMs = 4000; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.held[1] = nullptr; in.nowMs = 4100; SpikeStep(s, in);   // composition change: re-armed (now a B candidate)
        in.held[1] = B; in.nowMs = 4200; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.nowMs = 5200; CHECK(SpikeStep(s, in).g == Gesture::PairA);
    }
    {   // B: one hand, still 2 s; a move restarts the clock
        SpikeState s; SpikeIn in;
        in.held[1] = A; in.handSpeed[1] = 0.05f; in.handSpeed[0] = 3.0f;   // the empty hand's speed does not matter
        in.nowMs = 0; SpikeStep(s, in);
        in.nowMs = 1500; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.handSpeed[1] = 0.5f; in.nowMs = 1600; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.handSpeed[1] = 0.05f; in.nowMs = 1700; SpikeStep(s, in);
        in.nowMs = 3600; CHECK(SpikeStep(s, in).g == Gesture::None);
        in.nowMs = 3700; SpikeOut o = SpikeStep(s, in);
        CHECK(o.g == Gesture::HangB && o.hand == 1 && o.a == A);
        in.nowMs = 9000; CHECK(SpikeStep(s, in).g == Gesture::None);   // one fire per grab
    }
    {   // C: both hands on one prop, both still 2 s
        SpikeState s; SpikeIn in;
        in.held[0] = A; in.held[1] = A; in.handSpeed[0] = 0.1f; in.handSpeed[1] = 0.2f;
        in.nowMs = 0; SpikeStep(s, in);
        in.nowMs = 3000; CHECK(SpikeStep(s, in).g == Gesture::None);   // the left hand moves (0.2 > 0.15): never timing
        in.handSpeed[1] = 0.1f; in.nowMs = 3100; SpikeStep(s, in);
        in.nowMs = 5100; SpikeOut o = SpikeStep(s, in);
        CHECK(o.g == Gesture::BreakC && o.a == A);
    }
    {   // nothing held: nothing
        SpikeState s; SpikeIn in; in.nowMs = 0; SpikeStep(s, in); in.nowMs = 10000;
        CHECK(SpikeStep(s, in).g == Gesture::None);
    }
    CHECK(NewGrab(false, true) && !NewGrab(true, true) && !NewGrab(false, false) && !NewGrab(true, false));
    CHECK(PlayerChanged(0x1000, 0x2000));
    CHECK(!PlayerChanged(0x1000, 0x1000));
    CHECK(!PlayerChanged(0x1000, 0));   // a loading screen's null player is not a change
    CHECK(!PlayerChanged(0, 0x1000));   // the first player seen

    // ---- the registry ----
    {
        Registry r;
        CHECK(Count(r) == 0);
        Entry* e1 = Alloc(r); e1->purpose = Purpose::SpikePair; e1->ownerObj = const_cast<void*>(A); e1->otherObj = const_cast<void*>(B); e1->madeMs = 10;
        Entry* e2 = Alloc(r); e2->purpose = Purpose::Hold; e2->madeMs = 5;
        CHECK(e1->id == 1 && e2->id == 2 && Count(r) == 2 && CountSpike(r) == 1);
        CHECK(FindPair(r, B, A) == e1 && FindPair(r, A, A) == nullptr);
        CHECK(Oldest(r, true) == e1 && Oldest(r, false) == e2);
        CHECK(Find(r, 2) == e2 && Find(r, 3) == nullptr && Find(r, 0) == nullptr);
        CHECK(FindSpikeOn(r, A) == e1 && FindSpikeOn(r, B) == e1);
        int other = 0;
        CHECK(FindSpikeOn(r, &other) == nullptr);
        Free(*e1);
        CHECK(Count(r) == 1 && Find(r, 1) == nullptr);
        CHECK(FindSpikeOn(r, A) == nullptr);   // the hold joint (e2) is not a spike's
        Entry* e3 = Alloc(r);
        CHECK(e3->id == 3);   // ids are never reused
        for (int i = 0; i < kMaxJoints; ++i) { Alloc(r); }
        CHECK(Count(r) == kMaxJoints && Alloc(r) == nullptr);
    }

    std::printf("physjoint_logic: %d/%d checks passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
