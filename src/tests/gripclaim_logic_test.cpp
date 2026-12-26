// gripclaim_logic.h: one owner per grip press - hold first, then the nearest place (a weapon counts 4 cm nearer), then a fallback.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../ovr2xr/gripclaim_logic.h"
#include "../ovr2xr/handpass_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace gripclaim;
static Claim P(int who, float m) { Claim c; c.who = who; c.kind = Kind::Place; c.m = m; return c; }
static Claim H(int who) { Claim c; c.who = who; c.kind = Kind::Hold; return c; }
static Claim F(int who) { Claim c; c.who = who; c.kind = Kind::Fallback; return c; }
int main()
{
    // nobody
    CHECK(Decide(nullptr, 0) == -1);
    { const Claim c[] = { P(kVest, -1.0f) }; CHECK(Decide(c, 1) == -1 && !Contested(c, 1)); }
    // one claimant: it
    { const Claim c[] = { P(kPouch, 0.10f) }; CHECK(Decide(c, 1) == 0 && !Contested(c, 1)); }
    // a hold keeps the hand whatever is nearer; two holds: Who order
    { const Claim c[] = { P(kVest, 0.01f), H(kReload), P(kHandPass, 0.0f) }; CHECK(Decide(c, 3) == 1); }
    { const Claim c[] = { H(kLoot), H(kReload) }; CHECK(Decide(c, 2) == 1); }
    // place vs weapon: the place needs to be 4 cm nearer (HP3) - the same answer as handpass::KeepsPress for every pair
    for (int w = 0; w <= 40; ++w) {
        for (int s = 0; s <= 40; ++s) {
            const float wm = w * 0.01f, sm = s * 0.01f;
            for (int place : { kVest, kWeaponSlot, kSatchel, kPouch, kChest }) {
                const Claim c[] = { P(place, sm), P(kHandPass, wm) };
                const bool weaponWins = Decide(c, 2) == 1;
                CHECK(weaponWins == handpass::KeepsPress(wm, sm));
            }
        }
    }
    { const Claim c[] = { P(kHandPass, 0.08f), P(kPouch, 0.04f) }; CHECK(Decide(c, 2) == 0); }    // exactly 4 cm nearer, either order: the weapon's
    { const Claim c[] = { P(kPouch, 0.04f), P(kHandPass, 0.08f) }; CHECK(Decide(c, 2) == 1); }
    { const Claim c[] = { P(kPouch, 0.05f), P(kHandPass, 0.08f) }; CHECK(Decide(c, 2) == 1); }    // 3 cm nearer: still the weapon's
    { const Claim c[] = { P(kPouch, 0.03f), P(kHandPass, 0.08f) }; CHECK(Decide(c, 2) == 0); }    // 5 cm nearer: the pouch's
    // two places: the nearer; equal: Who order
    { const Claim c[] = { P(kPouch, 0.08f), P(kVest, 0.10f) }; CHECK(Decide(c, 2) == 0); }
    { const Claim c[] = { P(kPouch, 0.08f), P(kVest, 0.08f) }; CHECK(Decide(c, 2) == 1); }
    // two weapons: both biased, the nearer
    { const Claim c[] = { P(kRegrip, 0.06f), P(kHandPass, 0.05f) }; CHECK(Decide(c, 2) == 1); }
    // a fallback only when nothing with a distance claims
    { const Claim c[] = { F(kLoot), P(kPouch, 0.12f) }; CHECK(Decide(c, 2) == 1); }
    { const Claim c[] = { F(kClimb), F(kLoot), P(kVest, -1.0f) }; CHECK(Decide(c, 3) == 1 && Contested(c, 3)); }
    // NaN is not a distance
    { const Claim c[] = { P(kPouch, NAN), P(kVest, 0.2f) }; CHECK(Decide(c, 2) == 1 && !Contested(c, 2)); }
    // the line
    {
        const Claim c[] = { P(kPouch, 0.12f), P(kHandPass, 0.05f), P(kVest, -1.0f), H(kReload) };
        char s[256];
        const int k = Line(c, 4, 1, s, sizeof(s));
        CHECK(k > 0 && std::strcmp(s, "the weapon in the other hand (0.050 m) WINS | the ammo pouch (0.120 m), the reload (hold) lose") == 0);
        char t[16];
        CHECK(Line(c, 4, 1, t, sizeof(t)) == 15 && std::strlen(t) == 15);   // cut, never past the end
        const Claim two[] = { P(kPouch, 0.03f), P(kHandPass, 0.08f) };
        CHECK(Line(two, 2, 0, s, sizeof(s)) > 0 && std::strcmp(s, "the ammo pouch (0.030 m) WINS | the weapon in the other hand (0.080 m) loses") == 0);
        Claim lab = P(kWeaponSlot, 0.05f);
        lab.label = "the chest pistol";
        const Claim named[] = { lab, P(kHandPass, 0.06f) };
        CHECK(Line(named, 2, 1, s, sizeof(s)) > 0 && std::strcmp(s, "the weapon in the other hand (0.060 m) WINS | the chest pistol (0.050 m) loses") == 0);
        const Claim one[] = { P(kVest, 0.02f) };
        CHECK(Line(one, 1, 0, s, sizeof(s)) > 0 && std::strcmp(s, "the vest slot (0.020 m) WINS") == 0);
    }
    // the memo: decided at the edge, kept for the press, cleared at the release
    {
        PressMemo m;
        int asked = 0;
        CHECK(!m.Step(false, false, [&] { ++asked; return true; }));
        CHECK(m.Step(true, true, [&] { ++asked; return true; }) && asked == 1);
        CHECK(m.Step(true, false, [&] { ++asked; return false; }) && asked == 1);   // same press: the edge's answer
        CHECK(!m.Step(false, false, [&] { ++asked; return true; }) && asked == 1);
        CHECK(!m.Step(true, true, [&] { ++asked; return false; }) && asked == 2);
        PressMemo late;   // first seen mid-press (the hand came into the zone with the grip held): decided then
        CHECK(late.Step(true, false, [&] { ++asked; return true; }) && asked == 3);
    }
    for (int i = 0; i < kWhoCount; ++i) { CHECK(std::strcmp(Name(i), "?") != 0); }
    CHECK(std::strcmp(Name(kWhoCount), "?") == 0 && std::strcmp(Name(-1), "?") == 0);
    std::printf("gripclaim_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
