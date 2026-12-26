// CHEATS - the Cheats tab's game side (plan docs/superpowers/plans/2026-12-04-cheats-tab.md; spec
// docs/superpowers/specs/2026-12-04-cheats-tab-design.md; traces docs/traces/20261205_1117_cheats_tab_shell.md (the shell) and
// docs/traces/20261205_1145_cheats_rows.md (the rows)). The tab itself is drawn in overlay.cpp (DrawCheatsTab).
//
// Every row: one applier Cheat<Row>Tick(allowed), called from CheatsTick() only (game thread, boneblend.cpp playertail::HookTail -
// beside PushGrabTick when the rig runs, right after the game's tail when it does not). Independent of diag_bone_blend_probe
// (trace 20261205_1510: the hook is installed before the probe's gate).
// Driven by cheats::Step: apply on the rise, put back the kept original on the fall (switch off OR co-op). A stale target (player /
// controller / lock / level gone or changed) = no write to it, one log line. Every state change logs one [CHEAT] line.
// Sources: ENGINE_ARCHITECTURE "### CHEATS" rounds 1-3 + the trace's STATIC FACTS (our gamedll 97046bba, engine e9fbfc2c).
#include "cheats.h"
#include "xpwatch.h"  // XP1: XpWatchTick, log only
#include "reload.h"   // A2: ReloadAmmoReserve

#include <windows.h>
#include <intrin.h>   // _ReturnAddress (the shoulder charge hook)

#include <cmath>
#include <cstdint>
#include <cstring>

#include "cheats_game.h"
#include "cheats_logic.h"
#include "blindprobe_logic.h"   // PHYSICS B1: the [BLIND] probe's caller key
#include "boneblend.h"      // InstallSingleGameDetour - the shared verify / suspend / commit path
#include "grapplerope.h"    // kRopeStateOff / kRopeTimeOff / kRopeLimitOff / kRopeHookOff / kRopeStatePull (trace 20261205_1510)
#include "../common/buildrva.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// [DEP: cheat_kick_mult] required-for=the kick boxes: kick force detour +D01B70 (every kind), damage vars 446 / 450 / 453, the shoulder charge hit +C4D920 (Task B10; traces 20261205_1400 / 1430 / 1540)  flat-safe=yes  site=UNTRACED
int CheatKickMult = 0;
// [DEP: cheat_god_mode] required-for=god mode, the health top-up (Task B1)  flat-safe=yes  site=UNTRACED
bool CheatGodMode = false;
// [DEP: cheat_unlimited_ammo] required-for=the game's UnlimitedAmmoMode byte (Task B2)  flat-safe=yes  site=UNTRACED
bool CheatUnlimitedAmmo = false;
bool CheatBottomlessMag = false;
// [DEP: cheat_infinite_durability] required-for=ItemParams DurabilityMul 1,000,000 (Task B6)  flat-safe=yes  site=UNTRACED
bool CheatInfiniteDurability = false;
// [DEP: cheat_unlimited_fuel] required-for=the buggy's unlimited-fuel byte (Task B3)  flat-safe=yes  site=UNTRACED
bool CheatUnlimitedFuel = false;
// [DEP: cheat_unlimited_lockpicks] required-for=the lock's m_UnlimitedLockpicks during the minigame (Task B4)  flat-safe=yes  site=UNTRACED
bool CheatUnlimitedLockpicks = false;
// [DEP: cheat_invisible] required-for=PlayerDI slot 289 answer (Task B5)  flat-safe=yes  site=UNTRACED
bool CheatInvisible = false;
// [DEP: cheat_grapple_range] required-for=var 73 ThrowHookRopeLength + var 87 RopeLocomotionVelocity x3 (Task B8; trace 20261205_1400)  flat-safe=yes  site=UNTRACED
bool CheatGrappleRange = false;
// [DEP: cheat_grapple_no_cooldown] required-for=var 92 RopeMaxEnergy 0 (Task B9)  flat-safe=yes  site=UNTRACED
bool CheatGrappleNoCooldown = false;
// [DEP: cheat_low_gravity] required-for=the engine's non-default (moon) gravity, types 1 + 2 (Task B11)  flat-safe=yes  site=UNTRACED
bool CheatLowGravity = false;

namespace {

namespace cg = cheatgame;
using cheats::Applied;
using cheats::Step;

// The session chain, as pushgrab.cpp:119-122 / :288-305 reads it (Mac SessionDI::IsSinglePlayer, comparison only).
constexpr uintptr_t kGameDiRva = 0x1C16348;      // qword GameDI
constexpr size_t kSessionOff = 0x540;            // GameDI + 0x540 -> the session
constexpr size_t kSessionSoloOff = 0xD0;         // session dword +0xD0 == 0 = single player
constexpr uintptr_t kSessionVtRva[3] = { 0x14B8BA0, 0x14B5980, 0x14B4AA8 };   // SessionDI, SessionCooperativeDI, SessionCooperative

// --- gamedll (Steam RVAs; every one has an EGL row, tools/egl_allowlist.tsv "cheats.cpp") ---
constexpr uintptr_t kSetHealthRva   = 0xBAE690;    // IPlayerCheat slot 4 SetHealth(pc, float, bool)
constexpr uintptr_t kMaxHealthRva   = 0xBA7170;    // PlayerDI vt slot 41 (+0x148) max health (player, -1)
constexpr uintptr_t kHiddenRva      = 0xBB3B10;    // PlayerDI vt slot 289 "hidden from this AI"
constexpr uintptr_t kPlayerVtRva    = 0x1702C80;   // PlayerDI primary vtable
constexpr uintptr_t kDifficultyRva  = 0x1D072B0;   // the difficulty singleton (static object)
constexpr uintptr_t kFuelRva        = 0x1C15E0A;   // Unlimited Fuel byte
constexpr uintptr_t kItemParamsRva  = 0x1BB0098;   // ItemParams default block
constexpr uintptr_t kGiveMoneyRva   = 0xBBB1B0;    // give money (player, amount, 1, 0)
constexpr uintptr_t kMagDecRva      = 0xDA181D;    // Shoot +DA0160: `ff ca` dec edx = the clip count - 1 (trace 20261205_1240)

constexpr size_t kPcOff          = 0x8F8;   // PlayerDI + 2296 = the IPlayerCheat sub-object
constexpr size_t kHealthOff      = 0x125C;  // PlayerDI + 4700 = pc + 2404 = health
constexpr size_t kSlotSetHealth  = 4;
constexpr size_t kSlotMaxHealth  = 41;
constexpr size_t kSlotHidden     = 289;
constexpr size_t kAmmoModeOff    = 5553;    // difficulty + 5553 UnlimitedAmmoMode
constexpr size_t kItemMapOff     = 684 * 8; // difficulty qword 684 = the ItemParams map root
constexpr size_t kDurabilityOff  = 8;       // ItemParams + 8 DurabilityMul
constexpr size_t kLockActiveOff  = 16;      // LockpickController + 16 active
constexpr size_t kLockLockOff    = 96;      // LockpickController + 96 the ITriggerLock
constexpr size_t kRopeDepleted   = 68;      // RopeController + 68 the depleted byte
constexpr size_t kGsObjectOff    = 40;      // PlayerDI + 40 = IGSObject (SetHealth :32 a1-2256)
constexpr int kVarRopeLength     = 73;      // ThrowHookRopeLength
constexpr int kVarRopeMaxEnergy  = 92;      // RopeMaxEnergy
constexpr int kVarRopeSpeed      = 87;      // RopeLocomotionVelocity - read only by +D777D0 (the pull speed)  (trace 20261205_1400)
constexpr int kVarKickDamage     = 446;     // KickBaseDamageMul      - read only by the kick damage +D01C60
constexpr int kVarAirKickDamage  = 450;     // AirKickBaseDamageMul   - read only by the kick damage +D01C60
constexpr int kVarDropKickDamage = 453;     // WrestlingKickBaseDamageMul - the dropkick's damage, +D01C60 kind 5 (trace 20261205_1540)
// The rope controller's state / time / limit / hook offsets and kRopeStatePull: grapplerope.h (shared with grapplerope.cpp).
constexpr int    kRopeStateThrow = 2;       // the hook in flight (+D74E1A / +D77AA4; trace 20261205_1430)
constexpr uintptr_t kKickForceRva = 0xD01B70;   // the kick force: item vt[2520] / var 452 (air) / var 455 (dropkick)
const unsigned char kKickForceBytes[16] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x49, 0x50, 0x48, 0x85, 0xC9 };
// The hit function (trace 20261205_1540): force a7 < 0 = the item's vt[2520]. The shoulder charge's call returns to kRamRetRva.
constexpr uintptr_t kHitRva    = 0xC4D920;
constexpr uintptr_t kRamRetRva = 0xD02748;   // +D023E0's `call +C4D920` at +D02743 (e8 d8 b1 f4 ff)
const unsigned char kHitBytes[15] = { 0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x4C, 0x89, 0x40, 0x18, 0x48, 0x89, 0x48, 0x08 };
constexpr size_t kForceSlotOff = 2520;      // vt[2520] = the item's force (+C4D920 :271)
constexpr const char* kWorldPosExport = "?GetWorldPosition@IControlObject@@QEBA?AVvec3@@XZ";   // engine; on player + 0x18

using SetHealthFn = void(__fastcall*)(void* pc, float health, char kill);
using MaxHealthFn = float(__fastcall*)(void* player, unsigned int which);
using HiddenFn    = char(__fastcall*)(void* player, void* ai, char flag);
using GiveMoneyFn = void(__fastcall*)(void* player, unsigned int amount, unsigned int a3, char a4);
using GetLevelFn  = void*(__fastcall*)(const void* gsObject);
using SetGravFn   = void(__fastcall*)(void* level, int type, const float* v);
using GravEnFn    = void(__fastcall*)(void* level, bool on);

uintptr_t Gd(uintptr_t rva) { return cg::GameBase() + ::dlvr::buildrva::Gd(rva); }

// One line per state change; a refusal names what was missing, once per distinct reason (the pointer compare).
void Refuse(const char* row, const char*& last, const char* why)
{
    if (last == why) { return; }
    last = why;
    // [PROBE: CHEAT] gate=cheat_god_mode  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] %s REFUSED - %s", row, why);
}

// --- B1 god mode --------------------------------------------------------------------------------------------------------------
// COST while ON: 2 guarded reads + 2 vtable reads + 1 virtual call (max) per update; SetHealth only when below max. Off: one bool.
Applied g_god{};
const char* g_godWhy = nullptr;
long g_godTopUps = 0;
void CheatGodTick(bool allowed)
{
    const Applied next = Step(g_god, CheatGodMode, allowed);
    if (next.restored) {
        // [PROBE: CHEAT] gate=cheat_god_mode  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] god OFF (%s) - %ld top-ups; health left as is", allowed ? "switched off" : "co-op", g_godTopUps);
    }
    if (!next.on) { g_god = next; return; }
    const uintptr_t pl = cg::LocalPlayer();
    uintptr_t vt = 0, pcVt = 0, maxFn = 0, setFn = 0;
    if (!pl) { Refuse("god", g_godWhy, "no local player"); g_god = { false, false }; return; }
    if (!cg::ReadPtr(pl, vt) || !cg::ReadPtr(vt + 8 * kSlotMaxHealth, maxFn) || maxFn != Gd(kMaxHealthRva)) {
        Refuse("god", g_godWhy, "player vtable slot 41 is not the max-health getter"); g_god = { false, false }; return;
    }
    if (!cg::ReadPtr(pl + kPcOff, pcVt) || !cg::ReadPtr(pcVt + 8 * kSlotSetHealth, setFn) || setFn != Gd(kSetHealthRva)) {
        Refuse("god", g_godWhy, "IPlayerCheat slot 4 is not SetHealth"); g_god = { false, false }; return;
    }
    if (!g_god.on) {
        g_godWhy = nullptr;
        // [PROBE: CHEAT] gate=cheat_god_mode  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] god ON - player %p", reinterpret_cast<void*>(pl));
    }
    g_god = next;
    float health = 0.0f, maxH = 0.0f;
    if (!cg::ReadF32(pl + kHealthOff, health)) { return; }
    __try { maxH = reinterpret_cast<MaxHealthFn>(maxFn)(reinterpret_cast<void*>(pl), 0xFFFFFFFFu); }
    __except (EXCEPTION_EXECUTE_HANDLER) { maxH = NAN; }
    if (!cheats::NeedsTopUp(health, maxH)) { return; }
    __try { reinterpret_cast<SetHealthFn>(setFn)(reinterpret_cast<void*>(pl + kPcOff), maxH, 0); ++g_godTopUps; }
    __except (EXCEPTION_EXECUTE_HANDLER) { Refuse("god", g_godWhy, "SetHealth faulted"); }
}

// --- PHYSICS S3: a sharp tip hurts the player (cheats.h CheatsHurtPlayer) ---------------------------------------------------
bool HurtPlayerImpl(float amount, float* before, float* after, const char** why)
{
    const char* w = nullptr;
    if (before) { *before = -1.0f; }
    if (after) { *after = -1.0f; }
    const uintptr_t pl = cg::LocalPlayer();
    uintptr_t pcVt = 0, setFn = 0;
    float health = 0.0f;
    if (!(amount > 0.0f) || !std::isfinite(amount)) { w = "no damage"; }
    else if (CheatGodMode) { w = "god mode is on"; }
    else if (!pl) { w = "no local player"; }
    else if (!cg::ReadPtr(pl + kPcOff, pcVt) || !cg::ReadPtr(pcVt + 8 * kSlotSetHealth, setFn) || setFn != Gd(kSetHealthRva)) {
        w = "IPlayerCheat slot 4 is not SetHealth";
    } else if (!cg::ReadF32(pl + kHealthOff, health) || !std::isfinite(health)) {
        w = "health unreadable";
    } else if (health <= 1.0f) {
        w = "health already at 1";
    }
    if (w) { if (why) { *why = w; } return false; }
    const float next = health - amount > 1.0f ? health - amount : 1.0f;
    __try { reinterpret_cast<SetHealthFn>(setFn)(reinterpret_cast<void*>(pl + kPcOff), next, 0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (why) { *why = "SetHealth faulted"; } return false; }
    if (before) { *before = health; }
    if (after) { float h2 = next; cg::ReadF32(pl + kHealthOff, h2); *after = h2; }
    return true;
}

// --- B2 / B3: a game byte held at 1 -------------------------------------------------------------------------------------------
// COST while ON: one guarded byte read per update (+ a write when the game changed it). Off: one bool.
struct ByteRow {
    const char* name;
    Applied st;
    uintptr_t addr;
    unsigned char orig;
    long rewrites;
    const char* why;
};
ByteRow g_ammo{ "ammo", {}, 0, 0, 0, nullptr };
ByteRow g_fuel{ "fuel", {}, 0, 0, 0, nullptr };
void ByteRowTick(ByteRow& r, bool wanted, bool allowed, uintptr_t addr)
{
    const Applied next = Step(r.st, wanted, allowed);
    if (next.restored) {
        const bool ok = cg::WriteU8(r.addr, r.orig);
        // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] %s OFF (%s) - original %u written back %s; %ld re-writes while on", r.name,
            allowed ? "switched off" : "co-op", r.orig, ok ? "ok" : "FAULTED", r.rewrites);
    }
    if (!next.on) { r.st = next; return; }
    unsigned char live = 0;
    if (!r.st.on) {
        if (!cg::ReadU8(addr, live)) { Refuse(r.name, r.why, "the byte is unreadable"); r.st = { false, false }; return; }
        r.addr = addr; r.orig = live; r.rewrites = 0; r.why = nullptr;
        cg::WriteU8(addr, 1);
        r.st = next;
        // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] %s ON - byte %p was %u, now 1", r.name, reinterpret_cast<void*>(addr), live);
        return;
    }
    if (cg::ReadU8(r.addr, live) && live != 1) { cg::WriteU8(r.addr, 1); ++r.rewrites; }
}
// RUN CH1 fix (trace 20261205_1240) - Jay: "it's restoring the 'ammo in reserve' not the actual mag amount". The mode byte above
// spares the reserve only; Shoot +DA0160 always takes one from the clip (+DA181D `ff ca` dec edx, then +6F2EC0 writes the count).
// While the row is ON that instruction is `66 90` (one 2-byte nop): the count is written back unchanged. Shoot is reached only from
// WeaponFireController (a PlayerDI module), so no AI shooter is affected; co-op restores like every row.
// COST: two bool compares per update; the two bytes are read + written on each ON / OFF change only.
bool g_magOn = false;
bool g_magBlocked = false;   // refused / failed while ON: no retry until the row goes OFF
bool WriteCode2(uintptr_t at, unsigned char b0, unsigned char b1)
{
    DWORD old = 0, unused = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), 2, PAGE_EXECUTE_READWRITE, &old)) { return false; }
    __try {
        // one 16-bit store; both bytes lie in one cache line on both builds (+DA181D / EGL +DA0CBD), and Shoot runs on the game
        // thread like this tick
        *reinterpret_cast<volatile unsigned short*>(at) = static_cast<unsigned short>(b0 | (b1 << 8));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        VirtualProtect(reinterpret_cast<void*>(at), 2, old, &unused);
        return false;
    }
    VirtualProtect(reinterpret_cast<void*>(at), 2, old, &unused);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), 2);
    return true;
}
void CheatMagTick(bool on, bool allowed)
{
    if (!on) { g_magBlocked = false; }
    if (on == g_magOn || (on && g_magBlocked)) { return; }
    const uintptr_t at = Gd(kMagDecRva);
    unsigned char b0 = 0, b1 = 0;
    const bool read = cg::ReadU8(at, b0) && cg::ReadU8(at + 1, b1);
    const int st = read ? cheats::MagSiteState(b0, b1) : -1;
    if (!on) {
        const bool ok = st == 1 && WriteCode2(at, 0xFF, 0xCA);
        g_magOn = false;
        // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] ammo clip OFF (%s) - +DA181D %02X %02X -> %s", allowed ? "switched off" : "co-op", b0, b1,
            ok ? "ff ca written back (the clip counts down again)" : "*** NOT ours any more - left as found ***");
        return;
    }
    if (st != 0) {
        if (st == 1) { g_magOn = true; } else { g_magBlocked = true; }   // `66 90` already = ours (same process); else refuse once
        // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] ammo clip %s - +DA181D at %p reads %s%02X %02X (expected ff ca)", st == 1 ? "ON (already patched)" :
            "REFUSED", reinterpret_cast<void*>(at), read ? "" : "UNREADABLE ", b0, b1);
        return;
    }
    const bool ok = WriteCode2(at, 0x66, 0x90);
    unsigned char a0 = 0, a1 = 0;
    const bool back = ok && cg::ReadU8(at, a0) && cg::ReadU8(at + 1, a1) && cheats::MagSiteState(a0, a1) == 1;
    g_magOn = back;
    g_magBlocked = !back;   // failed once: no retry until OFF (the next OFF/ON pair tries again)
    // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] ammo clip %s - +DA181D at %p ff ca -> %02X %02X", back ? "ON (the clip no longer counts down)" :
        "*** WRITE FAILED ***", reinterpret_cast<void*>(at), a0, a1);
}
// A2 (test 4, Jay: "unlimited ammo does not mean unlimited ammo in the magazine. Instead, it means unlimited ammo in the inventory for
// that equipped gun. This way, the user still has to reload, grabbing mags off the belt"): the game's UnlimitedAmmoMode byte stays (it
// spares the reserve); the clip patch above is no longer applied (CheatMagTick(false) only writes `ff ca` back if this process had
// patched it), so the clip counts down. While ON the held guns' reserve is kept at >= 10 magazines (once a second - a gun picked up
// with an empty reserve gets mags on the belt); switched OFF by the player: exactly 3 magazines of each held gun (reload.cpp
// ReloadAmmoReserve). Co-op (not allowed) changes no counts.
constexpr int kAmmoOnMags = 10, kAmmoOffMags = 3;
void CheatAmmoTick(bool allowed)
{
    const bool was = g_ammo.st.on;
    ByteRowTick(g_ammo, CheatUnlimitedAmmo, allowed, Gd(kDifficultyRva) + kAmmoModeOff);
    // Jay 2026-12-18: "a bottomless mag function vs infinite ammo function. The bottomless mag will never require a reload while the
    // infinite ammo features our reload provision, but infinite inventory ammo." The clip patch is the bottomless magazine's alone.
    CheatMagTick(CheatBottomlessMag && allowed, allowed);
    static ULONGLONG s_keepAt = 0;
    const ULONGLONG now = GetTickCount64();
    if (g_ammo.st.on && now - s_keepAt >= 1000) {
        s_keepAt = now;
        ReloadAmmoReserve(kAmmoOnMags, true, "unlimited ammo on");
    } else if (was && !g_ammo.st.on && allowed) {
        const int n = ReloadAmmoReserve(kAmmoOffMags, false, "unlimited ammo switched off");
        // [PROBE: CHEAT] gate=cheat_unlimited_ammo  site=HEADSET  log-only=no
        LOG("cheats: [CHEAT] ammo OFF - the held guns' reserve set to %d magazines (%d gun(s) changed%s)", kAmmoOffMags, n < 0 ? 0 : n,
            n < 0 ? ", the reserve keeper is not ready" : "");
    }
}
void CheatFuelTick(bool allowed) { ByteRowTick(g_fuel, CheatUnlimitedFuel, allowed, Gd(kFuelRva)); }

// --- B6 infinite durability --------------------------------------------------------------------------------------------------
// COST while ON: one guarded float read per update (the default block). The map walk runs once, on the rise (<= 256 nodes).
constexpr int kMaxDurBlocks = 257;
struct DurSave { uintptr_t addr; float orig; };
DurSave g_dur[kMaxDurBlocks];
int g_durCount = 0;
Applied g_durSt{};
long g_durRewrites = 0;
const char* g_durWhy = nullptr;
int WalkItemMap(uintptr_t root, uintptr_t* out, int cap, bool& truncated)
{
    uintptr_t stack[64];
    int sp = 0, n = 0;
    if (root) { stack[sp++] = root; }
    while (sp > 0) {
        const uintptr_t node = stack[--sp];
        if (n >= cap) { truncated = true; break; }
        out[n++] = node - 36 + kDurabilityOff;   // entry block = node - 36 (+4298A0 :37-60); DurabilityMul at +8
        uintptr_t left = 0, right = 0;
        cg::ReadPtr(node, left);
        cg::ReadPtr(node + 16, right);
        if (left) { if (sp < 64) { stack[sp++] = left; } else { truncated = true; } }
        if (right) { if (sp < 64) { stack[sp++] = right; } else { truncated = true; } }
    }
    return n;
}
void CheatDurabilityTick(bool allowed)
{
    const Applied next = Step(g_durSt, CheatInfiniteDurability, allowed);
    if (next.restored) {
        int ok = 0;
        for (int i = 0; i < g_durCount; ++i) { ok += cg::WriteF32(g_dur[i].addr, g_dur[i].orig) ? 1 : 0; }
        // [PROBE: CHEAT] gate=cheat_infinite_durability  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] durability OFF (%s) - %d of %d blocks restored; %ld re-writes while on", allowed ? "switched off" : "co-op",
            ok, g_durCount, g_durRewrites);
        g_durCount = 0;
    }
    if (!next.on) { g_durSt = next; return; }
    const uintptr_t def = Gd(kItemParamsRva) + kDurabilityOff;
    float live = 0.0f;
    if (!g_durSt.on) {
        if (!cg::ReadF32(def, live)) { Refuse("durability", g_durWhy, "the default ItemParams block is unreadable"); return; }
        uintptr_t root = 0, nodes[kMaxDurBlocks - 1];
        bool truncated = false;
        cg::ReadPtr(Gd(kDifficultyRva) + kItemMapOff, root);
        const int n = WalkItemMap(root, nodes, kMaxDurBlocks - 1, truncated);
        g_durCount = 0;
        g_dur[g_durCount++] = { def, live };
        for (int i = 0; i < n; ++i) {
            float v = 0.0f;
            if (cg::ReadF32(nodes[i], v)) { g_dur[g_durCount++] = { nodes[i], v }; }
        }
        for (int i = 0; i < g_durCount; ++i) { cg::WriteF32(g_dur[i].addr, cheats::kInfiniteDurabilityMul); }
        g_durRewrites = 0; g_durWhy = nullptr;
        g_durSt = next;
        // [PROBE: CHEAT] gate=cheat_infinite_durability  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] durability ON - default block was %.3f, %d map entries%s; all set to %.0f", static_cast<double>(live),
            g_durCount - 1, truncated ? " (WALK TRUNCATED - more entries than the cap)" : "",
            static_cast<double>(cheats::kInfiniteDurabilityMul));
        return;
    }
    if (cg::ReadF32(def, live) && cheats::Reassert(live, cheats::kInfiniteDurabilityMul)) {
        cg::WriteF32(def, cheats::kInfiniteDurabilityMul); ++g_durRewrites;
    }
}

// --- B8 / B9 / B10: a player variable held at a target ------------------------------------------------------------------------
// COST while ON: VarSlot (up to 6 guarded loads + 1 virtual call) + 4 reads + compares per update. Off: one bool.
// The game recomputes a variable's value (+8) = (mul (+20) + 1) x base (+12) + add (+16) (the reference mod's +A78C0), so writing
// the value alone is undone (CH4: 446 / 450 1185 re-writes in 81 s; CH5: 73 / 87 36547 in 563 s). Every row (trace 20261205_1510)
// holds a TARGET - `want`, or the original x `mul` when mul > 0 - and writes base = VarBaseFor(target, add, mul) with the value the
// game's own recompute gives (== the target), re-asserted only when the base or the value drift (a skill changing add / mul gets a
// new base). The restore writes the original base back and the value the game would compute. slot = var + 8: base slot[1], add
// slot[2], mul slot[3].
struct VarRow {
    const char* name;
    int idx;
    float want;
    float mul;
    Applied st;
    float* slot;
    float orig;
    long rewrites;
    const char* why;
    float origBase;
    float target;
    float holdBase;
    float holdValue;
};
VarRow g_range{ "grapple range", kVarRopeLength, cheats::kGrappleRange, 0.0f, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
VarRow g_speed{ "grapple speed", kVarRopeSpeed, 0.0f, cheats::kGrappleSpeedMul, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
VarRow g_cool{ "grapple cooldown", kVarRopeMaxEnergy, 0.0f, 0.0f, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
VarRow g_kickDmg{ "kick damage", kVarKickDamage, 0.0f, 1.0f, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
VarRow g_kickAir{ "air kick damage", kVarAirKickDamage, 0.0f, 1.0f, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
VarRow g_kickDrop{ "dropkick damage", kVarDropKickDamage, 0.0f, 1.0f, {}, nullptr, 0.0f, 0, nullptr, 0.0f, 0.0f, 0.0f, 0.0f };
// Write base + value for `target` with the live add / mul. False = a read or write faulted.
bool HoldVar(float* slot, float target, float* baseOut, float* valueOut)
{
    const uintptr_t v = reinterpret_cast<uintptr_t>(slot);
    float add = 0.0f, mul = 0.0f;
    if (!cg::ReadF32(v + 8, add) || !cg::ReadF32(v + 12, mul)) { return false; }
    const float base = cheats::VarBaseFor(target, add, mul);
    const float value = cheats::VarRecompute(base, add, mul);
    *baseOut = base; *valueOut = value;
    return cg::WriteF32(v + 4, base) && cg::WriteF32(v, value);
}
// The restore: the original base, and the value the game's own recompute gives for it.
bool RestoreVar(float* slot, float base)
{
    const uintptr_t v = reinterpret_cast<uintptr_t>(slot);
    float add = 0.0f, mul = 0.0f;
    if (!cg::ReadF32(v + 8, add) || !cg::ReadF32(v + 12, mul)) { return false; }
    return cg::WriteF32(v + 4, base) && cg::WriteF32(v, cheats::VarRecompute(base, add, mul));
}
// Returns true on the step that applied (the rise, or a new slot after a player change).
bool VarRowTick(VarRow& r, bool wanted, bool allowed)
{
    const Applied next = Step(r.st, wanted, allowed);
    const uintptr_t pl = next.on || next.restored ? cg::LocalPlayer() : 0;
    float* const now = pl ? cg::VarSlot(pl, r.idx) : nullptr;
    if (next.restored) {
        const bool same = now && now == r.slot;
        const bool ok = same && RestoreVar(r.slot, r.origBase);
        // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] %s OFF (%s) - var %d original %.3f (base %.3f) %s; %ld re-writes while on", r.name,
            allowed ? "switched off" : "co-op", r.idx, static_cast<double>(r.orig), static_cast<double>(r.origBase),
            ok ? "written back" : (same ? "FAULTED" : "NOT written (stale: the player changed)"), r.rewrites);
        r.slot = nullptr;
    }
    if (!next.on) { r.st = next; return false; }
    if (!now) {
        // Held ON (a loading screen): keep the slot and its original - dropping them would make the next rise keep OUR value as the
        // "original". Not yet applied: refuse and try again next update.
        Refuse(r.name, r.why, r.st.on ? "no local player for now - holding the original" : "no local player or the variable is unresolved");
        return false;
    }
    const uintptr_t at = reinterpret_cast<uintptr_t>(now);
    float live = 0.0f, base = 0.0f;
    if (!r.st.on || now != r.slot) {
        if (!cg::ReadF32(at, live) || !cg::ReadF32(at + 4, base)) { Refuse(r.name, r.why, "the variable is unreadable"); return false; }
        const bool stale = r.st.on;
        r.slot = now; r.orig = live; r.origBase = base; r.rewrites = 0; r.why = nullptr;
        r.target = r.mul > 0.0f ? cheats::ScaledVar(live, r.mul) : r.want;
        const bool ok = HoldVar(now, r.target, &r.holdBase, &r.holdValue);
        r.st = { true, false };
        // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] %s ON%s - var %d at %p was %.3f (base %.3f), now %.3f (base %.3f)%s", r.name,
            stale ? " (new player - the old slot is stale)" : "", r.idx, static_cast<void*>(now), static_cast<double>(live),
            static_cast<double>(base), static_cast<double>(r.holdValue), static_cast<double>(r.holdBase), ok ? "" : " - WRITE FAULTED");
        return true;
    }
    if (cg::ReadF32(at, live) && cg::ReadF32(at + 4, base) &&
        (cheats::Reassert(base, r.holdBase) || cheats::Reassert(live, r.holdValue))) {
        HoldVar(r.slot, r.target, &r.holdBase, &r.holdValue); ++r.rewrites;
    }
    return false;
}
// RUN CH1 fix (trace 20261205_1240) - Jay: "there's a cutoff timer ... But the range itself does work". The game ends a pull when its
// time (+0x60) reaches its limit (+0x64, 3 s); a 1000 m pull needs longer. While the row is ON and the rope is in its pull, the
// limit is kept 1 s ahead as long as the player still closes on the hook (cheats_logic TrackPull); a stalled pull (a wall) gets no
// write and ends by the game's own limit, as without the cheat. Never lowers the limit (grapplerope's hold writes 1e6).
// COST while ON and in the pull only: one engine call (world position) + 7 guarded reads + at most one write per update.
using WorldPosFn = float*(__fastcall*)(void* control, float* out);
WorldPosFn g_worldPos = nullptr;
long g_worldPosTried = 0;
cheats::PullTrack g_pull{ -1.0f, 0.0f };
LARGE_INTEGER g_pullQpc{};
long g_pullHeld = 0;      // updates the limit was raised, this pull
bool g_pullSaid = false;  // the first raise of this pull is logged
bool PlayerPos(uintptr_t player, float out[3])
{
    if (!g_worldPosTried) {
        g_worldPosTried = 1;
        const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
        g_worldPos = en ? reinterpret_cast<WorldPosFn>(GetProcAddress(en, kWorldPosExport)) : nullptr;
        // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] grapple pull: GetWorldPosition %s", g_worldPos ? "resolved" : "*** NOT resolved - the pull keeps the game's limit ***");
    }
    if (!g_worldPos) { return false; }
    __try {
        alignas(16) float v[4] = {};
        g_worldPos(reinterpret_cast<void*>(player + 0x18), v);
        out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void PullEnd()
{
    if (g_pullSaid) {
        // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] grapple pull ended - its limit was raised on %ld update(s); %s", g_pullHeld,
            cheats::PullProgressing(g_pull) ? "still closing at the end (arrived / released)" : "it had STALLED (no 0.25 m closer in 1 s)");
    }
    g_pull = { -1.0f, 0.0f }; g_pullQpc.QuadPart = 0; g_pullHeld = 0; g_pullSaid = false;
}
// RUN CH4 fix (trace 20261205_1430 WRITE 4) - Jay: "a partial lockout with distance before it'll actually start pulling"; CH4 rope #3
// caught 91 m ~2-3 s after the tap. In the throw (state 2) the hook event sets the rope's deadline (+100) to FLT_MAX and the game
// waits for the hook; the reference mod (+A2ED0) expires it once the throw's own native deadline has passed, on a throw longer than
// 2 x the native rope length. Same here (cheats_logic LaunchStep), only while the range row is applied.
// COST in state 2 only: 3 guarded reads + one world-position call per update; at most one write per throw.
cheats::LaunchTrack g_launch{};
long g_launches = 0;
void CheatGrappleLaunchTick(uintptr_t pl, uintptr_t rc)
{
    float time = 0.0f, deadline = 0.0f, hook[3], pos[3];
    if (!cg::ReadF32(rc + kRopeTimeOff, time) || !cg::ReadF32(rc + kRopeLimitOff, deadline)) { return; }
    bool longThrow = false;
    float dist = 0.0f;
    if (cg::ReadF32(rc + kRopeHookOff, hook[0]) && cg::ReadF32(rc + kRopeHookOff + 4, hook[1]) &&
        cg::ReadF32(rc + kRopeHookOff + 8, hook[2]) && PlayerPos(pl, pos)) {
        const float d[3] = { hook[0] - pos[0], hook[1] - pos[1], hook[2] - pos[2] };
        dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        longThrow = g_range.orig > 0.0f && dist > 2.0f * g_range.orig;
    }
    const float write = cheats::LaunchStep(g_launch, time, deadline, longThrow);
    if (write < 0.0f) { return; }
    const bool ok = cg::WriteF32(rc + kRopeLimitOff, write);
    ++g_launches;
    // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] grapple launch #%ld - the hook wait expired %s at %.2f s into the throw (its native deadline %.2f s); target "
        "%.1f m, native rope %.1f m", g_launches, ok ? "ok" : "FAULTED", static_cast<double>(time), static_cast<double>(g_launch.native),
        static_cast<double>(dist), static_cast<double>(g_range.orig));
}
void CheatGrapplePullTick()
{
    const uintptr_t pl = cg::LocalPlayer();
    const uintptr_t rc = pl ? cg::RopeController(pl) : 0;
    unsigned char st8 = 0;
    int state = -1;
    if (rc && cg::ReadU8(rc + kRopeStateOff, st8)) { state = st8; }
    if (state == kRopeStateThrow) {
        CheatGrappleLaunchTick(pl, rc);
    } else {
        if (g_launch.sampled && g_launch.wasLong && !g_launch.fired) {
            // RUN CH5 (trace 20261205_1510 WRITE 3): a long throw that ended without a launch - say why, once per throw.
            // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
            LOG("cheats: [CHEAT] grapple launch not needed / not done - long throw left the throw state at %.2f s, now state %d | %s "
                "(first deadline %.2f s, native %.2f s, armed %d, waited %d)", static_cast<double>(g_launch.lastTime), state,
                !g_launch.waited ? "no hook wait (the game's own deadline caught it - no lockout)"
                                 : (!g_launch.armed ? "it WAITED but no native deadline was seen in 0.05..2.0 s by 0.25 s - NOT launched"
                                                    : "armed + waited but left before the native deadline + 0.1 s"),
                static_cast<double>(g_launch.firstDeadline), static_cast<double>(g_launch.native), g_launch.armed ? 1 : 0,
                g_launch.waited ? 1 : 0);
        }
        g_launch = {};
    }
    if (state != kRopeStatePull) { if (g_pull.best >= 0.0f || g_pullSaid) { PullEnd(); } return; }
    float pos[3], hook[3], inPull = 0.0f, limit = 0.0f;
    if (!PlayerPos(pl, pos) || !cg::ReadF32(rc + kRopeHookOff, hook[0]) || !cg::ReadF32(rc + kRopeHookOff + 4, hook[1]) ||
        !cg::ReadF32(rc + kRopeHookOff + 8, hook[2]) || !cg::ReadF32(rc + kRopeTimeOff, inPull) || !cg::ReadF32(rc + kRopeLimitOff, limit)) {
        return;
    }
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    QueryPerformanceFrequency(&f);
    const float dt = g_pullQpc.QuadPart ? static_cast<float>(static_cast<double>(q.QuadPart - g_pullQpc.QuadPart) / f.QuadPart) : 0.0f;
    g_pullQpc = q;
    const float d[3] = { hook[0] - pos[0], hook[1] - pos[1], hook[2] - pos[2] };
    g_pull = cheats::TrackPull(g_pull, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), dt);
    const float want = cheats::HeldPullLimit(inPull, limit, cheats::PullProgressing(g_pull));
    if (want <= limit) { return; }
    cg::WriteF32(rc + kRopeLimitOff, want);
    ++g_pullHeld;
    if (!g_pullSaid) {
        g_pullSaid = true;
        // [PROBE: CHEAT] gate=cheat_grapple_range  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] grapple pull held - %.1f m to the hook, %.2f s into the pull, its limit %.2f -> %.2f s (kept 1 s ahead "
            "while closing)", static_cast<double>(g_pull.best), static_cast<double>(inPull), static_cast<double>(limit),
            static_cast<double>(want));
    }
}
void CheatGrappleRangeTick(bool allowed)
{
    VarRowTick(g_range, CheatGrappleRange, allowed);
    VarRowTick(g_speed, CheatGrappleRange, allowed);   // RUN CH3 (trace 20261205_1400 WRITE 3): the pull speed x kGrappleSpeedMul
    if (g_range.st.on) { CheatGrapplePullTick(); } else if (g_pull.best >= 0.0f || g_pullSaid) { PullEnd(); }
}
void CheatGrappleCooldownTick(bool allowed)
{
    if (!VarRowTick(g_cool, CheatGrappleNoCooldown, allowed)) { return; }
    // An already-depleted rope keeps its gate shut until it refills: clear the depleted byte once, on the rise.
    const uintptr_t rc = cg::RopeController(cg::LocalPlayer());
    unsigned char dep = 0;
    if (rc && cg::ReadU8(rc + kRopeDepleted, dep) && dep) {
        const bool ok = cg::WriteU8(rc + kRopeDepleted, 0);
        // [PROBE: CHEAT] gate=cheat_grapple_no_cooldown  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] grapple cooldown - the rope was depleted; cleared %s", ok ? "ok" : "FAULTED");
    }
}

// --- B4 unlimited lockpicks ---------------------------------------------------------------------------------------------------
// COST while ON: LocalPlayer (4 loads) + the controller's active byte per update; on an active minigame 2 reads + a 5-entry compare.
Applied g_lpSt{};
uintptr_t g_lpLock = 0, g_lpVt = 0;
int g_lpOff = -1;
unsigned char g_lpOrig = 0;
const char* g_lpWhy = nullptr;
uintptr_t g_lpLoggedVt = 0;
void LockRestore(const char* why)
{
    if (!g_lpLock) { return; }
    uintptr_t vt = 0;
    const bool same = cg::ReadPtr(g_lpLock, vt) && vt == g_lpVt;
    const bool ok = same && cg::WriteU8(g_lpLock + static_cast<uintptr_t>(g_lpOff), g_lpOrig);
    // [PROBE: CHEAT] gate=cheat_unlimited_lockpicks  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] lockpicks %s - lock %p byte +%d original %u %s", why, reinterpret_cast<void*>(g_lpLock), g_lpOff, g_lpOrig,
        ok ? "written back" : (same ? "FAULTED" : "NOT written (stale: the lock is gone or changed class)"));
    g_lpLock = 0; g_lpVt = 0; g_lpOff = -1;
}
void CheatLockpickTick(bool allowed)
{
    const Applied next = Step(g_lpSt, CheatUnlimitedLockpicks, allowed);
    if (next.restored) { LockRestore(allowed ? "OFF (switched off)" : "OFF (co-op)"); }
    g_lpSt = next;
    if (!next.on) { return; }
    const uintptr_t ctrl = cg::LockpickController(cg::LocalPlayer());
    unsigned char active = 0;
    uintptr_t lock = 0;
    if (!ctrl || !cg::ReadU8(ctrl + kLockActiveOff, active) || !active || !cg::ReadPtr(ctrl + kLockLockOff, lock) || !lock) {
        LockRestore("minigame ended");
        return;
    }
    if (g_lpLock && g_lpLock != lock) { LockRestore("lock changed"); }
    if (g_lpLock == lock) {
        unsigned char live = 0;
        if (cg::ReadU8(lock + static_cast<uintptr_t>(g_lpOff), live) && live != 1) { cg::WriteU8(lock + static_cast<uintptr_t>(g_lpOff), 1); }
        return;
    }
    uintptr_t vt = 0;
    if (!cg::ReadPtr(lock, vt)) { Refuse("lockpicks", g_lpWhy, "the lock is unreadable"); return; }
    int off = -1;
    for (const cheats::LockVtable& v : cheats::kLockVtables) {
        if (vt == Gd(static_cast<uintptr_t>(v.rva))) { off = cheats::LockFlagOffset(v.rva); }
    }
    if (off < 0) {
        if (g_lpLoggedVt != vt) {
            g_lpLoggedVt = vt;
            // [PROBE: CHEAT] gate=cheat_unlimited_lockpicks  site=HEADSET  log-only=yes
            LOG("cheats: [CHEAT] lockpicks REFUSED - lock %p has an unknown vtable (gamedll +%llX); picks are used as normal",
                reinterpret_cast<void*>(lock), static_cast<unsigned long long>(vt - cg::GameBase()));
        }
        return;
    }
    unsigned char orig = 0;
    if (!cg::ReadU8(lock + static_cast<uintptr_t>(off), orig)) { Refuse("lockpicks", g_lpWhy, "the lock's flag byte is unreadable"); return; }
    g_lpLock = lock; g_lpVt = vt; g_lpOff = off; g_lpOrig = orig; g_lpWhy = nullptr;
    const bool ok = cg::WriteU8(lock + static_cast<uintptr_t>(off), 1);
    // [PROBE: CHEAT] gate=cheat_unlimited_lockpicks  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] lockpicks ON - lock %p (gamedll vtable +%llX) byte +%d was %u, now 1 %s", reinterpret_cast<void*>(lock),
        static_cast<unsigned long long>(vt - cg::GameBase()), off, orig, ok ? "ok" : "FAULTED");
}

// --- B5 invisible to enemies ---------------------------------------------------------------------------------------------------
// COST: installed once; then per AI target query one call of the original + one pointer compare. Per update: one store.
HiddenFn g_hiddenOrig = nullptr;
volatile uintptr_t g_invisPlayer = 0;   // the local player while ON, else 0 (written on the game thread, read by AI queries)
long g_invisInstall = 0;                // 0 not tried, 1 installed, -1 refused
const char* g_invisWhy = nullptr;
void* volatile g_blind[8] = {};         // PHYSICS N3: the AIs with something over their head; 0 = free
volatile LONG g_nBlind = 0, g_blindAsked = 0;
// PHYSICS B1 probe (2026-12-18, log only): who asks the question, counted per caller - for a blind AI with the caller's caller too, for the
// others (only while one is blind and the probe is on) the caller alone. CheatHiddenCallers hands the counts over.
volatile LONG64 g_askKey[blindprobe::kSlots] = {};
volatile LONG g_askN[blindprobe::kSlots] = {};
volatile LONG g_askLost = 0, g_askProbe = 0;
uintptr_t g_gdSize = 0;
void CountAsk(void* ret, bool flag, bool other)
{
    const uintptr_t base = cg::GameBase();
    if (!base || !g_gdSize) { InterlockedIncrement(&g_askLost); return; }
    uint32_t parent = 0;
    if (!other) {
        void* fr[6] = {};
        const USHORT n = RtlCaptureStackBackTrace(0, 6, fr, nullptr);
        for (USHORT i = 0; i + 1 < n; ++i) {
            if (fr[i] == ret) { parent = blindprobe::Rva(reinterpret_cast<uintptr_t>(fr[i + 1]), base, g_gdSize); break; }
        }
    }
    const uint64_t key = blindprobe::Key(blindprobe::Rva(reinterpret_cast<uintptr_t>(ret), base, g_gdSize), parent, flag, other);
    const int s = blindprobe::SlotOf(key, [](int i) { return static_cast<uint64_t>(g_askKey[i]); },
                                     [key](int i) { return InterlockedCompareExchange64(&g_askKey[i], static_cast<LONG64>(key), 0) == 0; });
    if (s < 0) { InterlockedIncrement(&g_askLost); return; }
    InterlockedIncrement(&g_askN[s]);
}
char __fastcall CheatHiddenFromAi(void* player, void* ai, char flag)
{
    const char orig = g_hiddenOrig ? g_hiddenOrig(player, ai, flag) : 0;
    const uintptr_t me = g_invisPlayer;
    if (g_nBlind && ai) {
        for (void* b : g_blind) { if (b == ai) { InterlockedIncrement(&g_blindAsked); CountAsk(_ReturnAddress(), flag != 0, false); return 1; } }
        if (g_askProbe) { CountAsk(_ReturnAddress(), flag != 0, true); }
    }
    return cheats::HiddenAnswer(me != 0, reinterpret_cast<uintptr_t>(player) == me, orig != 0) ? 1 : 0;
}
bool InstallHidden()
{
    if (g_invisInstall) { return g_invisInstall > 0; }
    const char* why = nullptr;
    const uintptr_t slot = Gd(kPlayerVtRva) + 8 * kSlotHidden;
    uintptr_t have = 0;
    DWORD old = 0;
    if (!cg::GameBase()) { why = "the gamedll is not loaded"; }
    else if (!cg::ReadPtr(slot, have) || have != Gd(kHiddenRva)) { why = "PlayerDI vtable slot 289 does not hold the game's hidden-from-AI answer"; }
    else if (!VirtualProtect(reinterpret_cast<void*>(slot), sizeof(void*), PAGE_READWRITE, &old)) { why = "VirtualProtect on slot 289 failed"; }
    if (!why) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(cg::GameBase());   // the module is mapped: its headers are readable
        g_gdSize = reinterpret_cast<const IMAGE_NT_HEADERS64*>(cg::GameBase() + dos->e_lfanew)->OptionalHeader.SizeOfImage;   // B1 probe
        g_hiddenOrig = reinterpret_cast<HiddenFn>(have);
        MemoryBarrier();
        // The invisibility cheat's hook (not load-bearing for the mod - Jay 2026-12-05, every cheat ships off): PlayerDI vtable
        // (+1702C80) slot 289 -> CheatHiddenFromAi; the original is called first, and its answer stands for every player but the local
        // one while the row is ON. Installed on the first ON only; it stays installed after OFF and then passes the original through.
        InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(slot), reinterpret_cast<PVOID>(&CheatHiddenFromAi));
        DWORD unused = 0;
        VirtualProtect(reinterpret_cast<void*>(slot), sizeof(void*), old, &unused);
        uintptr_t back = 0;
        cg::ReadPtr(slot, back);
        if (back != reinterpret_cast<uintptr_t>(&CheatHiddenFromAi)) { why = "slot 289 did not read back as ours"; }
    }
    g_invisInstall = why ? -1 : 1;
    // [PROBE: CHEAT] gate=cheat_invisible  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] invisible %s%s", why ? "INSTALL REFUSED - " : "installed on PlayerDI slot 289", why ? why : "");
    return !why;
}
Applied g_invisSt{};
void CheatInvisibleTick(bool allowed)
{
    const Applied next = Step(g_invisSt, CheatInvisible, allowed);
    if (next.restored) {
        g_invisPlayer = 0;
        // [PROBE: CHEAT] gate=cheat_invisible  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] invisible OFF (%s) - the game's own answer again", allowed ? "switched off" : "co-op");
    }
    if (!next.on) { g_invisSt = next; return; }
    if (!InstallHidden()) { g_invisSt = { false, false }; return; }
    const uintptr_t pl = cg::LocalPlayer();
    if (!pl) { g_invisPlayer = 0; Refuse("invisible", g_invisWhy, "no local player"); g_invisSt = { false, false }; return; }
    if (!g_invisSt.on || g_invisPlayer != pl) {
        g_invisWhy = nullptr;
        // [PROBE: CHEAT] gate=cheat_invisible  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] invisible ON - player %p", reinterpret_cast<void*>(pl));
    }
    g_invisPlayer = pl;
    g_invisSt = next;
}

}  // namespace
bool CheatBlindAi(void* ai, bool blind)
{
    if (!ai) { return false; }
    for (void* volatile& b : g_blind) {
        if (b != ai) { continue; }
        if (blind) { return true; }
        b = nullptr;
        const LONG left = InterlockedDecrement(&g_nBlind), asked = InterlockedExchange(&g_blindAsked, 0);
        LOG("cheats: [HEAD] AI %p sees again - the game asked %ld times whether a blind one sees the player%s (%ld still blind)", ai, asked,
            asked ? "" : " *** NEVER: the question has another AI pointer, or it was not looking ***", left);
        return true;
    }
    if (!blind || !CheatsAllowedNow() || !InstallHidden()) { return false; }
    for (void* volatile& b : g_blind) { if (!b) { b = ai; InterlockedIncrement(&g_nBlind); return true; } }
    return false;
}
long CheatHiddenCallers(bool probe, unsigned long long* key, long* n, long max, long* lost)
{
    InterlockedExchange(&g_askProbe, probe ? 1 : 0);
    long got = 0;
    for (int i = 0; i < blindprobe::kSlots; ++i) {
        if (!g_askKey[i] || !g_askN[i]) { continue; }
        const LONG c = InterlockedExchange(&g_askN[i], 0);
        if (c && key && n && got < max) { key[got] = static_cast<unsigned long long>(g_askKey[i]); n[got] = c; ++got; }
    }
    const LONG l = InterlockedExchange(&g_askLost, 0);
    if (lost) { *lost = l; }
    return got;
}
namespace {

// --- B10 kick ----------------------------------------------------------------------------------------------------------------
// RUN CH4 fix (trace 20261205_1430) - Jay: "Still the same issues for both" + "Read through the mod ... with IDA and find the
// values". The reference mod's "kick push" (+A6070) wraps the kick FORCE, OUR +D01B70 (item vt[2520]; var 452 for the air kick, 455
// for the dropkick), called only by the kick hit +CFB0D0 and +D03B70: it returns force x its factor for the local player only.
// Here: a detour on +D01B70, installed once the first time a box > 1x is applied, then passthrough unless g_kickForceDc (the local
// player's DefensiveController, published each update, 0 when off / co-op) is the caller's a1.
// RUN CH6 (trace 20261205_1540) - Jay: "Dropkick & shoulder charge don't work, They're using stock values": the dropkick (kind 5)
// is scaled too, with its damage var 453; the shoulder charge (the mod's "ramming", +A7370 / +A75E0) is its one call to the hit
// function +C4D920 (from +D023E0, returning to +D02748): a detour on +C4D920 scales that call's force (-1 = the item's vt[2520]) and
// damage by the box when the attacker is the local player; every other caller passes through.
// COST: per kick-force call one compare (+ a multiply on ours); per hit-function call one return-address compare; per update while a
// box is on, three VarRow ticks + LocalPlayer.
using KickForceFn = float(__fastcall*)(void* a1);
KickForceFn g_kickForceTrue = nullptr;
volatile uintptr_t g_kickForceDc = 0;
volatile float g_kickForceMul = 1.0f;
volatile long g_kickForceHits = 0;
long g_kickForceSaid = 0;
bool g_kickForceTried = false;
bool g_kickForceLive = false;
float __fastcall KickForceHook(void* a1)
{
    const float f = g_kickForceTrue(a1);
    if (!a1 || reinterpret_cast<uintptr_t>(a1) != g_kickForceDc) { return f; }
    InterlockedIncrement(&g_kickForceHits);
    return cheats::KickForceScaled(f, g_kickForceMul);
}
using HitFn = __int64(__fastcall*)(__int64 out, __int64 attacker, float* info, __int64 item, int flags, float damage, float force, __int64 a8);
HitFn g_hitTrue = nullptr;
volatile uintptr_t g_ramRet = 0;        // the mapped return address of the shoulder charge's call
volatile uintptr_t g_ramPlayer = 0;     // the local player while a box is on (0 = off / co-op)
volatile long g_ramHits = 0;
volatile long g_ramNoItem = 0;
long g_ramSaid = 0;
bool g_hitLive = false;
float RamDefaultForce(__int64 item)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(item);
        using ForceFn = float(__fastcall*)(__int64);
        return reinterpret_cast<ForceFn>(*reinterpret_cast<const uintptr_t*>(vt + kForceSlotOff))(item);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1.0f; }
}
__declspec(noinline) __int64 __fastcall HitHook(__int64 out, __int64 attacker, float* info, __int64 item, int flags, float damage,
                                                float force, __int64 a8)
{
    const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const uintptr_t pl = g_ramPlayer;
    if (pl && ret == g_ramRet && static_cast<uintptr_t>(attacker) == pl) {
        const float mul = g_kickForceMul;
        if (item) {
            const float dflt = force < 0.0f ? RamDefaultForce(item) : force;
            if (!(force < 0.0f) || dflt >= 0.0f) {
                force = cheats::RamForce(force, dflt, mul);
                damage = damage * mul;
                InterlockedIncrement(&g_ramHits);
            }
        } else {
            InterlockedIncrement(&g_ramNoItem);
        }
    }
    return g_hitTrue(out, attacker, info, item, flags, damage, force, a8);
}
void KickForceInstall()
{
    if (g_kickForceTried) { return; }
    g_kickForceTried = true;
    int attempts = 0, hitAttempts = 0;
    // The STEAM address: InstallDetour moves an allowlisted rva to the Epic build itself (boneblend.cpp InstallSingleGameDetour).
    const uintptr_t gb = cg::GameBase();
    g_kickForceLive = gb && InstallSingleGameDetour(gb + kKickForceRva, kKickForceBytes, sizeof(kKickForceBytes),
                                                    reinterpret_cast<void*>(&KickForceHook), reinterpret_cast<void**>(&g_kickForceTrue),
                                                    "kick force", &attempts);
    g_hitLive = gb && InstallSingleGameDetour(gb + kHitRva, kHitBytes, sizeof(kHitBytes), reinterpret_cast<void*>(&HitHook),
                                              reinterpret_cast<void**>(&g_hitTrue), "hit (shoulder charge)", &hitAttempts);
    g_ramRet = gb ? Gd(kRamRetRva) : 0;
    // [PROBE: CHEAT] gate=cheat_kick_mult  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] kick force detour gamedll+0x%zX %s (%zu bytes stolen, %d commit attempt(s)) | shoulder charge (hit gamedll+0x%zX, "
        "its call returns to gamedll+0x%zX) %s (%d attempt(s))", static_cast<size_t>(kKickForceRva),
        g_kickForceLive ? "LIVE - kicks and dropkicks now push x the box" : "*** REFUSED (bytes differ / not mapped) - kicks keep their push ***",
        sizeof(kKickForceBytes), attempts, static_cast<size_t>(kHitRva), static_cast<size_t>(kRamRetRva),
        g_hitLive ? "LIVE - force + damage x the box" : "*** REFUSED (bytes differ / not mapped) - the shoulder charge keeps its own ***",
        hitAttempts);
}
int g_kickIdx = 0;
void CheatKickTick(bool allowed)
{
    const int idx = cheats::KickIndexClamp(CheatKickMult);
    if (idx != g_kickIdx) {
        VarRowTick(g_kickDmg, false, allowed);
        VarRowTick(g_kickAir, false, allowed);
        VarRowTick(g_kickDrop, false, allowed);
        g_kickIdx = idx;
    }
    g_kickDmg.mul = g_kickAir.mul = g_kickDrop.mul = cheats::KickMultiplier(idx);
    VarRowTick(g_kickDmg, idx > 0, allowed);
    VarRowTick(g_kickAir, idx > 0, allowed);
    VarRowTick(g_kickDrop, idx > 0, allowed);
    const bool on = idx > 0 && allowed;
    if (on) { KickForceInstall(); }
    const uintptr_t pl = on ? cg::LocalPlayer() : 0;
    const uintptr_t dc = pl && g_kickForceLive ? cg::DefensiveController(pl) : 0;
    g_kickForceMul = cheats::KickMultiplier(idx);
    g_kickForceDc = dc;
    g_ramPlayer = g_hitLive ? pl : 0;
    const long hits = g_kickForceHits;
    if (hits != g_kickForceSaid && (g_kickForceSaid == 0 || hits >= g_kickForceSaid + 10)) {
        g_kickForceSaid = hits;
        // [PROBE: CHEAT] gate=cheat_kick_mult  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] kick force x%s - %ld of our kick-force calls scaled so far", cheats::KickLabel(idx), hits);
    }
    const long ram = g_ramHits + g_ramNoItem;
    if (ram != g_ramSaid) {
        g_ramSaid = ram;
        // [PROBE: CHEAT] gate=cheat_kick_mult  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] shoulder charge x%s - %ld hit(s) scaled, %ld passed through (no item to read its force)",
            cheats::KickLabel(idx), static_cast<long>(g_ramHits), static_cast<long>(g_ramNoItem));
    }
}

// --- B11 low gravity ----------------------------------------------------------------------------------------------------------
// COST while ON: LocalPlayer + GetLevel (one engine call) + 3 loads + one byte read per update; the engine exports are resolved once.
GetLevelFn g_getLevel = nullptr;
SetGravFn g_setGrav = nullptr;
GravEnFn g_gravEnable = nullptr;
long g_gravResolved = 0;   // 0 not tried, 1 ok, -1 refused
Applied g_gravSt{};
uintptr_t g_gravLevel = 0, g_gravBlock = 0;
float g_gravOrig1[3] = {}, g_gravOrig2[3] = {};
unsigned char g_gravOrigEn = 0;
long g_gravReenables = 0;
const char* g_gravWhy = nullptr;
bool ResolveGravity()
{
    if (g_gravResolved) { return g_gravResolved > 0; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (en) {
        g_getLevel = reinterpret_cast<GetLevelFn>(GetProcAddress(en, "?GetLevel@IGSObject@@QEBAPEAVILevel@@XZ"));
        g_setGrav = reinterpret_cast<SetGravFn>(GetProcAddress(en, "?SetNonDefaultGravity@ILevel@@QEAAXHAEBVvec3@@@Z"));
        g_gravEnable = reinterpret_cast<GravEnFn>(GetProcAddress(en, "?NonDefaultGravityEnable@ILevel@@QEAAX_N@Z"));
    }
    g_gravResolved = (g_getLevel && g_setGrav && g_gravEnable) ? 1 : -1;
    // [PROBE: CHEAT] gate=cheat_low_gravity  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] low gravity exports %s (GetLevel %p, SetNonDefaultGravity %p, NonDefaultGravityEnable %p)",
        g_gravResolved > 0 ? "resolved" : "REFUSED - an engine export is missing", reinterpret_cast<void*>(g_getLevel),
        reinterpret_cast<void*>(g_setGrav), reinterpret_cast<void*>(g_gravEnable));
    return g_gravResolved > 0;
}
// [[level+8]+1904]+696, as the two engine functions walk it (corpus engine 0029B4F0 / 0029B520). 0 = unresolved.
uintptr_t GravityBlock(uintptr_t level)
{
    uintptr_t a = 0, b = 0, c = 0;
    if (!cg::ReadPtr(level + 8, a) || !a || !cg::ReadPtr(a + 1904, b) || !b || !cg::ReadPtr(b + 696, c)) { return 0; }
    return c;
}
uintptr_t PlayerLevel()
{
    const uintptr_t pl = cg::LocalPlayer();
    if (!pl || !g_getLevel) { return 0; }
    void* lv = nullptr;
    __try { lv = g_getLevel(reinterpret_cast<const void*>(pl + kGsObjectOff)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { lv = nullptr; }
    return reinterpret_cast<uintptr_t>(lv);
}
bool ReadVec(uintptr_t a, float* v) { return cg::ReadF32(a, v[0]) && cg::ReadF32(a + 4, v[1]) && cg::ReadF32(a + 8, v[2]); }
void GravRestore(const char* why)
{
    if (!g_gravLevel) { return; }
    const bool same = PlayerLevel() == g_gravLevel && GravityBlock(g_gravLevel) == g_gravBlock;
    bool ok = false;
    if (same) {
        __try {
            g_setGrav(reinterpret_cast<void*>(g_gravLevel), 1, g_gravOrig1);
            g_setGrav(reinterpret_cast<void*>(g_gravLevel), 2, g_gravOrig2);
            g_gravEnable(reinterpret_cast<void*>(g_gravLevel), g_gravOrigEn != 0);
            ok = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    }
    // [PROBE: CHEAT] gate=cheat_low_gravity  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] low gravity %s - originals %s; %ld re-enables while on", why,
        ok ? "written back" : (same ? "FAULTED" : "NOT written (stale: the level changed - the new level has its own)"), g_gravReenables);
    g_gravLevel = 0; g_gravBlock = 0;
}
bool GravApply(uintptr_t level, uintptr_t block)
{
    float normal[3] = {}, low[3] = {};
    if (!ReadVec(block + 32, normal) || !ReadVec(block + 44, g_gravOrig1) || !ReadVec(block + 56, g_gravOrig2) ||
        !cg::ReadU8(block + 92, g_gravOrigEn)) {
        Refuse("low gravity", g_gravWhy, "the level's gravity block is unreadable");
        return false;
    }
    const float len = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (!(len > 1.0f && len < 100.0f)) {
        static uintptr_t s_loggedBlock = 0;   // once per block, not every update
        if (s_loggedBlock != block) {
            s_loggedBlock = block;
            // [PROBE: CHEAT] gate=cheat_low_gravity  site=HEADSET  log-only=yes
            LOG("cheats: [CHEAT] low gravity REFUSED - the normal gravity at +32 reads (%.3f %.3f %.3f), not a gravity",
                static_cast<double>(normal[0]), static_cast<double>(normal[1]), static_cast<double>(normal[2]));
        }
        return false;
    }
    for (int i = 0; i < 3; ++i) { low[i] = normal[i] * cheats::kLowGravityScale; }
    __try {
        g_setGrav(reinterpret_cast<void*>(level), 1, low);
        g_setGrav(reinterpret_cast<void*>(level), 2, low);
        g_gravEnable(reinterpret_cast<void*>(level), true);
    } __except (EXCEPTION_EXECUTE_HANDLER) { Refuse("low gravity", g_gravWhy, "an engine gravity call faulted"); return false; }
    g_gravLevel = level; g_gravBlock = block; g_gravReenables = 0; g_gravWhy = nullptr;
    // [PROBE: CHEAT] gate=cheat_low_gravity  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] low gravity ON - level %p normal (%.3f %.3f %.3f) -> types 1 + 2 (%.3f %.3f %.3f); were type1 (%.3f %.3f %.3f) "
        "type2 (%.3f %.3f %.3f) enable %u", reinterpret_cast<void*>(level), static_cast<double>(normal[0]), static_cast<double>(normal[1]),
        static_cast<double>(normal[2]), static_cast<double>(low[0]), static_cast<double>(low[1]), static_cast<double>(low[2]),
        static_cast<double>(g_gravOrig1[0]), static_cast<double>(g_gravOrig1[1]), static_cast<double>(g_gravOrig1[2]),
        static_cast<double>(g_gravOrig2[0]), static_cast<double>(g_gravOrig2[1]), static_cast<double>(g_gravOrig2[2]), g_gravOrigEn);
    return true;
}
void CheatLowGravityTick(bool allowed)
{
    const Applied next = Step(g_gravSt, CheatLowGravity, allowed);
    if (next.restored) { GravRestore(allowed ? "OFF (switched off)" : "OFF (co-op)"); }
    if (!next.on) { g_gravSt = next; return; }
    if (!ResolveGravity()) { g_gravSt = { false, false }; return; }
    const uintptr_t level = PlayerLevel();
    const uintptr_t block = level ? GravityBlock(level) : 0;
    if (!block) {
        // Held ON (a loading screen): keep the level and its originals for the restore; not yet applied: try again next update.
        Refuse("low gravity", g_gravWhy, g_gravSt.on ? "no level for now - holding the originals" : "no level / gravity block");
        return;
    }
    if (!g_gravSt.on || level != g_gravLevel || block != g_gravBlock) {
        if (g_gravSt.on) {
            // [PROBE: CHEAT] gate=cheat_low_gravity  site=HEADSET  log-only=yes
            LOG("cheats: [CHEAT] low gravity - the level changed (%p -> %p); the old one is stale, applying to the new one",
                reinterpret_cast<void*>(g_gravLevel), reinterpret_cast<void*>(level));
            g_gravLevel = 0;
        }
        g_gravSt = GravApply(level, block) ? next : Applied{ false, false };
        return;
    }
    // The game re-writes the enable at level load and on every save (+4CC8E0): re-assert it.
    unsigned char en = 0;
    if (cg::ReadU8(block + 92, en) && !en) {
        __try { g_gravEnable(reinterpret_cast<void*>(level), true); ++g_gravReenables; }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

// --- B7 cash -------------------------------------------------------------------------------------------------------------------
// COST: one interlocked exchange per update; the game call only on a press.
volatile long g_cashPresses = 0;
void CheatCashTick(bool allowed)
{
    const long n = InterlockedExchange(&g_cashPresses, 0);
    if (!n) { return; }
    const uintptr_t pl = cg::LocalPlayer();
    if (!allowed || !pl) {
        // [PROBE: CHEAT] gate=cheat_kick_mult  site=HEADSET  log-only=yes
        LOG("cheats: [CHEAT] cash REFUSED - %ld press(es) dropped: %s", n, !allowed ? "co-op" : "no local player");
        return;
    }
    long done = 0;
    for (long i = 0; i < n; ++i) {
        __try { reinterpret_cast<GiveMoneyFn>(Gd(kGiveMoneyRva))(reinterpret_cast<void*>(pl), cheats::kCashPerPress, 1, 0); ++done; }
        __except (EXCEPTION_EXECUTE_HANDLER) { break; }
    }
    // [PROBE: CHEAT] gate=cheat_kick_mult  site=HEADSET  log-only=yes
    LOG("cheats: [CHEAT] cash - %ld of %ld press(es) gave $%d each", done, n, cheats::kCashPerPress);
}

}  // namespace

// trace 20261205_1300: read by grapplerope on a catch's first walk call (game thread, the same thread that writes g_range.st).
bool CheatGrappleRangeActive() { return g_range.st.on; }

// COST: one GetModuleHandle (cached by the loader), three guarded loads and a three-way compare. Called while the Cheats tab is
// drawn and once per game update by CheatsTick - never resolved, walked or looked up beyond that.
// The session as the game holds it: 1 single player, 0 co-op, -1 unreadable (= co-op). Reads the chain pushgrab.cpp's SessionSolo
// reads, from its own gamedll base. File-local (trace 20261205_1510): its only caller is CheatsAllowedNow below.
static int CheatSessionSolo()
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return -1; }
    const uintptr_t base = reinterpret_cast<uintptr_t>(gd);
    __try {
        const uintptr_t gdi = *reinterpret_cast<const uintptr_t*>(base + ::dlvr::buildrva::Gd(kGameDiRva));
        if (!gdi) { return -1; }
        const uintptr_t s = *reinterpret_cast<const uintptr_t*>(gdi + kSessionOff);
        if (!s) { return -1; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(s);
        bool known = false;
        for (uintptr_t r : kSessionVtRva) { known = known || vt == base + ::dlvr::buildrva::Gd(r); }
        if (!known) { return -1; }
        return *reinterpret_cast<const int*>(s + kSessionSoloOff) == 0 ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool CheatsHurtPlayer(float amount, float* before, float* after, const char** why)
{
    return HurtPlayerImpl(amount, before, after, why);
}

bool CheatsAllowedNow()
{
    return cheats::CheatsAllowed(CheatSessionSolo());
}

void CheatCashPress()
{
    InterlockedIncrement(&g_cashPresses);
}

// COST: the session read is skipped while every row is off and nothing is held (the common case: ten bool tests + three compares).
void CheatsTick()
{
    XpWatchTick();   // not a cheat: it only needs this per-update game-thread call
    const bool any = CheatGodMode || CheatUnlimitedAmmo || CheatBottomlessMag || CheatInfiniteDurability || CheatUnlimitedFuel || CheatUnlimitedLockpicks ||
                     CheatInvisible || CheatGrappleRange || CheatGrappleNoCooldown || CheatLowGravity || CheatKickMult != 0;
    const bool held = g_god.on || g_ammo.st.on || g_fuel.st.on || g_durSt.on || g_range.st.on || g_cool.st.on || g_lpSt.on ||
                      g_invisSt.on || g_gravSt.on || g_kickDmg.st.on || g_kickAir.st.on || g_kickDrop.st.on || g_kickIdx != 0 || g_speed.st.on || g_magOn || g_pull.best >= 0.0f || g_pullSaid;
    if (!any && !held && !g_cashPresses) { return; }
    const bool allowed = CheatsAllowedNow();
    CheatGodTick(allowed);
    CheatAmmoTick(allowed);
    CheatDurabilityTick(allowed);
    CheatFuelTick(allowed);
    CheatLockpickTick(allowed);
    CheatInvisibleTick(allowed);
    CheatCashTick(allowed);
    CheatKickTick(allowed);
    CheatGrappleRangeTick(allowed);
    CheatGrappleCooldownTick(allowed);
    CheatLowGravityTick(allowed);
}

}  // namespace dlvr
