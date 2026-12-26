// propopen_logic.h - G4: a loose container's collision as it is drawn, OPEN: a floor and walls as boxes, out of container_props.inc (PROPS). The game gives a
// loose bucket one solid cylinder (test 43). Pure; propopen.cpp puts the boxes on the body, tests/propopen_logic_test.cpp runs this.
// N2: and the props that are no container but have legs, gaps or a hole: the boxes of PROPS' shape_props.inc. A mesh that gets a row there needs no code.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

#include "physhold_logic.h"

namespace popen {

using heavy::V3; using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
using hold::Q;

#include "container_props.inc"
#include "shape_props.inc"

struct Box { V3 c; Q q; V3 half; };
constexpr int kMaxBoxes = 40;          // a container's own walls: 11 at most; a fitting shape 5 to 31, a heap of three tyres 36
constexpr float kPi = 3.14159265f;
constexpr float kThinM = 0.014f;       // a thing falling at 1 m/s goes 20 mm a physics step: thinner walls let it through

// The order of two mesh names: no case, no ".msh".
inline int Cmp(const char* a, const char* b)
{
    const auto len = [](const char* s) { const size_t n = std::strlen(s); return n > 4 && s[n - 4] == '.' ? n - 4 : n; };
    const size_t na = len(a), nb = len(b);
    for (size_t i = 0; i < na && i < nb; ++i) {
        const int d = std::tolower(static_cast<unsigned char>(a[i])) - std::tolower(static_cast<unsigned char>(b[i]));
        if (d) { return d; }
    }
    return na < nb ? -1 : na > nb ? 1 : 0;
}
// The tables grow to hundreds of meshes and are asked several times an update: sorted once, then found by halves.
struct Row { const char* mesh; const Container* c; int first, n; };
inline const std::vector<Row>& Rows()
{
    static const std::vector<Row> s_rows = [] {
        std::vector<Row> r;
        for (const Container& c : kContainers) { r.push_back({ c.mesh, &c, 0, 0 }); }
        const int n = static_cast<int>(sizeof(kShapeBoxes) / sizeof(kShapeBoxes[0]));
        for (int i = 0, k = 0; i < n; i = k) {   // a mesh's boxes stand together
            for (k = i + 1; k < n && Cmp(kShapeBoxes[k].mesh, kShapeBoxes[i].mesh) == 0; ++k) {}
            r.push_back({ kShapeBoxes[i].mesh, nullptr, i, k - i });
        }
        std::stable_sort(r.begin(), r.end(), [](const Row& x, const Row& y) { return Cmp(x.mesh, y.mesh) < 0; });
        return r;
    }();
    return s_rows;
}
inline const Row* FindRow(const char* mesh, bool shape)
{
    if (!mesh || !mesh[0]) { return nullptr; }
    const std::vector<Row>& r = Rows();
    for (auto i = std::lower_bound(r.begin(), r.end(), mesh, [](const Row& x, const char* m) { return Cmp(x.mesh, m) < 0; }); i != r.end() && Cmp(i->mesh, mesh) == 0; ++i) {
        if ((i->c == nullptr) == shape) { return &*i; }
    }
    return nullptr;
}
inline const Container* Find(const char* mesh) { const Row* r = FindRow(mesh, false); return r ? r->c : nullptr; }
// PERF-P: both rows of a mesh by ONE search (the same two Find and FindRow(shape) give).
struct Both { const Container* c = nullptr; const Row* shape = nullptr; };
inline Both FindBoth(const char* mesh)
{
    Both b;
    if (!mesh || !mesh[0]) { return b; }
    const std::vector<Row>& r = Rows();
    for (auto i = std::lower_bound(r.begin(), r.end(), mesh, [](const Row& x, const char* m) { return Cmp(x.mesh, m) < 0; }); i != r.end() && Cmp(i->mesh, mesh) == 0; ++i) {
        if (i->c) { if (!b.c) { b.c = i->c; } } else if (!b.shape) { b.shape = &*i; }
    }
    return b;
}
// Ours to open: drawn open to the top. Not one with a lid on it, and not the cart (wheels and joints of its own).
inline bool Opens(const Container& c) { return c.fine == kContOpen && std::strcmp(c.mesh, "shoping_cart_b") != 0; }

// The boxes in the mesh's frame. bottomY = the mesh's lowest point.
inline int Boxes(const Container& c, float bottomY, Box out[kMaxBoxes])
{
    const V3 rim = { c.rim[0], c.rim[1], c.rim[2] }, fl = { c.floor[0], c.floor[1], c.floor[2] };
    const float wall = std::fmax(kThinM, std::fmin(c.wallM, 0.04f)), tall = rim.y - fl.y;
    if (!(tall > 0.03f) || !(c.rimHalfX > 0.02f) || !(c.rimHalfZ > 0.02f)) { return 0; }
    bottomY = std::fmin(bottomY, fl.y - 0.010f);
    const int n = c.round ? 8 : 4;
    // eight flat walls round a circle touch it and stand out at their corners by 8 %: pulled in a little, so half is in and half is out
    const float in = c.round ? 0.96f : 1.0f;
    // an oval's walls stand closer to its long way: the eight of a circle, stretched with it (else the corners of a long basket stand far out)
    const auto way = [&](int i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(n);
        return Norm({ std::cos(a) / (c.rimHalfX + c.floorHalfX), 0.0f, std::sin(a) / (c.rimHalfZ + c.floorHalfZ) });
    };
    const auto reach = [&](int i, float y, V3* mid) {   // the inner face of wall i at height y: its distance from the axis there
        const float t = (y - fl.y) / tall, hx = c.floorHalfX + (c.rimHalfX - c.floorHalfX) * t, hz = c.floorHalfZ + (c.rimHalfZ - c.floorHalfZ) * t;
        const V3 u = way(i);
        *mid = Add(fl, Mul(Sub(rim, fl), t));
        return in * std::fmax(0.01f, c.round ? std::sqrt(hx * hx * u.x * u.x + hz * hz * u.z * u.z) : std::fabs(u.x) * hx + std::fabs(u.z) * hz);
    };
    int k = 0;
    for (int i = 0; i < n; ++i) {
        const V3 u = way(i), t = Cross(u, { 0, 1, 0 });
        V3 mLow, mTop;
        const float dLow = reach(i, bottomY, &mLow), dTop = reach(i, rim.y, &mTop);
        const V3 low = Add(mLow, Mul(u, dLow)), top = Add(mTop, Mul(u, dTop)), up = Norm(Sub(top, low));
        // how far it goes to each side: to where the next wall's outer face cuts its own
        float lo = 0.0f, hi = 0.0f;
        for (int e = 0; e < 2; ++e) {
            const float y = e ? rim.y : bottomY;
            V3 m;
            const float d0 = reach(i, y, &m) + wall;
            for (int s = -1; s <= 1; s += 2) {
                const int j = (i + s + n) % n;
                const float d1 = reach(j, y, &m) + wall;
                const V3 w = way(j);
                const float cosw = Dot(u, w), sinw = Dot(t, w);
                const float at = std::fabs(sinw) > 1e-4f ? (d1 - d0 * cosw) / sinw : 0.0f;
                lo = std::fmin(lo, at);
                hi = std::fmax(hi, at);
            }
        }
        const V3 nrm = Cross(up, t);   // out of the wall
        const float m[9] = { nrm.x, up.x, t.x, nrm.y, up.y, t.y, nrm.z, up.z, t.z };
        Box& o = out[k++];
        o.q = hold::FromR(m);
        o.half = { 0.5f * wall, 0.5f * Len(Sub(top, low)), 0.5f * (hi - lo) };
        o.c = Add(Add(Mul(Add(low, top), 0.5f), Mul(nrm, 0.5f * wall)), Mul(t, 0.5f * (hi + lo)));
    }
    // the floor, from the mesh's lowest point up to the inside floor: one plate, or three that make a round one
    static const float kPlate[3][2] = { { 0.924f, 0.383f }, { 0.383f, 0.924f }, { 0.707f, 0.707f } };
    const float fx = c.floorHalfX + wall, fz = c.floorHalfZ + wall;
    for (int i = 0; i < (c.round ? 3 : 1); ++i) {
        Box& o = out[k++];
        o.q = Q{};
        o.half = { fx * (c.round ? kPlate[i][0] : 1.0f), 0.5f * (fl.y - bottomY), fz * (c.round ? kPlate[i][1] : 1.0f) };
        o.c = { fl.x, 0.5f * (fl.y + bottomY), fl.z };
    }
    return k;
}

// How far p is out of these boxes, 0 = in one.
inline float OutOf(const Box* b, int n, V3 p)
{
    float best = 1e9f;
    for (int i = 0; i < n; ++i) {
        const V3 l = hold::Rot(hold::Conj(b[i].q), Sub(p, b[i].c));
        best = std::fmin(best, Len(V3{ std::fmax(0.0f, std::fabs(l.x) - b[i].half.x), std::fmax(0.0f, std::fabs(l.y) - b[i].half.y), std::fmax(0.0f, std::fabs(l.z) - b[i].half.z) }));
    }
    return best;
}
constexpr float kExtraM = 0.03f;

// WHAT FITS THIS MESH, in its own frame. 0 = nothing does: the plain box or cylinder. *c = the open container it is: things lie in it.
//   An open container: its floor and walls made from its rim, AND (N5) PROPS' boxes of what those do not have - handles, an open lid, the feet. Not PROPS'
//   walls: they are fitted one by one, and where two do not close, a hand that slides round goes in (tried: up to 30 cm; ours join at their edges).
//   Anything else: its rows in shape_props.inc.
inline int Fit(const char* mesh, float bottomY, Box out[kMaxBoxes], const Container** c)
{
    const Both f = FindBoth(mesh);
    *c = f.c;
    if (*c && !Opens(**c)) { *c = nullptr; }
    const int own = *c ? Boxes(**c, bottomY, out) : 0;
    if (!own) { *c = nullptr; }
    const Row* r = f.shape;
    if (!r || (!own && r->n > kMaxBoxes)) { return own; }
    int n = own;
    for (int i = 0; i < r->n && n < kMaxBoxes; ++i) {
        const ShapeBox& b = kShapeBoxes[r->first + i];
        const Box x = { { b.c[0], b.c[1], b.c[2] }, hold::NormQ({ b.q[0], b.q[1], b.q[2], b.q[3] }), { b.half[0], b.half[1], b.half[2] } };
        if (!own || OutOf(out, own, x.c) > kExtraM) { out[n++] = x; }
    }
    return n;
}
inline bool HasFit(const Both& b) { return (b.c && Opens(*b.c)) || (b.shape && b.shape->n <= kMaxBoxes); }
inline bool HasFit(const char* mesh) { return HasFit(FindBoth(mesh)); }

// Is this point in the container (its inside, a little over the rim counts: a thing that sticks out is still in it)?
inline bool Inside(const Container& c, V3 p, float over = 0.10f)
{
    const float tall = c.rim[1] - c.floor[1], t = (p.y - c.floor[1]) / tall;
    if (t < -0.05f || p.y > c.rim[1] + over) { return false; }
    const float k = std::fmin(1.0f, std::fmax(0.0f, t));
    const float x = (p.x - (c.floor[0] + (c.rim[0] - c.floor[0]) * k)) / (c.floorHalfX + (c.rimHalfX - c.floorHalfX) * k);
    const float z = (p.z - (c.floor[2] + (c.rim[2] - c.floor[2]) * k)) / (c.floorHalfZ + (c.rimHalfZ - c.floorHalfZ) * k);
    return c.round ? x * x + z * z < 1.0f : std::fabs(x) < 1.0f && std::fabs(z) < 1.0f;
}
inline bool InBox(const Box& b, V3 p)
{
    const V3 l = hold::Rot(hold::Conj(b.q), Sub(p, b.c));
    return std::fabs(l.x) <= b.half.x && std::fabs(l.y) <= b.half.y && std::fabs(l.z) <= b.half.z;
}

// ---- test 53: A PILE CANNOT SLOW THE GAME ----
// The engine tests every box of a running prop against everything near it. So there are kMostBoxes of them at most on all props together; what is far goes
// back to its plain shape in any case, and for something near that has no room the farthest one does. (240 = 20 tyres. A guess: 60 were not felt in test 48.)
constexpr int kMostBoxes = 240, kManyBoxes = 8;
constexpr float kFitM = 6.0f, kFarM = 9.0f, kHandsM = 2.5f, kSwapM = 2.0f;   // fitted from here on; plain again; never this near; farther by this to make room
// B1: WHO GOES FIRST. A smashed crate_destr_a leaves 26 pieces with 89 boxes between them: two of them filled all kSlots records (the boxes of three reach
// kMostBoxes), and then nothing got its shape any more, not even what a hand took. So broken pieces leave room for the rest, in boxes and in records.
enum class Rank : int { SmallPiece = 0, Piece = 1, Whole = 2, Mine = 3 };       // Mine = held, kicked, pushed or thrown by the player lately (kMineMs)
constexpr int kSlots = 48, kPieceSlots = 36, kPieceBoxes = 180;                // records; what all pieces together may use of them and of kMostBoxes
constexpr float kSmallM = 0.5f, kSmallNearM = 3.0f;                             // a piece no longer than this is small; farther than this it waits ...
constexpr int kTightBoxes = 120;                                               // ... once this many boxes run
constexpr unsigned kMineMs = 10000;
inline Rank RankOf(bool mine, bool piece, float longestM) { return mine ? Rank::Mine : !piece ? Rank::Whole : longestM <= kSmallM ? Rank::SmallPiece : Rank::Piece; }
// May a prop of this rank ask for boxes at all now? slots = records in use (a prop that has one already needs no other).
inline bool MayAsk(Rank r, float d, int want, int boxesOn, int slots, bool hasSlot)
{
    if (r >= Rank::Whole) { return true; }
    if (!hasSlot && slots >= kPieceSlots) { return false; }
    if (boxesOn + want > kPieceBoxes) { return false; }
    return !(r == Rank::SmallPiece && d > kSmallNearM && boxesOn > kTightBoxes);
}
struct Pile { int n = 0; float d = 0.0f; bool on = false, may = false; Rank rank = Rank::Whole; };     // on = its boxes count; may = it may go plain now: at rest, not held, not worn, nothing in it
inline int BoxesOn(const Pile* p, int n) { int s = 0; for (int i = 0; i < n; ++i) { s += p[i].on ? p[i].n : 0; } return s; }
// Which one goes plain now? want / wantD = a prop that would like its boxes (want 0 = none asks). -1 = none.
// B1: the lowest rank goes first, of one rank the farthest. One of a lower rank makes room from anywhere (never within kHandsM), one of the same only if it
// is farther by kSwapM, one of a higher never; nothing of the player's goes to make room.
inline int Plain(const Pile* p, int n, int want, float wantD, Rank asks = Rank::Whole)
{
    const bool full = BoxesOn(p, n) + want > kMostBoxes;
    int best = -1;
    for (int i = 0; i < n; ++i) {
        const Pile& x = p[i];
        if (!x.on || !x.may || !(x.d > kHandsM)) { continue; }
        const bool away = x.d > kFarM && x.n >= kManyBoxes, room = full && x.rank != Rank::Mine && (!want || x.rank < asks || (x.rank == asks && x.d > wantD + kSwapM));
        if ((away || room) && (best < 0 || x.rank < p[best].rank || (x.rank == p[best].rank && x.d > p[best].d))) { best = i; }
    }
    return best;
}
// PERF2: the records and boxes in use are asked of the engine (five or six calls a record: alive? whose body?): only once something wants boxes, and again only after one went.
template <class Count> class Used {
public:
    explicit Used(Count c) : count_(c) {}
    int Slots() { Need(); return slots_; }
    int Boxes() { Need(); return boxes_; }
    void Changed() { known_ = false; }
private:
    void Need() { if (!known_) { count_(&slots_, &boxes_); known_ = true; } }
    Count count_;
    bool known_ = false;
    int slots_ = 0, boxes_ = 0;
};
// A prop near the player in the pass: fitted = its boxes run. Such a one asks for nothing; with the limit on, the look at the piles (every pass) ranks it.
inline bool PassRanks(bool fitted, bool limit) { return !(fitted && limit); }
// BX2: WHOSE RECORD MAY BE TAKEN when none is empty? -1 = nobody's. p = all records with boxes of ours, also those that are plain now (on false).
//   A plain one has the game's own shape back and only remembers where our boxes hang: the farthest, for anyone who asks. Nothing of it moves, and the prop
//   finds its boxes again by itself (HangAt). For what is the player's, when all are on: one that may go plain by Plain's rules, whatever the boxes say.
inline int TakeRecord(const Pile* p, int n, Rank asks)
{
    int best = -1;
    for (int i = 0; i < n; ++i) { if (!p[i].on && (best < 0 || p[i].d > p[best].d)) { best = i; } }
    if (best >= 0 || asks != Rank::Mine) { return best; }
    for (int i = 0; i < n; ++i) {
        const Pile& x = p[i];
        if (!x.may || !(x.d > kHandsM) || x.rank == Rank::Mine) { continue; }
        if (best < 0 || x.rank < p[best].rank || (x.rank == p[best].rank && x.d > p[best].d)) { best = i; }
    }
    return best;
}
// BX2: is this a body our boxes hang on, with its own shape back (its record was given up)? All shapes on it: `want` boxes of ours, out of the space, each in
// a transform, and one more that is in it: the game's own. Returns that one's place, -1 = no such body.
struct Geom { bool xf = false, box = false, inSpace = false; };
inline int HangAt(const Geom* g, int n, int want)
{
    if (want < 1 || n != want + 1) { return -1; }
    int base = -1;
    for (int i = 0; i < n; ++i) {
        if (g[i].inSpace) { if (base >= 0) { return -1; } base = i; }
        else if (!g[i].xf || !g[i].box) { return -1; }
    }
    return base;
}
// Do two boxes meet (by more than `by`)? A prop must not go plain INTO its neighbour: fitted chairs stand in each other, plain ones would burst apart.
inline bool Meet(const Box& a, const Box& b, float by = 0.01f)
{
    const V3 e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    V3 A[3], B[3];
    for (int k = 0; k < 3; ++k) { A[k] = hold::Rot(a.q, e[k]); B[k] = hold::Rot(b.q, e[k]); }
    const V3 d = Sub(b.c, a.c);
    const auto apart = [&](V3 n) {
        const float l = Len(n);
        if (l < 1e-3f) { return false; }
        n = Mul(n, 1.0f / l);
        const float ra = a.half.x * std::fabs(Dot(A[0], n)) + a.half.y * std::fabs(Dot(A[1], n)) + a.half.z * std::fabs(Dot(A[2], n));
        const float rb = b.half.x * std::fabs(Dot(B[0], n)) + b.half.y * std::fabs(Dot(B[1], n)) + b.half.z * std::fabs(Dot(B[2], n));
        return std::fabs(Dot(d, n)) > ra + rb - by;
    };
    for (int i = 0; i < 3; ++i) { if (apart(A[i]) || apart(B[i])) { return false; } }
    for (int i = 0; i < 3; ++i) { for (int k = 0; k < 3; ++k) { if (apart(Cross(A[i], B[k]))) { return false; } } }
    return true;
}

// ---- test 5 H1: A SHAPE THAT GOES IN MUST NOT BURST A PILE APART ----
// How deep two boxes stand in each other: the least overlap over the 15 axes that could part them (metres; 0 = they do not meet).
// PX3: a pile that wakes asks this for every box of a prop against every box of its neighbours, thousands of pairs in one update, nearly all of them apart.
// Two boxes whose round hulls do not meet are apart, and one axis that parts them settles it: the same answer, without the other axes (the test compares).
inline float Depth(const Box& a, const Box& b)
{
    const V3 gap = Sub(b.c, a.c);
    const float far_ = Len(a.half) + Len(b.half) + 1e-3f;
    if (Dot(gap, gap) > far_ * far_) { return 0.0f; }
    const V3 e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    V3 A[3], B[3];
    for (int k = 0; k < 3; ++k) { A[k] = hold::Rot(a.q, e[k]); B[k] = hold::Rot(b.q, e[k]); }
    const V3 d = gap;
    float least = 1e9f;
    const auto over = [&](V3 n) {
        const float l = Len(n);
        if (l < 1e-3f) { return; }   // two edges side by side: the face axes decide
        n = Mul(n, 1.0f / l);
        const float ra = a.half.x * std::fabs(Dot(A[0], n)) + a.half.y * std::fabs(Dot(A[1], n)) + a.half.z * std::fabs(Dot(A[2], n));
        const float rb = b.half.x * std::fabs(Dot(B[0], n)) + b.half.y * std::fabs(Dot(B[1], n)) + b.half.z * std::fabs(Dot(B[2], n));
        least = std::min(least, ra + rb - std::fabs(Dot(d, n)));
    };
    for (int i = 0; i < 3; ++i) { over(A[i]); over(B[i]); if (least <= 0.0f) { return 0.0f; } }
    for (int i = 0; i < 3; ++i) { for (int k = 0; k < 3; ++k) { over(Cross(A[i], B[k])); } if (least <= 0.0f) { return 0.0f; } }
    return least > 0.0f && least < 1e8f ? least : 0.0f;
}
// The deepest any of a's boxes stands in any of b's.
inline float Deepest(const Box* a, int na, const Box* b, int nb)
{
    float most = 0.0f;
    for (int i = 0; i < na; ++i) { for (int k = 0; k < nb; ++k) { most = std::max(most, Depth(a[i], b[k])); } }
    return most;
}
constexpr float kFitDeeperM = 0.01f;     // the fitted boxes may stand this much deeper in a neighbour than the plain one did
constexpr unsigned kFitAgainMs = 3000;   // a prop that could not take its boxes is asked again after this
// May the fitted boxes go in? newD / oldD = how deep they / the plain shape stand in the neighbours. A prop the player holds always may.
inline bool FitMay(float newD, float oldD, bool held) { return held || newD <= std::max(oldD, 0.0f) + kFitDeeperM; }
// The first second after a swap: what a prop nothing of the player's touched may do. Down (it falls) stays; sideways and up are held to kCalmMps.
constexpr unsigned kCalmMs = 1000;
constexpr float kCalmMps = 1.0f, kWildMps = 2.0f;   // held to; logged above
inline V3 Calm(V3 v)
{
    const float side = std::sqrt(v.x * v.x + v.z * v.z), k = side > kCalmMps ? kCalmMps / side : 1.0f;
    return { v.x * k, std::min(v.y, kCalmMps), v.z * k };
}

// ---- test 6 H2: A PILE IS WOKEN BY THE PLAYER ONLY ----
// The school's tables and chairs are placed standing in each other (their plain shapes 137-388 mm deep in a neighbour). Frozen, nothing pushes them; woken,
// the solver shoves the pile apart in its first step (2-3 m/s) and the chain runs through it. So: two frozen props whose plain shapes stand kPileM or deeper
// in each other are a PILE; a member that wakes with nothing of the player's on it is put back where it was placed, at rest.
constexpr float kPileM = 0.05f;           // this deep in a frozen neighbour = a pile
constexpr float kPileNearM = 4.0f;        // the frozen props looked at, from the player's middle
constexpr int kPileNb = 6;                // neighbours kept for one member
constexpr unsigned kPileTouchMs = 700;    // the player's touch counts this long before the wake (a grip, a kick, a shove, a blow, a lever)
constexpr unsigned kPileOutMs = 3000;     // a member the player woke: its push-out out of its neighbours is held, at most this long
constexpr float kPileOutMps = 1.5f;       // ... to this, sideways and up (a fall stays a fall); not while a hand holds it
// What woke a member. player = the player's grip / kick / shove / weapon / thrown thing; nothing else counts (a neighbour, a zombie, the game's own wake).
struct WokeBy { bool player = false, held = false, kicked = false, pushed = false, worn = false, stuck = false, playersThing = false; unsigned wrote = 0; };
inline bool ByPlayer(const WokeBy& w) { return w.player || w.held || w.kicked || w.pushed || w.worn || w.stuck || w.playersThing || w.wrote != 0; }
// Keep (put back) a member that woke? Only with the switch on, and only when nothing of the player's woke it.
inline bool PileKeeps(bool on, const WokeBy& w) { return on && !ByPlayer(w); }
// The push-out of a member the player woke: like Calm, to kPileOutMps.
inline V3 PileOut(V3 v)
{
    const float side = std::sqrt(v.x * v.x + v.z * v.z), k = side > kPileOutMps ? kPileOutMps / side : 1.0f;
    return { v.x * k, std::min(v.y, kPileOutMps), v.z * k };
}

// ---- H2b: A PUT-BACK THAT DOES NOT HOLD ----
// Session of 2026-12-19, 12:38:37: a tyre beside the pile ran, and each physics step it woke the four that stood in it. They were put back 345 times in
// 2.9 s, about every 22 ms (the longest pause of any of them 672 ms), until the player was 12 m away. A neighbour that runs always wins. So: put back
// kFightBacks times in a row at most; the next time it is let go to settle, held like a calmed prop, until it rests or the player has it.
constexpr unsigned kFightGapMs = 1000;    // the next wake this soon after a put-back = the same fight
constexpr int kFightBacks = 3;
constexpr unsigned kSettleMs = 10000;     // the hold lasts until it rests, this long at most (school piles stand 350-460 mm deep: 3 s may not do)
struct Fight { int backs = 0; unsigned long long first = 0, last = 0; };
// It woke with nothing of the player's on it: put it back (true), or give up (false)?
inline bool PutBackAgain(Fight& f, unsigned long long now)
{
    if (!f.last || now - f.last > kFightGapMs) { f = Fight{}; f.first = now; }
    f.last = now;
    if (f.backs >= kFightBacks) { return false; }
    ++f.backs;
    return true;
}
// PL2 (round 19): CAN A PROP BE HELD STILL AND FREED LATER? Jay's pile rule (2026-12-23) wants the buried ones held. Stopped physics holds nothing: an
// awake neighbour starts it again each step (39 of the pile's props were given up in test 16). A fixed joint to the world has held twice in played logs
// (2.9 s at a steady 51 N, 1.5 s at 100 N), but the game took both props away: that one can be freed again, and what it costs, nobody has seen. So
// only as a test, with physics_joint_spike (off): a member that would be given up is pinned; the player's touch frees it at once; when no neighbour runs any
// more its physics is stopped again, where it costs nothing. The joint table has 32 places and the hands' holds need some of them: kPins at most.
constexpr int kPins = 8;
constexpr unsigned kPinCalmMs = 1500;
enum class Pin { Hold, Free, Freeze };
inline Pin PinStep(bool on, bool players, unsigned long long calmMs)   // calmMs = since a neighbour that is not pinned last ran
{
    return !on || players ? Pin::Free : calmMs >= kPinCalmMs ? Pin::Freeze : Pin::Hold;
}
// What a given-up one may do. The player's grip, kick, shove or blow ends the hold at once.
inline V3 Settle(V3 v, bool players) { return players ? v : Calm(v); }

// ---- H2 D: BURIED ----
// A box's lowest point (world y) and how far it stands under a floor at floorY (m, > 0 = in the floor).
inline float Lowest(const Box& b)
{
    const V3 e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    float drop = 0.0f;
    const float h[3] = { b.half.x, b.half.y, b.half.z };
    for (int k = 0; k < 3; ++k) { drop += h[k] * std::fabs(hold::Rot(b.q, e[k]).y); }
    return b.c.y - drop;
}
// The middle of a prop's own box (mn..mx, its frame) in the world pose W (3x4, rows). PG1, test 15: 55 of the 61 "through the level" lines told a standing prop's
// origin-to-middle distance; the origin of most props lies at their foot.
inline V3 MiddleAt(const float W[12], const float mn[3], const float mx[3])
{
    const float p[3] = { 0.5f * (mn[0] + mx[0]), 0.5f * (mn[1] + mx[1]), 0.5f * (mn[2] + mx[2]) };
    return { W[0] * p[0] + W[1] * p[1] + W[2] * p[2] + W[3], W[4] * p[0] + W[5] * p[1] + W[6] * p[2] + W[7], W[8] * p[0] + W[9] * p[1] + W[10] * p[2] + W[11] };
}
// The gap between two world boxes (0 = they meet), and how near counts as "beside it" for a wake (a step's travel and the boxes' own error).
constexpr float kBesideM = 0.10f;
inline float BoxGap(const float amn[3], const float amx[3], const float bmn[3], const float bmx[3])
{
    float d2 = 0.0f;
    for (int k = 0; k < 3; ++k) {
        const float g = std::max(0.0f, std::max(bmn[k] - amx[k], amn[k] - bmx[k]));
        d2 += g * g;
    }
    return std::sqrt(d2);
}
constexpr float kBuriedM = 0.12f;          // under the floor deeper than this = buried (a box's corner of a tipped prop may dip a little below its mesh)
constexpr unsigned kBuriedWatchMs = 10000; // a woken prop is watched this long
constexpr unsigned kBuriedEveryMs = 250;
inline float UnderFloor(const Box& b, float floorY) { return floorY - Lowest(b); }
inline bool Buried(const Box& b, bool floorSeen, float floorY) { return floorSeen && UnderFloor(b, floorY) > kBuriedM; }
// Kept again and again: the first kKeptSaid are told, then every kKeptEvery-th.
// Test 16: 414 lines over 88 props. first = this object was never told of (a record starts anew each time its prop has come to rest, the object does not).
constexpr int kKeptEvery = 10;
inline bool KeptTold(int n, bool first) { return first || n % kKeptEvery == 0; }
// The wakes have a cap of their own: on 2026-12-19 they were 345 of the pile's 400 lines, all gone three minutes in, and nothing after that was told.
// kept = how often it was put back before; a wake that is put back again is told when the put-back is.
constexpr int kWokeLines = 200;
inline bool WokeTold(bool keep, int kept, bool first, int said) { return said < kWokeLines && (!keep || KeptTold(kept + 1, first)); }

}  // namespace popen
