// deathkeep_logic.h: a death keeps the held weapon in the hand (no toss), the option loses it, a stale slot does not take another's weapon.
#include <cstdio>
#include "../ovr2xr/deathkeep_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace deathkeep;
int main()
{
    CHECK(!IsDeathReaction(-1) && !IsDeathReaction(-99) && !IsDeathReaction(5) && !IsDeathReaction(9) && !IsDeathReaction(20));
    CHECK(IsDeathReaction(10) && IsDeathReaction(19));
    // the latch: test 16 death #5 - reaction 10..19 at 16:44:41.5, the let-go at 16:44:43.1, the reaction may end before the new player
    Latch l;
    CHECK(!l.Update(-1, 0x1000, 1000) && !l.dying);
    CHECK(!l.Update(12, 0, 1010) && !l.dying);           // no player: never dying
    CHECK(l.Update(12, 0x1000, 1020) && l.dying);        // the start, once
    CHECK(!l.Update(12, 0x1000, 1030) && l.dying);
    CHECK(!l.Update(-1, 0x1000, 1040) && l.dying);       // the reaction ended, same body: still dying
    CHECK(!l.Update(-1, 0x2000, 1050) && !l.dying && l.ended == End::NewPlayer);   // the respawn's new player
    CHECK(!l.Update(-1, 0x2000, 1060) && !l.dying && l.ended == End::None);
    CHECK(l.Update(15, 0x2000, 1070) && l.dying);        // the next death
    CHECK(l.Update(15, 0x3000, 1080) && l.dying && l.player == 0x3000);    // a new body that is dying at once: a new death
    // WD3: runs `ms` of 10 ms ticks; returns how many deaths started, `endAt` = the ms at which the latch let go (-1 = it did not)
    const auto run = [](Latch& k, long reaction, uintptr_t p, unsigned long long& now, int ms, int* endAt) {
        int starts = 0;
        if (endAt) { *endAt = -1; }
        for (int i = 10; i <= ms; i += 10) {
            now += 10;
            if (k.Update(reaction, p, now)) { ++starts; }
            if (endAt && *endAt < 0 && k.ended != End::None) { *endAt = i; }
        }
        return starts;
    };
    {   // a co-op revive, or a respawn on the old address: alive after 5 quiet seconds, and the next death counts again
        Latch k; unsigned long long now = 1000; int at = 0;
        CHECK(run(k, 12, 0x1000, now, 12000, &at) == 1 && at == -1 && k.dying);   // test 16: 12 s of it, never cut short
        CHECK(run(k, -1, 0x1000, now, 4990, &at) == 0 && at == -1 && k.dying);
        CHECK(run(k, -1, 0x1000, now, 100, &at) == 0 && at == 10 && !k.dying);
        CHECK(run(k, 12, 0x1000, now, 1000, &at) == 1 && k.dying);
    }
    {   // the reaction flickers inside one death: WD2 acts once
        Latch k; unsigned long long now = 1000; int starts = 0;
        for (int i = 0; i < 4; ++i) { starts += run(k, 12, 0x1000, now, 1500, nullptr); starts += run(k, -1, 0x1000, now, 1500, nullptr); }
        CHECK(starts == 1 && k.dying);
    }
    {   // the hard end while the reaction never leaves the death: let-go works again, the same death does not start twice; a real next one does
        Latch k; unsigned long long now = 1000; int at = 0;
        CHECK(run(k, 12, 0x1000, now, 60000, &at) == 1 && at == 30010 && !k.dying);
        CHECK(run(k, -99, 0x1000, now, 1000, nullptr) == 0 && run(k, 12, 0x1000, now, 1000, nullptr) == 0);   // unread in between: still the same
        CHECK(run(k, -1, 0x1000, now, 10, nullptr) == 0 && run(k, 12, 0x1000, now, 10, nullptr) == 1);
    }
    {   // unread reactions are not quiet, but the hard end still comes
        Latch k; unsigned long long now = 1000; int at = 0;
        CHECK(run(k, 12, 0x1000, now, 1000, nullptr) == 1);
        CHECK(run(k, -99, 0x1000, now, 20000, &at) == 0 && at == -1 && k.dying);
        CHECK(run(k, -99, 0x1000, now, 10000, &at) == 0 && at > 0 && !k.dying);
    }
    {   // a minute without ticks (menu, loading) in a death counts as one step
        Latch k;
        CHECK(k.Update(12, 0x1000, 1000) && !k.Update(-1, 0x1000, 61000) && k.dying && k.quiet == kStepMs);
    }
    CHECK(KeepOnLetGo(true) && !KeepOnLetGo(false));
    // WD2
    CHECK(!LoseAtDeath(false, true, true, false));  // off: nothing is lost
    CHECK(LoseAtDeath(true, true, true, false));
    CHECK(!LoseAtDeath(true, false, true, false) && !LoseAtDeath(true, true, false, false) && !LoseAtDeath(true, true, true, true));
    // test 16 16:32:57: the pickaxe (795) stored on the right thigh (3); the left shoulder (0) still remembered a thrown 795
    CHECK(StaleSameKind(0, 3, 795, 795, false));
    CHECK(!StaleSameKind(0, 3, 795, 795, true));    // it holds its own 795: two pickaxes, both kept
    CHECK(!StaleSameKind(3, 3, 795, 795, false));   // the slot it went on
    CHECK(!StaleSameKind(0, 3, 795, 447, false) && !StaleSameKind(0, 3, -1, -1, false));
    std::printf("deathkeep_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
