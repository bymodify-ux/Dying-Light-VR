// palmlay_logic_test.cpp - palmlay_logic.h (G3): how a hand lies on what it holds.
#include "../ovr2xr/palmlay_logic.h"
#include <cstdio>
using namespace lay;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static V3 X(Q q) { return hold::Rot(q, { 1, 0, 0 }); }
static V3 Palm(Q q) { return hold::Rot(q, { 0, 0, -1 }); }

int main()
{
    Lie l;
    // ---- zones: only where the hand already is, only if it faces that way ----
    CHECK(ZoneAt("bucket_b.msh", { 0.17f, 0.198f, 0 }, { -1, 0, 0 }, &l) && !std::strcmp(l.what, "round the side") && l.either && l.palm.x < -0.99f && std::fabs(l.fingers.z) > 0.99f);
    CHECK(ZoneAt("bucket_b.msh", { 0, 0.36f, 0.185f }, { 0, -1, 0 }, &l) && !std::strcmp(l.what, "top rim") && !l.either && l.palm.y < -0.99f && l.fingers.z < -0.99f);   // the fingers go in
    CHECK(!ZoneAt("bucket_b.msh", { 0, 0.36f, 0.185f }, { 0, 1, 0 }, &l));            // from below the rim: not that hold
    CHECK(!ZoneAt("bucket_b.msh", { 0.5f, 0.2f, 0 }, { -1, 0, 0 }, &l) && !ZoneAt("cd_box_a.msh", { 0, 0, 0 }, { 0, -1, 0 }, &l));
    for (const GrabZone& z : kGrabZones) { CHECK(std::strstr(z.what, "bail") == nullptr); }   // Jay: no bucket handle
    // ---- the hand: flat to the surface, the fingers as they were, whatever the surface ----
    for (int i = 0; i < 40; ++i) {
        const Q now = hold::Exp({ 0.5f * std::sin(i * 1.3f), 0.5f * std::sin(i * 2.1f), 0.5f * std::sin(i * 0.7f) });
        const V3 n = Norm({ 0.3f * std::sin(i * 3.1f), 0.3f * std::cos(i * 1.7f), 1.0f });
        const Lie s = { Mul(n, -1.0f), {}, false, "" };
        const Q q = LayHand(now, s, -1.0f);
        CHECK(Dot(Palm(q), s.palm) > 0.999f && Dot(X(q), X(now)) > 0.5f);
        CHECK(std::fabs(Len(X(q)) - 1.0f) < 1e-3f && Dot(Cross(X(q), hold::Rot(q, { 0, 1, 0 })), hold::Rot(q, { 0, 0, 1 })) > 0.999f);
        CHECK(Dot(hold::Rot(LayHand(now, { n, {}, false, "" }, 1.0f), { 0, 0, 1 }), n) > 0.999f);     // a hand whose palm is +z
    }
    // either way round: the way that is nearer the hand's own
    CHECK(X(LayHand(Q{}, { { 0, 0, -1 }, { -1, 0.1f, 0 }, true, "" }, -1.0f)).x > 0.9f);
    // a surface behind the hand: it turns as far as a wrist may, no farther
    const Q far = LayHand(Q{}, { { 0, 0, 1 }, {}, false, "" }, -1.0f);
    CHECK(std::fabs(Len(hold::Log(far)) - kMostRad) < 0.02f);
    // half way is half way, the end is the end
    const Q to = hold::Exp({ 0, 1, 0 });
    CHECK(std::fabs(Len(hold::Log(Between(Q{}, to, 0.5f))) - 0.5f) < 1e-3f && Len(Sub(X(Between(Q{}, to, 1.0f)), X(to))) < 1e-4f && Len(hold::Log(Between(Q{}, to, 0.0f))) < 1e-4f);
    CHECK(RealHandle("handle", "jerry_can_steel_full") && RealHandle("handle", "toolbox") && !RealHandle("handle", "bucket_metal") && !RealHandle("lid", "toolbox") && !RealHandle("shell", "drum") &&
          !RealHandle(nullptr, "toolbox") && RealHandle("handle", nullptr));
    // ---- putting down ----
    CHECK(PutDown(2, 0.1f, 0.3f) && !PutDown(0, 0.1f, 0.3f) && !PutDown(3, 1.5f, 0.3f) && !PutDown(3, 0.1f, 4.0f));
    std::printf("palmlay_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
