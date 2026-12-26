// Portable tests for the impact rules (Round A of the physics combat plan). No engine is exercised.
#include "impact_logic.h"

#include <cstdio>
#include <initializer_list>

using namespace dlvr::impact;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 0.001f) { return std::fabs(a - b) <= e; }

static Hit H(float m, float v, bool player = true, Part p = Part::Torso, bool down = false)
{
    Hit h;
    h.mass = m; h.speed = v; h.player = player; h.part = p; h.targetDown = down;
    return h;
}

static void tossed_can_does_nothing()
{
    const Config c;
    const Result r = Evaluate(c, H(0.3f, 7.0f));   // 7.35 J < 15 J floor, 2.1 kg m/s
    CHECK(!r.counts);
    CHECK(r.damage == 0.0f);
    CHECK(r.knock == Knock::None);
}

static void brick_throw_damages_and_staggers()
{
    const Config c;
    const Result r = Evaluate(c, H(5.0f, 8.0f));   // 160 J, 40 kg m/s
    CHECK(r.counts);
    CHECK(Near(r.energyJ, 160.0f));
    CHECK(Near(r.damage, (160.0f - 15.0f) * 0.12f));
    CHECK(r.knock == Knock::Stagger);
}

static void heavy_slam_knocks_down_and_caps()
{
    const Config c;
    const Result r = Evaluate(c, H(200.0f, 10.0f));   // 10000 J -> capped, 2000 kg m/s
    CHECK(Near(r.damage, c.cap));
    CHECK(r.knock == Knock::KnockDown);
    const Result s = Evaluate(c, H(80.0f, 9.0f));     // 3240 J: 387, under the cap now
    CHECK(Near(s.damage, (3240.0f - 15.0f) * 0.12f));
}

static void a_big_drop_hits_harder_than_a_small_one()   // Jay 2026-12-17: "raise the impact cap so a big drop can kill"
{
    const Config c;
    Hit h; h.mass = 75.0f; h.player = true; h.fromAbove = true;   // crate_medi_b pushed off a ledge
    h.speed = std::sqrt(2.0f * 9.81f * 3.0f); const float d3 = Evaluate(c, h).damage;
    h.speed = std::sqrt(2.0f * 9.81f * 6.0f); const float d6 = Evaluate(c, h).damage;
    CHECK(d3 > 150.0f);                    // the old cap
    CHECK(d6 > 1.9f * d3 && d6 < c.cap);   // twice the height, about twice the damage
    h.part = Part::Head; CHECK(Near(Evaluate(c, h).damage, d6 * c.headMul, 0.5f));   // 6 m onto the head: 845, still under the cap
    Hit b; b.mass = 0.45f; b.player = true; b.speed = 12.0f;          // a bottle thrown hard stays a bottle
    CHECK(Evaluate(c, b).damage < 3.0f);
}

static void head_and_limb_multipliers()
{
    const Config c;
    const float torso = Evaluate(c, H(5.0f, 8.0f)).damage;
    CHECK(Near(Evaluate(c, H(5.0f, 8.0f, true, Part::Head)).damage, torso * c.headMul));
    CHECK(Near(Evaluate(c, H(5.0f, 8.0f, true, Part::Limb)).damage, torso * c.limbMul));
}

static void world_objects_need_more_than_player_ones()
{
    const Config c;
    CHECK(Evaluate(c, H(5.0f, 6.0f, true)).counts);    // player: 5.7 m/s, 0.1 kg
    CHECK(!Evaluate(c, H(5.0f, 6.0f, false)).counts);  // world: 7.1 m/s ...
    CHECK(!Evaluate(c, H(5.0f, 9.0f, false)).counts);  // ... and 10 kg
    CHECK(Evaluate(c, H(30.0f, 9.0f, false)).counts);  // a barrel falling on its own does
}

static void downed_target_is_not_knocked_again()
{
    const Config c;
    const Result r = Evaluate(c, H(80.0f, 9.0f, true, Part::Torso, true));
    CHECK(r.damage > 0.0f);
    CHECK(r.knock == Knock::None);
}

static void car_mass_is_capped()
{
    const Config c;
    CHECK(!Evaluate(c, H(1200.0f, 2.0f, false)).counts);   // a parked car nudged at 2 m/s: too slow
    CHECK(!Evaluate(c, H(1200.0f, 2.0f, true)).counts);    // even by the player: past the heavy limit (a vehicle)
    const Result r = Evaluate(c, H(1200.0f, 8.0f, false));
    CHECK(Near(r.energyJ, 0.5f * c.massCapKg * 64.0f, 0.1f));
}

static void heavy_bodies_hurt_slowly()   // Round C: a drum the player rolls hurts at walking pace
{
    const Config c;
    const Result r = Evaluate(c, H(200.0f, 2.0f, true));
    CHECK(r.counts);
    CHECK(r.knock == Knock::KnockDown);                     // 400 kg m/s
    CHECK(r.damage > 40.0f);                                // 400 J
    CHECK(!Evaluate(c, H(200.0f, 1.0f, true)).counts);      // under heavy_impact_min_mps
    CHECK(!Evaluate(c, H(200.0f, 2.0f, false)).counts);     // rolling on its own: PLANCK's world floor
    CHECK(!Evaluate(c, H(30.0f, 2.0f, true)).counts);       // a light body still needs a throw's speed
    CHECK(Near(MinSpeed(c, 200.0f, true), 1.2f, 1e-4f));
    CHECK(Near(MinSpeed(c, 11.0f, true), c.fallMinMps, 1e-4f));   // P1: 10 kg+ counts from a 0.8 m drop
    CHECK(Near(MinSpeed(c, 30.0f, true), c.throwHeavyMinMps, 1e-4f));   // P13: thrown, 12 kg+ from what one hand can give it
    CHECK(Near(MinSpeed(c, 30.0f, false), c.fallMinMps, 1e-4f));        // on its own: as before
    for (const float kg : { 16.0f, 23.5f }) {   // the two concrete blocks, one hand, flat ground
        Hit b; b.mass = kg; b.speed = 25.0f * 3.0f / (3.0f + kg); b.player = true;
        const Result br = Evaluate(c, b);
        CHECK(br.counts && br.damage > 5.0f && br.knock == Knock::Stagger);
    }
    CHECK(Near(MinSpeed(c, 2.0f, true), c.playerMinMps, 1e-4f));   // a light throw keeps PLANCK's floor
    CHECK(Near(MinSpeed(c, 2.0f, false), c.worldMinMps, 1e-4f));
    // PROPS' request: a 16 kg cinder block dropped 2 m (6.26 m/s, 313 J) counts whoever set it moving - a zombie knocking it counts too
    const Result cb = Evaluate(c, H(16.0f, 6.26f, false));
    CHECK(cb.counts && cb.energyJ > 300.0f);
    Hit head = H(16.0f, 6.26f, true);
    head.part = Part::Head;
    const Result hr = Evaluate(c, head);
    CHECK(hr.counts && hr.damage > 50.0f && hr.damage < 60.0f);   // (313 - 15) x 0.12 x 1.6 = 57: one weapon hit, NOT a kill (P2)
    CHECK(!Evaluate(c, H(16.0f, 3.5f, false)).counts);            // a 0.6 m drop: no
}

static void bad_input_is_refused()
{
    const Config c;
    CHECK(!Evaluate(c, H(0.0f, 10.0f)).counts);
    CHECK(!Evaluate(c, H(5.0f, NAN)).counts);
    CHECK(!Evaluate(c, H(-1.0f, 10.0f)).counts);
}

static void slam_detects_a_sudden_stop_only()
{
    const Config c;
    const float dt = 1.0f / 60.0f;
    CHECK(SlamSpeed(c, { 6, 0, 0 }, { 0.5f, 0, 0 }, dt) > 5.0f);     // into a wall
    CHECK(SlamSpeed(c, { 0, -7, 0 }, { 0, -0.3f, 0 }, dt) > 6.0f);   // onto the ground
    CHECK(SlamSpeed(c, { 2, 0, 0 }, { 0, 0, 0 }, dt) == 0.0f);       // too slow to begin with
    CHECK(SlamSpeed(c, { 6, 0, 0 }, { 6.1f, 0, 0 }, dt) == 0.0f);    // still moving
    CHECK(SlamSpeed(c, { 6, 0, 0 }, { 0, 0, 6 }, dt) == 0.0f);       // turned, did not slow
    CHECK(SlamSpeed(c, { 4, 0, 0 }, { 9, 0, 0 }, dt) == 0.0f);       // sped up
    CHECK(SlamSpeed(c, { 6, 0, 0 }, { 0, 0, 0 }, 0.0f) == 0.0f);     // no time step
}

static void segment_distances()
{
    float s = 0, t = 0;
    CHECK(Near(SegSeg({ 0, 0, 0 }, { 2, 0, 0 }, { 1, 1, -1 }, { 1, 1, 1 }, &s, &t), 1.0f));
    CHECK(Near(s, 0.5f));
    CHECK(Near(t, 0.5f));
    CHECK(Near(SegSeg({ 0, 0, 0 }, { 0, 0, 0 }, { 3, 4, 0 }, { 3, 4, 0 }, &s, &t), 5.0f));   // points
    CHECK(Near(SegSeg({ 0, 0, 0 }, { 1, 0, 0 }, { 3, 0, 0 }, { 5, 0, 0 }, &s, &t), 2.0f));   // collinear, apart
    CHECK(Near(SegSeg({ 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, &s, &t), 1.0f));   // parallel
}

static void bone_parts()
{
    CHECK(PartOfBone("head") == Part::Head);
    CHECK(PartOfBone("Neck1") == Part::Head);
    CHECK(PartOfBone("l_forearm") == Part::Limb);
    CHECK(PartOfBone("R_Calf") == Part::Limb);
    CHECK(PartOfBone("spine2") == Part::Torso);
    CHECK(PartOfBone("pelvis") == Part::Torso);
    CHECK(PartOfBone(nullptr) == Part::Torso);
    CHECK(PartOfBone("") == Part::Torso);
}

static void pair_cooldown()
{
    PairCooldown pc;
    CHECK(pc.Ready(1, 2, 0.0));
    pc.Mark(1, 2, 0.4);
    CHECK(!pc.Ready(1, 2, 0.1));
    CHECK(pc.Ready(2, 1, 0.1));   // ordered: object a hit target b
    CHECK(pc.Ready(1, 3, 0.1));
    CHECK(pc.Ready(1, 2, 0.5));
    for (uintptr_t i = 0; i < 200; ++i) { pc.Mark(100 + i, 7, 10.0 + i); }   // overflow reuses the oldest
    CHECK(!pc.Ready(299, 7, 100.0));
}

static void touches_linger()
{
    Touches t;
    t.Note(42, 1.0);
    CHECK(t.Recent(42, 5.9, 5.0));
    CHECK(!t.Recent(42, 6.1, 5.0));
    t.Note(42, 6.0);   // touched again: renewed
    CHECK(t.Recent(42, 10.0, 5.0));
    CHECK(!t.Recent(43, 10.0, 5.0));
    CHECK(!t.Recent(0, 10.0, 5.0));
    for (uintptr_t i = 0; i < 100; ++i) { t.Note(1000 + i, 20.0 + i); }
    CHECK(t.Recent(1099, 119.5, 5.0));
}

// P3 (test 32): a weight dropped ONTO a zombie counts by its energy, not by the throw floors
void drops_from_above_count_by_energy()
{
    const Config c;
    CHECK(FromAbove(c, { 0.3f, -3.0f, 0.2f }) && !FromAbove(c, { 3.0f, -1.0f, 0.0f }) && !FromAbove(c, { 0, 0, 0 }));
    Hit h;
    h.mass = 16.0f; h.speed = 3.1f; h.part = Part::Head; h.fromAbove = true;      // a cinder block dropped from hand height
    Result r = Evaluate(c, h);
    CHECK(r.counts && r.damage > 10.0f && r.damage < 15.0f);
    h.fromAbove = false;                                                         // the same speed sideways: a throw floor - nothing
    CHECK(!Evaluate(c, h).counts);
    h.mass = 3.1f; h.speed = 3.0f; h.fromAbove = true;                           // a carton: under the energy floor
    r = Evaluate(c, h);
    CHECK(!r.counts && r.damage == 0.0f);
    h.mass = 1.5f; h.speed = 6.0f;                                               // under dropMinKg, nobody's: still PLANCK's floors
    h.player = false;
    CHECK(!Evaluate(c, h).counts);
    h.mass = 8.0f; h.speed = 1.5f;                                               // a slow set-down: under the 2 m/s floor
    CHECK(!Evaluate(c, h).counts);
    CHECK(MinSpeed(c, 8.0f, false, true) == c.dropMinMps && MinSpeed(c, 8.0f, false) == c.worldMinMps);
}

// H2: a severed limb in the hand is a club - a real swing hurts and staggers, waving it about does nothing, and only the player's does
static void a_limb_is_a_club()
{
    // its real weights (limb_weights.inc): an arm takes a full swing, a leg any swing that counts at all, a hand or a wave of the arm nothing
    {
        const auto knock = [](float kg, float mps) { Hit x; x.mass = kg; x.speed = mps; x.player = x.club = true; return Evaluate(Config{}, x).knock; };
        CHECK(knock(1.8f, 8.5f) == Knock::Stagger && knock(1.8f, 6.0f) == Knock::None);
        CHECK(knock(6.4f, 6.0f) == Knock::Stagger && knock(4.5f, 6.0f) == Knock::Stagger && knock(6.4f, 5.0f) == Knock::None && knock(0.47f, 12.0f) == Knock::None);
    }
    const Config c;
    Hit h;
    h.mass = 3.0f;
    h.player = true;
    h.club = true;
    h.speed = 7.0f;
    Result r = Evaluate(c, h);
    CHECK(r.counts && r.damage > 0.0f && r.knock == Knock::Stagger);
    h.club = false;                       // the same blow by a 3 kg prop: as before, no stagger
    CHECK(Evaluate(c, h).knock == Knock::None);
    h.club = true;
    h.speed = 5.0f;
    CHECK(!Evaluate(c, h).counts);
    h.speed = 7.0f;
    h.targetDown = true;
    CHECK(Evaluate(c, h).knock == Knock::None);
    h.targetDown = false;
    h.player = false;
    CHECK(Evaluate(c, h).knock == Knock::None);
}

void environment_kills()
{
    CHECK(EnvKill(8.0f, 6.0f, false) == Env::HighDrop);      // a chair off three storeys
    CHECK(EnvKill(2.6f, 6.0f, false) == Env::None);          // the same chair off a shed
    CHECK(EnvKill(2.6f, 20.0f, false) == Env::HeavyDrop);    // a barrel off a one-storey roof
    CHECK(EnvKill(2.6f, 10.5f, false) == Env::HeavyDrop);    // a plastic one too
    CHECK(EnvKill(0.0f, 20.0f, false) == Env::None);         // the barrel thrown on flat ground
    CHECK(EnvKill(0.0f, 16.0f, true) == Env::Concrete);      // a concrete block on flat ground
    CHECK(EnvKill(0.0f, 2.0f, true) == Env::None);           // a chunk is an ordinary throw
    CHECK(EnvKill(9.0f, 0.3f, false) == Env::None);          // a can off a tower
    FallRef f;
    f.Step(10.0f, 0.0f, true, 0.02f);
    for (int i = 0; i < 20; ++i) { f.Step(10.0f + 0.1f * i, 4.0f, false, 0.02f); }   // thrown upward: the height it left the hand counts
    CHECK(f.Fall(2.0f) == 8.0f);
    for (int i = 0; i < 40; ++i) { f.Step(9.0f - 0.1f * i, -6.0f, false, 0.02f); }   // falling does not move it
    CHECK(f.Fall(2.0f) == 8.0f);
    f.Step(5.0f, -0.5f, false, 0.02f);                                               // one slowed update (the hit itself) does not either
    CHECK(f.Fall(2.0f) == 8.0f);
    for (int i = 0; i < 10; ++i) { f.Step(5.0f, 0.0f, false, 0.02f); }               // it came to rest on a ledge: that is the new start
    CHECK(f.Fall(2.0f) == 3.0f);
    CHECK(f.Fall(6.0f) == 0.0f);
}

void xray_of_a_prop()
{
    const char* why = "";
    XrayAsk a;
    a.players = true; a.kg = 2.3f;
    CHECK(XrayOf(a, &why) == XrayAs::Thrown);                 // a brick, thrown
    a.above = true; a.fallM = 1.0f;
    CHECK(XrayOf(a, &why) == XrayAs::Thrown);                 // thrown down from chest height
    a.fallM = 3.0f;
    CHECK(XrayOf(a, &why) == XrayAs::Fell);                   // off a roof
    a.above = false;
    CHECK(XrayOf(a, &why) == XrayAs::Thrown);                 // from a roof, but flat into it
    a.held = true;
    CHECK(XrayOf(a, &why) == XrayAs::Swung);
    a.held = false; a.blasted = true;
    CHECK(XrayOf(a, &why) == XrayAs::No);                     // the player touched it, then a blast took it
    a.blasted = false; a.players = false;
    CHECK(XrayOf(a, &why) == XrayAs::No);
    a.players = true; a.kg = 0.8f;
    CHECK(XrayOf(a, &why) == XrayAs::No);                     // a carton, from any height
    a.kg = NAN;
    CHECK(XrayOf(a, &why) == XrayAs::No);
    const float v = std::sqrt(2.0f * 9.81f * kXrayFallM);     // the floor is the slowest drop with a chance (xray_logic.h kDropChance.from)
    CHECK(v > 5.8f && v < 6.1f);
    Touches t;
    t.Note(7, 1.0);
    t.Forget(7);
    CHECK(!t.Recent(7, 1.0, 5.0));
}

int main()
{
    xray_of_a_prop();
    environment_kills();
    tossed_can_does_nothing();
    brick_throw_damages_and_staggers();
    heavy_slam_knocks_down_and_caps();
    a_big_drop_hits_harder_than_a_small_one();
    head_and_limb_multipliers();
    world_objects_need_more_than_player_ones();
    downed_target_is_not_knocked_again();
    car_mass_is_capped();
    heavy_bodies_hurt_slowly();
    bad_input_is_refused();
    slam_detects_a_sudden_stop_only();
    segment_distances();
    bone_parts();
    pair_cooldown();
    touches_linger();
    drops_from_above_count_by_energy();
    a_limb_is_a_club();
    std::printf("%s %d checks, %d failures\n", failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}
