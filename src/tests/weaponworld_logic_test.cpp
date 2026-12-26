// weaponworld_logic_test.cpp - checks for weaponworld_logic.h (S1: every held weapon stops on the world with its own shape).
#include "../ovr2xr/bladeline_logic.h"
#include "../ovr2xr/bladeline_table.inc"
#include "../ovr2xr/gun_hulls.h"
#include "../ovr2xr/weaponworld_logic.h"
#include <cstdio>
#include <vector>

using namespace wworld;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Box { float lo[3], hi[3]; };
static std::vector<Box> g_world;
static bool Cast(void*, const float a[3], const float b[3], Hit* h)
{
    float best = 2.0f;
    for (const Box& w : g_world) {
        float t0 = -1e9f, t1 = 1e9f;
        int ax = -1;
        bool miss = false;
        for (int k = 0; k < 3 && !miss; ++k) {
            const float d = b[k] - a[k];
            if (std::fabs(d) < 1e-9f) { miss = a[k] < w.lo[k] || a[k] > w.hi[k]; continue; }
            float u = (w.lo[k] - a[k]) / d, v = (w.hi[k] - a[k]) / d;
            if (u > v) { const float x = u; u = v; v = x; }
            if (u > t0) { t0 = u; ax = k; }
            t1 = std::fmin(t1, v);
        }
        if (miss || t0 > t1 || t0 < 0.0f || t0 > 1.0f || t0 >= best || ax < 0) { continue; }   // from inside: nothing, as a one-sided mesh
        best = t0;
        h->on = true;
        for (int k = 0; k < 3; ++k) { h->p[k] = a[k] + (b[k] - a[k]) * t0; h->n[k] = 0.0f; }
        h->n[ax] = b[ax] > a[ax] ? -1.0f : 1.0f;
    }
    return best <= 1.0f;
}
static Cap g_cap[wbody::kMaxCaps];
static int g_nc = 0;
static wworld::Shape g_w;
static void Melee(const char* mesh)
{
    g_nc = 0;
    const int r = dlvr::bladeline::FindRow(mesh, kBladeRows, kBladeRowsN);
    CHECK(r >= 0);
    for (unsigned i = 0; i < kBladeRows[r].boxN; ++i) { const auto& b = kBladeBoxes[kBladeRows[r].box0 + i]; g_nc = wbody::BoxCaps(b.c, b.l, b.w, g_cap, g_nc, wbody::kMaxCaps); }
    Reduce(g_cap, g_nc, 0.03f, &g_w);
}
static void Gun(const char* mesh)
{
    g_nc = 0;
    const dlvr::GunHull* g = dlvr::FindGunHull(mesh);
    CHECK(g != nullptr);
    for (int i = 0; g && i < g->n; ++i) { const dlvr::GunHullBox& b = kGunHullBoxes[g->first + i]; g_nc = wbody::BlockCaps(b.lo, b.hi, g_cap, g_nc, wbody::kMaxCaps); }
    Reduce(g_cap, g_nc, 0.03f, &g_w);
}
static Pose At(float x, float y, float z, float pitch = 0.0f)   // the weapon turned about world X
{
    Pose p{};
    p.q[0] = std::sin(pitch / 2); p.q[3] = std::cos(pitch / 2);
    p.p[0] = x; p.p[1] = y; p.p[2] = z;
    return p;
}
static Pose Drawn(const Pose& r, const Out& o) { Pose d = r; for (int k = 0; k < 3; ++k) { d.p[k] += o.corr[k]; } return d; }
// how deep the capsules' centre lines are in the world
static float Inside(const Pose& x)
{
    float worst = 0.0f;
    for (int i = 0; i < g_nc; ++i) {
        for (int j = 0; j <= 40; ++j) {
            float l[3], q[3];
            for (int k = 0; k < 3; ++k) { l[k] = g_cap[i].a[k] + (g_cap[i].b[k] - g_cap[i].a[k]) * j / 40.0f; }
            To(x, l, q);
            for (const Box& w : g_world) {
                float d = 1e9f;
                for (int k = 0; k < 3; ++k) { d = std::fmin(d, std::fmin(q[k] - w.lo[k], w.hi[k] - q[k])); }
                worst = std::fmax(worst, d);
            }
        }
    }
    return worst;
}
constexpr float kDt = 1.0f / 72.0f;

int main()
{
    const Box floor_ = { { -5, -1, -5 }, { 5, 0, 5 } }, wall = { { -5, -1, -3 }, { 5, 3, -2 } };
    struct W { const char* mesh; bool gun; float flat; } all[] = { { "wn_sword_f", false, -1.57f }, { "wn_long_knife_a", false, -1.57f }, { "wn_rifle_a", true, 3.14f },
                                                                   { "wn_pistol_a", true, 3.14f }, { "wn_shotgun_a", true, 3.14f }, { "dlc_wn_crossbow_a", true, 3.14f } };
    for (const W& a : all) {
        if (a.gun) { Gun(a.mesh); } else { Melee(a.mesh); }
        std::printf("%s: %d capsules, %d samples, %d edges\n", a.mesh, g_nc, g_w.ns, g_w.ne);
        CHECK(g_w.ns >= 4 && g_w.ne >= 1);
        // pushed down on the floor at 0.2 .. 20 m/s: never in it, held off, free again at once, and no jump bigger than the hand's own
        for (float v : { 0.2f, 2.0f, 8.0f, 20.0f }) {
            g_world = { floor_ };
            State s{};
            float worst = 0.0f, jump = 0.0f, y = 0.8f, last = 0.8f;
            int rays = 0, n = 0;
            Out o{};
            for (; y > -0.25f; y -= std::fmin(v * kDt, 0.45f), ++n) {
                const Pose r = At(0, y, 0, a.flat);
                o = Step(s, r, g_w, Cast, nullptr, nullptr, kDt);
                worst = std::fmax(worst, Inside(Drawn(r, o)));
                rays += o.rays;
                const float now = y + o.corr[1];
                if (n) { jump = std::fmax(jump, now - last); }
                last = now;
            }
            if (worst >= 0.011f || !o.on) { std::printf("  v %.1f worst %.4f on %d corr %.3f lasty %.3f\n", v, worst, o.on, o.corr[1], last); }
            CHECK(worst < 0.011f);   // a part no sample is on, while the radius is made room for
            CHECK(o.on && last > -0.001f);
            CHECK(jump < 0.012f);
            if (v == 2.0f) { std::printf("  floor at 2 m/s: deepest %.1f mm, %.1f rays an update, upward jump %.1f mm\n", worst * 1000, 1.0f * rays / n, jump * 1000); }
            for (int i = 0; i < 12; ++i) { y += 0.08f; o = Step(s, At(0, y, 0, a.flat), g_w, Cast, nullptr, nullptr, kDt); }
            CHECK(!o.on && Len(o.corr) < 0.002f);
        }
        // a swing into the wall by the wrist alone, and along it: slides, never in
        {
            g_world = { wall };
            State s{};
            float worst = 0.0f;
            Out o{};
            for (int i = 0; i < 60; ++i) {
                const Pose r = At(0.01f * i, 1.2f, -1.75f, a.flat + 1.4f - 0.05f * i * (a.gun ? -1.0f : 1.0f));
                o = Step(s, r, g_w, Cast, nullptr, nullptr, kDt);
                worst = std::fmax(worst, Inside(Drawn(r, o)));
            }
            CHECK(worst < 0.004f);
        }
        // held still on the wall: steady to a tenth of a millimetre
        {
            g_world = { wall, floor_ };
            State s{};
            Out o{};
            float lo = 9, hi = -9;
            for (int i = 0; i < 160; ++i) {
                o = Step(s, At(0, 1.0f, -1.0f - std::fmin(0.02f * i, 1.1f), a.flat), g_w, Cast, nullptr, nullptr, kDt);
                if (i > 100) { lo = std::fmin(lo, o.corr[2]); hi = std::fmax(hi, o.corr[2]); }
            }
            CHECK(o.on && hi - lo < 0.0002f);
        }
    }
    // the corner of a wall and the floor: both hold
    {
        Melee("wn_sword_f");
        g_world = { wall, floor_ };
        State s{};
        Out o{};
        float worst = 0.0f;
        for (int i = 0; i < 80; ++i) {
            const Pose r = At(0, 0.6f - 0.012f * i, -0.6f - 0.012f * i, -1.2f);
            o = Step(s, r, g_w, Cast, nullptr, nullptr, kDt);
            worst = std::fmax(worst, Inside(Drawn(r, o)));
        }
        CHECK(worst < 0.002f && o.corr[1] > 0.05f && o.corr[2] > 0.05f);
    }
    // a 2 cm rail between two samples, chopped at 3 and 12 m/s: the edge finds it
    for (float v : { 3.0f, 12.0f }) {
        Melee("wn_sword_f");
        g_world = { { { -2, 0.9f, -0.47f }, { 2, 0.92f, -0.45f } } };
        State s{};
        Out o{};
        float worst = 0.0f, y = 1.4f;
        for (; y > 0.7f; y -= v * kDt) { const Pose r = At(0, y, 0, -1.57f); o = Step(s, r, g_w, Cast, nullptr, nullptr, kDt); worst = std::fmax(worst, Inside(Drawn(r, o))); }
        std::printf("rail at %.0f m/s: on %d corr %.3f %.3f %.3f worst %.4f\n", v, o.on, o.corr[0], o.corr[1], o.corr[2], worst);
        CHECK(o.on && o.corr[1] > 0.1f);
        CHECK(worst < 0.004f);
    }
    // drawn while standing at a wall: the weapon comes out on this side of it
    {
        Gun("wn_rifle_a");
        g_world = { wall };
        State s{};
        const float body[3] = { 0, 1.2f, -1.0f };
        const Pose r = At(0, 1.2f, -1.7f, 3.14f);   // the barrel points along -Z into the wall
        Out o{};
        for (int i = 0; i < 4; ++i) { o = Step(s, r, g_w, Cast, nullptr, body, kDt); }
        CHECK(o.corr[2] > 0.1f);
        CHECK(Inside(Drawn(r, o)) < 0.002f);
    }
    // gone round a post: free after a moment; the hand itself through the wall: never
    {
        Melee("wn_sword_f");
        const float body[3] = { 0, 1.3f, 0.3f };
        g_world = { { { -0.05f, 0.0f, -0.5f }, { 0.05f, 2.5f, -0.4f } } };
        State s{};
        Out o{};
        bool held = false;
        for (int i = 0; i < 100; ++i) {
            o = Step(s, At(-0.4f + std::fmin(0.02f * i, 0.8f), 1.2f, 0, -1.57f), g_w, Cast, nullptr, body, kDt);
            held = held || o.corr[0] < -0.15f;
        }
        CHECK(held && Len(o.corr) < 0.002f);
        g_world = { { { -5, -1, -0.5f }, { 5, 3, -0.45f } } };
        s = State{};
        Melee("wn_long_knife_a");
        for (int i = 0; i < 140; ++i) { o = Step(s, At(0, 1.3f, 0.25f - std::fmin(0.02f * i, 1.2f), 1.57f), g_w, Cast, nullptr, body, kDt); }
        CHECK(Len(o.corr) > 0.3f);
    }
    // the speed: uneven updates read the true one; none for 150 ms after a draw or a jump
    {
        Motion m{};
        const float tip[3] = { 0, 0.9f, 0 };
        float v[3];
        double ms = 0.0;
        const double gap[4] = { 3.0, 24.0, 10.0, 18.0 };
        bool early = false;
        for (int i = 0; i < 60; ++i) {
            ms += gap[i % 4];
            MotionNote(m, ms, At(static_cast<float>(ms * 0.004), 0, 0));
            const bool ok = PointVel(m, tip, v);
            if (ms < 150.0) { early = early || ok; }
            if (ms > 160.0) { CHECK(ok && std::fabs(v[0] - 4.0f) < 0.05f); }
        }
        CHECK(!early);
        ms += 14; MotionNote(m, ms, At(9, 0, 0));
        ms += 14; MotionNote(m, ms, At(9, 0, 0));
        CHECK(!PointVel(m, tip, v) && v[0] == 0.0f);
    }
    // HIT1 (test 13): a hard swing, or a run and a swing, is motion; a tracking jump, a teleport, a snap turn and a snapped hand are not
    {
        const float tip[3] = { 0, 0.5f, 0 };
        float v[3];
        // own / carry = m/s in the room / by the player (along x), dt ms an update. Is the speed known at every update after the start, and right?
        auto run = [&](float own, float carry, double dt, float* worst) {
            Motion m{};
            double ms = 0.0;
            bool all = true;
            *worst = 0.0f;
            for (int i = 0; i < 60; ++i, ms += dt) {
                const float t = static_cast<float>(ms / 1000.0);
                Frame f{ true, { carry * t, 1.6f, 0 }, std::cos(0.7f), std::sin(0.7f), { 0.1f, 1.5f, 0.2f } };
                const float g[3] = { (carry + own) * t, 1.2f, 0 };
                MotionNote(m, ms, At(g[0], 1.2f, 0), g, &f);
                if (ms <= 250.0) { continue; }
                const bool ok = PointVel(m, tip, v);
                all = all && ok;
                if (ok) { *worst = std::fmax(*worst, std::fabs(v[0] - std::fmin(kTopMps, own + carry))); }
            }
            return all;
        };
        float off = 0.0f;
        for (double dt : { 11.1, 16.7, 22.2, 30.0, 33.0 }) {
            for (float own : { 2.0f, 8.0f, 12.0f, 18.0f, 24.0f }) {
                for (float carry : { 0.0f, 5.0f, 10.0f }) { const bool ok = run(own, carry, dt, &off); CHECK(ok && off < 0.05f); }
            }
        }
        CHECK(!run(32.0f, 0.0f, 22.2, &off));      // faster than an arm: the tracking
        CHECK(!run(0.0f, 20.0f, 22.2, &off));      // faster than the player goes
        // single steps, 22 ms, out of a 5 m/s swing. who: what moves
        auto step = [&](float own, float carry, float turn, float drawn, bool frame, int* quiet) {
            Motion m{};
            double ms = 0.0;
            float x = 0.0f, a = 0.0f;
            for (int i = 0; i < 12; ++i, ms += 22.0) { x = 0.11f * i; const Frame f{ true, { 0, 1.6f, 0.4f }, 1, 0, { 0, 1.6f, 0 } }; const float g[3] = { x, 1.2f, 0 }; MotionNote(m, ms, At(x, 1.2f, 0), g, &f); }
            CHECK(PointVel(m, tip, v));
            *quiet = 0;
            for (int i = 0; i < 12; ++i, ms += 22.0) {
                if (!i) { x += own; a = carry; }
                const Frame f{ frame, { a, 1.6f, 0.4f }, std::cos(turn), std::sin(turn), { 0, 1.6f, 0 } };
                const float r[3] = { x, -0.4f, -0.4f }, g[3] = { a + r[0] * f.c + r[2] * f.s, 1.2f, 0.4f - r[0] * f.s + r[2] * f.c };
                MotionNote(m, ms, At(g[0] + drawn, 1.2f, g[2]), g, &f);
                if (PointVel(m, tip, v)) { CHECK(Len(v) <= kTopMps + 0.01f); } else { ++*quiet; }
            }
            return m.why;
        };
        int q = 0;
        step(0.294f, 0, 0, 0, true, &q);                CHECK(q == 0);                        // swing #115: 294 mm in 16 - 22 ms
        step(0.18f, 0.12f, 0, 0, true, &q);             CHECK(q == 0);                        // 8 m/s while running
        CHECK(step(0.748f, 0, 0, 0, true, &q) == Lost::Jump && q >= 6);                       // swing #121: 39 m/s
        CHECK(step(1.5f, 0, 0, 0, true, &q) == Lost::Jump && q >= 6);
        CHECK(step(0.05f, 2.0f, 0, 0, true, &q) == Lost::Carried && q >= 6);                  // a teleport
        CHECK(step(0.05f, 0, 0.785f, 0, true, &q) == Lost::Carried && q >= 6);                // a 45 deg snap turn
        CHECK(step(0.0f, 0, 0, 0.3f, true, &q) == Lost::Snap && q >= 6);                      // only the drawn hand
        CHECK(step(0.3f, 0, 0, 0, false, &q) == Lost::Unsplit && q >= 6);                     // the player's movement not readable: as before
        // why, for the log
        Motion m{};
        MotionNote(m, 0.0, At(0, 0, 0));
        CHECK(MotionWhy(m) == Lost::Start);
        for (int i = 1; i < 12; ++i) { MotionNote(m, 22.0 * i, At(0, 0, 0)); }
        CHECK(MotionWhy(m) == Lost::None);
        MotionNote(m, 600.0, At(0, 0, 0));
        CHECK(MotionWhy(m) == Lost::Gap && m.lossMs > 300.0f);
    }
    // L3: every melee weapon, swung at any speed and any frame rate, meets the head it goes through
    {
        int swings = 0, missed = 0;
        for (unsigned r = 0; r < kBladeRowsN; ++r) {
            g_nc = 0;
            for (unsigned i = 0; i < kBladeRows[r].boxN; ++i) { const auto& b = kBladeBoxes[kBladeRows[r].box0 + i]; g_nc = wbody::BoxCaps(b.c, b.l, b.w, g_cap, g_nc, wbody::kMaxCaps); }
            if (!g_nc) { continue; }
            float reach = 0.0f;
            for (int i = 0; i < g_nc; ++i) { reach = std::fmax(reach, std::fmax(Len(g_cap[i].a), Len(g_cap[i].b))); }
            for (float v : { 2.0f, 8.0f, 15.0f, 24.0f }) {   // the hand's own speed; past 25 m/s it is a tracking jump
                for (float dt : { 0.0083f, 0.0111f, 0.022f, 0.045f }) {
                    wbody::State st{};
                    wbody::Shape sh{};
                    sh.id = 5; sh.bone = 3; sh.r = 0.12f;
                    const float u = 0.8f * reach;       // the head, in the way of the weapon's outer part
                    for (float* e : { sh.a, sh.b, sh.a0, sh.b0 }) { e[0] = 0.0f; e[1] = 1.0f + kBladeRows[r].dir[1] * u; e[2] = -0.5f + kBladeRows[r].dir[2] * u; }
                    bool met = false;
                    for (float x = -1.0f; x < 1.2f && !met; x += v * dt) {
                        Pose p{};
                        p.p[0] = x + kBladeRows[r].dir[0] * -u; p.p[1] = 1.0f; p.p[2] = -0.5f; p.q[3] = 1.0f;
                        const wbody::Out o = wbody::Step(st, p, g_cap, g_nc, &sh, 1, wbody::Entry{}, dt);
                        met = o.c.on;
                    }
                    ++swings; if (!met) { ++missed; }
                }
            }
        }
        CHECK(swings > 2000 && missed == 0);
        std::printf("L3: %d swings, %d missed\n", swings, missed);
        // a bare fist past a head at 25 m/s, 22 ms an update: both ends of its way are clear
        wbody::Shape h{};
        h.r = 0.10f;
        const float a0[3] = { -0.3f, 0, 0 }, b0[3] = { -0.3f, 0, 0.1f }, a1[3] = { 0.25f, 0, 0 }, b1[3] = { 0.25f, 0, 0.1f }, up[3] = { 0, 0.5f, 0 };
        CHECK(wbody::SweepTouch(a0, b0, a1, b1, 0.06f, &h, 1) == 0);
        for (float* e : { h.a, h.b, h.a0, h.b0 }) { e[1] = 0.5f; }
        CHECK(wbody::SweepTouch(a0, b0, a1, b1, 0.06f, &h, 1) == -1 && up[1] > 0.0f);
    }
    // L4: drawn inside a wall or a body it is a ghost; out of it, it is solid
    {
        Melee("wn_long_knife_a");
        const float elbow[3] = { 0, 1.3f, 0.3f };
        g_world = { { { -5, -1, -0.5f }, { 5, 3, -0.45f } } };
        CHECK(StandsFree(At(0, 1.3f, 0.2f, 1.57f), g_w, Cast, nullptr, elbow) && StandsFree(At(0, 1.3f, 0.2f, -1.57f), g_w, Cast, nullptr, elbow));
        const bool one = StandsFree(At(0, 1.3f, -0.3f, 1.57f), g_w, Cast, nullptr, elbow), two = StandsFree(At(0, 1.3f, -0.3f, -1.57f), g_w, Cast, nullptr, elbow);
        CHECK(one != two);                                                          // at 0.15 m from the wall: pointing into it, or away
        CHECK(!StandsFree(At(0, 1.3f, -0.8f, 1.57f), g_w, Cast, nullptr, elbow));   // the hand itself through it
        wbody::Shape b{};
        b.id = 1; b.r = 0.12f;
        for (float* e : { b.a, b.b, b.a0, b.b0 }) { e[1] = 1.3f; e[2] = 0.2f; }
        CHECK(wbody::StandsIn(At(0, 1.3f, 0.2f, 1.57f), g_cap, g_nc, &b, 1) == 0 && wbody::StandsIn(At(2, 1.3f, 0.2f, 1.57f), g_cap, g_nc, &b, 1) == -1);
    }
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
