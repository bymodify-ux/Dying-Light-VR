// barpull.cpp - R4 (barpull.h). The order is the one that cannot lose anything: the game makes the weapon first (the armory's own spawn, armory.cpp
// ArmoryGive: the game's item calls, single player only), and only when it exists does the placed rebar leave the barrel. The placed rebar is not
// destroyed (the game would show the static mesh again where the level put it) but taken off its prop and put far under the level (RebarTakeOut).
#include "barpull.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "armory.h"
#include "bodygrab.h"
#include "boneblend.h"         // RigGripWorldRead
#include "climbing.h"          // ClimbOwnsArms
#include "controllers.h"
#include "fistswap.h"          // FistSwapHandEmpty
#include "heavyprop.h"
#include "impact.h"
#include "impale.h"
#include "impale_logic.h"
#include "lidhand.h"           // LidHandCarrying
#include "physrebar.h"
#include "physworld.h"         // PhysWorldHolding
#include "propguard.h"
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "proppush_logic.h"
#include "pushgrab.h"
#include "regrip.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using hold::V3;
using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len; using heavy::Norm;

constexpr const char* kItem = "melee_rebarcgen";   // the bare bar (wn_rebar_c)
constexpr int kMaxBars = 22;                       // a barrel has up to two bundles of eleven

V3 ToV(const float* p) { return { p[0], p[1], p[2] }; }
void FromV(V3 v, float* o) { o[0] = v.x; o[1] = v.y; o[2] = v.z; }
unsigned g_lines = 0;
bool Say() { return g_lines < 150 && ++g_lines; }

// pad thread <-> game thread
volatile LONG g_near[2] = { 0, 0 }, g_claim[2] = { 0, 0 };
volatile LONG64 g_nearMs[2] = { 0, 0 };

struct Grip { bool on = false; void* spike = nullptr; int id = -1, row = -1; float u = 0.0f; float s = 0.0f; ULONGLONG buzz = 0; };
Grip g_g[2];
struct Cand { void* spike = nullptr; int id = -1, row = -1; float u = 0.0f; };
Cand g_cand[2];
impale::Pull g_pull;
ULONGLONG g_retry = 0;

SRWLOCK g_pinLock = SRWLOCK_INIT;
struct Pin { bool on = false; float p[3] = {}, r[9] = {}; ULONGLONG ms = 0; };
Pin g_pin[2];
void SetPin(int h, bool on, const float* p = nullptr, const float* r = nullptr)
{
    AcquireSRWLockExclusive(&g_pinLock);
    g_pin[h].on = on;
    if (on) {
        std::memcpy(g_pin[h].p, p, sizeof(g_pin[h].p));
        std::memcpy(g_pin[h].r, r, sizeof(g_pin[h].r));
        g_pin[h].ms = GetTickCount64();
    }
    ReleaseSRWLockExclusive(&g_pinLock);
}
void End(int h, const char* why)
{
    if (g_g[h].on && Say()) { LOG("[REBAR-PULL] %s hand let go of the bar - %s", h ? "LEFT" : "RIGHT", why); }
    g_g[h] = Grip{};
    InterlockedExchange(&g_claim[h], 0);
    SetPin(h, false);
}
bool Free(uintptr_t player, int h)
{
    return FistSwapHandEmpty(player, h) && !ClimbOwnsArms() && !BodyGrabHandActive(1 - h) && !PushGrabHandActive(1 - h) && !LidHandCarrying(h) && !PhysWorldHolding(h) &&
           !HeavyPropHandActive(h) && !RegripHandBusy(h);
}
// Does this rebar stand in a prop (a barrel, a tyre)? The one that carries it, or any whose box it is in.
bool InProp(const BarNow& b)
{
    if (RebarCarrierOf(b.spike, nullptr)) { return true; }
    float W[12];
    if (!LidObjWorld(b.spike, W)) { return false; }
    const SpikeRef s = { b.spike, b.id, "Spikes", { W[3], W[7], W[11] } };
    return PropSpikeShared(s, nullptr);
}
V3 Point(const BarNow& b, float u) { return Sub(ToV(b.tip), Mul(ToV(b.axis), b.freeM * (1.0f - u))); }   // 0 at the barrel's skin, 1 at the tip

}  // namespace

bool BarPullHandActive(int hand) { return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_claim[hand], 0, 0) != 0; }
bool BarPullNear(int hand)
{
    return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_near[hand], 0, 0) != 0 &&
           GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_nearMs[hand], 0, 0)) < 250;
}
bool BarPullPoll(int hand, bool press, bool down)
{
    if (hand < 0 || hand > 1) { return false; }
    if (InterlockedCompareExchange(&g_claim[hand], 0, 0)) {
        if (!down) { InterlockedExchange(&g_claim[hand], 0); return false; }
        return true;
    }
    if (!press || !BarPullNear(hand)) { return false; }
    InterlockedExchange(&g_claim[hand], 1);
    return true;
}
bool BarPullPin(int hand, float pos[3], float rot[9])
{
    if (hand < 0 || hand > 1) { return false; }
    AcquireSRWLockShared(&g_pinLock);
    const Pin p = g_pin[hand];
    ReleaseSRWLockShared(&g_pinLock);
    if (!p.on || GetTickCount64() - p.ms > 150) { return false; }
    std::memcpy(pos, p.p, sizeof(p.p));
    std::memcpy(rot, p.r, sizeof(p.r));
    return true;
}

void BarPullTick(uintptr_t player)
{
    static ULONGLONG s_was = 0;
    const ULONGLONG now = GetTickCount64();
    const float dt = s_was ? std::fmin(0.05f, (now - s_was) / 1000.0f) : 0.0f;
    s_was = now;
    if (!RebarPull || !player) {
        for (int h = 0; h < 2; ++h) { if (g_g[h].on || g_claim[h]) { End(h, "rebar_pull is off"); } InterlockedExchange(&g_near[h], 0); }
        return;
    }
    float palm[2][3], rot[2][9], s[2] = { 0.0f, 0.0f };
    bool grips[2] = { false, false };
    static BarNow s_bar[2][kMaxBars];
    for (int h = 0; h < 2; ++h) {
        Grip& g = g_g[h];
        const bool hand = RigGripWorldRead(h, palm[h], rot[h], nullptr);
        const bool claimed = InterlockedCompareExchange(&g_claim[h], 0, 0) != 0;
        if (g.on && !claimed) { End(h, "the grip opened"); }
        const bool may = hand && (g.on || claimed || Free(player, h));   // (claimed: it was free when the bar took the squeeze)
        const int n = may ? ImpaleBarsNear(palm[h], 1.2f, s_bar[h], kMaxBars) : 0;
        if (!g.on) {   // the bar under the palm
            float best = impale::kBarGripM;
            Cand c;
            int bi = -1;
            for (int i = 0; i < n; ++i) {
                const V3 a = Point(s_bar[h][i], 0.0f), b = ToV(s_bar[h][i].tip), p = ToV(palm[h]);
                const float u = impale::Along(a, b, p), d = Len(Sub(Add(a, Mul(Sub(b, a), u)), p));
                if (d < best) { best = d; bi = i; c = { s_bar[h][i].spike, s_bar[h][i].id, s_bar[h][i].row, u }; }
            }
            if (bi >= 0 && (!g_cand[h].spike || g_cand[h].spike != c.spike) && !InProp(s_bar[h][bi])) { c = Cand{}; }
            g_cand[h] = c;
            InterlockedExchange(&g_near[h], c.spike ? 1 : 0);
            if (c.spike) { InterlockedExchange64(&g_nearMs[h], static_cast<LONG64>(now)); }
            if (claimed && !c.spike) { End(h, "no bar there"); continue; }
            if (!claimed) { continue; }
            g = Grip{};
            g.on = true;
            g.spike = c.spike;
            g.id = c.id;
            g.row = c.row;
            g.u = c.u;
            if (Say()) { LOG("[REBAR-PULL] %s hand holds bar %d of rebar %p, %.0f cm from the point", h ? "LEFT" : "RIGHT", g.row + 1, g.spike, (1.0f - g.u) * 100.0f * s_bar[h][bi].freeM); }
            PulseController(h ? kLeftHand : kRightHand, 0.5f, 25);
        }
        const BarNow* b = nullptr;
        for (int i = 0; i < n; ++i) { if (s_bar[h][i].spike == g.spike && s_bar[h][i].row == g.row) { b = &s_bar[h][i]; } }
        if (!b || !BodyGrabObjectAlive(g.spike, g.id)) { End(h, hand ? "the bar is gone" : "the hand cannot be read"); continue; }
        const V3 at = Point(*b, g.u), d = Sub(ToV(palm[h]), at);
        if (Len(d) > impale::kBarLoseM) { End(h, "it slipped out of the hand"); PulseController(h ? kLeftHand : kRightHand, 0.9f, 30); continue; }
        float a3[3];
        FromV(at, a3);
        SetPin(h, true, a3, rot[h]);
        grips[h] = true;
        s[h] = g.s = Dot(d, ToV(b->axis));
        // the prop feels the hand: a loose barrel comes along, one that stands fast gives the hands something to pull against
        if (void* on = RebarCarrierOf(g.spike, nullptr)) {
            float v[3], w[3], com[3], kg = 0.0f;
            int bi = -1;
            if (HeavyPropBodyMotion(on, 0, a3, v, w) && BodyGrabBodyNear(on, a3, &bi, com, &kg) == 1) {
                const float pull = HeavyHandForceN * std::fmin(1.0f, Len(d) / impale::kHandStretchM);
                const V3 f = Sub(Mul(Norm(d), pull), Mul(ToV(v), 4.0f * kg));
                float fs[3];
                FromV(Mul(f, push::Steady(1.0f, dt)), fs);
                BodyGrabPushBody(on, 0, a3, fs);
                PropGuardWrote(on, propguard::kGrip);
                ImpactNoteTouch(on);
            }
        }
    }
    const bool both = grips[0] && grips[1] && g_g[0].spike == g_g[1].spike;
    const float forceN = impale::PullForceN(s, grips, HeavyHandForceN);
    const bool out = impale::PullStep(g_pull, forceN, both, dt);
    for (int h = 0; h < 2; ++h) {
        if (grips[h] && s[h] > 0.02f && now - g_g[h].buzz >= 90) {
            g_g[h].buzz = now;
            PulseController(h ? kLeftHand : kRightHand, std::fmin(1.0f, 0.1f + 0.5f * forceN / impale::kOutN + 0.4f * g_pull.u), 30);
        }
    }
    static ULONGLONG s_line = 0;
    if (forceN > 100.0f && now - s_line >= 1000 && Say()) {
        s_line = now;
        LOG("[REBAR-PULL] %.0f N along the bar with %s, it needs %.0f with both: %.0f%% out", forceN, both ? "both hands" : "one hand", impale::kOutN, g_pull.u * 100.0f);
    }
    if (!out || now < g_retry) { return; }
    g_pull = impale::Pull{};
    void* spike = g_g[0].spike;
    const int id = g_g[0].id;
    const int side = FistSwapHandEmpty(player, 0) ? 0 : 1;
    const float* r = rot[side];
    const float m[12] = { r[0], r[1], r[2], palm[side][0], r[3], r[4], r[5], palm[side][1], r[6], r[7], r[8], palm[side][2] };
    const char* why = "";
    End(0, "the bar gives way");   // the hands must be free before the game puts a weapon into one
    End(1, "the bar gives way");
    void* item = ArmoryGive(player, side, kItem, m, &why);
    if (!item) {
        g_retry = now + 3000;
        LOG("[REBAR-PULL] *** the game made no '%s' (%s): the rebar stays where it is ***", kItem, why);
        return;
    }
    ImpaleSpikeGone(spike);
    const bool gone = RebarTakeOut(spike, id);
    LOG("[REBAR-PULL] PULLED OUT: '%s' %p goes to the %s hand; the placed rebar %p %s", kItem, item, side ? "LEFT" : "RIGHT", spike,
        gone ? "left the prop" : "*** could not be moved and still stands there ***");
    for (int h = 0; h < 2; ++h) { PulseController(h ? kLeftHand : kRightHand, 1.0f, 80); g_cand[h] = Cand{}; InterlockedExchange(&g_near[h], 0); }
}

}  // namespace dlvr
