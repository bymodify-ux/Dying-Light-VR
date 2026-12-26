// heldkeep_logic.h: the order of events is test 46's log, 19:24:15 - 19:24:18.
#include "heldkeep_logic.h"
#include <cstdio>
using namespace dlvr::heldkeep;
static int g_ok = 0, g_bad = 0;
#define CHECK(c) do { if (c) { ++g_ok; } else { ++g_bad; std::printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
constexpr uintptr_t kFists = 1, kRifle = 100, kPistol = 101, kBomb = 50, kAxe = 102;
static bool Gun(uintptr_t i) { return i >= 100; }
static In At(double ms, uintptr_t r, uintptr_t l, bool busy = false)
{
    In i; i.ms = ms; i.sel[0] = r; i.sel[1] = l; i.weapon[0] = Gun(r); i.weapon[1] = Gun(l);
    i.empty[0] = !r || r == kFists; i.empty[1] = !l; i.busy = busy; return i;
}
// a game of two slots: our own selections tell the keeper, as fistswap does
struct World {
    Keep k; uintptr_t s[2] = { kFists, 0 };
    void Put(int h, uintptr_t item) { if (h == 1 && item && s[0] == item) { s[0] = kFists; k.Own(0, 0); } s[h] = item ? item : h ? 0 : kFists; k.Own(h, Gun(item) ? item : 0); }
    Out Tick(double ms, bool busy) { const Out o = k.Step(At(ms, s[0], s[1], busy)); if (o.hand >= 0) { Put(o.hand, o.item); } return o; }
};
int main()
{
    {   // the rifle kept by the left hand, the right hand throws; the game gives the rifle back to the right
        World w; w.Put(1, kRifle);
        w.Tick(0, false);
        w.s[0] = kBomb; CHECK(w.Tick(10, true).hand == -1);
        CHECK(w.s[1] == kRifle && w.k.Open());
        w.s[0] = kFists; CHECK(w.Tick(1600, true).hand == -1);
        w.s[0] = kRifle; w.s[1] = 0;
        const Out o = w.Tick(1770, true);
        CHECK(o.hand == 1 && o.item == kRifle);
        CHECK(w.s[1] == kRifle && w.s[0] == kFists);        // the right hand is free at once: back on the trigger
        CHECK(w.Tick(1790, true).hand == -1);
        w.Put(0, kRifle); w.Put(1, 0);                       // it takes the main grip again (a pass)
        for (double t = 1800; t < 6000; t += 20) { CHECK(w.Tick(t, t < 3200).hand == -1); }
        CHECK(w.s[0] == kRifle && w.s[1] == 0 && !w.k.Open());
    }
    {   // cleared with the selection of the throwable: back at once
        World w; w.Put(1, kRifle); w.Tick(0, false);
        w.s[0] = kBomb; w.s[1] = 0;
        CHECK(w.Tick(10, true).hand == 1 && w.s[1] == kRifle && w.s[0] == kBomb);
        w.s[0] = kPistol;                                    // the game's last weapon: not the player's choice
        const Out o = w.Tick(800, true);
        CHECK(o.hand == 0 && o.item == 0 && w.s[0] == kFists);
    }
    {   // the right hand keeps the rifle, the left hand throws
        World w; w.Put(0, kRifle); w.Tick(0, false);
        w.s[0] = kBomb; for (double t = 10; t < 2000; t += 20) { CHECK(w.Tick(t, true).hand == -1); }
        CHECK(w.k.Waits(0, kRifle));
        w.s[0] = 0; CHECK(w.Tick(2000, true).hand == -1); CHECK(w.Tick(2100, true).hand == -1);
        const Out o = w.Tick(2210, true);
        CHECK(o.hand == 0 && o.item == kRifle && w.s[0] == kRifle);
    }
    {   // the game gives it back by itself: nothing to do
        World w; w.Put(0, kRifle); w.Tick(0, false);
        w.s[0] = kBomb; w.Tick(10, true); w.s[0] = kRifle; CHECK(w.Tick(700, false).hand == -1); CHECK(w.Tick(5000, false).hand == -1 && !w.k.Open());
    }
    {   // the last of a kind used up but still selected
        World w; w.Put(0, kRifle); w.Tick(0, false);
        w.s[0] = kBomb; w.Tick(10, true); CHECK(w.Tick(20, false).hand == -1); CHECK(w.Tick(500, false).hand == 0 && w.s[0] == kRifle);
    }
    {   // an axe taken from the floor by the free right hand; the game's take clears the left
        World w; w.Put(1, kRifle); w.Tick(0, false);
        w.s[0] = kAxe; w.s[1] = 0; w.k.Own(0, kAxe);
        CHECK(w.Tick(20, false).hand == 1 && w.s[0] == kAxe && w.s[1] == kRifle);
        for (double t = 40; t < 3000; t += 20) { CHECK(w.Tick(t, false).hand == -1); }
    }
    {   // a drop during the throw is a drop; a holster too
        World w; w.Put(1, kRifle); w.Tick(0, false); w.s[0] = kBomb; w.Tick(10, true);
        w.Put(1, 0);
        for (double t = 20; t < 1000; t += 20) { CHECK(w.Tick(t, true).hand == -1); }
        CHECK(w.s[1] == 0);
    }
    {   // the player's D-pad / wheel, and the game's own putting away outside a throw
        World w; w.Put(1, kRifle); w.Tick(0, false); w.s[0] = kBomb; w.Tick(10, true);
        In i = At(20, kPistol, 0, false); i.user = true; CHECK(w.k.Step(i).hand == -1 && w.k.Expect(0) == kPistol && !w.k.Expect(1));
        World z; z.Put(1, kRifle); z.Put(0, kPistol); z.Tick(0, false); z.s[0] = kFists; z.s[1] = 0;
        CHECK(z.Tick(20, false).hand == -1 && !z.k.Expect(0) && !z.k.Expect(1));
    }
    {   // both hands empty: the game's last weapon goes away again when hands_stay_empty is on, and stays when it is off
        for (int on = 0; on < 2; ++on) {
            Keep k; In a = At(0, kFists, 0); a.stayEmpty = on != 0; k.Step(a);
            a = At(10, kBomb, 0, true); a.stayEmpty = on != 0; k.Step(a);
            a = At(800, kRifle, 0); a.stayEmpty = on != 0; const Out o = k.Step(a);
            CHECK(on ? o.hand == 0 && !o.item : o.hand == -1);
        }
    }
    {   // a menu in the middle: nothing is written, the weapon is still owed after it
        World w; w.Put(1, kRifle); w.Tick(0, false); w.s[0] = kBomb; w.Tick(10, true); w.s[0] = kRifle; w.s[1] = 0;
        In i = At(30, kRifle, 0); i.usable = false; CHECK(w.k.Step(i).hand == -1);
        CHECK(w.Tick(1000, false).hand == 1);
    }
    {   // a refusing game is not asked for ever
        Keep k; k.Own(1, kRifle); k.Step(At(0, kFists, kRifle)); int n = 0;
        for (double t = 10; t < 20000; t += 10) { n += k.Step(At(t, kBomb, 0, true)).hand >= 0; }
        CHECK(n == kTries);
    }
    std::printf("heldkeep_logic: %d ok, %d failed\n", g_ok, g_bad);
    return g_bad != 0;
}
