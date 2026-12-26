// armory_logic_test.cpp - no melee weapon of the mod's own table hangs through another one, in any order; the way in; the way out.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "bladeline_logic.h"
#include "bladeline_table.inc"
#include "armory_logic.h"

static int g_n = 0, g_bad = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_bad; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

struct P { float x, y; };
static float Cross2(P a, P b) { return a.x * b.y - a.y * b.x; }
static float PtSeg(P p, P a, P b)
{
    const P d = { b.x - a.x, b.y - a.y }, e = { p.x - a.x, p.y - a.y };
    const float l = d.x * d.x + d.y * d.y;
    float t = l > 1e-9f ? (e.x * d.x + e.y * d.y) / l : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return std::hypot(e.x - d.x * t, e.y - d.y * t);
}
static float Gap(P a, P b, P c, P d)
{
    const P ab = { b.x - a.x, b.y - a.y }, cd = { d.x - c.x, d.y - c.y };
    const float s1 = Cross2(ab, { c.x - a.x, c.y - a.y }), s2 = Cross2(ab, { d.x - a.x, d.y - a.y });
    const float s3 = Cross2(cd, { a.x - c.x, a.y - c.y }), s4 = Cross2(cd, { b.x - c.x, b.y - c.y });
    if (s1 * s2 < 0 && s3 * s4 < 0) { return 0.0f; }
    return std::fmin(std::fmin(PtSeg(a, c, d), PtSeg(b, c, d)), std::fmin(PtSeg(c, a, b), PtSeg(d, a, b)));
}
// The grip and blade as a stick from 12 cm below the grip to the tip, as it hangs. Returns the least gap between any two.
static float Least(const armory::Grid& g, const std::vector<float>& tips)
{
    std::vector<P> a, b;
    for (int i = 0; i < static_cast<int>(tips.size()); ++i) {
        const armory::Spot s = armory::At(g, i);
        const float sx = std::sin(g.lean), cy = std::cos(g.lean);
        a.push_back({ s.x - sx * 0.12f, s.y - cy * 0.12f });
        b.push_back({ s.x + sx * tips[i], s.y + cy * tips[i] });
    }
    float least = 9.0f;
    for (size_t i = 0; i < a.size(); ++i) { for (size_t j = i + 1; j < a.size(); ++j) { least = std::fmin(least, Gap(a[i], b[i], a[j], b[j])); } }
    return least;
}

int main()
{
    std::vector<float> small, big;
    for (const auto& r : kBladeRows) { (r.tipM <= 1.05f ? small : big).push_back(r.tipM); }
    CHECK(small.size() > 300 && big.size() > 5);
    std::srand(7);
    for (int run = 0; run < 400; ++run) {
        std::vector<float> one, two;
        for (int i = 0; i < 40; ++i) {
            one.push_back(small[std::rand() % small.size()]);
            two.push_back(std::rand() % 4 ? small[std::rand() % small.size()] : 1.15f);
        }
        CHECK(Least(armory::Melee(false), one) > 0.03f);   // the longest blade ends short of the grip two rows up in its own line
        CHECK(Least(armory::Melee(true), two) > 0.05f);
        for (float& t : one) { t = std::fmin(t, 0.85f); }   // nine in ten are no longer than this: a hand's width and more all round
        for (float& t : two) { t = std::fmin(t, 1.00f); }
        CHECK(Least(armory::Melee(false), one) > 0.20f);
        CHECK(Least(armory::Melee(true), two) > 0.20f);
    }
    {   // the old rack, for the test's own sake: the same blades ran through the grips above them
        armory::Grid old{ 4, 0.35f, 0.40f, 1.80f, 0.0f, 0.0f };
        std::vector<float> one(small.begin(), small.begin() + 40);
        CHECK(Least(old, one) < 0.01f);
    }
    for (bool b : { false, true }) {   // in reach: every grip between the knee and the shoulder
        const armory::Grid g = armory::Melee(b);
        for (int i = 0; i < 12; ++i) { const armory::Spot s = armory::At(g, i); CHECK(s.y > 0.35f && s.y < 1.7f && s.back >= 0.0f && s.back < 0.25f); }
        CHECK(g.lean > 0.2f && g.lean < 0.55f);
    }
    {   // all else hangs where it always hung
        const armory::Grid g = armory::Plain(true);
        const armory::Spot s = armory::At(g, 6);
        CHECK(std::fabs(s.x - 0.55f) < 1e-6f && std::fabs(s.y - 1.0f) < 1e-6f && s.back == 0.0f && g.lean == 0.0f);
        CHECK(armory::Cols(g, 1) == 1 && armory::Cols(g, 4) == 1 && armory::Cols(g, 5) == 2);
    }
    CHECK(armory::ToGo(-1.0f) == 1.0f && armory::ToGo(0.0f) == 1.0f && armory::ToGo(1.0f) == 0.0f && armory::ToGo(7.0f) == 0.0f && armory::ToGo(NAN) == 1.0f);
    for (float u = 0.0f, last = 1.0f; u <= 1.0f; u += 0.01f) { const float t = armory::ToGo(u); CHECK(t <= last); last = t; }
    {
        const float a[3] = { 0, 0, 0 }, b[3] = { 0, 5, 30 }, p[3] = { 3, 9, 20 }, q[3] = { 0, 0, -4 }, r[3] = { 3, 0, 34 };
        CHECK(std::fabs(armory::Away(p, a, b) - 3.0f) < 1e-4f && std::fabs(armory::Away(q, a, b) - 4.0f) < 1e-4f && std::fabs(armory::Away(r, a, b) - 5.0f) < 1e-4f);
        CHECK(std::fabs(armory::Away(q, a, a) - 4.0f) < 1e-4f);
    }
    CHECK(armory::FakeFirecracker("freezinggrenade") && armory::FakeFirecracker("bloodgranade") && !armory::FakeFirecracker("throwable_decoy") && !armory::FakeFirecracker("throwable_poisongrenade"));
    CHECK(armory::FakeFirecrackerId(454) && !armory::FakeFirecrackerId(armory::kFirecrackerId));
    CHECK(armory::ModelRank("throwable_decoy") < armory::ModelRank("throwable_bleedingdecoy"));
    std::printf("armory_logic_test: %d checks, %d failed\n", g_n, g_bad);
    return g_bad ? 1 : 0;
}
