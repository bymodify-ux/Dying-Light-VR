// shot_logic_test.cpp - shot_logic.h
#include "../ovr2xr/shot_logic.h"
#include <cstdio>
using namespace shot;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
struct Sum { int job = 0, picture = 0; };
static Sum Press(Button& b, bool allowed, bool hasJob, uint64_t from, uint64_t ms)
{
    Sum s;
    for (uint64_t t = 0; t <= ms + 40; t += 10) { const Out o = Step(b, allowed, t < ms, hasJob, from + t); s.job += o.job; s.picture += o.picture; }
    return s;
}
int main()
{
    Button b;
    Sum s = Press(b, true, false, 1000, 100);       // nothing else to do: one picture, however long it is held
    CHECK(s.picture == 1 && s.job == 0);
    s = Press(b, true, false, 3000, 2000);
    CHECK(s.picture == 1 && s.job == 0);
    s = Press(b, true, true, 6000, 120);            // a gun: a short press drops the magazine, once
    CHECK(s.picture == 0 && s.job == 1);
    s = Press(b, true, true, 8000, 900);            // held: the picture, and the magazine stays in
    CHECK(s.picture == 1 && s.job == 0);
    s = Press(b, false, false, 10000, 300);         // a menu
    CHECK(s.picture == 0 && s.job == 0);
    Step(b, false, true, false, 12000);             // the B that closed a menu is still down
    CHECK(!Step(b, true, true, false, 12010).picture && !Step(b, true, true, true, 13000).picture && !Step(b, true, false, true, 13010).job);
    Step(b, true, true, true, 14000);               // the gun goes away while B is down: still one answer
    CHECK(Step(b, true, false, false, 14050).job);
    // another button
    struct R { int sends = 0, pictures = 0, sendMs = 0; };
    const auto press = [](Filter& f, bool allowed, Own own, uint64_t from, uint64_t ms) {
        R r;
        bool was = false;
        for (uint64_t t = 0; t <= ms + 300; t += 10) {
            const Pass p = StepOther(f, allowed, t < ms, own, from + t);
            r.pictures += p.picture; r.sends += p.send && !was; r.sendMs += p.send ? 10 : 0; was = p.send;
        }
        return r;
    };
    Filter f;
    R r = press(f, true, Own::None, 1000, 900);      // a spare button
    CHECK(r.pictures == 1 && r.sends == 0);
    r = press(f, true, Own::Tap, 3000, 120);         // a stick click: the kick, once, short
    CHECK(r.pictures == 0 && r.sends == 1 && r.sendMs == 100);
    r = press(f, true, Own::Tap, 5000, 900);
    CHECK(r.pictures == 1 && r.sends == 0);
    r = press(f, true, Own::Hold, 7000, 120);        // Y
    CHECK(r.pictures == 1 && r.sends == 0);
    r = press(f, true, Own::Hold, 9000, 2000);       // Y held: the repair, to the end
    CHECK(r.pictures == 0 && r.sends == 1 && r.sendMs == 1700);
    r = press(f, false, Own::None, 12000, 500);      // a menu: the button is the menu's
    CHECK(r.pictures == 0 && r.sends == 1 && r.sendMs == 500);
    StepOther(f, false, true, Own::Tap, 14000);      // held since a menu: it stays what it was
    CHECK(StepOther(f, true, true, Own::Tap, 14010).send && !StepOther(f, true, true, Own::Tap, 14900).picture);
    std::printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail;
}
