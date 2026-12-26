// balance_logic.h over every gun of gun_hulls_table.inc, and W3's holds (handpass_logic.h) on one gun of each kind.
#include "balance_logic.h"
#include "gun_hulls.h"
#include "handpass_logic.h"
#include "weaponbody_logic.h"
#include "weaponphys_logic.h"
#include "weaponphys_table.inc"
#include <cstdio>
#include <cstring>
using namespace dlvr;
static int g_n = 0, g_bad = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_bad; std::printf("FAIL %d: %s (%s)\n", __LINE__, #c, g_at); } } while (0)
static const char* g_at = "";
struct Gun { float a[wbody::kMaxCaps][3], b[wbody::kMaxCaps][3], r[wbody::kMaxCaps]; int n; float zMin, zMax; balance::Body body; };
static bool Make(const char* mesh, Gun& g)
{
    const GunHull* h = FindGunHull(mesh);
    if (!h) { return false; }
    wbody::Cap cap[wbody::kMaxCaps];
    g.n = 0; g.zMin = 9; g.zMax = -9;
    for (int i = 0; i < h->n; ++i) {
        const GunHullBox& x = kGunHullBoxes[h->first + i];
        g.n = wbody::BlockCaps(x.lo, x.hi, cap, g.n, wbody::kMaxCaps);
        g.zMin = std::fmin(g.zMin, x.lo[2]); g.zMax = std::fmax(g.zMax, x.hi[2]);
    }
    for (int k = 0; k < g.n; ++k) { std::memcpy(g.a[k], cap[k].a, 12); std::memcpy(g.b[k], cap[k].b, 12); g.r[k] = cap[k].r; }
    float kg = 0.0f;
    for (const auto& b : kWpBodies) { if (!std::strcmp(b.mesh, mesh)) { kg = b.mass; } }
    g.body = balance::FromCaps(g.a, g.b, g.r, g.n, kg);
    return kg > 0.0f;
}
static float Line(const Gun& g, const float p[3]) { float d = 9; for (int k = 0; k < g.n; ++k) { d = std::fmin(d, handpass::SegDist(p, g.a[k], g.b[k])); } return d; }

int main()
{
    const float z3[3] = {};
    for (int i = 0; i < kGunHullsN; ++i) {
        Gun g; g_at = kGunHulls[i].mesh;
        if (!Make(g_at, g)) { continue; }
        CHECK(g.body.kg > 0.0f && g.body.i > 1e-4f && g.body.com[2] > g.zMin && g.body.com[2] < g.zMax);
        CHECK(std::fabs(g.body.com[0]) < 0.03f);
        // held at every place along it: it settles, less than the limit, and the heavy end is the one that sinks
        for (float z = g.zMin; z <= g.zMax; z += 0.1f) {
            balance::Sway s; const float arm[3] = { 0, 0, g.body.com[2] - z };
            float over = 0.0f;
            for (int t = 0; t < 400; ++t) { balance::SwayStep(s, g.body, arm, z3, false, 0.011f); over = std::fmax(over, balance::Len(s.th)); }
            const float rest = std::fmin(balance::kSwayMax, g.body.kg * 9.81f * std::fabs(arm[2]) / balance::kWristNm);
            CHECK(std::fabs(balance::Len(s.th) - rest) < 0.01f && balance::Len(s.w) < 0.02f && over < rest * 1.15f + 0.002f);
            float m[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
            balance::TurnAbout(m, z3, s.th);
            const float tipY = m[6] * arm[2];
            CHECK(std::fabs(arm[2]) < 0.01f || tipY < 0.0f);
            for (int t = 0; t < 200; ++t) { balance::SwayStep(s, g.body, arm, z3, true, 0.011f); }
            CHECK(balance::Len(s.th) < 0.005f);          // the second hand on it: back to where the hands hold it
        }
        // W4: by the barrel the stock hits with more behind it than a fist, never with more than the gun and the arm; at the end less than at the balance point
        const float barrel[3] = { 0, 0, g.zMax - 0.10f }, stock[3] = { 0, 0, g.zMin }, grip[3] = {}, muzzle[3] = { 0, 0, g.zMax };
        const float ms = balance::MassAt(g.body, barrel, stock, 1.0f), mm = balance::MassAt(g.body, grip, muzzle, 1.0f), mc = balance::MassAt(g.body, barrel, g.body.com, 1.0f);
        CHECK(ms > 1.0f && ms <= g.body.kg + 1.0f && mm > 1.0f && mm <= g.body.kg + 1.0f && mc >= ms - 1e-4f);
    }
    // ---- W3 point 7: one gun of each kind through the holds ----
    const struct { const char* mesh; int type; } kinds[] = { { "wn_rifle_a", 21 }, { "wn_submachine_a", 18 }, { "wn_shotgun_b", 24 }, { "wn_shotgun_a", 24 },
                                                             { "wn_pistol_a", 18 }, { "wn_revolver_schofield", 18 }, { "wn_crossbow_f", 37 } };
    for (const auto& kd : kinds) {
        Gun g; g_at = kd.mesh;
        CHECK(Make(kd.mesh, g));
        float front[3] = { 0, 0, g.zMax * 0.7f }, trig[3] = {}, by = 9.0f;
        for (float y = -0.05f; y < 0.15f; y += 0.005f) { const float p[3] = { 0, y, front[2] }; const float d = Line(g, p); if (d < by) { by = d; front[1] = y; } }
        // the gun at some place in the world; right hand at the trigger grip, left on the front
        float W[12] = { 1,0,0,2.0f, 0,1,0,1.4f, 0,0,1,-3.0f }, L[12] = { 0,0,1,0, 0,1,0,0, -1,0,0,0 }, rel[12], out[12];
        L[3] = 2.0f + front[0]; L[7] = 1.4f + front[1]; L[11] = -3.0f + front[2];
        const bool two = handpass::TwoHanded(kd.type);
        CHECK(Line(g, front) <= handpass::kOnItM);                               // the hand there is on the gun
        if (two) { CHECK(handpass::Decide(kd.type, false, false, Line(g, front), handpass::SegDist(front, trig, trig), 0.2f) == handpass::Press::OnIt); }
        CHECK(handpass::Keep(L, W, rel) && handpass::Place(L, rel, out));        // the trigger hand lets go: the gun has not moved
        float e = 0; for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(out[k] - W[k])); }
        CHECK(e < 1e-5f);
        const float far_ = handpass::SegDist(front, trig, trig);
        CHECK(far_ > handpass::kGripM);                                          // a body hold: the trigger is dead
        CHECK(handpass::Decide(kd.type, true, false, 0.02f, 0.05f, 0.2f) == handpass::Press::Take);      // either hand back on the grip: it fires again
        CHECK(handpass::Decide(kd.type, true, false, 0.05f, 0.25f, 0.2f) == handpass::Press::OnIt);      // elsewhere: the second body hold
        // two body holds: the second hand's place follows that hand
        const float hand[3] = { L[3], L[7], L[11] }, at[3] = { W[3], W[7] + 0.02f, W[11] + g.zMin * 0.5f }, to[3] = { at[0] + 0.1f, at[1] - 0.05f, at[2] };
        float th[3]; CHECK(balance::SteerTurn(hand, at, to, 1.0f, th));
        float M[12]; std::memcpy(M, W, sizeof(M)); balance::TurnAbout(M, hand, th);
        const float l[3] = { at[0] - W[3], at[1] - W[7], at[2] - W[11] }; float now[3], u[3], v[3];
        for (int r = 0; r < 3; ++r) { now[r] = M[4 * r] * l[0] + M[4 * r + 1] * l[1] + M[4 * r + 2] * l[2] + M[4 * r + 3]; u[r] = now[r] - hand[r]; v[r] = to[r] - hand[r]; }
        CHECK(std::fabs(balance::Dot(u, v) / (balance::Len(u) * balance::Len(v)) - 1.0f) < 1e-4f);
        float th2[3]; CHECK(!balance::SteerTurn(hand, hand, to, 1.0f, th2));
        // W4: the same gun as a club: a swing hits, a walk or a push does not
        const float barrel[3] = { 0, front[1], front[2] }, stock[3] = { 0, 0, g.zMin };
        CHECK(balance::ClubOf(g.body, barrel, stock, 7.0f, 3.0f, 3.0f, 1.0f).hit && !balance::ClubOf(g.body, barrel, stock, 2.5f, 0.5f, 0.5f, 1.0f).hit);
        const balance::Club walk = balance::ClubOf(g.body, barrel, stock, 5.0f, 5.0f, 0.3f, 1.0f);
        CHECK(!walk.hit && walk.mps < 0.5f);
        const balance::Club c = balance::ClubOf(g.body, barrel, stock, 7.0f, 3.0f, 3.0f, 1.0f);
        std::printf("%-22s %.1f kg, balance %+.2f m, held at %+.2f m: sinks %.0f deg | by the front, the back end at 7 m/s: %.2f kg, %.0f J\n", kd.mesh, g.body.kg, g.body.com[2], front[2],
                    std::fmin(balance::kSwayMax, g.body.kg * 9.81f * std::fabs(g.body.com[2] - front[2]) / balance::kWristNm) * 57.3f, c.kg, 0.5f * c.kg * 49.0f);
    }
    // a fast hand, gaps, bad numbers: never past the limit, never not a number
    g_at = "limits";
    {
        Gun g; Make("wn_shotgun_b", g); balance::Sway s; const float arm[3] = { 0.1f, 0.0f, -0.3f };
        for (int t = 0; t < 3000; ++t) {
            const float acc[3] = { (t % 7) * 90.0f - 270.0f, (t % 5) * 60.0f - 120.0f, (t % 3) * 200.0f };
            balance::SwayStep(s, g.body, arm, acc, false, 0.002f + 0.004f * (t % 20));
            CHECK(std::isfinite(balance::Len(s.th)) && balance::Len(s.th) <= balance::kSwayMax + 1e-4f);
        }
        const float bad[3] = { NAN, 0, 0 };
        balance::SwayStep(s, g.body, bad, z3, false, 0.01f); CHECK(balance::Len(s.th) == 0.0f);
        balance::SwayStep(s, g.body, arm, bad, false, 0.01f); CHECK(std::isfinite(balance::Len(s.th)));
        CHECK(balance::FromCaps(g.a, g.b, g.r, 0, 3.0f).kg == 0.0f && balance::FromCaps(g.a, g.b, g.r, g.n, 0.0f).kg == 0.0f);
        CHECK(!balance::ClubOf(g.body, z3, arm, NAN, 0, 0, 1.0f).hit);
    }
    std::printf("balance_logic: %d checks, %d failed\n", g_n, g_bad);
    return g_bad != 0;
}
