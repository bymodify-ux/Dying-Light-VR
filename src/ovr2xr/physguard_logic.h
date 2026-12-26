// physguard_logic.h - PF3 (test 15: 12 caught faults through dlx_physics at 09:04:18 and 09:10:54): which kept object pointer an
// alive check refused, by site, so the next log names the function even without a pdb. Pure: no engine, no Windows.
//
// Read in the code: every faulting address was inside the engine's own id lookup (IGSObject::GetLevel / FindObjectByID / GetID),
// asked through a player object freed by a level load (09:04:16) or a respawn (09:10:54) - the alive check itself, SEH-guarded,
// which then said "gone". MAIN's PF2 (28bf567, after test 15) publishes the game tick's player before the physics runs.
#pragma once

namespace dlvr {
namespace physguard {

enum Site : int {
    kBlastFrozen = 0,    // heavyprop BlastTick: a frozen object a blast would throw
    kIndexRecord = 1,    // propindex refresh / alive pass: a record of an indexed prop
    kImpaleCache = 2,    // impale Bodies: a dead body in the candidate cache
    kHoldKept = 3,       // physhold: the held / last-held object, the safe list
    kSites = 4
};

inline const char* SiteName(int s)
{
    switch (s) {
    case kBlastFrozen: return "heavyprop BlastTick (frozen object)";
    case kIndexRecord: return "propindex PropIndexTick (prop record)";
    case kImpaleCache: return "impale Bodies (candidate cache)";
    case kHoldKept: return "physhold (held / safe object)";
    default: return "?";
    }
}

constexpr unsigned kLinesMax = 40;   // the per-refusal line, whole run
constexpr unsigned kPerSiteMax = 10; // and per site, so one busy site does not take every line

// One minute's refusals by site, and the run's lines. Note() says whether this refusal gets its own line.
struct Tally {
    unsigned n[kSites] = {};
    unsigned run[kSites] = {};
    unsigned lines = 0;
    bool Note(int s)
    {
        if (s < 0 || s >= kSites) { return false; }
        ++n[s];
        if (lines >= kLinesMax || run[s] >= kPerSiteMax) { return false; }
        ++run[s];
        ++lines;
        return true;
    }
    unsigned Total() const
    {
        unsigned t = 0;
        for (int s = 0; s < kSites; ++s) { t += n[s]; }
        return t;
    }
    void EndMinute()
    {
        for (int s = 0; s < kSites; ++s) { n[s] = 0; }
    }
};

}  // namespace physguard
}  // namespace dlvr
