// physdmg_logic_test.cpp - the physical damage rules (physdmg_logic.h): shapes -> sharp / blunt features, mass, the strike, materials.
#include <cstdio>
#include <string>
#include <cmath>
#include <cstring>
#include "../ovr2xr/physdmg_logic.h"

using namespace physdmg;

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static int Count(const Profile& p, int type)
{
    int n = 0;
    for (int i = 0; i < p.n; ++i) { n += p.f[i].type == type; }
    return n;
}
static const Feat* First(const Profile& p, int type)
{
    for (int i = 0; i < p.n; ++i) { if (p.f[i].type == type) { return &p.f[i]; } }
    return nullptr;
}

int main()
{
    const float up[3] = { 0, 1, 0 };   // the shaft along +y; the grip at the origin
    // a handle box: 0..0.66 m along the shaft, 3 cm wide
    const Box handle = { { 0, 0.33f, 0 }, { 0, 0.33f, 0 }, { 0.012f, 0, 0 }, 0.012f };

    // 1. a one-sided axe: a thin head plate across the shaft, reaching 12 cm forward (+x) and 3 cm back (the poll)
    {
        const Box head = { { 0.045f, 0.62f, 0 }, { 0.075f, 0, 0 }, { 0, 0.05f, 0 }, 0.004f };
        const Box b[2] = { handle, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, true, p);
        CHECK(Count(p, kHandle) == 1);
        CHECK(Count(p, kEdge) == 1);
        CHECK(Count(p, kBlunt) == 2);                 // the poll + the flat of the head
        const Feat* e = First(p, kEdge);
        CHECK(e && e->n[0] > 0.9f && e->p[0] > 0.1f);  // the far (forward) rim cuts, facing forward
        const Feat* poll = nullptr;
        for (int i = 0; i < p.n; ++i) { if (p.f[i].type == kBlunt && Len(p.f[i].n) > 0.5f) { poll = &p.f[i]; } }
        CHECK(poll && poll->n[0] < -0.9f);             // the poll faces back
        CHECK(p.thicknessKnown);
    }
    // 2. a double-bitted axe: the plate reaches 11 cm both ways
    {
        const Box head = { { 0, 0.62f, 0 }, { 0.11f, 0, 0 }, { 0, 0.06f, 0 }, 0.004f };
        const Box b[2] = { handle, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, true, p);
        CHECK(Count(p, kEdge) == 2 && Count(p, kBlunt) == 1);   // two bits + the flat
        const Feat* e1 = First(p, kEdge);
        CHECK(e1 && e1[0].n[0] * e1[1].n[0] < 0.0f);   // opposite facings
    }
    // 3. a sledgehammer: a thick head both ways -> two blunt faces, no edge
    {
        const Box head = { { 0, 0.62f, 0 }, { 0.09f, 0, 0 }, { 0, 0.045f, 0 }, 0.04f };
        const Box b[2] = { handle, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, false, p);
        CHECK(Count(p, kBlunt) == 2 && Count(p, kEdge) == 0 && Count(p, kPoint) == 0);
    }
    // 4. a pickaxe: a narrow bar across the shaft, 25 cm each way -> two points
    {
        const Box head = { { 0, 0.62f, 0 }, { 0.25f, 0, 0 }, { 0, 0.015f, 0 }, 0.012f };
        const Box b[2] = { handle, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, false, p);
        CHECK(Count(p, kPoint) == 2 && Count(p, kEdge) == 0);
    }
    // 5. a machete: a short grip and a long thin blade along the shaft -> two rims and a point at the tip
    {
        const Box grip = { { 0, 0.06f, 0 }, { 0, 0.06f, 0 }, { 0.012f, 0, 0 }, 0.012f };
        const Box blade = { { 0, 0.38f, 0 }, { 0, 0.26f, 0 }, { 0.025f, 0, 0 }, 0.002f };
        const Box b[2] = { grip, blade };
        Profile p;
        BuildProfile(up, 0.64f, b, 2, true, p);
        CHECK(Count(p, kHandle) == 1 && Count(p, kEdge) == 2 && Count(p, kPoint) == 1 && Count(p, kBlunt) == 1);
        const Feat* pt = First(p, kPoint);
        CHECK(pt && pt->n[1] > 0.99f && pt->p[1] > 0.6f);
    }
    // 6. a bat (thick barrel along the shaft) -> blunt, any direction; with nails (small boxes off the barrel) -> points too
    {
        const Box barrel = { { 0, 0.55f, 0 }, { 0, 0.25f, 0 }, { 0.035f, 0, 0 }, 0.035f };
        const Box nail1 = { { 0.05f, 0.6f, 0 }, { 0.02f, 0, 0 }, { 0, 0.002f, 0 }, 0.002f };
        const Box nail2 = { { -0.05f, 0.7f, 0 }, { -0.02f, 0, 0 }, { 0, 0.002f, 0 }, 0.002f };
        const Box b[4] = { handle, barrel, nail1, nail2 };
        Profile p;
        BuildProfile(up, 0.8f, b, 2, false, p);
        CHECK(Count(p, kBlunt) == 1 && Count(p, kEdge) == 0 && Count(p, kPoint) == 0);
        const Feat* bl = First(p, kBlunt);
        CHECK(bl && Len(bl->n) == 0.0f);
        BuildProfile(up, 0.8f, b, 4, false, p);
        CHECK(Count(p, kPoint) == 2);
        const Feat* n1 = First(p, kPoint);
        CHECK(n1 && n1->n[0] > 0.9f);                  // the first nail points outward (+x)
    }
    // 7. thickness unknown: the game's cut hint decides a plate
    {
        const Box head = { { 0.045f, 0.62f, 0 }, { 0.075f, 0, 0 }, { 0, 0.05f, 0 }, -1.0f };
        const Box handleU = { { 0, 0.33f, 0 }, { 0, 0.33f, 0 }, { 0.012f, 0, 0 }, -1.0f };
        const Box b[2] = { handleU, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, true, p);
        CHECK(Count(p, kEdge) == 1 && !p.thicknessKnown);
        BuildProfile(up, 0.7f, b, 2, false, p);
        CHECK(Count(p, kEdge) == 0 && Count(p, kBlunt) >= 1);
    }
    // 8. no boxes
    {
        Profile p;
        BuildProfile(up, 0.5f, nullptr, 0, true, p);
        CHECK(Count(p, kBlunt) == 1 && Count(p, kPoint) == 1);
        BuildProfile(up, 0.5f, nullptr, 0, false, p);
        CHECK(Count(p, kPoint) == 0);
    }
    // mass: a sledge is heavier than an axe; a measured mass scales it; inertia grows with the head out
    {
        const Box ahead = { { 0.045f, 0.62f, 0 }, { 0.075f, 0, 0 }, { 0, 0.05f, 0 }, 0.004f };
        const Box shead = { { 0, 0.62f, 0 }, { 0.09f, 0, 0 }, { 0, 0.045f, 0 }, 0.04f };
        const Box ab[2] = { handle, ahead }, sb[2] = { handle, shead };
        Profile pa, ps;
        BuildProfile(up, 0.7f, ab, 2, true, pa);
        MassFromBoxes(up, ab, 2, true, pa, 0.0f);
        BuildProfile(up, 0.7f, sb, 2, false, ps);
        MassFromBoxes(up, sb, 2, false, ps, 0.0f);
        CHECK(pa.mass >= 0.1f && pa.mass < 0.3f);         // box guesses x kBoxMassScale (fitted to the oversized oh_ hit boxes)
        CHECK(ps.mass > pa.mass * 2.0f);
        CHECK(pa.comS > 0.33f);                          // the head pulls the centre of mass up the shaft
        Profile pm = pa;
        MassFromBoxes(up, ab, 2, true, pm, 3.0f);
        CHECK(pm.massMeasured && std::fabs(pm.mass - 3.0f) < 1e-3f && pm.iOrigin > pa.iOrigin);
        // the effective mass: more at the grip than at the head, never above the mass + the arm
        StrikeCfg c;
        const float near1 = EffMass(ps, 0.0f, 0.15f, 0.0f), far1 = EffMass(ps, 0.0f, 0.65f, 0.0f);
        CHECK(near1 >= far1 && near1 <= ps.mass + 1e-4f);
        CHECK(EffMass(ps, 0.0f, 0.65f, c.armKg) > EffMass(pa, 0.0f, 0.65f, c.armKg));
    }
    // the strike: the axe swung forward (+x) leads with the edge; swung backward with the poll (blunt); sideways = the flat
    {
        const Box head = { { 0.045f, 0.62f, 0 }, { 0.075f, 0, 0 }, { 0, 0.05f, 0 }, 0.004f };
        const Box b[2] = { handle, head };
        Profile p;
        BuildProfile(up, 0.7f, b, 2, true, p);
        MassFromBoxes(up, b, 2, true, p, 0.0f);
        StrikeCfg c;
        float vel[kMaxFeat][3], nw[kMaxFeat][3], dist[kMaxFeat];
        auto run = [&](float vx, float vz) {
            for (int i = 0; i < p.n; ++i) {
                const float sc = p.f[i].p[1] / 0.62f;   // rotation about the grip: speed grows along the shaft
                vel[i][0] = vx * sc; vel[i][1] = 0; vel[i][2] = vz * sc;
                nw[i][0] = p.f[i].n[0]; nw[i][1] = p.f[i].n[1]; nw[i][2] = p.f[i].n[2];
                dist[i] = Len(p.f[i].p);
            }
            return StrikeOf(p, vel, nw, dist, 0.0f, c);
        };
        const Strike fwd = run(9.0f, 0.0f);
        CHECK(fwd.feat >= 0 && fwd.type == kEdge && fwd.damage > 0.0f && fwd.align > 0.99f);
        const Strike back = run(-9.0f, 0.0f);
        CHECK(back.type == kBlunt && back.damage > 0.0f && back.damage < fwd.damage);   // the poll: blunt, less per joule
        const Strike side = run(0.0f, 9.0f);
        CHECK(side.type == kBlunt);                      // the flat of the head
        const Strike slow = run(1.0f, 0.0f);
        CHECK(slow.damage == 0.0f);                      // under the minimum speed
        const Strike fast = run(14.0f, 0.0f);
        CHECK(fast.damage > fwd.damage * 2.0f);          // energy: v^2
        // sticking: the edge chop into flesh sticks at speed, into wood harder, into stone never
        CHECK(Depth(fwd, kEdge, kSrfFlesh, 0) > Depth(fwd, kEdge, kSrfWood, 0));
        CHECK(Depth(fwd, kEdge, kSrfStone, 0) < 0.0f && Depth(fwd, kEdge, kSrfWood, kSrfFlagBlockAttach) < 0.0f);
        CHECK(Sticks(Depth(fast, kEdge, kSrfFlesh, 0), kEdge));
        CHECK(Depth(back, kEdge, kSrfFlesh, 0) == 0.0f); // the poll does not bite
    }
    // single-edged blades: the trail beside one rim makes the other the spine; a centred trail leaves both
    {
        const Box grip = { { 0, 0.06f, 0 }, { 0, 0.06f, 0 }, { 0.012f, 0, 0 }, 0.012f };
        const Box blade = { { 0, 0.38f, 0 }, { 0, 0.26f, 0 }, { 0, 0, 0.025f }, 0.002f };   // the blade's width along z
        const Box b[2] = { grip, blade };
        Profile p;
        BuildProfile(up, 0.64f, b, 2, true, p);
        CHECK(Count(p, kEdge) == 2);
        const float trailPlus[3] = { 0, 0.4f, 0.02f };   // the trail along the +z rim
        int amb = -1;
        CHECK(ResolveSingleEdge(p, b, 2, trailPlus, &amb) == 1 && amb == 0);
        CHECK(Count(p, kEdge) == 1);
        const Feat* e = First(p, kEdge);
        CHECK(e && e->n[2] > 0.9f);                      // the +z rim cuts
        bool spine = false;
        for (int i = 0; i < p.n; ++i) { if (p.f[i].type == kBlunt && p.f[i].n[2] < -0.9f) { spine = true; } }
        CHECK(spine);                                    // the -z rim is the blunt spine, facing its way
        // overrides: flip swaps them, double restores both, blunt removes every edge and point
        Profile q = p;
        ApplyOverride(q, kOvrFlip);
        const Feat* ef = First(q, kEdge);
        CHECK(Count(q, kEdge) == 1 && ef && ef->n[2] < -0.9f);
        q = p;
        ApplyOverride(q, kOvrDouble);
        CHECK(Count(q, kEdge) == 2);
        q = p;
        ApplyOverride(q, kOvrBlunt);
        CHECK(Count(q, kEdge) == 0 && Count(q, kPoint) == 0);
        CHECK(ParseOverride("flip") == kOvrFlip && ParseOverride("double\r\n") == kOvrDouble && ParseOverride("blunt") == kOvrBlunt &&
              ParseOverride("flippy") == kOvrNone);
        // a centred trail: ambiguous, both rims stay
        Profile c;
        BuildProfile(up, 0.64f, b, 2, true, c);
        const float trailMid[3] = { 0, 0.4f, 0.001f };
        CHECK(ResolveSingleEdge(c, b, 2, trailMid, &amb) == 0 && amb == 1 && Count(c, kEdge) == 2);
    }
    // props: a barrel (body) with two radial spikes and a nail by name; a plain crate stays blunt
    {
        const Box body = { { 0, 0.45f, 0 }, { 0, 0.45f, 0 }, { 0.3f, 0, 0 }, 0.3f };
        const Box spikeA = { { 0.38f, 0.5f, 0 }, { 0.08f, 0, 0 }, { 0, 0.01f, 0 }, 0.01f };     // pointing +x, out of the side
        const Box spikeB = { { -0.38f, 0.3f, 0 }, { 0.08f, 0, 0 }, { 0, 0.01f, 0 }, 0.01f };    // its axis +x but it sits on -x: points -x
        const Box hoop = { { 0, 0.2f, 0 }, { 0.31f, 0, 0 }, { 0, 0, 0.31f }, 0.01f };           // a metal hoop: blunt
        const Box b[4] = { body, spikeA, spikeB, hoop };
        Profile p;
        BuildPropProfile(b, 4, nullptr, p);
        CHECK(Count(p, kPoint) == 2 && Count(p, kBlunt) == 2);
        const Feat* s1 = First(p, kPoint);
        CHECK(s1 && s1->n[0] > 0.9f && s1->p[0] > 0.4f && s1[1].n[0] < -0.9f);
        const int hints[4] = { 0, 0, 0, 1 };             // the hoop named "nails": a point by its name
        BuildPropProfile(b, 4, hints, p);
        CHECK(Count(p, kPoint) == 3);
        const Box crate = { { 0, 0.3f, 0 }, { 0.4f, 0, 0 }, { 0, 0.3f, 0 }, 0.3f };
        BuildPropProfile(&crate, 1, nullptr, p);
        CHECK(p.n == 1 && Count(p, kBlunt) == 1);
        CHECK(NameHint("Barrel_Spike_03") == 1 && NameHint("saw_blade") == 2 && NameHint("lid") == 0 && NameHint("NAILS") == 1);
    }
    // materials
    CHECK(PierceResist(kSrfFlesh, 0) < PierceResist(kSrfWood, 0) && PierceResist(kSrfWood, 0) < PierceResist(kSrfMetal, 0));
    CHECK(PierceResist(kSrfStone, 0) < 0.0f && PierceResist(kSrfTarmac, 0) < 0.0f && PierceResist(kSrfGlass, 0) < 0.0f);
    CHECK(PierceResist(kSrfMetal, kSrfFlagBlockAttach) < 0.0f);
    CHECK(std::strcmp(SurfaceName(kSrfWood), "wood") == 0);
    // delivery
    CHECK(HitMul(100.0f, 0.0f) == 1.0f);
    CHECK(std::fabs(HitMul(100.0f, 50.0f) - 2.0f) < 1e-5f && HitMul(1e6f, 1.0f) == 8.0f && HitMul(0.0f, 50.0f) == 0.0f);
    int ns = 0;
    float base = Calibrate(0.0f, 60.0f, 1.0f, false, ns);
    CHECK(ns == 1 && std::fabs(base - 60.0f) < 1e-4f);
    base = Calibrate(base, 50.0f, 0.5f, false, ns);       // a sample of 100
    CHECK(ns == 2 && std::fabs(base - 70.0f) < 1e-4f);
    CHECK(Calibrate(base, 500.0f, 1.0f, true, ns) == base && ns == 2);   // a kill is truncated: not a sample
    // ---- HIT4: a worn weapon ----
    {
        char b[64];
        CHECK(WornBase("wn_reed_knife_a_dm_a", b, sizeof(b)) && !std::strcmp(b, "wn_reed_knife_a"));
        CHECK(WornBase("wn_long_sword_a_hellraid_dm_b", b, sizeof(b)) && !std::strcmp(b, "wn_long_sword_a_hellraid"));
        CHECK(!WornBase("wn_reed_knife_a", b, sizeof(b)) && !b[0] && !WornBase(nullptr, b, sizeof(b)) && !WornBase("_dm_a", b, sizeof(b)) && !WornBase("wn_x_dm_1", b, sizeof(b)));
        char tiny[8];
        CHECK(!WornBase("wn_reed_knife_a_dm_a", tiny, sizeof(tiny)) && !tiny[0]);
        // the game gives the whole one 150 a hit, the worn one 105 (x0.7); our number for the blow is 60
        auto deal = [](Calib& c, float gives, bool worn) {
            const float m = HitMul(60.0f, CalibBase(c, worn)), took = gives * m;
            CalibNote(c, took, m, false, worn);
            return took;
        };
        Calib c{};
        CHECK(deal(c, 150.0f, false) == 150.0f);                                          // x1: it measures
        for (int i = 0; i < 5; ++i) { CHECK(std::fabs(deal(c, 150.0f, false) - 60.0f) < 0.01f); }
        float worn = 0.0f;
        for (int i = 0; i < 40; ++i) { worn = deal(c, 105.0f, true); }
        CHECK(std::fabs(worn - 42.0f) < 0.01f && std::fabs(c.base - 150.0f) < 0.01f);       // 0.7 x 60: the wear stays
        CHECK(std::fabs(deal(c, 150.0f, false) - 60.0f) < 0.01f);                           // repaired
        float old = 150.0f;                                                                 // as it was: the worn hits teach it
        int n = 6;
        float took = 0.0f;
        for (int i = 0; i < 40; ++i) { const float m = HitMul(60.0f, old); took = 105.0f * m; old = Calibrate(old, took, m, false, n); }
        CHECK(took > 59.9f);                                                                // all of it given back
        std::printf("HIT4: our number 60, wear x0.7: a worn blow takes %.1f, with the old calibration %.1f\n", worn, took);
        // found worn: never more than our number after the first hit; whole again: measured afresh
        c = Calib{};
        CHECK(deal(c, 105.0f, true) == 105.0f && CalibLevel(c) == 105.0f);
        for (int i = 0; i < 10; ++i) { CHECK(deal(c, 105.0f, true) <= 60.01f); }
        CHECK(CalibBase(c, false) == 0.0f && deal(c, 150.0f, false) == 150.0f && c.base == 150.0f && CalibLevel(c) == 150.0f);
        CHECK(std::fabs(deal(c, 105.0f, true) - 42.0f) < 0.01f);
        // test 13: the whole knife stood at 79 after limb hits when it wore; its blows give about 150: the worn one finds that out and hits no harder
        c = Calib{ 79.0f, 10, 0.0f, 0 };
        const float first = deal(c, 150.0f, true);
        for (int i = 0; i < 20; ++i) { CHECK(deal(c, 150.0f, true) <= 60.01f); }
        CHECK(first > 100.0f && c.base == 79.0f);                                          // one blow, as the whole knife's next would have been
        Calib k{ 150.0f, 5, 0.0f, 0 };
        CalibNote(k, 30.0f, 1.0f, true, false); CalibNote(k, 30.0f, 1.0f, true, true);
        CHECK(k.base == 150.0f && k.samples == 5 && k.wornSamples == 0);                   // a kill is no sample
    }
    // ---- P0: mass sources ----
    {
        int src = -1;
        CHECK(std::fabs(KnownMass("wn_reed_knife_a", &src) - 0.55f) < 1e-4f && src == kMassSeed);   // 28d: box guess 6.55, engine 0.55
        CHECK(std::fabs(KnownMass("weapon_fists", &src) - kHandKg) < 1e-4f && src == kMassHand);
        src = -1;
        CHECK(KnownMass("wn_sledgehammer_z", &src) == 0.0f && src == -1);
        CHECK(KnownMass("wn_reed_knife", &src) == 0.0f);   // an exact name, never a prefix
        CHECK(KnownMass(nullptr, &src) == 0.0f);
        CHECK(EngineMassPlausible(0.29f) && EngineMassPlausible(6.0f));
        CHECK(!EngineMassPlausible(17.01f) && !EngineMassPlausible(0.01f) && !EngineMassPlausible(NAN));   // 28d's 17 kg bow
        CHECK(std::string(MassSrcName(kMassEngine)) == "engine" && std::string(MassSrcName(kMassBox)) == "box guess");
    }
    // ---- P0: the speed window ----
    {
        SpeedCfg c;
        const double a1[] = { 0.011, 0.022, 0.033, 0.044, 0.055 };
        CHECK(PickWindow(a1, 5, c) == 3);                    // the first >= 35 ms
        const double a2[] = { 0.011, 0.022 };
        CHECK(PickWindow(a2, 2, c) == 1);                    // all younger: the oldest there is
        const double a3[] = { 0.150, 0.200 };
        CHECK(PickWindow(a3, 2, c) == -1);                   // all too old (a stall): none
        const double a4[] = { 0.011, 0.0, 0.033 };
        CHECK(PickWindow(a4, 3, c) == 0);                    // an empty slot ends the history
        CHECK(PickWindow(a1, 0, c) == -1);
        // the cap: 14 rad/s x (0.65 + d) - a fist 9.1 m/s, a 0.45 m blade tip 15.4 m/s
        CHECK(std::fabs(SpeedCap(0.0f, c) - 9.1f) < 1e-3f && std::fabs(SpeedCap(0.45f, c) - 15.4f) < 1e-3f);
        CHECK(std::fabs(SpeedCap(-1.0f, c) - 9.1f) < 1e-3f);
        float v[3] = { 0.0f, 27.3f, 0.0f };                  // 28d's sickle spike
        CHECK(CapVel(v, SpeedCap(0.45f, c)) && std::fabs(Len(v) - 15.4f) < 1e-3f && v[0] == 0.0f);
        float w[3] = { 3.0f, 4.0f, 0.0f };
        CHECK(!CapVel(w, 15.0f) && w[0] == 3.0f && w[1] == 4.0f);
        // a spike in ONE frame of four, measured over the window: diluted, then capped
        const float spike = (59.4f * 0.011f + 10.0f * 0.033f) / 0.044f;
        CHECK(spike < 23.0f);
    }
    // ---- P0: the damage curve ----
    {
        StrikeCfg c;
        CHECK(std::fabs(RefPhysical(c) - 220.8f) < 0.1f);
        CHECK(std::fabs(GameDamageOf(RefPhysical(c), 90.0f, c) - 90.0f) < 1e-3f);   // the reference hit = the game's own number
        CHECK(std::fabs(GameDamageOf(RefPhysical(c) * 0.25f, 90.0f, c) - 22.5f) < 1e-3f);   // half the speed: a quarter
        CHECK(GameDamageOf(100.0f, 0.0f, c) == 0.0f && GameDamageOf(0.0f, 90.0f, c) == 0.0f);
        c.scale = 2.0f;
        CHECK(std::fabs(RefPhysical(c) - 220.8f) < 0.1f);    // physical_damage_scale is not cancelled by the reference
        float v[5] = { 320.0f, 34.0f, 96.0f, 59.0f, 212.0f };
        CHECK(MedianOf(v, 5) == 96.0f);
        float u[4] = { 8.0f, 173.0f, 34.0f, 74.0f };
        CHECK(std::fabs(MedianOf(u, 4) - 54.0f) < 1e-4f);
        CHECK(MedianOf(u, 0) == 0.0f);
        // 28d's machete_a: 3.36 kg box guess -> the seed; a 10.9 m/s cut is no longer 8x the game's damage
        Strike s;
        s.energy = 0.5f * (0.15f + 1.0f) * 10.9f * 10.9f;
        const float dGame = GameDamageOf(s.energy * c.perJCut, 96.0f, StrikeCfg{});
        CHECK(dGame > 150.0f && dGame < 200.0f);             // 1.86x the reference: (10.9 / 8)^2
    }
    std::printf("%s %d checks, %d failures\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
