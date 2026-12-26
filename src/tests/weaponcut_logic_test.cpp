// weaponcut_logic_test.cpp - W2 + S2: one contact, one result; the lodged blade's slide (lodge_logic.h).
#include "../ovr2xr/weaponcut_logic.h"
#include "../ovr2xr/lodge_logic.h"
#include "../ovr2xr/weaponbody_logic.h"
#include <cstdio>
#include <initializer_list>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
using namespace wcut;

// a 0.9 m two-edged sword along +y, edges facing +-x, flats +-z
static physdmg::Profile Sword()
{
    physdmg::Profile pr;
    const float shaft[3] = { 0, 1, 0 };
    const physdmg::Box b[2] = { { { 0, 0.5f, 0 }, { 0, 0.4f, 0 }, { 0.025f, 0, 0 }, 0.003f }, { { 0, 0, 0 }, { 0, 0.09f, 0 }, { 0.012f, 0, 0 }, 0.012f } };
    physdmg::BuildProfile(shaft, 0.9f, b, 2, true, pr);
    physdmg::MassFromBoxes(shaft, b, 2, true, pr, 1.4f);
    return pr;
}
static Out At(const physdmg::Profile& pr, float y, float vx, float vz, float nx, float nz, float r)
{
    In in{ &pr, { 0.01f, y, 0 }, { vx, 0, vz }, { nx, 0, nz }, 1.4f, r };
    return Judge(in, physdmg::StrikeCfg{});
}
// A chop at v into a limb, in the solver, as weaponbody.cpp runs it: the hand goes 0.85 m and stays. How far the drawn blade came (the limb is at 0.4 m),
// and the longest it was behind the hand - until it slides off round the limb (M7), which is not through it: from then on it may not go deeper.
static float Chop(const physdmg::Profile& pr, float v, float r, float dt, bool cut, bool* through, float* lag)
{
    wbody::Cap cap{ { 0, 0.1f, 0 }, { 0, 0.88f, 0 }, 0.012f };
    wbody::Shape sh{};
    sh.id = 7; sh.bone = 3; sh.r = r;
    for (float* e : { sh.a, sh.b, sh.a0, sh.b0 }) { e[0] = 0.4f; e[1] = 0.6f; }
    sh.a[2] = sh.a0[2] = -0.3f; sh.b[2] = sh.b0[2] = 0.3f;
    wbody::State s{};
    wbody::Entry none{};
    Bite b{};
    bool open = false;
    float x = 0.0f, at = 0.0f;
    *lag = 0.0f;
    bool slid = false;
    float in0 = 0.0f;
    for (float t = 0.0f; t < 0.5f; t += dt) {
        x = std::fmin(0.85f, v * t);
        wbody::Pose p{ { 0, 0, 0, 1 }, { x, 0, 0 } };
        BiteStep(b, dt);
        const wbody::Let let{ 7, 3, BiteAllow(b, r + 0.015f) };
        const wbody::Out o = wbody::Step(s, p, &cap, 1, &sh, 1, none, dt, &let, open && cut ? 1 : 0);
        if (o.c.on && !open) { open = true; BiteStart(b, At(pr, 0.6f, v, 0, -1, 0, r), r); }
        wbody::Pose d = p;
        for (int k = 0; k < 3; ++k) { d.p[k] += o.corr[k]; }
        float ca[3], cb[3], c1[3], c2[3];
        wbody::CapWorld(d, cap, ca, cb);
        const float in = cap.r + r - wbody::SegSeg(ca, cb, sh.a, sh.b, c1, c2);
        if (!slid && o.slid) { slid = true; }
        if (slid) { CHECK(in < std::fmax(in0, 0.0f) + 0.003f); continue; }
        in0 = in;
        at = x + o.corr[0];
        *lag = std::fmax(*lag, x - at);
    }
    *through = at > 0.4f + r;
    return at;
}
int main()
{
    const physdmg::Profile pr = Sword();
    {   // what leads
        CHECK(At(pr, 0.6f, 0.8f, 0, -1, 0, 0.06f).kind == Kind::Touch);
        CHECK(At(pr, 0.6f, 0.8f, 0, -1, 0, 0.06f).st.damage == 0.0f);
        CHECK(At(pr, 0.6f, 6, 0, -1, 0, 0.06f).kind == Kind::Cut);
        CHECK(At(pr, 0.6f, 0, 6, 0, -1, 0.06f).kind == Kind::Blunt);        // the flat
        CHECK(At(pr, 0.6f, 0, 6, 0, -1, 0.06f).st.type == physdmg::kBlunt);
        CHECK(At(pr, 0.0f, 6, 0, -1, 0, 0.06f).kind == Kind::Blunt);        // the grip
        CHECK(At(pr, 0.11f, 6, 0, -1, 0, 0.06f).kind == Kind::Cut && At(pr, 0.09f, 6, 0, -1, 0, 0.06f).kind == Kind::Blunt);   // the guard
        CHECK(At(pr, 0.6f, -6, 0, -1, 0, 0.06f).kind == Kind::Touch);       // moving away
        CHECK(At(pr, 0.6f, 0.5f, 8, -1, 0, 0.06f).kind == Kind::Touch);     // sliding along
        In g{ nullptr, { 0, 0.4f, 0 }, { 3, 0, 0 }, { -1, 0, 0 }, 4.0f, 0.1f };
        CHECK(Judge(g, physdmg::StrikeCfg{}).kind == Kind::Blunt);          // no profile (a gun): blunt
    }
    {   // the energy buys the depth
        float last = 0.0f;
        for (float v = 1.5f; v <= 14.0f; v += 0.5f) {
            const Out o = At(pr, 0.6f, v, 0, -1, 0, 0.12f);
            CHECK(o.kind == Kind::Cut && o.depthM >= last && o.depthM <= 0.24f + 1e-5f);
            last = o.depthM;
        }
        CHECK(!At(pr, 0.6f, 3, 0, -1, 0, 0.045f).through);
        CHECK(At(pr, 0.6f, 11, 0, -1, 0, 0.045f).through);                  // a full swing takes an arm
        CHECK(!At(pr, 0.6f, 11, 0, -1, 0, 0.15f).through);                  // never a chest
        CHECK(At(pr, 0.6f, 6, 0, -1, 0, 0.06f).st.damage > At(pr, 0.6f, 0, 6, 0, -1, 0.06f).st.damage);   // an edge hurts more than the flat
    }
    for (float v = 2.0f; v <= 14.0f; v += 1.0f) {   // the blade in the flesh ends where Judge said, at any frame rate
        for (float r : { 0.045f, 0.09f, 0.15f }) {
            for (float dt : { 0.008f, 0.014f, 0.033f }) {
                const Out o = At(pr, 0.6f, v, 0, -1, 0, r);
                Bite b;
                BiteStart(b, o, r);
                float prev = -1.0f;
                int n = 0;
                for (; n < 400 && !b.through && !b.stopped; ++n) { BiteStep(b, dt); CHECK(b.let >= prev); prev = b.let; }
                CHECK(n < 400);
                CHECK(b.through == o.through || std::fabs(o.energy - o.needJ) < 0.05f * o.needJ);
                if (!b.through) { CHECK(std::fabs(b.let - o.depthM) < 0.01f); CHECK(BiteAllow(b, r + 0.01f) < r + 0.01f); }
                else { CHECK(BiteAllow(b, r + 0.01f) > r + 0.01f); CHECK(BiteMps(b) < v); }
            }
        }
    }
    {   // the next limb takes what is left
        const Out o = At(pr, 0.6f, 12, 0, -1, 0, 0.045f);
        Bite b;
        BiteStart(b, o, 0.045f);
        while (!b.through && !b.stopped) { BiteStep(b, 0.014f); }
        CHECK(b.through);
        BiteNext(b, 0.8f, 0.15f);
        while (!b.through && !b.stopped) { BiteStep(b, 0.014f); }
        CHECK(b.stopped && b.let > 0.0f && b.let < 0.15f);
    }
    for (float dt : { 0.008f, 0.014f, 0.022f }) {   // the solver does what was judged: never a free pass, never a wall for a blow that pays
        for (float v : { 2.0f, 5.0f, 8.0f, 11.0f, 14.0f }) {
            for (float r : { 0.045f, 0.09f, 0.15f }) {
                bool th = false;
                float lag = 0.0f;
                const Out o = At(pr, 0.6f, v, 0, -1, 0, r);
                const float at = Chop(pr, v, r, dt, true, &th, &lag), skin = 0.4f - r - 0.012f;
                if (std::fabs(o.energy - o.needJ) > 0.05f * o.needJ) { CHECK(th == o.through); }
                if (!th) { CHECK(at - skin < std::fmin(o.depthM + 0.02f, r + 0.012f)); CHECK(at - skin > std::fmin(o.depthM, 0.85f * r) - 0.02f); }
                else { CHECK(lag > 0.005f); }   // slowed
                Chop(pr, v, r, dt, false, &th, &lag);
                CHECK(!th);                      // the flat stops on it at any speed
            }
        }
    }
    {   // the depth along the blade
        const float a[3] = { 0, 0, 0 }, ax[3] = { 1, 0, 0 };
        const float t0[3] = { -0.2f, 0, 0 }, t1[3] = { 0, 0, 0 }, t2[3] = { 0.05f, 0, 0 };
        CHECK(AlongIn(t0, ax, a, a, 0.1f) == 0.0f);
        CHECK(std::fabs(AlongIn(t1, ax, a, a, 0.1f) - 0.10f) < 0.002f);
        CHECK(std::fabs(AlongIn(t2, ax, a, a, 0.1f) - 0.15f) < 0.002f);
        const float c[3] = { 0, 0.4f, 0 }, t3[3] = { 0.02f, 0.2f, 0 }, sl[3] = { 0.7071f, 0.7071f, 0 };
        CHECK(std::fabs(AlongIn(t3, sl, a, c, 0.05f) - 0.07f / 0.7071f) < 0.003f);   // slanting through a limb: longer
    }
    {   // the slide
        using namespace lodge;
        SlideIn in{ 0.05f, 0.10f, 95.0f, false };
        CHECK(!SlideStep(0, in).out && SlideStep(0, in).slide == 0.0f);      // 60 N of 95
        in.along = 0.12f;
        CHECK(SlideStep(0, in).out || SlideStep(0, in).slide > 0.0f);        // 144 N: it moves
        in.along = -0.5f;
        CHECK(SlideStep(0, in).slide == 0.0f);                               // the follow-through is free
        in.along = 0.5f; in.thrust = true;
        CHECK(SlideStep(0, in).slide == 0.0f);                               // the thrust's own recoil
        // test 43, 11:59:07: the body flies off, the gap 0.21 -> 1.35 m in 110 ms: the blade comes out and stays in the hand
        float s = 0.0f, worst = 0.0f;
        bool out = false;
        for (int i = 0; i <= 8 && !out; ++i) {
            SlideIn f{ 0.21f + 1.14f * i / 8.0f, 0.18f, 155.0f, false };
            const Slide r = SlideStep(s, f);
            s = r.slide;
            out = r.out;
            if (!out) { worst = std::fmax(worst, f.along - s); }
        }
        CHECK(out && worst < 0.42f);
        s = 0.08f;
        for (int i = 0; i < 20; ++i) { const float q = SinkStep(s, 5.0f, 0.011f); CHECK(q <= s && q >= 0.0f); s = q; }
        CHECK(s == 0.0f);
    }
    {   // L2: an axe sticks, a swing is no thrust
        using namespace lodge;
        // how hard each holds: a head 2 to 3 times a blade in as deep, a blade less than test 45's 20 + 750 N/m x (width / 3 cm)
        for (float d = 0.04f; d < 0.14f; d += 0.01f) {
            CHECK(PullN(d, true) >= 2.0f * PullN(d, false) && PullN(d, true) <= 3.0f * PullN(d, false));
            CHECK(PullN(d, false) < 20.0f + 750.0f * d * 1.2f);
        }
        CHECK(PullN(0.25f, false) < 200.0f && PullN(0.2f, true) <= kHeadMaxN && kHeadMaxN < kHandMaxN);
        // the gap of a swing that went on 0.5 m to the side: nothing along the way out, all of it the body's
        const float out[3] = { 0, 0, 1 }, side[3] = { 0.5f, 0, 0 }, back[3] = { 0.1f, 0, 0.4f }, in_[3] = { 0, 0, -0.2f };
        float f[3];
        CHECK(std::fabs(BodyPush(side, out, f) - kHandMaxN) < 1.0f && f[0] > 0.0f && std::fabs(f[2]) < 1e-3f);
        CHECK(std::fabs(BodyPush(back, out, f) - 120.0f) < 1.0f && std::fabs(f[2]) < 1e-3f);
        CHECK(std::fabs(BodyPush(in_, out, f) - 240.0f) < 1.0f && f[2] < 0.0f);
        // test 45, 16:47:00: an axe 9 cm in, the hand 0.5 m past it: it stays, for as long as the hand is there
        float s = 0.0f;
        for (int i = 0; i < 200; ++i) { const SlideIn x{ 0.0f, 0.094f, PullN(0.044f, true), i < 45 }; const Slide r = SlideStep(s, x); CHECK(!r.out); s = r.slide; }
        CHECK(s == 0.0f);
        const SlideIn pull{ 0.30f, 0.094f, PullN(0.044f, true), false };
        CHECK(SlideStep(0, pull).out);                                       // a real pull, 360 N: out
        CHECK(GraceMs(true) == 500 && GraceMs(false) == kGraceMs);
        Push p;
        int n = 0, first = -1;
        for (int t = 0; t < 1000; t += 11) { const int how = PushStep(p, 5000 + t, 300.0f); if (how) { ++n; CHECK(how == 2); if (first < 0) { first = t; } } }
        CHECK(n == 1 && first >= 120 && first < 140);
        Push q;
        for (int t = 0; t < 1000; t += 11) { CHECK(PushStep(q, 5000 + t, 60.0f) == 0); }
        Lost l;
        CHECK(!HandLost(l, 1000, 100, 2.0f) && !HandLost(l, 2000, 1100, 0.9f) && !HandLost(l, 2200, 1300, 0.9f) && HandLost(l, 2260, 1360, 0.9f));
        CHECK(!HandLost(l, 2300, 1400, 0.4f) && !HandLost(l, 2600, 1700, 0.9f));
        // may it go in? a sword along +y, 1 m; an axe's head at 0.6 m facing +z
        const tip::TipRow sword{ "s", { 0, 1, 0 }, { 0, 1, 0 }, 0.048f, 0.25f, 1 }, axe{ "a", { 0, 0.6f, 0.2f }, { 0, 0, 1 }, 0.04f, 0.13f, 1, 1 },
            pick{ "p", { 0, 0.5f, 0.15f }, { 0, 0, 1 }, 0.018f, 0.13f, 0, 1 };
        const float th[3] = { 1, 5, 0 }, sw[3] = { 8, 7, 0 }, ch[3] = { 0, -3, 9 }, tap[3] = { 0, 0, 2 }, flat[3] = { 9, 0, 3 };
        CHECK(Enter(sword, th, sword.axis, 2.4f, 0.8f).on && !Enter(sword, sw, sword.axis, 2.4f, 0.8f).on);   // 49 deg off its line: an edge swing
        Enter_ e = Enter(axe, ch, axe.axis, 2.0f, 0.10f);
        CHECK(e.on && e.chop && e.depth > 0.10f && e.depth <= 0.13f);
        CHECK(!Enter(axe, tap, axe.axis, 2.0f, 0.10f).on && !Enter(axe, flat, axe.axis, 2.0f, 0.10f).on);
        CHECK(Enter(pick, ch, pick.axis, 1.8f, 0.10f).on && !Enter(pick, tap, pick.axis, 1.8f, 0.10f).on);
        // an axe's cut never goes through a chest: its haft stops it
        Bite b{};
        b.on = true; b.e = 300.0f; b.m = 2.5f; b.edgeM = 0.1f; b.whole = 0.30f; b.cap = 0.13f;
        for (int i = 0; i < 60; ++i) { BiteStep(b, 0.011f); }
        CHECK(b.stopped && !b.through && std::fabs(b.let - 0.13f) < 1e-4f);
        b = Bite{}; b.on = true; b.e = 300.0f; b.m = 2.5f; b.edgeM = 0.1f; b.whole = 0.08f; b.cap = 0.13f;
        for (int i = 0; i < 60; ++i) { BiteStep(b, 0.011f); }
        CHECK(b.through);                                                    // an arm is thinner than the head is deep
    }
    {   // the grip in the jolt
        using namespace lodge;
        GripGuard g;
        CHECK(GripStays(g, 1000, true) && !GripStays(g, 1010, false));       // no pierce: a let-go is one
        g = GripGuard{}; g.pierceAt = 1000;
        CHECK(GripStays(g, 1005, true) && GripStays(g, 1020, false) && GripStays(g, 1210, false) && !GripStays(g, 1221, false));
        CHECK(GripStays(g, 1230, true) && !GripStays(g, 1300, false));       // 300 ms after the pierce: a real one
        g = GripGuard{}; g.pierceAt = 1000;
        CHECK(GripStays(g, 1100, false) && GripStays(g, 1150, true) && GripStays(g, 1160, true));   // it closed again: never let go
        CHECK(!CarriedOff(12, 1) && !CarriedOff(8, 6) && CarriedOff(12, 9));
    }
    // HIT1: met with an unknown speed: judged at the first update it is known while it touches, and only once
    {
        Once o{};
        CHECK(!JudgeNow(o, true, false, 0) && !JudgeNow(o, true, false, 22) && !JudgeNow(o, false, true, 44) && !o.judged);
        CHECK(JudgeNow(o, true, true, 66) && o.judged && o.judgedAt == 66);
        CHECK(!JudgeNow(o, true, true, 88) && !JudgeNow(o, true, false, 110) && o.judgedAt == 66);
        o = Once{};
        CHECK(JudgeNow(o, true, true, 5) && !JudgeNow(o, true, true, 5));   // known at the touch: at once, as before
    }
    // HIT2: in, out, in again = one more stroke. Resting, leaning, pulling out, still going in, shaking far behind it, in the flesh = none
    {
        auto run = [&](std::initializer_list<float> into, float behind, bool flesh, bool known) {
            Again a{};
            const Once o{ true, 1000, 1000 };
            unsigned long long t = 1000;
            for (float v : into) { t += 22; NewStroke(a, o, known, v > -0.1f, flesh, v, behind, t); }
            return a.n;
        };
        CHECK(run({ 8, 6, 3, -2, -5, -3, 2, 6, 8 }, 0.02f, false, true) == 1);
        CHECK(run({ 8, 3, 0.2f, -4, -2, 5, 7, 2, -3, -5, 1, 6, 8 }, 0.02f, false, true) == 2);
        CHECK(run({ 8, 3, 0.2f, 0.1f, 0.3f, 4 }, 0.05f, false, true) == 1);                // stood still, then struck
        CHECK(run({ 8, 7, 6, 5, 4, 3, 3, 3 }, 0.05f, false, true) == 0);                   // the same blow going on
        CHECK(run({ 8, 3, 0.2f, 0.3f, 1.0f, 1.8f, 0.4f, 1.2f }, 0.05f, false, true) == 0); // rests, leans
        CHECK(run({ 8, 3, 0.2f, -1, -3, -6, -4 }, 0.05f, false, true) == 0);               // pulled out
        CHECK(run({ 8, 3, -4, -2, 6, 8 }, 0.60f, false, true) == 0);                       // the hand far beyond it
        CHECK(run({ 8, 3, -4, -2, 6, 8 }, 0.02f, true, true) == 0);
        CHECK(run({ 8, 3, -4, -2, 6, 8 }, 0.02f, false, false) == 0);
    }
    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
