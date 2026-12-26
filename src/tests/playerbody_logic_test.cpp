// playerbody_logic_test.cpp - playerbody_logic.h (H1): the player's body as shapes, and where a held prop stops against them.
#include "../ovr2xr/playerbody_logic.h"
#include <cstdio>
#include <initializer_list>

using namespace pbody;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static float Far(V3 a, V3 b) { return Len(Sub(a, b)); }

// a player of 1.67 m eye height at the origin, facing -z
static void Stand(Cap c[kParts], float down = 0.0f) { Build({ 0, 1.67f - down, -0.10f }, { 0, 1.57f - down, 0 }, { 0, 1.57f - down, 0 }, { 0, 0, -1 }, 0.0f, c); }
static V3 Chest(const Cap* c) { return Mul(Add(c[kChest].a, c[kChest].b), 0.5f); }
static Solid Bucket() { Solid s; s.half = { 0.195f, 0.20f, 0.185f }; s.round = true; s.axis = 1; return s; }

int main()
{
    Cap c[kParts];
    Stand(c);
    for (const Cap& k : c) { CHECK(k.r > 0.05f && heavy::Finite(k.a) && heavy::Finite(k.b)); }
    CHECK(c[kHead].a.y > 1.57f && c[kChest].a.y < 1.45f && c[kChest].b.y > 1.15f && std::fabs(c[kHips].a.y - 1.01f) < 0.02f);
    CHECK(c[kThighR].a.x > 0.05f && c[kThighL].a.x < -0.05f);                          // facing -z, right is +x
    CHECK(c[kThighR].b.y < c[kThighR].a.y - 0.40f && std::fabs(c[kThighR].b.z) < 0.15f);   // standing: straight down
    Cap low[kParts];
    Stand(low, 0.60f);                                                                  // a squat / a chair: the knees go forward
    CHECK(low[kThighR].b.z < -0.30f && std::fabs(Far(low[kThighR].a, low[kThighR].b) - kThighM) < 1e-3f);

    // ---- depth ----
    {
        Solid box;
        box.half = { 0.2f, 0.2f, 0.2f };
        const Cap k = { { 0, 0.1f, 0 }, { 0, -0.1f, 0 }, 0.1f };
        V3 n;
        CHECK(std::fabs(Depth(box, { { 0.35f, 0, 0 }, Q{} }, k, &n) + 0.05f) < 1e-4f);                         // 5 cm apart
        CHECK(std::fabs(Depth(box, { { 0.25f, 0, 0 }, Q{} }, k, &n) - 0.05f) < 1e-4f && n.x < -0.99f);         // 5 cm in: the box goes +x
        CHECK(std::fabs(Depth(box, { { 0.15f, 0, 0 }, Q{} }, k, &n) - 0.15f) < 1e-4f && n.x < -0.99f);         // the axis itself inside the box
        CHECK(Depth(box, { { 5, 0, 0 }, Q{} }, k, &n) < -3.0f);
        const Solid b = Bucket();
        CHECK(std::fabs(Depth(b, { { 0.25f, 0, 0 }, Q{} }, k, &n) - 0.04f) < 2e-3f && n.x < -0.99f);
    }

    // ---- a bucket pulled into the chest: it stops on it, whatever the hand does behind ----
    const Solid b = Bucket();
    const V3 chest = Chest(c);
    {
        Stop s;
        uint64_t now = 1000;
        V3 at, n;
        float worst = 0.0f, jump = 0.0f;
        V3 was = { 0, 1.3f, -0.60f };
        for (int i = 0; i <= 90; ++i, now += 11) {
            const float z = -0.60f + 0.55f * i / 90.0f;   // 0.6 m in front -> the bucket's middle 5 cm in front of the spine
            at = StopAt(s, { 0, 1.3f, z }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f);
            worst = std::fmax(worst, Deepest(&b, 1, { at, Q{} }, c, kParts, &n));
            jump = std::fmax(jump, Far(at, was));
            was = at;
        }
        std::printf("a bucket pulled to the spine: stops %.0f mm in front of the chest's axis, deepest %.1f mm, biggest move in one update %.0f mm, part %d, held off %.0f mm\n",
                    (c[kChest].a.z - at.z) * 1e3f, worst * 1e3f, jump * 1e3f, s.part, s.moved * 1e3f);
        CHECK(worst < 0.002f && at.z < -0.25f && s.moved > 0.15f && jump < 0.05f && s.part == kChest);
        // it stands still there: no flicker from one update to the next
        const V3 still = at;
        was = at;
        for (int i = 0; i < 90; ++i, now += 11) { at = StopAt(s, { 0, 1.3f, -0.05f }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f); CHECK(Far(at, still) < 0.004f); }
        // a hand pushed on through the chest: never in the body, and what slides round it does so as a thing moves, not in one update
        for (int i = 0; i < 40; ++i, now += 11) { at = StopAt(s, { 0, 1.3f, -0.05f + 0.005f * i }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f); CHECK(Deepest(&b, 1, { at, Q{} }, c, kParts, &n) < 0.004f && Far(at, was) < 0.07f); was = at; }
        for (int i = 0; i < 60; ++i, now += 11) { at = StopAt(s, { 0, 1.3f, -0.45f }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f); }
        CHECK(Far(at, { 0, 1.3f, -0.45f }) < 1e-3f);   // pulled back out: it is the hand's again
        // the player walks 2 m and turns 90 deg with the stick: the bucket stays in front of the chest
        Cap t[kParts];
        Build({ 2.0f - 0.10f, 1.67f, 0 }, { 2, 1.57f, 0 }, { 2, 1.57f, 0 }, { -1, 0, 0 }, 0.0f, t);
        at = StopAt(s, { 2.0f - 0.05f, 1.3f, 0 }, Q{}, &b, 1, t, kParts, Chest(t), 1.5707963f, now, 0.011f);
        CHECK(Far({ at.x, 0, 0 }, { 2.0f - 0.3f, 0, 0 }) < 0.12f && std::fabs(at.z) < 0.08f && Deepest(&b, 1, { at, Q{} }, t, kParts, &n) < 0.002f);
        // let out to the side: it is the hand's again
        for (int i = 0; i < 30; ++i) { now += 11; at = StopAt(s, { 1.2f, 1.3f, 0.2f }, Q{}, &b, 1, t, kParts, Chest(t), 1.5707963f, now, 0.011f); }
        CHECK(Far(at, { 1.2f, 1.3f, 0.2f }) < 1e-3f && s.moved < 1e-3f);
    }
    // ---- taken while it already stands in the body (test 43: a barrel 0.35 m in): it comes out within the slide limit ----
    {
        Solid barrel;
        barrel.half = { 0.30f, 0.45f, 0.30f };
        barrel.round = true;
        Stop s;
        uint64_t now = 1000;
        V3 n, at, was = { 0, 0.6f, -0.30f };
        float jump = 0.0f;
        for (int i = 0; i < 90; ++i, now += 11) { at = StopAt(s, { 0, 0.6f, -0.30f }, Q{}, &barrel, 1, c, kParts, chest, 0.0f, now, 0.011f); jump = std::fmax(jump, Far(at, was)); was = at; }
        std::printf("a barrel taken 0.3 m into the body: ends at (%.2f %.2f %.2f), %.1f mm deep, biggest move %.0f mm\n", at.x, at.y, at.z, Deepest(&barrel, 1, { at, Q{} }, c, kParts, &n) * 1e3f, jump * 1e3f);
        CHECK(Deepest(&barrel, 1, { at, Q{} }, c, kParts, &n) < 0.002f && jump < 0.046f);   // the slide limit
    }
    // ---- round the body and back: clear for 0.3 s and it goes to the hand even if it was stuck ----
    {
        Stop s;
        StopAt(s, { 0, 1.3f, -0.45f }, Q{}, &b, 1, c, kParts, chest, 0.0f, 1000, 0.011f);
        V3 at;
        uint64_t now = 1011;
        for (int i = 0; i < 80; ++i, now += 11) { at = StopAt(s, { 0, 1.3f, 0.24f + 0.2f }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f); }
        CHECK(Far(at, { 0, 1.3f, 0.44f }) < 0.01f);
    }
    // ---- K3: a hand behind the body gets it ROUND the body, never through ----
    for (float side : { -0.02f, 0.0f, 0.02f }) {
        Stop s;
        V3 at = StopAt(s, { 0, 1.3f, -0.45f }, Q{}, &b, 1, c, kParts, chest, 0.0f, 1000, 0.011f, true), was = at, n;
        uint64_t now = 1011;
        float deep = 0.0f, jump = 0.0f, took = 0.0f;
        for (int i = 0; i < 200; ++i, now += 11) {
            at = StopAt(s, { side, 1.3f, std::fmin(0.45f, -0.45f + 0.03f * i) }, Q{}, &b, 1, c, kParts, chest, 0.0f, now, 0.011f, true);
            deep = std::fmax(deep, Deepest(&b, 1, { at, Q{} }, c, kParts, &n));
            jump = std::fmax(jump, i ? Far(at, was) : 0.0f);
            was = at;
            if (i > 30 && !(took > 0.0f) && s.moved < 0.02f) { took = 0.011f * (i + 1); }
        }
        std::printf("the hand goes behind the back (%.0f mm aside): round it in %.2f s, deepest %.1f mm, biggest move %.0f mm\n", side * 1e3f, took, deep * 1e3f, jump * 1e3f);
        CHECK(deep < 0.012f && took > 0.3f && took < 1.6f && Far(at, { side, 1.3f, 0.45f }) < 0.01f);
    }
    // ---- K3: where the prop meets the body ----
    {
        hold::Touch t[hold::kTouches];
        Solid box;
        box.half = { 0.3f, 0.3f, 0.1f };
        CHECK(Touches(&box, 1, { { 0, 1.3f, -0.80f }, Q{} }, c, kParts, t) == 0);
        const float skin = c[kChest].a.z - c[kChest].r;
        const Pose at = { { 0, 1.3f, skin - 0.1f + 0.02f }, hold::Exp({ 0, 0.0f, 0.7f }) };   // 2 cm into the chest, rolled
        const int n = Touches(&box, 1, at, c, kParts, t);
        CHECK(n >= 3);
        for (int i = 0; i < n; ++i) {
            const V3 on = Add(at.pos, Rot(at.q, t[i].local));
            const float gap = Dot(Sub(on, t[i].at), t[i].out);
            CHECK(std::fabs(Len(t[i].out) - 1.0f) < 1e-3f && t[i].out.z < -0.9f && gap > -0.03f && gap < kNearM);
            CHECK(std::fabs(Rot(Conj(at.q), Sub(on, at.pos)).z - 0.1f) < 1e-3f);                // on the prop's own face
        }
        CHECK(std::fabs(Dot(Sub(Add(at.pos, Rot(at.q, t[0].local)), t[0].at), t[0].out) + 0.02f) < 2e-3f);   // the deepest first: 2 cm
        // a barrel that stands deep in the body: still the way out, and never more places than there are rows
        Solid barrel;
        barrel.half = { 0.30f, 0.45f, 0.30f };
        barrel.round = true;
        const int m = Touches(&barrel, 1, { { 0, 0.8f, -0.20f }, Q{} }, c, kParts, t);
        CHECK(m == hold::kTouches);
        for (int i = 0; i < m; ++i) { CHECK(heavy::Finite(t[i].out) && Dot(Sub(Add(V3{ 0, 0.8f, -0.20f }, t[i].local), t[i].at), t[i].out) < kNearM); }
    }
    // ---- K3: what is loose and inside comes out ----
    CHECK(ExpelImpulse(20.0f, 0.36f, 0.0f, 0.0f) == kRestNs && ExpelImpulse(20.0f, 0.02f, 0.0f, 0.0f) == 0.0f);   // test 45's barrel; a thing one only touches
    CHECK(std::fabs(ExpelImpulse(20.0f, 0.10f, 6.0f, 6.0f) - 20.0f * 6.6f) < 0.1f);                                  // thrown at the player: stopped whole
    CHECK(ExpelImpulse(5.0f, 0.10f, -2.0f, 2.0f) == 0.0f && ExpelImpulse(5.0f, -0.1f, 3.0f, 3.0f) == 0.0f && ExpelImpulse(5.0f, 0.1f, NAN, 3.0f) == 0.0f);
    {
        // the barrel in the thigh on a floor (friction 0.5): out to the skin, one push per 40 ms
        float x = 0.36f, v = 0.0f, top = 0.0f;
        int n = 0;
        for (; n < 400 && x > kRestInM; ++n) {
            if (n % 2 == 0) { v += ExpelImpulse(20.0f, x, -v, std::fabs(v)) / 20.0f; }
            v = std::fmax(0.0f, v - 0.5f * 9.81f * 0.02f);
            x -= v * 0.02f;
            top = std::fmax(top, v);
        }
        std::printf("test 45's 20 kg barrel, 0.36 m in the thigh: out in %.1f s, at most %.2f m/s\n", n * 0.02f, top);
        CHECK(x <= kRestInM && n < 150 && top < 1.5f);
    }
    // ---- nothing known: the hand's own place ----
    {
        Stop s;
        CHECK(Far(StopAt(s, { 1, 2, 3 }, Q{}, &b, 1, c, 0, chest, 0.0f, 1000, 0.011f), { 1, 2, 3 }) == 0.0f && !s.on);
        CHECK(Far(StopAt(s, { 1, 2, 3 }, Q{}, &b, 0, c, kParts, chest, 0.0f, 1000, 0.011f), { 1, 2, 3 }) == 0.0f);
    }
    // ---- loose things: only what moves by itself, softly ----
    CHECK(OutImpulse(5.0f, 0.02f, 2.0f, 2.0f) > 10.0f && OutImpulse(5.0f, 0.02f, 2.0f, 2.0f) <= kPushMaxNs);
    CHECK(OutImpulse(5.0f, 0.02f, 2.0f, 0.1f) == 0.0f);      // the player walks into it: not ours
    CHECK(OutImpulse(5.0f, -0.01f, 2.0f, 2.0f) == 0.0f && OutImpulse(5.0f, 0.02f, -3.0f, 3.0f) == 0.0f);   // outside; already leaving
    CHECK(OutImpulse(60.0f, 0.10f, 3.0f, 3.0f) == kPushMaxNs);
    std::printf("playerbody_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
