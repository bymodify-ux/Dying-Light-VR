// costp.h - PERF-P: COSTP("name"); at the top of a function times it until it returns. Physics plugin only, its update thread only (another thread's
// calls are not counted). A time INCLUDES what the function calls, timed or not. COST: two QueryPerformanceCounter and an addition a call.
#pragma once
#include <windows.h>
#include "costp_logic.h"

namespace costp {

inline Table g_table;
inline DWORD g_thread = 0;      // the update's; 0 = no update yet
inline unsigned g_updates = 0;

struct Scope {
    int i;
    LARGE_INTEGER t0;
    explicit Scope(int slot) : i(slot) { if (i >= 0) { QueryPerformanceCounter(&t0); } }
    ~Scope()
    {
        if (i < 0) { return; }
        static const double s_us = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1.0e6 / static_cast<double>(f.QuadPart); }();
        LARGE_INTEGER t1;
        QueryPerformanceCounter(&t1);
        g_table.Add(i, static_cast<double>(t1.QuadPart - t0.QuadPart) * s_us);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};
// the place is asked for once a call site, on the update's thread
#define COSTP(name) static int s_costp = -2; \
    if (s_costp == -2 && costp::g_thread && GetCurrentThreadId() == costp::g_thread) { s_costp = costp::g_table.Of(name); } \
    const costp::Scope costpScope(s_costp >= 0 && GetCurrentThreadId() == costp::g_thread ? s_costp : -1)

}  // namespace costp
