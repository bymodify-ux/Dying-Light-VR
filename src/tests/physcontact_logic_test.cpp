// physcontact_logic_test.cpp - P2: props against actors and the player's body (physcontact_logic.h).
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../ovr2xr/physcontact_logic.h"

using namespace physcontact;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }

int main()
{
    const V3 zero{}, up{ 0.0f, 1.0f, 0.0f };
    // ---- geometry ----
    CHECK(Near(Closest({ 0, 5, 0 }, { 0, 0, 0 }, { 0, 1, 0 }).y, 1.0f));
    CHECK(Near(Closest({ 2, 0.5f, 0 }, { 0, 0, 0 }, { 0, 1, 0 }).y, 0.5f));
    CHECK(Near(Closest({ 1, 1, 1 }, { 0, 0, 0 }, { 0, 0, 0 }).x, 0.0f));   // a ball shape
    CHECK(Near(PropReach(1.5f), 0.1458f) && Near(PropReach(0.0f), 0.10f));

    const float r = PropReach(1.5f);   // a bucket
    // ---- a bucket dropped on a head that the engine ignores: its centre sinks into the head ----
    { ActorWatch w; Start(w, r, r + 0.02f, up, { 0, -4, 0 }, zero);
      CHECK(w.on && Near(w.approach, 4.0f));
      float g = r;
      while (Step(w, g, { 0, -4, 0 }, zero)) { g -= 0.06f; }
      CHECK(Classify(w) == Verdict::PassesThrough); }
    // ---- one the engine stops: it sits at its reach on the head, the zombie walking on: it rides ----
    { ActorWatch w; const V3 walk{ 1.0f, 0, 0 };
      Start(w, r, r + 0.02f, up, { 1.0f, -3, 0 }, walk);
      while (Step(w, r + 0.005f, { 1.02f, 0, 0 }, walk)) {}
      CHECK(w.ticks == kWatchTicks && w.contactTicks == kWatchTicks);
      CHECK(Classify(w) == Verdict::Rides); }
    // ---- a crate a walking zombie shoves away ----
    { ActorWatch w; const V3 walk{ 1.2f, 0, 0 };
      Start(w, PropReach(20.0f), PropReach(20.0f) + 0.02f, { 1, 0, 0 }, zero, walk);
      float vx = 0.0f; int k = 0;
      while (Step(w, PropReach(20.0f) + 0.01f + 0.02f * k, { vx, 0, 0 }, walk)) { vx = vx < 1.3f ? vx + 0.1f : vx; ++k; if (k > 12) { break; } }
      CHECK(w.pushGain > 0.3f && w.shapeSpeedMax > 0.3f);
      CHECK(Classify(w) == Verdict::PushedByActor); }
    // ---- a bucket that bounces off a standing head ----
    { ActorWatch w; Start(w, r, r + 0.02f, up, { 0, -4, 0 }, zero);
      Step(w, r - 0.01f, { 0, 1.5f, 0 }, zero);
      float g = r;
      while (Step(w, g, { 0.5f, 1.0f, 0 }, zero)) { g += 0.03f; }
      CHECK(Classify(w) == Verdict::Collides); }
    // the watch ends on leaving and on the tick limit; an unstarted one has no verdict
    { ActorWatch w; Start(w, r, r, up, zero, zero); CHECK(!Step(w, r + kWatchLeaveM + 0.01f, zero, zero)); CHECK(w.ticks == 1); }
    { ActorWatch w; CHECK(!Step(w, 0.0f, zero, zero)); CHECK(Classify(w) == Verdict::None); }
    CHECK(std::strncmp(VerdictName(Verdict::Rides), "RIDES", 5) == 0);

    // ---- the player's body: "a 3.5 kg chair flies, a 60 kg crate barely moves" ----
    const float walk = 1.5f;
    const float chair = PushCap(3.5f, walk), crate = PushCap(60.0f, walk), box = PushCap(23.0f, walk);
    CHECK(chair > 1.6f && chair < 1.9f);      // 1.72 m/s - faster than the walker: it flies off
    CHECK(crate < 0.2f && crate > 0.1f);      // 0.15 m/s: it creeps
    CHECK(box > crate && box < chair);        // a 23 kg carton in between
    CHECK(PushCap(3.5f, 4.0f) > chair);       // a run sends it further
    CHECK(PushCap(0.0f, walk) == 0.0f && PushCap(10.0f, 0.0f) == 0.0f && PushCap(10.0f, -1.0f) == 0.0f);
    // the capsule: a prop beside the body at hip height, one above the head, one on the far side
    { V3 n; const float g = BodyGap({ 0, 0, 0 }, { 0.6f, 0.8f, 0 }, 0.2f, &n);
      CHECK(Near(g, 0.1f) && Near(n.x, 1.0f) && Near(n.y, 0.0f)); }
    { V3 n; const float g = BodyGap({ 0, 0, 0 }, { 0, 2.1f, 0 }, 0.15f, &n);
      CHECK(Near(g, 0.05f) && Near(n.y, 1.0f)); }
    { V3 n; CHECK(BodyGap({ 0, 0, 0 }, { -0.4f, 0.5f, 0 }, 0.2f, &n) < 0.0f && n.x < -0.99f); }


    // ---- riding: a 1-D-ish plant - the engine does NOT collide the prop with the head (worst case), its pose a frame late ----
    {
        auto ride = [](V3 n, V3 headVel, int frames, float* penOut, float* relOut, Ride* last) {
            const float h = 1.0f / 60.0f, rest = 0.15f;
            V3 head{ 0, 1.7f, 0 }, p = impact::Add(head, impact::Mul(n, rest)), v{}, pv[3] = {}, pp[3] = { p, p, p };
            float worstPen = 0.0f, worstRel = 0.0f;
            for (int k = 0; k < frames; ++k) {
                head = impact::Add(head, impact::Mul(headVel, h));
                const V3 mp = pp[1], mv = pv[1];   // one frame late
                const float gap = impact::Dot(impact::Sub(mp, head), n);
                const RideOut o = RideStep(rest - gap, n, mv, headVel, h);
                *last = o.state;
                v = impact::Add(v, o.dv);
                v.y -= kG * h;                    // the engine's gravity
                p = impact::Add(p, impact::Mul(v, h));
                pp[2] = pp[1]; pp[1] = pp[0]; pp[0] = p; pv[2] = pv[1]; pv[1] = pv[0]; pv[0] = v;
                if (k > frames / 2) {
                    const float pen = rest - impact::Dot(impact::Sub(p, head), n);
                    if (std::fabs(pen) > worstPen) { worstPen = std::fabs(pen); }
                    const float rl = impact::Len(impact::Sub(v, headVel));
                    if (rl > worstRel) { worstRel = rl; }
                }
            }
            *penOut = worstPen; *relOut = worstRel;
        };
        float pen, rel; Ride st;
        ride(up, zero, 240, &pen, &rel, &st);                       // on top of a standing head: it sits
        CHECK(st == Ride::Holds && pen < 0.02f && rel < 0.1f);
        ride(up, { 1.2f, 0, 0 }, 240, &pen, &rel, &st);             // the zombie walks: it rides along
        CHECK(st == Ride::Holds && pen < 0.02f && rel < 0.15f);
        const float c = std::sqrt(0.5f);
        ride({ c, c, 0 }, zero, 4, &pen, &rel, &st);                // a 45 deg shoulder (tan 1 > 0.6): it slides ...
        CHECK(st == Ride::Slides);
        ride({ c, c, 0 }, zero, 90, &pen, &rel, &st);               // ... and is going down it fast (a plane here; a capsule ends)
        CHECK(rel > 3.0f || st == Ride::None || st == Ride::KnockedOff);
        CHECK(RideStep(0.0f, up, { 4.0f, 0, 0 }, zero, 0.016f).state == Ride::KnockedOff);   // a blow takes it off
        CHECK(RideStep(-0.1f, up, zero, zero, 0.016f).state == Ride::None);                  // not touching
        CHECK(RideStep(0.01f, { 1, 0, 0 }, zero, zero, 0.016f).state == Ride::None);         // beside, not on top
        { const RideOut o = RideStep(0.05f, up, { 0, 0.5f, 0 }, zero, 0.016f); CHECK(o.dv.y > 0.0f); }   // never pulls in: a push only
        { const RideOut o = RideStep(-0.02f, up, { 0, 2.0f, 0 }, zero, 0.016f); CHECK(o.dv.y >= 0.0f); }
    }
    CHECK(IsGore("body_remains_d.msh") && IsGore("zombie_head_part_03.msh") && !IsGore("bucket_a.msh") && !IsGore("crate_b.msh"));
    CHECK(PushClassOf(3.5f) == kLightPush && PushClassOf(23.0f) == kMidPush && PushClassOf(60.0f) == kHeavyPush);
    std::printf("physcontact_logic: %d/%d checks passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
