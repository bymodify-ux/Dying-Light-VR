// cart.cpp - R5 (cart.h). The cart's collision has no wheels: it stands on two slabs. cart_logic.h's six rows carry it on its four wheels instead, a
// finger's width clear of the ground; the ground under each wheel is found with the engine's ray. What lies in the basket is found the way any
// container's load is (propopen.cpp) and is taken along by a soft force that the cart feels back.
// Public test 2: no [CART] line in 36 minutes. The look round asked the prop index for 15 m; the index refuses any query over 4096 of its 2 m cells
// (15 m and the largest prop's half-size is 17 cells a side), and answered nothing. 10 m now. Every refusal is logged once per cart.
#include "cart.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "cart_logic.h"
#include "heavyprop.h"         // ObjXf, BodyMotion
#include "impact.h"            // whose push it is
#include "lidhand.h"           // LidObjWorld
#include "physjoint.h"
#include "physworld.h"         // PhysWorldRayOwner
#include "propguard.h"
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "propopen.h"          // PropOpenContents
#include "proppush_logic.h"    // push::Steady
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

#include "cart_props.inc"

using hold::V3;
using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
static_assert(sizeof(kCartWheels) / sizeof(kCartWheels[0]) == cart::kWheels, "two rear wheels, then two front ones");

V3 ToV(const float* p) { return { p[0], p[1], p[2] }; }
void FromV(V3 v, float* o) { o[0] = v.x; o[1] = v.y; o[2] = v.z; }

struct Cart {
    void* obj = nullptr; int id = -1, joint = 0;
    cart::Wheels w;
    void* load[12] = {}; int loadId[12] = {}; int nLoad = 0;
    ULONGLONG loadAt = 0, rayAt = 0, lineAt = 0, seenAt = 0, retryAt = 0;
    V3 was; float rolled = 0.0f, top = 0.0f; int onGround = 0;
    bool said = false;
};
Cart g_c[2];
unsigned g_lines = 0;
bool Say() { return g_lines < 300 && ++g_lines; }
// What was said about a cart already: each refusal once.
enum Told : unsigned { kSeen = 1, kFrozen = 2, kAnchored = 4, kNoRoom = 8, kNoDrives = 16, kNoJoint = 32, kNoFit = 64, kTilted = 128 };
struct Said { const void* obj = nullptr; unsigned bits = 0; } g_said[16];
int g_saidNext = 0;
bool Once(const void* obj, unsigned bit)
{
    Said* s = nullptr;
    for (Said& x : g_said) { if (x.obj == obj) { s = &x; break; } }
    if (!s) { s = &g_said[g_saidNext]; g_saidNext = (g_saidNext + 1) % 16; *s = Said{ obj, 0 }; }
    if (s->bits & bit) { return false; }
    s->bits |= bit;
    return Say();
}

Cart* Find(const void* obj)
{
    for (Cart& c : g_c) { if (obj && c.obj == obj) { return &c; } }
    return nullptr;
}
void Drop(Cart& c, const char* why)
{
    if (c.joint) { JointWheelsSet(c.joint, cart::Wheels{}); JointEnd(c.joint); }
    if (why && Say()) { LOG("[CART] %p is off its wheels: %s", c.obj, why); }
    c = Cart{};
}
// Its wheels in the body's own frame: the mesh frame's points through the object's matrix.
bool Fit(Cart& c)
{
    float W[12], I[12];
    hold::Body b;
    if (!HeavyPropObjXf(c.obj, W, I) || !JointBodyRead(c.obj, 0, &b)) { return false; }
    const auto world = [&W](V3 p, float w) { return V3{ W[0] * p.x + W[1] * p.y + W[2] * p.z + w * W[3], W[4] * p.x + W[5] * p.y + W[6] * p.z + w * W[7], W[8] * p.x + W[9] * p.y + W[10] * p.z + w * W[11] }; };
    const hold::Q in = hold::Conj(b.q);
    for (int k = 0; k < cart::kWheels; ++k) {
        const V3 foot = { kCartWheels[k].at[0], kCartWheels[k].at[1] - kCartWheels[k].radiusM, kCartWheels[k].at[2] };
        c.w.foot[k] = hold::Rot(in, Sub(world(foot, 1.0f), b.pos));
    }
    c.w.roll = hold::Rot(in, Norm(world(ToV(kCartRolls), 0.0f)));
    c.w.up = hold::Rot(in, Norm(world({ 0.0f, 1.0f, 0.0f }, 0.0f)));
    c.w.side = Cross(c.w.up, c.w.roll);
    return Len(c.w.side) > 0.99f;
}
// The ground under each wheel. The ray starts above the wheel's foot; what it meets there may be the cart's own runner - then from the foot down.
void Ground(uintptr_t player, Cart& c, const hold::Body& b)
{
    const V3 up = hold::Rot(b.q, c.w.up);
    for (int k = 0; k < cart::kWheels; ++k) {
        const V3 foot = Add(b.pos, hold::Rot(b.q, c.w.foot[k]));
        float to[3], hit[3], n[3];
        FromV(Sub(foot, Mul(up, cart::kReachM + 0.03f)), to);
        bool got = false;
        static const float kFrom[3] = { 0.06f, 0.004f, -0.004f };
        for (float from : kFrom) {
            float a[3];
            void* owner = nullptr;
            FromV(Add(foot, Mul(up, from)), a);
            if (!PhysWorldRayOwner(player, a, to, hit, n, &owner)) { break; }
            if (owner == c.obj) { continue; }
            got = n[1] > 0.4f;   // a kerb's face is no ground: the cart's own collision meets it
            break;
        }
        if (got) {
            c.w.ground[k] = true;
            c.w.at[k] = ToV(hit);
            c.w.n[k] = Norm(ToV(n));
        } else if (c.w.ground[k] && !(Dot(Sub(foot, c.w.at[k]), c.w.n[k]) < 0.0f && Len(Sub(foot, c.w.at[k])) < 0.06f)) {
            c.w.ground[k] = false;   // (a foot pressed a little into the ground it had keeps that ground)
        }
    }
}
void Load(Cart& c, float dt, ULONGLONG now)
{
    if (now - c.loadAt >= 150) {
        c.loadAt = now;
        void* in[12];
        const int n = PropOpenContents(c.obj, in, 12);
        c.nLoad = 0;
        for (int i = 0; i < n; ++i) {
            if (in[i] && in[i] != c.obj && BodyGrabObjectId(in[i], &c.loadId[c.nLoad])) { c.load[c.nLoad++] = in[i]; }
        }
        if (ImpactIsPlayers(c.obj)) { for (int i = 0; i < c.nLoad; ++i) { ImpactNoteTouch(c.load[i]); } }   // what the cart brings to a zombie, the player brings
    }
    for (int i = 0; i < c.nLoad; ++i) {
        float p[3], v[3], vb[3], w[3];
        PropHit h;
        if (!BodyGrabObjectAlive(c.load[i], c.loadId[i]) || !PropIndexGet(c.load[i], &h) || HeavyPropHoldsObject(c.load[i])) { continue; }
        if (!(h.kind & propidx::kRunning) || !BodyGrabBodyVel(c.load[i], 0, p, v) || !HeavyPropBodyMotion(c.obj, 0, p, vb, w)) { continue; }
        const V3 f = cart::CarryForce(ToV(v), ToV(vb), h.mass);
        if (Len(f) < 1.0f) { continue; }
        float a[3], b[3];
        FromV(Mul(f, push::Steady(1.0f, dt)), a);
        FromV(Mul(f, -push::Steady(1.0f, dt)), b);
        if (BodyGrabPushBody(c.load[i], 0, p, a)) { BodyGrabPushBody(c.obj, 0, p, b); }
        PropGuardWrote(c.load[i], propguard::kShove);
    }
}

}  // namespace

float CartLiftN(const void* obj, float risenM, float handN)
{
    const Cart* c = PropCart ? Find(obj) : nullptr;
    return c && c->joint && c->onGround >= 2 ? cart::LiftN(risenM, handN) : 0.0f;
}

bool CartBarAt(void* obj, const float palm[3], float maxM, float out[3])
{
    PropHit p;
    float W[12], I[12];
    if (!PropCart || !obj || !palm || !PropIndexGet(obj, &p) || std::strncmp(p.mesh, kCartMesh, std::strlen(kCartMesh)) != 0 || !HeavyPropObjXf(obj, W, I)) { return false; }
    const auto world = [&W](const float* q) { return V3{ W[0] * q[0] + W[1] * q[1] + W[2] * q[2] + W[3], W[4] * q[0] + W[5] * q[1] + W[6] * q[2] + W[7], W[8] * q[0] + W[9] * q[1] + W[10] * q[2] + W[11] }; };
    const V3 a = world(kCartBar[0]), b = world(kCartBar[1]), ab = Sub(b, a), h = ToV(palm);
    const float t = std::fmax(0.0f, std::fmin(1.0f, Dot(Sub(h, a), ab) / std::fmax(1e-6f, Dot(ab, ab))));
    const V3 q = Add(a, Mul(ab, t));
    if (!(Len(Sub(q, h)) <= maxM)) { return false; }
    FromV(q, out);
    return true;
}

void CartTick(uintptr_t player)
{
    COSTP("cart");
    static ULONGLONG s_look = 0, s_was = 0;
    const ULONGLONG now = GetTickCount64();
    const float dt = s_was ? std::fmin(0.05f, (now - s_was) / 1000.0f) : 0.0f;
    s_was = now;
    if (!PropCart || !player) { for (Cart& c : g_c) { if (c.obj) { Drop(c, player ? "prop_cart went off" : nullptr); } } return; }
    float P[12];
    if (now - s_look >= 250 && LidObjWorld(reinterpret_cast<void*>(player), P)) {
        s_look = now;
        const float at[3] = { P[3], P[7] + 0.5f, P[11] };
        static PropHit s_h[48];
        const int n = PropIndexNear(at, 10.0f, propidx::kAnyPhys, s_h, 48);
        for (int i = 0; i < n; ++i) {
            const PropHit& h = s_h[i];
            if (std::strncmp(h.mesh, kCartMesh, std::strlen(kCartMesh)) != 0) { continue; }
            if (Once(h.obj, kSeen)) { LOG("[CART] %p '%s' found %.1f m away (%s%s)", h.obj, h.mesh, h.dist, h.kind & propidx::kRunning ? "running" : "frozen", h.anchored ? ", anchored" : ""); }
            if (h.anchored) { if (Once(h.obj, kAnchored)) { LOG("[CART] %p does not roll: it is ANCHORED (a spike stands in it, propguard.cpp)", h.obj); } continue; }
            if (!(h.kind & propidx::kRunning)) { if (Once(h.obj, kFrozen)) { LOG("[CART] %p waits: it is frozen, it rolls once it runs (a hand, a blow)", h.obj); } continue; }
            if (Cart* c = Find(h.obj)) { c->seenAt = now; continue; }
            bool room = false;
            for (Cart& c : g_c) {   // nearest first: the nearest two roll
                if (c.obj) { continue; }
                c = Cart{};
                c.obj = h.obj;
                c.id = h.id;
                c.seenAt = now;
                room = true;
                break;
            }
            if (!room && Once(h.obj, kNoRoom)) { LOG("[CART] %p does not roll: two nearer carts roll already", h.obj); }
        }
    }
    for (Cart& c : g_c) {
        if (!c.obj) { continue; }
        if (!BodyGrabObjectAlive(c.obj, c.id)) { Drop(c, nullptr); continue; }
        if (now - c.seenAt > 1500) { Drop(c, "its physics stopped, or it is far away"); continue; }
        if (c.joint && !JointAlive(c.joint)) { c.joint = 0; }
        if (!c.joint) {
            if (now < c.retryAt) { continue; }
            if (!JointDrivesOk()) { if (Once(c.obj, kNoDrives)) { LOG("[CART] %p does not roll: JointDrivesOk says no (the joint layer is off or the engine's layout is not ours)", c.obj); } continue; }
            c.retryAt = now + 1000;
            c.joint = JointCreateWheels(c.obj, 0);
            if (!c.joint) { if (Once(c.obj, kNoJoint)) { LOG("[CART] %p does not roll: JointCreateWheels refused (see [JOINT])", c.obj); } continue; }
            if (!Fit(c)) { JointEnd(c.joint); c.joint = 0; if (Once(c.obj, kNoFit)) { LOG("[CART] %p does not roll: its wheels could not be placed (no frame or no body)", c.obj); } continue; }
            if (!c.said && Say()) { c.said = true; LOG("[CART] %p stands on its wheels now", c.obj); }
        }
        hold::Body b;
        if (!JointBodyRead(c.obj, 0, &b)) { continue; }
        float p[3], v[3], w[3];
        FromV(b.pos, p);
        const bool m = HeavyPropBodyMotion(c.obj, 0, p, v, w);
        const float speed = m ? Len(ToV(v)) : 0.0f;
        const bool moving = speed > 0.02f || (m && Len(ToV(w)) > 0.05f);
        if (moving || now - c.rayAt >= 200) {
            c.rayAt = now;
            Ground(player, c, b);
            c.w.on = true;
            c.w.still = speed < 0.05f;
            JointWheelsSet(c.joint, c.w);
            c.onGround = cart::Standing(c.w);
            if (!c.onGround && Once(c.obj, kTilted)) { LOG("[CART] %p: no wheel finds the ground under it (tipped over, or lifted): it is a plain prop until one does", c.obj); }
        }
        if (moving) { Load(c, dt, now); }
        if (speed > 0.5f && ImpactIsPlayers(c.obj)) { ImpactNoteTouch(c.obj); }   // pushed or let go rolling: what it runs into, the player ran into
        if (c.rolled == 0.0f) { c.was = b.pos; }
        c.rolled += Len(Sub(b.pos, c.was)) + 1e-6f;
        c.was = b.pos;
        c.top = std::fmax(c.top, speed);
        if (now - c.lineAt >= 1000) {
            c.lineAt = now;
            if (c.top > 0.2f && m && Say()) {
                const V3 vv = ToV(v);
                LOG("[CART] %p: %.1f m/s (%.1f along its length, %.1f sideways), up to %.1f, turning %.1f rad/s, %d wheels on the ground, %d things in the basket, %.1f m rolled in all", c.obj,
                    speed, Dot(vv, hold::Rot(b.q, c.w.roll)), Dot(vv, hold::Rot(b.q, c.w.side)), c.top, w[1], c.onGround, c.nLoad, c.rolled);
            }
            c.top = 0.0f;
        }
    }
}

}  // namespace dlvr
