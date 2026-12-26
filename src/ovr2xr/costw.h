// costw.h - PERF-W: [COST-W], one line a minute (60 at most) from each of our two DLLs: how often each of this tab's per-frame functions ran, its average
// and its worst time. COSTW("name") at the top of a function times it to its end, what it calls included. Cost: two clock reads and three interlocked adds.
#pragma once
#include <windows.h>
#include "costw_logic.h"
#include "../common/log.h"

namespace costw {

constexpr int kSlots = 24;
struct Slot { const char* name; volatile LONG64 calls, ticks, worst; };
inline Slot g_slot[kSlots] = {};
inline volatile LONG g_used = 0;

inline Slot* Take(const char* name)
{
    const LONG i = InterlockedIncrement(&g_used) - 1;
    if (i >= kSlots) { return nullptr; }
    g_slot[i].name = name;
    return &g_slot[i];
}
struct Scope {
    Slot* s;
    LARGE_INTEGER t0;
    explicit Scope(Slot* slot) : s(slot) { QueryPerformanceCounter(&t0); }
    ~Scope()
    {
        if (!s) { return; }
        LARGE_INTEGER t1;
        QueryPerformanceCounter(&t1);
        const LONG64 d = t1.QuadPart - t0.QuadPart;
        InterlockedIncrement64(&s->calls);
        InterlockedAdd64(&s->ticks, d);
        ::dlvr::LogCostMax(s->worst, d);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};
// once per update, from one thread
inline void Say(const char* which)
{
    static ULONGLONG s_at = 0;
    static int s_lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (!s_at) { s_at = now; }
    if (now - s_at < 60000 || s_lines >= 60) { return; }
    ++s_lines;
    Row r[kSlots];
    int n = 0;
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = g_slot[i];
        if (!s.name) { continue; }
        r[n].name = s.name;
        r[n].calls = InterlockedExchange64(&s.calls, 0);
        r[n].ticks = InterlockedExchange64(&s.ticks, 0);
        r[n].worst = InterlockedExchange64(&s.worst, 0);
        ++n;
    }
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    char line[1100];
    const int said = Line(r, n, static_cast<double>(f.QuadPart), line, sizeof(line));
    ::dlvr::LogTo("dlvr_ovr2xr.log", "[COST-W] %s, %.0f s, %d functions, the dearest first%s", which, (now - s_at) / 1000.0, said, line);
    s_at = now;
}

}  // namespace costw

#define COSTW(name) static costw::Slot* const costwSlot_ = costw::Take(name); const costw::Scope costwScope_(costwSlot_)
