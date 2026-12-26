// weaponbody_logic_test.cpp - checks for weaponbody_logic.h (W1: a held weapon stops on a body).
#include "../ovr2xr/bladeline_logic.h"
#include "../ovr2xr/bladeline_table.inc"
#include "../ovr2xr/weaponbody_logic.h"
#include <chrono>
#include <cstdio>
#include <initializer_list>

using namespace wbody;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Cap g_cap[kMaxCaps];
static int g_nc = 0;
static void Load(const char* mesh)
{
    g_nc = 0;
    const int r = dlvr::bladeline::FindRow(mesh, kBladeRows, kBladeRowsN);
    CHECK(r >= 0);
    for (unsigned i = 0; i < kBladeRows[r].boxN; ++i) {
        const auto& b = kBladeBoxes[kBladeRows[r].box0 + i];
        g_nc = BoxCaps(b.c, b.l, b.w, g_cap, g_nc, kMaxCaps);
    }
}
static Shape Ball(int bone, float x, float y, float z, float r)
{
    Shape s{};
    s.id = 1; s.bone = bone; s.r = r;
    s.a[0] = s.b[0] = s.a0[0] = s.b0[0] = x; s.a[1] = s.b[1] = s.a0[1] = s.b0[1] = y; s.a[2] = s.b[2] = s.a0[2] = s.b0[2] = z;
    return s;
}
static Shape Limb(int bone, float x0, float y0, float z0, float x1, float y1, float z1, float r)
{
    Shape s = Ball(bone, x0, y0, z0, r);
    s.b[0] = s.b0[0] = x1; s.b[1] = s.b0[1] = y1; s.b[2] = s.b0[2] = z1;
    return s;
}
// the blade.s real line (it leans 10.8 deg off Holder +Y) along world -Z, turned about world X by pitch
static Pose At(float x, float y, float z, float pitch = 0.0f)
{
    Pose p{};
    const float a = -1.7595690f + pitch;
    p.q[0] = std::sin(a / 2); p.q[3] = std::cos(a / 2);
    p.p[0] = x; p.p[1] = y; p.p[2] = z;
    return p;
}
static float Depth(const Pose& p, const Shape* s, int n)
{
    State e{};
    Contact c{};
    float raw = 0.0f;
    Deepest(p, g_cap, g_nc, s, n, e, 1.0f, &c, &raw);
    return raw;
}
static const Entry kNo{};
constexpr float kDt = 1.0f / 72.0f;

int main()
{
    // the matrix reader and the rotation agree
    {
        const float m[12] = { 0, 0, 1, 4, 1, 0, 0, 5, 0, 1, 0, 6 };
        Pose p;
        FromM34(m, &p);
        const float v[3] = { 1, 2, 3 };
        float o[3];
        Rot(p.q, v, o);
        CHECK(std::fabs(o[0] - 3) < 1e-4f && std::fabs(o[1] - 1) < 1e-4f && std::fabs(o[2] - 2) < 1e-4f && p.p[2] == 6);
    }
    Load("wn_sword_f");
    CHECK(g_nc >= 5 && g_nc <= 16);
    {   // the capsules end at the blade's real tip (0.865 m along its line) and edge
        float far = 0.0f;
        for (int i = 0; i < g_nc; ++i) { far = std::fmax(far, Len(g_cap[i].b) + g_cap[i].r); far = std::fmax(far, Len(g_cap[i].a) + g_cap[i].r); }
        std::printf("wn_sword_f: %d capsules, the furthest point %.3f m from the Holder\n", g_nc, far);
        CHECK(far > 0.84f && far < 0.93f);
    }
    // a chop down on a horizontal forearm (the thinnest limb) at 1 .. 25 m/s and three frame rates: never inside, always above
    const float speeds[] = { 0.05f, 0.5f, 1.0f, 3.0f, 8.0f, 15.0f, 25.0f };
    const float rates[] = { 90.0f, 72.0f, 30.0f };
    for (float v : speeds) {
        for (float hz : rates) {
            const Shape arm = Limb(6, -0.3f, 1.0f, -0.5f, 0.3f, 1.0f, -0.5f, 0.0446f);
            State s{};
            float y = 1.3f, worst = 0.0f;
            Out o{};
            bool held = false;
            for (int i = 0; i < 4000 && y > 0.95f; ++i) {
                if (i) { y -= std::fmin(v / hz, 0.45f); }
                o = Step(s, At(0, y, 0), g_cap, g_nc, &arm, 1, kNo, 1.0f / hz);
                Pose d = At(o.corr[0], y + o.corr[1], o.corr[2]);
                worst = std::fmax(worst, Depth(d, &arm, 1));
                held = held || o.c.on;
            }
            if (y > 0.4f) { CHECK(held); CHECK(o.corr[1] > 0.0f); }
            CHECK(worst < 0.002f);
        }
    }
    // a swing: the hand still, the wrist turning through the arm at 20 rad/s (the tip at 17 m/s)
    {
        const Shape arm = Limb(6, -0.3f, 1.0f, -0.6f, 0.3f, 1.0f, -0.6f, 0.0446f);
        State s{};
        float worst = 0.0f;
        Out o{};
        for (int i = 0; i < 9; ++i) {
            const float a = 0.9f - 20.0f * kDt * i;
            o = Step(s, At(0, 1.0f, 0, a), g_cap, g_nc, &arm, 1, kNo, kDt);
            Pose d = At(o.corr[0], 1.0f + o.corr[1], o.corr[2], a);
            worst = std::fmax(worst, Depth(d, &arm, 1));
        }
        CHECK(worst < 0.002f);
        CHECK(Len(o.corr) > 0.0f);
    }
    // rest on it and lean: the correction = how far the hand went in; back out: free at once
    {
        const Shape sh = Limb(4, -0.2f, 1.0f, -0.4f, 0.2f, 1.0f, -0.4f, 0.0685f);
        State s{};
        Step(s, At(0, 1.2f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        float y = 1.2f;
        Out o{};
        while (y > 0.95f) { y -= 0.005f; o = Step(s, At(0, y, 0), g_cap, g_nc, &sh, 1, kNo, kDt); }
        const float held = y + o.corr[1];
        for (int i = 0; i < 200; ++i) { o = Step(s, At(0, y, 0), g_cap, g_nc, &sh, 1, kNo, kDt); }
        CHECK(o.c.on && std::fabs(y + o.corr[1] - held) < 0.004f);   // it rests: no creep over 200 updates
        while (y < held + 0.05f) { y += 0.005f; o = Step(s, At(0, y, 0), g_cap, g_nc, &sh, 1, kNo, kDt); }
        CHECK(!o.c.on && Len(o.corr) < 1e-3f);
    }
    // drag across the chest: it slides with the hand, it does not stick
    {
        Shape b[2] = { Ball(2, -0.10f, 1.0f, -0.45f, 0.11f), Ball(1, 0.10f, 1.0f, -0.45f, 0.11f) };
        State s{};
        Step(s, At(-0.10f, 1.3f, 0), g_cap, g_nc, b, 2, kNo, kDt);
        float y = 1.3f, x = -0.10f;
        Out o{};
        while (y > 1.06f) { y -= 0.01f; o = Step(s, At(x, y, 0), g_cap, g_nc, b, 2, kNo, kDt); }
        float lag = 0.0f;
        while (x < 0.10f) { x += 0.005f; o = Step(s, At(x, y, 0), g_cap, g_nc, b, 2, kNo, kDt); lag = std::fmax(lag, std::fabs(o.corr[0])); CHECK(o.c.on); }
        std::printf("drag across two balls 20 cm: the blade lags the hand by at most %.3f m\n", lag);
        CHECK(lag < 0.09f);
        while (x < 0.5f) { x += 0.01f; o = Step(s, At(x, y, 0), g_cap, g_nc, b, 2, kNo, kDt); }
        CHECK(Len(o.corr) < 1e-3f);   // off the end: with the hand again
    }
    // drawn inside a body: no jump, out at kLetOutMps
    {
        const Shape sh = Ball(0, 0, 1.0f, -0.4f, 0.15f);
        State s{};
        Out o = Step(s, At(0, 1.05f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        CHECK(o.reset && Len(o.corr) == 0.0f && o.leftIn > 0.05f);
        float prev = 0.0f, most = 0.0f;
        for (int i = 0; i < 60; ++i) {
            o = Step(s, At(0, 1.05f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
            most = std::fmax(most, Len(o.corr) - prev);
            prev = Len(o.corr);
        }
        CHECK(most < 2.5f * kLetOutMps * kDt);
        CHECK(o.leftIn < 0.002f && prev > 0.05f);
    }
    // a thrust the tip model lets in goes in by its depth; the same thrust without it stops; after it the blade is let out
    {
        const Shape sh = Ball(2, 0, 1.0f, -1.3f, 0.12f);
        for (int pass = 0; pass < 2; ++pass) {
            Entry e{};
            e.on = pass == 0;
            e.tip[1] = 0.8498f; e.tip[2] = 0.1624f; e.axis[1] = 0.9822f; e.axis[2] = 0.1876f; e.depth = 0.15f;
            State s{};
            float z = 0.0f;
            const float y = 1.0f;
            Out o = Step(s, At(0, y, z), g_cap, g_nc, &sh, 1, e, kDt);
            for (int i = 0; i < 12; ++i) { z -= 3.5f * kDt; o = Step(s, At(0, y, z), g_cap, g_nc, &sh, 1, e, kDt); }
            if (pass == 0) { CHECK(o.leftIn > 0.05f && o.leftIn < 0.16f); } else { CHECK(o.leftIn < 0.002f && Len(o.corr) > 0.02f); }
            for (int i = 0; i < 30; ++i) { o = Step(s, At(0, y, z), g_cap, g_nc, &sh, 1, kNo, kDt); }
            CHECK(o.leftIn < 0.002f);
        }
    }
    // an enemy walking into a still blade pushes it back with the hand
    {
        State s{};
        Shape sh = Ball(2, 0, 1.0f, -1.3f, 0.12f);
        Step(s, At(0, 1.0f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        Out o{};
        float worst = 0.0f;
        for (int i = 0; i < 20; ++i) {
            for (int k = 0; k < 3; ++k) { sh.a0[k] = sh.b0[k] = sh.a[k]; }
            sh.a[2] += 0.02f; sh.b[2] = sh.a[2];
            o = Step(s, At(0, 1.0f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
            worst = std::fmax(worst, Depth(At(o.corr[0], 1.0f + o.corr[1], o.corr[2]), &sh, 1));
        }
        CHECK(worst < 0.002f && Len(o.corr) > 0.02f);
    }
    // a body that appears around the blade (a fall: other shapes) lets it out, it does not fling it
    {
        Shape sh = Ball(101, 0, 1.0f, -0.5f, 0.15f);
        State s{};
        Step(s, At(0, 1.05f, 0), g_cap, g_nc, &sh, 0, kNo, kDt);
        sh.fresh = true;
        Out o = Step(s, At(0, 1.05f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        sh.fresh = false;
        CHECK(Len(o.corr) < 0.002f);
        o = Step(s, At(0, 1.05f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        CHECK(Len(o.corr) > 0.0f && Len(o.corr) < 2.5f * kLetOutMps * kDt);
    }
    // M7: so does a hand that leaps while the weapon is held back (0.7 m in one update: a new hold, lost tracking): it is no way through
    {
        const Shape sh = Limb(4, -0.4f, 1.0f, -0.4f, 0.4f, 1.0f, -0.4f, 0.07f);
        State s{};
        float y = 1.3f;
        Out o{};
        for (int i = 0; i < 20; ++i) { if (y > 0.95f) { y -= 0.03f; } o = Step(s, At(0, y, 0), g_cap, g_nc, &sh, 1, kNo, kDt); }
        CHECK(Len(o.corr) > 0.02f);
        o = Step(s, At(0, y - 0.7f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        CHECK(!o.reset && Depth(At(o.corr[0], y - 0.7f + o.corr[1], o.corr[2]), &sh, 1) < 0.003f && y - 0.7f + o.corr[1] > 0.95f);
    }
    // a jump of the hand starts again; a hand pulled 1 m through does not hold the weapon for ever
    {
        Shape wall[40];            // a floor of bars: the hand is under it, there is no way round
        for (int i = 0; i < 40; ++i) { wall[i] = Limb(4, -3.0f, 1.0f, -2.5f + 0.12f * i, 3.0f, 1.0f, -2.5f + 0.12f * i, 0.07f); }
        const Shape& sh = wall[17];
        State s{};
        Step(s, At(0, 1.3f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        Out o = Step(s, At(0, 5.0f, 0), g_cap, g_nc, &sh, 1, kNo, kDt);
        CHECK(o.reset && Len(o.corr) == 0.0f);
        s = State{};
        float y = 1.3f;
        for (int i = 0; i < 400; ++i) { if (y > -0.2f) { y -= 0.05f; } o = Step(s, At(0, y, 0), g_cap, g_nc, wall, 40, kNo, kDt); }
        std::printf("no way round (a floor of bars): stays, held back %.2f m\n", Len(o.corr));
        CHECK(y + o.corr[1] > 1.0f && Len(o.corr) > 0.5f);          // M7: no way round: it stays on its side, for ever
        while (y < 1.3f) { y += 0.05f; o = Step(s, At(0, y, 0), g_cap, g_nc, wall, 40, kNo, kDt); }
        CHECK(Len(o.corr) < 1e-3f);
    }
    // M7: the hand takes the weapon past a standing body, through its middle and beside it, at several speeds, frame rates and turns: at no moment is the
    // drawn weapon in the body, between two updates either, and it is back in the hand soon after
    {
        Shape b[kMaxShapes];
        int n = 0;
        b[n++] = Ball(0, 0, 1.0f, -0.6f, 0.15f);
        b[n++] = Ball(1, 0, 1.2f, -0.6f, 0.12f);
        b[n++] = Ball(2, 0, 1.4f, -0.6f, 0.11f);
        b[n++] = Ball(3, 0, 1.72f, -0.6f, 0.13f);
        b[n++] = Limb(4, 0.19f, 1.45f, -0.6f, 0.22f, 1.15f, -0.6f, 0.0685f);
        b[n++] = Limb(5, -0.19f, 1.45f, -0.6f, -0.22f, 1.15f, -0.6f, 0.0685f);
        b[n++] = Limb(6, 0.10f, 0.95f, -0.6f, 0.12f, 0.10f, -0.6f, 0.08f);
        b[n++] = Limb(7, -0.10f, 0.95f, -0.6f, -0.12f, 0.10f, -0.6f, 0.08f);
        const int idx[6] = { 0, 1, 2, 3, 4, -1 };
        n = AddLinks(idx, b, n, kMaxShapes);
        float longest = 0.0f, most = 0.0f;
        int runs = 0, never = 0, in = 0;
        for (float h : { 0.5f, 0.9f, 1.2f, 1.5f }) for (float v : { 2.0f, 8.0f, 14.0f }) for (float hz : { 90.0f, 40.0f }) for (float tilt : { 0.0f, 0.6f, 1.4f }) for (int way = 0; way < 2; ++way) {
            State s{};
            const float from = way ? -0.8f : -1.9f, to = way ? 0.8f : 0.1f;   // way 0: front to back, way 1: from the side
            float g = from, back = 0.0f, worst = 0.0f;
            Pose was{};
            for (int i = 0; i < 400; ++i) {
                if (i > 2) { g = std::fmin(to, g + v / hz); }
                const float x = way ? g : 0.03f, z = way ? -0.45f : -g - 1.2f;
                const Pose real = At(x, h, z, tilt);
                if (i == 0 && StandsIn(real, g_cap, g_nc, b, n) >= 0) { break; }
                const Out o = Step(s, real, g_cap, g_nc, b, n, kNo, 1.0f / hz);
                Pose d = real;
                for (int k = 0; k < 3; ++k) { d.p[k] += o.corr[k]; }
                worst = std::fmax(worst, Len(o.corr));
                for (int q = 0; q <= 8 && i; ++q) {
                    Pose m = d;
                    for (int k = 0; k < 3; ++k) { m.p[k] = was.p[k] + (d.p[k] - was.p[k]) * q / 8.0f; }
                    const float deep = Depth(m, b, n);
                    if (deep > (q == 8 ? 0.02f : 0.07f)) {   // drawn: never in it. Between two updates the straight line cuts corners: never as deep as a limb's middle (8 cm)
                         ++in; if (in < 15) { std::printf("in %.3f q %d: h %.1f v %.0f hz %.0f tilt %.1f way %d update %d, held %.2f\n", deep, q, h, v, hz, tilt, way, i, Len(o.corr)); } }
                }
                was = d;
                if (g >= to) { if (Len(o.corr) < 1e-3f) { break; } back += 1.0f / hz; if (i == 399) { ++never; std::printf("not back: h %.1f v %.0f hz %.0f tilt %.1f way %d, %.2f m\n", h, v, hz, tilt, way, Len(o.corr)); } }
            }
            if (worst > 1.9f || back > 0.8f) { std::printf("long: h %.1f v %.0f hz %.0f tilt %.1f way %d: held %.2f m, back after %.2f s\n", h, v, hz, tilt, way, worst, back); }
            longest = std::fmax(longest, back);
            most = std::fmax(most, worst);
            ++runs;
        }
        std::printf("past a standing body: %d runs, %d looks inside it, %d never back, back after at most %.2f s, held back at most %.2f m\n", runs, in, never, longest, most);
        CHECK(in == 0);
        CHECK(never == 0 && longest < 1.0f && most < 2.0f);
    }
    // the joined shapes: a blade laid on the shoulder, between the chest and the arm, does not fall between them
    {
        Shape b[kMaxShapes];
        int n = 0;
        b[n++] = Ball(0, 0, 1.0f, -0.5f, 0.15f);
        b[n++] = Ball(1, 0, 1.2f, -0.5f, 0.12f);
        b[n++] = Ball(2, 0, 1.4f, -0.5f, 0.11f);
        b[n++] = Ball(3, 0, 1.72f, -0.5f, 0.13f);
        b[n++] = Limb(4, 0.19f, 1.45f, -0.5f, 0.22f, 1.15f, -0.5f, 0.0685f);
        const int idx[6] = { 0, 1, 2, 3, 4, -1 };
        n = AddLinks(idx, b, n, kMaxShapes);
        CHECK(n == 9);
        State s{};
        float y = 1.8f;
        Out o{};
        Step(s, At(0.14f, y, 0), g_cap, g_nc, b, n, kNo, kDt);
        while (y > 1.2f) { y -= 0.02f; o = Step(s, At(0.14f, y, 0), g_cap, g_nc, b, n, kNo, kDt); }
        CHECK(o.c.on && y + o.corr[1] > 1.38f);
    }
    // every weapon of the table gives capsules, none by name
    {
        int worst = 0;
        for (unsigned r = 0; r < kBladeRowsN; ++r) {
            int n = 0;
            for (unsigned i = 0; i < kBladeRows[r].boxN; ++i) {
                const auto& b = kBladeBoxes[kBladeRows[r].box0 + i];
                Cap c[200];
                n = BoxCaps(b.c, b.l, b.w, c, n, 200);
            }
            if (kBladeRows[r].boxN) { CHECK(n > 0); }
            if (n > worst) { worst = n; }
        }
        std::printf("%u weapons, at most %d capsules\n", kBladeRowsN, worst);
        CHECK(worst <= kMaxCaps);
    }
    // F1: one contact of a fist is one hit, until it has been clear of that enemy
    {
        FistContacts f;
        unsigned long long t = 1000;
        CHECK(!f.Strike(7, 1.0f, true, t));                 // a touch: no hit, and it spends nothing
        CHECK(f.Strike(7, 6.0f, true, t += 11));            // pushed on fast
        int more = 0;
        for (int i = 0; i < 100; ++i) { more += f.Strike(7, 6.0f, true, t += 11); }
        CHECK(more == 0);                                   // pressed against it for a second: still the one
        CHECK(f.Strike(8, 5.0f, true, t));                  // another enemy is another contact
        for (int i = 0; i < 20; ++i) { f.Near(7, t += 11); }   // out of the skin, not clear of it
        CHECK(!f.Strike(7, 8.0f, true, t += 11));
        CHECK(f.Strike(7, 8.0f, true, t += 200));           // clear for 200 ms: the next punch
        CHECK(!f.Strike(9, 8.0f, false, t));                // moving out of it
        for (int id = 20; id < 30; ++id) { CHECK(f.Strike(id, 4.0f, true, t += 11)); }   // a crowd does not fill it up
        CHECK(!f.Strike(29, 4.0f, true, t += 11));
        // the open hand
        CHECK(std::fabs(SlapOf(50.0f, 300.0f, 5.0f, 1).damage - 1.0f) < 1e-5f);
        CHECK(SlapOf(500.0f, 3.0f, 5.0f, 1).damage <= 2.0f && SlapOf(500.0f, 1.0f, 5.0f, 1).damage == 0.0f);   // never the last bit
        CHECK(SlapOf(50.0f, -1.0f, 5.0f, 1).damage == 0.0f && SlapOf(50.0f, 0.4f, 5.0f, 1).damage == 0.0f);
        int falls = 0;
        for (unsigned i = 0; i < 100; ++i) { falls += SlapOf(50.0f, 300.0f, 5.0f, i).stumble; CHECK(!SlapOf(50.0f, 300.0f, 3.9f, i).stumble); }
        CHECK(falls == 25);
        const Shape head = Ball(3, 0, 1.7f, -1.0f, 0.13f);
        const float a0[3] = { 0, 1.7f, -0.5f }, b0[3] = { 0, 1.7f, -0.4f }, a1[3] = { 0, 1.7f, -0.85f }, b1[3] = { 0, 1.7f, -0.75f };
        float at[3] = {};
        CHECK(SweepTouch(a0, b0, a1, b1, 0.08f, &head, 1, at) == 0 && std::fabs(at[2] + 0.87f) < 0.02f && std::fabs(at[1] - 1.7f) < 0.01f);   // on its skin
    }
    // HIT3: how near a stroke came to somebody it did not touch
    {
        Cap c{};
        c.r = 0.01f; c.a[1] = 0.1f; c.b[1] = 0.6f;                     // a blade up from the hand
        const Shape sh[2] = { Ball(3, 0, 0.5f, -1.0f, 0.12f), Ball(2, 0, 0.5f, -1.5f, 0.12f) };
        // the blade goes along x past them at z = -1 + 0.12 + 0.01 + gap: the gap is found whatever the frame rate, also between two updates
        for (float gap : { 0.0f, 0.02f, 0.05f, 0.15f, 0.30f }) {
            for (float step : { 0.05f, 0.2f, 0.4f }) {
                Stroke s{};
                unsigned long long t = 5000;
                const float dt = 0.02f;
                Pose p{};
                p.q[3] = 1.0f; p.p[2] = -0.87f + gap;
                Ended e = Ended::No;
                int bone = -1;
                for (float x = -1.0f; e == Ended::No && t < 9000; x += step, t += 20) {
                    const float sp = x < 1.0f ? std::fmax(4.5f, step / dt) : 0.0f, v[3] = { sp, 0, 0 };
                    Pose q = p;
                    q.p[0] = x;
                    p.p[0] = x - step;
                    const bool began = !s.on;
                    e = StrokeStep(s, true, v, false, 100000, dt, t);
                    if (s.on) { int w = -1; const float g = NearGap(p, q, &c, 1, sh, 2, began ? kNearMostM : s.gap, &w); if (w >= 0) { s.gap = g; bone = w; } if (began) { int u = -1; s.gap0 = NearGap(p, p, &c, 1, sh, 2, kNearMostM, &u); } }
                }
                CHECK(e == Ended::Near && bone == 0 && std::fabs(s.gap - gap) < 0.005f);
            }
        }
        // what is no near miss
        auto run = [&](float first, float least, bool touch, unsigned long long since, bool known, int n) {
            Stroke s{};
            unsigned long long t = 5000;
            for (int i = 0; i < 40; ++i, t += 20) {
                const bool go = i < n;
                const float v[3] = { go ? 8.0f : 0.5f, 0, 0 };
                const Ended e = StrokeStep(s, known || i < 3, v, touch && i == 2, since, 0.02f, t);
                if (e != Ended::No) { return e; }
                if (i == 0) { s.gap0 = s.gap = first; } else if (i == 3) { s.gap = std::fmin(s.gap, least); }
            }
            return Ended::No;
        };
        CHECK(run(0.35f, 0.04f, false, 100000, true, 8) == Ended::Near);
        CHECK(run(0.35f, 0.04f, true, 100000, true, 8) == Ended::Touched);
        CHECK(run(0.35f, 0.04f, false, 40, true, 8) == Ended::Dropped);       // the way back out of a hit
        CHECK(run(0.05f, 0.05f, false, 100000, true, 8) == Ended::Dropped);   // a wind-up from beside him
        CHECK(run(0.35f, 0.35f, false, 100000, true, 8) == Ended::Nobody);
        CHECK(run(0.35f, 0.04f, false, 100000, false, 8) == Ended::Dropped);  // its speed got lost
        CHECK(run(0.35f, 0.04f, false, 100000, true, 1) == Ended::Dropped);   // a twitch
        // a turn of the hand ends it
        Stroke s{};
        const float f[3] = { 8, 0, 0 }, back[3] = { -8, 0, 0 };
        unsigned long long t = 5000;
        for (int i = 0; i < 5; ++i, t += 20) { CHECK(StrokeStep(s, true, f, false, 100000, 0.02f, t) == Ended::No); s.gap0 = 0.35f; s.gap = 0.1f; }
        CHECK(StrokeStep(s, true, back, false, 100000, 0.02f, t) == Ended::Near && !s.on);
        // what it costs at worst: 8 capsules, 60 shapes, all within reach, a fast stroke
        static Cap cs[8];
        static Shape hs[60];
        for (int i = 0; i < 8; ++i) { cs[i] = c; cs[i].a[0] = cs[i].b[0] = 0.01f * i; }
        for (int i = 0; i < 60; ++i) { hs[i] = Ball(i % 14, 0.02f * i - 0.6f, 0.5f, -1.0f, 0.1f); }
        Pose p0{}, p1{};
        p0.q[3] = p1.q[3] = 1.0f; p0.p[0] = -0.2f; p1.p[0] = 0.2f; p0.p[2] = p1.p[2] = -0.7f;
        const auto t0 = std::chrono::steady_clock::now();
        float sum = 0.0f;
        for (int i = 0; i < 2000; ++i) { int w = -1; p1.p[1] = 1.0e-5f * i; sum += NearGap(p0, p1, cs, 8, hs, 60, kNearMostM, &w); }
        std::printf("HIT3: %.1f us an update at worst (%.2f)\n", std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000.0, sum / 2000.0f);
    }
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "ok", g_n, g_fail);
    return g_fail ? 1 : 0;
}
