// regrip.cpp - grab the weapon anywhere (regrip.h).
#include "regrip.h"

#include <windows.h>
#include <cmath>

#include "heavyprop.h"        // HeavyPropWeaponSpan, HeavyPropModelRot, HeavyPropToolParts
#include "heavyprop_logic.h"  // RegripSlide
#include "boneblend.h"        // RigGripWorldRead
#include "gravglove.h"
#include "lidhand.h"          // LidHandDoorPollLate (DH1)
#include "handpass.h"         // M3 / M4: from hand to hand, the kept hold
#include "controllers.h"      // GetControllerSqueeze, PulseController
#include "fistswap.h"         // FistSwapHeldItem, FistSwapHandEmpty
#include "costw.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool WeaponRegrip = true;

namespace {

// published to boneblend (HookTail): per HOLDING hand
SRWLOCK g_lock = SRWLOCK_INIT;
struct Pub { uintptr_t item = 0; float slide = 0.0f; float u[3] = {}; bool on = false; };
Pub g_pub[2];

// game thread: per holding hand
struct Hold {
    uintptr_t item = 0;       // the weapon model this slide belongs to (another item = back to the authored grip)
    float slide = 0.0f;       // committed slide (m along the axis)
    float u[3] = {};          // the axis in the item's frame
    // a pull in progress (the OTHER hand)
    bool  pulling = false;
    float base = 0.0f;        // the slide when the pull started
    float axisW[3] = {}, from[3] = {}, amin = 0.0f, amax = 0.0f;
    ULONGLONG pullMs = 0;
};
Hold g_h[2];

// pad <-> game: the empty hand's candidate (it is on the other hand's weapon) and its claim
volatile LONG g_cand[2] = { 0, 0 };     // by the PULLING hand
volatile LONG64 g_candMs[2] = { 0, 0 };
volatile LONG g_claim[2] = { 0, 0 };
unsigned g_lines = 0;

bool Melee(int type) { return type >= 11 && type <= 17; }

void Publish(int h)
{
    AcquireSRWLockExclusive(&g_lock);
    g_pub[h].item = g_h[h].item;
    g_pub[h].slide = g_h[h].slide;
    for (int k = 0; k < 3; ++k) { g_pub[h].u[k] = g_h[h].u[k]; }
    g_pub[h].on = g_h[h].item != 0 && std::fabs(g_h[h].slide) > 1e-4f;
    ReleaseSRWLockExclusive(&g_lock);
}

float SegDist(const float p[3], const float a[3], const float b[3])
{
    float ab[3], ap[3];
    for (int k = 0; k < 3; ++k) { ab[k] = b[k] - a[k]; ap[k] = p[k] - a[k]; }
    const float L = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    float t = L > 1e-8f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / L : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    float d = 0.0f;
    for (int k = 0; k < 3; ++k) { const float x = a[k] + ab[k] * t - p[k]; d += x * x; }
    return std::sqrt(d);
}

}  // namespace

bool RegripHandBusy(int hand)
{
    const int holder = 1 - hand;
    return hand >= 0 && hand <= 1 && g_h[holder].pulling;
}

bool RegripClaimed(int hand) { return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_claim[hand], 0, 0) != 0; }

bool RegripNear(int hand) { return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_cand[hand], 0, 0) != 0; }

static void SlideTick(uintptr_t player);
void RegripTick(uintptr_t player)
{
    SlideTick(player);
    HandPassTick(player);
    GravGloveTick(player);
}

static void SlideTick(uintptr_t player)
{
    COSTW("Regrip");
    const ULONGLONG now = GetTickCount64();
    for (int h = 0; h < 2; ++h) {   // h = the HOLDING hand (0 right), o = the pulling one
        const int o = 1 - h;
        Hold& s = g_h[h];
        int type = -1;
        const uintptr_t inv = WeaponRegrip && player && !HandPassKept(h) ? FistSwapHeldItem(player, h, &type) : 0;
        float axisW[3], amin = 0.0f, amax = 0.0f, gA[3], cA[9];
        uintptr_t model = 0;
        const bool ok = inv && Melee(type) && RigGripWorldRead(h, gA, cA, nullptr) && HeavyPropWeaponSpan(h, gA, axisW, &amin, &amax, &model);
        if (!ok || model != s.item) {
            if (s.item && (!inv || !Melee(type) || (model && model != s.item))) {
                if (std::fabs(s.slide) > 1e-3f) { LOG("[REGRIP] %s hand: the weapon changed - back to its authored grip", h ? "LEFT" : "RIGHT"); }
                s = Hold{};
                Publish(h);
            }
            if (!ok) { InterlockedExchange(&g_cand[o], 0); continue; }
            s.item = model;   // a new weapon: the authored grip (slide 0)
        }
        // the other hand: empty, near this weapon's body -> a candidate; claimed -> pulling
        float gB[3], cB[9];
        const bool okB = FistSwapHandEmpty(player, o) && RigGripWorldRead(o, gB, cB, nullptr);
        const LONG claim = InterlockedCompareExchange(&g_claim[o], 0, 0);
        if (s.pulling) {
            if (!claim || !okB) {
                s.pulling = false;
                if (g_lines < 80) {
                    ++g_lines;
                    LOG("[REGRIP] %s hand now holds its weapon %+.2f m from the authored grip (pulled %.1f s)", h ? "LEFT" : "RIGHT", s.slide,
                        (now - s.pullMs) / 1000.0f);
                }
                Publish(h);
                continue;
            }
            const float pulled = (gB[0] - s.from[0]) * s.axisW[0] + (gB[1] - s.from[1]) * s.axisW[1] + (gB[2] - s.from[2]) * s.axisW[2];
            s.slide = s.base + heavy::RegripSlide(pulled, s.amin, s.amax);
            Publish(h);
            continue;
        }
        if (claim && okB) {
            // latch: the axis in the item frame, the span about the holding hand, the pulling hand's start
            float R[9];
            if (!HeavyPropModelRot(model, R)) { InterlockedExchange(&g_claim[o], 0); continue; }
            float u[3];
            for (int c = 0; c < 3; ++c) { u[c] = R[c] * axisW[0] + R[3 + c] * axisW[1] + R[6 + c] * axisW[2]; }   // R^T axisW
            // keep the item-frame axis fixed for this weapon once chosen (the sign included): a later latch along the opposite
            // part direction flips the world axis instead
            if (s.u[0] != 0.0f || s.u[1] != 0.0f || s.u[2] != 0.0f) {
                if (u[0] * s.u[0] + u[1] * s.u[1] + u[2] * s.u[2] < 0.0f) {
                    for (int k = 0; k < 3; ++k) { u[k] = -u[k]; axisW[k] = -axisW[k]; }
                    const float t = amin;
                    amin = -amax;
                    amax = -t;
                }
            } else {
                for (int k = 0; k < 3; ++k) { s.u[k] = u[k]; }
            }
            s.pulling = true;
            s.base = s.slide;
            for (int k = 0; k < 3; ++k) { s.axisW[k] = axisW[k]; s.from[k] = gB[k]; }
            s.amin = amin;
            s.amax = amax;
            s.pullMs = now;
            PulseController(o ? kLeftHand : kRightHand, 0.3f, 40);
            if (g_lines < 80) {
                ++g_lines;
                LOG("[REGRIP] %s hand grips the %s hand's weapon (type %d) to slide it - it reaches %.2f .. %+.2f m along itself from the "
                    "holding hand, slide now %+.2f m", o ? "LEFT" : "RIGHT", h ? "LEFT" : "RIGHT", type, amin, amax, s.slide);
            }
            continue;
        }
        // the candidate: the empty other hand within 7 cm of the weapon's body
        bool onIt = false;
        if (okB) {
            float a[12][3], b[12][3], r[12];
            const int n = HeavyPropToolParts(h, a, b, r, 12);
            for (int k = 0; k < n && !onIt; ++k) { onIt = SegDist(gB, a[k], b[k]) <= r[k] + 0.07f; }
        }
        InterlockedExchange(&g_cand[o], onIt ? 1 : 0);
        InterlockedExchange64(&g_candMs[o], static_cast<LONG64>(now));
    }
}

void RegripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1)
{
    LidHandDoorPollLate(leftOwned, rightOwned, withholdL1, withholdR1);
    leftOwned = leftOwned || withholdL1;
    rightOwned = rightOwned || withholdR1;
    static heavy::LatePress s_press[2];   // HP1: a grip the loot query holds for a poll or two is judged when it is free
    for (int h = 0; h < 2; ++h) {   // h = the pulling hand
        if (!WeaponRegrip) { InterlockedExchange(&g_claim[h], 0); s_press[h] = heavy::LatePress{}; continue; }
        float sq = 0.0f;
        const LONG claimed = InterlockedCompareExchange(&g_claim[h], 0, 0);
        const bool down = GetControllerSqueeze(h ? kLeftHand : kRightHand, sq) && sq >= (claimed ? 0.35f : 0.6f);
        const bool press = heavy::PressNow(s_press[h], down, h ? leftOwned : rightOwned, GetTickCount64());
        if (claimed) {
            if (!down) { InterlockedExchange(&g_claim[h], 0); }
        } else if (press) {
            const ULONGLONG age = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_candMs[h], 0, 0));
            if (InterlockedCompareExchange(&g_cand[h], 0, 0) && age < 250) { InterlockedExchange(&g_claim[h], 1); }
        }
        if (InterlockedCompareExchange(&g_claim[h], 0, 0)) { if (h) { withholdL1 = true; } else { withholdR1 = true; } }
    }
    HandPassPoll(leftOwned, rightOwned, withholdL1, withholdR1);
    GravGlovePoll(leftOwned || withholdL1, rightOwned || withholdR1, withholdL1, withholdR1);
}

bool RegripOffset(int hand, uintptr_t item, float* slide, float uItem[3])
{
    if (!WeaponRegrip || hand < 0 || hand > 1) { return false; }
    AcquireSRWLockShared(&g_lock);
    const Pub p = g_pub[hand];
    ReleaseSRWLockShared(&g_lock);
    if (!p.on) { return false; }
    if (p.item != item) {
        static volatile LONG s_said = 0;
        if (InterlockedIncrement(&s_said) <= 3) {
            LOG("[REGRIP] *** the placed item %p is not the weapon model %p the slide was made on - not applied ***", reinterpret_cast<void*>(item),
                reinterpret_cast<void*>(p.item));
        }
        return false;
    }
    *slide = p.slide;
    for (int k = 0; k < 3; ++k) { uItem[k] = p.u[k]; }
    return true;
}

}  // namespace dlvr
