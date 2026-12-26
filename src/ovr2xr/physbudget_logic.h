// physbudget_logic.h - PO3 (round 17): one time budget for the physics update. Pure; physworld.cpp keeps the clock, tests/physbudget_logic_test.cpp runs this.
// Test 15: PhysWorldTick's worst was 4-10 ms almost every minute - a hitch in VR, and in co-op the host's hitch is everyone's. What must happen this update
// (the held prop, hits, kicks in flight) always runs; a SCAN that only looks for new things (the pile scan, the impact scan, the shape fit pass) waits when
// the update has already spent the budget - at most kMaxWait updates in a row, so nothing is put off for long (an update is ~18 ms).
#pragma once

namespace pbudget {

constexpr double kBudgetUs = 2000.0;
constexpr int kMaxWait = 2;
constexpr int kParts = 8;       // the parts of PhysWorldTick that are timed (physworld.cpp names them)
constexpr int kScans = 4;       // the scans that may wait

// May a scan run now? spentUs = the update so far; waited = the updates in a row it has waited (kept by the caller, changed here).
inline bool MayRun(double spentUs, int& waited, double budgetUs = kBudgetUs)
{
    if (!(spentUs > budgetUs) || waited >= kMaxWait) { waited = 0; return true; }
    ++waited;
    return false;
}
// The part that cost the most this update: the one an overrun is put down to. -1 = none timed.
inline int Cause(const double* partUs, int n)
{
    int best = -1;
    for (int i = 0; i < n; ++i) { if (partUs[i] > 0.0 && (best < 0 || partUs[i] > partUs[best])) { best = i; } }
    return best;
}
struct Minute {
    unsigned updates = 0, over = 0;
    double worstUs = 0.0;
    unsigned cause[kParts] = {}, waited[kScans] = {};
};
// One update is done: total = PhysWorldTick's time. True = it went over.
inline bool EndUpdate(Minute& m, double totalUs, const double* partUs, int n, double budgetUs = kBudgetUs)
{
    ++m.updates;
    if (totalUs > m.worstUs) { m.worstUs = totalUs; }
    if (!(totalUs > budgetUs)) { return false; }
    ++m.over;
    const int c = Cause(partUs, n);
    if (c >= 0 && c < kParts) { ++m.cause[c]; }
    return true;
}

}  // namespace pbudget
