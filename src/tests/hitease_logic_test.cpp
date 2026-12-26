// Tests for hitease_logic.h - an enemy's hit shakes the view less, a run and the player's own head are left alone.
#include <cstdio>
#include "hitease_logic.h"

using namespace dlvr;
using hitcam::V3;
static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

static const V3 kEye = { 0.0f, 1.7f, 0.1f }, kHead = { 0.3f, 1.65f, -0.2f };
static V3 Add(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static void Calm(hitease::Ease& s, float c, float sn, int n = 60)
{
    float j;
    for (int i = 0; i < n; ++i) { hitease::Step(s, kEye, {}, kHead, c, sn, false, 0.25f, 0.014f, &j); }
}
static void a_hit_is_cut()
{
    for (int turn = 0; turn < 4; ++turn) {   // whichever way the body faces
        const float c = std::cos(turn * 1.1f), sn = std::sin(turn * 1.1f);
        hitease::Ease s;
        Calm(s, c, sn);
        const V3 eye = Add(kEye, { 0.15f, 0.12f, 0.0f });
        float j = 0.0f, biggest = 0.0f;
        V3 o;
        for (int i = 0; i < 4; ++i) { o = hitease::Step(s, eye, {}, kHead, c, sn, true, 0.25f, 0.014f, &j); biggest = std::fmax(biggest, j); }
        CHECK(o.x < -0.04f && o.y < -0.03f);                       // against the jolt, in the world
        CHECK(std::fabs(o.x) < 0.15f && std::fabs(o.y) < 0.12f);   // never past where it came from
        CHECK(biggest > 0.08f);
        CHECK(hitcam::Len(o) <= hitease::kMostM + 1e-4f);
    }
}
static void keep_one_is_today()
{
    hitease::Ease s;
    Calm(s, 1.0f, 0.0f);
    float j;
    for (int i = 0; i < 20; ++i) { CHECK(hitcam::Len(hitease::Step(s, Add(kEye, { 0.2f, 0.0f, 0.0f }), {}, kHead, 1.0f, 0.0f, true, 1.0f, 0.014f, &j)) < 1e-6f); }
}
static void it_does_not_stay_off_the_body()
{
    hitease::Ease s;
    Calm(s, 1.0f, 0.0f);
    float j;
    V3 o;
    const V3 eye = Add(kEye, { 0.25f, 0.0f, 0.0f });
    for (int i = 0; i < 200; ++i) { o = hitease::Step(s, eye, {}, kHead, 1.0f, 0.0f, true, 0.25f, 0.014f, &j); }
    CHECK(hitcam::Len(o) < 1e-3f);   // a pose that is held is followed
    hitease::Ease t;
    Calm(t, 1.0f, 0.0f);
    float before = 0.0f, step = 0.0f;
    for (int i = 0; i < 60; ++i) {   // the reaction ends: it lets go without a jump
        o = hitease::Step(t, eye, {}, kHead, 1.0f, 0.0f, i < 8, 0.25f, 0.014f, &j);
        if (i >= 8) { step = std::fmax(step, std::fabs(o.x - before)); }
        before = o.x;
    }
    CHECK(step < 0.012f);
    CHECK(hitcam::Len(o) < 1e-3f);
}
static void the_real_head_is_never_held_back()
{
    for (int carried = 0; carried < 2; ++carried) {   // the eye bone carries the real head's movement, or it does not
        hitease::Ease s;
        Calm(s, 1.0f, 0.0f);
        float j;
        for (int i = 1; i <= 30; ++i) {   // a flinch of 0.3 m, 0.7 m/s, during a hit
            const V3 m = { 0.01f * i, -0.005f * i, 0.0f };
            const V3 o = hitease::Step(s, carried ? Add(kEye, m) : kEye, {}, Add(kHead, m), 1.0f, 0.0f, true, 0.25f, 0.014f, &j);
            CHECK(hitcam::Len(o) < 1e-6f);
        }
    }
}
static void running_is_left_alone()
{
    hitease::Ease s;
    float j;
    for (int i = 0; i < 200; ++i) {   // 4 m/s; the eye read one update late every other time (test 16: 42 turns a second)
        const V3 feet = { 0.0f, 0.0f, 0.056f * i };
        const V3 eye = Add(Add(kEye, feet), { 0.0f, 0.0f, (i & 1) ? -0.056f : 0.0f });
        const V3 o = hitease::Step(s, eye, feet, kHead, 1.0f, 0.0f, i > 60, 0.25f, 0.014f, &j);
        if (i > 60) { CHECK(hitcam::Len(o) < 1e-6f); }
    }
}
static void no_hit_no_change_and_a_teleport_begins_anew()
{
    hitease::Ease s;
    Calm(s, 1.0f, 0.0f);
    float j;
    CHECK(hitcam::Len(hitease::Step(s, Add(kEye, { 0.3f, 0.3f, 0.0f }), {}, kHead, 1.0f, 0.0f, false, 0.25f, 0.014f, &j)) < 1e-6f);
    CHECK(hitcam::Len(hitease::Step(s, { 100.0f, 1.0f, 0.0f }, { 50.0f, 0.0f, 0.0f }, kHead, 1.0f, 0.0f, true, 0.25f, 0.014f, &j)) < 1e-6f);
    CHECK(hitcam::Len(hitease::Step(s, { std::nanf(""), 1.0f, 0.0f }, {}, kHead, 1.0f, 0.0f, true, 0.25f, 0.014f, &j)) < 1e-6f);
}
static void a_view_jump_is_seen_and_a_run_is_not()
{
    hitease::Jump v;
    CHECK(v.Step(kEye, {}, kHead, 1.0f, 0.0f, 0.014f) == 0.0f);
    CHECK(v.Step(kEye, {}, kHead, 1.0f, 0.0f, 0.014f) == 0.0f);
    CHECK(v.Step(Add(kEye, { 0.0f, 0.4f, 0.0f }), {}, kHead, 1.0f, 0.0f, 0.014f) > 0.3f);   // the crouch lift of test 16
    CHECK(v.Step(Add(kEye, { 0.0f, 0.4f, 0.0f }), {}, kHead, 1.0f, 0.0f, 0.014f) == 0.0f);
    hitease::Jump w;
    for (int i = 0; i < 200; ++i) {
        const V3 feet = { 0.0f, 0.0f, 0.056f * i }, head = Add(kHead, { 0.01f * i, 0.0f, 0.0f });
        const float j = w.Step(Add(Add(kEye, feet), { 0.0f, 0.0f, (i & 1) ? -0.056f : 0.0f }), feet, head, 1.0f, 0.0f, 0.014f);
        if (i > 60) { CHECK(j == 0.0f); }
    }
}
int main()
{
    a_view_jump_is_seen_and_a_run_is_not();
    a_hit_is_cut();
    keep_one_is_today();
    it_does_not_stay_off_the_body();
    the_real_head_is_never_held_back();
    running_is_left_alone();
    no_hit_no_change_and_a_teleport_begins_anew();
    if (!g_fail) { std::printf("all hitease tests passed\n"); }
    return g_fail ? 1 : 0;
}
