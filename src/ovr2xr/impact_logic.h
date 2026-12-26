// Round A of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): the impact rules, pure (no engine, no Windows).
// World is Y-up, metres, kilograms, seconds. impact.cpp measures the bodies and delivers the result through the game's own hit.
//
// Design reference only (nothing copied): PLANCK / activeragdoll's published settings -
//   * objects the player held or threw count as the PLAYER'S for 5 s after the release (thrownObjectLingerTime = 5.0);
//   * a player-inflicted collision needs less speed / mass than the base game's (400 vs 500 units = 5.7 vs 7.1 m/s; 0.1 vs 10 kg);
//   * the same object does not hit the same target again within 0.4 s (thrownObjectIgnoreHitTime);
//   * an already ragdolled target is not shoved again at full strength (ragdolledHitImpulseMultiplier 0.3).
// The damage and knock tiers themselves are ours: kinetic energy above a floor for damage, momentum for the knock.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace dlvr {
namespace impact {

struct V3 { float x = 0, y = 0, z = 0; };
inline V3 Add(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 Mul(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Len(V3 a) { return std::sqrt(Dot(a, a)); }
inline bool Finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

enum class Part { Torso, Head, Limb };
enum class Knock { None, Stagger, KnockDown };

struct Config {
    float scale = 0.12f;            // impact_damage_scale - damage per joule above the floor
    float minJ = 15.0f;             // impact_min_j - the energy floor (a tossed can does nothing)
    // impact_cap - one impact's damage at most. 150 -> 1000 (Jay 2026-12-17: "raise the impact cap so a big drop can kill"): 150 was reached
    // from 1265 J, so a 75 kg crate hit as hard from 1.7 m as from a roof. Now a crate dropped 3 m (2200 J) does 263, from 6 m 528.
    float cap = 1000.0f;
    float playerMinMps = 5.7f;      // PLANCK's player-inflicted minimum (400 units)
    float playerMinKg = 0.1f;
    float worldMinMps = 7.1f;       // PLANCK's base-game minimum (500 units): a LIGHT thing moving on its own
    // P1 (PROPS' request, 2026-12-13): a body of worldMinKg+ hurts from fallMinMps whoever set it moving - a 16 kg cinder block dropped
    // 2 m lands at 6.3 m/s (313 J) and was refused under PLANCK's 7.1 m/s when nobody had touched it (a zombie knocking a sign over).
    float fallMinMps = 4.0f;        // a 0.8 m drop
    float worldMinKg = 10.0f;
    // P13: one hand throws a 16 kg concrete block at 3.9 m/s and a 23.5 kg one at 2.8 (propcat::ThrowSpeedCap): under fallMinMps they did nothing at all.
    // What the player throws of throwHeavyKg+ counts from throwHeavyMinMps; the energy floor still decides.
    float throwHeavyKg = 12.0f;
    float throwHeavyMinMps = 2.5f;
    float staggerMomentum = 40.0f;  // impact_stagger_momentum - kg m/s for the shove's stagger (5 kg at 8 m/s)
    float knockMomentum = 120.0f;   // impact_knock_momentum - kg m/s for the knock-down (20 kg at 6 m/s)
    float headMul = 1.6f;
    float limbMul = 0.7f;
    float massCapKg = 250.0f;       // a car-sized mass counts as this much (the cap stops it one-shotting anyway)
    float lingerS = 5.0f;           // PLANCK thrownObjectLingerTime
    float pairCooldownS = 0.4f;     // PLANCK thrownObjectIgnoreHitTime
    float slamDvMps = 3.0f;         // impact_slam_dv_mps - a body that loses this much speed in one step hit something
    // Round C: PLANCK's speed floors are for THROWN things. A heavy body (a rolling drum, a tipped tank) hurts at walking pace - from
    // heavyKg up its floor is heavyMinMps (a 200 kg drum at 1.2 m/s is 144 J, 240 kg m/s); the energy floor still applies. Only a body
    // the PLAYER set moving, and not past heavyMaxKg (a vehicle): what moves on its own keeps PLANCK's floors.
    float heavyKg = 40.0f;
    float heavyMaxKg = 600.0f;
    float heavyMinMps = 1.2f;       // heavy_impact_min_mps
    // P3 (test 32, "dropping a heavy prop on a zombie"): test 31 logged no prop hit at all - a box dropped from hand height lands at
    // ~3 m/s, under every THROW floor above. A body coming down ONTO the target (its velocity mostly downward) is a falling weight:
    // from dropMinKg it counts from dropMinMps (a 0.2 m drop) and the energy floor decides - a 3 kg carton at 3 m/s (13.5 J) does
    // nothing, a 16 kg block at 3.1 m/s (77 J) hurts.
    float dropMinMps = 2.0f;
    float dropMinKg = 2.0f;
    // H2: a severed limb in the hand (or thrown) is a club: 3 kg never reach the shove's 40 kg m/s, but a blow of this much staggers.
    // Judged again with the real weights (limb_weights.inc): a lower arm 1.8 kg needs 8.2 m/s at its fastest point = a full swing; an upper arm 2.4 kg
    // 7.0. A lower leg (4.5 kg) and a whole leg (6.4 kg) have it from playerMinMps on: slower than that no thrown or swung thing counts. A hand (0.5 kg,
    // 16 m/s) never does. 60 J stays.
    float clubStaggerJ = 60.0f;
    float dropDownShare = 0.7f;     // "from above": the downward share of the speed
};

// The speed under which a body of this mass does not count (PLANCK's floors; a heavy body's own).
inline float MinSpeed(const Config& c, float mass, bool player, bool fromAbove = false)
{
    if (fromAbove && mass >= c.dropMinKg) { return c.dropMinMps; }
    float base = player ? c.playerMinMps : c.worldMinMps;
    if (mass >= c.worldMinKg) { base = std::fmin(base, c.fallMinMps); }
    if (player && mass >= c.throwHeavyKg) { base = std::fmin(base, c.throwHeavyMinMps); }
    return player && mass >= c.heavyKg && mass <= c.heavyMaxKg ? std::fmin(base, c.heavyMinMps) : base;
}

struct Hit {
    float mass = 0.0f;       // kg of the moving thing (the projectile, or the slammed body's effective mass)
    float speed = 0.0f;      // m/s closing speed at the contact
    bool  player = false;    // held / thrown / shoved by the player within the linger
    Part  part = Part::Torso;
    bool  targetDown = false;   // already ragdolled / knocked down: no second knock
    bool  club = false;         // H2: a severed limb the player swings or throws
    bool  fromAbove = false;    // P3: coming down onto it (FromAbove)
};

// P3: the velocity comes down onto the target - its downward share at least dropDownShare.
inline bool FromAbove(const Config& c, V3 v)
{
    const float s = Len(v);
    return s > 1e-3f && -v.y >= c.dropDownShare * s;
}

struct Result {
    bool  counts = false;
    float energyJ = 0.0f;
    float momentum = 0.0f;
    float damage = 0.0f;
    Knock knock = Knock::None;
    const char* why = "";
};

inline float PartMul(const Config& c, Part p) { return p == Part::Head ? c.headMul : p == Part::Limb ? c.limbMul : 1.0f; }

inline Result Evaluate(const Config& c, const Hit& h)
{
    Result r;
    if (!(h.mass > 0.0f) || !(h.speed > 0.0f) || !std::isfinite(h.mass) || !std::isfinite(h.speed)) { r.why = "no mass / speed"; return r; }
    const float minMps = MinSpeed(c, h.mass, h.player, h.fromAbove);
    const float minKg = h.player ? c.playerMinKg : h.fromAbove ? c.dropMinKg : c.worldMinKg;
    if (h.speed < minMps) { r.why = "too slow"; return r; }
    if (h.mass < minKg) { r.why = "too light"; return r; }
    const float m = std::fmin(h.mass, c.massCapKg);
    r.energyJ = 0.5f * m * h.speed * h.speed;
    r.momentum = m * h.speed;
    const float raw = (r.energyJ - c.minJ) * c.scale * PartMul(c, h.part);
    r.damage = raw > 0.0f ? std::fmin(raw, c.cap) : 0.0f;
    if (!h.targetDown) {
        r.knock = r.momentum >= c.knockMomentum ? Knock::KnockDown : r.momentum >= c.staggerMomentum ? Knock::Stagger : Knock::None;
        if (h.club && h.player && r.knock == Knock::None && r.energyJ >= c.clubStaggerJ) { r.knock = Knock::Stagger; }
    }
    r.counts = r.damage > 0.0f || r.knock != Knock::None;
    r.why = r.counts ? "impact" : "under the energy floor";
    return r;
}

// A body that was moving and lost at least slamDvMps of speed in one step hit something: the speed it lost (0 = no slam).
// Gravity's own gain over dt is allowed for; speeding up or turning without slowing is not a slam.
inline float SlamSpeed(const Config& c, V3 prevVel, V3 vel, float dt)
{
    if (!Finite(prevVel) || !Finite(vel) || !(dt > 0.0f)) { return 0.0f; }
    const float before = Len(prevVel), after = Len(vel);
    if (before < c.slamDvMps) { return 0.0f; }
    const float lost = Len(Sub(prevVel, vel)) - 9.81f * dt;
    if (lost < c.slamDvMps || after > before - 0.5f * c.slamDvMps) { return 0.0f; }
    return lost;
}

// Closest distance between segments p0-p1 and q0-q1 (s / t: the parameters along each).
inline float SegSeg(V3 p0, V3 p1, V3 q0, V3 q1, float* sOut, float* tOut)
{
    const V3 d1 = Sub(p1, p0), d2 = Sub(q1, q0), r = Sub(p0, q0);
    const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= 1e-9f && e <= 1e-9f) {
        s = t = 0.0f;
    } else if (a <= 1e-9f) {
        t = std::fmin(std::fmax(f / e, 0.0f), 1.0f);
    } else {
        const float cc = Dot(d1, r);
        if (e <= 1e-9f) {
            s = std::fmin(std::fmax(-cc / a, 0.0f), 1.0f);
        } else {
            const float b = Dot(d1, d2), den = a * e - b * b;
            s = den > 1e-9f ? std::fmin(std::fmax((b * f - cc * e) / den, 0.0f), 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = std::fmin(std::fmax(-cc / a, 0.0f), 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = std::fmin(std::fmax((b - cc) / a, 0.0f), 1.0f); }
        }
    }
    if (sOut) { *sOut = s; }
    if (tOut) { *tOut = t; }
    return Len(Sub(Add(p0, Mul(d1, s)), Add(q0, Mul(d2, t))));
}

// The body part a bone name belongs to (the game's bone names: head / neck, l_/r_ arm / forearm / hand, thigh / calf / foot / leg).
inline Part PartOfBone(const char* name)
{
    if (!name || !*name) { return Part::Torso; }
    char low[64];
    size_t n = 0;
    for (; name[n] && n + 1 < sizeof(low); ++n) { const char ch = name[n]; low[n] = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + 32) : ch; }
    low[n] = 0;
    if (std::strstr(low, "head") || std::strstr(low, "neck") || std::strstr(low, "jaw")) { return Part::Head; }
    static const char* const kLimb[] = { "arm", "hand", "finger", "thigh", "calf", "leg", "foot", "toe", "knee", "elbow" };
    for (const char* k : kLimb) { if (std::strstr(low, k)) { return Part::Limb; } }
    return Part::Torso;
}

// The same object does not hit the same target twice within the cooldown. Fixed size; the oldest entry is reused.
struct PairCooldown {
    struct E { uintptr_t a = 0, b = 0; double until = 0.0; };
    E e[64];
    bool Ready(uintptr_t a, uintptr_t b, double now) const
    {
        for (const E& x : e) { if (x.a == a && x.b == b && now < x.until) { return false; } }
        return true;
    }
    void Mark(uintptr_t a, uintptr_t b, double until)
    {
        E* slot = &e[0];
        for (E& x : e) {
            if (x.a == a && x.b == b) { slot = &x; break; }
            if (x.until < slot->until) { slot = &x; }
        }
        slot->a = a; slot->b = b; slot->until = until;
    }
};

// What the player touched (held, threw, shoved, knocked) and when: its impacts count as the player's for the linger after.
struct Touches {
    struct E { uintptr_t obj = 0; double at = -1e9; };
    E e[48];
    void Note(uintptr_t obj, double now)
    {
        if (!obj) { return; }
        E* slot = &e[0];
        for (E& x : e) {
            if (x.obj == obj) { slot = &x; break; }
            if (x.at < slot->at) { slot = &x; }
        }
        slot->obj = obj; slot->at = now;
    }
    void Forget(uintptr_t obj) { for (E& x : e) { if (x.obj == obj) { x = E{}; } } }
    bool Recent(uintptr_t obj, double now, double linger) const
    {
        if (!obj) { return false; }
        for (const E& x : e) { if (x.obj == obj && now - x.at <= linger) { return true; } }
        return false;
    }
};

// XP2 (Jay 2026-12-20): which prop hits count as an ENVIRONMENT KILL when the enemy dies of them. "Yes for drops, no for ordinary throws. Same for small
// ledges but with heavier objects, like a barrel from a single story roof, or a concrete block thrown from flat ground."
enum class Env { None, HighDrop, HeavyDrop, Concrete };
constexpr float kEnvHighM = 5.0f, kEnvHighKg = 1.5f;     // two storeys and up: anything that does damage
constexpr float kEnvStoreyM = 2.0f, kEnvStoreyKg = 10.0f; // a one-storey roof (release about 4.2 m up, a head at 1.6): a barrel (10.5-22 kg), a crate
constexpr float kEnvConcreteKg = 12.0f;                  // a cored block is 16 kg; a chunk the size of a fist is an ordinary throw
inline Env EnvKill(float fallM, float kg, bool concrete)
{
    if (fallM >= kEnvHighM && kg >= kEnvHighKg) { return Env::HighDrop; }
    if (fallM >= kEnvStoreyM && kg >= kEnvStoreyKg) { return Env::HeavyDrop; }
    return concrete && kg >= kEnvConcreteKg ? Env::Concrete : Env::None;
}
inline const char* EnvName(Env e) { return e == Env::HighDrop ? "a high drop" : e == Env::HeavyDrop ? "a heavy drop" : e == Env::Concrete ? "a concrete block" : "an ordinary throw"; }

// The height a player's prop fell from: where it LEFT THE HAND, never its highest point (a lob on flat ground is a throw, not a drop).
// Not held, it only goes down: where the prop rests or rolls for 0.1 s (a landing, a lower ledge) is its new start.
struct FallRef {
    float y = 0.0f, calmS = 0.0f;
    bool  ok = false;
    void Step(float posY, float velY, bool held, float dt)
    {
        if (held || !ok) { y = posY; calmS = 0.0f; ok = true; return; }
        calmS = velY > -1.5f ? calmS + dt : 0.0f;
        if (calmS >= 0.1f && posY < y) { y = posY; }
    }
    float Fall(float contactY) const { return ok && y > contactY ? y - contactY : 0.0f; }
};

// PX1 (Jay 2026-12-25): which x-ray a prop's hit may ask for ("the xray slow motion chance to props that we pick up and throw or use as weapons. If I drop
// a crate, a brick, or concrete block, a barrel off a building"). The chance and the slow motion are xray_logic.h's.
constexpr float kXrayMinKg = 1.5f;    // the real weight: a brick is 2.3 kg; paper, cartons, cans and bottles crack no bones
constexpr float kXrayFallM = 1.8f;    // a fall of this gives 6 m/s, the slowest drop that has a chance
enum class XrayAs { No, Thrown, Swung, Fell };
struct XrayAsk { bool players = false, blasted = false, held = false, above = false; float fallM = 0.0f, kg = 0.0f; };   // blasted: an explosion or a zombie moved it last
inline XrayAs XrayOf(const XrayAsk& a, const char** why)
{
    if (!(a.kg >= kXrayMinKg)) { *why = "too light for bones"; return XrayAs::No; }
    if (a.held) { return XrayAs::Swung; }
    if (!a.players) { *why = "not the player's"; return XrayAs::No; }
    if (a.blasted) { *why = "a blast or a zombie moved it"; return XrayAs::No; }
    return a.above && a.fallM >= kXrayFallM ? XrayAs::Fell : XrayAs::Thrown;
}

inline const char* KnockName(Knock k) { return k == Knock::KnockDown ? "KNOCK-DOWN" : k == Knock::Stagger ? "stagger" : "none"; }
inline const char* PartName(Part p) { return p == Part::Head ? "head" : p == Part::Limb ? "limb" : "torso"; }

}  // namespace impact
}  // namespace dlvr
