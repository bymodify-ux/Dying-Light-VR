// propindex_logic.h - the prop index's pure rules (unit-tested: src/tests/propindex_logic_test.cpp).
//
// THE PROP INDEX (Jay 2026-12-13: the per-hand "hand scan" is "bad design, and will not work in the world especially if we add the ability
// to move substantially more props, like the light pole, palette of wood, and concrete blocks"). One shared map of the movable world
// around the player, built in the background and asked by every feature that touches props:
//   - a sweep: ONE radius query per update, around one of nine tiles circling the player (a full ring every ~0.3 s); each object is
//     classified ONCE (physics config, mass, box, class, mesh) and level geometry is remembered so it is never classified again;
//   - a grid: 2 m cells over the stored props' WORLD boxes, so a hand asks "what is within r of this point" and gets the props sorted by
//     the distance to their BOX (a long pole or a pallet is grabbed anywhere along it, not at its centre).
#pragma once
#include <cmath>
#include <cstdint>

namespace propidx {

// what an entry is (a bit each, so a query asks for a mask)
enum Kind : unsigned {
    kRunning = 1u,   // single-body physics, simulating now (a crate knocked over, a thrown tank)
    kFrozen = 2u,    // single-body physics config, asleep / fixed (the street's barrels and tanks until something frees them)
    kAnyPhys = kRunning | kFrozen,
    kWeapon = 4u,    // an inventory item lying in the world (a dropped / thrown weapon): ALSO running or frozen - a prop with a shape
};

constexpr float kCell = 2.0f;           // grid cell (m)
constexpr float kTileRadius = 9.0f;     // one sweep query's radius (m)
constexpr float kTileRing = 12.0f;      // the eight outer tiles' distance from the player (m): the map covers ~21 m around
constexpr float kKeepRadius = 26.0f;    // an entry farther than this from the player is dropped
constexpr float kFrozenDensity = 300.0f;   // kg / m3 for a frozen object's guessed mass (a drum is part air)

// the k-th tile's centre offset (k = 0 the player's own, 1..8 the ring), horizontal
inline void TileOffset(int k, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    if (k <= 0) { return; }
    const float a = 0.7853982f * static_cast<float>(k - 1);   // 45 deg steps
    out[0] = kTileRing * std::cos(a);
    out[2] = kTileRing * std::sin(a);
}

// a cell's key from a coordinate triple (wraps into 21 bits per axis - unique within any 4 km)
inline int CellOf(float v) { return static_cast<int>(std::floor(v / kCell)); }
inline uint64_t CellKey(int x, int y, int z)
{
    return (static_cast<uint64_t>(static_cast<uint32_t>(x) & 0x1FFFFF) << 42) | (static_cast<uint64_t>(static_cast<uint32_t>(y) & 0x1FFFFF) << 21) |
           (static_cast<uint64_t>(static_cast<uint32_t>(z) & 0x1FFFFF));
}
inline uint32_t HashKey(uint64_t k)
{
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    return static_cast<uint32_t>(k);
}
inline uint32_t HashPtr(const void* p, int id) { return HashKey(reinterpret_cast<uintptr_t>(p) ^ (static_cast<uint64_t>(static_cast<uint32_t>(id)) << 48)); }

// the distance from p to a box (0 inside) and the box's closest point
inline float BoxDist(const float p[3], const float mn[3], const float mx[3], float closest[3])
{
    float d2 = 0.0f;
    for (int k = 0; k < 3; ++k) {
        const float c = p[k] < mn[k] ? mn[k] : (p[k] > mx[k] ? mx[k] : p[k]);
        closest[k] = c;
        d2 += (p[k] - c) * (p[k] - c);
    }
    return std::sqrt(d2);
}

// the classification from the physics probe (BodyGrabPhysProbe: 1 read, pending 4 = a single body). 0 = not a prop (level geometry,
// a ragdoll, unreadable).
inline unsigned Classify(int probe, unsigned pending, bool running)
{
    if (probe != 1 || pending != 4) { return 0u; }
    return running ? kRunning : kFrozen;
}

// a frozen object's mass guess from its local box (kg), clamped to 1..2000
inline float GuessMass(const float lmn[3], const float lmx[3])
{
    const float v = std::fabs((lmx[0] - lmn[0]) * (lmx[1] - lmn[1]) * (lmx[2] - lmn[2]));
    const float m = v * kFrozenDensity;
    return m < 1.0f ? 1.0f : (m > 2000.0f ? 2000.0f : m);
}

// a box worth storing: finite, not larger than a house (level chunks report boxes of tens of metres)
inline bool PropBox(const float mn[3], const float mx[3])
{
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(mn[k]) || !std::isfinite(mx[k]) || mx[k] < mn[k] || mx[k] - mn[k] > 12.0f) { return false; }
    }
    return true;
}

// ---- BK2: THE STATICS THAT WERE ASKED TO BECOME PROPS ----
// Test 15: the id went into "already swapped" before the answer was known, so a refused block was never asked again and never named again. A refusal is
// kept apart from a swap: it is asked again after kSwapAgainMs. Told: the first three refusals of a block, then every tenth.
constexpr unsigned kSwapAgainMs = 3000;
enum class SwapAsk { Try, Done, Waits };
struct SwapMemo {
    struct Row { int id = -1; bool done = false; unsigned refused = 0; unsigned long long at = 0; };
    static constexpr int kRows = 64;
    Row r[kRows];
    const Row* Find(int id) const { for (const Row& x : r) { if (id >= 0 && x.id == id) { return &x; } } return nullptr; }
    SwapAsk Ask(int id, unsigned long long now) const
    {
        const Row* x = Find(id);
        return !x ? SwapAsk::Try : x->done ? SwapAsk::Done : now - x->at < kSwapAgainMs ? SwapAsk::Waits : SwapAsk::Try;
    }
    // what came of it; returns how often this one was refused so far
    unsigned Note(int id, bool ok, unsigned long long now)
    {
        if (id < 0) { return 0; }
        Row* x = const_cast<Row*>(Find(id));
        if (!x) {   // a free row, else the oldest refusal, else the oldest
            for (Row& y : r) { if (y.id < 0) { x = &y; break; } }
            if (!x) { for (Row& y : r) { if (!y.done && (!x || y.at < x->at)) { x = &y; } } }
            if (!x) { for (Row& y : r) { if (!x || y.at < x->at) { x = &y; } } }
            *x = Row{};
            x->id = id;
        }
        x->done = ok;
        x->at = now;
        if (!ok) { ++x->refused; }
        return x->refused;
    }
    void Clear() { for (Row& x : r) { x = Row{}; } }
};
inline bool RefusalTold(unsigned n) { return n <= 3 || n % 10 == 0; }

// ---- BK1: WHAT RESTED ON A BLOCK THAT WAS TAKEN ----
// A static standing on it is looked at from below on a grid: every point of its underside, and whether something other than the taken block is right under
// that point. It keeps standing when its middle (the mean of its underside) lies between the points that are still held up - else it lost its support.
constexpr float kStackLeanM = 0.01f;      // this far outside still counts as held (the grid is coarser than the edge)
constexpr float kStackTouchM = 0.06f;     // its underside at most this far above the taken block's top
constexpr int kStackMost = 12;            // blocks that may come loose for one that was taken
constexpr int kStackGrid = 11;            // points a side
struct FootPt { float x = 0.0f, z = 0.0f; bool held = false; };
inline bool StandsWithout(const FootPt* p, int n)
{
    if (n <= 0) { return true; }          // nothing seen of it: left alone
    float cx = 0.0f, cz = 0.0f;
    for (int i = 0; i < n; ++i) { cx += p[i].x / n; cz += p[i].z / n; }
    for (int d = 0; d < 24; ++d) {        // the middle is inside their outline if some held point lies its way in every direction
        const float a = 6.2831853f * d / 24.0f, dx = std::cos(a), dz = std::sin(a);
        float most = -1e9f;
        for (int i = 0; i < n; ++i) { if (p[i].held) { most = std::fmax(most, (p[i].x - cx) * dx + (p[i].z - cz) * dz); } }
        if (most < -kStackLeanM) { return false; }
    }
    return true;
}
// a point of the outermost ring of the grid saw it: it is larger than what was looked at
inline bool StackEdge(int ix, int iz) { return ix == 0 || iz == 0 || ix == kStackGrid - 1 || iz == kStackGrid - 1; }

// a sorted result list (ascending distance), capacity n: insert (idx, d); false = not kept (full and farther than all)
inline bool InsertSorted(int* idx, float* dist, int& count, int cap, int i, float d)
{
    if (cap <= 0) { return false; }
    if (count == cap && d >= dist[count - 1]) { return false; }
    int at = count < cap ? count : cap - 1;
    while (at > 0 && dist[at - 1] > d) {
        idx[at] = idx[at - 1];
        dist[at] = dist[at - 1];
        --at;
    }
    idx[at] = i;
    dist[at] = d;
    if (count < cap) { ++count; }
    return true;
}

// P16 (round 17b): which swap list a declared static mesh is on, for the log. scope: propphys DynObjRow (0 every map's list, 1 only the levels of
// kPpDynExtraLevels, 2 ours). levelKnown: the level's name was read; onExtra: it is one of kPpDynExtraLevels.
enum class List { Game, OtherMaps, Ours, Unknown };
inline List ListOf(int scope, bool levelKnown, bool onExtra)
{
    if (scope == 2) { return List::Ours; }
    if (scope == 1) { return !levelKnown ? List::Unknown : onExtra ? List::Game : List::OtherMaps; }
    return scope == 0 ? List::Game : List::Unknown;
}
inline const char* ListText(List l)
{
    return l == List::Ours ? "OUR clutter list" : l == List::Game ? "the game's swap list" : l == List::OtherMaps ? "NOT this map's swap list - only other maps' lists have it" : "the game's swap list (the map was not read)";
}
// Why the game refused a swap of a row of OUR list, by the bootstrap's verdict on Data3.pak, which carries that list (DlvrData3State; kNoData3State = it
// could not be asked). It was a guess: "our clutter list is not installed?".
constexpr int kNoData3State = -9;
inline const char* Data3Text(int st)
{
    return st == 1 ? "our clutter list is there (Data3.pak is this build's): the game had another reason" : st == -1 ? "our clutter list is NOT there: Data3.pak is not this build's"
         : st == -2 ? "Data3.pak could not be read: our clutter list may be missing" : st == 0 ? "Data3.pak was not checked yet" : "Data3.pak's state is not known (an older bootstrap)";
}
// A log line once per object: the last N told, by pointer and id (a pointer is used again for another object).
template <int N> struct Once {
    struct Row { const void* obj = nullptr; int id = -1; } r[N];
    int at = 0;
    bool First(const void* obj, int id)
    {
        for (const Row& x : r) { if (x.obj == obj && x.id == id) { return false; } }
        r[at].obj = obj;
        r[at].id = id;
        at = (at + 1) % N;
        return true;
    }
};
}  // namespace propidx
