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

#include "boneblend.h"   // RigGamePlayerObject, RigClimbStateBlocked
#include "climbing.h"    // ClimbNativeBuildSupported - climbing's SHA-256 + export guard (independent of climbing_enable)
#include "coopnet.h"     // CoopNetPeers
#include "roomscale.h"   // RoomscaleResolvePlayerWalk, RoomscaleOnFoot
#include "../common/buildrva.h"   // the three game calls' EGL rvas on the Epic build (trace 20261221_1053)
#include "../common/log.h"

#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
namespace {

constexpr uintptr_t kSetSelectedRva = 0xBB2090;   // SetSelectedItem(player, hand, item) - INV-574, stw2
constexpr uintptr_t kFistsOff       = 10672;      // [player+10672] = the quick slots' hand-0 default (the fists)
constexpr uintptr_t kSelectedOff    = 5808;       // the hand-0 selected reference (+0 handle, +8 item); hand 1 at +5840
constexpr int       kFistsType      = 10;         // item+88 vfunc +448 (INV-563's control "Fists 10")
constexpr ULONGLONG kRequestMaxAgeMs = 1500;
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
            if (canH[h]) { reinterpret_cast<PullOutFn>(pull)(reinterpret_cast<void*>(player), static_cast<unsigned int>(h), 0); }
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

void FistSwapRequest(int kind)
{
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

void FistSwapGameTick(void* vis)
{
    if (g_show == 0 && g_want == 0) { return; }   // idle: two volatile reads
    if (!ShowFresh() && g_want == 0) { return; }  // a stale "shown" (the pad stopped publishing): nothing to check
    if (!vis || !TryAcquireSRWLockExclusive(&g_tickLock)) { return; }
    int why = -1;
    const uintptr_t local = RigGamePlayerObject(&why);
    uintptr_t visualPlayer = 0;
    if (!local || why != 0 || !Rd(reinterpret_cast<uintptr_t>(vis) + 0x50, visualPlayer) || visualPlayer != local) {
        ReleaseSRWLockExclusive(&g_tickLock);   // another entity's tail, or no local player: not ours
        return;
    }
    const int a = Availability(local);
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

}  // namespace dlvr
