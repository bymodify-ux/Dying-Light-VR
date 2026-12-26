// headwear.cpp - N3 / K4 (headwear.h).
#include "headwear.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

#include "bodygrab.h"          // AisNear / ObjectAlive / PushBody
#include "fistswap.h"   // FistSwapHandEmpty
#include "boneblend.h"         // RigTrackingFrameRead, RigGripWorldRead
#include "bodymap_logic.h"
#include "blindprobe_logic.h"   // B1: the [BLIND] caller key
#include "cheats.h"            // CheatBlindAi, CheatHiddenCallers
#include "handcoll.h"          // HandCollisionWorldPos
#include "headpose.h"          // GetHeadPose
#include "headwear_logic.h"
#include "heavyprop.h"         // HeavyPropObjXf
#include "lidhand.h"           // LidObjWorld
#include "physbody.h"
#include "physhold.h"          // HoldTaken
#include "physjoint.h"
#include "physrebar.h"         // PhysTouch, PropPlaceAt
#include "playerbody.h"
#include "propguard.h"
#include "propguard_logic.h"
#include "pushgrab.h"          // PushGrabIsEnemy
#include "skeleton_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using namespace headwear;

constexpr ULONGLONG kFreeMs = 3000;   // a thing let go of can still fall onto a head this long
constexpr float kFallMps = 4.0f;
constexpr float kAtHandM = 0.12f;

unsigned g_lines = 0;
bool Say() { return g_lines < 300 && ++g_lines; }

double Clock()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }

// ---- whose head ----
struct Who { void* ai = nullptr; int id = -1; };   // ai null = the player
struct HeadNow { Head h; Q q; V3 at; };            // q, at = the bone's (the player's: the headset's) frame
// an enemy's head bone, found once: which element, its skin box in metres
struct Bone { void* ai = nullptr; int id = -1, elem = -1; V3 c, half; };
Bone g_bone[16];
int g_boneAt = 0;

bool TurnOf(const bodymap::Mtx34& m, float R[9], float scale[3])   // the bone's axes, unit length
{
    for (int k = 0; k < 3; ++k) {
        const float l = std::sqrt(m.m[k] * m.m[k] + m.m[4 + k] * m.m[4 + k] + m.m[8 + k] * m.m[8 + k]);
        if (!(l > 1e-4f) || !std::isfinite(l)) { return false; }
        scale[k] = l;
        for (int r = 0; r < 3; ++r) { R[3 * r + k] = m.m[4 * r + k] / l; }
    }
    return true;
}
const Bone* BoneOf(void* ai, int id)
{
    for (const Bone& b : g_bone) { if (b.ai == ai && b.id == id) { return &b; } }
    Bone b;
    b.ai = ai;
    b.id = id;
    BodySkin s;
    if (BodySkinRead(ai, id, &s) && s.arch) {
        for (int i = 0; i < s.nBones; ++i) {
            const skel::Bone* n = skel::BoneAt(s.arch, i);
            float R[9], k[3];
            if (!n || std::strcmp(n->name, "head") != 0 || s.elem[i] < 0 || !s.bone[i].ok || !TurnOf(s.bone[i].m, R, k)) { continue; }
            const bodymap::Box x = bodymap::BoxFrom(s.bone[i].mn, s.bone[i].mx);
            b.elem = s.elem[i];
            b.c = { x.c[0] * k[0], x.c[1] * k[1], x.c[2] * k[2] };
            b.half = { x.half[0] * k[0], x.half[1] * k[1], x.half[2] * k[2] };
        }
    }
    if (Say()) {
        if (b.elem < 0) { LOG("[HEAD] the enemy %p (%s): its head cannot be read - nothing goes over it", ai, s.cls[0] ? s.cls : "?"); }
        else { LOG("[HEAD] the enemy %p (%s): head bone %d, its box %.0f x %.0f x %.0f cm, %.0f cm from the bone", ai, s.cls[0] ? s.cls : "?", b.elem, b.half.x * 200.0f, b.half.y * 200.0f, b.half.z * 200.0f, Len(b.c) * 100.0f); }
    }
    Bone& to = g_bone[g_boneAt];
    g_boneAt = (g_boneAt + 1) % 16;
    to = b;
    return &to;
}
bool ReadHead(const Who& w, HeadNow* out)
{
    if (w.ai) {
        const Bone* b = BoneOf(w.ai, w.id);
        bodymap::Mtx34 m;
        float R[9], k[3];
        if (b->elem < 0 || !BodyBoneMatrix(w.ai, b->elem, &m) || !TurnOf(m, R, k)) { return false; }
        out->at = { m.m[3], m.m[7], m.m[11] };
        out->q = hold::NormQ(hold::FromR(R));
        out->h = HeadOf(out->at, R, b->c, b->half);
        return heavy::Finite(out->h.c);
    }
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    long long qpc = 0;
    XrPosef p{};
    if (!PlayerBodyGet().n || !RigTrackingFrameRead(anchor, &cby, &sby, head, &qpc) || !GetHeadPose(p)) { return false; }
    const float yaw = std::atan2(sby, cby);
    out->q = hold::NormQ(MulQ({ 0.0f, std::sin(0.5f * yaw), 0.0f, std::cos(0.5f * yaw) }, { p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w }));
    const float x = p.position.x - head[0], y = p.position.y - head[1], z = p.position.z - head[2];
    out->at = { anchor[0] + x * cby + z * sby, anchor[1] + y, anchor[2] - x * sby + z * cby };
    out->h.c = Add(out->at, Rot(out->q, { 0.0f, -0.01f, 0.07f }));   // the middle of the head is behind the eyes
    out->h.up = Rot(out->q, { 0.0f, 1.0f, 0.0f });
    out->h.r = 0.10f;
    out->h.top = 0.13f;
    return heavy::Finite(out->h.c);
}

// ---- what hands have or just let go of ----
struct Thing {
    void* obj = nullptr;
    int id = -1, body = 0, no = 0, over = -1;     // over = the opening the head is let into
    float kg = 0.0f;
    Opening o[4];
    char mesh[64] = {};
    ULONGLONG heldMs = 0, touchMs = 0, lookMs = 0;
    bool lets = false;
    Who who;                                      // whose body it passes through now
    void* near_[8] = {};
    int nNear = 0;
};
Thing g_thing[12];

// ---- what is worn ----
struct Worn {
    void* obj = nullptr;
    int id = -1, body = 0, joint = 0, over = 0;
    float kg = 0.0f;
    char mesh[64] = {};
    bool ring = false, blind = false;
    Who who;
    V3 local;                  // the opening's middle, in the body's frame
    V3 place;                  // ... where it rests, in the head's frame
    Q turn;                    // the body's turn in the head's frame
    V3 fromAt;
    Q fromTurn;                // how it was when it was put on, head frame
    double began = 0.0, at = 0.0;
    V3 wasAt, vel, spin;
    Q wasTurn;
    float rel[12];             // the object's matrix in its body's frame
    bool placed = false;       // put there at the last update (else the joint alone pulls it along)
    Placing put;
    V3 putPoint;               // ... the opening's middle then
    unsigned steps = 0;        // ... and how many physics steps there had been
    double jointS = 0.0;       // how long the joint alone had it
    float worstPut = 0.0f;
    V3 putAt;                  // ... the object's own point then
    ULONGLONG offMs = 0, touchMs = 0, seenMs = 0;
    float worst = 0.0f;
};
Worn g_worn[8];
volatile LONG g_atHand[2] = { 0, 0 }, g_atOwn[2] = { 0, 0 };
volatile LONG g_darkMil = 0;   // thousandths
float g_dark = 0.0f;

const char* Name(const Who& w) { return w.ai ? "the zombie's" : "the PLAYER's"; }
bool Alive(const Who& w) { return !w.ai || BodyGrabObjectAlive(w.ai, w.id); }

void Off(Worn& w, const char* why)
{
    if (!w.obj) { return; }
    if (w.joint) { JointDriveSet(w.joint, hold::Drive{}); JointEnd(w.joint); }
    if (w.blind) { CheatBlindAi(w.who.ai, false); }
    if (Say()) { LOG("[HEAD] %s is off %s head after %.1f s: %s | put there at each update: never more than %.0f mm off | by the joint alone (%.1f s, %d times): never more than %.0f", w.mesh, Name(w.who), Clock() - w.began, why, w.worstPut * 1000.0f, w.jointS, w.put.falls, w.worst * 1000.0f); }
    w = Worn{};
}
bool HasOne(const Who& who)
{
    for (const Worn& w : g_worn) { if (w.obj && w.who.ai == who.ai) { return true; } }
    return false;
}

void PutOn(Thing& t, const HeadNow& n, const Opening& o, const Way& way)
{
    float pos[3], q4[4], W[12], I[12], R[9];
    Worn* w = nullptr;
    for (Worn& x : g_worn) { if (!x.obj) { w = &x; break; } }
    if (!w || !JointBodyPose(t.obj, t.body, pos, q4) || !HeavyPropObjXf(t.obj, W, I)) { return; }
    const Q bq = { q4[0], q4[1], q4[2], q4[3] }, iq = Conj(n.q);
    const int joint = JointCreateDrive(t.obj, t.body);
    if (!joint) { t.heldMs = 0; return; }   // said by physjoint; this one is not tried again
    const Q iq0 = Conj(bq);
    *w = Worn{};
    w->obj = t.obj; w->id = t.id; w->body = t.body; w->joint = joint; w->over = t.over; w->kg = t.kg; w->ring = o.ring; w->who = t.who;
    std::snprintf(w->mesh, sizeof(w->mesh), "%s", t.mesh);
    w->local = Rot(Conj(bq), Sub(o.c, ToV(pos)));
    w->place = Rot(iq, Sub(Add(n.h.c, Mul(n.h.up, RestUp(o, n.h))), n.at));
    w->fromAt = Rot(iq, Sub(o.c, n.at));
    w->fromTurn = MulQ(iq, bq);
    w->turn = MulQ(iq, MulQ(Straighten(way, n.h), bq));
    hold::ToR(iq0, R);
    InFrame(R, pos, W, w->rel);
    w->began = Clock();
    w->seenMs = GetTickCount64();
    w->blind = w->who.ai && !o.ring && CheatBlindAi(w->who.ai, true);
    if (Say()) {
        LOG("[HEAD] %s (%.1f kg) is ON %s head: %s, %.0f mm past the rim, %.0f mm beside the middle, %.0f degrees off straight%s", w->mesh, w->kg, Name(w->who), o.ring ? "round the neck" : "over it",
            way.in * 1000.0f, way.side * 1000.0f, std::acos(std::fmax(-1.0f, std::fmin(1.0f, way.cos))) * 57.3f, !w->who.ai || o.ring ? "" : w->blind ? " | it does not see the player now" : " | *** it still sees the player ***");
    }
}

void StepThing(uintptr_t player, Thing& t, ULONGLONG now)
{
    if (!BodyGrabObjectAlive(t.obj, t.id)) { t = Thing{}; return; }
    const bool held = HoldTaken(t.obj);
    if (held) { t.heldMs = now; }
    float W[12], I[12];
    const bool late = !PropOverHead || now - t.heldMs > kFreeMs;
    if ((late && !t.lets) || !HeavyPropObjXf(t.obj, W, I)) { t = Thing{}; return; }
    Who best;
    HeadNow bestN;
    Way bestWay;
    int over = -1;
    const auto look = [&](const Who& who) {
        HeadNow n;
        if (!ReadHead(who, &n) || HasOne(who)) { return; }
        const bool was = t.lets && t.who.ai == who.ai;
        for (int i = 0; i < t.no; ++i) {
            const Opening o = InWorld(t.o[i], W);
            const Way w = Look(o, n.h);
            if (!Lets(o, n.h, w, was && t.over == i) || (over >= 0 && std::fabs(w.in) + w.side >= std::fabs(bestWay.in) + bestWay.side)) { continue; }
            best = who;
            bestN = n;
            bestWay = w;
            over = i;
        }
    };
    if (!late) {
        look(Who{});
        if (now - t.lookMs >= 50) {
            t.lookMs = now;
            const Opening o = InWorld(t.o[0], W);
            const float c[3] = { o.c.x, o.c.y - 0.8f, o.c.z };
            t.nNear = BodyGrabAisNear(c, 2.0f, t.near_, 8);
        }
        for (int i = 0; i < t.nNear; ++i) {
            Who w;
            w.ai = t.near_[i];
            if (reinterpret_cast<uintptr_t>(w.ai) == player || !BodyGrabObjectId(w.ai, &w.id) || !BodyGrabObjectAlive(w.ai, w.id) || !PushGrabIsEnemy(w.ai, reinterpret_cast<void*>(player))) { continue; }
            look(w);
        }
    }
    // let through, or solid to that body again once it is clear of it (a solid thing inside a capsule is shot out)
    if (t.lets && (over < 0 || best.ai != t.who.ai)) {
        HeadNow n;
        bool clear = true;
        if (Alive(t.who) && ReadHead(t.who, &n)) {
            const float dx = W[3] - n.h.c.x, dz = W[11] - n.h.c.z;
            clear = dx * dx + dz * dz > 0.36f;
        }
        if (clear || over >= 0) {
            if (t.who.ai && Alive(t.who)) { PhysTouch(t.obj, t.who.ai, true); }   // the player's own lists are physhold's
            t.lets = false;
            t.who = Who{};
        }
    }
    if (over < 0) { t.over = -1; }
    else {
        if (!t.lets) {
            t.touchMs = 0;
            if (Say()) { LOG("[HEAD] %s faces %s head, %.0f mm to the rim, %.0f mm beside the middle: it goes through", t.mesh, Name(best), -bestWay.in * 1000.0f, bestWay.side * 1000.0f); }
        }
        t.lets = true;
        t.who = best;
        t.over = over;
    }
    if (t.lets && t.who.ai && now - t.touchMs >= 200) {   // said again: a physics that was made anew does not know it
        t.touchMs = now;
        PhysTouch(t.obj, t.who.ai, false);
    }
    if (held || over < 0) { return; }
    const Opening o = InWorld(t.o[over], W);
    float c[3], v[3];
    if (!On(o, bestN.h, bestWay) || !BodyGrabBodyVel(t.obj, t.body, c, v) || Len(ToV(v)) > kFallMps + (best.ai ? 0.0f : Len(PlayerBodyGet().vel))) { return; }
    PutOn(t, bestN, o, bestWay);
}

void StepWorn(Worn& w, ULONGLONG now)
{
    if (!PropOverHead) { Off(w, "prop_over_head is off"); return; }
    if (!BodyGrabObjectAlive(w.obj, w.id)) { w.joint = 0; Off(w, "the prop is gone"); return; }
    if (!Alive(w.who)) { w.blind = w.blind && (CheatBlindAi(w.who.ai, false), false); Off(w, "its wearer is gone"); return; }
    if (!JointAlive(w.joint)) { w.joint = 0; Off(w, "its physics stopped"); return; }
    HeadNow n;
    float pos[3], q4[4];
    if (!ReadHead(w.who, &n) || !JointBodyPose(w.obj, w.body, pos, q4)) {
        if (now - w.seenMs > 2000) { Off(w, "the head cannot be read"); }
        w.at = 0.0;
        w.placed = false;      // where it was put says nothing after a gap
        w.put.offMs = 0;
        return;
    }
    w.seenMs = now;
    const Q bq = { q4[0], q4[1], q4[2], q4[3] };
    const double t = Clock();
    const float u = Ease(static_cast<float>(t - w.began)), dt = static_cast<float>(t - w.at);
    const V3 at = Add(n.at, Rot(n.q, Add(Mul(w.fromAt, 1.0f - u), Mul(w.place, u))));
    const Q turn = MulQ(n.q, Between(w.fromTurn, w.turn, u));
    const V3 point = Add(ToV(pos), Rot(bq, w.local));
    // did it stay where it was put? The OBJECT is asked: between two physics steps the body has not taken the place over yet
    float Wo[12], Io[12];
    const bool drawn = HeavyPropObjXf(w.obj, Wo, Io);
    const float gap = !w.placed ? Len(Sub(point, at)) : drawn ? Len(Sub({ Wo[3], Wo[7], Wo[11] }, w.putAt)) : 0.0f;
    const float step = w.at > 0.0 ? Len(Sub(at, w.wasAt)) : 0.0f;
    if (w.at > 0.0 && dt > 0.001f && dt < 0.2f && step < 2.0f) {
        w.vel = hold::Smooth(w.vel, Mul(Sub(at, w.wasAt), 1.0f / dt), dt);
        w.spin = hold::Smooth(w.spin, Mul(hold::Log(MulQ(turn, Conj(w.wasTurn))), 1.0f / dt), dt);
    } else if (!(dt <= 0.001f)) { w.vel = {}; w.spin = {}; }
    w.at = t;
    w.wasAt = at;
    w.wasTurn = turn;
    // It is PUT there at every update: a body the solver pulls along is drawn where the last 50 Hz step left it - at a run 10 cm before or behind the eyes.
    float R[9], W[12];
    hold::ToR(turn, R);
    const V3 body = Sub(at, Rot(turn, w.local));
    OutOfFrame(R, body, w.rel, W);
    const bool was = w.placed;
    const float lag = Len(Sub(point, w.putPoint)), mps = Len(w.vel);
    const unsigned steps = JointDriveSteps(w.joint);
    const int change = was || w.put.joint ? Judge(w.put, gap, mps, now) : 0;
    if (change && Say()) {
        if (change == 1) {
            LOG("[HEAD] *** %s does not stay where it is put: drawn %.0f mm off, its body %.0f mm, %u physics steps since the last update %.0f ms ago, the head goes %.1f m/s: the joint alone carries it (time %d) ***", w.mesh,
                gap * 1000.0f, lag * 1000.0f, steps - w.steps, dt * 1000.0f, mps, w.put.falls);
        } else { LOG("[HEAD] %s is put there at each update again", w.mesh); }
    }
    const bool placed = !w.put.joint && PropPlaceAt(w.obj, W);
    w.steps = steps;
    w.putPoint = at;
    hold::Drive d;
    d.on = true;
    d.local = w.local;
    d.at = at;
    d.turn = turn;
    if (!placed) { d.vel = hold::Asked(w.vel, hold::kStillMps); d.spin = hold::Asked(w.spin, hold::kStillRadS); }   // else it waits there for the next one
    d.hz = kHz;
    d.turnHz = kTurnHz;
    d.forceN = HoldN(w.kg);
    d.torqueNm = HoldNm(w.kg);
    if (!JointDriveSet(w.joint, d)) { w.joint = 0; Off(w, "the joint is gone"); return; }
    (was ? w.worstPut : w.worst) = std::fmax(was ? w.worstPut : w.worst, gap);
    if (!placed && dt > 0.0f && dt < 0.2f) { w.jointS += dt; }
    if (was) { w.offMs = 0; }
    const bool lost = !was && Lost(w.offMs, gap, now);
    w.placed = placed;
    w.putAt = { W[3], W[7], W[11] };
    if (lost) { Off(w, "knocked off"); return; }
    if (gap > 0.004f || Len(w.vel) > hold::kStillMps || Len(w.spin) > hold::kStillRadS) {   // a body at rest is not stepped
        const float p[3] = { point.x, point.y, point.z }, f[3] = { 0.0f, 0.01f * w.kg, 0.0f };
        BodyGrabPushBody(w.obj, w.body, p, f);
    }
    PropGuardWrote(w.obj, propguard::kGrip);
    if (w.who.ai && now - w.touchMs >= 200) { w.touchMs = now; PhysTouch(w.obj, w.who.ai, false); }
}

}  // namespace

bool HeadWorn(const void* obj)
{
    if (!obj) { return false; }
    for (const Worn& w : g_worn) { if (w.obj == obj) { return true; } }
    return false;
}
bool HeadWearPasses(const void* obj)
{
    for (const Thing& t : g_thing) { if (t.obj && t.obj == obj) { return t.lets && !t.who.ai; } }
    return false;
}
bool HeadWearAtHand(int hand) { return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_atHand[hand], 0, 0) != 0; }
bool HeadWearAtOwn(int hand) { return hand >= 0 && hand <= 1 && InterlockedCompareExchange(&g_atOwn[hand], 0, 0) != 0; }
float HeadWearDark() { return static_cast<float>(InterlockedCompareExchange(&g_darkMil, 0, 0)) * 0.001f; }

void HeadWearHeld(void* obj, int id, int body, float kg, const char* mesh)
{
    Thing* t = nullptr;
    for (Thing& x : g_thing) { if (x.obj == obj && x.id == id) { x.heldMs = GetTickCount64(); t = &x; break; } }
    if (!t && PropOverHead && obj && mesh && kg <= kMaxKg) {
        Opening o[4];
        const int n = OpeningsOf(mesh, o, 4);
        for (Thing& x : g_thing) { if (n && !x.obj) { t = &x; break; } }
        if (t) {
            *t = Thing{};
            t->obj = obj; t->id = id; t->body = body; t->kg = kg; t->no = n;
            for (int i = 0; i < n; ++i) { t->o[i] = o[i]; }
            std::snprintf(t->mesh, sizeof(t->mesh), "%s", mesh);
            t->heldMs = GetTickCount64();
        }
    }
    for (Worn& w : g_worn) {
        if (w.obj != obj) { continue; }
        if (t) { t->lets = true; t->who = w.who; t->over = w.over; }   // still on the head: it comes off through the same opening
        Off(w, "pulled off by a hand");
    }
}

namespace {

// ---- B1 probe (log only): who asks a bucketed zombie whether it sees the player, every 2 s while a bucket is on ----
struct BlindSeen { void* ai = nullptr; V3 at; bool have = false; };
struct BlindProbeState { ULONGLONG at = 0; bool on = false; V3 me; bool haveMe = false; BlindSeen ai[8]; unsigned lines = 0; };
BlindProbeState g_bp;

void BlindProbeTick(uintptr_t player, ULONGLONG now)
{
    bool any = false;
    for (const Worn& w : g_worn) { any = any || (w.obj && w.blind); }
    if (!g_bp.on && !(any && BlindProbe)) { return; }
    if (any && BlindProbe && g_bp.on && now - g_bp.at < 2000) { return; }
    const bool last = !(any && BlindProbe);   // the last bucket came off (or the switch went off): one closing line, then quiet
    constexpr long kMax = 48;
    unsigned long long key[kMax];
    long n[kMax], lost = 0;
    const long got = CheatHiddenCallers(!last, key, n, kMax, &lost);
    const float secs = g_bp.on ? static_cast<float>(now - g_bp.at) * 0.001f : 0.0f;
    float feet[3];
    const bool haveMe = HandCollisionWorldPos(reinterpret_cast<void*>(player), feet);
    char who[600] = "";
    size_t at = 0;
    for (const Worn& w : g_worn) {
        if (!w.obj || !w.blind || at >= sizeof(who) - 120) { continue; }
        BlindSeen* s = nullptr;
        for (BlindSeen& b : g_bp.ai) { if (b.ai == w.who.ai) { s = &b; break; } }
        for (BlindSeen& b : g_bp.ai) { if (!s && !b.ai) { s = &b; *s = BlindSeen{}; s->ai = w.who.ai; } }
        float p[3];
        if (!s || !haveMe || !HandCollisionWorldPos(w.who.ai, p)) { continue; }
        const V3 me = ToV(feet), it = ToV(p);
        const float away = Len(Sub(it, me));
        if (s->have && g_bp.haveMe) {
            at += std::snprintf(who + at, sizeof(who) - at, " | blind %p: %.1f m away, %+.2f m closer, walked %.2f m", w.who.ai, away, Len(Sub(s->at, g_bp.me)) - away, Len(Sub(it, s->at)));
        } else {
            at += std::snprintf(who + at, sizeof(who) - at, " | blind %p: %.1f m away", w.who.ai, away);
        }
        s->at = it;
        s->have = true;
    }
    // the callers, most asked first
    int order[kMax];
    for (int i = 0; i < got; ++i) { order[i] = i; }
    for (int i = 1; i < got; ++i) { for (int j = i; j > 0 && n[order[j]] > n[order[j - 1]]; --j) { std::swap(order[j], order[j - 1]); } }
    char mine[900] = "", others[600] = "";
    size_t a = 0, b = 0;
    long nMine = 0, nOthers = 0;
    for (int k = 0; k < got; ++k) {
        const unsigned long long q = key[order[k]];
        if (blindprobe::Other(q)) {
            nOthers += n[order[k]];
            if (b < sizeof(others) - 40) { b += std::snprintf(others + b, sizeof(others) - b, " +%X x%ld%s", blindprobe::Ret(q), n[order[k]], blindprobe::Flag(q) ? " (flag)" : ""); }
        } else {
            nMine += n[order[k]];
            if (a < sizeof(mine) - 60) { a += std::snprintf(mine + a, sizeof(mine) - a, " +%X<-+%X x%ld%s", blindprobe::Ret(q), blindprobe::Parent(q), n[order[k]], blindprobe::Flag(q) ? " (flag)" : ""); }
        }
    }
    const float moved = haveMe && g_bp.haveMe ? Len(Sub(ToV(feet), g_bp.me)) : 0.0f;
    if (g_bp.lines < 200 && (g_bp.on || last)) {
        ++g_bp.lines;
        LOG("[BLIND] %s%.1f s: the player went %.1f m/s%s | asked for a blind one %ld times:%s | for the others %ld times:%s%s%s", last ? "BUCKET OFF, the last " : "", secs, secs > 0.0f ? moved / secs : 0.0f, who,
            nMine, nMine ? mine : " never", nOthers, nOthers ? others : " never", lost ? " | *** not counted: " : "", lost ? (std::to_string(lost) + " ***").c_str() : "");
    }
    g_bp.at = now;
    g_bp.me = haveMe ? ToV(feet) : g_bp.me;
    g_bp.haveMe = haveMe;
    g_bp.on = !last;
    if (last) { for (BlindSeen& s : g_bp.ai) { s = BlindSeen{}; } }
}

}  // namespace

void HeadWearTick(uintptr_t player)
{
    COSTP("headwear");
    const ULONGLONG now = GetTickCount64();
    if (player) { BlindProbeTick(player, now); }
    if (!player) {
        for (Worn& w : g_worn) { Off(w, "no player"); }
        for (Thing& t : g_thing) { t = Thing{}; }
        InterlockedExchange(&g_atHand[0], 0);
        InterlockedExchange(&g_atHand[1], 0);
        InterlockedExchange(&g_atOwn[0], 0);
        InterlockedExchange(&g_atOwn[1], 0);
        InterlockedExchange(&g_darkMil, 0);
        g_dark = 0.0f;
        return;
    }
    for (Thing& t : g_thing) { if (t.obj && !HeadWorn(t.obj)) { StepThing(player, t, now); } }
    bool mine = false;
    for (Worn& w : g_worn) { if (w.obj) { StepWorn(w, now); mine = mine || (w.obj && !w.who.ai && !w.ring); } }
    for (int h = 0; h < 2; ++h) {
        bool on = false, own = false;
        float p[3], R[9];
        if (RigGripWorldRead(h, p, R, nullptr)) {
            for (const Worn& w : g_worn) {
                if (!w.obj) { continue; }
                pbody::Solid s[pbody::kSolidsMax];
                const int n = SolidsOf(w.obj, pbody::Pose{}, s, pbody::kSolidsMax);
                const pbody::Cap palm = { ToV(p), ToV(p), 0.0f };
                bool at = false;
                for (int i = 0; i < n && !at; ++i) { V3 out; at = pbody::Depth(s[i], pbody::Pose{}, palm, &out) > -kAtHandM; }
                (w.who.ai ? on : own) |= at;
            }
        }
        InterlockedExchange(&g_atHand[h], on ? 1 : 0);
        InterlockedExchange(&g_atOwn[h], own && FistSwapHandEmpty(player, h) ? 1 : 0);   // a hand with a weapon holsters it there as ever
    }
    static double s_at = 0.0;
    const double t = Clock();
    const float dt = static_cast<float>(std::fmin(0.1, t - s_at));
    s_at = t;
    const float to = mine ? 1.0f : 0.0f, most = dt / 0.25f;
    g_dark += std::fmax(-most, std::fmin(most, to - g_dark));
    InterlockedExchange(&g_darkMil, static_cast<LONG>(g_dark * 1000.0f + 0.5f));
}

}  // namespace dlvr
