// fistswap.cpp - see fistswap.h. Trace docs/traces/20261202_1545_fists_badge.md. Facts (OUR gamedll 97046bba == Jay's installed;
// ENGINE_ARCHITECTURE "Hiding the weapon (empty hands) and giving it back" + its FISTS addendum; ghidra-project/ida stw1 / stw2 / stw4,
// Mac stw5mac / stw6mac for names only):
//   - the fists are an ITEM: the quick slots' hand-0 DEFAULT (Mac Quickslots::SetDefaultItem from PlayerDI::AddFistsIfNecessery,
//     "Melee_Fists"), written into every empty slot row; ours at [player + 10632 + 40] = [player+10672] (INVARIANTS:18936 "empty
//     marker +10672"), item type 10. By offset arithmetic, so the type is CHECKED here before the item is used.
//   - +BB2090(player, hand, item) = SetSelectedItem (INV-574): writes the hand's selected reference at player+5808+32*hand and refreshes
//     the HUD. +BD6F60 (select slot) does exactly (hand 0 = row item 0, hand 1 = row item 1) - so for an EMPTY slot, the fists and none.
//     We make the same two calls and leave [player+10832] (the weapon's slot) alone: a wheel pick of that slot draws it back.
// THREADS: the request / badge state cross from the pad and render threads through volatiles; every game read and call is on the game
// thread (HookTail), for the LOCAL player's visual only (vis+0x50 == RigGamePlayerObject - climbing.cpp ClimbGameTick's rule), one
// visit at a time (TryAcquire).
#include "fistswap.h"
#include "holsterkeep.h"   // the holsters survive a load / a restart
#include "leftfire.h"   // LeftFireTick
#include "throwaim_logic.h"   // kMinMps
#include "letgo_logic.h"   // a hand does not strike what it just let go of
#include "rtticam.h"
#include "bodygrab.h"
#include "stabstick.h"   // stab-and-stick (test vest-23)
#include "physworld.h"   // the HIGGS-style physical layer (test vest-25)
#include "heavyprop.h"   // HeavyPropTick - Round C
#include "heldkeep.h"     // HeldKeepOwn, HeldKeepTick, HeldKeepExpect
#include "gravglove.h"   // GravGloveHas
#include "handpass.h"    // M3: a weapon just let go
#include "neareyes.h"
#include "regrip.h"      // RegripTick - Round D
#include "propindex.h"   // PropIndexTick - the shared prop map
#include "dlxhost.h"     // DlxTick - the DLX plugin host
#include "impact.h"      // impact damage (Round A of the physics combat plan)
#include "meleethrow.h"   // MeleeThrowRequestGrip / MeleeThrowBusy - the grip throw (test vest-23)

#include "boneblend.h"   // RigGamePlayerObject, RigClimbStateBlocked
#include "camhook.h"     // BoneProbeCapturedModel
#include "climbing.h"    // ClimbNativeBuildSupported - climbing's SHA-256 + export guard (independent of climbing_enable)
#include "controllers.h"
#include "coopnet.h"     // CoopNetPeers
#include "handcarry.h"
#include "holster.h"      // WeaponZoneNow - let go at a slot = holster it there
#include "lidhand.h"     // DiagPickupEquip
#include "promptquad.h"
#include "roomscale.h"   // RoomscaleResolvePlayerWalk, RoomscaleOnFoot
#include "throwable.h"
#include "shot.h"       // ShotTick
#include "propopen.h"   // PropOpenUnderWeapon - PHYSICS N2
#include "twohand.h"    // TwoHandKeepsOnLetGo - WEAPONS P2: the other hand keeps a two-handed item (test 31)
#include "armory.h"   // ArmoryTick (test vest-16)
#include "vest.h"
#include "weaponflight.h"   // F2: what flies
#include "xray_logic.h"     // xray::By
#include "batmagnet_logic.h"
#include "wield_logic.h"   // LeftThrowable
#include "physdmg.h"       // WeaponBats
#include "propkick.h"      // KickAimFrom
#include "camhook.h"       // BoneProbeOfferVis
#include "weaponholster_logic.h"
#include "invkeep.h"   // PackFits (BP1)
#include "deathkeep_logic.h"   // WEAPONS WD1: a death keeps the held weapon; a stale slot does not take another's
#include "../common/buildrva.h"   // the three game calls' EGL rvas on the Epic build (trace 20261221_1053)
#include "../common/log.h"

#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
bool WeaponHolsterExperimental = true;   // default ON 2026-12-16 (test 45)
bool LeftHandWeapons = true;
bool HandsStayEmpty = true;
bool PickupEquip = true;
float TwoHandedOneHandDamage = 0.25f;
bool LeftGripFist = true;
float HolsterReleaseSpeed = 0.85f;
volatile LONG g_leftEmptyV = 0;   // the game tick publishes: the left hand holds nothing
bool GripToHold = true;   // default ON 2026-12-16 (test 45)
float LeftWeaponRot[3] = { 0.0f, 0.0f, 180.0f };   // left_weapon_rot_pitch / _yaw / _roll: the left akimbo weapon's turn
// left_gun_rot_* (test vest-18, Jay: "Equipping a pistol in the left hand turned the model outward to the left, so the gun barrel was
// sticking through my hand"): a GUN in the left hand turns by its own setting - the melee turn (roll 180) was applied to guns too.
// The right value is not measured yet: yaw 90 is the first guess, live in the Holsters tab.
bool  TossPhysics = true;      // toss_physics (test vest-21): a let-go weapon flies with the hand (not the game's discard toss)
float TossSpeedScale = 1.0f;
// Tier 2 (test vest-26, Jay: "provide an in-game VR menu option that returns dropped guns to the holster ... defaulted to off, to retain
// the current behaviour of dropping on the ground"): gun_return_holster - a GUN let go anywhere but a holster goes back to the holster
// it was drawn from (else the first free one, else the satchel) instead of falling.
bool  GunReturnHolster = false;
// WEAPONS WD2 (round 18, Jay): death_lose_hand_weapon, default off - at a death the weapon(s) in the hand(s) leave the inventory (the game's
// own throw-away, DropHand: CanDropItem + PullOutWeapon; the weapon falls where you died). The holsters and the inventory are kept. Off: nothing.
bool  DeathLoseHandWeapon = false;
int   g_lastDrawSlot[2] = { -1, -1 };
// Test vest-25 (Jay: "Left hand still has issues throwing"; the Cyberpunk VR port aims a melee throw "mostly where you looked just
// before the throw, at 10-45 m/s"): a melee weapon let go at ThrowGazeMinMps or faster within ThrowGazeConeDeg of where the eyes
// look flies ThrowGazeBlend of the way toward the look, at least ThrowGazeSpeedMps (x the weight class) - the left hand's throw
// (the game's own throw is right-hand only) and the right hand's toss fallback. 0 blend = the hand's own direction.
float ThrowGazeBlend = 0.75f;
float ThrowGazeConeDeg = 60.0f;
float ThrowGazeMinMps = 3.0f;
float ThrowGazeSpeedMps = 12.0f;   // toss_speed_scale: x the hand's speed
bool  BatHit = true;           // bat_hit: stage 4 - a held weapon striking an airborne item launches it
float BatHitRadiusM = 0.15f;   // bat_hit_radius_m: the item's centre within this of the weapon's line is a hit
float BatHitScale = 1.0f;      // bat_hit_scale: x the launch speed
float LeftGunRot[3] = { 0.0f, 0.0f, 0.0f };   // test vest-19: a fine turn ON TOP of the mirrored hold
float WeightSwingLag = 1.0f;   // weight_swing_lag: test vest-23 stage 3 - x the heavy weapons' turn lag (0 = none)
bool  LeftTwoHand = true;   // left_two_hand: test vest-23 - the empty right hand steadies a left gun (aimed down the hand line)
bool  LeftGripMirror = true;   // left_grip_mirror: the left grip = the exact mirror of the right hand's grip of the SAME item (test 27)
int   LeftMeleeMirror = 1;   // left_melee_mirror: 0 off (left_weapon_rot), 1 auto, 2/3/4 flip the weapon's X/Y/Z (test vest-25)
int   LeftGunMirror = 1;   // left_gun_mirror: 0 off (engine's left slot + turn), 1 auto, 2/3/4 flip the gun's X/Y/Z
// What the left hand holds, for the pad thread's left-trigger rule (test vest-18): 0 empty / fists, 1 melee 11..17, 2 a gun, 3 other.
volatile LONG g_leftHeldClass = 0;
volatile LONG g_quiverSlot = -1;   // test vest-22: the shoulder slot the quiver holds (-1 none, 0 left shoulder, 1 right shoulder)
float WeaponHolsterTuning[weaponholster::kSlots][10] = {
    { 0, 0, 0, -0.08f, -0.08f, 0.08f, 0, 0, 180, 0.15f },
    { 0, 0, 0,  0.08f, -0.08f, 0.08f, 0, 0, 180, 0.15f },
    { 0, -0.18f, 0, -0.08f, -0.08f, 0.08f, 0, 0, 0, 0.15f },
    { 0, -0.18f, 0,  0.08f, -0.08f, 0.08f, 0, 0, 0, 0.15f },
    // test 33: the chest pistol (left / right vest column) and the belts - only the reach radius is used (they sit on the vest's spots)
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.12f },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.12f },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.13f },
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.13f }
};
// test 33: each hand's held item type for the pad thread (the pistol slots' eligibility), -1 none
volatile LONG g_heldTypeV[2] = { -1, -1 };
namespace {

constexpr uintptr_t kSetSelectedRva = 0xBB2090;   // SetSelectedItem(player, hand, item) - INV-574, stw2
constexpr uintptr_t kFistsOff       = 10672;      // [player+10672] = the quick slots' hand-0 default (the fists)
constexpr uintptr_t kSelectedOff    = 5808;       // the hand-0 selected reference (+0 handle, +8 item); hand 1 at +5840
constexpr int       kFistsType      = 10;         // item+88 vfunc +448 (INV-563's control "Fists 10")
constexpr ULONGLONG kRequestMaxAgeMs = 1500;
constexpr float     kEmptyBlowMps    = 2.0f;   // an empty hand strikes a loose item only this fast (physics fork test 2)
constexpr long      kMaxLines = 300;              // INV-9 cap; one line per human action
// +BB2090's first 14 bytes in Jay's installed gamedll (read 2026-12-02): a patched or different entry refuses the call. The three entries
// are equal on the Epic gamedll at their EGL rvas (+BB1530 / +BB6E90 / +B9DFB0, read 2026-12-21; trace 20261221_1053).
constexpr unsigned char kSetSelectedEntry[14] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x56, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x20 };
// THE DROP (trace 20261202_1640): the game's _ACTION_DROP_ITEM (id 62) handler, OUR +B980C0 case 62 (ida/stw10_out.txt:482-493), with
// player = its a1 - 2288: value != 0 && !byte[player+9896]; ctrl = [player+3088] (WeaponMeleeController): !byte[ctrl+788] (Mac
// IsThrowAiming) && (dword[ctrl+272] - 18) > 1 unsigned; then if CanDropItem +BB79F0(player, hand) -> PullOutWeapon +B9EB10(player,
// hand, 0), hand 1 then hand 0. Entry bytes read from Jay's installed gamedll 2026-12-02 (scratch/pe_bytes.py).
constexpr uintptr_t kCanDropRva   = 0xBB79F0;
constexpr uintptr_t kPullOutRva   = 0xB9EB10;
constexpr uintptr_t kDropBlockOff = 9896;     // byte: the handler's first refusal (a1 + 7608)
constexpr uintptr_t kMeleeCtlOff  = 3088;     // the WeaponMeleeController (a1 + 800)
constexpr unsigned char kCanDropEntry[15] = { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x20 };
constexpr unsigned char kPullOutEntry[12] = { 0x40, 0x55, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0x01 };

volatile LONG   g_show = 0;        // pad -> render / game: the weapons wheel is open and the game shows it
volatile LONG64 g_showMs = 0;      // when the pad last published it: older than kShowFreshMs = not shown (a poll that returned early)
constexpr ULONGLONG kShowFreshMs = 100;

bool ShowFresh()
{
    const ULONGLONG at = static_cast<ULONGLONG>(g_showMs);
    return g_show != 0 && at != 0 && GetTickCount64() - at <= kShowFreshMs;
}
volatile LONG   g_hot = 0;         // pad -> render: the badge the pointer is on (wheel::kBadge*: 0 none, 1 fists, 2 drop)
volatile LONG   g_avail = 0;       // game -> render / pad: the badges may run (build, single player, on foot, no scene)
volatile LONG   g_want = 0;        // pad -> game: one request - its kind (1 fists, 2 drop), 0 none
volatile LONG64 g_wantMs = 0;
volatile LONG64 g_traceUntil = 0;
volatile LONG64 g_traceNext = 0;
volatile LONG g_traceSeq = 0;
LONG g_weaponRequest = 0;
ULONGLONG g_weaponRequestMs = 0;
SRWLOCK g_weaponRequestLock = SRWLOCK_INIT;
SRWLOCK g_tickLock = SRWLOCK_INIT;
long g_lines = 0;
bool g_saidFirst = false;
int  g_lastWhy = -1;               // the availability reason last logged (a change is logged once)

void Line(const char* fmt, ...)
{
    if (g_lines >= kMaxLines) { return; }
    ++g_lines;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    // [PROBE: FISTS] gate=none(shipped-on)  site=HEADSET  log-only=no
    LOG("[FISTS] %s%s", buf, g_lines == kMaxLines ? "  (line cap reached)" : "");
}

template <class T> bool Rd(uintptr_t a, T& v)
{
    __try { v = *reinterpret_cast<const T*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The item's type: InventoryItem+88 embeds its descriptor, vfunc +448 returns the type (the call +BB2090 / +BD6F60 make themselves).
int ItemType(uintptr_t item)
{
    if (!item) { return -1; }
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        if (!vt || !vt[448 / 8]) { return -1; }
        return reinterpret_cast<int(__fastcall*)(uintptr_t)>(vt[448 / 8])(desc);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// The hand's selected item (0 = none): +BB2090's own read - the reference at +0, the item at +8.
uintptr_t SelectedItem(uintptr_t player, int hand)
{
    uintptr_t ref = 0, item = 0;
    const uintptr_t at = player + kSelectedOff + static_cast<uintptr_t>(hand) * 32;
    if (!Rd(at, ref) || !ref) { return 0; }
    return Rd(at + 8, item) ? item : 0;
}

struct ShoulderSnapshot {
    uintptr_t hand[2] = {};
    uintptr_t fists = 0;
    uintptr_t rows[4][2] = {};
    int count = 0;
    int slot = 0;
};

bool ReadShoulderSnapshot(uintptr_t player, ShoulderSnapshot& s)
{
    uintptr_t refs[2] = {}, rows = 0;
    if (!Rd(player + kSelectedOff, refs[0]) || !Rd(player + kSelectedOff + 32, refs[1]) ||
        (refs[0] && !Rd(player + kSelectedOff + 8, s.hand[0])) ||
        (refs[1] && !Rd(player + kSelectedOff + 40, s.hand[1])) ||
        !Rd(player + kFistsOff, s.fists) || !Rd(player + 10648, rows) ||
        !Rd(player + 10656, s.count) || !Rd(player + 10832, s.slot) ||
        s.count < 0 || s.count > 32 || (s.count && !rows)) {
        return false;
    }
    for (int i = 0; i < s.count && i < 4; ++i) {
        if (!Rd(rows + static_cast<uintptr_t>(i) * 24, s.rows[i][0]) ||
            !Rd(rows + static_cast<uintptr_t>(i) * 24 + 8, s.rows[i][1])) { return false; }
    }
    return true;
}

bool SameShoulderSnapshot(const ShoulderSnapshot& a, const ShoulderSnapshot& b)
{
    if (a.hand[0] != b.hand[0] || a.hand[1] != b.hand[1] || a.fists != b.fists ||
        a.count != b.count || a.slot != b.slot) { return false; }
    for (int i = 0; i < 4; ++i) {
        if (a.rows[i][0] != b.rows[i][0] || a.rows[i][1] != b.rows[i][1]) { return false; }
    }
    return true;
}

const char* WhyName(int why);

void TraceShoulder(uintptr_t player, int availability, ULONGLONG now)
{
    static ShoulderSnapshot previous{};
    static LONG lastSeq = -1;
    static int lastStatus = -1;
    const LONG seq = g_traceSeq;
    ShoulderSnapshot s{};
    const bool ok = availability == 0 && ReadShoulderSnapshot(player, s);
    const int status = availability ? availability : (ok ? 0 : -2);
    if (seq != lastSeq || status != lastStatus || (ok && !SameShoulderSnapshot(s, previous))) {
        if (ok) {
            LOG("[SHOULDER-TRACE] event %ld: hand R %p L %p fists %p, selected slot %d, rows %d%s | "
                "0 %p/%p 1 %p/%p 2 %p/%p 3 %p/%p (right/left; pointers are session-only, not persistent identity)",
                seq, reinterpret_cast<void*>(s.hand[0]), reinterpret_cast<void*>(s.hand[1]), reinterpret_cast<void*>(s.fists),
                s.slot, s.count, s.count > 4 ? " (first four shown)" : "",
                reinterpret_cast<void*>(s.rows[0][0]), reinterpret_cast<void*>(s.rows[0][1]),
                reinterpret_cast<void*>(s.rows[1][0]), reinterpret_cast<void*>(s.rows[1][1]),
                reinterpret_cast<void*>(s.rows[2][0]), reinterpret_cast<void*>(s.rows[2][1]),
                reinterpret_cast<void*>(s.rows[3][0]), reinterpret_cast<void*>(s.rows[3][1]));
            previous = s;
        } else {
            LOG("[SHOULDER-TRACE] event %ld: snapshot unavailable (%s)", seq,
                availability ? WhyName(availability) : "selection or quick-slot state unreadable");
        }
        lastSeq = seq;
        lastStatus = status;
    }
    InterlockedExchange64(&g_traceNext, static_cast<LONG64>(now + 100));
}

// 0 = available; else why not (logged by name on a change).
int Availability(uintptr_t player)
{
    if (!ClimbNativeBuildSupported()) { return 1; }
    if (CoopNetPeers(nullptr, 0) != 0) { return 2; }
    uintptr_t walkPlayer = 0, full = 0, body = 0;
    int group = -99;
    if (!RoomscaleResolvePlayerWalk(walkPlayer, full, body, group) || walkPlayer != player) { return 3; }
    if (!RoomscaleOnFoot(group)) { return 4; }
    if (RigClimbStateBlocked()) { return 5; }
    return 0;
}

const char* WhyName(int why)
{
    switch (why) {
    case 0: return "available";
    case 1: return "NOT an exact verified Steam or Epic build (climbing's SHA / export guard refused) - the badge is not shown";
    case 2: return "a co-op peer is connected - single player only, the badge is not shown";
    case 3: return "the player's walk controller is not readable";
    case 4: return "not on foot (vehicle / ladder / zipline / swim) - the badge is not shown";
    case 5: return "a scene / dialogue / menu owns the look - the badge is not shown";
    default: return "?";
    }
}

void Swap(uintptr_t player)
{
    uintptr_t fists = 0;
    if (!Rd(player + kFistsOff, fists) || !fists) {
        Line("REFUSED: [player+%llu] (the quick slots' default item) is empty or unreadable - nothing changed",
             static_cast<unsigned long long>(kFistsOff));
        return;
    }
    const int type = ItemType(fists);
    if (type != kFistsType) {
        Line("REFUSED: [player+%llu] = %p is item type %d, not the fists (%d) - the offset does not hold the fists on this build; "
             "nothing changed", static_cast<unsigned long long>(kFistsOff), reinterpret_cast<void*>(fists), type, kFistsType);
        return;
    }
    const uintptr_t was0 = SelectedItem(player, 0), was1 = SelectedItem(player, 1);
    if (was0 == fists && was1 == 0) {
        Line("already the fists (hand 0 %p, hand 1 none) - nothing to do", reinterpret_cast<void*>(fists));
        return;
    }
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { Line("REFUSED: gamedll_x64_rwdi.dll is not loaded"); return; }
    const uintptr_t fn = reinterpret_cast<uintptr_t>(gd) + buildrva::Gd(kSetSelectedRva);
    bool entryOk = false;
    __try { entryOk = std::memcmp(reinterpret_cast<const void*>(fn), kSetSelectedEntry, sizeof(kSetSelectedEntry)) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { entryOk = false; }
    if (!entryOk) {
        Line("REFUSED: gamedll+%llX does not start with SetSelectedItem's bytes (patched or another build) - nothing changed",
             static_cast<unsigned long long>(kSetSelectedRva));
        return;
    }
    using SetSelectedFn = void(__fastcall*)(void*, int, void*);
    bool faulted = false;
    __try {
        reinterpret_cast<SetSelectedFn>(fn)(reinterpret_cast<void*>(player), 0, reinterpret_cast<void*>(fists));
        reinterpret_cast<SetSelectedFn>(fn)(reinterpret_cast<void*>(player), 1, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) { faulted = true; }
    const uintptr_t now0 = SelectedItem(player, 0), now1 = SelectedItem(player, 1);
    uintptr_t slotRaw = 0;
    int slot = -1;
    if (Rd(player + 10832, slotRaw)) { slot = static_cast<int>(static_cast<uint32_t>(slotRaw)); }
    Line("%s: hand 0 %p -> %p (the fists %p), hand 1 %p -> %p | the weapon's slot stays %d (pick it on the wheel to draw it)%s",
         faulted ? "*** FAULTED in SetSelectedItem ***" : (now0 == fists && now1 == 0 ? "FISTS selected" : "*** NOT TAKEN ***"),
         reinterpret_cast<void*>(was0), reinterpret_cast<void*>(now0), reinterpret_cast<void*>(fists),
         reinterpret_cast<void*>(was1), reinterpret_cast<void*>(now1), slot,
         (!faulted && now0 != fists) ? " - the game's own gate (+BC3180) refused the item" : "");
}

bool EntryOk(uintptr_t fn, const unsigned char* want, size_t n)
{
    __try { return std::memcmp(reinterpret_cast<const void*>(fn), want, n) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct WeaponRef {
    uintptr_t handle = 0, item = 0, previous = 0, next = 0;
};
struct WeaponSlot {
    WeaponRef ref;
    PromptModel visual;
    NearEyes eyes;           // M6: not drawn while the view would cut it open
    HandCarry carry;
    ULONGLONG externalRetryMs = 0;
    // Kept across a death / load (Jay after test vest-11: "Upon death/load weapons did not stay in their holsters"): the stored item's
    // ID and mesh. The reset forgets the game references (the old player's); the new player's inventory entry of that ID is put back.
    int keepId = -1;
    char keepMesh[128] = {};
    bool keepPending = false;
    bool keepLost = false;   // pending because the game dropped the reference mid-level (sold, dropped - or a load about to happen)
    int homeId = -1;         // the weapon last drawn from here, while a hand may still hold it: a death / load puts it back here
    int keepType = -1;
    ULONGLONG keepTryMs = 0;
    int keepTries = 0;
};
int WeaponItemId(uintptr_t item)
{
    if (!item) { return -1; }
    int id = -1;
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        // test 41: it returns a POINTER to the ID (vest.cpp ItemIdOf). The pointer's low half was kept as the ID, so no stored weapon
        // was ever found in the inventory again and no holster came back after a death.
        const int* p = reinterpret_cast<const int*(__fastcall*)(uintptr_t)>(vt[432 / 8])(desc);
        id = p ? *p : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { id = -1; }
    return id;
}
WeaponSlot g_weaponSlots[weaponholster::kSlots];
// This weapon now has another place (another holster, the satchel): no slot waits for it any more.
void ForgetHome(int id)
{
    for (WeaponSlot& s : g_weaponSlots) { if (id >= 0 && s.homeId == id) { s.homeId = -1; } }
}
// What the holsters hold, for dlvr\holsters.txt.
void ReportHolsters()
{
    for (int i = 0; i < weaponholster::kSlots; ++i) {
        const WeaponSlot& s = g_weaponSlots[i];
        holsterkeep::Weapon w;
        w.home = s.keepId < 0 && s.homeId >= 0;
        w.id = w.home ? s.homeId : s.keepId;
        w.type = s.keepType;
        strncpy_s(w.mesh, s.keepMesh, _TRUNCATE);
        w.hangOk = WeaponSlotHangGet(i, w.hang);
        HolsterKeepWeapon(i, w);
    }
    HolsterKeepTick();
}
// [DRAW-TIMING] (Jay after test vest-13: instant draws): how long after a holster DRAW the weapon's model is in the hand - decides
// whether the engine's lower / raise needs skipping (the Bad Blood mod's BlendCompute route) or the draw is already immediate.
struct DrawProbe { uintptr_t item = 0; ULONGLONG at = 0; };
DrawProbe g_drawProbe[2];
uintptr_t g_weaponPlayer = 0;
void* g_weaponLevel = nullptr;
// hands_stay_empty: the last player choice (D-pad / wheel, pad thread), our own last selection, the right hand last tick.
volatile LONG64 g_userSwitchMs = 0;
ULONGLONG g_ownSelectMs = 0;
ULONGLONG g_levelStartMs = 0;
ULONGLONG g_emptyRetryMs = 0;
uintptr_t g_lastRight = 0;
constexpr ULONGLONG kUserSwitchMs = 1500, kOwnSelectMs = 1000, kLevelStartGuardMs = 15000;
const char* const kWeaponBones[4] = { "l_clavicle", "r_clavicle", "l_thigh", "r_thigh" };
const char* const kWeaponSlotNames[weaponholster::kSlots] = { "left shoulder", "right shoulder", "left thigh", "right thigh",
                                                              "chest pistol (left column)", "chest pistol (right column)",
                                                              "left belt", "right belt" };
constexpr unsigned char kRefEntry[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x4C, 0x8B, 0x09,
                                        0x33, 0xDB, 0x4D, 0x8B, 0xD8, 0x4D, 0x85, 0xC9 };

bool SetWeaponRef(WeaponRef& ref, uintptr_t item)
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    const uintptr_t fn = reinterpret_cast<uintptr_t>(gd) + 0x8E2D0;
    if (!gd || !EntryOk(fn, kRefEntry, sizeof(kRefEntry))) { return false; }
    __try {
        using SetFn = void(__fastcall*)(void*, void*, void*);
        reinterpret_cast<SetFn>(fn)(&ref, item ? reinterpret_cast<void*>(item + 48) : nullptr,
                                   reinterpret_cast<void*>(item));
        return item ? ref.handle && ref.item == item : !ref.handle && !ref.item;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- LEFT SELECTION PAST THE TWO-HANDED CHECKS (two-hand test 1, 2026-12-11 17:04: "DRAW FAILED" with every akimbo gate 1) ----
// SetSelectedItem's hand-1 branch, after the three akimbo gates, refuses when the LEFT item's desc vfunc +0x580 is true
// (+BB2230 / jne +BB2238) or when the RIGHT item's is (+BB2266 / jne +BB226E) - the fists count as two-handed, so an empty right
// hand refused every left weapon. Our own hand-1 call runs with those two jumps NOPed and restored right after (game thread; the
// bytes are checked first, a mismatch leaves the call unpatched). The hand-0 branch still clears the left for a two-handed right.
// Test two-hand-3 (17:44:22, the baseball bat): a THIRD refusal, in the pre-check +BC3180 -> +BEFE10: for hand 1 an item of type
// 10..17 must be 12 or 13 (the one-handed melee) - jne +BEFF9E refused the bat (type 16) and every other melee type. NOPed with
// the other two for our own call: any weapon goes to either hand (Jay: "allow any and all two handed weapons ... by either hand").
constexpr int kLeftLifts = 3;
constexpr uintptr_t kTwoHandJmp[kLeftLifts] = { 0xBB2238, 0xBB226E, 0xBEFF9E };
constexpr unsigned char kTwoHandJmpBytes[kLeftLifts][6] = { { 0x0F, 0x85, 0x25, 0x01, 0x00, 0x00 },
                                                            { 0x0F, 0x85, 0xEF, 0x00, 0x00, 0x00 },
                                                            { 0x0F, 0x85, 0x7C, 0x01, 0x00, 0x00 } };
// The hand-0 branch: a two-handed RIGHT item clears the left (+BB22AC vfunc +0x580, je +BB22B4 skips the clear). Jay: "do not
// restrict the other hand" - with left_hand_weapons on the je becomes a jmp for good (installed once, bytes checked first).
constexpr uintptr_t kRightClearsLeftJe = 0xBB22B4;

bool WriteCode(uintptr_t at, const unsigned char* bytes, size_t n)
{
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &old)) { return false; }
    std::memcpy(reinterpret_cast<void*>(at), bytes, n);
    DWORD ignore = 0;
    VirtualProtect(reinterpret_cast<void*>(at), n, old, &ignore);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), n);
    return true;
}

int TwoHanded(uintptr_t item)
{
    if (!item) { return -1; }
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        return reinterpret_cast<bool(__fastcall*)(uintptr_t)>(vt[0x580 / 8])(desc) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool SelectWeapon(uintptr_t player, uintptr_t item, int hand = 0);

// Hand 1 with the two-handed refusals lifted. False = the bytes did not match (nothing patched, plain call made) or refused.
bool SelectLeftAnyPair(uintptr_t player, uintptr_t item, bool* patched)
{
    *patched = false;
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return false; }
    const uintptr_t g = reinterpret_cast<uintptr_t>(gd);
    bool match = true;
    for (int i = 0; i < kLeftLifts; ++i) { match = match && EntryOk(g + kTwoHandJmp[i], kTwoHandJmpBytes[i], 6); }
    static const unsigned char nops[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
    if (match) {
        *patched = true;
        for (int i = 0; i < kLeftLifts; ++i) { *patched = WriteCode(g + kTwoHandJmp[i], nops, 6) && *patched; }
    }
    const bool ok = SelectWeapon(player, item, 1);
    if (match) {
        for (int i = 0; i < kLeftLifts; ++i) { WriteCode(g + kTwoHandJmp[i], kTwoHandJmpBytes[i], 6); }
    }
    return ok;
}

// Once: a two-handed right selection no longer empties the left hand (see kRightClearsLeftJe).
void InstallRightKeepsLeft()
{
    static bool done = false;
    if (done || !LeftHandWeapons) { return; }
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return; }
    done = true;
    const uintptr_t at = reinterpret_cast<uintptr_t>(gd) + kRightClearsLeftJe;
    static const unsigned char je[2] = { 0x74, 0x0F }, jmp[2] = { 0xEB, 0x0F };
    const bool ok = EntryOk(at, je, 2) && WriteCode(at, jmp, 2);
    LOG("[TWO-HANDED] a two-handed RIGHT weapon %s the left hand's weapon (+BB22B4 %s)", ok ? "now KEEPS" : "still CLEARS",
        ok ? "je -> jmp" : "bytes differ - not patched");
}

// The left draw just made: checked again 0.5 s and 3 s later (does the engine keep it, and does the holder get a model?).
uintptr_t g_leftDrawItem = 0;
ULONGLONG g_leftDrawMs = 0;
int g_leftDrawChecks = 0;

bool SelectWeapon(uintptr_t player, uintptr_t item, int hand)
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    const uintptr_t fn = reinterpret_cast<uintptr_t>(gd) + kSetSelectedRva;
    if (!gd || !EntryOk(fn, kSetSelectedEntry, sizeof(kSetSelectedEntry))) { return false; }
    __try {
        using SetFn = void(__fastcall*)(void*, int, void*);
        g_ownSelectMs = GetTickCount64();
        reinterpret_cast<SetFn>(fn)(reinterpret_cast<void*>(player), hand, reinterpret_cast<void*>(item));
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    const bool ok = SelectedItem(player, hand) == item;
    if (ok) { HeldKeepOwn(hand, item); }
    return ok;
}

void ForgetWeaponVisual(WeaponSlot& slot)
{
    slot.eyes = NearEyes{};
    if (slot.carry.active && PromptModelAlive(slot.visual)) {
        const bool hidden = PromptModelSetVisible(slot.visual, false);
        const bool detached = HandCarryReleaseWorld(slot.carry, nullptr, "weapon holster draw");
        if (!hidden || !detached) {
            LOG("[WEAPON-HOLSTER] visual cleanup FAILED: hidden %d, detached %d", hidden ? 1 : 0, detached ? 1 : 0);
            slot.visual = {};
        }
    } else if (slot.carry.active) {
        HandCarryForget(slot.carry, "weapon holster visual no longer exists");
        LOG("[WEAPON-HOLSTER] visual is no longer available for cleanup");
    }
}

// ---- AKIMBO GATES (two-hand plan 2026-12-11) ----
// SetSelectedItem's hand-1 branch asks three player abilities before it pairs two weapons: AkimboGuns +BC0F40 (var +0x1DC0),
// AkimboMelee +BC0F90 (+0x1DE0), AkimboMeleeGuns +BC0FE0 (+0x1DE8) - each bool(player): base = [player+0xE58] (or the global at
// +1C122C8 when byte +0x50 is set and vfunc +0x9C8 says false), var = [[base+0xD0]] + off, value = byte [var+8] bit 0. The bootstrap
// sets them in default_levels.xml ([AKIMBO] in dlvr_bootstrap.log). Here: read them once per player / level and, with
// left_hand_weapons on, set any that are still off (the XML may not reach a loaded save's player). Logged either way.
constexpr uintptr_t kAkimboRva[3] = { 0xBC0F90, 0xBC0F40, 0xBC0FE0 };
constexpr uintptr_t kAkimboVar[3] = { 0x1DE0, 0x1DC0, 0x1DE8 };
constexpr const char* kAkimboName[3] = { "AkimboMelee", "AkimboGuns", "AkimboMeleeGuns" };
constexpr uintptr_t kAkimboGlobalRva = 0x1C122C8;
constexpr unsigned char kAkimboEntry[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0x79, 0x50, 0x00, 0x48, 0x8B, 0xD9, 0x74, 0x14 };

int AkimboRead(uintptr_t gd, uintptr_t player, int i)
{
    const uintptr_t fn = gd + kAkimboRva[i];
    if (!EntryOk(fn, kAkimboEntry, sizeof(kAkimboEntry))) { return -1; }
    __try {
        return reinterpret_cast<bool(__fastcall*)(uintptr_t)>(fn)(player) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

bool AkimboPoke(uintptr_t gd, uintptr_t player, int i)
{
    __try {
        uintptr_t base = *reinterpret_cast<const uintptr_t*>(player + 0xE58);
        if (*reinterpret_cast<const unsigned char*>(player + 0x50)) {
            const auto vt = *reinterpret_cast<const uintptr_t* const*>(player);
            const bool own = reinterpret_cast<bool(__fastcall*)(uintptr_t)>(vt[0x9C8 / 8])(player);
            if (!own) { base = *reinterpret_cast<const uintptr_t*>(gd + kAkimboGlobalRva); }
        }
        if (!base) { return false; }
        const uintptr_t table = **reinterpret_cast<const uintptr_t* const*>(base + 0xD0);
        if (!table) { return false; }
        const uintptr_t var = *reinterpret_cast<const uintptr_t*>(table + kAkimboVar[i]);
        if (!var) { return false; }
        *reinterpret_cast<unsigned char*>(var + 8) |= 1;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void AkimboGates(uintptr_t player, const char* why)
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !player) { return; }
    const uintptr_t g = reinterpret_cast<uintptr_t>(gd);
    int before[3], after[3];
    bool poked[3] = {};
    for (int i = 0; i < 3; ++i) {
        before[i] = AkimboRead(g, player, i);
        after[i] = before[i];
        if (LeftHandWeapons && before[i] == 0) {
            poked[i] = AkimboPoke(g, player, i);
            after[i] = AkimboRead(g, player, i);
        }
    }
    LOG("[AKIMBO] gates (%s, left_hand_weapons %d): %s %d%s, %s %d%s, %s %d%s (1 = the engine pairs a left weapon; -1 = unreadable)",
        why, LeftHandWeapons ? 1 : 0,
        kAkimboName[0], after[0], poked[0] ? (after[0] == 1 ? " (set here)" : " (set here, did NOT take)") : "",
        kAkimboName[1], after[1], poked[1] ? (after[1] == 1 ? " (set here)" : " (set here, did NOT take)") : "",
        kAkimboName[2], after[2], poked[2] ? (after[2] == 1 ? " (set here)" : " (set here, did NOT take)") : "");
}

// Two-hand slots (plan 2026-12-11). hand 0 = right (empty = the fists), hand 1 = left (empty = nothing selected). The left hand's
// weapon is the engine's own hand-1 selection (SetSelectedItem +BB2090, hand 1), unlocked by the AKIMBO abilities the bootstrap sets
// (dlvr_bootstrap.log [AKIMBO]); its drawn model is the holder's +0x1028 (swing.cpp's holder +4128 + 8 * hand).
// ---- GRIP-TO-HOLD / ONE-HAND DROP / PUT AWAY / PICKUP EQUIP (two-hand plan, Jay 2026-12-11) ----
struct HoldState { bool armed = false; uintptr_t item = 0; };
HoldState g_hold[2];
// WEAPONS WD1 (round 18): dying from the first death reaction (boneblend RigReactionType 10..19) to the respawn's new player object, 5 s without one, or 30 s (WD3).
deathkeep::Latch g_death;
bool g_deathKeptSaid[2] = {};   // one 'kept' line per hand per death

float GripSqueeze(int hand, bool* known)
{
    float sq = 0.0f;
    *known = GetControllerSqueeze(hand ? kLeftHand : kRightHand, sq);
    return *known ? sq : 0.0f;
}

bool GripDown(int hand, bool* known)
{
    float sq = 0.0f;
    *known = GetControllerSqueeze(hand ? kLeftHand : kRightHand, sq);
    return *known && sq >= 0.5f;
}

void ArmHold(int hand, uintptr_t item, const char* why)
{
    bool known = false;
    const bool down = GripDown(hand, &known);
    g_hold[hand].armed = GripToHold && down && item;
    g_hold[hand].item = item;
    if (GripToHold) {
        LOG("[GRIP-HOLD] %s hand %s: item %p (%s)%s", hand ? "LEFT" : "RIGHT", g_hold[hand].armed ? "ARMED" : "not armed",
            reinterpret_cast<void*>(item), why, down ? "" : " - the grip was not held at the take");
    }
}

// ===== PHYSICAL TOSS (test vest-21; Jay: "instead of the current drop ... We have actual weight to the items. I need to be able to toss
// a one-handed weapon up into the air, from my right hand, and catch it with my left hand"; plan docs/plans/2026-12-12-physical-weights.md
// Stage 1). The hand's drawn holder (where the weapon is shown) is sampled every game update; on a let-go the weapon goes back to the
// inventory, then the game's drop of that entry at the holder's matrix, physics on, with the hand's velocity x the weight factor. =====
struct HandSample { double ms; float p[3]; float b[9]; };
HandSample g_hs[2][16];
int g_hsN[2] = {}, g_hsHead[2] = {};

double QpcNowMs()
{
    static LARGE_INTEGER f{};
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); }
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

void SampleHands()
{
    const double now = QpcNowMs();
    for (int h = 0; h < 2; ++h) {
        float W[12];
        if (!RigDrawnHolderRead(h, W)) { continue; }
        HandSample& s = g_hs[h][g_hsHead[h]];
        s.ms = now; s.p[0] = W[3]; s.p[1] = W[7]; s.p[2] = W[11];
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { s.b[3 * r + c] = W[4 * r + c]; } }
        g_hsHead[h] = (g_hsHead[h] + 1) % 16;
        if (g_hsN[h] < 16) { ++g_hsN[h]; }
    }
}

// The hand's velocity: the fastest span of >= 30 ms within the last 80 ms (a throw peaks just before the release).
bool HandVelocity(int h, float v[3])
{
    const double now = QpcNowMs();
    float best = -1.0f;
    for (int i = 0; i < g_hsN[h]; ++i) {
        const HandSample& a = g_hs[h][i];
        if (now - a.ms > 80.0) { continue; }
        for (int j = 0; j < g_hsN[h]; ++j) {
            const HandSample& b = g_hs[h][j];
            const double dt = (b.ms - a.ms) / 1000.0;
            if (dt < 0.030) { continue; }
            const float d[3] = { (b.p[0] - a.p[0]) / static_cast<float>(dt), (b.p[1] - a.p[1]) / static_cast<float>(dt),
                                 (b.p[2] - a.p[2]) / static_cast<float>(dt) };
            const float s2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (s2 > best) { best = s2; v[0] = d[0]; v[1] = d[1]; v[2] = d[2]; }
        }
    }
    return best >= 0.0f;
}

// The wrist's spin over the newest ~40 ms (rad/s, world; <= 25) - a let-go item keeps it (L1 (c)).
bool HandSpin(int h, float w[3])
{
    if (g_hsN[h] < 2) { return false; }
    const HandSample& b = g_hs[h][(g_hsHead[h] + 15) % 16];
    for (int k = 1; k < g_hsN[h]; ++k) {
        const HandSample& a = g_hs[h][(g_hsHead[h] + 15 - k) % 16];
        const double dt = (b.ms - a.ms) / 1000.0;
        if (dt > 0.2) { return false; }
        if (dt >= 0.035) { return letgo::Spin(a.b, b.b, static_cast<float>(dt), 25.0f, w); }
    }
    return false;
}
// The spin of an item just let go: its body can come up an update later, so it is tried for 100 ms.
struct SpinPending { void* obj = nullptr; int id = -1; float w[3] = {}; ULONGLONG at = 0; };
SpinPending g_spin[2];
void SpinTick(uintptr_t player, ULONGLONG now)
{
    for (SpinPending& s : g_spin) {
        if (!s.obj) { continue; }
        if (now - s.at > 100 || !HandCarryObjLive(reinterpret_cast<void*>(player), s.obj, s.id) || WeaponDropSpin(s.obj, s.w)) { s = SpinPending{}; }
    }
}

// Weight classes (plan Stage 3, first cut by item type): 1 feather (knives / small melee 11-12, pistols 18, throwables) 1.0,
// 2 light (one-handed melee 13-14, SMGs share 18) 0.85, 3 medium (rifles 21, bows 35, crossbows 37, two-handed sharp 15) 0.65,
// 4 heavy (two-handed blunt 16-17, shotguns 24) 0.5.
float WeightFactor(int type, int* cls)
{
    int c = 2;
    if (type == 11 || type == 12 || type == 18) { c = 1; }
    else if (type == 13 || type == 14) { c = 2; }
    else if (type == 15 || type == 21 || type == 35 || type == 37) { c = 3; }
    else if (type == 16 || type == 17 || type == 24) { c = 4; }
    if (cls) { *cls = c; }
    static const float kF[5] = { 1.0f, 1.0f, 0.85f, 0.65f, 0.5f };
    return kF[c];
}

ULONGLONG g_aimThrowUntil = 0;   // the game has thrown the right hand's weapon: until then its item is looked for and aimed (GameThrowAimTick)
struct GripThrowPending { bool on = false; uintptr_t item = 0; ULONGLONG at = 0; };
GripThrowPending g_gripThrow;

bool TossHand(uintptr_t player, int hand, uintptr_t fists);
bool DropHand(uintptr_t player, int hand, const char* why);

// The grip throw's outcome (test vest-23): refused -> the toss; no answer in 400 ms -> the toss too (the weapon must leave the hand).
void GripThrowTick(uintptr_t player, ULONGLONG now)
{
    if (!g_gripThrow.on) { return; }
    const int r = MeleeThrowGripResult();
    const bool stillHeld = SelectedItem(player, 0) == g_gripThrow.item;
    if (r == 1) { g_gripThrow = GripThrowPending{}; g_aimThrowUntil = now + 250; return; }
    if (r == -1 || now - g_gripThrow.at > 400) {
        g_gripThrow = GripThrowPending{};
        if (!stillHeld) { return; }
        LOG("[TOSS] the game's throw %s - the weapon is TOSSED instead", r == -1 ? "was refused" : "did not answer in 400 ms");
        uintptr_t f = 0;
        Rd(player + kFistsOff, f);
        if (!TossPhysics || !TossHand(player, 0, f)) { DropHand(player, 0, "grip throw refused"); }
    }
}

// STAGE 4 (test vest-23; Jay: "toss another weapon up into the air, swing at it with my equipped weapon, to launch it upon physical
// contact" - every item, not only grenades and blades): every item the toss put in the air is tracked for 4 s (its engine id - never
// read once it is gone); each player update, each hand's held weapon is a line from the hand to its tip (DTrailStart1, a gun's barrel)
// and an airborne item within bat_hit_radius_m of that line is LAUNCHED with the struck point's velocity (the hand's, plus the tip's
// sweep along the line), scaled by the striking weapon's weight against the item's. COST: nothing while nothing is airborne; else per
// update one id lookup + one pose read per item (<= 8) and two element reads per armed hand.
letgo::Hand g_letGo[2];   // what each hand let go of in the last 300 ms (letgo_logic.h); read by LiveTick
struct Airborne { void* obj = nullptr; int id = -1; ULONGLONG at = 0; ULONGLONG lastHit = 0; float wf = 1.0f; int type = -1; bool sharp = false; };
Airborne g_air[8];
float g_tipPrev[2][3] = {}, g_handPrev[2][3] = {};
ULONGLONG g_tipPrevMs[2] = {};
bool g_tipPrevOk[2] = {};

void NoteAirborne(void* obj, int type, float wf, bool sharp, int aimed = 0)
{
    int id = -1;
    if (WeaponFlightNote(obj, xray::kThrown, false, aimed)) { sharp = false; }   // F2: the one flight has it; without the physics plugin the old rule
    if ((!BatHit && !sharp) || !obj || !HandCarryObjIdOf(obj, &id)) { return; }
    int slot = 0;
    for (int i = 0; i < 8; ++i) { if (!g_air[i].obj) { slot = i; break; } if (g_air[i].at < g_air[slot].at) { slot = i; } }
    g_air[slot] = Airborne{ obj, id, GetTickCount64(), 0, wf, type, sharp };
}

float SegPoint(const float p[3], const float a[3], const float b[3], float* tOut)
{
    const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
    const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    float t = l2 > 1e-6f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2 : 0.0f;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    const float q[3] = { ap[0] - t * ab[0], ap[1] - t * ab[1], ap[2] - t * ab[2] };
    *tOut = t;
    return sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
}

// [PROBE: GRENADE-OBJ] test vest-23, log-only: what IS a thrown grenade? For 1.5 s after a throwable leaves the hand (ThrowableBusy's
// falling edge), every 100 ms, the RTTI class of each object within 4 m of the right hand - each class named once per launch (<= 60).
// The next round bats the flying grenade once its class (and a velocity setter on it) is known. COST: off the throw, one bool test.
void GrenadeObjProbe()
{
    static bool s_busy = false;
    static ULONGLONG s_until = 0, s_next = 0;
    static uintptr_t s_seenVt[60] = {};
    static int s_nSeen = 0;
    const bool busy = ThrowableBusy();
    const ULONGLONG now = GetTickCount64();
    if (s_busy && !busy) { s_until = now + 1500; s_next = 0; }
    s_busy = busy;
    if (now >= s_until || now < s_next || s_nSeen >= 60) { return; }
    s_next = now + 100;
    float H[12];
    if (!RigDrawnHolderRead(0, H)) { return; }
    const float c[3] = { H[3], H[7], H[11] };
    uintptr_t objs[64];
    const int n = BodyGrabObjectsNear(c, 4.0f, objs, 64);
    for (int i = 0; i < n && s_nSeen < 60; ++i) {
        uintptr_t vt = 0;
        if (!Rd(objs[i], vt) || !vt) { continue; }
        bool seen = false;
        for (int k = 0; k < s_nSeen; ++k) { if (s_seenVt[k] == vt) { seen = true; break; } }
        if (seen) { continue; }
        s_seenVt[s_nSeen++] = vt;
        char cls[96] = {};
        if (!RttiClassNameOf(objs[i], cls, sizeof(cls))) { strcpy_s(cls, "?"); }
        const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll"), en = GetModuleHandleA("engine_x64_rwdi.dll");
        const uintptr_t g = reinterpret_cast<uintptr_t>(gd), e = reinterpret_cast<uintptr_t>(en);
        LOG("[GRENADE-OBJ] after a throw: object %p class %s vtable %s+%llX", reinterpret_cast<void*>(objs[i]), cls,
            vt > g && vt - g < 0x4000000 ? "gamedll" : vt > e && vt - e < 0x4000000 ? "engine" : "?",
            static_cast<unsigned long long>(vt > g && vt - g < 0x4000000 ? vt - g : vt > e && vt - e < 0x4000000 ? vt - e : vt));
    }
}

void BatTick(uintptr_t player)
{
    GrenadeObjProbe();
    bool any = false;
    const ULONGLONG now = GetTickCount64();
    for (Airborne& a : g_air) {
        if (!a.obj) { continue; }
        if (now - a.at > 4000 || !HandCarryObjLive(reinterpret_cast<void*>(player), a.obj, a.id)) { a = Airborne{}; continue; }
        any = true;
    }
    if (!any) { return; }
    // a THROWN BLADE in flight (stab-and-stick, test vest-23): at speed, an enemy it reaches takes it (stuck + staggered)
    for (Airborne& a : g_air) {
        if (!a.obj || !a.sharp) { continue; }
        float M[12], v[3];
        if (!LidObjWorld(a.obj, M) || !LidObjGetVel(a.obj, v)) { continue; }
        if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 9.0f) { continue; }   // under 3 m/s: falling, not thrown
        const float p[3] = { M[3], M[7], M[11] };
        if (StabStickFlight(player, a.obj, p, v, a.type)) { a = Airborne{}; }
    }
}

// LIVE OBJECTS (test vest-23 round 2; Jay: "all weapons will have physical bodies. So anything the user picks up, or holds it in their
// hand, should be able to move a grenade, or dynamite, or anything else around for that matter. Activated or not."). Each update, a
// MOVING hand (> 1 m/s at its contact line) asks the engine's radius query for the objects around its line - a held weapon's line hand
// -> tip (DTrailStart1 / barrel), an empty hand a 0.08 m ball - and every world item (DroppedItem) and thrown charge (the throwable
// classes: grenade, molotov, mine, poison bomb, flare) inside it takes the impulse of the RELATIVE velocity: v += (contact - v) * k,
// k = 1.5 x the weight ratio (striker / struck, a hand counts as light). Resting, rolling or flying: the same rule; an item moving with
// the hand (just tossed) is not struck. Stuck blades and a charge held by a hand are skipped. COST: nothing while the hands are still; else one
// radius query per moving hand per update.
constexpr uintptr_t kLiveVt[] = { 0x153F4E0 /*DroppedItem*/, 0x1793AC0 /*Grenade*/, 0x17971D8 /*MolotovCocktail*/, 0x1796438 /*Mine*/,
                                  0x1798A18 /*ProximityGrenade*/, 0x1797A20 /*PoisonBomb*/, 0x1790DB8 /*DeveloperGrenade*/,
                                  0x1792720 /*Flare*/, 0x179E468 /*ThrowableObject*/ };
uintptr_t g_gdBase = 0;
// 0 = not a live object, 1 = a world item, 2 = a thrown charge (a live projectile: its own fuse / impact runs)
int LiveKind(uintptr_t obj)
{
    if (!g_gdBase) { g_gdBase = reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll")); }
    uintptr_t vt = 0;
    if (!g_gdBase || !Rd(obj, vt)) { return 0; }
    for (size_t i = 0; i < sizeof(kLiveVt) / sizeof(kLiveVt[0]); ++i) { if (vt == g_gdBase + kLiveVt[i]) { return i == 0 ? 1 : 2; } }
    return 0;
}
// a world item's ItemType ([[obj+1128]+448](obj+1128), DroppedItem::CalculateFlightParams' read), -1 unreadable
int DroppedType(uintptr_t obj)
{
    __try {
        const uintptr_t info = obj + 1128;
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(info);
        using TypeFn = int(__fastcall*)(uintptr_t);
        return (*reinterpret_cast<const TypeFn*>(vt + 448))(info);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// L1 (d): the right hand's throw is the game's own; its item, once in the air, is turned by the same aim rule as the left hand's.
void GameThrowAimTick(uintptr_t player, ULONGLONG now)
{
    if (!g_aimThrowUntil) { return; }
    float H[12];
    if (now > g_aimThrowUntil || !RigDrawnHolderRead(0, H)) { g_aimThrowUntil = 0; return; }
    const float c[3] = { H[3], H[7], H[11] };
    uintptr_t objs[64];
    const int n = BodyGrabObjectsNear(c, 3.0f, objs, 64);
    for (int i = 0; i < n; ++i) {
        void* const o = reinterpret_cast<void*>(objs[i]);
        float M[12], v[3];
        if (LiveKind(objs[i]) != 1 || !g_letGo[0].Quiet(objs[i], DroppedType(objs[i]), now) || !LidObjWorld(o, M) || !LidObjGetVel(o, v)) { continue; }
        if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < throwaim::kMinMps * throwaim::kMinMps) { continue; }   // the game has not launched it yet
        const float p[3] = { M[3], M[7], M[11] };
        char said[200];
        const bool turned = ThrowAimHelp(player, p, v, said, sizeof(said));
        const bool ok = turned && LidObjSetVel(o, v);
        LOG("[TOSS] the game's throw %p in the air at %.1f m/s%s%s", o, sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), said,
            turned && !ok ? " *** velocity NOT set ***" : "");
        WeaponFlightNote(o, xray::kThrown, true, turned ? 1 : 0);   // F2: its hit is the game's, ours is the x-ray
        g_aimThrowUntil = 0;
        return;
    }
}
struct LiveHit { uintptr_t obj = 0; ULONGLONG at = 0; };
LiveHit g_liveHit[16];
bool LiveCooling(uintptr_t obj, ULONGLONG now)
{
    for (const LiveHit& h : g_liveHit) { if (h.obj == obj && now - h.at < 200) { return true; } }
    return false;
}
void LiveNoteHit(uintptr_t obj, ULONGLONG now)
{
    int s = 0;
    for (int i = 0; i < 16; ++i) { if (g_liveHit[i].obj == obj) { s = i; break; } if (g_liveHit[i].at < g_liveHit[s].at) { s = i; } }
    g_liveHit[s] = LiveHit{ obj, now };
}

// RE-GRAB (Jay: "Picking the activated grenade back up should treat the model as a model but the explosive time still prevails"): an
// EMPTY hand squeezing within 0.15 m of a live charge (launched: activated) holds it - each update it is driven to the hand (velocity
// = the hand's plus a pull toward the palm; moved outright when more than 0.25 m away) - and the let-go throws it with the hand's motion
// (the toss rule). Its own fuse never stops: it goes off in the hand if held to the end. A charge gone (exploded) frees the hand.
struct LivePin { uintptr_t obj = 0; int id = -1; bool squeezeWas = false; ULONGLONG at = 0; };
LivePin g_pin[2];
bool LivePinned(uintptr_t obj) { return (g_pin[0].obj && g_pin[0].obj == obj) || (g_pin[1].obj && g_pin[1].obj == obj); }

void LivePinTick(uintptr_t player, const bool empty[2], ULONGLONG now)
{
    for (int h = 0; h < 2; ++h) {
        LivePin& pn = g_pin[h];
        const float sq = BodyGrabSqueezeOf(h ? 0 : 1);
        const bool down = sq >= (pn.squeezeWas ? 0.35f : 0.6f);
        const bool press = down && !pn.squeezeWas;
        pn.squeezeWas = down;
        float H[12];
        if (!RigDrawnHolderRead(h, H)) { continue; }
        const float hp[3] = { H[3], H[7], H[11] };
        if (pn.obj) {
            if (!HandCarryObjLive(reinterpret_cast<void*>(player), reinterpret_cast<void*>(pn.obj), pn.id)) {
                LOG("[LIVE] the charge in the %s hand is gone (it went off) after %.1f s held", h ? "LEFT" : "RIGHT", (now - pn.at) / 1000.0f);
                PulseController(h ? kLeftHand : kRightHand, 1.0f, 200);
                pn = LivePin{ 0, -1, down, 0 };
                continue;
            }
            float hv[3] = { 0.0f, 0.0f, 0.0f };
            HandVelocity(h, hv);
            if (!down) {
                const float hs = sqrtf(hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2]);
                const float boost = 1.0f + 0.8f * fminf(fmaxf((hs - 2.0f) / 4.0f, 0.0f), 1.0f);
                for (float& x : hv) { x *= boost; }
                const bool ok = LidObjSetVel(reinterpret_cast<void*>(pn.obj), hv);
                g_letGo[h].Note(pn.obj, 25, now);
                if (ok) { WeaponFlightNote(reinterpret_cast<void*>(pn.obj), xray::kThrown, false, -1); }   // F3
                LOG("[LIVE] the %s hand let go of the live charge %p at %.2f m/s %s", h ? "LEFT" : "RIGHT", reinterpret_cast<void*>(pn.obj),
                    hs * boost, ok ? "" : "*** velocity NOT set ***");
                pn = LivePin{ 0, -1, false, 0 };
                continue;
            }
            float M[12];
            if (!LidObjWorld(reinterpret_cast<void*>(pn.obj), M)) { continue; }
            const float d[3] = { hp[0] - M[3], hp[1] - M[7], hp[2] - M[11] };
            const float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dl > 0.25f) { ThrowableObjMove(pn.obj, hp); }
            const float v[3] = { hv[0] + d[0] * 20.0f, hv[1] + d[1] * 20.0f, hv[2] + d[2] * 20.0f };
            LidObjSetVel(reinterpret_cast<void*>(pn.obj), v);
            continue;
        }
        if (!press || !empty[h]) { continue; }
        uintptr_t objs[32];
        const int n = BodyGrabObjectsNear(hp, 0.5f, objs, 32);
        uintptr_t best = 0;
        float bestD = 0.15f;
        for (int i = 0; i < n; ++i) {
            if (LiveKind(objs[i]) != 2 || LivePinned(objs[i]) || !ThrowableObjLaunched(objs[i])) { continue; }
            float M[12];
            if (!LidObjWorld(reinterpret_cast<void*>(objs[i]), M)) { continue; }
            const float dx = M[3] - hp[0], dy = M[7] - hp[1], dz = M[11] - hp[2];
            const float dd = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dd < bestD) { bestD = dd; best = objs[i]; }
        }
        int id = -1;
        if (!best || !HandCarryObjIdOf(reinterpret_cast<void*>(best), &id)) { continue; }
        pn = LivePin{ best, id, true, now };
        char cls[96] = {};
        if (!RttiClassNameOf(best, cls, sizeof(cls))) { strcpy_s(cls, "?"); }
        LOG("[LIVE] the %s hand GRABBED the live charge %p (%s) %.2f m from the palm - its fuse keeps running", h ? "LEFT" : "RIGHT",
            reinterpret_cast<void*>(best), cls, bestD);
        PulseController(h ? kLeftHand : kRightHand, 0.9f, 60);
    }
}

}  // namespace
// The HIGGS layer (physworld.cpp): a world item / live charge this file's own scan moves (the bat / hand hits) - not pushed twice.
int FistSwapDroppedType(void* dropped) { return DroppedType(reinterpret_cast<uintptr_t>(dropped)); }
bool FistSwapLiveObject(uintptr_t o) { return o && LiveKind(o) != 0; }
namespace {
// A tossed throwable and a swing with something to bat with (batmagnet_logic.h): it leaves as a kicked one does - same aim, same x-ray, same slow motion.
// 1 = batted, -1 = in reach, not passed yet, 0 = not for the bat (the plain contact decides). why / det: the test that said no (public test 2 W3).
int BatMeets(uintptr_t player, int h, uintptr_t o, int type, const batmag::Line& was, const batmag::Line& line, float dt, const float hv[3], const float tipV[3], const float p[3],
             float touchM, ULONGLONG now, const char** why, char* det, size_t detN)
{
    float v[3];
    if (!LidObjGetVel(reinterpret_cast<void*>(o), v)) { *why = "Tossed"; _snprintf_s(det, detN, _TRUNCATE, "its velocity is unreadable"); return 0; }
    if (!batmag::Tossed({ v[0], v[1], v[2] })) {
        *why = "Tossed";
        _snprintf_s(det, detN, _TRUNCATE, "it moves %.1f m/s level and %+.1f m/s up (a toss: under %.1f level, under %+.1f up)", sqrtf(v[0] * v[0] + v[2] * v[2]), v[1],
                    batmag::kSideMps, batmag::kRiseMps);
        return 0;
    }
    const batmag::V3 p1 = { p[0], p[1], p[2] }, p0 = { p[0] - v[0] * dt, p[1] - v[1] * dt, p[2] - v[2] * dt };
    batmag::Near n;
    const bool hit = batmag::Meets(was, line, p0, p1, touchM, &n);
    if (n.d > batmag::kReachM) { *why = "Meets"; _snprintf_s(det, detN, _TRUNCATE, "it passed %.2f m from the weapon (reach %.2f)", n.d, batmag::kReachM); return 0; }
    if (g_letGo[0].Quiet(o, type, now) || g_letGo[1].Quiet(o, type, now)) {    // it is only just leaving a hand
        *why = "Quiet";
        _snprintf_s(det, detN, _TRUNCATE, "it has only just left the %s hand", g_letGo[0].Quiet(o, type, now) ? "RIGHT" : "LEFT");
        return 0;
    }
    const batmag::V3 c = { hv[0] + (tipV[0] - hv[0]) * n.t, hv[1] + (tipV[1] - hv[1]) * n.t, hv[2] + (tipV[2] - hv[2]) * n.t };
    if (batmag::Len(c) < batmag::kSwingMps) {
        *why = "Meets";
        _snprintf_s(det, detN, _TRUNCATE, "%.2f m from it, but the weapon there (%.0f%% along it) moves %.1f m/s (a swing: %.1f)", n.d, n.t * 100.0f, batmag::Len(c),
                    batmag::kSwingMps);
        return 0;
    }
    const float a[3] = { p[0], p[1] - 0.08f, p[2] }, b[3] = { p[0], p[1] - batmag::kGroundM, p[2] };
    float at[3], nrm[3], look[3], out[3];
    if (PhysWorldRay(player, a, b, at, nrm)) {                                        // on the ground
        *why = "ground";
        _snprintf_s(det, detN, _TRUNCATE, "the ground is %.2f m under it (it lies or rolls: %.2f)", p[1] - at[1], batmag::kGroundM);
        return 0;
    }
    if (!KickAimFrom(player, nullptr, 0.0f, look, nullptr, 0)) { *why = "look"; _snprintf_s(det, detN, _TRUNCATE, "no look way (KickAimFrom refused)"); return 0; }
    if (!batmag::Forward(c, { look[0], look[1], look[2] })) {
        *why = "look";
        const float cl = batmag::Len(c), lk = sqrtf(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
        _snprintf_s(det, detN, _TRUNCATE, "the weapon goes back, not forward or across (cos to the look %.2f, needs > -0.30)",
                    (cl > 1e-4f && lk > 1e-4f) ? (c.x * look[0] + c.y * look[1] + c.z * look[2]) / (cl * lk) : 0.0f);
        return 0;
    }
    if (!hit) { *why = "Meets"; _snprintf_s(det, detN, _TRUNCATE, "in reach (%.2f m), the swing still coming - it never passed it", n.d); return -1; }
    char said[260] = "";
    const float leaves = batmag::Leaves(batmag::Len(c));
    if (!KickAimFrom(player, p, leaves, out, said, sizeof(said)) || !LidObjSetVel(reinterpret_cast<void*>(o), out)) {
        LOG("[BAT] *** %p was met by the %s hand's swing but could not be sent off ***", reinterpret_cast<void*>(o), h ? "LEFT" : "RIGHT");
        *why = "sent";
        _snprintf_s(det, detN, _TRUNCATE, "met, but the aim or the velocity could not be set");
        return 0;
    }
    WeaponFlightNote(reinterpret_cast<void*>(o), xray::kKicked, false, 1);
    ImpactNoteTouch(reinterpret_cast<void*>(o));
    LOG("[BAT] BATTED by the %s hand's swing at %.1f m/s: %s %p (type %d), %.2f m from the weapon at %.0f%% of it, it moved at %.1f m/s -> leaves at %.1f m/s%s", h ? "LEFT" : "RIGHT",
        batmag::Len(c), ThrowableCharge(reinterpret_cast<void*>(o)) > 0 ? "a LIVE charge" : "a throwable", reinterpret_cast<void*>(o), type, n.d, n.t * 100.0f,
        sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), leaves, said);
    return 1;
}
// Public test 2 W3 (0 "[BAT] BATTED" lines in the whole log, nothing said why): one try = a bat-family weapon swinging over 3 m/s past a
// throwable within 1 m of its line. Per hand, the try keeps the test that said no at its NEAREST update; one line when the swing has
// left it (300 ms without it, another throwable, or the swing ends). The rules are not changed. COST: only while a bat swings; a few
// compares per object per update, one line per try (at most 200 a session).
struct BatTry {
    uintptr_t o = 0;
    int type = -1, updates = 0;
    ULONGLONG first = 0, last = 0;
    float bestD = 1e9f, speed = 0.0f;
    bool batted = false;
    const char* why = nullptr;
    char det[200] = {};
};
BatTry g_batTry[2];
long g_batTryLines = 0;
void BatTryFlush(int h)
{
    BatTry& t = g_batTry[h];
    if (t.o && !t.batted && g_batTryLines < 200) {
        ++g_batTryLines;
        LOG("[BAT] NO BAT - the %s hand's swing (%.1f m/s at the tip) passed a throwable %p (type %d), nearest %.2f m from the weapon's line, over %d "
            "update(s) in %llu ms -> said no: %s (%s)%s", h ? "LEFT" : "RIGHT", t.speed, reinterpret_cast<void*>(t.o), t.type, t.bestD, t.updates,
            static_cast<unsigned long long>(t.last - t.first), t.why ? t.why : "?", t.det, g_batTryLines == 200 ? " [the last such line this session]" : "");
    }
    t = BatTry{};
}
void BatTryNote(int h, uintptr_t o, int type, float d, float speed, ULONGLONG now, const char* why, const char* det, bool batted)
{
    BatTry& t = g_batTry[h];
    if (t.o && (t.o != o || now - t.last > 300)) { BatTryFlush(h); }
    if (!t.o) { t.o = o; t.type = type; t.first = now; }
    t.last = now;
    ++t.updates;
    if (speed > t.speed) { t.speed = speed; }
    if (batted) { t.batted = true; }
    if (d <= t.bestD) {
        t.bestD = d;
        t.why = why;
        strncpy_s(t.det, det ? det : "", _TRUNCATE);
    }
}
void LiveTick(uintptr_t player, uintptr_t fists, const bool empty[2])
{
    const ULONGLONG now = GetTickCount64();
    LivePinTick(player, empty, now);
    // An item that left a hand by any other road (the game's throw or drop, whose object is not known here): noted by its type.
    static uintptr_t s_heldWas[2] = {};
    static int s_typeWas[2] = { -1, -1 };
    for (int h = 0; h < 2; ++h) {
        const uintptr_t held = SelectedItem(player, h), cur = held == fists ? 0 : held;
        if (cur == s_heldWas[h]) { continue; }
        if (s_heldWas[h]) { g_letGo[h].Note(0, s_typeWas[h], now); }
        s_heldWas[h] = cur;
        s_typeWas[h] = cur ? ItemType(cur) : -1;
    }
    GameThrowAimTick(player, now);
    if (!BatHit) { g_tipPrevOk[0] = g_tipPrevOk[1] = false; return; }
    for (int h = 0; h < 2; ++h) {
        if (g_batTry[h].o && now - g_batTry[h].last > 300) { BatTryFlush(h); }   // W3: the hand stopped (the tests below never ran)
        const uintptr_t held = SelectedItem(player, h);
        const bool weapon = held && held != fists;
        float H[12];
        if (!RigDrawnHolderRead(h, H) || g_pin[h].obj || (!weapon && !empty[h])) { g_tipPrevOk[h] = false; continue; }
        const float hand[3] = { H[3], H[7], H[11] };
        float tip[3] = { hand[0], hand[1], hand[2] };
        if (weapon) {
            float T[12];
            uintptr_t model = 0;
            int id = -1;
            const char* why = "?";
            if (!HeldItemElementWorld(h, "DTrailStart1", T, &model, &id, &why) && !HeldItemElementWorld(h, "barrel", T, &model, &id, &why)) {
                g_tipPrevOk[h] = false;
                continue;
            }
            tip[0] = T[3]; tip[1] = T[7]; tip[2] = T[11];
        }
        float tipV[3] = { 0.0f, 0.0f, 0.0f };
        const float dt = g_tipPrevOk[h] ? static_cast<float>(now - g_tipPrevMs[h]) / 1000.0f : 0.0f;
        const bool tipVOk = dt > 0.004f && dt < 0.1f;
        if (tipVOk) { for (int k = 0; k < 3; ++k) { tipV[k] = (tip[k] - g_tipPrev[h][k]) / dt; } }
        const batmag::Line lineWas = { { g_handPrev[h][0], g_handPrev[h][1], g_handPrev[h][2] }, { g_tipPrev[h][0], g_tipPrev[h][1], g_tipPrev[h][2] } };
        const batmag::Line lineNow = { { hand[0], hand[1], hand[2] }, { tip[0], tip[1], tip[2] } };
        for (int k = 0; k < 3; ++k) { g_tipPrev[h][k] = tip[k]; g_handPrev[h][k] = hand[k]; }
        g_tipPrevMs[h] = now;
        g_tipPrevOk[h] = true;
        if (!tipVOk) { continue; }
        float hv[3] = { 0.0f, 0.0f, 0.0f };
        HandVelocity(h, hv);
        const float hs2 = hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2], ts2 = tipV[0] * tipV[0] + tipV[1] * tipV[1] + tipV[2] * tipV[2];
        if (hs2 < 1.0f && ts2 < 1.0f) { continue; }   // a still hand moves nothing (and costs nothing)
        const float radius = weapon ? BatHitRadiusM : 0.08f;
        const float mid[3] = { (hand[0] + tip[0]) * 0.5f, (hand[1] + tip[1]) * 0.5f, (hand[2] + tip[2]) * 0.5f };
        const float half = 0.5f * sqrtf((tip[0] - hand[0]) * (tip[0] - hand[0]) + (tip[1] - hand[1]) * (tip[1] - hand[1]) +
                                        (tip[2] - hand[2]) * (tip[2] - hand[2]));
        uintptr_t objs[32];
        const bool bat = weapon && BatMagnet && tipV[0] * tipV[0] + tipV[1] * tipV[1] + tipV[2] * tipV[2] > batmag::kSwingMps * batmag::kSwingMps && WeaponBats(h) == 1;
        // W3: the try's line goes once the swing has left its throwable (or the swing is over)
        if (g_batTry[h].o && (!bat || now - g_batTry[h].last > 300)) { BatTryFlush(h); }
        const float tipMps = sqrtf(ts2);
        // W3: a bat looks 1 m round its line (was 0.75 m past the reach) so a throwable it misses is named too; the tests below are unchanged
        const int n = BodyGrabObjectsNear(mid, half + (bat ? fmaxf(fmaxf(radius, batmag::kReachM) + 0.35f, 1.0f) : radius + 0.15f), objs, 32);
        int cls = 0;
        const float batWf = weapon ? WeightFactor(ItemType(held), &cls) : 1.0f;
        for (int i = 0; i < n; ++i) {
            const uintptr_t o = objs[i];
            const int kind = LiveKind(o);
            if (!kind) { continue; }
            const char* skip = GravGloveHas(reinterpret_cast<void*>(o)) ? "a gravity glove is bringing it"
                             : LiveCooling(o, now)                       ? "it was struck only just now (cooling)"
                             : LivePinned(o)                             ? "a hand holds it (pinned)"
                             : StabStickHolds(reinterpret_cast<void*>(o)) ? "it is stuck in something"
                             : (kind == 2 && ThrowableJustLaunched(o))   ? "the game's throw has only just launched it"
                                                                         : nullptr;
            float M[12];
            const bool haveW = LidObjWorld(reinterpret_cast<void*>(o), M);
            if (skip || !haveW) {
                if (bat && haveW) {   // W3: a throwable the bat never looked at - named by what turned it away
                    const int ty = kind == 1 ? DroppedType(o) : 25;
                    const float q[3] = { M[3], M[7], M[11] };
                    float tq = 0.0f;
                    const float dq = SegPoint(q, hand, tip, &tq);
                    if (wield::LeftThrowable(ty) && dq <= 1.0f) { BatTryNote(h, o, ty, dq, tipMps, now, "skipped", skip, false); }
                }
                continue;
            }
            const float p[3] = { M[3], M[7], M[11] };
            const int type = kind == 1 ? DroppedType(o) : 25;
            if (bat && wield::LeftThrowable(type)) {       // the game's own list: grenades, molotovs, mines, firecrackers, stars
                const char* why = nullptr;
                char det[200] = "";
                const int b = BatMeets(player, h, o, type, lineWas, lineNow, dt, hv, tipV, p, radius, now, &why, det, sizeof(det));
                float tl = 0.0f;
                const float dl = SegPoint(p, hand, tip, &tl);
                if (dl <= 1.0f || b > 0) { BatTryNote(h, o, type, dl, tipMps, now, why, det, b > 0); }
                if (b < 0) { continue; }                 // it hangs in reach, the swing is still coming: not touched before the blow
                if (b > 0) { LiveNoteHit(o, now); PulseController(h ? kLeftHand : kRightHand, 1.0f, 70); continue; }
            }
            float t = 0.0f;
            const float d = SegPoint(p, hand, tip, &t);
            if (d > radius) { continue; }
            if (g_letGo[h].Quiet(o, type, now)) {   // this hand has just let go of it: it passes
                static ULONGLONG s_said[2] = {};
                if (now - s_said[h] > letgo::kQuietMs) {
                    s_said[h] = now;
                    LOG("[BAT] the %s hand passes %p (type %d), which it has just let go of", h ? "LEFT" : "RIGHT", reinterpret_cast<void*>(o), type);
                }
                continue;
            }
            float was[3] = { 0.0f, 0.0f, 0.0f };
            if (!LidObjGetVel(reinterpret_cast<void*>(o), was)) { continue; }
            float cv[3], rel[3];
            for (int k = 0; k < 3; ++k) { cv[k] = hv[k] + (tipV[k] - hv[k]) * t; rel[k] = cv[k] - was[k]; }
            const float rs = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
            if (rs < 1.0f) { continue; }   // moving with the hand (just tossed) or a soft touch: not a hit
            // physics fork test 2: an empty hand reaching for a grenade or a part on the ground (1 - 1.5 m/s) knocked it away 30 times, and a
            // grenade falling onto a still hand bounced off it. An empty hand strikes only when it itself moves like a blow.
            if (!weapon && cv[0] * cv[0] + cv[1] * cv[1] + cv[2] * cv[2] < kEmptyBlowMps * kEmptyBlowMps) { continue; }
            int icls = 0;
            const float itemWf = type >= 0 ? WeightFactor(type, &icls) : 1.0f;
            const float ratio = batWf > 0.0f ? itemWf / batWf : 1.0f;   // weight factors run 1 (light) .. 0.5 (heavy)
            const float k = BatHitScale * (weapon ? 1.5f : 1.0f) * fminf(fmaxf(ratio, 0.5f), 2.0f);
            float nv[3] = { was[0] + rel[0] * k, was[1] + rel[1] * k + (weapon ? 0.6f : 0.0f), was[2] + rel[2] * k };
            const float ns = sqrtf(nv[0] * nv[0] + nv[1] * nv[1] + nv[2] * nv[2]);
            if (ns > 30.0f) { for (float& x : nv) { x *= 30.0f / ns; } }
            const bool ok = LidObjSetVel(reinterpret_cast<void*>(o), nv);
            LiveNoteHit(o, now);
            LOG("[BAT] the %s %s (type %d) STRUCK %s %p (type %d) %.2f m from its line at %.0f%%: relative %.2f m/s -> %.2f m/s (was %.2f %.2f "
                "%.2f) %s", h ? "LEFT" : "RIGHT", weapon ? "hand's weapon" : "EMPTY hand", weapon ? ItemType(held) : -1,
                kind == 1 ? "world item" : "LIVE charge", reinterpret_cast<void*>(o), type, d, t * 100.0f, rs, ns, was[0], was[1], was[2],
                ok ? "set" : "*** NOT SET ***");
            PulseController(h ? kLeftHand : kRightHand, weapon ? 0.8f : 0.5f, 40);
        }
    }
}

// Stab-and-stick (test vest-23): the hand's blade let go INSIDE the enemy nearest the hand - dropped where it is held (no velocity)
// and attached to the bone it went into. A refused attach leaves it dropped there (its physics is on: it falls). False = not in an
// enemy (or no weapon / unreadable): the caller throws or tosses as before.
bool StabHand(uintptr_t player, int hand, uintptr_t fists, int type, bool fromLodge = false)
{
    const uintptr_t held = SelectedItem(player, hand);
    if (!held || held == fists) { return false; }
    StabPick pick;
    if (!(fromLodge && StabStickLodgePick(hand, pick)) && !StabStickPick(hand, type, pick)) { return false; }
    float W[12];
    if (!RigDrawnHolderRead(hand, W)) { return false; }
    WeaponDropPose(hand, W);   // the pose it is drawn in (L1 (c)); the hand's socket only when that is not known
    const bool away = hand ? SelectWeapon(player, 0, 1) : SelectWeapon(player, fists, 0);
    if (!away) { LOG("[STAB] %s hand: the game would not empty the hand - not stuck", hand ? "LEFT" : "RIGHT"); return false; }
    const float v0[3] = { 0.0f, 0.0f, 0.0f };
    char what[400];
    void* dropped = LidTossEntry(reinterpret_cast<void*>(player), reinterpret_cast<void*>(held), 1, W, v0, what, sizeof(what));
    LOG("[STAB] %s hand let go of %s INSIDE body %p (bone %s): %s", hand ? "LEFT" : "RIGHT", pick.mesh, pick.body, pick.bone, what);
    if (!dropped) {
        if (hand) { SelectWeapon(player, held, 1); } else { SelectWeapon(player, held, 0); }
        return false;
    }
    g_hold[hand] = HoldState{};
    g_letGo[hand].Note(reinterpret_cast<uintptr_t>(dropped), type, GetTickCount64());
    StabStickAttach(pick, dropped, W);
    return true;
}

bool TossHand(uintptr_t player, int hand, uintptr_t fists)
{
    const uintptr_t held = SelectedItem(player, hand);
    if (!held || held == fists) { return false; }
    float W[12];
    if (!RigDrawnHolderRead(hand, W)) {
        LOG("[TOSS] %s hand: the drawn hand pose is unreadable - the game's drop instead", hand ? "LEFT" : "RIGHT");
        return false;
    }
    const bool drawnPose = WeaponDropPose(hand, W);
    float hv[3] = { 0.0f, 0.0f, 0.0f }, spin[3] = { 0.0f, 0.0f, 0.0f };
    const bool haveV = HandVelocity(hand, hv), haveSpin = HandSpin(hand, spin);
    int cls = 0;
    const int type = ItemType(held);
    const float wf = WeightFactor(type, &cls);
    // Test vest-23 (Jay: "unable to throw the weapon with enough force"): a real throw needs more than the hand's 1:1 speed (the arm's
    // last flick is lost to the 30 ms span and the tracking): x1.0 up to 2 m/s, rising to x1.8 at 6 m/s and above - a gentle toss to the
    // other hand is unchanged.
    const float hs0 = sqrtf(hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2]);
    const float boost = 1.0f + 0.8f * fminf(fmaxf((hs0 - 2.0f) / 4.0f, 0.0f), 1.0f);
    const float k = wf * TossSpeedScale * boost;
    float v[3] = { hv[0] * k, hv[1] * k, hv[2] * k };
    float sp = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    float cap = 16.0f * wf;
    const char* gazeWhy = "";
    char gazeBuf[160] = {}, aimBuf[200] = {};
    // L1 (d): onto an enemy in the narrow cone, at the throw's own speed, both hands by the one rule; the look only when nobody is there, and
    // never for a toss upward (that is to the other hand).
    if (sp > cap) { for (float& x : v) { x *= cap / sp; } sp = cap; }
    const float from[3] = { W[3], W[7], W[11] };
    const bool aimed = ThrowAimHelp(player, from, v, aimBuf, sizeof(aimBuf)), upward = v[1] > 0.8f * sp;
    if (!aimed && !upward && type >= 11 && type <= 17 && ThrowGazeBlend > 0.0f && hs0 >= ThrowGazeMinMps && sp > 0.01f) {
        float cam[12];
        unsigned age = 0;
        if (CamHookGetRenderedViewMatrix(cam, &age) && age <= 150) {
            float f[3] = { -cam[2], -cam[6], -cam[10] };   // column 2 = back
            const float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
            if (fl > 1e-3f) {
                for (float& x : f) { x /= fl; }
                const float d[3] = { v[0] / sp, v[1] / sp, v[2] / sp };
                const float cosA = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
                if (cosA >= cosf(ThrowGazeConeDeg * 0.01745329f)) {
                    const float b = fminf(ThrowGazeBlend, 1.0f);
                    float n[3] = { d[0] + (f[0] - d[0]) * b, d[1] + (f[1] - d[1]) * b + 0.05f, d[2] + (f[2] - d[2]) * b };   // a touch of lift
                    const float nl = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    const float s2 = fmaxf(sp, ThrowGazeSpeedMps * wf);
                    cap = fmaxf(cap, s2);
                    for (int i = 0; i < 3; ++i) { v[i] = n[i] / nl * s2; }
                    sprintf_s(gazeBuf, " | AIMED %.0f%% toward the look (%.0f deg off it) at %.1f m/s", b * 100.0f, acosf(fminf(cosA, 1.0f)) * 57.29578f, s2);
                    sp = s2;
                } else {
                    sprintf_s(gazeBuf, " | not aimed: %.0f deg from the look (cone %.0f)", acosf(fmaxf(fminf(cosA, 1.0f), -1.0f)) * 57.29578f, ThrowGazeConeDeg);
                }
                gazeWhy = gazeBuf;
            }
        }
    }
    if (sp > cap) { for (float& x : v) { x *= cap / sp; } }
    // back to the inventory first (the drop takes an inventory entry; the selection must not keep pointing at it)
    const bool sharp = StabStickHeldSharp(hand, type);   // read while it is still in the hand
    const bool away = hand ? SelectWeapon(player, 0, 1) : SelectWeapon(player, fists, 0);
    if (!away) {
        LOG("[TOSS] %s hand: the game would not empty the hand - the game's drop instead", hand ? "LEFT" : "RIGHT");
        return false;
    }
    char what[400];
    void* dropped = LidTossEntry(reinterpret_cast<void*>(player), reinterpret_cast<void*>(held), 1, W, v, what, sizeof(what));
    LOG("[TOSS] %s hand let go of item %p (type %d, weight class %d x%.2f): hand %.2f m/s%s%s%s | %s | spin %.1f rad/s%s -> %s", hand ? "LEFT" : "RIGHT",
        reinterpret_cast<void*>(held), type, cls, wf, sqrtf(hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2]),
        haveV ? "" : " (NO samples)", aimBuf, gazeWhy, drawnPose ? "in the pose it was drawn in" : "at the hand's socket (its drawn pose is not known)",
        sqrtf(spin[0] * spin[0] + spin[1] * spin[1] + spin[2] * spin[2]), haveSpin ? "" : " (no samples)", what);
    if (!dropped) {
        // nothing dropped: the weapon is still in the inventory - back into the hand
        if (hand) { SelectWeapon(player, held, 1); } else { SelectWeapon(player, held, 0); }
        return false;
    }
    g_hold[hand] = HoldState{};
    g_letGo[hand].Note(reinterpret_cast<uintptr_t>(dropped), type, GetTickCount64());
    int did = -1;
    if (haveSpin && !WeaponDropSpin(dropped, spin) && HandCarryObjIdOf(dropped, &did)) {
        g_spin[hand] = SpinPending{ dropped, did, { spin[0], spin[1], spin[2] }, GetTickCount64() };
    }
    HandPassNoteDrop(hand, dropped, type);   // M3: either hand can take it again for half a second
    NoteAirborne(dropped, type, wf, sharp, aimed ? 1 : 0);   // stage 4: it can be struck in the air; a blade can stick where it lands
    return true;
}

// The game's own throw-away for ONE hand (the BACKSPACE route of Drop below, one hand): CanDropItem then PullOutWeapon.
bool DropHand(uintptr_t player, int hand, const char* why)
{
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { return false; }
    const uintptr_t can = reinterpret_cast<uintptr_t>(gd) + kCanDropRva, pull = reinterpret_cast<uintptr_t>(gd) + kPullOutRva;
    if (!EntryOk(can, kCanDropEntry, sizeof(kCanDropEntry)) || !EntryOk(pull, kPullOutEntry, sizeof(kPullOutEntry))) {
        LOG("[GRIP-HOLD] %s hand drop REFUSED: CanDropItem / PullOutWeapon bytes differ (another build)", hand ? "LEFT" : "RIGHT");
        return false;
    }
    int canDrop = -1;
    bool faulted = false;
    __try {
        canDrop = reinterpret_cast<char(__fastcall*)(void*, int)>(can)(reinterpret_cast<void*>(player), hand) ? 1 : 0;
        if (canDrop) {
            reinterpret_cast<char(__fastcall*)(void*, unsigned int, char)>(pull)(reinterpret_cast<void*>(player),
                                                                              static_cast<unsigned int>(hand), 0);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { faulted = true; }
    if (canDrop == 1) { HeldKeepOwn(hand, 0); }
    LOG("[GRIP-HOLD] %s hand DROP (%s): CanDropItem %d -> %s", hand ? "LEFT" : "RIGHT", why, canDrop,
        faulted ? "*** FAULTED ***" : canDrop == 1 ? "PullOutWeapon called (the game's throw-away)" : "the game refused the drop");
    return !faulted && canDrop == 1;
}

// The satchel: the hand's weapon back to the inventory - only the selection changes (right -> the fists, left -> nothing).
void PutAway(uintptr_t player, int hand, uintptr_t fists)
{
    const uintptr_t held = SelectedItem(player, hand);
    const char* side = hand ? "LEFT" : "RIGHT";
    if (!held || held == fists) {
        LOG("[SATCHEL] %s hand: nothing to put away", side);
        return;
    }
    const bool ok = hand ? SelectWeapon(player, 0, 1) : SelectWeapon(player, fists, 0);
    LOG("[SATCHEL] %s hand: item %p (type %d) %s", side, reinterpret_cast<void*>(held), ItemType(held),
        ok ? "PUT AWAY - back in the inventory, the hand is empty" : "*** the game would not empty the hand ***");
    if (ok) {
        ForgetHome(WeaponItemId(held));
        g_hold[hand] = HoldState{};
        PulseController(hand ? kLeftHand : kRightHand, 0.5f, 40);
    }
}

void WeaponHolsterAction(uintptr_t player, uintptr_t vis, int index, int hand)
{
    if (index == weaponholster::kSatchel) {
        uintptr_t f = 0;
        Rd(player + kFistsOff, f);
        PutAway(player, hand, f);
        return;
    }
    WeaponSlot& slot = g_weaponSlots[index];
    const char* side = hand ? "LEFT" : "RIGHT";
    const Hand pulseHand = hand ? kLeftHand : kRightHand;
    uintptr_t fists = 0;
    if (!Rd(player + kFistsOff, fists) || !fists || ItemType(fists) != kFistsType) {
        LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: fists unavailable", kWeaponSlotNames[index], side);
        return;
    }
    const uintptr_t right = SelectedItem(player, 0), left = SelectedItem(player, 1);
    const uintptr_t held = hand ? left : right;
    const bool handEmpty = hand ? left == 0 : right == fists;
    LOG("[WEAPON-HOLSTER] %s (%s hand) selection: right %p type %d, left %p type %d, fists %p, slot item %p",
        kWeaponSlotNames[index], side, reinterpret_cast<void*>(right), ItemType(right), reinterpret_cast<void*>(left),
        ItemType(left), reinterpret_cast<void*>(fists), reinterpret_cast<void*>(slot.ref.item));
    const weaponholster::Action action = weaponholster::DecideHand(slot.ref.handle != 0, handEmpty, held != 0);
    if (action == weaponholster::Action::RefuseOccupied) {
        LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: slot holds a weapon and this hand is not empty", kWeaponSlotNames[index], side);
        return;
    }
    if (action == weaponholster::Action::RefuseEmpty) {
        LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: slot and hand are both empty", kWeaponSlotNames[index], side);
        return;
    }
    if (action == weaponholster::Action::Draw) {
        const uintptr_t item = slot.ref.item;
        if (!item) {
            LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: slot reference has no item", kWeaponSlotNames[index], side);
            return;
        }
        bool patched = false;
        const int twoL = TwoHanded(item), twoR = TwoHanded(right);
        const bool selected = hand ? (LeftHandWeapons ? SelectLeftAnyPair(player, item, &patched) : SelectWeapon(player, item, 1))
                                   : SelectWeapon(player, item, 0);
        if (hand) {
            LOG("[WEAPON-HOLSTER] %s (LEFT hand) selection: item two-handed %d, right item %p two-handed %d, two-handed checks %s -> %s",
                kWeaponSlotNames[index], twoL, reinterpret_cast<void*>(right), twoR, patched ? "LIFTED for this call" : "as the game has them",
                selected ? "SELECTED" : "refused");
            if (selected) { g_leftDrawItem = item; g_leftDrawMs = GetTickCount64(); g_leftDrawChecks = 0; }
        }
        if (!selected) {
            // The engine refuses a left-hand pair the akimbo abilities do not allow (or a two-handed weapon in the left hand).
            LOG("[WEAPON-HOLSTER] %s (%s hand) DRAW FAILED: native selection refused (item type %d, other hand type %d%s)",
                kWeaponSlotNames[index], side, ItemType(item), ItemType(hand ? right : left),
                hand ? "; see [AKIMBO] in dlvr_bootstrap.log and the akimbo gates line" : "");
            if (hand) { AkimboGates(player, "after a refused left draw"); }
            return;
        }
        ForgetWeaponVisual(slot);
        if (!SetWeaponRef(slot.ref, 0)) {
            LOG("[WEAPON-HOLSTER] %s (%s hand) DRAW: item selected but reference cleanup FAILED", kWeaponSlotNames[index], side);
            return;
        }
        ForgetHome(slot.keepId);
        slot.homeId = slot.keepId;
        slot.keepId = -1;
        slot.keepPending = false;
        LOG("[WEAPON-HOLSTER] %s (%s hand) DRAW: item %p selected", kWeaponSlotNames[index], side, reinterpret_cast<void*>(item));
        g_lastDrawSlot[hand ? 1 : 0] = index;
        g_drawProbe[hand ? 1 : 0] = DrawProbe{ item, GetTickCount64() };
        ArmHold(hand, item, "holster draw");
        PulseController(pulseHand, 0.6f, 40);
        return;
    }
    // test 33 (Jay's J4 / J5): the chest pistol and the belts take a PISTOL, and only while the vest slots they share are empty.
    if (weaponholster::PistolOnly(index)) {
        const int ht = ItemType(held);
        if (ht != weaponholster::kPistolType) {
            LOG("[%s] %s (%s hand) REFUSED: item type %d is not a pistol (%d) - this holster takes pistols only",
                index <= weaponholster::kChestRight ? "VEST" : "BELT", kWeaponSlotNames[index], side, ht, weaponholster::kPistolType);
            PulseController(pulseHand, 0.9f, 25);
            return;
        }
        if (!VestPistolSpotFree(index)) {
            LOG("[%s] %s (%s hand) REFUSED: a vest item sits there - take it off first", index <= weaponholster::kChestRight ? "VEST" : "BELT",
                kWeaponSlotNames[index], side);
            PulseController(pulseHand, 0.9f, 25);
            return;
        }
    }
    uintptr_t model = 0;
    char mesh[128] = {};
    void* body = const_cast<void*>(BoneProbeCapturedModel());
    const uintptr_t modelOff = hand ? 0x1028 : 0x1020;
    if (!Rd(vis + modelOff, model) || !model || HeldItemInventoryItem(model) != held ||
        !ItemMeshName(model, mesh, sizeof(mesh)) || !body) {
        LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: equipped item, mesh or body model unavailable (model %p)",
            kWeaponSlotNames[index], side, reinterpret_cast<void*>(model));
        return;
    }
    // The hang (Jay after test vest-13): the hand's grip at the slot, its twist kept, the blade / barrel down - read from the weapon
    // as it is held now, before the hand is emptied. The model hangs on the slot's body frame (vest.cpp WeaponSlotRel).
    WeaponSlotHangAt(index, body, model, hand, ItemType(held));
    int bone = -1;
    float rel[12];
    if (!WeaponSlotRel(index, body, &bone, rel)) {
        LOG("[WEAPON-HOLSTER] %s REFUSED: the body frame is not ready yet", kWeaponSlotNames[index]);
        return;
    }
    if (slot.visual.object && !PromptModelAlive(slot.visual)) { slot.visual = {}; }
    if ((!slot.visual.object && !PromptModelCreate(reinterpret_cast<void*>(player), mesh, slot.visual)) ||
        !PromptModelSetMesh(slot.visual, mesh)) {
        LOG("[WEAPON-HOLSTER] %s REFUSED: visual creation failed for %s", kWeaponSlotNames[index], mesh);
        return;
    }
    void* copy = static_cast<char*>(slot.visual.object) - 40;
    if (!HandCarryTakeWorld(slot.carry, copy, body, bone, rel)) {
        slot.visual = {};
        LOG("[WEAPON-HOLSTER] %s REFUSED: could not attach visual", kWeaponSlotNames[index]);
        return;
    }
    if (!PromptModelSetVisible(slot.visual, true)) {
        ForgetWeaponVisual(slot);
        LOG("[WEAPON-HOLSTER] %s REFUSED: could not attach visual", kWeaponSlotNames[index]);
        return;
    }
    if (!SetWeaponRef(slot.ref, held)) {
        ForgetWeaponVisual(slot);
        LOG("[WEAPON-HOLSTER] %s REFUSED: game reference could not be attached", kWeaponSlotNames[index]);
        return;
    }
    // Empty the hand: right -> the fists, left -> nothing.
    if (!SelectWeapon(player, hand ? 0 : fists, hand)) {
        if (!SetWeaponRef(slot.ref, 0)) { LOG("[WEAPON-HOLSTER] reference cleanup FAILED after refused stow"); }
        ForgetWeaponVisual(slot);
        LOG("[WEAPON-HOLSTER] %s (%s hand) REFUSED: game would not empty the hand", kWeaponSlotNames[index], side);
        return;
    }
    slot.keepId = WeaponItemId(held);
    slot.keepType = ItemType(held);
    ForgetHome(slot.keepId);
    slot.homeId = -1;
    // WEAPONS WD1: another slot that only remembers this kind of weapon (it left the inventory, or 20 tries found nothing) forgets it, else it
    // takes this weapon at the next respawn (test 16 16:34 / 16:37: the pickaxe stored on the right thigh came back on the left shoulder).
    for (int j = 0; j < weaponholster::kSlots; ++j) {
        WeaponSlot& other = g_weaponSlots[j];
        if (deathkeep::StaleSameKind(j, index, slot.keepId, other.keepId, other.ref.handle != 0)) {
            LOG("[WEAPON-HOLSTER] %s forgets the weapon it remembered (ID %d, not in the inventory): the same kind is now on the %s",
                kWeaponSlotNames[j], other.keepId, kWeaponSlotNames[index]);
            other.keepId = -1;
            other.keepPending = false;
        }
    }
    strncpy_s(slot.keepMesh, mesh, _TRUNCATE);
    slot.keepPending = false;
    LOG("[WEAPON-HOLSTER] %s (%s hand) STORED: item %p (ID %d) mesh %s", kWeaponSlotNames[index], side, reinterpret_cast<void*>(held),
        slot.keepId, mesh);
    if (index == weaponholster::kChestLeft || index == weaponholster::kChestRight) {
        LOG("[VEST] PISTOL on slots %s (the %s column) - the other column still takes two items", index == weaponholster::kChestLeft ?
            "upper left + lower left" : "upper right + lower right", index == weaponholster::kChestLeft ? "left" : "right");
    } else if (index == weaponholster::kBeltLeft || index == weaponholster::kBeltRight) {
        LOG("[BELT] %s takes item %p (pistol, mesh %s)", index == weaponholster::kBeltLeft ? "LEFT" : "RIGHT", reinterpret_cast<void*>(held), mesh);
    }
    g_hold[hand] = HoldState{};
    PulseController(pulseHand, 0.6f, 40);
}

// THE DROP (trace 20261202_1640): exactly the game's BACKSPACE route - case 62's gates, then CanDropItem -> PullOutWeapon for hand 1,
// then hand 0 (the game's own order). PullOutWeapon starts the "Destroyed_Throw" animation; the item leaves the hand during it, so the
// result is logged as "started", and CheckHeldItems' [ITEM] / [GRIP] lines show the hand change.
void Drop(uintptr_t player)
{
    unsigned char blocked = 1;
    uintptr_t ctrl = 0;
    unsigned char aiming = 1;
    uint32_t state = 0;
    if (!Rd(player + kDropBlockOff, blocked) || !Rd(player + kMeleeCtlOff, ctrl) || !ctrl || !Rd(ctrl + 788, aiming) ||
        !Rd(ctrl + 272, state)) {
        Line("DROP REFUSED: the player's drop gates are unreadable (byte +%llu, melee controller +%llu) - nothing changed",
             static_cast<unsigned long long>(kDropBlockOff), static_cast<unsigned long long>(kMeleeCtlOff));
        return;
    }
    if (blocked || aiming || state - 18u <= 1u) {
        Line("DROP REFUSED by the game's own gates (as BACKSPACE would be): byte +9896 = %u, throw aiming %u, melee state %u (18 / 19 "
             "refuse) - nothing changed", blocked, aiming, state);
        return;
    }
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd) { Line("DROP REFUSED: gamedll_x64_rwdi.dll is not loaded"); return; }
    const uintptr_t can = reinterpret_cast<uintptr_t>(gd) + buildrva::Gd(kCanDropRva);
    const uintptr_t pull = reinterpret_cast<uintptr_t>(gd) + buildrva::Gd(kPullOutRva);
    if (!EntryOk(can, kCanDropEntry, sizeof(kCanDropEntry)) || !EntryOk(pull, kPullOutEntry, sizeof(kPullOutEntry))) {
        Line("DROP REFUSED: gamedll+%llX (CanDropItem) / +%llX (PullOutWeapon) do not start with their bytes (patched or another build) "
             "- nothing changed", static_cast<unsigned long long>(kCanDropRva), static_cast<unsigned long long>(kPullOutRva));
        return;
    }
    using CanDropFn = char(__fastcall*)(void*, int);
    using PullOutFn = char(__fastcall*)(void*, unsigned int, char);
    int canH[2] = { -1, -1 };
    bool faulted = false;
    __try {
        for (int h = 1; h >= 0; --h) {   // the game's order: hand 1, then hand 0
            canH[h] = reinterpret_cast<CanDropFn>(can)(reinterpret_cast<void*>(player), h) ? 1 : 0;
            if (canH[h]) { reinterpret_cast<PullOutFn>(pull)(reinterpret_cast<void*>(player), static_cast<unsigned int>(h), 0); HeldKeepOwn(h, 0); }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { faulted = true; }
    Line("%s: CanDropItem hand 1 %d, hand 0 %d -> PullOutWeapon called for %s (the game's throw-away; the fists refuse it themselves)",
         faulted ? "*** DROP FAULTED ***" : "DROP started", canH[1], canH[0],
         canH[0] == 1 && canH[1] == 1 ? "both hands" : canH[0] == 1 ? "hand 0 (right)" : canH[1] == 1 ? "hand 1 (left)" : "neither hand");
}

}  // namespace

void FistSwapPublishWheel(bool show, int hot)
{
    InterlockedExchange(&g_hot, show ? hot : 0);
    InterlockedExchange64(&g_showMs, static_cast<LONG64>(GetTickCount64()));
    const LONG was = InterlockedExchange(&g_show, show ? 1 : 0);
    // Closed (a 1 -> 0 change only): the next opening starts unavailable until the game thread has checked again (a request is
    // re-checked there anyway).
    if (was && !show) { InterlockedExchange(&g_avail, 0); }
}

bool FistSwapLeftGripIsFist() { return LeftGripFist && InterlockedCompareExchange(&g_leftEmptyV, 0, 0) != 0; }

bool FistSwapHoldArmed(int hand) { return GripToHold && g_hold[hand ? 1 : 0].armed; }

bool FistSwapIsWeapon(uintptr_t item)
{
    if (!item) { return false; }
    int t = -1;
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        t = reinterpret_cast<int(__fastcall*)(uintptr_t)>(vt[0x1C0 / 8])(desc);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    const unsigned long long gunMask = 0x2501FC0000ull;
    return (t >= 11 && t <= 17) || (t >= 0 && t <= 37 && ((gunMask >> t) & 1ull));
}

uintptr_t FistSwapHeldItem(uintptr_t player, int hand, int* type)
{
    if (type) { *type = -1; }
    if (!player || FistSwapHandEmpty(player, hand)) { return 0; }
    const uintptr_t held = SelectedItem(player, hand);
    if (type) { *type = ItemType(held); }
    return held;
}

bool FistSwapItemName(uintptr_t item, char* out, int cap)
{
    if (!out || cap < 2) { return false; }
    out[0] = 0;
    const int id = WeaponItemId(item);
    return id >= 0 && ArmoryItemNameById(id, out, static_cast<size_t>(cap));
}

int FistSwapLeftHeldClass() { return static_cast<int>(g_leftHeldClass); }
int FistSwapQuiverSlot() { return static_cast<int>(g_quiverSlot); }

bool FistSwapHoldsCharge(int hand) { return hand >= 0 && hand <= 1 && g_pin[hand].obj != 0; }

bool FistSwapHandEmpty(uintptr_t player, int hand)
{
    if (!player) { return false; }
    const uintptr_t held = SelectedItem(player, hand);
    if (hand) { return held == 0; }
    uintptr_t f = 0;
    return !held || (Rd(player + kFistsOff, f) && held == f);
}

bool FistSwapEquip(uintptr_t player, int hand, uintptr_t entry, const char* why)
{
    if (!player || !entry) { return false; }
    uintptr_t fists = 0;
    Rd(player + kFistsOff, fists);
    // The game may have selected the new weapon into the RIGHT hand by itself at the take: a LEFT equip empties the right first.
    // The weapon the right hand held goes back into it; an empty one gets the fists.
    const uintptr_t kept = HeldKeepExpect(0);
    if (hand == 1 && SelectedItem(player, 0) == entry && fists) { SelectWeapon(player, kept && kept != entry ? kept : fists, 0); }
    bool patched = false;
    const bool ok = hand ? SelectLeftAnyPair(player, entry, &patched) : SelectWeapon(player, entry, 0);
    LOG("[PICKUP-EQUIP] EQUIP %s hand (%s): inventory item %p type %d -> %s%s", hand ? "LEFT" : "RIGHT", why,
        reinterpret_cast<void*>(entry), ItemType(entry), ok ? "SELECTED in the hand" : "*** the game refused the selection ***",
        hand && patched ? " (two-handed checks lifted)" : "");
    if (ok) {
        if (hand) { g_leftDrawItem = entry; g_leftDrawMs = GetTickCount64(); g_leftDrawChecks = 0; }
        ArmHold(hand, entry, "pickup");
        PulseController(hand ? kLeftHand : kRightHand, 0.7f, 50);
    }
    return ok;
}

// test 32 (MAIN, WEAPONS P2 item 2, Jay: "let go of the trigger ... still hold the weapon with my left hand ... then regrip it"): the held
// item moves to the other hand's slot by the game's own selection. Right -> left is the left pickup's path (the right emptied to the
// fists, then SelectLeftAnyPair with the two-handed refusals lifted); left -> right empties the left, then selects it right. A refusal
// puts the item back where it was. The receiving hand's grip-hold is armed (its grip is down - it already holds the weapon).
bool HeldItemMoveHand(int fromHand, int toHand)
{
    if ((fromHand != 0 && fromHand != 1) || toHand != 1 - fromHand) { return false; }
    int why = -1;
    const uintptr_t player = RigGamePlayerObject(&why);
    const char* from = fromHand ? "LEFT" : "RIGHT";
    const char* to = toHand ? "LEFT" : "RIGHT";
    if (!player || why != 0) { LOG("[HANDOVER] MOVE %s -> %s REFUSED: no local player", from, to); return false; }
    uintptr_t fists = 0;
    Rd(player + kFistsOff, fists);
    const uintptr_t item = SelectedItem(player, fromHand);
    if (!item || item == fists) { LOG("[HANDOVER] MOVE %s -> %s REFUSED: the %s hand holds nothing", from, to, from); return false; }
    if (!FistSwapHandEmpty(player, toHand)) {
        LOG("[HANDOVER] MOVE %s -> %s REFUSED: the %s hand already holds item %p", from, to, to,
            reinterpret_cast<void*>(SelectedItem(player, toHand)));
        return false;
    }
    bool ok = false, patched = false;
    if (fromHand == 0) {
        ok = fists && SelectWeapon(player, fists, 0) && SelectLeftAnyPair(player, item, &patched);
        if (!ok) { SelectWeapon(player, item, 0); }
    } else {
        ok = SelectWeapon(player, 0, 1) && SelectWeapon(player, item, 0);
        if (!ok) { bool p2 = false; SelectLeftAnyPair(player, item, &p2); }
    }
    LOG("[HANDOVER] MOVE %s -> %s: item %p type %d -> %s%s", from, to, reinterpret_cast<void*>(item), ItemType(item),
        ok ? "NOW IN THE " : "*** the game REFUSED - put back in the ", ok ? to : from);
    if (ok) {
        g_hold[fromHand] = HoldState{};
        if (toHand) { g_leftDrawItem = item; g_leftDrawMs = GetTickCount64(); g_leftDrawChecks = 0; }
        ArmHold(toHand, item, "hand-over");
    }
    return ok;
}

uintptr_t FistSwapSlotItem(uintptr_t player, int hand) { return SelectedItem(player, hand ? 1 : 0); }

// heldkeep.cpp: the weapon a hand should hold back into its slot (0 = empty it). armed: the hand held it by its grip - opened meanwhile, it is
// let go of now, as it would have been.
bool HeldItemPut(uintptr_t player, int hand, uintptr_t item, bool armed)
{
    uintptr_t fists = 0;
    Rd(player + kFistsOff, fists);
    if (hand == 1 && item && SelectedItem(player, 0) == item && (!fists || !SelectWeapon(player, fists, 0))) { return false; }
    bool patched = false;
    const bool ok = hand ? (item ? SelectLeftAnyPair(player, item, &patched) : SelectWeapon(player, 0, 1)) : (item || fists) && SelectWeapon(player, item ? item : fists, 0);
    if (ok) { g_hold[hand ? 1 : 0] = item && armed ? HoldState{ true, item } : HoldState{}; }
    return ok;
}

void FistSwapNotePad(unsigned dpadBits)
{
    if (dpadBits) { InterlockedExchange64(&g_userSwitchMs, static_cast<LONG64>(GetTickCount64())); }
}

void FistSwapRequest(int kind)
{
    InterlockedExchange64(&g_userSwitchMs, static_cast<LONG64>(GetTickCount64()));
    InterlockedExchange64(&g_wantMs, static_cast<LONG64>(GetTickCount64()));
    InterlockedExchange(&g_want, kind);
}

bool FistSwapBadges(int* hot)
{
    const bool show = ShowFresh() && g_avail != 0;
    if (hot) { *hot = show ? static_cast<int>(g_hot) : 0; }
    return show;
}

bool FistSwapAvailable() { return g_avail != 0; }

void WeaponHolsterRequest(int slot, int hand)
{
    if (!WeaponHolsterExperimental || slot < 0 || slot >= weaponholster::kTargets) { return; }
    AcquireSRWLockExclusive(&g_weaponRequestLock);
    const bool pending = g_weaponRequest != 0;
    if (!pending) {
        g_weaponRequestMs = GetTickCount64();
        g_weaponRequest = weaponholster::EncodeRequest(slot, hand);
    }
    ReleaseSRWLockExclusive(&g_weaponRequestLock);
    if (pending) {
        LOG("[WEAPON-HOLSTER] request refused: another interaction is pending");
    }
}

void FistSwapTraceShoulder(bool pressed)
{
    if (!DiagPickupEquip) { return; }
    const ULONGLONG now = GetTickCount64();
    InterlockedExchange64(&g_traceUntil, static_cast<LONG64>(now + (pressed ? 60000 : 3000)));
    InterlockedExchange64(&g_traceNext, 0);
    const LONG seq = InterlockedIncrement(&g_traceSeq);
    LOG("[SHOULDER-TRACE] event %ld: shoulder %s; observing only", seq, pressed ? "press" : "release");
}

void FistSwapGameTick(void* vis)
{
    const ULONGLONG now = GetTickCount64();
    const bool trace = DiagPickupEquip && now < static_cast<ULONGLONG>(g_traceUntil) &&
                       now >= static_cast<ULONGLONG>(g_traceNext);
    if (!ShowFresh() && g_want == 0 && !trace && !WeaponHolsterExperimental && !g_weaponPlayer && !VestEnable) { return; }
    if (!vis || !TryAcquireSRWLockExclusive(&g_tickLock)) { return; }
    int why = -1;
    const uintptr_t local = RigGamePlayerObject(&why);
    uintptr_t visualPlayer = 0;
    if (!local || why != 0 || !Rd(reinterpret_cast<uintptr_t>(vis) + 0x50, visualPlayer) || visualPlayer != local) {
        ReleaseSRWLockExclusive(&g_tickLock);   // another entity's tail, or no local player: not ours
        return;
    }
    BoneProbeOfferVis(vis);
    // PF2 (test 15): after a respawn the HUD hook publishes the new player some calls later than this tick asks for it - until then the queries ran on the old, freed one
    if (BodyGrabPlayer() != reinterpret_cast<void*>(local)) {
        static unsigned s_lines = 0;
        if (s_lines++ < 60) { LOG("[PLAYER] the game tick has a new player object: %p -> %p", BodyGrabPlayer(), reinterpret_cast<void*>(local)); }
        BodyGrabPublishPlayer(reinterpret_cast<void*>(local));
    }
    const int a = Availability(local);
    HeldKeepTick(local, vis, a == 0, static_cast<ULONGLONG>(g_userSwitchMs), HandsStayEmpty);   // first: the slots say what the hands hold
    SampleHands();                 // test vest-21: the drawn hands' positions for a let-go's velocity (TossHand)
    SpinTick(local, GetTickCount64());
    for (int h = 0; h < 2; ++h) {   // an armed hand that moves as for a throw: the enemies ahead are looked at (they are led if they walk)
        float v[3], H[12];
        if (!g_hold[h].armed || !HandVelocity(h, v) || v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 9.0f || !RigDrawnHolderRead(h, H)) { continue; }
        const float p[3] = { H[3], H[7], H[11] };
        ThrowAimWatch(local, p, v);
    }
    GripThrowTick(local, GetTickCount64());   // test vest-23: a grip throw the game refused -> the toss
    {   // test vest-23: stuck blades - forget the gone ones, pull one free for a reaching empty hand
        uintptr_t f = 0;
        Rd(local + kFistsOff, f);
        const uintptr_t r = SelectedItem(local, 0), l = SelectedItem(local, 1);
        const bool empty[2] = { (!r || r == f) && !LidHandCarrying(0), !l && !LidHandCarrying(1) };
        int heldType[2] = { -1, -1 };
        if (!empty[0] && r && r != f) { heldType[0] = ItemType(r); }
        if (!empty[1] && l) { heldType[1] = ItemType(l); }
        StabStickTick(local, empty, heldType);
        for (int h = 0; h < 2; ++h) {
            if (!StabStickTakeWrench(h)) { continue; }
            // the lodge tore the weapon from the hand: let go of it INSIDE the body (the drawn hand is still on the pin) - it stays stuck
            const bool stuck = heldType[h] >= 0 && StabHand(local, h, f, heldType[h], true);
            if (!stuck) { DropHand(local, h, "the lodge tore it from the hand"); }
            StabStickLodgeEnd(h, stuck ? "the weapon was torn from the hand - left stuck in the body" : "the weapon was torn from the hand - dropped");
        }
        // test vest-25: the physical layer - the world stops hands and weapons, they shove bodies; a weapon pushed far into a wall drops
        PropIndexTick(local);      // the prop index (propindex.cpp): every prop user below asks it
        DlxTick(local);            // DLX (dlxhost.cpp): plugins load on the first update, then tasks + the frame message
        PhysWorldTick(local, empty, heldType);
        for (int h = 0; h < 2; ++h) {
            if (PhysWorldTakeDrop(h) && heldType[h] >= 0) { DropHand(local, h, "pushed too far into a surface (physics_drop_dist_m)"); }
        }
        HeavyPropTick(local);      // Round C
        RegripTick(local);         // Round D: grab the weapon anywhere (after the weapon bodies are posed): heavy world objects - unfixed, held by the point, rolled, kicked (before the impact monitor)
        ImpactTick(local);         // Round A: props / thrown bodies hitting enemies, handled enemies slammed into the world
        if (const uintptr_t o = ThrowableTakeLaunched()) {   // F3: a thrown charge flies too; a star or a knife of the game's has the game's hit
            if (LiveKind(o) == 2) { WeaponFlightNote(reinterpret_cast<void*>(o), xray::kThrown, ThrowableCharge(reinterpret_cast<void*>(o)) < 0, -1); }
        }
        ShotTick(local);           // shot.h: what is in the hands, for a picture asked for
        WeaponFlightTick(local);   // F2: all that flies, thrown or kicked
        BatTick(local);            // stage 4: a thrown blade in flight sticking in an enemy
        LiveTick(local, f, empty); // round 2: held weapons / empty hands moving world items and live charges; re-grabbing a live charge
    }
    BodyHolsterTick(local, vis);   // the weapon slots on the body model (vest.cpp): zones, editor, markers - before the vest's editor
    VestGameTick(local, vis);   // the chest vest (vest.cpp)
    {
        int lt = -1;
        const uintptr_t lh = FistSwapHeldItem(local, 1, &lt);
        {
            int rt0 = -1;
            const uintptr_t rh0 = FistSwapHeldItem(local, 0, &rt0);
            InterlockedExchange(&g_heldTypeV[0], rh0 ? rt0 : -1);
            InterlockedExchange(&g_heldTypeV[1], lh ? lt : -1);
        }
        const unsigned long long gunMask = 0x2501FC0000ull;   // boneblend ItemCtlPlace's gun types
        const LONG cls = !lh ? 0 : (lt >= 11 && lt <= 17) ? 1 : (lt >= 0 && lt <= 37 && ((gunMask >> lt) & 1ull)) ? 2 : 3;
        const LONG was = InterlockedExchange(&g_leftHeldClass, cls);
        if (was != cls) { LOG("[LTRIGGER] the left hand now holds %s (type %d)", cls == 0 ? "nothing" : cls == 1 ? "a melee weapon" : cls == 2 ? "a GUN" : "another item", lt); }
        LeftFireTick(local, cls == 2);   // test vest-20: the left trigger drives the game's LEFT fire controller (leftfire.cpp)
        // THE QUIVER (test vest-22, Jay: "If a bow is equipped, a quiver is automatically equipped on the opposite shoulder. Moving a
        // weapon on that shoulder into the inventory, not dropping it ... this will also prevent us from placing a found weapon onto that
        // shoulder"): a bow (35) / crossbow (37) in one hand claims the OPPOSITE shoulder slot (left hand -> the right shoulder, slot 1;
        // right hand -> the left shoulder, slot 0). A weapon holstered there goes back to the inventory (it never left it: the slot only
        // forgets it); the slot refuses a holster while the quiver is on it.
        int rt = -1;
        FistSwapHeldItem(local, 0, &rt);
        const int q = (lt == 35 || lt == 37) ? 1 : (rt == 35 || rt == 37) ? 0 : -1;
        const LONG qWas = InterlockedExchange(&g_quiverSlot, q);
        if (q != qWas) {
            LOG("[QUIVER] %s", q < 0 ? "no bow / crossbow in a hand - the quiver is put away, both shoulders hold weapons again"
                                     : q == 1 ? "a bow / crossbow in the LEFT hand - the quiver is on the RIGHT shoulder"
                                              : "a bow / crossbow in the RIGHT hand - the quiver is on the LEFT shoulder");
        }
        if (q >= 0 && g_weaponSlots[q].ref.handle) {
            ForgetWeaponVisual(g_weaponSlots[q]);
            const bool refOk = SetWeaponRef(g_weaponSlots[q].ref, 0);
            g_weaponSlots[q].keepId = -1;
            g_weaponSlots[q].keepPending = false;
            LOG("[QUIVER] the weapon holstered on the %s went back to the INVENTORY (not dropped) - the quiver takes that shoulder%s",
                kWeaponSlotNames[q], refOk ? "" : " (*** reference cleanup FAILED ***)");
        }
    }
    ArmoryTick(local);          // the in-game armory (armory.cpp, test vest-16) - idle: two volatile loads
    void* currentLevel = nullptr;
    const bool levelReady = (WeaponHolsterExperimental || g_weaponPlayer) &&
                            PromptModelPlayerLevel(reinterpret_cast<void*>(local), &currentLevel);
    if ((WeaponHolsterExperimental || g_weaponPlayer) && !levelReady) {
        static bool saidLevel = false;
        if (!saidLevel) {
            LOG("[WEAPON-HOLSTER] paused: current player level unavailable");
            saidLevel = true;
        }
    }
    if (levelReady && g_weaponPlayer &&
        (g_weaponPlayer != local || g_weaponLevel != currentLevel || !WeaponHolsterExperimental)) {
        for (WeaponSlot& slot : g_weaponSlots) {
            if (slot.ref.handle && !SetWeaponRef(slot.ref, 0)) {
                LOG("[WEAPON-HOLSTER] reference cleanup FAILED during reset");
            }
            if (g_weaponPlayer == local && g_weaponLevel == currentLevel) { ForgetWeaponVisual(slot); }
            else { HandCarryForget(slot.carry, "weapon holster player or level changed"); }
            slot.visual = {};
            slot.ref = WeaponRef{};
            if (slot.keepId < 0 && slot.homeId >= 0) { slot.keepId = slot.homeId; }   // it was in a hand: back to the holster it came from
            slot.homeId = -1;
            slot.keepPending = slot.keepId >= 0 && WeaponHolsterExperimental;
            slot.keepLost = false;
            slot.keepTries = 0;
            slot.keepTryMs = 0;
        }
        g_weaponPlayer = 0;
        g_weaponLevel = nullptr;
        AcquireSRWLockExclusive(&g_weaponRequestLock);
        g_weaponRequest = 0;
        ReleaseSRWLockExclusive(&g_weaponRequestLock);
        LOG("[WEAPON-HOLSTER] session slots reset (the inventory was not changed)");
    }
    if (levelReady && WeaponHolsterExperimental) {
        if (!g_weaponPlayer) {
            LOG("[WEAPON-HOLSTER] experimental mode active for this player and level");
            AkimboGates(local, "player / level start");
            g_levelStartMs = now;
            g_lastRight = 0;
            static bool s_fromFile = false;
            if (!s_fromFile) {   // the first level of this session: last session's holsters
                s_fromFile = true;
                const holsterkeep::Data& d = HolsterKeepLoaded();
                for (int i = 0; i < weaponholster::kSlots; ++i) {
                    WeaponSlot& slot = g_weaponSlots[i];
                    if (d.w[i].id < 0 || slot.ref.handle || slot.keepId >= 0) { continue; }
                    slot.keepId = d.w[i].id;
                    slot.keepType = d.w[i].type;
                    strncpy_s(slot.keepMesh, d.w[i].mesh, _TRUNCATE);
                    if (d.w[i].hangOk) { WeaponSlotHangSet(i, d.w[i].hang); }
                    slot.keepPending = true;
                    slot.keepLost = false;
                    slot.keepTries = 0;
                    slot.keepTryMs = 0;
                }
            }
        }
        g_weaponPlayer = local;
        g_weaponLevel = currentLevel;
        // Put the kept weapons back (after a death / load): 3 s after the level start (the body and inventory settle), every second,
        // up to 20 tries per slot. The inventory entry of the kept ID that is in neither hand; its visual on the slot's bone.
        for (int i = 0; i < weaponholster::kSlots; ++i) {
            WeaponSlot& slot = g_weaponSlots[i];
            if (!slot.keepPending || now < g_levelStartMs + 3000 || now < slot.keepTryMs) { continue; }
            slot.keepTryMs = now + 1000;
            if (++slot.keepTries > 20) {
                slot.keepPending = false;
                // WEAPONS HO1: how much of the inventory was read says whether it was there at all (test 16: it was - another slot was restored from it)
                static uintptr_t lastE[512];
                static int lastId[512], lastN[512];
                const int all = LidInvList(lastE, lastId, lastN, 512);
                int same = 0;
                for (int k = 0; k < all; ++k) { if (lastId[k] == slot.keepId) { ++same; } }
                LOG("[WEAPON-HOLSTER] KEPT %s: the inventory reads %d entries, %d of ID %d", kWeaponSlotNames[i], all, same, slot.keepId);
                // after a load the slot is free but remembers it (a mission without the player's gear, another save): tried again at the next load
                LOG("[WEAPON-HOLSTER] %s: the kept weapon (ID %d, type %d) is not in the inventory or is in a hand - slot free%s", kWeaponSlotNames[i],
                    slot.keepId, slot.keepType, slot.keepLost ? " (it left the inventory: forgotten)" : ", tried again at the next load");
                if (slot.keepLost) { slot.keepId = -1; }
                continue;
            }
            static uintptr_t invE[512];
            static int invId[512], invN[512];
            const int n = LidInvList(invE, invId, invN, 512);
            uintptr_t found = 0;
            for (int k = 0; k < n && !found; ++k) {
                if (invId[k] != slot.keepId || !invE[k] || SelectedItem(local, 0) == invE[k] || SelectedItem(local, 1) == invE[k]) { continue; }
                if (slot.keepType >= 0 && ItemType(invE[k]) != slot.keepType) { continue; }   // a changed item list: not the same thing
                bool taken = false;
                for (int j = 0; j < weaponholster::kSlots; ++j) { if (j != i && g_weaponSlots[j].ref.item == invE[k]) { taken = true; } }
                if (!taken) { found = invE[k]; }
            }
            void* body = const_cast<void*>(BoneProbeCapturedModel());
            int bone = -1;
            float rel[12];
            if (!found || !body || !WeaponSlotRel(i, body, &bone, rel)) { continue; }   // the hang stored at the STORE is kept
            if (slot.visual.object && !PromptModelAlive(slot.visual)) { slot.visual = {}; }
            if ((!slot.visual.object && !PromptModelCreate(reinterpret_cast<void*>(local), slot.keepMesh, slot.visual)) ||
                !PromptModelSetMesh(slot.visual, slot.keepMesh)) { slot.visual = {}; continue; }
            void* copy = static_cast<char*>(slot.visual.object) - 40;
            if (!HandCarryTakeWorld(slot.carry, copy, body, bone, rel) || !PromptModelSetVisible(slot.visual, true) ||
                !SetWeaponRef(slot.ref, found)) {
                ForgetWeaponVisual(slot);
                continue;
            }
            slot.keepPending = false;
            LOG("[WEAPON-HOLSTER] %s RESTORED after the load: item %p (ID %d) mesh %s (try %d)", kWeaponSlotNames[i],
                reinterpret_cast<void*>(found), slot.keepId, slot.keepMesh, slot.keepTries);
        }
        for (int i = 0; i < weaponholster::kSlots; ++i) {
            WeaponSlot& slot = g_weaponSlots[i];
            if (!slot.ref.handle && slot.carry.active && !slot.keepPending) {
                // sold or dropped - or the game is tearing the level down before we see the new player: look for it before forgetting it
                ForgetWeaponVisual(slot);
                slot.keepPending = slot.keepId >= 0;
                slot.keepLost = true;
                slot.keepTries = 0;
                slot.keepTryMs = now + 1000;
                LOG("[WEAPON-HOLSTER] %s: the game invalidated its item reference (ID %d) - looked for in the inventory", kWeaponSlotNames[i], slot.keepId);
            } else if (slot.ref.handle && slot.ref.item &&
                       (SelectedItem(local, 0) == slot.ref.item || SelectedItem(local, 1) == slot.ref.item)) {
                const bool rightSelected = SelectedItem(local, 0) == slot.ref.item;
                const bool leftSelected = SelectedItem(local, 1) == slot.ref.item;
                const weaponholster::ExternalSelection decision =
                    weaponholster::ResolveExternalSelection(rightSelected, leftSelected, a == 0, ThrowableBusy());
                if ((decision == weaponholster::ExternalSelection::RestoreRight ||
                     decision == weaponholster::ExternalSelection::ClearLeft) && now >= slot.externalRetryMs) {
                    slot.externalRetryMs = now + 1000;
                    bool restored = false;
                    if (decision == weaponholster::ExternalSelection::RestoreRight) {
                        uintptr_t fists = 0;
                        const bool haveFists = Rd(local + kFistsOff, fists) && fists && ItemType(fists) == kFistsType;
                        restored = haveFists && SelectWeapon(local, fists, 0);
                    } else {
                        restored = SelectWeapon(local, 0, 1);
                    }
                    LOG("[WEAPON-HOLSTER] %s external selection (%s hand): %s; slot %s", kWeaponSlotNames[i],
                        decision == weaponholster::ExternalSelection::RestoreRight ? "right" : "left",
                        restored ? "hand emptied" : "FAILED to empty the hand", slot.ref.handle ? "retained" : "invalidated by game");
                }
            }
            static long s_relVer[weaponholster::kSlots] = {};
            const long ver = WeaponSlotVersion();
            float rel[12];
            int relBone = -1;
            void* relBody = const_cast<void*>(BoneProbeCapturedModel());
            if (slot.ref.handle && slot.carry.active && ver != s_relVer[i] && relBody && WeaponSlotRel(i, relBody, &relBone, rel)) {
                s_relVer[i] = ver;
                if (HandCarryRelChanged(slot.carry, rel) &&
                    (!PromptModelAlive(slot.visual) || !HandCarrySetWorldLocal(slot.carry, rel))) {
                    LOG("[WEAPON-HOLSTER] %s visual adjustment FAILED", kWeaponSlotNames[i]);
                    HandCarryForget(slot.carry, "weapon holster visual adjustment failed");
                    slot.visual = {};
                }
            }
            if (slot.carry.active && slot.visual.object && PromptModelAlive(slot.visual)) {
                const bool was = slot.eyes.off, cut = NearEyesCut(slot.eyes, static_cast<char*>(slot.visual.object) - 40, slot.keepMesh, kWeaponSlotNames[i]);
                if (cut != was) { PromptModelSetVisible(slot.visual, !cut); }
            }
        }
        ReportHolsters();
        InstallRightKeepsLeft();
        InterlockedExchange(&g_leftEmptyV, SelectedItem(local, 1) == 0 ? 1 : 0);
        for (int h = 0; h < 2; ++h) {
            DrawProbe& dp = g_drawProbe[h];
            if (!dp.item) { continue; }
            uintptr_t m = 0;
            if (Rd(reinterpret_cast<uintptr_t>(vis) + (h ? 0x1028 : 0x1020), m) && m && HeldItemInventoryItem(m) == dp.item) {
                LOG("[DRAW-TIMING] %s hand: the drawn weapon's model is in the hand %llu ms after the draw", h ? "LEFT" : "RIGHT", now - dp.at);
                dp = DrawProbe{};
            } else if (now - dp.at > 3000) {
                LOG("[DRAW-TIMING] %s hand: the drawn weapon's model was NOT seen in the hand within 3 s", h ? "LEFT" : "RIGHT");
                dp = DrawProbe{};
            }
        }
        const bool deathStart = g_death.Update(RigReactionType(), local, now);
        if (g_death.ended != deathkeep::End::None) {
            LOG("[DEATH] over after %llu ms: %s -> a let-go works again", g_death.total,
                g_death.ended == deathkeep::End::NewPlayer ? "a new player object"
                : g_death.ended == deathkeep::End::Quiet ? "the same player object, no death reaction for 5 s (a revive, or a respawn on the old address)"
                                                         : "the hard end, 30 s");
        }
        if (deathStart) {
            g_deathKeptSaid[0] = g_deathKeptSaid[1] = false;
            const uintptr_t r = SelectedItem(local, 0), l = SelectedItem(local, 1);
            // WEAPONS WD2: with death_lose_hand_weapon on, each hand's weapon (both hands: akimbo too) leaves the inventory now
            uintptr_t fists = 0;
            Rd(local + kFistsOff, fists);
            const char* fate[2] = { "kept", "kept" };
            for (int h = 0; h < 2; ++h) {
                const uintptr_t it = h ? l : r;
                if (!deathkeep::LoseAtDeath(DeathLoseHandWeapon, it != 0, it && FistSwapIsWeapon(it), it && it == fists)) {
                    if (!it || it == fists) { fate[h] = "empty"; }
                    continue;
                }
                const int id = WeaponItemId(it);
                if (DropHand(local, h, "lost at the death (death_lose_hand_weapon)")) {
                    ForgetHome(id);   // its holster does not look for it after the respawn
                    g_hold[h] = HoldState{};
                    fate[h] = "REMOVED from the inventory (it fell where you died)";
                } else {
                    fate[h] = "kept (the game refused the drop)";
                }
            }
            LOG("[DEATH] the player is dying: right hand %p (type %d) %s, left hand %p (type %d) %s | death_lose_hand_weapon %d | a let-go keeps "
                "what is left in the hand until the respawn (WEAPONS WD1 / WD2)", reinterpret_cast<void*>(r), r ? ItemType(r) : -1, fate[0],
                reinterpret_cast<void*>(l), l ? ItemType(l) : -1, fate[1], DeathLoseHandWeapon ? 1 : 0);
        }
        for (int h = 0; h < 2; ++h) {
            bool known = false;
            const bool down = StabStickGripStays(h, GripDown(h, &known));   // S2: not a let-go in the jolt of a pierce
            // Test two-hand-3: a weapon selected from the inventory wheel was never armed, so letting go did not drop it. Any WEAPON
            // in the hand arms the hold the first time its grip closes on it (then letting go drops it, as a drawn one).
            const uintptr_t inHand = SelectedItem(local, h);
            if (GripToHold && known && down && inHand && !g_hold[h].armed && FistSwapIsWeapon(inHand) &&
                !FistSwapHandEmpty(local, h)) {
                g_hold[h] = HoldState{ true, inHand };
                LOG("[GRIP-HOLD] %s hand ARMED: item %p (grip closed on a weapon already in the hand)", h ? "LEFT" : "RIGHT",
                    reinterpret_cast<void*>(inHand));
            }
            // FAST HOLSTER (Jay after test two-hand-6: "I need to be able to holster almost instantly"): inside a FREE slot (or the
            // satchel) the hold ends on the first loosening of the grip - the squeeze falling `give` below its highest since the hand
            // entered the zone - instead of the full release (< 0.5). holster_release_speed 1 -> give 0.03 (instant), 0 -> 0.45.
            static float s_zoneRef[2] = { -1.0f, -1.0f };
            bool fastRelease = false;
            // PHYSICS N2: over an open bucket or in it no holster catches the weapon: let go, it falls in
            const bool overOpen = g_hold[h].armed && PropOpenUnderWeapon(h);
            {
                int fz = -1;
                unsigned long long fzMs = 0;
                const bool inFree = g_hold[h].armed && GripToHold && known && !overOpen && WeaponZoneNow(h, &fz, &fzMs) && now - fzMs < 200 &&
                                    (fz == weaponholster::kSatchel || (fz < weaponholster::kSlots && !g_weaponSlots[fz].ref.handle));
                bool sqKnown = false;
                const float sq = GripSqueeze(h, &sqKnown);
                if (!inFree || !sqKnown) {
                    s_zoneRef[h] = -1.0f;
                } else {
                    if (sq > s_zoneRef[h]) { s_zoneRef[h] = sq; }
                    float spd = HolsterReleaseSpeed < 0.0f ? 0.0f : (HolsterReleaseSpeed > 1.0f ? 1.0f : HolsterReleaseSpeed);
                    const float give = 0.45f - 0.42f * spd;
                    fastRelease = sq < s_zoneRef[h] - give;
                }
            }
            const weaponholster::HoldStep hs = fastRelease ? weaponholster::HoldStep::Drop
                                             : weaponholster::StepHold(g_hold[h].armed && GripToHold, known, down,
                                                                       SelectedItem(local, h) == g_hold[h].item);
            if (fastRelease) { s_zoneRef[h] = -1.0f; }
            if (hs == weaponholster::HoldStep::Disarm) { g_hold[h] = HoldState{}; }
            else if (hs == weaponholster::HoldStep::Drop) {
                g_hold[h] = HoldState{};
                // Test two-hand-4 (Jay: "I just drop them ... automatically slot the weapon into the holster when we let go of the grip,
                // at the haptic feedback zone"): let go IN a free slot = holster it, in the satchel = put it away; anywhere else = drop.
                int z = -1;
                unsigned long long zMs = 0;
                const bool inZone = !overOpen && WeaponZoneNow(h, &z, &zMs) && now - zMs < 300;
                if (deathkeep::KeepOnLetGo(g_death.dying)) {
                    // WEAPONS WD1 (test 16 deaths #5 / #6: the let-go 1.0-1.6 s into the death tossed the rifle / pistol into the world, lost to
                    // the holster after the respawn): while dying a let-go does nothing - the weapon stays in the hand and goes back on the
                    // holster it came from at the respawn.
                    if (!g_deathKeptSaid[h]) {
                        g_deathKeptSaid[h] = true;
                        LOG("[DEATH] %s hand let go of item %p while DYING -> kept in the hand (no toss, drop or throw)", h ? "LEFT" : "RIGHT",
                            reinterpret_cast<void*>(SelectedItem(local, h)));
                    }
                } else if (inZone && z < weaponholster::kSlots && z == static_cast<int>(g_quiverSlot)) {
                    LOG("[GRIP-HOLD] %s hand let go AT the %s, which holds the QUIVER -> kept in the hand (grip again to hold it)",
                        h ? "LEFT" : "RIGHT", kWeaponSlotNames[z]);
                    PulseController(h ? kLeftHand : kRightHand, 0.9f, 25);
                } else if (inZone && z < weaponholster::kSlots && !g_weaponSlots[z].ref.handle) {
                    LOG("[GRIP-HOLD] %s hand let go AT the %s -> holstered there", h ? "LEFT" : "RIGHT", kWeaponSlotNames[z]);
                    WeaponHolsterAction(local, reinterpret_cast<uintptr_t>(vis), z, h);
                } else if (inZone && z == weaponholster::kSatchel && !PackFits(SelectedItem(local, h))) {
                    // BP1: a weapon on the body takes no place, so the backpack's own limit is asked here
                    LOG("[GRIP-HOLD] %s hand let go at the satchel, [PACKROOM] the BACKPACK IS FULL -> kept in the hand (a holster or a drop takes it)",
                        h ? "LEFT" : "RIGHT");
                    PulseController(h ? kLeftHand : kRightHand, 0.9f, 25);
                } else if (inZone && z == weaponholster::kSatchel) {
                    LOG("[GRIP-HOLD] %s hand let go AT the satchel -> put away", h ? "LEFT" : "RIGHT");
                    uintptr_t f = 0;
                    Rd(local + kFistsOff, f);
                    PutAway(local, h, f);
                } else if (inZone) {
                    LOG("[GRIP-HOLD] %s hand let go at the %s, which is FULL -> kept in the hand (grip again to hold it)",
                        h ? "LEFT" : "RIGHT", kWeaponSlotNames[z]);
                    PulseController(h ? kLeftHand : kRightHand, 0.9f, 25);
                } else if (TwoHandKeepsOnLetGo(h)) {
                    // test 31 (WEAPONS P2 item 2, Jay: "let go of the trigger ... still hold the weapon with my left hand"): the other hand
                    // keeps it - no drop, throw or stab. Holster / satchel / quiver above keep priority.
                    LOG("[GRIP-HOLD] %s hand let go - the OTHER hand keeps the item (TwoHandKeepsOnLetGo): no drop", h ? "LEFT" : "RIGHT");
                } else {
                    int nearSlot = -1;
                    float nearM = 0.0f;
                    static unsigned s_missed = 0;
                    if (WeaponFreeSlotNear(h, &nearSlot, &nearM) && nearM < 0.8f && s_missed++ < 200) {   // WEAPONS HO1
                        LOG("[GRIP-HOLD] %s hand let go OUTSIDE every slot: the nearest free one is the %s at %.3f m", h ? "LEFT" : "RIGHT", kWeaponSlotNames[nearSlot], nearM);
                    }
                    uintptr_t f = 0;
                    Rd(local + kFistsOff, f);
                    // Test vest-23: a trigger-readied melee throw is open - the let-go belongs to it (the toss broke it: test 22's
                    // LOST #2 200 ms after a [TOSS]). A FAST right-hand melee let-go = the game's own throw (damage + stick); a
                    // refusal falls back to the toss (GripThrowTick).
                    const int ty = ItemType(SelectedItem(local, h));
                    float hv[3] = { 0.0f, 0.0f, 0.0f };
                    const float hs = HandVelocity(h, hv) ? sqrtf(hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2]) : 0.0f;
                    const bool isGun = ty >= 0 && ty <= 37 && ((0x2501FC0000ull >> ty) & 1ull);
                    int back = -1;
                    if (GunReturnHolster && isGun) {
                        const int last = g_lastDrawSlot[h];
                        auto fits = [&](int k) {
                            return !g_weaponSlots[k].ref.handle && k != static_cast<int>(g_quiverSlot) &&
                                   (!weaponholster::PistolOnly(k) || (ty == weaponholster::kPistolType && VestPistolSpotFree(k)));
                        };
                        if (last >= 0 && last < weaponholster::kSlots && fits(last)) {
                            back = last;
                        } else {
                            for (int k = 0; k < weaponholster::kSlots && back < 0; ++k) {
                                if (fits(k)) { back = k; }
                            }
                        }
                    }
                    if (GunReturnHolster && isGun) {
                        if (back >= 0) {
                            LOG("[GRIP-HOLD] %s hand let go of a GUN (type %d) -> RETURNED to the %s (gun_return_holster)", h ? "LEFT" : "RIGHT", ty,
                                kWeaponSlotNames[back]);
                            WeaponHolsterAction(local, reinterpret_cast<uintptr_t>(vis), back, h);
                        } else {
                            LOG("[GRIP-HOLD] %s hand let go of a GUN (type %d) -> every holster is full: back to the satchel (gun_return_holster)",
                                h ? "LEFT" : "RIGHT", ty);
                            PutAway(local, h, f);
                        }
                    } else if (h == 0 && MeleeThrowBusy()) {
                        LOG("[TOSS] RIGHT hand let go during a trigger-readied throw - the throw owns it (no toss)");
                    } else if (StabHand(local, h, f, ty)) {
                        // stuck into the enemy it was let go in (stabstick.cpp)
                    } else if (ty >= 11 && ty <= 17 && StabStickLastGap() <= 0.5f && TossPhysics && TossHand(local, h, f)) {
                        // Test vest-25 (Jay: "the stick and stab ... used the actual throw animation damage numbers ... I want to adjust the
                        // stick and stab damage to be a regular weapon hit, while the throw can be increased damage"): a fast let-go with the
                        // blade within 0.5 m of a body is a stab follow-through, not a throw - the physics toss (it sticks; a stagger hit),
                        // never the game's throw damage. A throw from further away is the game's throw as before.
                        LOG("[TOSS] %s hand let go %.2f m from a body at %.2f m/s - POINT-BLANK: a toss (sticks, regular hit), not the game's "
                            "throw", h ? "LEFT" : "RIGHT", StabStickLastGap(), hs);
                    } else if (h == 0 && ThrowEnable && ty >= 11 && ty <= 17 && hs >= GripThrowSpeed) {
                        LOG("[TOSS] RIGHT hand let go at %.2f m/s (>= %.2f) with a melee weapon (type %d) -> the GAME'S THROW", hs,
                            GripThrowSpeed, ty);
                        MeleeThrowRequestGrip();
                        HeldKeepOwn(0, 0);
                        g_gripThrow = GripThrowPending{ true, SelectedItem(local, h), now };
                    } else if (!TossPhysics || !TossHand(local, h, f)) {
                        DropHand(local, h, "grip released while holding");
                    }
                }
            }
            // A hand that HOLDS an armed weapon at a free slot (or the satchel) is told once: let go there and it is holstered.
            int zh = -1;
            unsigned long long zhMs = 0;
            const bool zoneLive = g_hold[h].armed && !overOpen && WeaponZoneNow(h, &zh, &zhMs) && now - zhMs < 200 &&
                                  (zh == weaponholster::kSatchel || (zh >= 0 && zh < weaponholster::kSlots && !g_weaponSlots[zh].ref.handle));
            XrPosef gp{};
            const bool gpOk = GetControllerGripPose(h ? kLeftHand : kRightHand, gp);
            const float gpAt[3] = { gp.position.x, gp.position.y, gp.position.z };
            HolsterStayBuzz(h, kBuzzWeapon, zoneLive && gpOk ? zh : -1, gpAt, 0.9f, 30);
        }
        if (g_leftDrawItem && g_leftDrawChecks < 2 && now - g_leftDrawMs >= (g_leftDrawChecks == 0 ? 500u : 3000u)) {
            ++g_leftDrawChecks;
            uintptr_t lm = 0;
            Rd(reinterpret_cast<uintptr_t>(vis) + 0x1028, lm);
            const uintptr_t leftNow = SelectedItem(local, 1);
            LOG("[WEAPON-HOLSTER] LEFT draw check %llu ms after: left selection %s (now %p), left hand model %p%s",
                now - g_leftDrawMs, leftNow == g_leftDrawItem ? "KEPT" : "LOST", reinterpret_cast<void*>(leftNow),
                reinterpret_cast<void*>(lm), lm ? "" : " (NO MODEL - the engine did not draw it)");
            if (g_leftDrawChecks == 2) { g_leftDrawItem = 0; }
        }
        // hands_stay_empty: a weapon the GAME put in the right hand with no choice by the player - at a load (the first 15 s of a level,
        // whatever was there) or from the fists (a safe-zone exit) - goes back to the fists. Our own selections and anything within
        // 1.5 s of a D-pad / wheel choice are the player's. Rate-limited to one try a second; every revert is logged.
        if (HandsStayEmpty && a == 0 && !ThrowableBusy()) {
            uintptr_t fists = 0;
            const uintptr_t right = SelectedItem(local, 0);
            const bool haveFists = Rd(local + kFistsOff, fists) && fists && ItemType(fists) == kFistsType;
            const ULONGLONG userMs = static_cast<ULONGLONG>(g_userSwitchMs);
            const bool chosen = now - userMs < kUserSwitchMs || now - g_ownSelectMs < kOwnSelectMs;
            const bool loading = now - g_levelStartMs < kLevelStartGuardMs && userMs < g_levelStartMs;
            const bool fromFists = g_lastRight == fists;
            if (haveFists && right && right != fists && !chosen && (loading || fromFists) && now >= g_emptyRetryMs) {
                g_emptyRetryMs = now + 1000;
                const int type = ItemType(right);
                const bool restored = SelectWeapon(local, fists, 0);
                LOG("[HANDS] the game put item %p (type %d) in the right hand by itself (%s, no D-pad / wheel choice) -> %s",
                    reinterpret_cast<void*>(right), type, loading ? "level start" : "from the fists",
                    restored ? "fists restored" : "FAILED to restore the fists");
            }
            if (const uintptr_t r = SelectedItem(local, 0); r == fists || FistSwapIsWeapon(r)) { g_lastRight = r; }   // not the gap after a throw
        }
        AcquireSRWLockExclusive(&g_weaponRequestLock);
        const LONG request = g_weaponRequest;
        const ULONGLONG requestMs = g_weaponRequestMs;
        g_weaponRequest = 0;
        ReleaseSRWLockExclusive(&g_weaponRequestLock);
        if (request) {
            const ULONGLONG age = GetTickCount64() - requestMs;
            if (age > kRequestMaxAgeMs || a != 0) {
                LOG("[WEAPON-HOLSTER] request refused: %s", age > kRequestMaxAgeMs ? "expired" : WhyName(a));
            } else {
                int slotIndex = 0, hand = 0;
                if (weaponholster::DecodeRequest(static_cast<int>(request), &slotIndex, &hand)) {
                    WeaponHolsterAction(local, reinterpret_cast<uintptr_t>(vis), slotIndex, hand);
                }
            }
        } else if (!WeaponHolsterExperimental) {
            AcquireSRWLockExclusive(&g_weaponRequestLock);
            g_weaponRequest = 0;
            ReleaseSRWLockExclusive(&g_weaponRequestLock);
        }
    }
    if (trace) { TraceShoulder(local, a, now); }
    InterlockedExchange(&g_avail, a == 0 ? 1 : 0);
    if (!g_saidFirst || a != g_lastWhy) {
        Line("%savailability: %s", g_saidFirst ? "" : "FIRST (logged unconditionally) - ", WhyName(a));
        g_saidFirst = true;
        g_lastWhy = a;
    }
    const LONG kind = InterlockedExchange(&g_want, 0);
    if (kind != 0) {
        const char* what = kind == 2 ? "DROP" : "FISTS";
        const ULONGLONG age = GetTickCount64() - static_cast<ULONGLONG>(g_wantMs);
        if (age > kRequestMaxAgeMs) {
            Line("%s request EXPIRED: %llu ms old (> %llu) - no local player update in time", what, age, kRequestMaxAgeMs);
        } else if (a != 0) {
            Line("%s request REFUSED: %s", what, WhyName(a));
        } else if (kind == 2) {
            Drop(local);
        } else {
            Swap(local);
        }
    }
    ReleaseSRWLockExclusive(&g_tickLock);
}

bool WeaponSlotOccupied(int slot)
{
    return slot >= 0 && slot < weaponholster::kSlots && (g_weaponSlots[slot].ref.handle != 0 || g_weaponSlots[slot].keepPending);
}

int FistSwapCarriedWeapons(uintptr_t* out, int max)
{
    int n = 0;
    for (const WeaponSlot& s : g_weaponSlots) {
        if (n < max && s.ref.handle && s.ref.item) { out[n++] = s.ref.item; }
    }
    uintptr_t fists = 0;
    if (!g_weaponPlayer || !Rd(g_weaponPlayer + kFistsOff, fists)) { return n; }
    for (int h = 0; h < 2; ++h) {
        const uintptr_t it = SelectedItem(g_weaponPlayer, h);
        if (n < max && it && it != fists && FistSwapIsWeapon(it)) { out[n++] = it; }
    }
    return n;
}

int FistSwapHeldType(int hand) { return static_cast<int>(InterlockedCompareExchange(&g_heldTypeV[hand ? 1 : 0], 0, 0)); }

int FistSwapWeightClass(int type)
{
    int c = 2;
    WeightFactor(type, &c);
    return c;
}

bool FistSwapHandVelocity(int hand, float v[3]) { return HandVelocity(hand ? 1 : 0, v); }
void FistSwapNoteFlight(void* obj, int by) { WeaponFlightNote(obj, by, false, -1); }
void FistSwapNoteAirborne(void* obj, int type, float wf) { NoteAirborne(obj, type, wf, false); }

}  // namespace dlvr
