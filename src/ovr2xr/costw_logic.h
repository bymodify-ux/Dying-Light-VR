// costw_logic.h - PERF-W: what this tab's per-frame functions take. The sums and the summary line; costw.h has the clock. No engine.
#pragma once
#include <cstdio>

namespace costw {

struct Row { const char* name; long long calls, ticks, worst; };

// " | name calls x avg us (worst w)", the dearest in total first; a row that was never called is left out. Returns the rows written.
inline int Line(Row* r, int n, double ticksPerSec, char* out, size_t cap)
{
    for (int i = 1; i < n; ++i) { for (int k = i; k > 0 && r[k].ticks > r[k - 1].ticks; --k) { const Row t = r[k]; r[k] = r[k - 1]; r[k - 1] = t; } }
    int said = 0;
    size_t len = 0;
    if (cap) { out[0] = 0; }
    for (int i = 0; i < n && ticksPerSec > 0.0; ++i) {
        if (r[i].calls <= 0) { continue; }
        char one[128];
        const int k = std::snprintf(one, sizeof(one), " | %s %lld x %.1f us (worst %.0f)", r[i].name, r[i].calls,
                                    1.0e6 * static_cast<double>(r[i].ticks) / ticksPerSec / static_cast<double>(r[i].calls), 1.0e6 * static_cast<double>(r[i].worst) / ticksPerSec);
        if (k <= 0 || k >= static_cast<int>(sizeof(one)) || len + static_cast<size_t>(k) + 1 > cap) { break; }   // whole rows only
        std::snprintf(out + len, cap - len, "%s", one);
        len += static_cast<size_t>(k);
        ++said;
    }
    return said;
}

}  // namespace costw
