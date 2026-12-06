// Portable tests for the ledge search above the hand (ledge_search_logic.h, climbing item 1, plan 2026-11-29). A fake world of
// axis-aligned boxes stands in for the engine ray: a segment hits a box only where it ENTERS it (a segment starting inside a box
// does not hit that box). Every test also checks no segment handed to the cast is longer than our Cast accepts (0.251 m).
#include "ledge_search_logic.h"

#include <cstdio>
#include <vector>

using namespace dlvr::climbing;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); } } while (0)
static bool Near(float a,float b,float e) { return std::fabs(a-b)<=e; }

struct Box { Vec3 lo, hi; };
struct FakeWorld {
    std::vector<Box> boxes;
    float longest = 0;
    int calls = 0;
    bool operator()(Vec3 from, Vec3 to, RayHit& hit)
    {
        ++calls;
        const Vec3 d = Sub(to,from);
        const float len = Length(d);
        if (len > longest) longest = len;
        hit = {};
        float bestT = 2.0f;
        int bestBox = -1;
        Vec3 bestN{};
        for (size_t b = 0; b < boxes.size(); ++b) {
            const float o[3] = { from.x, from.y, from.z }, v[3] = { d.x, d.y, d.z };
            const float lo[3] = { boxes[b].lo.x, boxes[b].lo.y, boxes[b].lo.z }, hi[3] = { boxes[b].hi.x, boxes[b].hi.y, boxes[b].hi.z };
            float tEnter = -1e9f, tExit = 1e9f;
            int axis = -1;
            float sign = 0;
            bool miss = false;
            for (int a = 0; a < 3 && !miss; ++a) {
                if (std::fabs(v[a]) < 1e-9f) {
                    if (o[a] < lo[a] || o[a] > hi[a]) miss = true;
                    continue;
                }
                float t0 = (lo[a] - o[a]) / v[a], t1 = (hi[a] - o[a]) / v[a];
                float s = -1.0f;   // entering through the lo face: outward normal -axis
                if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; s = 1.0f; }
                if (t0 > tEnter) { tEnter = t0; axis = a; sign = s; }
                if (t1 < tExit) tExit = t1;
            }
            if (miss || axis < 0 || tEnter > tExit || tEnter < 0.0f || tEnter > 1.0f) continue;   // tEnter < 0 = starts inside
            if (tEnter < bestT) {
                bestT = tEnter; bestBox = static_cast<int>(b);
                bestN = { axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f };
            }
        }
        if (bestBox < 0) return false;
        hit.hit = true; hit.staticSurface = true; hit.objectId = static_cast<uint64_t>(bestBox) + 1;
        hit.point = Add(from, Mul(d, bestT)); hit.normal = bestN;
        hit.rayFrom = from; hit.rayTo = to;
        return true;
    }
};

static FakeWorld Wall(float lipY)
{
    FakeWorld w;
    w.boxes.push_back({ { -2.0f, 0.0f, -1.0f }, { 2.0f, lipY, 0.0f } });   // face at z = 0, normal (0, 0, 1)
    return w;
}
static const Vec3 kHead{ 0.0f, 1.70f, 0.50f };
static const Vec3 kInto{ 0.0f, 0.0f, -1.0f };

static HandInput HandAt(Vec3 p, uint64_t seq)
{
    HandInput h{};
    h.tracked = h.canAcquire = h.anchorValid = true;
    h.worldPos = p; h.poseSequence = seq; h.poseTimeNs = 1000000000; h.sampledAtS = 1.0;
    return h;
}

static void lip_above_hand_found()
{
    FakeWorld w = Wall(2.00f);
    const Vec3 hand{ 0.0f, 1.65f, 0.10f };
    LedgeCandidate c{};
    const AboveResult r = FindLedgeAboveHand(kHead, hand, kInto, 7, w, c);
    CHECK(r == AboveResult::Ok);
    HandInput h = HandAt(hand, 7);
    Vec3 anchor{};
    CHECK(ValidateLedge(c, h, Config{}, anchor));
    CHECK(Near(anchor.y, 2.00f, 0.01f) && Near(anchor.z, 0.0f, 0.03f));
    CHECK(Length(Sub(c.front.rayTo, c.front.rayFrom)) <= 0.251f && Length(Sub(c.top.rayTo, c.top.rayFrom)) <= 0.251f);
    CHECK(w.longest <= 0.251f);
}
static void lip_near_hand_found()
{
    FakeWorld w = Wall(2.00f);
    const Vec3 hand{ 0.0f, 1.92f, 0.10f };
    LedgeCandidate c{};
    CHECK(FindLedgeAboveHand(kHead, hand, kInto, 3, w, c) == AboveResult::Ok);
    HandInput h = HandAt(hand, 3);
    Vec3 anchor{};
    CHECK(ValidateLedge(c, h, Config{}, anchor));
    CHECK(w.longest <= 0.251f);
}
static void lip_beyond_reach_refused()
{
    FakeWorld w = Wall(2.00f);
    const Vec3 hand{ 0.0f, 1.35f, 0.10f };   // the lip 0.65 m above the hand
    LedgeCandidate c{};
    const AboveResult r = FindLedgeAboveHand(kHead, hand, kInto, 3, w, c);
    HandInput h = HandAt(hand, 3);
    Vec3 anchor{};
    CHECK(r != AboveResult::Ok || !ValidateLedge(c, h, Config{}, anchor));
    CHECK(w.longest <= 0.251f);
}
static void tall_wall_no_top()
{
    FakeWorld w = Wall(4.00f);
    LedgeCandidate c{};
    CHECK(FindLedgeAboveHand(kHead, { 0.0f, 1.65f, 0.10f }, kInto, 3, w, c) == AboveResult::NoTop);
    CHECK(w.longest <= 0.251f);
}
static void ceiling_over_top_refused()
{
    FakeWorld w = Wall(2.00f);
    w.boxes.push_back({ { -2.0f, 2.15f, -1.0f }, { 2.0f, 2.50f, 0.05f } });
    LedgeCandidate c{};
    CHECK(FindLedgeAboveHand(kHead, { 0.0f, 1.65f, 0.10f }, kInto, 3, w, c) == AboveResult::NoRoom);
    CHECK(w.longest <= 0.251f);
}
static void no_wall_no_face()
{
    FakeWorld w;
    LedgeCandidate c{};
    CHECK(FindLedgeAboveHand(kHead, { 0.0f, 1.65f, 0.10f }, kInto, 3, w, c) == AboveResult::NoFace);
    CHECK(w.longest <= 0.251f);
}
static void ledge_behind_fence_refused()
{
    FakeWorld w = Wall(2.00f);
    w.boxes.push_back({ { -2.0f, 0.0f, 0.30f }, { 2.0f, 2.50f, 0.32f } });
    LedgeCandidate c{};
    CHECK(FindLedgeAboveHand({ 0.0f, 1.70f, 0.60f }, { 0.0f, 1.65f, 0.10f }, kInto, 3, w, c) == AboveResult::NoSight);
    CHECK(w.longest <= 0.251f);
}

int main()
{
    lip_above_hand_found();
    lip_near_hand_found();
    lip_beyond_reach_refused();
    tall_wall_no_top();
    ceiling_over_top_refused();
    no_wall_no_face();
    ledge_behind_fence_refused();
    std::printf("ledge_search_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
