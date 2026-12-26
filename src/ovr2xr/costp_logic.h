// costp_logic.h - PERF-P: what the physics' own functions cost, one summary a minute. Pure; costp.h times with it, tests/costp_logic_test.cpp runs this.
#pragma once
#include <algorithm>
#include <cstdio>

namespace costp {

constexpr int kMax = 32;
struct Slot { const char* name = nullptr; unsigned calls = 0; double sumUs = 0.0, worstUs = 0.0; };
struct Table {
    Slot s[kMax];
    int n = 0;
    int Of(const char* name)   // the name's place; -1 = full
    {
        for (int i = 0; i < n; ++i) { if (s[i].name == name) { return i; } }
        if (n >= kMax) { return -1; }
        s[n].name = name;
        return n++;
    }
    void Add(int i, double us)
    {
        if (i < 0 || i >= n || !(us >= 0.0)) { return; }
        ++s[i].calls;
        s[i].sumUs += us;
        s[i].worstUs = std::max(s[i].worstUs, us);
    }
    void Clear() { for (int i = 0; i < n; ++i) { s[i].calls = 0; s[i].sumUs = s[i].worstUs = 0.0; } }   // the places stay
    // "name calls x avg us (worst w) = t us an update", the dearest first; one that was not called is left out. Never cut in the middle of an entry.
    int Text(char* out, int cap, unsigned updates) const
    {
        int o[kMax], k = 0, at = 0, told = 0;
        for (int i = 0; i < n; ++i) { if (s[i].calls) { o[k++] = i; } }
        std::sort(o, o + k, [this](int a, int b) { return s[a].sumUs != s[b].sumUs ? s[a].sumUs > s[b].sumUs : a < b; });
        if (cap > 0) { out[0] = 0; }
        for (int i = 0; i < k; ++i, ++told) {
            const Slot& x = s[o[i]];
            char one[160];
            const int L = std::snprintf(one, sizeof(one), "%s%s %u x %.1f us (worst %.0f) = %.1f", i ? ", " : "", x.name, x.calls, x.sumUs / x.calls, x.worstUs, x.sumUs / (updates ? updates : 1));
            if (L <= 0 || L >= static_cast<int>(sizeof(one)) || at + L >= cap) { break; }
            std::copy(one, one + L + 1, out + at);
            at += L;
        }
        return told;
    }
};

}  // namespace costp
