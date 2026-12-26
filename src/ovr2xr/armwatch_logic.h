// armwatch_logic.h - WEAPONS WP6 (round 17b): which threads aimhook's watcher must (re)arm on a pass. Pure: no game, no clock.
// Unit-tested by src/tests/armwatch_logic_test.cpp.
// Test 15: the shot hook stayed armed the whole 45 minutes, and its watcher armed EVERY thread of the game twice every 250 ms (8 passes a second),
// each one suspended, its debug registers read and written, resumed - after a whole-PC toolhelp snapshot (4263 threads). A thread armed once
// stays armed; a thread is known by (id, creation time), so a reused id is a new thread. Now: a pass arms the threads it has not armed yet, and
// every kFullMs a FULL pass arms them all again (the old safety net, 20x less often).
#pragma once

namespace armwatch {

constexpr unsigned long long kFullMs = 5000;

struct Key { unsigned long tid = 0; unsigned long long created = 0; };
inline bool Same(const Key& a, const Key& b) { return a.tid == b.tid && a.created == b.created; }

// The threads one slot has armed. A pass rebuilds it from the threads it saw (a thread that is gone drops out).
template <int N>
struct Armed {
    Key k[N];
    int n = 0;
    bool Has(const Key& x) const { for (int i = 0; i < n; ++i) { if (Same(k[i], x)) { return true; } } return false; }
};

template <int N>
struct Pass {
    Armed<N> next;   // what is armed after this pass
    bool full = false;
    long seen = 0, armed = 0, skipped = 0, failed = 0;
    // A thread of the pass: true = arm it now (then report Done with the result).
    bool Want(const Armed<N>& was, const Key& x) const { return full || !was.Has(x); }
    void Done(const Key& x, bool wanted, bool ok)
    {
        ++seen;
        if (!wanted) { ++skipped; }
        else if (ok) { ++armed; }
        else { ++failed; }
        if ((!wanted || ok) && next.n < N) { next.k[next.n++] = x; }   // skipped = still armed from before
    }
};

// Time for a full pass: the first one, then every kFullMs.
inline bool FullDue(unsigned long long now, unsigned long long lastFull) { return lastFull == 0 || now - lastFull >= kFullMs; }

}  // namespace armwatch
