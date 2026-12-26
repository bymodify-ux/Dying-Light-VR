// LEFT-HAND GUN FIRING - research build (test vest-20; Jay after test 18: "left hand gun use does not work ... We need to remap the
// trigger use for utilities so that I can fire a gun with my left hand").
//
// WHAT THE GAME HAS (OUR gamedll 97046bba, read with capstone 2026-12-12):
//   - PlayerDI + 0xC18 = WeaponFireControllerRight (slot +0x158 = 0), PlayerDI + 0xC20 = WeaponFireControllerLeft (slot 1). Both
//     share ONE vtable layout (the three classes' first 34 slots are identical); only the slot differs.
//   - Slot 22 (+0xB0) = +D9F890, the controller's action handler: (this, int action, float value, bool r9). It returns at once when
//     the controller's +0x10 (active) is 0. Actions: 0x15 = reload start (+DA6E00), 0x8B value 1.0 = FIRE (+DA4680(this, 1, 0) after
//     the state / rounds checks), 0xA0 / 0xA1 = the trigger held flag (+0x2B0 = value > 0); 0xA1 then runs the AKIMBO chooser on
//     the RIGHT controller: when +BC1130(player) says both controllers are active and both slots hold an item, it fires whichever
//     controller is ready (+0x278 cooldown, then the fewer rounds) through +DA6CD0. When the akimbo test is false the handler fires
//     its OWN controller through +DA6CD0; a slot-1 controller with the akimbo test true only clears +0x4D (the right one fires it).
//   - +DA6CD0(ctrl) = the per-controller fire entry the chooser uses: state checks, then the shot (+DA0160) or a queued shot (+0x4C).
// So the engine has a dual-gun fire path. This file drives the LEFT controller from the left trigger, three ways (left_fire_mode),
// logging what each does, until the log shows which one fires the left gun cleanly.
#include "leftfire.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "handpass.h"      // M4: a gun held by its fore-end does not fire
#include "controllers.h"   // GetControllerTrigger, PulseController
#include "../common/padlayout_logic.h"   // StepGunPull
namespace dlvr {
void AimNoteLeftShot(unsigned ms);   // aimhook.cpp - fallback window when the Shoot thunk is not in
// aimhook.cpp test 29: shots fired so far by each hand's fire controller (one per Shoot call, counted inside Shoot itself), and the
// controller of each hand's last shot. False = the Shoot thunk is not installed (counts stay 0).
bool AimShotCounts(long long out[2], uintptr_t wfcOut[2]);
}
#include "costw.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

int LeftFireMode = 1;
bool LeftReloadTap = true;

namespace {

constexpr size_t kCtlRightOff = 0xC18, kCtlLeftOff = 0xC20;
constexpr uintptr_t kFireEntryRva = 0xDA6CD0, kHandlerRva = 0xD9F890, kAkimboRva = 0xBC1130;
const unsigned char kFireEntryHead[9] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0xD9 };
const unsigned char kHandlerHead[11] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x57 };
const unsigned char kAkimboHead[6] = { 0x80, 0x79, 0x50, 0x00, 0x75, 0x08 };

using FireEntryFn = void(__fastcall*)(uintptr_t ctrl);
using HandlerFn = void(__fastcall*)(uintptr_t ctrl, int action, float value, bool flag);
using AkimboFn = bool(__fastcall*)(uintptr_t player);

int g_resolved = 0;   // 0 not tried, 1 ok, -1 refused
FireEntryFn g_fire = nullptr;
HandlerFn g_handler = nullptr;
AkimboFn g_akimbo = nullptr;

bool HeadOk(uintptr_t at, const unsigned char* want, size_t n)
{
    __try { return memcmp(reinterpret_cast<const void*>(at), want, n) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Resolve()
{
    if (g_resolved) { return g_resolved > 0; }
    const uintptr_t gd = reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!gd) { return false; }
    const bool a = HeadOk(gd + kFireEntryRva, kFireEntryHead, sizeof(kFireEntryHead));
    const bool b = HeadOk(gd + kHandlerRva, kHandlerHead, sizeof(kHandlerHead));
    const bool c = HeadOk(gd + kAkimboRva, kAkimboHead, sizeof(kAkimboHead));
    if (!a || !b || !c) {
        g_resolved = -1;
        LOG("[LEFT-FIRE] REFUSED for this launch: the game's code is not the build this was read from (fire entry %d, handler %d, "
            "akimbo test %d) - left-hand firing stays off", a, b, c);
        return false;
    }
    g_fire = reinterpret_cast<FireEntryFn>(gd + kFireEntryRva);
    g_handler = reinterpret_cast<HandlerFn>(gd + kHandlerRva);
    g_akimbo = reinterpret_cast<AkimboFn>(gd + kAkimboRva);
    g_resolved = 1;
    LOG("[LEFT-FIRE] resolved: fire entry +%zX, action handler +%zX, akimbo test +%zX", static_cast<size_t>(kFireEntryRva),
        static_cast<size_t>(kHandlerRva), static_cast<size_t>(kAkimboRva));
    return true;
}

template <class T> bool Rd(uintptr_t a, T& out)
{
    __try { out = *reinterpret_cast<const T*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct CtlView {
    uintptr_t ctl = 0, item = 0;
    unsigned char active = 0, queued = 0, held = 0;
    int state = -1, slot = -1, phase = -1, rounds = -1;
    float cool = 0.0f;
};

// The controller's fields the handler and the fire entry read (+0x10 active, +0x20 state, +0x48 shot phase, +0x4C queued shot,
// +0x158 slot, +0x278 cooldown, +0x2B0 trigger held) and the item in its slot (player vfunc +0x798(slot), item +0x40 = rounds).
CtlView View(uintptr_t player, size_t off)
{
    CtlView v;
    if (!Rd(player + off, v.ctl) || !v.ctl) { return v; }
    Rd(v.ctl + 0x10, v.active);
    Rd(v.ctl + 0x20, v.state);
    Rd(v.ctl + 0x48, v.phase);
    Rd(v.ctl + 0x4C, v.queued);
    Rd(v.ctl + 0x158, v.slot);
    Rd(v.ctl + 0x278, v.cool);
    Rd(v.ctl + 0x2B0, v.held);
    __try {
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(player);
        using SlotItemFn = uintptr_t(__fastcall*)(uintptr_t, int);
        if (vt && vt[0x798 / 8] && v.slot >= 0 && v.slot <= 1) {
            v.item = reinterpret_cast<SlotItemFn>(vt[0x798 / 8])(player, v.slot);
            if (v.item) { v.rounds = *reinterpret_cast<const int*>(v.item + 0x40); }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { v.item = 0; }
    return v;
}

void Say(const char* what, const CtlView& v)
{
    LOG("[LEFT-FIRE] %s | left ctl %p active %u state %d slot %d phase %d queued %u held %u cooldown %.3f | slot item %p rounds %d", what,
        reinterpret_cast<void*>(v.ctl), v.active, v.state, v.slot, v.phase, v.queued, v.held, v.cool, reinterpret_cast<void*>(v.item),
        v.rounds);
}

bool CallFire(uintptr_t ctl)
{
    __try { g_fire(ctl); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallHandler(uintptr_t ctl, int action, float value)
{
    __try { g_handler(ctl, action, value, false); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int CallAkimbo(uintptr_t player)
{
    __try { return g_akimbo(player) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

volatile LONG g_reloadReq = 0;
bool g_wasPulled = false;

void SetHeld(uintptr_t ctl, unsigned char on)
{
    __try { *reinterpret_cast<volatile unsigned char*>(ctl + 0x2B0) = on; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
uintptr_t g_activated = 0;   // the left controller WE activated (slot 18) - deactivated (slot 19) when the left gun goes

// Test vest-23 (test 22's log: the first press fired - rounds 2 -> 1 - then the controller stayed in state 2 / phase 2 / queued: its +0x10
// "active" was 0, so the game never updated it and the shot never finished). The controller's own Activate (vtable slot 18, +D9F370:
// active = 1, registered in the player's controller table +0xB98) when a gun is in the left hand; its Deactivate (slot 19, +D9F830)
// when it leaves. Only a controller we activated is deactivated.
bool CallSlot(uintptr_t ctl, int slot)
{
    __try {
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(ctl);
        reinterpret_cast<void(__fastcall*)(uintptr_t)>(vt[slot])(ctl);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t g_watchCtl = 0;
int g_watchRounds = -1;
long long g_watchShots[2] = {};   // test 29: AimShotCounts at the press
float g_watchCool = 0.0f;         // test 32 plan P2.2: the left controller's cooldown (+0x278) at the press
long long g_seenShots[2] = { -1, -1 };
int g_shotLines = 0;
ULONGLONG g_watchUntil = 0;
int g_lines = 0;

}  // namespace

void LeftReloadRequest() { InterlockedExchange(&g_reloadReq, 1); }

void LeftFireTick(uintptr_t player, bool leftGun)
{
    COSTW("LeftFire");
    // Test vest-22: the D-pad-left tap with a gun in the left hand -> the LEFT controller's reload start (action 0x15, value 1.0, the
    // handler's own route to +DA6E00) - the game's own reload for that gun.
    if (InterlockedExchange(&g_reloadReq, 0) && leftGun && Resolve()) {
        const CtlView v = View(player, kCtlLeftOff);
        if (v.ctl) {
            const bool ok = CallHandler(v.ctl, 0x15, 1.0f);
            const CtlView a = View(player, kCtlLeftOff);
            char what[160];
            sprintf_s(what, "left gun RELOAD (D-pad left tap) -> reload action 0x15 %s | state %d -> %d", ok ? "sent" : "*** FAULTED ***",
                      v.state, a.state);
            Say(what, a);
            if (ok) { PulseController(kLeftHand, 0.4f, 30); }
        }
    }
    if (LeftFireMode > 0 && Resolve()) {
        uintptr_t ctl = 0;
        Rd(player + kCtlLeftOff, ctl);
        if (leftGun && ctl && !g_activated) {
            unsigned char act = 1;
            Rd(ctl + 0x10, act);
            if (!act) {
                const bool ok = CallSlot(ctl, 18);
                if (ok) { g_activated = ctl; }
                const CtlView v = View(player, kCtlLeftOff);
                Say(ok ? "a gun is in the left hand: the LEFT fire controller ACTIVATED (its slot 18)" : "*** the left controller's Activate FAULTED ***", v);
            }
        } else if ((!leftGun || ctl != g_activated) && g_activated) {
            const uintptr_t was = g_activated;
            g_activated = 0;
            if (ctl == was) {
                const bool ok = CallSlot(was, 19);
                const CtlView v = View(player, kCtlLeftOff);
                Say(ok ? "the left gun left the hand: the LEFT fire controller DEACTIVATED (its slot 19)" : "*** Deactivate FAULTED ***", v);
            }
        }
    }
    float t = 0.0f;
    const bool read = GetControllerTrigger(kLeftHand, t);
    static padlayout::GunPull s_mine;     // a pull that began before the gun was in this hand (the grapple's, the headlamp's) is no shot
    const bool mine = padlayout::StepGunPull(s_mine, leftGun && !HandPassTriggerDead(1), read ? t : 0.0f);
    const bool pulled = mine && LeftFireMode > 0 && read && t > (g_wasPulled ? 0.35f : 0.6f);
    const bool press = pulled && !g_wasPulled, release = !pulled && g_wasPulled;
    g_wasPulled = pulled;
    const ULONGLONG now = GetTickCount64();
    // Test 29 (test 28d had infinite ammo on, so "rounds 15 -> 15" proved nothing): the proof of a shot is the game's own Shoot call,
    // counted per fire controller (aimhook's Shoot thunk). Every shot fired while a gun is in the left hand gets one line naming
    // the controller that fired it - a RIGHT-controller shot during a left press is the akimbo chooser firing the wrong gun.
    long long shots[2] = {};
    uintptr_t shotWfc[2] = {};
    const bool counting = AimShotCounts(shots, shotWfc);
    if (counting && leftGun) {
        for (int h = 0; h < 2; ++h) {
            if (g_seenShots[h] >= 0 && shots[h] > g_seenShots[h] && g_shotLines < 300) {
                ++g_shotLines;
                uintptr_t lc = 0;
                Rd(player + kCtlLeftOff, lc);
                LOG("[LEFT-FIRE] SHOT by the %s fire controller %p (%s) | shot #%lld of that hand | left trigger %s | shot origin + aim "
                    "follow that hand's barrel",
                    h ? "LEFT" : "RIGHT", reinterpret_cast<void*>(shotWfc[h]),
                    shotWfc[h] == lc ? "= PlayerDI+0xC20, the left one" : h ? "*** not PlayerDI+0xC20 ***" : "PlayerDI+0xC18 side",
                    shots[h], pulled ? "PULLED" : "released");
            }
        }
    }
    g_seenShots[0] = shots[0];
    g_seenShots[1] = shots[1];
    if (g_watchUntil && now >= g_watchUntil) {   // ~300 ms after a press: did the LEFT controller shoot?
        g_watchUntil = 0;
        if (g_lines < 200) {
            ++g_lines;
            const CtlView v = View(player, kCtlLeftOff);
            const long long dl = shots[1] - g_watchShots[1], dr = shots[0] - g_watchShots[0];
            char what[320];
            // Test 32 plan P2.2 (test 31: 2 NOT FIRED, both with cooldown 1.1 s - the crossbow's reload): a press while the gun's own
            // cooldown runs is the game refusing a shot it cannot fire yet (a crossbow reloading, a pump / bolt cycling), not a lost
            // press - named as that. 0.05 s: the frame-length tail a semi-auto's cooldown leaves.
            const bool cycling = dl <= 0 && dr <= 0 && (g_watchCool > 0.05f || v.cool > 0.05f);
            char cyc[192];
            sprintf_s(cyc, "not fired: the gun was still cycling / reloading (cooldown %.2f s at the press) - the game's own wait",
                      g_watchCool > v.cool ? g_watchCool : v.cool);
            if (counting) {
                sprintf_s(what, "300 ms after the press: LEFT controller shots +%lld, RIGHT controller shots +%lld (%s) | rounds %d -> %d "
                          "(infinite ammo keeps them)", dl, dr,
                          dl > 0 ? (dr > 0 ? "LEFT FIRED - but the RIGHT gun fired too" : "LEFT FIRED")
                                 : (dr > 0 ? "*** the RIGHT gun fired instead ***" : cycling ? cyc : "*** NOT FIRED ***"),
                          g_watchRounds, v.rounds);
            } else {
                sprintf_s(what, "300 ms after the press: rounds %d -> %d (%s) - no Shoot thunk, so with infinite ammo this proves nothing",
                          g_watchRounds, v.rounds,
                          v.rounds >= 0 && g_watchRounds >= 0 ? (v.rounds < g_watchRounds ? "FIRED" : "NOT FIRED?") : "unreadable");
            }
            Say(what, v);
        }
    }
    // Test vest-23: while the trigger stays pulled, the shot window stays open (an automatic gun's later rounds start at the left
    // barrel too) and the controller's own trigger-held byte +0x2B0 stays set - with the controller now ACTIVE the game's update runs
    // an automatic weapon's repeat from it, as for the right trigger.
    if (pulled) { AimNoteLeftShot(250); }
    if (!press && !release) { return; }
    if (!Resolve()) { return; }
    const CtlView v = View(player, kCtlLeftOff);
    if (!v.ctl) {
        if (g_lines < 200) { ++g_lines; LOG("[LEFT-FIRE] left trigger: no left fire controller (PlayerDI + 0xC20 null)"); }
        return;
    }
    if (press) {
        const CtlView r = View(player, kCtlRightOff);
        const int ak = CallAkimbo(player);
        if (g_lines < 200) {
            ++g_lines;
            char what[200];
            sprintf_s(what, "left trigger PRESSED, mode %d (%s) | right ctl active %u slot item %p rounds %d | engine akimbo test %d",
                      LeftFireMode, LeftFireMode == 1 ? "fire entry" : LeftFireMode == 2 ? "fire action 0x8B" : "trigger action 0xA1",
                      r.active, reinterpret_cast<void*>(r.item), r.rounds, ak);
            Say(what, v);
        }
        bool ok = false;
        AimNoteLeftShot(250);
        if (LeftFireMode == 1) { ok = CallFire(v.ctl); }
        else if (LeftFireMode == 2) { ok = CallHandler(v.ctl, 0x8B, 1.0f); }
        else { ok = CallHandler(v.ctl, 0xA1, 1.0f); }   // not akimbo: the handler fires its own controller (+DA6CD0); else it waits
        if (!ok) {
            LeftFireMode = 0;
            LOG("[LEFT-FIRE] *** the game call FAULTED - left_fire_mode set to 0 for this launch ***");
            return;
        }
        if (LeftFireMode == 1) { SetHeld(v.ctl, 1); }
        PulseController(kLeftHand, 0.5f, 30);
        g_watchCtl = v.ctl;
        g_watchRounds = v.rounds;
        g_watchShots[0] = shots[0];
        g_watchShots[1] = shots[1];
        g_watchCool = v.cool;
        g_watchUntil = now + 300;
    } else if (LeftFireMode == 3) {
        CallHandler(v.ctl, 0xA1, 0.0f);   // the trigger held flag back off
    } else if (LeftFireMode == 1) {
        SetHeld(v.ctl, 0);
    }
}

}  // namespace dlvr
