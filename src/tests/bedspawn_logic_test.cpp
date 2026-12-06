// Standalone unit test for src_beta/src/ovr2xr/bedspawn_logic.h - NOT part of the DLL build.
// The bed spawn's pure decision (Jay 2026-12-05: "A" - the newest wins; trace docs/traces/20261205_2215_bed_spawn.md): a sleep newer than the
// tracked quest's checkpoint puts the save's spawn at the bed; a checkpoint reached after the sleep keeps the game's. Exit code = failures.
#include "bedspawn_logic.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace dlvr::bedspawn;

static int g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++g_fail;                                                            \
        }                                                                        \
    } while (0)

static const Vec3 kBedPos{539.30f, 129.94f, 57.59f};   // RUN SPW2: Bar_Site_Safezone, the player at the end of the rest
static const Vec3 kBedFwd{0.0f, 0.0f, 1.0f};
static const uintptr_t kHangarCp = 0x2AE87D6EA70;      // RUN SPW2: Zone_Slums_Cleansing_Hangar's checkpoint
static const uintptr_t kRunnerCp = 0x2AEF1CCBF50;      // RUN SPW2: Challenge_BestRunner's checkpoint

// No sleep yet: the game's spawn stays.
static void NoBedKeepsTheGame()
{
    Ledger l;
    CHECK(l.Decide(true, "slums", -1, kHangarCp) == Verdict::NoBed);
    CHECK(!l.CurrentBed().valid);
}

// RUN SPW2's sequence: the Hangar checkpoint was reached in an earlier session (never seen), then a sleep -> the bed wins; tracking another
// quest whose checkpoint is also older -> the bed still wins.
static void SleepAfterOldCheckpointsWins()
{
    Ledger l;
    l.OnRest("slums", kBedPos, kBedFwd);
    CHECK(l.CurrentBed().valid);
    CHECK(l.Decide(true, "slums", -1, kHangarCp) == Verdict::BedNewer);
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::BedNewer);
    CHECK(l.Decide(true, "slums", -1, 0) == Verdict::BedNewer);   // no checkpoint read: nothing newer than the sleep
}

// A checkpoint reached AFTER the sleep wins; one reached BEFORE it loses.
static void NewestWins()
{
    Ledger l;
    CHECK(l.OnCheckpointEntered(kHangarCp, false));
    l.OnRest("slums", kBedPos, kBedFwd);
    CHECK(l.Decide(true, "slums", -1, kHangarCp) == Verdict::BedNewer);
    CHECK(l.OnCheckpointEntered(kRunnerCp, false));
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::CheckpointNewer);
    CHECK(l.Decide(true, "slums", -1, kHangarCp) == Verdict::BedNewer);    // the other quest's checkpoint is still older
    l.OnRest("slums", kBedPos, kBedFwd);                                    // sleep again: newest again
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::BedNewer);
    CHECK(l.OnCheckpointEntered(kHangarCp, false));                        // re-entering a known checkpoint renews it
    CHECK(l.Decide(true, "slums", -1, kHangarCp) == Verdict::CheckpointNewer);
}

// A checkpoint entered while a save is loading is NOT "reached after the sleep" (quest-state restore) - not counted.
static void LoadingEntriesDoNotCount()
{
    Ledger l;
    l.OnRest("slums", kBedPos, kBedFwd);
    CHECK(!l.OnCheckpointEntered(kRunnerCp, true));
    CHECK(l.SeqOf(kRunnerCp) == 0);
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::BedNewer);
}

// Left alone: another map (a quarantine-zone interior), a chapter save, co-op.
static void LeftAlone()
{
    Ledger l;
    l.OnRest("slums", kBedPos, kBedFwd);
    CHECK(l.Decide(true, "slums_cl_hangar", -1, kHangarCp) == Verdict::OtherMap);
    CHECK(l.Decide(true, "SLUMS", -1, kHangarCp) == Verdict::BedNewer);    // map names compare case-insensitively
    CHECK(l.Decide(true, "slums", 3, kHangarCp) == Verdict::Chapter);
    CHECK(l.Decide(false, "slums", -1, kHangarCp) == Verdict::Coop);
    CHECK(l.Decide(true, nullptr, -1, kHangarCp) == Verdict::OtherMap);
}

// A load starts a new game state: the old bed and every seen checkpoint go; the bed comes back only from a save whose map and position
// match what this mod last wrote (dlvr\bed_spawn.txt), within 1 cm.
static void LoadResetAndRestore()
{
    Ledger l;
    l.OnCheckpointEntered(kRunnerCp, false);
    l.OnRest("slums", kBedPos, kBedFwd);
    l.OnLoadBegin();
    CHECK(!l.CurrentBed().valid);
    CHECK(l.SeqOf(kRunnerCp) == 0);
    const Vec3 written{539.30f, 129.94f, 57.59f};
    CHECK(!l.RestoreFromWritten("slums", Vec3{737.27f, 129.83f, 48.51f}, Vec3{0, 0, 1}, "slums", written));   // the QZ spot: not ours
    CHECK(!l.CurrentBed().valid);
    CHECK(!l.RestoreFromWritten("old_town", written, Vec3{0, 0, 1}, "slums", written));                       // other map
    CHECK(!l.RestoreFromWritten("slums", written, Vec3{0, 0, 1}, "", written));                               // no file
    CHECK(l.RestoreFromWritten("slums", Vec3{539.305f, 129.94f, 57.59f}, Vec3{0, 0, 1}, "slums", written));  // 5 mm: ours
    CHECK(l.CurrentBed().valid);
    CHECK(std::strcmp(l.CurrentBed().map, "slums") == 0);
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::BedNewer);   // nothing reached since the load
    CHECK(l.OnCheckpointEntered(kRunnerCp, false));
    CHECK(l.Decide(true, "slums", -1, kRunnerCp) == Verdict::CheckpointNewer);
}

// The facing written next to the position: horizontal and unit, like the game's checkpoints (SPW1: (-0.999 0.000 -0.034)).
static void FlatForward()
{
    const Vec3 a = FlatForwardOf(Vec3{0.6f, -0.5f, 0.8f});
    CHECK(a.y == 0.0f);
    CHECK(std::fabs(std::sqrt(a.x * a.x + a.z * a.z) - 1.0f) < 1e-5f);
    CHECK(a.x > 0.0f && a.z > 0.0f);
    const Vec3 up = FlatForwardOf(Vec3{0.0f, 1.0f, 0.0f});   // straight up: no heading - +Z
    CHECK(up.x == 0.0f && up.y == 0.0f && up.z == 1.0f);
    const Vec3 bad = FlatForwardOf(Vec3{NAN, 0.0f, 1.0f});
    CHECK(bad.x == 0.0f && bad.z == 1.0f);
}

// The seen list is bounded: the oldest entry is dropped (it then reads as "before the sleep" - the bed's side of the rule).
static void SeenListBounded()
{
    Ledger l;
    for (uintptr_t i = 1; i <= static_cast<uintptr_t>(kMaxSeen) + 5; ++i) { l.OnCheckpointEntered(0x1000 + i, false); }
    CHECK(l.SeqOf(0x1001) == 0);                                  // evicted
    CHECK(l.SeqOf(0x1000 + kMaxSeen + 5) != 0);                   // newest kept
    CHECK(!l.OnCheckpointEntered(0, false));                      // a null pointer is never numbered
}

static void Names()
{
    CHECK(std::strcmp(VerdictName(Verdict::BedNewer), "BED (the sleep is newer)") == 0);
    CHECK(std::strcmp(VerdictName(Verdict::CheckpointNewer), "GAME (a checkpoint reached after the sleep)") == 0);
    CHECK(SamePos(Vec3{1, 2, 3}, Vec3{1.009f, 2, 3}, kSamePosM));
    CHECK(!SamePos(Vec3{1, 2, 3}, Vec3{1.02f, 2, 3}, kSamePosM));
    CHECK(!SamePos(Vec3{NAN, 2, 3}, Vec3{NAN, 2, 3}, kSamePosM));
}

int main()
{
    NoBedKeepsTheGame();
    SleepAfterOldCheckpointsWins();
    NewestWins();
    LoadingEntriesDoNotCount();
    LeftAlone();
    LoadResetAndRestore();
    FlatForward();
    SeenListBounded();
    Names();
    std::printf("bedspawn_logic: %d failure(s)\n", g_fail);
    return g_fail;
}
