// handpass_logic.h: who takes a weapon from the other hand, and that a kept hold does not move.
#include <cstdio>
#include <initializer_list>
#include "../ovr2xr/handpass_logic.h"
static int g_n = 0, g_fail = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
using namespace handpass;
static void Rot(float a, float b, const float t[3], float m[12])
{
    const float ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
    const float r[12] = { cb, 0, sb, t[0], sa * sb, ca, -sa * cb, t[1], -ca * sb, sa, ca * cb, t[2] };
    for (int i = 0; i < 12; ++i) { m[i] = r[i]; }
}
int main()
{
    CHECK(std::fabs(Zone(0.0f) - 0.20f) < 1e-5f && std::fabs(Zone(0.5f) - 0.20f) < 1e-5f && std::fabs(Zone(1.5f) - 0.25f) < 1e-5f);
    CHECK(std::fabs(Zone(9.0f) - 0.30f) < 1e-5f && std::fabs(Zone(NAN) - 0.20f) < 1e-5f);
    for (int t = -1; t < 45; ++t) {   // every item type
        const bool gun = t == 18 || t == 19 || t == 20 || t == 21 || t == 22 || t == 23 || t == 24 || t == 32 || t == 34 || t == 37;
        CHECK(Gun(t) == gun);
        CHECK(Passes(t) == (gun || (t >= 11 && t <= 17)));
        if (!Passes(t)) { CHECK(Decide(t, false, false, 0.0f, 0.0f, 0.3f) == Press::None && Decide(t, true, false, 0.0f, 0.0f, 0.3f) == Press::None); }
    }
    // one hand: at 19 cm it changes hands, at 21 not, at 21 with the hands in motion yes
    CHECK(Decide(12, false, false, 0.19f, 1.0f, Zone(0)) == Press::Take && Decide(18, false, false, 0.19f, 1.0f, Zone(0)) == Press::Take);
    CHECK(Decide(12, false, false, 0.21f, 1.0f, Zone(0)) == Press::None && Decide(12, false, false, 0.21f, 1.0f, Zone(2)) == Press::Take);
    CHECK(Decide(13, false, true, 0.03f, 1.0f, 0.2f) == Press::OnIt);                       // the slide keeps its press
    // two hands: never torn out of the hand that holds it at its grip
    for (int t : { 15, 16, 17, 21, 24, 32, 34, 37 }) {
        CHECK(Decide(t, false, false, 0.05f, 0.02f, 0.3f) == Press::OnIt && Decide(t, false, false, 0.19f, 0.02f, 0.3f) == Press::None);
        CHECK(Decide(t, true, false, 0.05f, 0.15f, 0.3f) == Press::Take);                   // the free main grip is taken again
        CHECK(Decide(t, true, false, 0.05f, 0.40f, 0.3f) == Press::OnIt);
    }
    CHECK(Decide(18, true, false, 0.05f, 0.1f, 0.2f) == Press::Take && Decide(18, true, false, 0.05f, 0.3f, 0.2f) == Press::OnIt);
    {
        const float a[3] = { 0, 0, 0 }, b[3] = { 0, 0, 1 }, p[3] = { 0.1f, 0, 0.5f }, q[3] = { 0, 0, 1.2f };
        CHECK(std::fabs(SegDist(p, a, b) - 0.1f) < 1e-5f && std::fabs(SegDist(q, a, b) - 0.2f) < 1e-5f && std::fabs(SegDist(q, a, a) - 1.2f) < 1e-5f);
    }
    for (int i = 0; i < 24; ++i) {   // kept, then placed again: the weapon has not moved; then it goes with the hand
        const float th[3] = { 0.3f * i, 1.5f, -0.2f * i }, tw[3] = { 0.3f * i + 0.2f, 1.4f, -0.2f * i + 0.35f }, tn[3] = { 5, 1, 2 };
        float H[12], W[12], rel[12], out[12], S[12];
        Rot(0.4f * i, 0.7f * i, th, H);
        Rot(1.1f * i, -0.3f * i, tw, W);
        for (int k = 0; k < 12; ++k) { S[k] = W[k] * (k % 4 == 3 ? 1.0f : 1.07f); }   // an item with a scale
        CHECK(Keep(H, S, rel) && Place(H, rel, out));
        float e = 0.0f;
        for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(out[k] - W[k])); }
        CHECK(e < 2e-5f);
        float N[12], back[12];
        Rot(-0.2f * i, 0.9f, tn, N);
        CHECK(Place(N, rel, out) && Keep(N, out, back));
        e = 0.0f;
        for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(back[k] - rel[k])); }
        CHECK(e < 2e-5f);
    }
    {
        float z[12] = {}, i12[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 }, rel[12];
        CHECK(!Keep(z, i12, rel) && !Keep(i12, z, rel));
        i12[3] = NAN;
        CHECK(!Keep(i12, i12, rel));
    }
    // M6: the free grip of a kept gun is taken from as far as the magnet reaches, and no further
    CHECK(Decide(21, true, false, 0.05f, 0.19f, kZoneM) == Press::Take && Decide(21, true, false, 0.05f, 0.26f, kZoneM) == Press::OnIt);
    CHECK(Decide(21, true, false, 0.05f, 0.28f, kZoneFastM) == Press::Take && Decide(21, true, false, 0.2f, 0.32f, kZoneFastM) == Press::None);
    {   // HP1: a squeeze the loot query holds back for a poll or two still counts, once
        Squeeze s;
        int took = 0;
        CHECK(SqueezeStep(s, false, false, 1, 0, &took) == SqueezeEnd::None);
        CHECK(SqueezeStep(s, true, true, 1, 10, &took) == SqueezeEnd::None && SqueezeStep(s, true, true, 1, 20, &took) == SqueezeEnd::None);
        CHECK(SqueezeStep(s, true, false, 2, 32, &took) == SqueezeEnd::Free && took == 2);        // where the hand is now
        for (int t = 40; t < 400; t += 10) { CHECK(SqueezeStep(s, true, false, 1, t, &took) == SqueezeEnd::None); }
        CHECK(SqueezeStep(s, false, false, 1, 400, &took) == SqueezeEnd::None);
        CHECK(SqueezeStep(s, true, true, 1, 410, &took) == SqueezeEnd::None);
        CHECK(SqueezeStep(s, true, false, 0, 430, &took) == SqueezeEnd::Free && took == 1);       // it swung past meanwhile
        took = 0;
        SqueezeStep(s, false, false, 0, 440, &took);
        CHECK(SqueezeStep(s, true, false, 0, 450, &took) == SqueezeEnd::Free && took == 0);       // nothing there: a miss, not the last one's
        SqueezeStep(s, false, false, 0, 460, &took);
        CHECK(SqueezeStep(s, true, true, 1, 500, &took) == SqueezeEnd::None && SqueezeStep(s, true, true, 1, 750, &took) == SqueezeEnd::None);
        CHECK(SqueezeStep(s, true, true, 1, 751, &took) == SqueezeEnd::Owned && SqueezeStep(s, true, false, 1, 760, &took) == SqueezeEnd::None);
        SqueezeStep(s, false, false, 0, 770, &took);
        CHECK(SqueezeStep(s, true, true, 1, 780, &took) == SqueezeEnd::None && SqueezeStep(s, false, true, 1, 790, &took) == SqueezeEnd::Opened);
        CHECK(took == 0);
    }
    // HP2, the four cases: a gun kept by the hand at its foregrip (0.28 m from the trigger grip, as in test 15), drawn up to 35 deg off its line; the
    // hand that comes back is where the trigger grip IS, not where a straight gun would have it. Left and right are one rule.
    for (int side = 0; side < 2; ++side) {
        for (int type : { 18, 19, 21, 24, 34, 37 }) {
            for (float turn : { 0.0f, 0.35f, 0.6f }) {
                const float at[3] = { side ? -0.1f : 0.1f, 1.3f, 0.4f }, fore[3] = { 0.0f, 0.02f, 0.28f };
                float H[12], W[12], rel[12], drawn[12], H2[12];
                Rot(0.2f, side ? -0.4f : 0.4f, at, H);
                for (int k = 0; k < 12; ++k) { W[k] = H[k]; }
                for (int r = 0; r < 3; ++r) { W[4 * r + 3] = H[4 * r + 3] - (H[4 * r] * fore[0] + H[4 * r + 1] * fore[1] + H[4 * r + 2] * fore[2]); }
                CHECK(Keep(H, W, rel));
                Rot(0.2f + turn, side ? -0.4f : 0.4f, at, H2);                              // the wrist that keeps it has turned
                CHECK(Place(H2, rel, drawn));
                const float g[3] = { drawn[3], drawn[7], drawn[11] }, muzzle[3] = { at[0] + H2[2] * 0.3f, at[1] + H2[6] * 0.3f, at[2] + H2[10] * 0.3f };
                const float grip[3] = { g[0] + 0.05f, g[1], g[2] }, body[3] = { at[0], at[1] + 0.03f, at[2] };
                CHECK(Decide(type, true, false, SegDist(grip, g, muzzle), SegDist(grip, g, g), kZoneM) == Press::Take);     // the trigger again
                CHECK(Decide(type, true, false, SegDist(body, g, muzzle), SegDist(body, g, g), kZoneM) == Press::OnIt);    // the foregrip side
            }
        }
    }
    // and the hand that stays: no new squeeze, though the gun has turned away from it a little; never without the hand-over
    CHECK(Stays(true, false, 0.05f) && Stays(false, true, 0.2f) && !Stays(false, false, 0.2f) && !Stays(false, true, 0.3f) && !Stays(false, true, -0.001f));
    // HP3: test 15, 08:44:46: 0.12 m off the weapon, 0.117 m from the slot -> the weapon's. A medkit under the hand stays the vest's.
    CHECK(KeepsPress(0.12f, 0.117f) && KeepsPress(0.05f, 0.03f) && !KeepsPress(0.12f, 0.031f) && !KeepsPress(0.2f, 0.1f));
    CHECK(!KeepsPress(-0.001f, 0.1f) && !KeepsPress(-0.001f, -1.0f) && KeepsPress(0.0f, 0.0f) && KeepsPress(0.1f, -1.0f));
    // HP4: one-handed at its main grip unless the hand is clearly up its body; two-handed where the hand holds it (M4)
    for (int t : { 11, 12, 13, 14, 18 }) { CHECK(!KeepsBody(t, 0.05f) && !KeepsBody(t, 0.24f) && KeepsBody(t, 0.26f) && !KeepsBody(t, 1.6f)); }
    for (int t : { 15, 16, 17, 19, 21, 24, 37 }) { CHECK(!KeepsBody(t, 0.09f) && KeepsBody(t, 0.11f) && !KeepsBody(t, 1.6f)); }
    for (int i = 0; i < 40; ++i) {   // the ease: begins where it was, ends at the grip, stays a rotation, never turns or moves back
        const float ta[3] = { 0.1f * i, 1.0f, 0.2f }, tb[3] = { 0.1f * i + 0.15f, 1.1f, 0.1f };
        float A[12], B[12], o[12], last = 9.0f, lastM = 9.0f;
        Rot(0.31f * i, 0.17f * i, ta, A);
        Rot(0.31f * i + 0.6f, -0.4f * i, tb, B);
        for (int n = 0; n <= 10; ++n) {
            Ease(A, B, 0.1f * n, o);
            float e = 0.0f, m = 0.0f, tr = 0.0f, ortho = 0.0f;
            for (int k = 0; k < 12; ++k) { e = std::fmax(e, std::fabs(o[k] - (n ? B[k] : A[k]))); }
            for (int r = 0; r < 3; ++r) { m += (o[4 * r + 3] - B[4 * r + 3]) * (o[4 * r + 3] - B[4 * r + 3]); }
            for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { tr += o[4 * r + c] * B[4 * r + c]; } }
            for (int c = 0; c < 3; ++c) { for (int d = 0; d < 3; ++d) { ortho = std::fmax(ortho, std::fabs(o[c] * o[d] + o[4 + c] * o[4 + d] + o[8 + c] * o[8 + d] - (c == d ? 1.0f : 0.0f))); } }
            const float ang = std::acos(std::fmax(-1.0f, std::fmin(1.0f, (tr - 1.0f) * 0.5f)));
            CHECK((n != 0 && n != 10) || e < 2e-3f);
            CHECK(ortho < 1e-4f && ang <= last + 2e-3f && m <= lastM + 1e-5f);
            last = ang;
            lastM = m;
        }
    }
    std::printf("handpass_logic: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
