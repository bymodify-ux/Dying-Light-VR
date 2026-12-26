// bodycombat.cpp - Round B of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): the body as a weapon.
//
// THE LIMBS (game world, this update's arm solve): each EMPTY arm's forearm (elbow -> wrist, RigArmAnchorRead) and hand (wrist -> the
// real fingertip, HandCollisionArmTip); with foot-role trackers (controllers.cpp, XR_HTCX_vive_tracker_interaction) each shin (the
// tracker up 0.40 m) and foot (a ball at the tracker) - mapped by the SAME tracking -> world map the hands use (RigTrackingFrameRead).
// A hand holding a weapon is the weapon's (the game's swing); a hand gripping / holding an enemy is the grip's.
// THE BODIES: every enemy the hand collision tracks (handcoll.cpp - since Round B also the HEAVY ones it does not let the player
// grapple), its 14 bones posed this update.
// A STRIKE: the first update a limb meets an enemy's bone (an edge per limb x enemy, 0.35 s apart) moving at least strike_min_mps into
// it, or a sweep through its calf. bodycombat_logic.h ClassifyStrike picks the game's reaction by the bone; the damage is the impact
// core's (impact_logic.h Evaluate: the limb's mass at its speed, head x1.6, limbs x0.7) through PushGrabImpactHit. A sweep / a full
// kick knocks it down (PushGrabKnockDown - the enemy's own PUSH influence decides) and, when its ragdoll comes up, carries the ragdoll
// along the limb's motion (PushGrabRagdollVel). Nothing is sent while the player is in a zombie's grab (the escape is the grip's).
//
// [DEP: body_combat] required-for=Round B strikes  tree=INERT at body_combat=0 (BodyCombatTick returns at its first test)
#include "bodycombat.h"
#include "bodycombat_logic.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"     // BodyGrabHandActive
#include "heavyprop.h"    // HeavyPropHandActive
#include "handpass.h"     // HandPassHandOn
#include "gravglove.h"    // GravGloveHandOn
#include "regrip.h"       // RegripHandBusy
#include "physworld.h"    // PhysWorldHolding
#include "boneblend.h"    // RigArmAnchorRead, RigTrackingFrameRead
#include "breakout.h"     // BreakoutPlayerGrabbed
#include "climbing.h"     // ClimbOwnsArms
#include "lidhand.h"      // LidHandCarrying
#include "offhand.h"      // OffHandGripping
#include "reload.h"       // the reload's hand
#include "throwable.h"    // ThrowableBusy
#include "twohand.h"      // TwoHandGripping
#include "vest.h"         // VestHandBusy
#include "weaponbody.h"   // WeaponBodyContact
#include "physdmg.h"      // PhysicalDamage
#include "holster_logic.h"   // kGripThreshold
#include "controllers.h"  // GetFootTrackerPose, PulseController
#include "fistswap.h"     // FistSwapHandEmpty
#include "handcoll.h"     // HandCollisionEnemyBodies / ArmTip / AiState / Player / BoneName
#include "impact.h"       // ImpactDamage + its settings, ImpactNoteTouch
#include "pushgrab.h"     // PushGrabImpactHit / Shove / KnockDown / RagdollVel / HandActive
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool  BodyCombat = true;
float StrikeMinMps = 2.5f;
float SweepMps = 2.5f;
float HeavyStrikeMul = 1.8f;

namespace {

using impact::V3;
namespace bc = ::dlvr::bodycombat;

constexpr int kSlots = 8;   // 0 R forearm, 1 R hand, 2 L forearm, 3 L hand, 4 R shin, 5 R foot, 6 L shin, 7 L foot
constexpr int kMaxEnemies = 8;
constexpr double kPairCoolS = 0.35;

struct Seg { V3 a, b; float r = 0.0f; bc::Limb limb = bc::Limb::Hand; int side = 0; bool ok = false; };
struct Hist { V3 a, b; double t = 0.0; bool ok = false; void* in[kMaxEnemies] = {}; int nin = 0; };
Hist g_h[kSlots];
impact::PairCooldown g_cool;
struct Pending { void* ai = nullptr; int id = 0; V3 vel; double until = 0.0; };
Pending g_pend[4];
unsigned g_lines = 0;
unsigned long g_strikes = 0, g_sweeps = 0;
bool g_said = false, g_feetSaid = false;

double NowS()
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
}
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }

bc::StrikeConfig Cfg()
{
    bc::StrikeConfig c;
    c.minMps = StrikeMinMps;
    c.sweepMps = SweepMps;
    c.heavyMul = HeavyStrikeMul;
    return c;
}
impact::Config ImpactCfg()
{
    impact::Config c;
    c.scale = ImpactDamageScale;
    c.minJ = ImpactMinJ;
    c.cap = ImpactCap;
    return c;
}

// The limbs this update. Arms: empty and not gripping / holding a body. Feet: a tracker on that foot role.
int Limbs(uintptr_t player, Seg out[kSlots])
{
    for (int i = 0; i < kSlots; ++i) { out[i] = Seg{}; }
    for (int s = 0; s < 2; ++s) {   // 0 = right
        // (Round C polish: a hand holding a prop - light or heavy - is not a fist)
        if (!FistState(player, s)) { continue; }
        float elbow[3], fore[9], wrist[3], hand[9], tip[3];
        if (!RigArmAnchorRead(s, elbow, fore, wrist, hand, nullptr)) { continue; }
        out[2 * s] = { ToV(elbow), ToV(wrist), 0.045f, bc::Limb::Forearm, s, true };
        // F1: the hand itself, closed or open, is WEAPONS' now (weaponbody.cpp): one punch is one hit, the game's own; an open hand slaps.
        // Here it struck a second time (test 45: 65 ms before the game's fist hit).
        if (!(WeaponBodyContact && PhysicalDamage) && HandCollisionArmTip(s, tip)) { out[2 * s + 1] = { ToV(wrist), ToV(tip), 0.05f, bc::Limb::Hand, s, true }; }
    }
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    if (!RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr)) { return kSlots; }
    for (int f = 0; f < 2; ++f) {   // 0 = right
        XrPosef p{};
        if (!GetFootTrackerPose(f, p)) { continue; }
        const V3 w = bc::TrackingToWorld(ToV(anchor), cby, sby, ToV(head), { p.position.x, p.position.y, p.position.z });
        if (!g_feetSaid) {
            g_feetSaid = true;
            LOG("[BODY] foot trackers in use (logged once) - kicks and sweeps with the real legs; %s foot at (%.2f %.2f %.2f) world",
                f ? "LEFT" : "RIGHT", w.x, w.y, w.z);
        }
        out[4 + 2 * f] = { w, { w.x, w.y + 0.40f, w.z }, 0.06f, bc::Limb::Shin, f, true };
        out[5 + 2 * f] = { { w.x, w.y - 0.03f, w.z }, { w.x, w.y - 0.03f, w.z }, 0.09f, bc::Limb::Foot, f, true };
    }
    return kSlots;
}

void Pulse(const Seg& s, float speed)
{
    if (bc::IsLeg(s.limb)) { return; }
    const float amp = std::fmin(1.0f, 0.3f + 0.08f * speed);
    PulseController(s.side == 0 ? kRightHand : kLeftHand, amp, 45);
}

void QueueRagdollVel(void* ai, int id, V3 vel, double now)
{
    Pending* slot = &g_pend[0];
    for (Pending& p : g_pend) { if (!p.ai || p.until < slot->until) { slot = &p; if (!p.ai) { break; } } }
    *slot = { ai, id, vel, now + 0.8 };
}

void PendingTick(void* player, double now)
{
    for (Pending& p : g_pend) {
        if (!p.ai) { continue; }
        if (now > p.until) { p = Pending{}; continue; }
        if (HandCollisionAiState(p.ai, p.id, player) == 1) {
            const float v[3] = { p.vel.x, p.vel.y, p.vel.z };
            const bool ok = PushGrabRagdollVel(p.ai, v);
            if (g_lines < 200) {
                ++g_lines;
                LOG("[BODY] enemy %p went down - its ragdoll carried along the blow at (%.1f %.1f %.1f) m/s: %s", p.ai, p.vel.x, p.vel.y,
                    p.vel.z, ok ? "sent" : "FAULTED");
            }
            p = Pending{};
        }
    }
}

void Strike(void* player, const Seg& L, V3 v, const EnemyBody& e, int k, V3 cp, V3 sp, double now)
{
    // outward normal (the bone -> the limb); the limb's speed into the bone; its horizontal speed
    V3 n = impact::Sub(cp, sp);
    const float nl = impact::Len(n);
    n = nl > 1e-4f ? impact::Mul(n, 1.0f / nl) : V3{ 0, 0, 0 };
    const float into = nl > 1e-4f ? -impact::Dot(v, n) : impact::Len(v);
    const float horiz = std::sqrt(v.x * v.x + v.z * v.z);
    // the enemy's feet: the lowest point of its calves (else of any bone)
    float feetY = 1e9f;
    for (int j = 0; j < e.n; ++j) {
        if (e.bone[j] == 12 || e.bone[j] == 13) { feetY = std::fmin(feetY, std::fmin(e.a[j][1], e.b[j][1]) - e.r[j]); }
    }
    if (feetY > 1e8f) { for (int j = 0; j < e.n; ++j) { feetY = std::fmin(feetY, std::fmin(e.a[j][1], e.b[j][1]) - e.r[j]); } }
    bc::StrikeIn in;
    in.limb = L.limb;
    in.region = bc::RegionOfBone(e.bone[k]);
    in.approachMps = into;
    in.horizMps = horiz;
    in.heightM = cp.y - feetY;
    in.heavy = e.heavy;
    const bc::StrikeConfig cfg = Cfg();
    const bc::StrikeOut o = bc::ClassifyStrike(cfg, in);
    impact::Hit h;
    h.mass = o.massKg;
    h.speed = o.speed;
    h.player = true;
    h.part = bc::PartOfRegion(in.region);
    const impact::Result r = ImpactDamage ? impact::Evaluate(bc::StrikeImpactConfig(ImpactCfg(), cfg, e.heavy), h) : impact::Result{};
    if (o.reaction == bc::Reaction::None && r.damage <= 0.0f) { return; }
    // the blow's direction: the limb's horizontal motion (else into the bone)
    V3 dir = horiz > 0.3f ? V3{ v.x / horiz, 0.0f, v.z / horiz } : impact::Mul(n, -1.0f);
    const float origin[3] = { cp.x - dir.x * 10.0f, cp.y - dir.y * 10.0f, cp.z - dir.z * 10.0f };
    const char* whyHit = "-";
    const char* whyReact = "-";
    bool hitOk = false, reactOk = false;
    if (r.damage > 0.0f) { hitOk = PushGrabImpactHit(e.ai, player, r.damage, origin, &whyHit); }
    switch (o.reaction) {
    case bc::Reaction::Flinch:
    case bc::Reaction::Deflect:
        reactOk = PushGrabShove(e.ai, player, origin, false, &whyReact);
        break;
    case bc::Reaction::Stagger:
        reactOk = PushGrabShove(e.ai, player, origin, true, &whyReact);
        break;
    case bc::Reaction::Sweep:
    case bc::Reaction::KnockDown:
        PushGrabShove(e.ai, player, origin, true, &whyReact);   // the body bump first (the direction), then the fall
        reactOk = PushGrabKnockDown(e.ai, player, &whyReact);
        if (reactOk) {
            ++g_sweeps;
            const float k2 = o.reaction == bc::Reaction::Sweep ? 0.6f : 0.5f;
            QueueRagdollVel(e.ai, e.id, { v.x * k2, std::fmax(0.0f, v.y) * k2, v.z * k2 }, now);
        }
        break;
    default:
        break;
    }
    ImpactNoteTouch(e.ai);
    ++g_strikes;
    Pulse(L, o.speed);
    if (g_lines < 200) {
        ++g_lines;
        LOG("[BODY] %s %s -> enemy %p%s %s (%s) | into %.1f m/s, across %.1f m/s, %.2f m over its feet | %s: %s (%s) | %.0f J -> damage "
            "%.1f (%s) | #%lu strikes, #%lu down", L.side ? "LEFT" : "RIGHT", bc::LimbName(L.limb), e.ai, e.heavy ? " HEAVY" : "",
            HandCollisionBoneName(e.bone[k]), bc::RegionName(in.region), into, horiz, in.heightM, bc::ReactionName(o.reaction), o.why,
            o.reaction == bc::Reaction::None ? "-" : reactOk ? "sent" : whyReact, r.energyJ, r.damage, r.damage > 0.0f ? (hitOk ? "sent" : whyHit) : "-",
            g_strikes, g_sweeps);
    }
}

}  // namespace

int FistState(uintptr_t player, int hand) { return GravGloveHandOn(hand) ? 0 : HandFree(player, hand); }
int HandFree(uintptr_t player, int hand)
{
    if (!player || hand < 0 || hand > 1 || !FistSwapHandEmpty(player, hand) || FistSwapHoldsCharge(hand)) { return 0; }
    if (PushGrabHandActive(1 - hand) || BodyGrabHandActive(1 - hand) || PhysWorldHolding(hand) || HeavyPropHandActive(hand) || RegripHandBusy(hand) ||
        VestHandBusy(hand) || LidHandCarrying(hand)) { return 0; }
    if (TwoHandGripping() && TwoHandSupportArm() == hand) { return 0; }                       // on the other hand's weapon
    if (HandPassHandOn(hand)) { return 0; }                                                   // M3 / M4: on the other hand's weapon, or taking one
    if (hand == 0 && OffHandGripping()) { return 0; }                                         // on the left hand's two-hander
    if (ThrowableBusy() && (VestLeftThrowActive() ? 1 : 0) == hand) { return 0; }             // a throwable is in it
    float rel[12], at[12];
    if ((ReloadHandRight() ? 0 : 1) == hand && (ReloadLockOn() || ReloadMagInHand(rel, at))) { return 0; }   // at the gun's bolt, or a magazine in it
    if (ClimbOwnsArms() || BreakoutPlayerGrabbed()) { return 0; }
    float sq = 0.0f;
    return GetControllerSqueeze(hand ? kLeftHand : kRightHand, sq) && sq >= holster::kGripThreshold ? 2 : 1;
}

void BodyCombatTick()
{
    if (!BodyCombat) {
        for (Hist& h : g_h) { h = Hist{}; }
        return;
    }
    void* player = HandCollisionPlayer();
    if (!player) { return; }
    if (!g_said) {
        g_said = true;
        LOG("[BODY] body combat ON (logged once) - strikes from %.1f m/s, sweeps from %.1f m/s across a calf, heavy x%.1f; foot trackers %s",
            StrikeMinMps, SweepMps, HeavyStrikeMul, FootTrackers ? "read when present" : "off");
    }
    const double now = NowS();
    PendingTick(player, now);
    const bool grabbed = BreakoutPlayerGrabbed();
    Seg L[kSlots];
    Limbs(reinterpret_cast<uintptr_t>(player), L);
    EnemyBody bodies[kMaxEnemies];
    const int nb = grabbed ? 0 : HandCollisionEnemyBodies(bodies, kMaxEnemies);
    for (int s = 0; s < kSlots; ++s) {
        Hist& h = g_h[s];
        if (!L[s].ok) { h = Hist{}; continue; }
        const double dt = now - h.t;
        const bool fresh = h.ok && dt > 1e-4 && dt < 0.1;
        V3 va = { 0, 0, 0 }, vb = { 0, 0, 0 };
        if (fresh) {
            va = impact::Mul(impact::Sub(L[s].a, h.a), static_cast<float>(1.0 / dt));
            vb = impact::Mul(impact::Sub(L[s].b, h.b), static_cast<float>(1.0 / dt));
        }
        void* inNow[kMaxEnemies] = {};
        int nin = 0;
        for (int i = 0; i < nb; ++i) {
            const EnemyBody& e = bodies[i];
            float best = 1e9f, bs = 0.0f, bt = 0.0f;
            int bk = -1;
            for (int k = 0; k < e.n; ++k) {
                float ss = 0.0f, tt = 0.0f;
                const float d = impact::SegSeg(L[s].a, L[s].b, ToV(e.a[k]), ToV(e.b[k]), &ss, &tt);
                const float gap = d - e.r[k] - L[s].r;
                if (gap < best) { best = gap; bk = k; bs = ss; bt = tt; }
            }
            if (bk < 0 || best > 0.0f) { continue; }
            if (nin < kMaxEnemies) { inNow[nin++] = e.ai; }
            bool was = false;
            for (int j = 0; j < h.nin; ++j) { was = was || h.in[j] == e.ai; }
            if (was || !fresh) { continue; }   // only the first update of a contact strikes
            const uintptr_t key = reinterpret_cast<uintptr_t>(e.ai);
            if (!g_cool.Ready(key, static_cast<uintptr_t>(s + 1), now)) { continue; }
            g_cool.Mark(key, static_cast<uintptr_t>(s + 1), now + kPairCoolS);
            const V3 v = impact::Add(va, impact::Mul(impact::Sub(vb, va), bs));
            const V3 cp = impact::Add(L[s].a, impact::Mul(impact::Sub(L[s].b, L[s].a), bs));
            const V3 sa = ToV(e.a[bk]), sb = ToV(e.b[bk]);
            const V3 sp = impact::Add(sa, impact::Mul(impact::Sub(sb, sa), bt));
            Strike(player, L[s], v, e, bk, cp, sp, now);
        }
        h.a = L[s].a;
        h.b = L[s].b;
        h.t = now;
        h.ok = true;
        h.nin = nin;
        for (int j = 0; j < nin; ++j) { h.in[j] = inNow[j]; }
    }
}

}  // namespace dlvr
