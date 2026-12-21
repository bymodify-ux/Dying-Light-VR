// weaponcatch.cpp - the hand-off of a grip-thrown melee weapon from the flight detour (physics thread) to the catch (lidhand.cpp, game
// thread). Plan docs/superpowers/plans/2026-12-11-weapon-throw-catch.md Task 7, trace docs/traces/20261211_1500_weapon_catch.md.
// The hand-off reads / writes no game memory; the catch's lines are lidhand.cpp's [GRIPTHROW] lines. The one exception is the F1c
// PROBE below (trace docs/traces/20261211_1420_throw_catch_build1.md): a detour on the contact landing, reading the item's two fields the
// original tests first - and, since trace docs/traces/20261221_1000_landing_take.md, NOT log-only: after a landing of a weapon the local
// player threw it clears the game's 3 s take refusal (+1440), so the hand can take the weapon as soon as it lands.
#include "weaponcatch.h"

#include "boneblend.h"   // InstallSingleGameDetour
#include "lidhand.h"     // LidByHand - the landing take rides lid_by_hand (trace 20261221_1000)

#include <windows.h>
#include <intrin.h>      // _ReturnAddress

#include <cstddef>
#include <cstdint>

#include "../common/buildrva.h"
#include "../common/log.h"
#include "trigswap_logic.h"   // F5b stage 1 Task 5 (trace 20261211_1930): the trigger swap latch
#include "wield_logic.h"      // RUN F5B1 fix (trace 20261211_2000): the wield's per-update decision (the grapple hook held over)

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

#pragma intrinsic(_ReturnAddress)

namespace dlvr {
namespace {

SRWLOCK         g_lock = SRWLOCK_INIT;
WeaponCatchItem g_item;      // guarded by g_lock
unsigned        g_gen = 0;   // guarded by g_lock

// ---- F1c: the contact landing +6E4A60(item, contact) (corpus 006E4A60, read whole): when the item's +1428 <= 0 AND its flying byte
// +1376 is set it lands it (+1376 = 0, +1440 = 3.0, +1308 = now) and, when the contact object [contact+48]'s vfunc +1768 (on its +16
// view) passes, hits it first (+6E9550). Callers pass `a1 - 24` = the item: +6E4B50 :200 (the per-step raytrace, size 1520) and
// +6E5140 :60 (the physics contact callback, size 501). Entry (set-aside gamedll 97046bba): mov [rsp+10],rbx / push rdi /
// sub rsp,20 / cmp dword [rcx+594h],0 = 17 bytes, no rip-relative operand.
constexpr uintptr_t     kLandRva = 0x6E4A60;
constexpr unsigned char kLandBytes[17] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20,
                                           0x83, 0xB9, 0x94, 0x05, 0x00, 0x00, 0x00 };
constexpr uintptr_t kRaytraceRva = 0x6E4B50, kRaytraceSize = 1520;
constexpr uintptr_t kContactRva = 0x6E5140, kContactSize = 501;
constexpr size_t    kLandGateOff = 1428, kFlyingOff = 1376, kContactObjOff = 48;
constexpr int       kLandMaxTries = 10;
using LandFn = void(__fastcall*)(void* item, void* contact);

LandFn        g_origLand = nullptr;
uintptr_t     g_gd = 0;
// The loaded build's rvas (buildrva table, trace 20261221_1000: Steam = the constants above; EGL = +6E49D0 / +6E4AC0 / +6E50B0, every
// DroppedItem function this file relies on pairs with an identical masked fingerprint). Set once at the install, before the detour is live.
uintptr_t     g_landRvaNow = kLandRva, g_rayRvaNow = kRaytraceRva, g_contactRvaNow = kContactRva;
volatile LONG g_landLive = 0, g_landFirst = 0;
bool          g_landRefused = false;   // game thread only
int           g_landTries = 0;
ULONGLONG     g_landLastTry = 0;

const char* CallerName(uintptr_t ret)
{
    const uintptr_t r = ret >= g_gd ? ret - g_gd : 0;
    if (r >= g_rayRvaNow && r < g_rayRvaNow + kRaytraceSize) { return "the raytrace lander (Steam +6E4B50)"; }
    if (r >= g_contactRvaNow && r < g_contactRvaNow + kContactSize) { return "the physics CONTACT callback (Steam +6E5140)"; }
    return "*** another caller ***";
}

// 1 = this call lands the item (the original's own entry test), 0 = it does nothing, -1 = a fault.
int LandsNow(void* item)
{
    __try {
        const char* p = static_cast<const char*>(item);
        return (*reinterpret_cast<const volatile int*>(p + kLandGateOff) <= 0 &&
                *reinterpret_cast<const volatile unsigned char*>(p + kFlyingOff) != 0) ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// (ContactClass - the contact object's RTTI class for the LANDED ON line - cut with that line for 1.2, trace 20261213_2130)

// ---- THE THROWN WEAPON's LANDING TAKE (trace docs/traces/20261221_1000_landing_take.md; Jay 2026-12-21: dropped weapons "have a
// noticable delay" -> "Landing & Grab" -> "Weapons thrown only"). The landing writes +1440 = 3.0f; CanExecute +6E2430:15 refuses while
// +1440 > 0, and the gather lists only what CanExecute passes (D-376 (c)) - so lidhand's hand had nothing to take for 3 s after a landing
// (ENGINE_ARCHITECTURE R15). +1556 = the game's own "the LOCAL PLAYER threw it" (DropByActor +6E2860:85 sets it only for the game's local
// player). -1.0f = the reset's own idle value (+6E1360:75).
constexpr size_t kLandTimerOff = 1440, kLocalThrowOff = 1556, kDropInfoOff = 1128, kDropTypeVfunc = 448;
constexpr float  kLandTimerSet = 3.0f, kLandTimerIdle = -1.0f;

// A weapon by its ItemType (ghidra-project/ida/rs8_gamedll_out.txt:136-163): 12 Knife, 13 Stick, 15-17 two-handed (INV-644), or the
// game's firearm mask (18-24, 32, 34, 37). Not 36 Arrow, 38 Bolt or any throwable - they keep the game's timer (Jay: "Weapons thrown only").
bool IsThrownWeaponType(int t) { return t == 12 || t == 13 || (t >= 15 && t <= 17) || wield::IsFirearm(t); }

// Called only when this landing call landed the item, after the original. 1 = +1440 cleared; 0 = left alone (*why says which test);
// -1 = a fault. *mine = +1556 (-1 unread), *type = the ItemType (-1 unread), *before = +1440 as read (-99 unread).
int ClearLandTimer(void* item, int* mine, int* type, float* before, const char** why)
{
    *mine = -1; *type = -1; *before = -99.0f; *why = "a fault";
    __try {
        char* const p = static_cast<char*>(item);
        *mine = *reinterpret_cast<const volatile unsigned char*>(p + kLocalThrowOff);
        *before = *reinterpret_cast<const volatile float*>(p + kLandTimerOff);
        if (!*mine) { *why = "not thrown by the local player (+1556 clear)"; return 0; }
        if (*before != kLandTimerSet) { *why = "+1440 is not the landing's 3.0 (the hit wrote it) - left alone"; return 0; }
        const uintptr_t info = reinterpret_cast<uintptr_t>(p) + kDropInfoOff;
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(info);
        using TypeFn = int(__fastcall*)(uintptr_t);
        *type = (*reinterpret_cast<const TypeFn*>(vt + kDropTypeVfunc))(info);   // the call +6E6D70 :95 makes
        if (!IsThrownWeaponType(*type)) { *why = "not a weapon type (arrows / bolts / throwables keep the game's timer)"; return 0; }
        *reinterpret_cast<volatile float*>(p + kLandTimerOff) = kLandTimerIdle;
        *why = "cleared";
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

volatile LONG g_ltFirst = 0, g_ltSaidOther = 0, g_ltSaidHit = 0, g_ltSaidFault = 0;

// Every call of +6E4A60 passes here once live. COST per call: two guarded loads (the first call's line only, 1.2); a call that lands an
// item adds one bool test, and with lid_by_hand on two guarded loads, for a local-player item still at 3.0 one ItemType vcall + a store.
void __fastcall LandHook(void* item, void* contact)
{
    const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const int lands = LandsNow(item);
    if (InterlockedExchange(&g_landFirst, 1) == 0) {
        // the install's gate is lid_by_hand since trace 20261221_1000 (was weapon_throw_grip)
        // [PROBE: GRIPTHROW] gate=lid_by_hand  site=FLAT  log-only=yes
        LOG("weaponcatch: [GRIPTHROW] LANDING PROBE first call (logged unconditionally) - item %p from %s (ret gamedll+0x%zX) | this "
            "call lands it: %d (1 yes / 0 no / -1 fault)", item, CallerName(ret), static_cast<size_t>(ret >= g_gd ? ret - g_gd : 0), lands);
    }
    // (the tracked weapon's LANDED ON line and its tally cut for 1.2, trace 20261213_2130)
    g_origLand(item, contact);
    // [LOADBEARING: thrown weapon landing take] (lid_by_hand) without it a weapon the player threw cannot be taken by hand (or by X) for
    //      3 s after it lands - CanExecute +6E2430:15 refuses while +1440 > 0 and the gather lists only what passes (trace 20261221_1000).
    if (lands != 1 || !LidByHand) { return; }
    int mine = -1, type = -1;
    float before = -99.0f;
    const char* why = "";
    const int rc = ClearLandTimer(item, &mine, &type, &before, &why);
    if (InterlockedExchange(&g_ltFirst, 1) == 0) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("weaponcatch: [LIDHAND] LANDING TAKE first landing seen (logged unconditionally) - item %p | thrown by the local player %d | "
            "+1440 read %.2f | ItemType %d (-1 = not read) | %s | thread %lu", item, mine, before, type, rc < 0 ? "*** FAULT ***" : why,
            GetCurrentThreadId());
    }
    if (rc == 1) {
        // cleared: its per-landing LANDING TAKE #n line was cut for 1.2.5 (trace 20261221_1640). This branch stays so a clear never reaches
        // the NOT APPLIED branch below.
    } else if (rc < 0) {
        if (InterlockedIncrement(&g_ltSaidFault) <= 4) {
            // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
            LOG("weaponcatch: [LIDHAND] LANDING TAKE *** FAULT *** reading item %p (+1556 %d, +1440 %.2f, ItemType %d) - nothing written",
                item, mine, before, type);
        }
    } else if (mine > 0) {
        // a local-player item left alone: once per reason (another actor's landing says nothing)
        volatile LONG* const said = (before != kLandTimerSet) ? &g_ltSaidHit : &g_ltSaidOther;
        if (InterlockedExchange(said, 1) == 0) {
            // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
            LOG("weaponcatch: [LIDHAND] LANDING TAKE NOT APPLIED (first for this reason) - item %p ItemType %d +1440 %.2f: %s", item, type,
                before, why);
        }
    }
}

}  // namespace

void WeaponCatchLandProbeTick()
{
    if (g_landLive || g_landRefused) { return; }
    const ULONGLONG now = GetTickCount64();
    if (g_landLastTry && now - g_landLastTry < 1000) { return; }
    g_landLastTry = now;
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return; }   // lidhand's tick runs only with the gamedll mapped (its Ready() resolves from it)
    const buildrva::Build b = buildrva::ModuleBuild(buildrva::kGamedll);
    if (b != buildrva::kSteam && b != buildrva::kEgl) {
        g_landRefused = true;
        // [PROBE: GRIPTHROW] gate=lid_by_hand  site=FLAT  log-only=yes
        LOG("weaponcatch: [GRIPTHROW] LANDING PROBE NOT LIVE - the gamedll is the %s build (addresses known for STEAM and EGL only): "
            "what a missed weapon landed on is not logged, and a thrown weapon keeps the game's 3 s take refusal after it lands (no "
            "landing take)", buildrva::BuildName(b));
        return;
    }
    g_gd = reinterpret_cast<uintptr_t>(gd);
    // the loaded build's addresses (trace 20261221_1000, Jay: "BOTH VERSIONS ARE THE SAME") - Steam keeps its constants, EGL its table rows
    g_landRvaNow = buildrva::Gd(kLandRva);
    g_rayRvaNow = buildrva::Gd(kRaytraceRva);
    g_contactRvaNow = buildrva::Gd(kContactRva);
    ++g_landTries;
    int attempts = 0;
    const bool ok = InstallSingleGameDetour(g_gd + g_landRvaNow, kLandBytes, sizeof(kLandBytes), reinterpret_cast<void*>(&LandHook),
                                            reinterpret_cast<void**>(&g_origLand), "weapon catch landing probe", &attempts);
    if (ok) {
        InterlockedExchange(&g_landLive, 1);
        // [PROBE: GRIPTHROW] gate=lid_by_hand  site=FLAT  log-only=yes
        LOG("weaponcatch: [GRIPTHROW] LANDING PROBE LIVE (logged unconditionally) - %s gamedll, the landing +%zX detoured (Steam +6E4A60; "
            "%zu bytes, %d commit attempt(s), try %d) | callers +%zX / +%zX: the thrown weapon's landing take is on",
            buildrva::BuildName(b), static_cast<size_t>(g_landRvaNow), sizeof(kLandBytes), attempts, g_landTries,
            static_cast<size_t>(g_rayRvaNow), static_cast<size_t>(g_contactRvaNow));
        return;
    }
    if (attempts == 0 || g_landTries >= kLandMaxTries) { g_landRefused = true; }
    // [PROBE: GRIPTHROW] gate=lid_by_hand  site=FLAT  log-only=yes
    LOG("weaponcatch: [GRIPTHROW] LANDING PROBE NOT LIVE (try %d of %d, %d commit attempt(s)) - %s", g_landTries, kLandMaxTries, attempts,
        attempts == 0 ? "InstallDetour refused (a prologue mismatch is logged just above by boneblend if that was the cause) - REFUSED "
                        "for the session"
                      : (g_landRefused ? "commit failed - try cap reached, REFUSED for the session" : "commit failed - retried next second"));
}

double WeaponCatchNowMs()
{
    static const double s_perMs = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart) / 1000.0;
    }();
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return static_cast<double>(q.QuadPart) / s_perMs;
}

void WeaponCatchTrack(void* obj, bool rope)
{
    if (!obj) { return; }
    const double now = WeaponCatchNowMs();
    AcquireSRWLockExclusive(&g_lock);
    ++g_gen;
    if (g_gen == 0) { g_gen = 1; }
    g_item.obj = obj;
    g_item.rope = rope;
    g_item.trackMs = now;
    g_item.gen = g_gen;
    ReleaseSRWLockExclusive(&g_lock);
}

bool WeaponCatchPeek(WeaponCatchItem* out)
{
    if (!out) { return false; }
    AcquireSRWLockShared(&g_lock);
    *out = g_item;
    ReleaseSRWLockShared(&g_lock);
    return out->obj != nullptr;
}

void WeaponCatchDone(unsigned gen)
{
    AcquireSRWLockExclusive(&g_lock);
    if (g_item.gen == gen) { g_item = WeaponCatchItem{}; }
    ReleaseSRWLockExclusive(&g_lock);
}

// ---- STEP 2: THE LEFT-HAND WIELD (W1, trace docs/traces/20261211_1530_left_wield.md) ----
namespace {
volatile LONG64 g_wieldInv = 0;    // the left-wielded InventoryItem (0 = none): lidhand arms, ItemCtlPlace clears
volatile LONG   g_wieldNow = 0;    // hand 0's item IS it, as of ItemCtlPlace's last update
volatile LONG   g_wieldRow = -1;   // its left grip row (lid_item_poses), published with g_wieldNow
volatile LONG   g_wieldGun = 0;    // F5b stage 1 (trace 20261211_1900): the armed wield is a GUN (no row - the live mirror)
// RUN F5B1 fix (trace 20261211_2000): the grapple's hook is in hand 0 while a wield is armed - the wield is held over (TrigSwapPoll
// keeps the swap wanted for a GUN only; a melee since trace 20261211_2015); set / cleared by WieldLeftUpdate every update, cleared by
// WieldLeftEnd.
volatile LONG   g_wieldHeldOver = 0;
// LEFT-HANDED MODE (trace docs/traces/20261213_1840_dominant_hand.md): the armed wield was armed by dominant_hand = Left (not a catch) -
// ended when the mode goes back to Right. g_domRight0: hand 0 holds a weapon drawn in the RIGHT hand (Left mode only). g_domType1: hand
// 1's ItemType (Left mode only, -1 otherwise). Game thread writes; the pad thread's DominantFlipWanted reads.
volatile LONG   g_wieldDom = 0;
volatile LONG   g_domRight0 = 0;
volatile LONG   g_domType1 = -1;
// fix round 2 (trace docs/traces/20261213_1904_dominant_hand_fix2.md): the armed wield is a THROWABLE (a third kind: no row; left once its
// placement is known - ItemCtlPlace passes thrPlaceable). g_domStayRight: the InventoryItem a RIGHT catch drew in Left mode - not armed
// by the mode until hand 0 has held it and then another item (g_domStaySeen). Game thread only.
volatile LONG   g_wieldThr = 0;
volatile LONG64 g_domStayRight = 0;
volatile LONG   g_domStaySeen = 0;
}  // namespace

// [DEP: dominant_hand] required-for=left-handed mode (DominantHand; Jay 2026-12-13: "add the option for left hand mode in VR comfort now.
//      2 option dropdown; right hand is default. Titled "Dominant Hand""; trace 20261213_1840). 0 = Left, 1 = Right (kLeftRight). Left:
//      DominantHandStep arms the left wield for every one-handed melee / firearm (not the crossbow) hand 0 draws, and DominantFlipWanted
//      mirrors the holsters from the start (normal while a two-handed melee, the crossbow or the bow is held). Right: as before. tree=INERT
//      at 1 (one compare per placement update, one per pad poll). DEFAULT 1 (Right, Jay). HEADSET: the placement and the holsters need the
//      controllers (a flat run proves only the FIRST line).
int DominantHand = 1;

void WieldLeftArm(void* inv, bool gun)
{
    InterlockedExchange(&g_wieldDom, 0);   // a catch's arm is not the mode's (DominantHandStep sets it after its own call)
    // the kind first: a reader that sees the armed item sees its kind
    InterlockedExchange(&g_wieldThr, 0);
    InterlockedExchange(&g_wieldGun, gun ? 1 : 0);
    InterlockedExchange64(&g_wieldInv, static_cast<LONG64>(reinterpret_cast<uintptr_t>(inv)));
}

// fix round 2 (trace 20261213_1904): a THROWABLE armed by Left mode - not a gun (no trigger-swap / aim / reload term of its own), no row.
void WieldLeftArmThrowable(void* inv)
{
    InterlockedExchange(&g_wieldDom, 0);
    InterlockedExchange(&g_wieldGun, 0);
    InterlockedExchange(&g_wieldThr, 1);
    InterlockedExchange64(&g_wieldInv, static_cast<LONG64>(reinterpret_cast<uintptr_t>(inv)));
}

// RUN F5B1 fix (trace 20261211_2000): the armed wield is over NOW - a RIGHT catch's take (19:06:08: the game handed the right catch the
// SAME InventoryItem pointer as the thrown left gun, and the still-armed wield drew it LEFT) or the left gun thrown. Game thread.
void WieldLeftEnd(const char* why)
{
    InterlockedExchange64(&g_wieldInv, 0);
    InterlockedExchange(&g_wieldNow, 0);
    InterlockedExchange(&g_wieldRow, -1);
    InterlockedExchange(&g_wieldGun, 0);
    InterlockedExchange(&g_wieldThr, 0);
    InterlockedExchange(&g_wieldHeldOver, 0);
    InterlockedExchange(&g_wieldDom, 0);
    (void)why;   // (the per-wield LEFT WIELD ENDS line that named it cut for 1.2, trace 20261213_2130)
}

bool WieldLeftUpdate(unsigned long long inv, bool fists, int row, int hand0Type, bool thrPlaceable)
{
    const LONG64 armed = InterlockedCompareExchange64(&g_wieldInv, 0, 0);
    // no row needed: a gun, or (fix round 2) a throwable whose placement ItemCtlPlace has found
    const bool noRow = g_wieldGun != 0 || (g_wieldThr != 0 && thrPlaceable);
    const wield::Out d = wield::Decide(static_cast<unsigned long long>(armed), inv, fists, row, noRow, hand0Type);
    if (d.act != wield::Act::HeldOver && g_wieldHeldOver) { InterlockedExchange(&g_wieldHeldOver, 0); }
    if (d.act == wield::Act::Clear) {
        if (g_wieldNow) { InterlockedExchange(&g_wieldNow, 0); InterlockedExchange(&g_wieldRow, -1); }
        return false;
    }
    if (d.act == wield::Act::HeldOver) {
        // The grapple's hook drawn over a LEFT weapon (a gun, or a melee - trace 20261211_2015): the game draws it back after the rope -
        // same InventoryItem, left again.
        InterlockedExchange(&g_wieldNow, 0);
        InterlockedExchange(&g_wieldRow, -1);
        InterlockedExchange(&g_wieldHeldOver, 1);   // (its HELD OVER THE GRAPPLE line cut for 1.2, trace 20261213_2130)
        return false;
    }
    if (d.act == wield::Act::End) {
        // A different item in hand 0 (a switch, a holster draw, a right catch): the left wield is over. Named once per wield.
        InterlockedCompareExchange64(&g_wieldInv, 0, armed);
        InterlockedExchange(&g_wieldNow, 0);
        InterlockedExchange(&g_wieldRow, -1);
        InterlockedExchange(&g_wieldDom, 0);
        InterlockedExchange(&g_wieldGun, 0);
        InterlockedExchange(&g_wieldThr, 0);   // (its LEFT WIELD ENDS line cut for 1.2, trace 20261213_2130)
        return false;
    }
    // left only with a grip row (melee) or as an armed GUN (the live mirror needs no row): an item the placement cannot carry stays drawn
    // in the right hand, and every reader agrees
    const bool now = d.now;
    const LONG wantRow = now ? row : -1;
    if (g_wieldRow != wantRow) { InterlockedExchange(&g_wieldRow, wantRow); }   // the row first: a reader that sees the flag sees its row
    if ((g_wieldNow != 0) != now) { InterlockedExchange(&g_wieldNow, now ? 1 : 0); }
    return now;
}

bool WeaponHandLeft() { return g_wieldNow != 0; }

bool WeaponHandLeftGun() { return g_wieldNow != 0 && g_wieldGun != 0; }

bool WieldLeftGunOrHeldOver() { return WeaponHandLeftGun() || (g_wieldHeldOver != 0 && g_wieldGun != 0); }

bool WieldLeftArmedGun() { return g_wieldGun != 0 && InterlockedCompareExchange64(&g_wieldInv, 0, 0) != 0; }

bool WeaponHandLeftThrowable() { return g_wieldNow != 0 && g_wieldThr != 0; }

bool WieldLeftArmedThrowable() { return g_wieldThr != 0 && InterlockedCompareExchange64(&g_wieldInv, 0, 0) != 0; }

// fix round 2 (trace 20261213_1904; Jay: a weapon caught with the right hand moving to the left "needs to be fixed"). Game thread (lidhand.cpp
// PromoteTake, a RIGHT draw). Left mode only; Right mode stores nothing. One compare + two writes.
void DominantStayRight(void* inv)
{
    if (DominantHand != 0 || !inv) { return; }
    InterlockedExchange(&g_domStaySeen, 0);
    InterlockedExchange64(&g_domStayRight, static_cast<LONG64>(reinterpret_cast<uintptr_t>(inv)));
}

// ---- LEFT-HANDED MODE (trace docs/traces/20261213_1840_dominant_hand.md). Game thread (ItemCtlPlace, hand 0), BEFORE its armed read.
// COST: Right = one compare (+ one load); Left = + one interlocked read per update, a line per new hand-0 item.
void DominantHandStep(unsigned long long inv, bool fists, int type0)
{
    const bool left = DominantHand == 0;
    static int s_mode = -1;                  // game thread only
    static unsigned long long s_said = 0;    // the last hand-0 item this mode named
    const int mode = left ? 0 : 1;
    if (s_mode != mode) {
        // logged unconditionally at the first placement update, and at every change of the setting
        // [PROBE: DOMHAND] gate=none  site=HEADSET  log-only=no
        LOG("weaponcatch: [DOMHAND] %s dominant hand %s (dominant_hand=%d) - %s", s_mode < 0 ? "FIRST placement update:" : "CHANGED:",
            left ? "LEFT" : "RIGHT", DominantHand,
            left ? "one-handed melee and guns (not the crossbow) are drawn in the LEFT hand; holsters mirrored except while a two-handed "
                   "melee, the crossbow or the bow is held"
                 : "weapons are drawn in the RIGHT hand (a left catch still wields left); holsters normal unless a gun is held left");
        s_mode = mode;
        s_said = 0;
    }
    if (!left) {
        if (g_wieldDom) { WieldLeftEnd("the dominant hand is set to Right"); }
        if (g_domStayRight) { InterlockedExchange64(&g_domStayRight, 0); }
        return;
    }
    // fix round 2 (trace 20261213_1904): a RIGHT catch's weapon stays right - until hand 0 has held it and then holds another item
    unsigned long long stay = static_cast<unsigned long long>(g_domStayRight);
    if (stay) {
        if (inv == stay) {
            if (!g_domStaySeen) { InterlockedExchange(&g_domStaySeen, 1); }
        } else if (inv && g_domStaySeen) {
            InterlockedExchange64(&g_domStayRight, 0);   // (its "put away" line cut for 1.2, trace 20261213_2130)
            stay = 0;
        }
    }
    const bool heldStay = stay != 0 && inv == stay;
    const unsigned long long armed = static_cast<unsigned long long>(InterlockedCompareExchange64(&g_wieldInv, 0, 0));
    if (wield::DominantArms(true, inv, fists, armed, type0, heldStay)) {
        const bool gun = wield::LeftCapableGun(type0);
        const bool thr = wield::LeftThrowable(type0);
        if (thr) { WieldLeftArmThrowable(reinterpret_cast<void*>(static_cast<uintptr_t>(inv))); }
        else { WieldLeftArm(reinterpret_cast<void*>(static_cast<uintptr_t>(inv)), gun); }
        InterlockedExchange(&g_wieldDom, 1);
        s_said = inv;   // (its per-draw ARMED line cut for 1.2, trace 20261213_2130)
    } else if (inv && !fists && inv != armed && inv != s_said) {
        s_said = inv;
        if (type0 < 0 && !heldStay) {   // 1.2 (trace 20261213_2130): only an unread type is named - the per-draw NOT ARMED reasons cut
            // [PROBE: DOMHAND] gate=dominant_hand  site=HEADSET  log-only=yes
            LOG("weaponcatch: [DOMHAND] LEFT-HANDED: hand 0's InventoryItem %p (type %d) NOT ARMED - *** its type did not read *** - not "
                "armed, holsters and triggers mirrored", reinterpret_cast<void*>(static_cast<uintptr_t>(inv)), type0);
        }
    }
}

// Game thread (ItemCtlPlace, hand 0), AFTER WieldLeftUpdate: `placedLeft` = its return. One compare, a write on a change.
void DominantHandAfter(unsigned long long inv, bool fists, bool placedLeft, int type0)
{
    const unsigned long long stay = static_cast<unsigned long long>(g_domStayRight);
    const LONG want = (DominantHand == 0 && wield::RightOnly0(inv, fists, placedLeft, type0, stay != 0 && inv == stay)) ? 1 : 0;
    if (g_domRight0 != want) { InterlockedExchange(&g_domRight0, want); }
}

// Game thread (ItemCtlPlace, hand 1): hand 1's ItemType (-1 = empty / not read / Right mode). One compare, a write on a change.
void DominantNoteType1(int type1)
{
    const LONG t = (DominantHand == 0) ? type1 : -1;
    if (g_domType1 != t) { InterlockedExchange(&g_domType1, t); }
}

// Any thread (holster.cpp HolsterFlipPoll, pad thread): Left mode wants the holsters mirrored now. Three loads.
bool DominantFlipWanted() { return wield::DominantFlip(DominantHand == 0, g_domRight0 != 0, static_cast<int>(g_domType1)); }

// F5b stage 1 Task 5 (trace 20261211_1930): the trigger swap. Pad thread only writes; every reader loads g_trigSwapped.
namespace {
volatile LONG g_trigSwapped = 0;
}  // namespace

void TrigSwapPoll(bool gameMenu, bool lOk, float lt, bool rOk, float rt)
{
    static trigswap::Latch s_latch;
    static bool s_waitSaid = false;
    // an unreadable trigger reads as let go (a lost controller is not holding its trigger)
    const float l = lOk ? lt : 0.0f, r = rOk ? rt : 0.0f;
    // RUN F5B1 fix (trace 20261211_2000): the swap stays wanted while the grapple's hook is drawn over a left gun (RT holds the rope).
    // Trace 20261211_2015: a MELEE wield is held over too, and never swaps - only a held-over GUN keeps the swap wanted.
    // fix round 2 (trace 20261213_1904; Jay: "Yes, swap them in Left mode"): Left mode wants the swap too - off while a right-hand weapon is
    // held (DominantFlipWanted, the holsters' own rule). COST: three loads.
    const bool want = (WieldLeftGunOrHeldOver() || DominantFlipWanted()) && !gameMenu;
    const bool was = s_latch.swapped;
    const bool now = trigswap::Step(s_latch, want, l, r, 0.05f);
    if (now != was) {
        InterlockedExchange(&g_trigSwapped, now ? 1 : 0);
        s_waitSaid = false;   // (the TRIGGERS SWAPPED / RESTORED line cut for 1.2, trace 20261213_2130)
    } else if (want != now && !s_waitSaid) {
        s_waitSaid = true;
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("weaponcatch: [GRIPTHROW] TRIGGER SWAP WAITING (%s wanted%s) - left %.2f right %.2f: the mapping changes once both are let go "
            "(<= 0.05)", want ? "swap" : "restore", gameMenu ? ", an in-game menu is up" : "", l, r);
    }
}

bool TriggersSwapped() { return g_trigSwapped != 0; }

int WieldLeftRow() { return g_wieldNow ? static_cast<int>(g_wieldRow) : -1; }

unsigned long long WieldLeftInv() { return static_cast<unsigned long long>(InterlockedCompareExchange64(&g_wieldInv, 0, 0)); }

}  // namespace dlvr
