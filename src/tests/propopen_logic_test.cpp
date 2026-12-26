// propopen_logic_test.cpp - propopen_logic.h (G4): a container's boxes hold what is put in, leave the opening free and look like the mesh.
#include "../ovr2xr/propopen_logic.h"
#include <cstdio>
using namespace popen;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// PERF-P: the searches as they were, to hold the one search against
static bool WasHasFit(const char* m) { const Container* c = Find(m); const Row* r = FindRow(m, true); return (c && Opens(*c)) || (r && r->n <= kMaxBoxes); }

// PX3: Depth as it was before its two short cuts
static float DepthAll(const Box& a, const Box& b)
{
    const V3 e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    V3 A[3], B[3], ax[15];
    for (int k = 0; k < 3; ++k) { A[k] = hold::Rot(a.q, e[k]); B[k] = hold::Rot(b.q, e[k]); }
    int n = 0;
    for (int i = 0; i < 3; ++i) { ax[n++] = A[i]; ax[n++] = B[i]; }
    for (int i = 0; i < 3; ++i) { for (int k = 0; k < 3; ++k) { ax[n++] = heavy::Cross(A[i], B[k]); } }
    const V3 d = heavy::Sub(b.c, a.c);
    float least = 1e9f;
    for (V3 x : ax) {
        const float l = heavy::Len(x);
        if (l < 1e-3f) { continue; }
        x = heavy::Mul(x, 1.0f / l);
        const auto r = [&](const Box& o, const V3* O) { return o.half.x * std::fabs(heavy::Dot(O[0], x)) + o.half.y * std::fabs(heavy::Dot(O[1], x)) + o.half.z * std::fabs(heavy::Dot(O[2], x)); };
        least = std::min(least, r(a, A) + r(b, B) - std::fabs(heavy::Dot(d, x)));
    }
    return least > 0.0f && least < 1e8f ? least : 0.0f;
}
static void depth_short_cuts()
{
    unsigned s = 12345u;
    const auto rnd = [&s](float lo, float hi) { s = s * 1664525u + 1013904223u; return lo + (hi - lo) * static_cast<float>(s >> 8) / 16777216.0f; };
    int met = 0, apart = 0, wrong = 0;
    for (int i = 0; i < 200000; ++i) {
        Box b[2];
        for (Box& x : b) {
            x.c = { rnd(-0.6f, 0.6f), rnd(-0.6f, 0.6f), rnd(-0.6f, 0.6f) };
            x.half = { rnd(0.007f, 0.4f), rnd(0.007f, 0.4f), rnd(0.007f, 0.4f) };
            x.q = i % 3 ? hold::Exp({ rnd(-3, 3), rnd(-3, 3), rnd(-3, 3) }) : hold::Q{};   // a third stand square, as placed piles do
        }
        const float want = DepthAll(b[0], b[1]);
        ++(want > 0.0f ? met : apart);
        wrong += Depth(b[0], b[1]) != want;
    }
    CHECK(wrong == 0 && met > 20000 && apart > 20000);
}

int main()
{
    {   // one search gives what the two gave, for every mesh of the tables (as written, with .msh, in capitals) and for strangers
        const auto same = [](const char* m) {
            const Both b = FindBoth(m);
            Box x[kMaxBoxes];
            const Container* c = nullptr;
            const int n = Fit(m, 0.0f, x, &c);
            return b.c == Find(m) && b.shape == FindRow(m, true) && HasFit(m) == WasHasFit(m) && (WasHasFit(m) || n == 0);
        };
        for (const Row& r : Rows()) {
            char a[96], u[96];
            std::snprintf(a, sizeof(a), "%s.msh", r.mesh);
            std::snprintf(u, sizeof(u), "%s", r.mesh);
            for (char* p = u; *p; ++p) { *p = static_cast<char>(std::toupper(static_cast<unsigned char>(*p))); }
            CHECK(same(r.mesh) && same(a) && same(u));
        }
        for (const char* m : { "", "a", "zzzz", "barrel_a", "bucket", "tire", "tire_a1.msh", "int_low_wall_school_a.msh" }) { CHECK(same(m)); }
        CHECK(same(nullptr));
    }
    int opened = 0;
    for (const Container& c : kContainers) {
        if (!Opens(c)) { continue; }
        Box b[kMaxBoxes];
        const float bottom = c.floor[1] - 0.02f;
        const int n = Boxes(c, bottom, b);
        CHECK(n == (c.round ? 11 : 5));
        ++opened;
        const auto solid = [&](V3 p) { for (int i = 0; i < n; ++i) { if (InBox(b[i], p)) { return true; } } return false; };
        const float tall = c.rim[1] - c.floor[1];
        const auto inside = [&](float a, float r, float t) {
            const float hx = c.floorHalfX + (c.rimHalfX - c.floorHalfX) * t, hz = c.floorHalfZ + (c.rimHalfZ - c.floorHalfZ) * t;
            return V3{ c.floor[0] + (c.rim[0] - c.floor[0]) * t + std::cos(a) * r * hx, c.floor[1] + t * tall, c.floor[2] + (c.rim[2] - c.floor[2]) * t + std::sin(a) * r * hz };
        };
        int blocked = 0, leaks = 0, rays = 0, under = 0;
        float out = 0.0f;
        for (int i = 0; i < 48; ++i) {
            const float a = 2.0f * kPi * i / 48.0f;
            for (float t = 0.05f; t <= 1.0f; t += 0.05f) {
                for (float r = 0.0f; r <= 0.85f; r += 0.17f) { blocked += solid(inside(a, r, t)); }                 // the inside is free, up to the rim
                bool met = false;                                                                                // straight out from the axis: a wall, always
                for (float r = 0.8f; r < 1.6f && !met; r += 0.01f) { met = solid(inside(a, r, t)); }
                ++rays;
                leaks += !met;
            }
            for (float r = 0.0f; r <= 0.95f; r += 0.05f) {                                                       // nothing falls through the floor
                V3 p = inside(a, r, 0.0f);
                bool met = false;
                for (float y = 0.005f; y > -0.02f && !met; y -= 0.002f) { p.y = c.floor[1] + y; met = solid(p); }
                under += !met;
            }
        }
        for (int i = 0; i < n; ++i) {                                                                           // no corner far outside the drawn rim
            for (int k = 0; k < 8; ++k) {
                const V3 p = Add(b[i].c, hold::Rot(b[i].q, { (k & 1 ? 1 : -1) * b[i].half.x, (k & 2 ? 1 : -1) * b[i].half.y, (k & 4 ? 1 : -1) * b[i].half.z }));
                const float t = (p.y - c.floor[1]) / tall, hx = c.floorHalfX + (c.rimHalfX - c.floorHalfX) * t, hz = c.floorHalfZ + (c.rimHalfZ - c.floorHalfZ) * t;
                const float x = p.x - (c.floor[0] + (c.rim[0] - c.floor[0]) * t), z = p.z - (c.floor[2] + (c.rim[2] - c.floor[2]) * t);
                const float l = std::sqrt(x * x + z * z), e = c.round ? l - l / std::fmax(1e-4f, std::sqrt(x * x / (hx * hx) + z * z / (hz * hz))) : std::fmax(std::fabs(x) - hx, std::fabs(z) - hz);
                if (l > 1e-3f) { out = std::fmax(out, e); }
            }
        }
        if (!std::strncmp(c.mesh, "bucket", 6) || !std::strcmp(c.mesh, "box_plastic") || out > 0.07f || leaks || under || blocked) {
            std::printf("%-22s %2d boxes: %d points inside blocked, %d of %d ways out open, %d gaps in the floor, corners %.0f mm outside the inner wall (wall %.0f mm)\n", c.mesh, n, blocked, leaks,
                        rays, under, out * 1e3f, c.wallM * 1e3f);
        }
        CHECK(blocked == 0 && leaks == 0);
        CHECK(out < 0.03f + std::fmax(c.wallM, 0.014f) + 0.05f * std::fmax(c.rimHalfX, c.rimHalfZ) + 0.5f * std::fmax(0.0f, c.rimHalfX - c.floorHalfX));   // a box does not taper: a flared wall is as wide below as above
        CHECK(under <= 48 * 2);   // a round floor of three plates: notches at its very edge, under the walls
        CHECK(Inside(c, inside(1.0f, 0.5f, 0.5f)) && !Inside(c, inside(1.0f, 1.3f, 0.5f)) && !Inside(c, { c.rim[0], c.rim[1] + 0.3f, c.rim[2] }) && Inside(c, { c.rim[0], c.rim[1] + 0.05f, c.rim[2] }));
    }
    // ---- N5: an open container keeps its walls and gets PROPS' boxes of what they lack. Buckets are as they were; nothing fills the hollow ----
    for (const Container& c : kContainers) {
        Box b[kMaxBoxes], own[kMaxBoxes];
        const Container* is = nullptr;
        const int n = Fit(c.mesh, c.floor[1] - 0.02f, b, &is);
        const Row* r = FindRow(c.mesh, true);
        if (!Opens(c)) { CHECK(is == nullptr && n == (r ? r->n : 0)); continue; }
        const int k = Boxes(c, c.floor[1] - 0.02f, own);
        bool same = true;
        for (int i = 0; i < k; ++i) { same = same && Len(Sub(own[i].c, b[i].c)) < 1e-6f; }
        CHECK(is == &c && n >= k && same);
        int blocked = 0, points = 0;
        for (int i = 0; i < 24; ++i) {
            for (float t = 0.10f; t <= 0.95f; t += 0.05f) {
                for (float q = 0.0f; q <= 0.70f; q += 0.14f) {
                    const float a = 2.0f * kPi * i / 24.0f, hx = c.floorHalfX + (c.rimHalfX - c.floorHalfX) * t, hz = c.floorHalfZ + (c.rimHalfZ - c.floorHalfZ) * t;
                    const V3 at = { c.floor[0] + (c.rim[0] - c.floor[0]) * t + std::cos(a) * q * hx, c.floor[1] + (c.rim[1] - c.floor[1]) * t, c.floor[2] + (c.rim[2] - c.floor[2]) * t + std::sin(a) * q * hz };
                    ++points;
                    blocked += OutOf(b, n, at) == 0.0f;
                }
            }
        }
        if (n > k) { std::printf("%-22s %2d boxes of its own + %d of PROPS': %d of %d points of the hollow blocked\n", c.mesh, k, n - k, blocked, points); }
        CHECK(blocked * 50 <= points);
        if (!std::strncmp(c.mesh, "bucket", 6)) { CHECK(n == 11); }
        if (!std::strncmp(c.mesh, "tools_box", 9) || !std::strcmp(c.mesh, "basket_d")) { CHECK(n > k); }   // the open lid, the arched handle
    }
    // ---- test 53: the limit ----
    {
        Pile p[40];
        for (int i = 0; i < 20; ++i) { p[i].n = 12; p[i].d = 3.0f + 0.1f * i; p[i].on = p[i].may = true; }   // 20 tyres: 240 boxes
        CHECK(BoxesOn(p, 20) == 240 && Plain(p, 20, 0, 0.0f) == -1);                    // as many as may be: nothing changes
        CHECK(Plain(p, 20, 12, 1.0f) == 19 && Plain(p, 20, 12, 4.0f) == -1);             // one more at the player's feet: the farthest gives way; one in their midst stays plain itself
        p[19].may = false;
        CHECK(Plain(p, 20, 12, 1.0f) == 18);                                             // held, worn, full, moving: never
        p[18].d = 2.0f;
        CHECK(Plain(p, 20, 12, 0.0f) == 17);                                             // within the hands' reach: never
        p[20].n = 36; p[20].d = 1.0f; p[20].on = true;                                   // a hand took a heap: over the limit, the farthest go until it is met
        int steps = 0;
        for (int k; (k = Plain(p, 21, 0, 0.0f)) >= 0 && steps < 40; ++steps) { p[k].on = false; }
        CHECK(steps == 3 && BoxesOn(p, 21) == 240 && p[20].on);
        Pile f[3];
        f[0].n = 12; f[0].d = 9.5f; f[1].n = 5; f[1].d = 20.0f; f[2].n = 12; f[2].d = 8.0f;
        for (Pile& x : f) { x.on = x.may = true; }
        CHECK(Plain(f, 3, 0, 0.0f) == 0);                                                // far off: back, but not for five boxes
        f[0].on = false;
        CHECK(Plain(f, 3, 0, 0.0f) == -1);
        // a crowd that comes and goes: never over the limit, and it settles
        Pile c[40];
        for (int i = 0; i < 40; ++i) { c[i].n = 12; c[i].d = 2.6f + 0.08f * i; c[i].may = true; }
        int changes = 0, late = 0;
        for (int t = 0; t < 400; ++t) {
            for (int i = 0; i < 40; ++i) {
                if (c[i].on) { continue; }
                if (BoxesOn(c, 40) + c[i].n > kMostBoxes) { const int k = Plain(c, 40, c[i].n, c[i].d); if (k < 0) { continue; } c[k].on = false; }
                c[i].on = true;
                ++changes;
                late += t > 100;
                break;
            }
            CHECK(BoxesOn(c, 40) <= kMostBoxes);
        }
        CHECK(BoxesOn(c, 40) == kMostBoxes && late == 0 && changes < 60);
        // ---- B1: who goes first ----
        CHECK(RankOf(true, true, 0.1f) == Rank::Mine && RankOf(false, false, 0.1f) == Rank::Whole && RankOf(false, true, 0.9f) == Rank::Piece && RankOf(false, true, 0.4f) == Rank::SmallPiece);
        {   // three crates smashed round the player (the 26 pieces with a shape, the boxes out of shape_props.inc), then a chair, then one piece is taken in the hand
            int boxes[26], np = 0, sum = 0;
            for (const Row& r : Rows()) { if (!r.c && !std::strncmp(r.mesh, "crate_destr_a#", 14)) { if (np < 26) { boxes[np] = r.n; } ++np; sum += r.n; } }
            CHECK(np == 26 && sum == 89);
            const auto smash = [&](bool order, int* slots, int* on) {
                Pile q[90];
                int k = 0;
                *slots = *on = 0;
                for (int i = 0; i < 78; ++i) {
                    const Rank r = i % 2 ? Rank::Piece : Rank::SmallPiece;
                    const float d = 0.8f + 0.06f * static_cast<float>(i);
                    const int want = boxes[i % 26];
                    if (order ? !MayAsk(r, d, want, *on, *slots, false) : (*slots >= kSlots || *on + want > kMostBoxes)) { continue; }
                    q[k] = Pile{ want, d, true, true, r };
                    ++k; ++*slots; *on += want;
                }
            };
            int slots = 0, on = 0;
            smash(false, &slots, &on);
            CHECK(slots == kSlots && on < kMostBoxes);                   // as it was: the records were gone before the boxes: nothing more, not for the hand either
            smash(true, &slots, &on);
            CHECK(slots <= kPieceSlots && on <= kPieceBoxes);
            CHECK(MayAsk(Rank::Whole, 5.0f, 22, on, slots, false) && on + 22 <= kMostBoxes && slots + 2 <= kSlots);   // the chair
            CHECK(MayAsk(Rank::Mine, 0.4f, 10, on + 22, slots + 1, false) && on + 32 <= kMostBoxes);                 // the piece in the hand
        }
        CHECK(!MayAsk(Rank::SmallPiece, 3.5f, 2, 121, 5, false) && MayAsk(Rank::SmallPiece, 3.5f, 2, 120, 5, false) && MayAsk(Rank::SmallPiece, 2.5f, 2, 150, 5, false) && MayAsk(Rank::Piece, 5.0f, 2, 150, 5, false));
        CHECK(!MayAsk(Rank::Piece, 1.0f, 2, 10, 36, false) && MayAsk(Rank::Piece, 1.0f, 2, 10, 48, true) && !MayAsk(Rank::Piece, 1.0f, 2, 179, 1, true) && MayAsk(Rank::Piece, 1.0f, 1, 179, 1, true));
        {   // who makes room: pieces before props, small before big, then the farthest; never what is the player's, never for a lower one
            Pile o[5] = { { 60, 3.0f, true, true, Rank::SmallPiece }, { 60, 5.0f, true, true, Rank::Piece }, { 60, 8.0f, true, true, Rank::Whole }, { 60, 8.5f, true, true, Rank::Mine }, { 0, 1.0f, false, false, Rank::Whole } };
            CHECK(Plain(o, 5, 10, 4.0f, Rank::Whole) == 0);              // nearer than who asks, but a small piece
            o[0].on = false; o[4] = { 60, 1.0f, true, false, Rank::Mine };
            CHECK(Plain(o, 5, 10, 4.5f, Rank::Whole) == 1);
            CHECK(Plain(o, 5, 10, 4.5f, Rank::Piece) == -1 && Plain(o, 5, 10, 1.0f, Rank::Piece) == 1);   // pieces among themselves: 2 m
            o[1].may = false;
            CHECK(Plain(o, 5, 10, 4.5f, Rank::Piece) == -1 && Plain(o, 5, 10, 4.5f, Rank::Whole) == 2 && Plain(o, 5, 10, 7.0f, Rank::Mine) == 2);
            o[2].may = false;
            CHECK(Plain(o, 5, 10, 1.0f, Rank::Mine) == -1);
            o[3].d = 9.5f;
            CHECK(Plain(o, 5, 0, 0.0f) == 3);                            // far off: back, whoever had it
        }
        {   // a tire woken 345 times no longer eats the pile's lines
            int said = 0;
            for (int k = 0; k < 345; ++k) { said += WokeTold(true, k, k == 0, said); }
            CHECK(said == 1 + 34);
            for (int k = 0; k < 500; ++k) { said += WokeTold(false, 0, false, said); }
            CHECK(said == kWokeLines);
        }
        // ---- PERF2: what a pass over 64 props near, 48 with their boxes, asks for ----
        {
            static int s_counts = 0;
            const auto count = [](int* slots, int* boxes) { ++s_counts; *slots = 48; *boxes = 192; };
            Used<void (*)(int*, int*)> none(count);
            int ranks = 0;
            for (int i = 0; i < 64; ++i) { ranks += PassRanks(i < 48, true); }
            CHECK(ranks == 16 && s_counts == 0);              // was 64 ranks and one count of 48 records, with nothing to do at all
            CHECK(none.Slots() == 48 && none.Boxes() == 192 && none.Slots() == 48 && s_counts == 1);
            none.Changed(); none.Changed();
            CHECK(s_counts == 1);
            CHECK(none.Boxes() == 192 && s_counts == 2);
            CHECK(PassRanks(true, false) && PassRanks(false, false));
        }
        // ---- BX2: a record for the hand ----
        {
            Pile w[kSlots];   // a classroom: 48 whole props with fitted shapes, all in use
            for (int i = 0; i < kSlots; ++i) { w[i] = Pile{ 4, 0.5f + 0.1f * static_cast<float>(i), true, true, Rank::Whole }; }
            CHECK(BoxesOn(w, kSlots) == 192);                                                      // far from the boxes' limit
            CHECK(TakeRecord(w, kSlots, Rank::Whole) == -1 && TakeRecord(w, kSlots, Rank::Piece) == -1);   // nobody else pushes one out
            CHECK(TakeRecord(w, kSlots, Rank::Mine) == 47);                                        // the hand: the farthest that rests
            w[47].may = false; w[46].rank = Rank::Mine;
            CHECK(TakeRecord(w, kSlots, Rank::Mine) == 45);                                        // it moves; it is the player's
            w[10].rank = Rank::Piece; w[30].rank = Rank::Piece; w[40].rank = Rank::SmallPiece;
            CHECK(TakeRecord(w, kSlots, Rank::Mine) == 40);
            w[5].on = false; w[33].on = false; w[33].may = false;
            CHECK(TakeRecord(w, kSlots, Rank::Mine) == 33 && TakeRecord(w, kSlots, Rank::SmallPiece) == 33);   // a plain one first, the farthest, for anyone
            for (Pile& x : w) { x.on = true; x.d = 2.0f; }
            CHECK(TakeRecord(w, kSlots, Rank::Mine) == -1 && TakeRecord(w, 0, Rank::Mine) == -1);              // all within the hands' reach: none
        }
        {   // no swap back and forth: 60 whole props of 5 boxes want their shapes, 48 records; whoever is plain loses its record only, never its shape
            struct P { bool rec, on; float d; } q[60];
            for (int i = 0; i < 60; ++i) { q[i] = { false, false, 2.6f + 0.05f * static_cast<float>(i) }; }
            int swaps = 0, after = 0;
            for (int t = 0; t < 300; ++t) {
                for (int i = 0; i < 60; ++i) {
                    if (q[i].on) { continue; }
                    Pile r[kSlots];
                    int who[kSlots], n = 0, boxes = 0;
                    for (int k = 0; k < 60; ++k) { if (q[k].rec) { who[n] = k; r[n++] = Pile{ 5, q[k].d, q[k].on, true, Rank::Whole }; boxes += q[k].on ? 5 : 0; } }
                    if (boxes + 5 > kMostBoxes) { break; }
                    if (!q[i].rec && n >= kSlots) { const int k = TakeRecord(r, n, Rank::Whole); if (k < 0) { break; } CHECK(!q[who[k]].on); q[who[k]].rec = false; }
                    q[i].rec = q[i].on = true;
                    ++swaps; after += t > 60;
                    break;
                }
                if (t == 30) { q[3].on = false; }   // one went plain (far off, say)
            }
            CHECK(swaps == 49 && after == 0);
        }
        {   // a body whose record was given up is known again by what hangs on it
            Geom g[5] = { { true, true, false }, { true, true, false }, { false, false, true }, { true, true, false }, {} };
            CHECK(HangAt(g, 4, 3) == 2 && HangAt(g, 4, 2) == -1 && HangAt(g, 1, 0) == -1 && HangAt(g + 2, 1, 1) == -1);
            g[2].xf = true;                                  // the game's own cylinder stands in a transform too
            CHECK(HangAt(g, 4, 3) == 2);
            g[0].inSpace = true;
            CHECK(HangAt(g, 4, 3) == -1);                    // two in the space: a body of the game's with several shapes (bucket_medi_a)
            g[0] = { true, false, false };
            CHECK(HangAt(g, 4, 3) == -1);                    // not a box: not ours
            g[0] = { true, true, false }; g[2].inSpace = false;
            CHECK(HangAt(g, 4, 3) == -1);                    // nothing in the space: no shape of its own
        }
        // two boxes
        const Box a = { { 0, 0, 0 }, {}, { 0.5f, 0.5f, 0.5f } };
        CHECK(Meet(a, { { 0.9f, 0, 0 }, {}, { 0.5f, 0.1f, 0.1f } }) && !Meet(a, { { 1.0f, 0, 0 }, {}, { 0.5f, 0.1f, 0.1f } }) && Meet(a, a));
        const Q turned = { 0.0f, 0.38268f, 0.0f, 0.92388f };   // 45 degrees: its corner reaches 0.71 m
        CHECK(Meet(a, { { 1.15f, 0, 0 }, turned, { 0.5f, 0.5f, 0.5f } }) && !Meet(a, { { 1.15f, 0, 1.15f }, turned, { 0.5f, 0.5f, 0.5f } }));
        // test 5 H1: how deep
        CHECK(std::fabs(Depth(a, { { 0.9f, 0, 0 }, {}, { 0.5f, 0.1f, 0.1f } }) - 0.1f) < 1e-4f);
        CHECK(Depth(a, { { 1.0f, 0, 0 }, {}, { 0.5f, 0.1f, 0.1f } }) == 0.0f && Depth(a, { { 3.0f, 2.0f, 0 }, {}, { 0.5f, 0.5f, 0.5f } }) == 0.0f);
        CHECK(std::fabs(Depth(a, { { 0, 0.95f, 0 }, {}, { 0.5f, 0.5f, 0.5f } }) - 0.05f) < 1e-4f);   // one stacked on the other, 5 cm in
        CHECK(std::fabs(Depth(a, { { 1.15f, 0, 0 }, turned, { 0.5f, 0.5f, 0.5f } }) - (0.5f + 0.70711f - 1.15f)) < 1e-3f);
        // a chair's plain box stood 2 cm in the table; its legs stand 5 cm in it: no. Its legs 2.5 cm: yes. In a hand: always.
        const Box leg[2] = { { { -0.2f, 0, 0 }, {}, { 0.03f, 0.4f, 0.03f } }, { { 0.2f, 0, 0 }, {}, { 0.03f, 0.4f, 0.03f } } };
        const Box table = { { 0.0f, 0.85f, 0.0f }, {}, { 0.6f, 0.5f, 0.6f } };
        CHECK(std::fabs(Deepest(leg, 2, &table, 1) - 0.05f) < 1e-4f);
        CHECK(!FitMay(0.05f, 0.02f, false) && FitMay(0.025f, 0.02f, false) && FitMay(0.05f, 0.02f, true) && FitMay(0.005f, 0.0f, false));
        // the first second: sideways and up held to 1 m/s, a fall left alone
        const V3 c1 = Calm({ 3.0f, -4.0f, 4.0f }), c2 = Calm({ 0.3f, 2.5f, 0.0f });
        CHECK(std::fabs(std::sqrt(c1.x * c1.x + c1.z * c1.z) - kCalmMps) < 1e-4f && c1.y == -4.0f && std::fabs(c1.x / c1.z - 0.75f) < 1e-4f);
        CHECK(c2.x == 0.3f && c2.y == kCalmMps);
        // test 6 H2: a school chair's plain box 261 mm in a table = a pile; 40 mm = not
        const Box chair = { { 0.0f, 0.45f, 0.0f }, {}, { 0.25f, 0.45f, 0.25f } };
        CHECK(Depth(chair, { { 0.0f, 0.45f + 0.9f - 0.261f, 0.0f }, {}, { 0.6f, 0.45f, 0.4f } }) >= kPileM);
        CHECK(Depth(chair, { { 0.0f, 0.45f + 0.9f - 0.04f, 0.0f }, {}, { 0.6f, 0.45f, 0.4f } }) < kPileM);
        // who woke it: nothing of the player's = kept (switch on); any of the player's = not kept; switch off = never kept
        WokeBy none;
        CHECK(PileKeeps(true, none) && !PileKeeps(false, none));
        WokeBy w1; w1.wrote = 2u; WokeBy w2; w2.held = true; WokeBy w3; w3.kicked = true; WokeBy w4; w4.playersThing = true; WokeBy w5; w5.stuck = true;
        CHECK(!PileKeeps(true, w1) && !PileKeeps(true, w2) && !PileKeeps(true, w3) && !PileKeeps(true, w4) && !PileKeeps(true, w5));
        // the push-out of one the player woke: 1.5 m/s sideways and up, a fall left alone
        const V3 o1 = PileOut({ 2.4f, 2.9f, -1.8f }), o2 = PileOut({ 0.5f, -3.0f, 0.0f });
        CHECK(std::fabs(std::sqrt(o1.x * o1.x + o1.z * o1.z) - kPileOutMps) < 1e-4f && o1.y == kPileOutMps && o2.x == 0.5f && o2.y == -3.0f);
        // buried: the lowest point of an upright box, of one turned 90 degrees about z, and how deep in the floor
        CHECK(std::fabs(Lowest(chair) - 0.0f) < 1e-5f);
        const Q onSide = { 0.0f, 0.0f, 0.70711f, 0.70711f };
        CHECK(std::fabs(Lowest({ { 0.0f, 0.25f, 0.0f }, onSide, { 0.25f, 0.45f, 0.25f } }) - 0.0f) < 1e-4f);
        CHECK(!Buried(chair, true, 0.0f) && !Buried(chair, true, 0.1f) && Buried(chair, true, 0.2f) && !Buried(chair, false, 0.5f));
        CHECK(std::fabs(UnderFloor({ { 0.0f, 0.1f, 0.0f }, {}, { 0.25f, 0.45f, 0.25f } }, 0.0f) - 0.35f) < 1e-5f);   // test 6: half of a chair in the floor
        CHECK(KeptTold(1, true) && !KeptTold(1, false) && !KeptTold(3, false) && KeptTold(10, false) && !KeptTold(11, false) && KeptTold(20, false));
    }
    {   // PG1: crate_full_b (1.22 x 1.24 x 1.26 m, its origin at its foot) that stands still has not moved: the middle against the middle, not against the origin
        const float mn[3] = { -0.61f, 0.0f, -0.63f }, mx[3] = { 0.61f, 1.24f, 0.63f };
        const float stand[12] = { 1, 0, 0, 488.6f, 0, 1, 0, 128.67f, 0, 0, 1, 337.0f };
        const V3 m = MiddleAt(stand, mn, mx);
        CHECK(std::fabs(m.x - 488.6f) < 1e-3f && std::fabs(m.y - 129.29f) < 1e-3f && std::fabs(m.z - 337.0f) < 1e-3f);
        CHECK(std::fabs(m.y - stand[7]) > 0.5f);   // what the old check took for a jump of half a crate
        const float turned[12] = { 0, 0, 1, 1.0f, 0, 1, 0, 2.0f, -1, 0, 0, 3.0f };   // a quarter turn about up, a box off its origin
        const float omn[3] = { 1.0f, 0.0f, 0.0f }, omx[3] = { 2.0f, 1.0f, 1.0f };
        const V3 t = MiddleAt(turned, omn, omx);
        CHECK(std::fabs(t.x - 1.5f) < 1e-5f && std::fabs(t.y - 2.5f) < 1e-5f && std::fabs(t.z - 1.5f) < 1e-5f);
        const float a0[3] = { 0, 0, 0 }, a1[3] = { 1, 1, 1 }, b0[3] = { 0.95f, 0, 0 }, b1[3] = { 2, 1, 1 }, c0[3] = { 1.3f, 1.4f, 0 }, c1[3] = { 2, 2, 1 };
        CHECK(BoxGap(a0, a1, b0, b1) == 0.0f && std::fabs(BoxGap(a0, a1, c0, c1) - 0.5f) < 1e-5f && std::fabs(BoxGap(c0, c1, a0, a1) - 0.5f) < 1e-5f);
    }
    {   // H2b: tyre ...F000 of 2026-12-19, its own wakes (ms after 12:38:37.072): 3 put-backs, then it is given up - it was put back 133 times
        const unsigned long long t0 = 1000000, at[] = { 0, 22, 45, 56, 89, 100, 124, 134, 157, 189, 200, 228, 235, 255 };
        Fight f;
        int back = 0, up = -1;
        for (int i = 0; i < 14; ++i) { if (PutBackAgain(f, t0 + at[i])) { ++back; } else if (up < 0) { up = i; } }
        CHECK(back == 3 && up == 3);
        Fight g;   // tyre ...D620: pauses of 672 and 298 ms are the same fight
        CHECK(PutBackAgain(g, t0 + 22) && PutBackAgain(g, t0 + 45) && PutBackAgain(g, t0 + 717) && !PutBackAgain(g, t0 + 1015));
        Fight h;   // a zombie brushes the pile every 5 s: put back each time, for ever
        for (int i = 0; i < 50; ++i) { CHECK(PutBackAgain(h, t0 + 5000ull * i)); }
        const V3 s = Settle({ 2.4f, 2.9f, -1.8f }, false), k = Settle({ 8.0f, 3.0f, 0.0f }, true), fall = Settle({ 0.0f, -4.0f, 0.0f }, false);
        CHECK(std::fabs(std::sqrt(s.x * s.x + s.z * s.z) - kCalmMps) < 1e-4f && s.y == kCalmMps);
        CHECK(k.x == 8.0f && k.y == 3.0f && fall.y == -4.0f);   // a kick goes as it is; a fall stays a fall
    }
    // PL2: the player's touch frees a pinned one whatever runs beside it; the switch off frees it too; calm long enough, it is stopped
    CHECK(PinStep(true, true, 0) == Pin::Free && PinStep(true, true, 99999) == Pin::Free && PinStep(false, false, 0) == Pin::Free);
    CHECK(PinStep(true, false, 0) == Pin::Hold && PinStep(true, false, kPinCalmMs - 1) == Pin::Hold && PinStep(true, false, kPinCalmMs) == Pin::Freeze && kPinCalmMs > kFightGapMs);
    CHECK(opened >= 15 && Find("bucket_b.msh") && Find("BUCKET_A") && !Find("barrel_a.msh") && !Find(nullptr));
    CHECK(!Opens(*Find("park_trash_bin_b")) && !Opens(*Find("dlc_wl_stadium_crate_bottom")) && !Opens(*Find("shoping_cart_b")));
    {   // a zombie's head (a ball of 0.12 m) goes into a bucket down to the floor
        const Container& c = *Find("bucket_b");
        CHECK(c.floorHalfX > 0.12f && c.rim[1] - c.floor[1] > 0.24f);
    }
    std::printf("propopen_logic: %d containers open, %d checks, %d failed\n", opened, g_n, g_fail);
    return g_fail ? 1 : 0;
}
