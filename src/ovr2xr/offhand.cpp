// Off-hand shaft grip - see offhand.h.
#include "offhand.h"

#include "buggywheel.h"   // BuggyPinMode kPinShaft
#include "handpass.h"     // M4: the kept hold, the right hand under a left gun
#include "controllers.h"  // GetControllerSqueeze, PulseController

#include <windows.h>

#include <cmath>

#include "costw.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

bool OffHandGrip = true;

namespace {

// The shaft in the Holder frame (twohand_melee.inc kMeleeShaftAxis - every two-handed melee mesh measured so far is within 1 deg).
constexpr float kShaftAxis[3] = { 0.000000f, 0.982236f, 0.187649f };
// The grab strip along the shaft from Holder (the left hand's grip): from the butt end up the head, minus the left hand's own span.
constexpr float kAlongMin = -0.30f, kAlongMax = 0.45f;
constexpr float kOwnHandHalf = 0.075f;   // the left hand's grip half-span about Holder - the right hand stacks beyond it
constexpr float kRadius = 0.10f;         // how far from the shaft line the right grip may be to grab
constexpr ULONGLONG kFreshMs = 200;

SRWLOCK g_lock = SRWLOCK_INIT;
// Written by the game thread (OffHandFeed) under g_lock.
bool g_eligible = false, g_inZone = false;
float g_origin[3] = {}, g_axis[3] = { 0.0f, 1.0f, 0.0f };
float g_liveAlong = 0.0f;
ULONGLONG g_feedMs = 0;
// The hold (pad thread writes under g_lock; the pin reads).
bool g_holding = false;
float g_latchAlong = 0.0f;
volatile LONG g_holdingV = 0;
long g_grabs = 0;

float ClampAlong(float a)
{
    if (a < kAlongMin) { a = kAlongMin; }
    if (a > kAlongMax) { a = kAlongMax; }
    if (a > -kOwnHandHalf && a < kOwnHandHalf) { a = a < 0.0f ? -kOwnHandHalf : kOwnHandHalf; }
    return a;
}

}  // namespace

float g_placed[12] = {};
ULONGLONG g_placedMs = 0;   // under g_lock

void OffHandFeedPlaced(const float w[12])
{
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < 12; ++i) { g_placed[i] = w[i]; }
    g_placedMs = GetTickCount64();
    ReleaseSRWLockExclusive(&g_lock);
}

void OffHandFeed(bool eligible, const float hIn[12], bool haveRight, const float g[3], bool leftMelee, const char* why, const char* mesh,
                 const float* shaftLocal)
{
    COSTW("OffHandFeed");
    // Test 32 plan P2.3: this weapon's own shaft (the inventory's blade row direction) when it has one - the measured default otherwise.
    float ax[3] = { kShaftAxis[0], kShaftAxis[1], kShaftAxis[2] };
    if (shaftLocal && std::isfinite(shaftLocal[0] + shaftLocal[1] + shaftLocal[2])) {
        const float l = std::sqrt(shaftLocal[0] * shaftLocal[0] + shaftLocal[1] * shaftLocal[1] + shaftLocal[2] * shaftLocal[2]);
        if (l > 0.5f) { for (int i = 0; i < 3; ++i) { ax[i] = shaftLocal[i] / l; } }
    }
    if (eligible && HandPassKept(1)) { eligible = false; why = "the left hand itself holds it by the shaft - its main grip is free"; }
    float h[12];
    for (int i = 0; i < 12; ++i) { h[i] = hIn[i]; }
    AcquireSRWLockShared(&g_lock);
    const bool placedFresh = GetTickCount64() - g_placedMs < 100;
    if (placedFresh) { for (int i = 0; i < 12; ++i) { h[i] = g_placed[i]; } }
    ReleaseSRWLockShared(&g_lock);
    bool inZone = false;
    float along = 0.0f, radial = 99.0f, o[3] = {}, a[3] = { 0.0f, 1.0f, 0.0f };
    if (eligible && OffHandGrip) {
        for (int i = 0; i < 3; ++i) {
            o[i] = h[4 * i + 3];
            a[i] = h[4 * i] * ax[0] + h[4 * i + 1] * ax[1] + h[4 * i + 2] * ax[2];
        }
        const float n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (n > 1e-4f && std::isfinite(n)) {
            for (float& v : a) { v /= n; }
            if (haveRight) {
                const float d[3] = { g[0] - o[0], g[1] - o[1], g[2] - o[2] };
                along = d[0] * a[0] + d[1] * a[1] + d[2] * a[2];
                const float r[3] = { d[0] - a[0] * along, d[1] - a[1] * along, d[2] - a[2] * along };
                radial = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
                inZone = radial < kRadius && along > kAlongMin - 0.03f && along < kAlongMax + 0.03f;
            }
        } else {
            eligible = false;
            why = "the Holder's shaft axis is degenerate";
        }
    }
    // Test 32 plan P2.3 (test 31 had no [OFFHAND] line at all): while the left hand holds a melee weapon, once per second - eligible
    // yes / no and the reason, and where the right grip is against the shaft. COST: one tick read per frame; a line per second.
    static ULONGLONG s_said = 0;
    const ULONGLONG nowMs = GetTickCount64();
    if (leftMelee && nowMs - s_said >= 1000) {
        s_said = nowMs;
        const bool el = eligible && OffHandGrip;
        LOG("[OFFHAND] ELIGIBLE %s - %s | left weapon '%s' | shaft %s | right grip %s: %.3f m from the shaft, %+.3f m along (strip "
            "%+.2f..%+.2f, radius %.2f) -> %s", el ? "YES" : "NO", el ? "a two-handed melee weapon in the left, the right hand empty"
                                                                : (!OffHandGrip ? "off_hand_grip=0" : why ? why : "?"),
            mesh ? mesh : "?", shaftLocal ? "the inventory's (blade row)" : "the measured default", haveRight ? "read" : "NOT read", radial,
            along, kAlongMin, kAlongMax, kRadius, el && inZone ? "IN the grab zone (a right grip grabs)" : "outside the zone");
    }
    AcquireSRWLockExclusive(&g_lock);
    g_eligible = eligible && OffHandGrip;
    g_inZone = g_eligible && inZone;
    for (int i = 0; i < 3; ++i) { g_origin[i] = o[i]; g_axis[i] = a[i]; }
    g_liveAlong = along;
    g_feedMs = GetTickCount64();
    ReleaseSRWLockExclusive(&g_lock);
}

bool OffHandPoll(bool vrGripOn, bool holsterOwnsR)
{
    static bool s_prevDown = false, s_prevZone = false;
    float sq = 0.0f;
    const bool down = vrGripOn && GetControllerSqueeze(kRightHand, sq) && sq >= (s_prevDown ? 0.35f : 0.5f);
    const bool again = down && HandPassPressAgain(0);
    const bool edge = down && (!s_prevDown || again);
    s_prevDown = down;
    AcquireSRWLockExclusive(&g_lock);
    const bool fresh = GetTickCount64() - g_feedMs < kFreshMs;
    const bool eligible = fresh && g_eligible;
    const bool zone = eligible && g_inZone;
    const char* letGo = nullptr;
    bool grabbed = false;
    float along = 0.0f;
    if (g_holding && (!down || !eligible)) {
        g_holding = false;
        letGo = !down ? "the right grip opened" : "the left hand no longer holds a two-handed weapon (or the right is not empty)";
    } else if (!g_holding && edge && zone && !holsterOwnsR) {
        g_holding = true;
        g_latchAlong = ClampAlong(g_liveAlong);
        along = g_latchAlong;
        grabbed = true;
        ++g_grabs;
    }
    const bool holding = g_holding;
    ReleaseSRWLockExclusive(&g_lock);
    InterlockedExchange(&g_holdingV, holding ? 1 : 0);
    if (grabbed) {
        HandPassPressUsed(0);
        PulseController(kRightHand, 0.6f, 35);
        LOG("[OFFHAND] GRAB #%ld - the right hand holds the LEFT weapon's shaft %+.3f m from the left hand's grip (strip %+.2f..%+.2f) "
            "- full two-handed damage, R1 withheld", g_grabs, along, kAlongMin, kAlongMax);
    } else if (letGo) {
        LOG("[OFFHAND] RELEASE - %s", letGo);
    }
    // A soft buzz when the empty right hand comes onto a two-handed left weapon's shaft (where a grip would grab it).
    if (zone && !s_prevZone && !holding) { PulseController(kRightHand, 0.25f, 15); }
    s_prevZone = zone;
    return holding;
}

bool OffHandGripping() { return InterlockedCompareExchange(&g_holdingV, 0, 0) != 0; }

bool OffHandPin(int side, float pos[3], float rot[9], int* mode)
{
    if (HandPassPin(side, pos)) {
        for (int i = 0; i < 9; ++i) { rot[i] = (i % 4 == 0) ? 1.0f : 0.0f; }
        if (mode) { *mode = kPinShaft; }
        return true;
    }
    if (side != 0 || !OffHandGripping()) { return false; }
    AcquireSRWLockShared(&g_lock);
    const bool ok = g_holding && g_eligible && GetTickCount64() - g_feedMs < kFreshMs;
    for (int i = 0; i < 3 && ok; ++i) { pos[i] = g_origin[i] + g_axis[i] * g_latchAlong; }
    ReleaseSRWLockShared(&g_lock);
    if (!ok) { return false; }
    for (int i = 0; i < 9; ++i) { rot[i] = (i % 4 == 0) ? 1.0f : 0.0f; }   // unused: kPinShaft keeps the controller's rotation
    if (mode) { *mode = kPinShaft; }
    return true;
}

}  // namespace dlvr
