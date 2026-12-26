// headwear_logic_test.cpp - N3: a bucket over a head, a tyre onto the shoulders: what lets it through, when it stays, how it rides along, what takes it off.
#include "../ovr2xr/headwear_logic.h"
#include "../ovr2xr/playerbody_logic.h"
#include "rowsim.h"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace headwear;
using hold::Body; using hold::Row; using hold::InvI; using hold::Exp; using hold::NormQ;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static const float kH = 0.02f;
static void Mtx(Q q, V3 at, float W[12])
{
    float R[9];
    hold::ToR(q, R);
    const float m[12] = { R[0], R[1], R[2], at.x, R[3], R[4], R[5], at.y, R[6], R[7], R[8], at.z };
    for (int k = 0; k < 12; ++k) { W[k] = m[k]; }
}
static Opening Held(const Opening& o, Q q, V3 mouthAt)   // turned by q, the opening's middle there
{
    float W[12];
    Mtx(q, Sub(mouthAt, Rot(q, o.c)), W);
    return InWorld(o, W);
}
static void Move(Body& b) { b.pos = Add(b.pos, Mul(b.v, kH)); b.q = NormQ(MulQ(Exp(Mul(b.w, kH)), b.q)); }
static void Kick(Body& b, V3 j, V3 t) { b.v = Add(b.v, Mul(j, 1.0f / b.mass)); b.w = Add(b.w, InvI(b, t)); }
static void Solve(Body& b, const std::vector<Row>& rows, std::vector<float>* out = nullptr)
{
    std::vector<float> f(rows.size(), 0.0f);
    for (int it = 0; it < 400; ++it) {
        for (size_t i = 0; i < rows.size(); ++i) {
            const Row& r = rows[i];
            const float A = Dot(r.l, r.l) / b.mass + Dot(r.a, InvI(b, r.a)) + r.cfm / kH;
            const float jv = Dot(r.l, b.v) + Dot(r.a, b.w) + r.cfm * f[i];
            const float was = f[i];
            f[i] = std::fmax(r.lo, std::fmin(r.hi, was + (r.c - jv) / kH / A));
            Kick(b, Mul(r.l, (f[i] - was) * kH), Mul(r.a, (f[i] - was) * kH));
        }
    }
    if (out) { *out = f; }
}
// The thing on a head that runs, stops and shakes: the farthest it is from its place after the first 0.5 s, and whether it stays.
static float Ride(float kg, float mps, float hz, bool* stays, float* steady, float jointHz = kHz)
{
    Body b;
    b.mass = kg;
    const float i = 1.0f / (kg * 0.02f);
    b.invI[0] = b.invI[4] = b.invI[8] = i;
    float worst = 0.0f, sim = 0.0f;
    unsigned long long since = 0;
    V3 vel, was;
    *stays = true;
    *steady = 0.0f;
    for (int k = 0; k < static_cast<int>(4.0f * hz); ++k) {
        const float t = k / hz, dt = 1.0f / hz;
        // stands 1 s, runs (there in 0.3 s), stops in 0.3 s; the head bobs all the while
        const float e = t - 3.0f, go = t < 1.0f ? 0.0f : t < 1.3f ? 0.5f * (t - 1.0f) * (t - 1.0f) / 0.3f : t < 3.0f ? 0.15f + (t - 1.3f) : 1.85f + (e < 0.3f ? e - 0.5f * e * e / 0.3f : 0.15f);
        const V3 at = { mps * go, 0.03f * std::sin(18.0f * t), 0.0f };
        if (!k) { b.pos = was = at; }
        vel = hold::Smooth(vel, Mul(Sub(at, was), 1.0f / dt), dt);
        was = at;
        hold::Drive d;
        d.on = true; d.at = at; d.vel = hold::Asked(vel, hold::kStillMps); d.forceN = HoldN(kg); d.torqueNm = HoldNm(kg); d.hz = jointHz;
        for (; sim <= t; sim += kH) {
            b.v.y -= 9.81f * kH;
            Row r[6];
            hold::Rows(d, b, kH, r);
            Solve(b, std::vector<Row>(r, r + 6));
            Move(b);
        }
        const float gap = Len(Sub(b.pos, at));
        if (t > 0.5f) { worst = std::fmax(worst, gap); }
        if (t > 2.0f && t < 3.0f) { *steady = std::fmax(*steady, gap); }
        if (Lost(since, gap, static_cast<unsigned long long>(t * 1000.0f))) { *stays = false; }
    }
    return worst;
}

// Put somewhere and waiting for the next update, 45 ms at the worst: how far it goes meanwhile.
static float Wait(float kg)
{
    Body b;
    b.mass = kg;
    b.invI[0] = b.invI[4] = b.invI[8] = 1.0f / (kg * 0.02f);
    hold::Drive d;
    d.on = true; d.forceN = HoldN(kg); d.torqueNm = HoldNm(kg); d.hz = kHz; d.turnHz = kTurnHz;
    float worst = 0.0f;
    for (int k = 0; k < 3; ++k) {
        b.v.y -= 9.81f * kH;
        Row r[6];
        hold::Rows(d, b, kH, r);
        Solve(b, std::vector<Row>(r, r + 6));
        Move(b);
        worst = std::fmax(worst, Len(b.pos));
    }
    return worst;
}

// N6: the engine's order, read from it (2026-12-17): a place put from outside is taken over at the next 50 Hz step; after the steps what is drawn is
// written over with the body, between its last two poses. fps updates a second. takes = false: it never takes it over (what test 48's 29 cm looks like).
struct Drawn { float gap = 0.0f, mean = 0.0f, worst = 0.0f; int falls = 0; bool lost = false, joint = false; };
static Drawn Worn66(float mps, float fps, bool takes, bool asTest48)
{
    Body b = rowsim::Box({}, 2.0f, { 0.33f, 0.35f, 0.33f });
    V3 prev, obj, put, vel, was;
    Placing p;
    unsigned long long since = 0;
    bool placed = false, flag = false, noPlace = false;
    Drawn r;
    float sim = 0.0f;
    int n = 0;
    for (int k = 0; k < static_cast<int>(6.0f * fps); ++k) {
        const float t = k / fps, u = std::fmin(1.0f, t / 0.5f);   // up to its speed in half a second
        const V3 at = { mps * (t < 0.5f ? 0.25f * u * u : t - 0.25f), 0.02f * std::sin(12.0f * t), 0.0f };
        const unsigned long long ms = static_cast<unsigned long long>(1000.0f * t) + 1;
        if (k) { vel = hold::Smooth(vel, Mul(Sub(at, was), fps), 1.0f / fps); }
        was = at;
        const float gap = placed ? Len(Sub(obj, put)) : Len(Sub(b.pos, at));
        if (placed) { r.gap = std::fmax(r.gap, gap); }
        if (asTest48) { noPlace = noPlace || (placed && Lost(since, gap, ms)); r.falls = noPlace; }
        else { if (placed || p.joint) { Judge(p, gap, Len(vel), ms); } noPlace = p.joint; r.falls = p.falls; }
        placed = !noPlace;
        if (placed) { obj = put = at; flag = true; }
        hold::Drive d;
        d.on = true; d.at = at; d.hz = kHz; d.turnHz = kTurnHz; d.forceN = HoldN(2.0f); d.torqueNm = HoldNm(2.0f);
        if (!placed) { d.vel = hold::Asked(vel, hold::kStillMps); }
        for (; sim <= t; sim += kH) {
            if (flag && takes) { b.pos = obj; }
            flag = false;
            prev = b.pos;
            Row q[6];
            hold::Rows(d, b, kH, q);
            const rowsim::Set s = { q, nullptr, 6 };
            rowsim::Step(b, nullptr, &s, 1);
        }
        obj = Add(prev, Mul(Sub(b.pos, prev), 1.0f - (sim - t) / kH));
        const float e = Len(Sub(obj, at));
        if (t > 1.0f) { r.worst = std::fmax(r.worst, e); r.mean += e; ++n; }
    }
    r.mean /= static_cast<float>(n);
    r.joint = noPlace;
    return r;
}

int main()
{
    Opening o[4], bucket, tyre;
    CHECK(OpeningsOf("bucket_a", o, 4) == 1 && !o[0].ring && o[0].axis.y > 0.99f && o[0].r > 0.14f && o[0].r < 0.16f && std::fabs(o[0].depth - 0.34f) < 0.01f);
    bucket = o[0];
    CHECK(OpeningsOf("bucket_b.msh", o, 4) == 1 && OpeningsOf("bucket_medi_a", o, 4) == 1);
    CHECK(OpeningsOf("tire_a", o, 4) == 1 && o[0].ring);
    tyre = o[0];
    CHECK(OpeningsOf("tire_b", o, 4) == 0 && OpeningsOf("park_trash_bin_b", o, 4) == 1 && OpeningsOf("basket_d", o, 4) == 0 && OpeningsOf("crate_medi_b_opened", o, 4) == 1 && OpeningsOf("nothing", o, 4) == 0);

    std::printf("over a head of 20 cm go:");
    for (const popen::ShapeOpening& s : popen::kShapeOpenings) {
        Opening k[4];
        Head n;
        for (int i = 0, m = s.through ? 0 : OpeningsOf(s.mesh, k, 4); i < m; ++i) { if (Larger(k[i], n)) { std::printf(" %s", s.mesh); } }
    }
    std::printf("\n");

    // the head out of a skin box: the bone's own x points up, the box 12 cm along it
    const float R[9] = { 0, -1, 0, 1, 0, 0, 0, 0, 1 };
    const Head z = HeadOf({ 2.0f, 1.5f, 3.0f }, R, { 0.12f, 0.01f, 0.0f }, { 0.13f, 0.10f, 0.085f });
    CHECK(z.up.y > 0.99f && std::fabs(z.c.y - 1.62f) < 1e-3f && std::fabs(z.r - 0.0925f) < 1e-3f && std::fabs(z.top - 0.13f) < 1e-4f);
    CHECK(HeadOf({}, R, {}, { 0.1f, 0.1f, 0.1f }).up.y > 0.99f);

    Head h;
    h.c = { 0.0f, 1.62f, 0.0f };
    h.up = { 0.0f, 1.0f, 0.0f };
    const Q over = Exp({ 3.14159f, 0.0f, 0.0f });   // upside down
    const auto way = [&](const Opening& k, Q q, V3 at, Opening* w) { *w = Held(k, q, at); return Look(*w, h); };
    Opening w;
    // ---- the bucket comes down over it ----
    Way y = way(bucket, over, { 0.0f, 2.1f, 0.0f }, &w);
    CHECK(Lets(w, h, y, false) && !On(w, h, y) && y.in < -0.4f && y.side < 1e-3f);
    y = way(bucket, over, { 0.03f, 1.45f, 0.02f }, &w);
    CHECK(Lets(w, h, y, false) && On(w, h, y) && std::fabs(y.in - 0.17f) < 0.01f);
    CHECK(Lets(w, h, way(bucket, over, { 0.0f, 2.4f, 0.0f }, &w), false) == false);                                            // still too high
    CHECK(Lets(w, h, way(bucket, over, { 0.20f, 1.7f, 0.0f }, &w), false) == false);                                           // beside it
    CHECK(Lets(w, h, way(bucket, over, { 0.20f, 1.7f, 0.0f }, &w), true));                                                     // ... but was over it: no flicker
    y = way(bucket, {}, { 0.0f, 2.1f, 0.0f }, &w);
    CHECK(!Lets(w, h, y, false) && !On(w, h, y));                                                                              // the right way up: its floor meets the head
    y = way(bucket, Exp({ 1.5708f, 0.0f, 0.0f }), { 0.0f, 1.62f, 0.2f }, &w);
    CHECK(!Lets(w, h, y, false) && !On(w, h, y));                                                                              // on its side
    Head big = h;
    big.r = 0.20f;
    CHECK(!Lets(w, big, way(bucket, over, { 0.0f, 1.6f, 0.0f }, &w), false));                                                  // a Demolisher's head
    CHECK(std::fabs(RestUp(bucket, h) + 0.20f) < 0.01f && RestUp(tyre, h) == -kNeckM);
    Opening deep = bucket;
    deep.depth = 0.80f;
    CHECK(RestUp(deep, h) == -kShoulderM);                                                                                     // a bin stands on the shoulders

    // ---- the tyre: either side ----
    for (float s : { 1.5708f, -1.5708f }) {
        const Q flat = Exp({ 0.0f, 0.0f, s });
        y = way(tyre, flat, { 0.0f, 2.0f, 0.0f }, &w);
        CHECK(Lets(w, h, y, false) && !On(w, h, y) && y.mouth.y < -0.99f);
        y = way(tyre, flat, { 0.02f, 1.5f, 0.0f }, &w);
        CHECK(On(w, h, y) && y.in > 0.1f);
    }
    y = way(tyre, {}, { 0.0f, 1.6f, 0.0f }, &w);
    CHECK(!Lets(w, h, y, false) && !On(w, h, y));                                                                              // held upright beside it

    // ---- straightened to 11 degrees, less is left alone ----
    for (float tilt : { 0.0f, 0.1f, 0.5f, 0.8f }) {
        const Q q = MulQ(Exp({ 0.0f, 0.0f, tilt }), over);
        y = way(bucket, q, { 0.0f, 1.45f, 0.0f }, &w);
        const V3 m = Rot(Straighten(y, h), y.mouth);
        CHECK(std::fabs(std::acos(std::fmin(1.0f, -m.y)) - std::fmin(tilt, kTiltRad)) < 0.01f);
    }
    CHECK(Ease(0.0f) == 0.0f && Ease(1.0f) == 1.0f && std::fabs(Ease(0.125f) - 0.5f) < 1e-4f);
    const Q half = Between({}, Exp({ 0.0f, 1.0f, 0.0f }), 0.5f);
    CHECK(std::fabs(hold::Log(half).y - 0.5f) < 1e-3f);

    // ---- the object's matrix through its body's frame and back ----
    {
        const Q bq = Exp({ 0.3f, -1.1f, 0.6f }), oq = Exp({ -0.2f, 0.4f, 2.0f });
        const float pos[3] = { 1.0f, 2.0f, 3.0f };
        float W[12], rel[12], back[12], Rb[9];
        Mtx(oq, { 1.2f, 1.9f, 3.3f }, W);
        hold::ToR(Conj(bq), Rb);
        InFrame(Rb, pos, W, rel);
        hold::ToR(bq, Rb);
        OutOfFrame(Rb, { 1.0f, 2.0f, 3.0f }, rel, back);
        float e = 0.0f;
        for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(back[k] - W[k])); }
        CHECK(e < 1e-5f);
    }
    // ---- it rides along ----
    for (float hz : { 45.0f, 90.0f, 120.0f }) {
        for (float kg : { 1.5f, 8.0f }) {
            bool walk = false, run = false;
            float sa = 0.0f, sb = 0.0f;
            const float a = Ride(kg, 1.5f, hz, &walk, &sa), b = Ride(kg, 6.0f, hz, &run, &sb);
            std::printf("%.0f Hz, %.1f kg, by the joint alone: at most %.0f mm off at a walk, %.0f mm at a run\n", hz, kg, a * 1000.0f, b * 1000.0f);
            CHECK(walk && run);   // it stays on; being PUT there at each update is what makes it look right
            const float still = Wait(kg);
            CHECK(still < 0.006f);
        }
    }
    // knocked off: far from its place for a quarter of a second, not for one bump
    unsigned long long since = 0;
    CHECK(!Lost(since, 0.3f, 1000) && !Lost(since, 0.3f, 1200) && !Lost(since, 0.1f, 1210) && !Lost(since, 0.3f, 1260) && Lost(since, 0.3f, 1520));

    // ---- the player's own head: a bucket pulled down over it, its real walls against the body's shapes ----
    {
        pbody::Cap body[pbody::kParts];
        pbody::Build({ 0.0f, 1.65f, 0.0f }, { 0.0f, 1.50f, 0.08f }, { 0.0f, 1.45f, 0.08f }, { 0.0f, 0.0f, -1.0f }, 0.0f, body);
        const pbody::Cap was = body[pbody::kHead], thin = Thin(was);
        CHECK(std::fabs(std::fmax(thin.a.y, thin.b.y) + thin.r - std::fmax(was.a.y, was.b.y) - was.r) < 1e-4f && thin.r < was.r);
        body[pbody::kHead] = thin;
        popen::Box b[popen::kMaxBoxes];
        const popen::Container* c = nullptr;
        const int n = popen::Fit("bucket_a", 0.0f, b, &c);
        pbody::Solid s[pbody::kSolidsMax];
        for (int i = 0; i < n; ++i) { s[i].c = b[i].c; s[i].q = b[i].q; s[i].half = b[i].half; }
        pbody::Stop stop;
        V3 at;
        const V3 mid = Mul(Add(body[pbody::kHead].a, body[pbody::kHead].b), 0.5f), chest = Mul(Add(body[pbody::kChest].a, body[pbody::kChest].b), 0.5f);
        for (int k = 0; k <= 180; ++k) {   // the hands bring it down in 2 s, 3 cm off the middle, and want it lower than it can go
            const V3 want = { 0.03f, 2.35f - 0.55f * static_cast<float>(k) / 180.0f, mid.z };
            at = pbody::StopAt(stop, want, over, s, n, body, pbody::kParts, chest, 0.0f, static_cast<uint64_t>(k * 11), 1.0f / 90.0f, true);
        }
        const float floorY = at.y - 0.017f, crown = std::fmax(was.a.y, was.b.y) + was.r;
        std::printf("the bucket on the player's head: its floor %.0f mm over the crown, %.0f mm to the side\n", (floorY - crown) * 1000.0f, at.x * 1000.0f);
        CHECK(floorY - crown > -0.05f && floorY - crown < 0.12f && std::fabs(at.x) < 0.08f);
    }

    // ---- N6: put there at each update, on a head that stands, walks, runs, lunges ----
    for (float mps : { 0.0f, 1.2f, 4.0f, 7.0f }) {
        for (float fps : { 57.0f, 66.0f, 75.0f, 90.0f }) {
            const Drawn a = Worn66(mps, fps, true, false), was = Worn66(mps, fps, false, true), now = Worn66(mps, fps, false, false);
            if (fps == 66.0f) {
                std::printf("a head at %.1f m/s | taken over: up to %.0f mm off where it was put, drawn %.0f mm off the head | never taken over: test 48 %.0f mm (worst %.0f), now %.0f (worst %.0f, %d times to the joint)\n", mps,
                    a.gap * 1e3f, a.mean * 1e3f, was.mean * 1e3f, was.worst * 1e3f, now.mean * 1e3f, now.worst * 1e3f, now.falls);
            }
            CHECK(a.falls == 0 && a.gap < 0.15f);                                // put right, it never goes to the joint by mistake, and is never 20 cm off
            CHECK(now.mean < was.mean + 0.015f && now.worst < 0.45f);            // put wrong, it is no worse than before
        }
    }
    {
        Placing p;
        CHECK(Judge(p, 0.30f, 1.0f, 1000) == 0 && Judge(p, 0.30f, 1.0f, 1050) == 0 && Judge(p, 0.02f, 1.0f, 1060) == 0 && Judge(p, 0.30f, 1.0f, 1110) == 0);   // one bad moment is nothing
        CHECK(Judge(p, 0.30f, 1.0f, 1211) == 1 && p.joint && p.falls == 1);
        CHECK(Judge(p, 0.01f, 1.0f, 2000) == 0 && Judge(p, 0.20f, 1.0f, 3300) == 0 && Judge(p, 0.01f, 1.0f, 3301) == 2 && !p.joint);                             // again, once it is near its place
        CHECK(Judge(p, 0.30f, 0.0f, 4000) == 0 && Judge(p, 0.30f, 0.0f, 4101) == 1 && Judge(p, 0.01f, 0.0f, 8000) == 0 && Judge(p, 0.01f, 0.0f, 8102) == 2);     // later the second time
        CHECK(Judge(p, 0.35f, 7.0f, 9000) == 0 && Judge(p, 0.35f, 7.0f, 9200) == 0);                                                                           // a lunge is no loss
    }

    std::printf("headwear: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
