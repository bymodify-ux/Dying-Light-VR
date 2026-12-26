// bodymap_logic_test.cpp - checks for bodymap_logic.h (B1: the four-layer comparison in a bone frame).
#include "../ovr2xr/bodymap_logic.h"
#include <cstdio>

using namespace bodymap;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 1.0e-4f) { return std::fabs(a - b) <= e; }

// a bone frame: rotation of `deg` about z, uniform scale s, at t
static Mtx34 Frame(float deg, float s, float tx, float ty, float tz)
{
    const float r = deg * 3.14159265f / 180.0f, c = std::cos(r) * s, n = std::sin(r) * s;
    return Mtx34{ { c, -n, 0.0f, tx, n, c, 0.0f, ty, 0.0f, 0.0f, s, tz } };
}

int main()
{
    // ---- ToWorld / ToLocal round trip, with a rotation and a scale ----
    {
        const Mtx34 a = Frame(90.0f, 1.0f, 1.0f, 2.0f, 3.0f);
        const float l[3] = { 1.0f, 0.0f, 0.0f };
        float w[3], back[3];
        ToWorld(a, l, w);
        CHECK(Near(w[0], 1.0f) && Near(w[1], 3.0f) && Near(w[2], 3.0f));   // local +x -> world +y
        CHECK(ToLocal(a, w, back));
        CHECK(Near(back[0], 1.0f) && Near(back[1], 0.0f) && Near(back[2], 0.0f));
        const Mtx34 s = Frame(30.0f, 0.01f, -4.0f, 0.5f, 7.0f);   // a centimetre-scaled frame
        const float p[3] = { 12.0f, -3.0f, 40.0f };
        ToWorld(s, p, w);
        CHECK(ToLocal(s, w, back));
        CHECK(Near(back[0], 12.0f, 1e-2f) && Near(back[1], -3.0f, 1e-2f) && Near(back[2], 40.0f, 1e-2f));
        const Mtx34 z = { { 0 } };
        CHECK(!ToLocal(z, p, back));   // singular: refused
    }
    // ---- the element box ----
    {
        const float mn[3] = { 0.0f, -0.05f, -0.04f }, mx[3] = { 0.30f, 0.05f, 0.04f };   // an upper arm along x
        const Box b = BoxFrom(mn, mx);
        CHECK(b.ok);
        CHECK(b.longAxis == 0);
        CHECK(Near(b.c[0], 0.15f) && Near(b.c[1], 0.0f));
        CHECK(Near(b.flesh, 0.045f));
        CHECK(Near(b.offAxis, 0.0f));
        const float mn2[3] = { 0.0f, 0.0f, -0.04f }, mx2[3] = { 0.30f, 0.10f, 0.04f };   // the flesh all on one side: 5 cm off the axis
        const Box b2 = BoxFrom(mn2, mx2);
        CHECK(Near(b2.offAxis, 0.05f));
        const float zero[3] = { 0, 0, 0 };
        CHECK(!BoxFrom(zero, zero).ok);                  // an unfilled box
        CHECK(!BoxFrom(mx, mn).ok);                      // min > max
        const float big[3] = { 4.0f, 0.1f, 0.1f };
        CHECK(!BoxFrom(zero, big).ok);                   // a 4 m side: a wrong read
        const float nan3[3] = { NAN, 0, 0 };
        CHECK(!BoxFrom(nan3, mx).ok);
    }
    // ---- hitbox sizes ----
    {
        const float sp[3] = { 0.1f, 0, 0 }, cap[3] = { 0.05f, 0.2f, 0 }, bx[3] = { 0.1f, 0.4f, 0.2f };
        CHECK(Near(HitSizeOf(1, sp).thick, 0.1f) && Near(HitSizeOf(1, sp).len, 0.2f));
        CHECK(Near(HitSizeOf(2, cap).thick, 0.05f) && Near(HitSizeOf(2, cap).len, 0.3f));
        CHECK(Near(HitSizeOf(3, bx).len, 0.4f) && Near(HitSizeOf(3, bx).thick, 0.075f));
        CHECK(HitSizeOf(0, bx).len == 0.0f);
    }
    // ---- one part: all layers agree ----
    {
        PartIn in{};
        in.bone = Frame(0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
        in.hasBox = true;
        const float mn[3] = { 0.0f, -0.05f, -0.05f }, mx[3] = { 0.30f, 0.05f, 0.05f };
        for (int k = 0; k < 3; ++k) { in.boxMin[k] = mn[k]; in.boxMax[k] = mx[k]; }
        in.hasBody = true;
        in.body[0] = 0.15f; in.body[1] = 0.0f; in.body[2] = 1.0f;
        in.hitShape = 2;
        in.hitC[0] = 0.16f; in.hitC[1] = 0.0f; in.hitC[2] = 1.0f;
        in.hitPrm[0] = 0.05f; in.hitPrm[1] = 0.20f;
        const PartOut o = Compare(in);
        CHECK(o.ok && o.box.ok && o.hasBody && o.hasHit);
        CHECK(Near(o.skinBody, 0.0f) && Near(o.skinHit, 0.01f) && Near(o.bodyHit, 0.01f));
        CHECK(Near(o.thickDiff, 0.0f) && Near(o.lenDiff, 0.0f));
        CHECK(o.named == 0);
    }
    // ---- one part: the body 6 cm off, the hitbox 4 cm too fat -> named ----
    {
        PartIn in{};
        in.bone = Frame(90.0f, 1.0f, 2.0f, 0.0f, 0.0f);
        in.hasBox = true;
        const float mn[3] = { 0.0f, -0.05f, -0.05f }, mx[3] = { 0.30f, 0.05f, 0.05f };
        for (int k = 0; k < 3; ++k) { in.boxMin[k] = mn[k]; in.boxMax[k] = mx[k]; }
        float lb[3] = { 0.15f, 0.06f, 0.0f }, wb[3];   // body: 6 cm off the box centre, in the bone frame
        ToWorld(in.bone, lb, wb);
        in.hasBody = true;
        for (int k = 0; k < 3; ++k) { in.body[k] = wb[k]; }
        float lh[3] = { 0.15f, 0.0f, 0.0f }, wh[3];
        ToWorld(in.bone, lh, wh);
        in.hitShape = 1;
        for (int k = 0; k < 3; ++k) { in.hitC[k] = wh[k]; }
        in.hitPrm[0] = 0.09f;
        const PartOut o = Compare(in);
        CHECK(Near(o.body[1], 0.06f, 1e-3f));        // read back in the bone frame, whatever the world rotation
        CHECK(Near(o.skinBody, 0.06f, 1e-3f));
        CHECK(Near(o.bodyHit, 0.06f, 1e-3f));
        CHECK(Near(o.skinHit, 0.0f, 1e-3f));
        CHECK(Near(o.thickDiff, 0.04f, 1e-3f));
        CHECK(o.named == 3);                         // skin-body, body-hit, the fat hitbox
    }
    // ---- a centimetre-scaled bone frame: the numbers still come out in metres ----
    {
        PartIn in{};
        in.bone = Frame(45.0f, 0.01f, 1.0f, 1.0f, 1.0f);
        in.hasBox = true;
        const float mn[3] = { 0.0f, -5.0f, -5.0f }, mx[3] = { 30.0f, 5.0f, 5.0f };   // local units = cm
        for (int k = 0; k < 3; ++k) { in.boxMin[k] = mn[k]; in.boxMax[k] = mx[k]; }
        float lb[3] = { 15.0f, 4.0f, 0.0f }, wb[3];
        ToWorld(in.bone, lb, wb);
        in.hasBody = true;
        for (int k = 0; k < 3; ++k) { in.body[k] = wb[k]; }
        const PartOut o = Compare(in);
        CHECK(Near(o.scale[0], 0.01f, 1e-5f));
        CHECK(Near(o.box.half[0], 0.15f, 1e-4f) && Near(o.box.flesh, 0.05f, 1e-4f));
        CHECK(Near(o.body[0], 0.15f, 1e-3f) && Near(o.body[1], 0.04f, 1e-3f));
        CHECK(Near(o.skinBody, 0.04f, 1e-3f));
        CHECK(o.named == 1);
    }
    // ---- missing layers: alive (no ragdoll) and no box ----
    {
        PartIn in{};
        in.bone = Frame(0.0f, 1.0f, 0, 0, 0);
        PartOut o = Compare(in);
        CHECK(o.ok && !o.box.ok && !o.hasBody && !o.hasHit);
        CHECK(o.skinBody < 0.0f && o.skinHit < 0.0f && o.bodyHit < 0.0f && o.named == 0);
        in.bone = Mtx34{ { 0 } };
        o = Compare(in);
        CHECK(!o.ok);
    }
    // ---- which bone a body drives ----
    {
        const float boxes[3][3] = { { 0, 0, 1.0f }, { 0, 0, 1.5f }, { 0.3f, 0, 1.4f } };
        const bool has[3] = { true, true, true };
        const float b1[3] = { 0.02f, 0, 1.48f }, b2[3] = { 0.28f, 0, 1.4f };
        CHECK(NearestBone(b1, boxes, has, 3) == 1);
        CHECK(NearestBone(b2, boxes, has, 3) == 2);
        const bool none[3] = { false, false, false };
        CHECK(NearestBone(b1, boxes, none, 3) == -1);
    }
    // ---- once per type, class and state ----
    {
        Seen s{};
        int a = 0, b = 0;
        const unsigned z = ClassKey("ZombieLogicModule"), v = ClassKey("VolatileLogicModule");
        CHECK(z != v && z != 0 && ClassKey("") == 0 && ClassKey(nullptr) == 0);
        CHECK(FirstOf(s, &a, z, false));
        CHECK(!FirstOf(s, &a, z, false));
        CHECK(FirstOf(s, &a, z, true));
        CHECK(FirstOf(s, &a, v, false));   // same ragdoll file, another class: its own table
        CHECK(FirstOf(s, &b, z, false));
        CHECK(!FirstOf(s, &b, z, false));
    }
    std::printf("bodymap_logic: %d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
