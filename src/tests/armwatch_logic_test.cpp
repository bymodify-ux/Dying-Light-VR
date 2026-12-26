// armwatch_logic.h: a watcher pass arms only new threads, a full pass all of them, every 5 s.
#include <cstdio>
#include "../ovr2xr/armwatch_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace armwatch;
static Key K(unsigned long t, unsigned long long c) { Key k; k.tid = t; k.created = c; return k; }
int main()
{
    CHECK(FullDue(1000, 0) && !FullDue(5999, 1000) && FullDue(6000, 1000));
    Armed<8> was;
    // first pass: full, everything armed
    Pass<8> p;
    p.full = true;
    for (unsigned long t = 1; t <= 3; ++t) { const Key k = K(t, 100 + t); const bool w = p.Want(was, k); CHECK(w); p.Done(k, w, true); }
    CHECK(p.armed == 3 && p.skipped == 0 && p.next.n == 3);
    was = p.next;
    // a quick pass: the three are skipped, a new thread is armed, a failed one is not kept
    Pass<8> q;
    for (unsigned long t = 1; t <= 3; ++t) { const Key k = K(t, 100 + t); const bool w = q.Want(was, k); CHECK(!w); q.Done(k, w, false); }
    { const Key k = K(4, 200); const bool w = q.Want(was, k); CHECK(w); q.Done(k, w, true); }
    { const Key k = K(5, 201); const bool w = q.Want(was, k); CHECK(w); q.Done(k, w, false); }
    CHECK(q.seen == 5 && q.skipped == 3 && q.armed == 1 && q.failed == 1 && q.next.n == 4);
    was = q.next;
    CHECK(was.Has(K(4, 200)) && !was.Has(K(5, 201)));
    // a reused id is a new thread; a gone thread drops out
    Pass<8> r;
    { const Key k = K(2, 999); const bool w = r.Want(was, k); CHECK(w); r.Done(k, w, true); }
    { const Key k = K(1, 101); const bool w = r.Want(was, k); CHECK(!w); r.Done(k, w, false); }
    CHECK(r.next.n == 2 && !r.next.Has(K(3, 103)) && r.next.Has(K(2, 999)));
    // a full pass re-arms what is already armed
    Pass<8> f;
    f.full = true;
    { const Key k = K(1, 101); CHECK(f.Want(r.next, k)); }
    // the set never overflows
    Pass<2> small;
    small.full = true;
    for (unsigned long t = 1; t <= 5; ++t) { small.Done(K(t, t), true, true); }
    CHECK(small.next.n == 2 && small.armed == 5);
    std::printf("armwatch_logic_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
