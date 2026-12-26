// solids_logic_test.cpp - N2: a hand and a gun against the solids a prop really has.
#include "../ovr2xr/propopen_logic.h"
#include "../ovr2xr/solids_logic.h"
#include <chrono>
#include <cstdio>
#include <initializer_list>
using namespace solids;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int Of(const char* mesh, Solid out[kSolidsMax], V3 at = {}, Q q = {})
{
    popen::Box b[popen::kMaxBoxes];
    const popen::Container* c = nullptr;
    const int n = popen::Fit(mesh, 0.0f, b, &c);
    for (int i = 0; i < n; ++i) { out[i] = Solid{}; out[i].c = Add(at, Rot(q, b[i].c)); out[i].q = MulQ(q, b[i].q); out[i].half = b[i].half; }
    return n;
}
// A gun held by its grip, the barrel down: two capsules. y = the muzzle's height over the bucket's floor plate.
struct Gun { const char* name; float barrel, grip, r; };
static int Parts(const Gun& g, float x, float y, float z, Cap out[2])
{
    out[0] = { { x, y + g.r, z }, { x, y + g.barrel, z }, g.r };
    out[1] = { { x, y + g.barrel, z }, { x + g.grip, y + g.barrel, z }, g.r };
    return 2;
}

int main()
{
    static_assert(popen::kMaxBoxes == kSolidsMax, "room");
    // ---- one answer by name, whatever the case and the ending; every row of PROPS' table is found, and no row is split ----
    {
        Solid s[kSolidsMax];
        CHECK(Of("bucket_a", s) == 11 && Of("BUCKET_A.msh", s) == 11 && Of("tire_a.msh", s) == 10 && Of("tire_b", s) == 36);
        CHECK(Of("bucket", s) == 0 && Of("", s) == 0 && Of(nullptr, s) == 0 && Of("barrel_a", s) == 0 && !popen::HasFit("barrel_a") && popen::HasFit("cafe_table_a"));
        int rows = 0, meshes = 0;
        for (const popen::Row& r : popen::Rows()) { if (!r.c) { rows += r.n; ++meshes; CHECK(r.n <= popen::kMaxBoxes && popen::FindRow(r.mesh, true) == &r); } }
        CHECK(rows == static_cast<int>(sizeof(popen::kShapeBoxes) / sizeof(popen::kShapeBoxes[0])));
        std::printf("%d meshes with fitting boxes, %d with a container's row\n", meshes, static_cast<int>(popen::Rows().size()) - meshes);
    }
    // ---- a pistol and an SMG go into bucket_a and bucket_b, the hand at 1 m/s: no stop before the floor. The plain cylinder stops them at the rim ----
    for (const char* mesh : { "bucket_a", "bucket_b" }) {
        for (const Gun& g : { Gun{ "pistol", 0.19f, 0.10f, 0.017f }, Gun{ "SMG", 0.36f, 0.12f, 0.028f } }) {
            for (float hz : { 45.0f, 90.0f, 120.0f }) {
                Solid s[kSolidsMax];
                const int ns = Of(mesh, s);
                Memory m;
                float stopped = -1.0f, top = 0.0f;
                for (float y = 0.60f; y > 0.0f; y -= 1.0f / hz) {
                    Cap c[2];
                    const V3 v[2] = { { 0.0f, -1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } };
                    const int nt = Parts(g, -0.03f, y, 0.01f, c);
                    const Hit h = Meet(m, mesh, s, ns, c, v, nt);
                    if (h.on) { stopped = y; top = h.n.y; break; }
                }
                const float floorY = popen::Find(mesh)->floor[1];
                if (stopped > floorY + 0.012f || stopped < 0.0f || top <= 0.9f) { std::printf("%s into %s at %.0f Hz stops at %.3f (floor %.3f), face up %.2f\n", g.name, mesh, hz, stopped, floorY, top); }
                CHECK(stopped >= floorY - 1.0f / hz && stopped <= floorY + 0.012f && top > 0.9f);
                Solid plain;
                plain.c = { 0.0f, 0.18f, 0.0f };
                plain.half = { 0.18f, 0.18f, 0.18f };
                plain.round = true;
                Memory none;
                Cap c[2];
                Parts(g, -0.03f, 0.30f, 0.01f, c);
                CHECK(Meet(none, mesh, &plain, 1, c, nullptr, 2).on);
            }
        }
    }
    // ---- a hand pressed on a bucket's wall, at every rate and speed, from outside and from inside: it stays on the side it came from, 15 cm deep ----
    for (int inside = 0; inside < 2; ++inside) {
        for (float hz : { 45.0f, 72.0f, 120.0f }) {
            for (float sp : { 0.3f, 1.0f, 2.0f }) {
                Solid s[kSolidsMax];
                const int ns = Of("bucket_a", s);
                Memory m;
                float worst = 1e9f, deep = 0.0f;
                const float dir = inside ? 1.0f : -1.0f;
                for (float go = 0.0f; go < 0.30f; go += sp / hz) {
                    const float x = inside ? go - 0.05f : 0.30f - go;                 // along +x: wall 0 faces it
                    const Cap c = { { x, 0.18f, -0.02f }, { x, 0.18f, 0.02f }, 0.03f };
                    const V3 v = { dir * sp, 0.0f, 0.0f };
                    const Hit h = Meet(m, s, s, ns, &c, &v, 1);
                    if (!h.on) { continue; }
                    worst = std::fmin(worst, -dir * h.n.x);
                    const float drawn = x + h.n.x * h.pen;
                    deep = std::fmax(deep, inside ? drawn - 0.13f : 0.185f - drawn);   // the palm's middle stays 3 cm off the wall it came to
                }
                if (worst < 0.9f || deep > 0.012f) { std::printf("%s, %.0f Hz, %.1f m/s: face %.2f, %.0f mm too deep\n", inside ? "from inside" : "from outside", hz, sp, worst, deep * 1e3f); }
                CHECK(worst > 0.9f && deep < 0.012f);
            }
        }
    }
    // ---- a hand that slides once round the outside, 4 cm into it: never inside, never let go, no jump ----
    {
        Solid s[kSolidsMax];
        const int ns = Of("bucket_a", s);
        Memory m;
        int lost = 0, inward = 0;
        float jump = 0.0f;
        V3 was;
        for (int i = 0; i <= 720; ++i) {
            const float a = 6.2831853f * i / 720.0f;
            const V3 p = { 0.155f * std::cos(a), 0.18f, 0.155f * std::sin(a) }, t = { -std::sin(a), 0.0f, std::cos(a) };
            const Cap c = { p, p, 0.03f };
            const V3 v = Add(Mul(t, 0.5f), i ? V3{} : Mul(p, -3.0f));
            const Hit h = Meet(m, s, s, ns, &c, &v, 1);
            if (!h.on) { ++lost; continue; }
            inward += Dot(h.n, p) < 0.0f;
            const V3 drawn = Add(p, Mul(h.n, h.pen));
            if (i) { jump = std::fmax(jump, Len(Sub(drawn, was))); }
            was = drawn;
        }
        std::printf("a hand round the bucket, pressed 4 cm in: lost %d, inward %d, biggest move %.1f mm in 1.4 mm steps\n", lost, inward, jump * 1e3f);
        CHECK(lost == 0 && inward == 0 && jump < 0.020f);
    }
    // ---- a hand through a tyre's hole and between a chair's legs meets nothing; on the tread and on a leg it does ----
    {
        Solid s[kSolidsMax];
        int ns = Of("tire_a", s);
        const popen::ShapeRing& r = popen::kShapeRings[0];
        Memory m;
        Cap c = { { r.c[0] - 0.3f, r.c[1], r.c[2] }, { r.c[0] + 0.1f, r.c[1], r.c[2] }, 0.05f };
        CHECK(!Meet(m, s, s, ns, &c, nullptr, 1).on);
        c = { { r.c[0], r.c[1] + 0.27f, r.c[2] }, { r.c[0], r.c[1] + 0.30f, r.c[2] }, 0.03f };
        m = Memory{};
        CHECK(Meet(m, s, s, ns, &c, nullptr, 1).on);
        ns = Of("furniture_chair_aluminium_a", s);
        c = { { -0.1f, 0.2f, 0.6f }, { 0.1f, 0.2f, 0.0f }, 0.04f };
        m = Memory{};
        CHECK(!Meet(m, s, s, ns, &c, nullptr, 1).on);
        // the palm: on the seat rail, not in the air of the whole box
        V3 on;
        const float g = Nearest(s, ns, { 0.36f, 0.455f, 0.0f }, &on);
        CHECK(g > 0.02f && g < 0.07f && std::fabs(on.x - 0.315f) < 0.01f);
    }
    // ---- a blade's line into a bucket from above: the floor, not the plain cylinder's lid; its wall is a wall thick ----
    {
        Solid s[kSolidsMax];
        const V3 at = { 4.0f, 2.0f, -7.0f };
        const Q q = { 0.0f, 0.19867f, 0.0f, 0.98007f };   // 23 degrees about the upright
        const int ns = Of("bucket_a", s, at, q);
        V3 p, n;
        float th = 0.0f;
        CHECK(Line(s, ns, Add(at, { 0.0f, 0.5f, 0.0f }), Add(at, { 0.0f, -0.1f, 0.0f }), &p, &n, &th) && std::fabs(p.y - 2.017f) < 0.003f && n.y > 0.99f);
        CHECK(!Line(s, ns, Add(at, { 0.0f, 0.5f, 0.0f }), Add(at, { 0.0f, 0.2f, 0.0f }), &p, &n, &th));
        CHECK(Line(s, ns, Add(at, { 0.4f, 0.2f, 0.0f }), Add(at, { 0.0f, 0.2f, 0.0f }), &p, &n, &th) && th < 0.03f && n.x > 0.8f);
    }
    // ---- what it costs ----
    for (const char* mesh : { "bucket_a", "tire_a", "tire_b" }) {
        Solid s[kSolidsMax];
        const int ns = Of(mesh, s);
        Cap c[12];
        for (int k = 0; k < 12; ++k) { const float x = 0.2f + 0.01f * k; c[k] = { { x, 0.2f, 0.0f }, { x, 0.25f, 0.0f }, 0.02f }; }
        const auto t0 = std::chrono::steady_clock::now();
        float sum = 0.0f;
        popen::Box b[popen::kMaxBoxes];
        const popen::Container* cc = nullptr;
        for (int i = 0; i < 2000; ++i) { Memory m; c[0].a.x += 1e-6f; sum += Meet(m, s, s, ns, c, nullptr, 12).pen; sum += static_cast<float>(popen::Fit(mesh, 0.0f, b, &cc)); }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000.0;
        std::printf("%-9s %2d boxes against a weapon of 12 parts: %.1f us%s\n", mesh, ns, us, sum < 0.0f ? "?" : "");
        CHECK(us < 1000.0);
    }
    std::printf("solids_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
