// weaponhold.cpp - the hold after a throw (Jay 2026-12-11: "If a weapon has been thrown, the hands stay empty until a catch (which
// would be the same weapon equipped) or a weapon is swapped manually"; trace docs/traces/20261211_1250_grip_speed_and_throw_hold.md).
//
// The game draws the next quick slot itself when the thrown weapon leaves the inventory (the item-removed observer +BD23B0 :187 and
// its quick-slot correction +BD7280 :49 / :54 call the select +BD6F60), and gives the current slot back after many actions (the 11
// TrySelectCurrentQuickslot sites). A 15-byte detour on +BD6F60 classifies each call by its EXACT return address (the set-aside
// gamedll 97046bba, an E8/E9 scan of .text - the three tail jmps' returns are their callers', listed below) and asks
// weaponhold_logic.h: armed by a throw + a REMOVAL call with hand 0 already empty -> the hold starts and that draw is refused;
// while held, REMOVAL and RESTORE calls return 0 (a value +BD6F60 itself returns on its own gates - every caller handles it), and
// any OTHER call the game completes (a wheel pick, the tap, our catch's select, a load) ends the hold.
#include "weaponhold.h"

#include "boneblend.h"         // InstallSingleGameDetour
#include "meleethrow.h"        // WeaponThrowGrip - the switch the hold rides
#include "weaponhold_logic.h"

#include <windows.h>
#include <intrin.h>   // _ReturnAddress

#include <cstddef>
#include <cstdint>

#include "../common/buildrva.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

#pragma intrinsic(_ReturnAddress)

namespace dlvr {
namespace {

// The select +BD6F60(player, slot, flag) -> char (INV-573). Entry: 3 whole movs = 15 bytes (lidhand.cpp kSelectSlotHead, the
// set-aside gamedll 97046bba) - no rip-relative operand, safe to relocate.
constexpr uintptr_t     kSelectRva = 0xBD6F60;
constexpr unsigned char kSelectBytes[15] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 };
using SelectFn = char(__fastcall*)(void* player, unsigned slot, char flag);

// REMOVAL: the auto-draw after an item leaves the inventory.
constexpr uintptr_t kRemovalRet[] = {
    0xBD274D,   // +BD23B0 :187 (call at +BD2748)
    0xBD26E9,   // +BD23B0's call of +BD7280 (+BD26E4) - where +BD7280 :54's tail jmp (+BD7422) returns
    0xBD73ED,   // +BD7280 :49 (call at +BD73E8)
};
// RESTORE: the TrySelectCurrentQuickslot sites `if (!+BCA170(p)) +BD6F60(p, [p+10832], 0)`.
constexpr uintptr_t kRestoreRet[] = {
    0xBB62CE,   // +BB6110 :99
    0xBE06B3,   // +BE05B0 :74
    0xBE0839,   // +BE0770 :57
    0xD3F6C3,   // +D3F5E0 :43 (LockpickController::Stop)
    0xD85215,   // +D851A0 :22
    0xDB225B,   // +DB1D10 :286 (the melee controller) - EGL +DB16FB (row added 2026-12-21 by egl_rva_table's fnshift rule; trace 20261221_1053)
    0xDD15E4,   // +DD1560 :23
    0xDD29BA,   // +DD1AD0 :1169
    0xDD4C30,   // +DD4BF0 :14
    0xB976C7,   // +BCA350 :12 is a tail jmp (+BCA373): its caller +B95E60 :1058 (call at +B976C2)
    0xBC4B2C,   // ... and +BC4840 :106 (call at +BC4B27)
    0xD2C2D0,   // +D2C850 :85 is a tail jmp (+D2C9C4): its caller +D2C280 (call at +D2C2CB)
    0xD2C759,   // ... +D2C2E0 (call at +D2C754)
    0xD2C831,   // ... +D2C790 (call at +D2C82C)
};
constexpr size_t kNRemoval = sizeof(kRemovalRet) / sizeof(kRemovalRet[0]);
constexpr size_t kNRestore = sizeof(kRestoreRet) / sizeof(kRestoreRet[0]);

constexpr size_t kHand0RefOff = 5808;   // hand 0's selected reference: +0 handle, +8 item (lidhand.cpp kHand0SelOff, fistswap.cpp)
constexpr int    kMaxTries = 10;

SRWLOCK     g_lock = SRWLOCK_INIT;
whold::Hold g_hold;                     // under g_lock
SelectFn    g_orig = nullptr;
uintptr_t   g_gd = 0;
uintptr_t   g_removal[kNRemoval] = {};
uintptr_t   g_restore[kNRestore] = {};
volatile LONG g_live = 0;
bool        g_refused = false;          // ThrowTick's thread only
int         g_tries = 0;
ULONGLONG   g_lastTry = 0;
bool        g_saidWaiting = false;
// (the per-hold counters g_nRefused / g_nLogged / g_nHolds / g_nArms went with the per-select lines they fed - 1.2, trace 20261213_2130)

double NowMs() { return static_cast<double>(GetTickCount64()); }

whold::Caller Classify(uintptr_t ret)
{
    for (size_t i = 0; i < kNRemoval; ++i) {
        if (ret == g_removal[i]) { return whold::Caller::Removal; }
    }
    for (size_t i = 0; i < kNRestore; ++i) {
        if (ret == g_restore[i]) { return whold::Caller::Restore; }
    }
    return whold::Caller::Other;
}

// 1 = hand 0's selected reference holds no item, 0 = it holds one, -1 = a fault (treated as not empty: no hold starts).
int HandEmpty(void* player)
{
    if (!player) { return -1; }
    __try {
        const uintptr_t at = reinterpret_cast<uintptr_t>(player) + kHand0RefOff;
        const uintptr_t ref = *reinterpret_cast<const uintptr_t*>(at);
        const uintptr_t item = ref ? *reinterpret_cast<const uintptr_t*>(at + 8) : 0;
        return item ? 0 : 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// Every quick-slot select passes here once the detour is live (the node's marker is at the install below). 1.2 (trace 20261213_2130):
// the per-select HOLD ON / REFUSED / REMOVAL PASSED / HOLD ENDED / OTHER lines were cut - the verdicts and returns are unchanged.
char __fastcall SelectHook(void* player, unsigned slot, char flag)
{
    const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (!WeaponThrowGrip) { return g_orig(player, slot, flag); }   // the switch: WeaponHoldTick clears the state and says so
    const whold::Caller c = Classify(ret);
    const int empty = HandEmpty(player);
    AcquireSRWLockExclusive(&g_lock);
    const whold::Verdict v = g_hold.Before(NowMs(), c, empty == 1);
    ReleaseSRWLockExclusive(&g_lock);

    if (v.ev == whold::Ev::HoldOn || v.ev == whold::Ev::Refused) { return 0; }

    const char r = g_orig(player, slot, flag);

    AcquireSRWLockExclusive(&g_lock);
    g_hold.After(c, r != 0);
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}

void TryInstall()
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) {
        if (!g_saidWaiting) {
            g_saidWaiting = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
            LOG("weaponhold: [GRIPTHROW] HOLD waiting - gamedll_x64_rwdi.dll not mapped yet (retried each second)");
        }
        return;
    }
    const buildrva::Build b = buildrva::ModuleBuild(buildrva::kGamedll);
    if (b != buildrva::kSteam && b != buildrva::kEgl) {
        g_refused = true;
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
        LOG("weaponhold: [GRIPTHROW] HOLD NOT LIVE - the gamedll is the %s build (not Steam or Epic): no address is known. After a "
            "throw the game draws the next weapon as before.", buildrva::BuildName(b));
        return;
    }
    g_gd = reinterpret_cast<uintptr_t>(gd);
    // On EGL every return address must have its exact translation (the table holds only exact ones; a missing one comes back
    // unchanged - a Steam address in the EGL image). A partial set would let a draw through unseen: refuse by name instead.
    for (size_t i = 0; i < kNRemoval + kNRestore; ++i) {
        const uintptr_t rva = i < kNRemoval ? kRemovalRet[i] : kRestoreRet[i - kNRemoval];
        const uintptr_t t = buildrva::Gd(rva);
        if (b == buildrva::kEgl && t == rva) {
            g_refused = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
            LOG("weaponhold: [GRIPTHROW] HOLD NOT LIVE - Epic build: the caller return address +0x%zX has no exact EGL translation in "
                "common/buildrva_table.h (tools/egl_rva_table.py refuses it). After a throw the game draws the next weapon as before.",
                static_cast<size_t>(rva));
            return;
        }
        if (i < kNRemoval) { g_removal[i] = g_gd + t; } else { g_restore[i - kNRemoval] = g_gd + t; }
    }
    ++g_tries;
    int attempts = 0;
    // [LOADBEARING: WEAPONHOLD select] gamedll+0xBD6F60 - the quick-slot select; the hold refuses the automatic draws here
    const bool ok = InstallSingleGameDetour(g_gd + kSelectRva, kSelectBytes, sizeof(kSelectBytes), reinterpret_cast<void*>(&SelectHook),
                                            reinterpret_cast<void**>(&g_orig), "weapon hold select", &attempts);
    if (ok) {
        InterlockedExchange(&g_live, 1);
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
        LOG("weaponhold: [GRIPTHROW] HOLD LIVE (logged unconditionally) - select gamedll+0x%zX detoured (%zu bytes stolen, %d commit "
            "attempt(s), try %d, %s build) | %zu REMOVAL + %zu RESTORE return addresses | arm window %.0f ms after a non-rope throw",
            static_cast<size_t>(buildrva::Gd(kSelectRva)), sizeof(kSelectBytes), attempts, g_tries, buildrva::BuildName(b), kNRemoval,
            kNRestore, whold::kArmMs);
        return;
    }
    if (attempts == 0 || g_tries >= kMaxTries) { g_refused = true; }
    // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
    LOG("weaponhold: [GRIPTHROW] HOLD NOT LIVE (try %d of %d, %d commit attempt(s)) - %s. After a throw the game draws the next "
        "weapon as before.", g_tries, kMaxTries, attempts,
        attempts == 0 ? "InstallDetour refused (a prologue mismatch is logged just above by boneblend if that was the cause) - REFUSED "
                        "for the session"
                      : (g_refused ? "commit failed - try cap reached, REFUSED for the session" : "commit failed - retried next second"));
}

}  // namespace

void WeaponHoldArm()
{
    AcquireSRWLockExclusive(&g_lock);
    g_hold.Arm(NowMs());
    ReleaseSRWLockExclusive(&g_lock);
    if (!g_live) {   // 1.2 (trace 20261213_2130): only a detour NOT LIVE is named - the per-throw HOLD ARMED line cut
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("weaponhold: [GRIPTHROW] HOLD ARMED - a non-rope throw, but the detour is NOT LIVE - nothing will be held");
    }
}

void WeaponHoldTick()
{
    AcquireSRWLockExclusive(&g_lock);
    const whold::Ev ev = g_hold.Tick(NowMs());
    const bool any = g_hold.On() || g_hold.Armed();
    if (!WeaponThrowGrip && any) { g_hold.Clear(); }
    ReleaseSRWLockExclusive(&g_lock);
    if (ev == whold::Ev::ArmExpired) {
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("weaponhold: [GRIPTHROW] ARM EXPIRED - no removal of the thrown weapon within %.0f ms; nothing held", whold::kArmMs);
    }
    if (!WeaponThrowGrip) {
        if (any) {
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("weaponhold: [GRIPTHROW] weapon_throw_grip is 0 - the hold is cleared; every select passes");
        }
        return;
    }
    if (g_live || g_refused) { return; }
    const ULONGLONG now = GetTickCount64();
    if (g_lastTry && now - g_lastTry < 1000) { return; }
    g_lastTry = now;
    TryInstall();
}

bool WeaponHoldLive() { return g_live != 0; }

bool WeaponHoldArmed()
{
    AcquireSRWLockShared(&g_lock);
    const bool a = g_hold.Armed();
    ReleaseSRWLockShared(&g_lock);
    return a;
}

}  // namespace dlvr
