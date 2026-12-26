// rowsim.h - a little solver for tests: bodies under gravity and the joint rows of physhold_logic.h (J v = c - cfm * force, lo <= force <= hi), 50 steps a
// second, as the engine's (projected Gauss-Seidel; the engine solves the same rows exactly).
#pragma once
#include "../ovr2xr/physhold_logic.h"

namespace rowsim {

using namespace hold;
constexpr float kH = 0.02f, kG = 9.81f;
inline Body Box(V3 pos, float kg, V3 size)
{
    Body b;
    b.pos = pos;
    b.mass = kg;
    b.invI[0] = 12.0f / (kg * (size.y * size.y + size.z * size.z));
    b.invI[4] = 12.0f / (kg * (size.x * size.x + size.z * size.z));
    b.invI[8] = 12.0f / (kg * (size.x * size.x + size.y * size.y));
    return b;
}
inline V3 VelAt(const Body& b, V3 p) { return Add(b.v, Cross(b.w, Sub(p, b.pos))); }
inline void Push(Body& b, V3 p, V3 forceN) { b.v = Add(b.v, Mul(forceN, kH / b.mass)); b.w = Add(b.w, Mul(InvI(b, Cross(Sub(p, b.pos), forceN)), kH)); }
struct Set { const Row* r; const V3* other; int n; };   // other: the second body's angular part; its linear part is -l
inline void Step(Body& a, Body* b, const Set* sets, int ns, bool gravityA = true, bool gravityB = true, float* forces = nullptr)
{
    if (gravityA) { a.v.y -= kG * kH; }
    if (b && gravityB) { b->v.y -= kG * kH; }
    float f[64] = {};
    for (int it = 0; it < 400; ++it) {
        int at = 0;
        for (int s = 0; s < ns; ++s) {
            for (int k = 0; k < sets[s].n; ++k, ++at) {
                const Row& r = sets[s].r[k];
                const bool two = b && sets[s].other;
                const V3 o = two ? sets[s].other[k] : V3{};
                float jv = Dot(r.l, a.v) + Dot(r.a, a.w), im = Dot(r.l, r.l) / a.mass + Dot(r.a, InvI(a, r.a));
                if (two) { jv -= Dot(r.l, b->v) + Dot(o, b->w); im += Dot(r.l, r.l) / b->mass + Dot(o, InvI(*b, o)); }
                const float k2 = im * kH + r.cfm;
                if (!(k2 > 0.0f) || (r.lo == 0.0f && r.hi == 0.0f)) { continue; }
                float want = f[at] + (r.c - r.cfm * f[at] - jv) / k2;
                want = want < r.lo ? r.lo : want > r.hi ? r.hi : want;
                const float d = (want - f[at]) * kH;
                f[at] = want;
                a.v = Add(a.v, Mul(r.l, d / a.mass));
                a.w = Add(a.w, Mul(InvI(a, r.a), d));
                if (two) { b->v = Sub(b->v, Mul(r.l, d / b->mass)); b->w = Sub(b->w, Mul(InvI(*b, o), d)); }
            }
        }
    }
    if (forces) { for (int i = 0; i < 64; ++i) { forces[i] = f[i]; } }
    const auto move = [](Body& x) { x.pos = Add(x.pos, Mul(x.v, kH)); x.q = NormQ(MulQ(Exp(Mul(x.w, kH)), x.q)); };
    move(a);
    if (b) { move(*b); }
}

}  // namespace rowsim
