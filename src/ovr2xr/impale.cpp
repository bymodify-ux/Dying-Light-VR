// impale.cpp - R2 / R3 (impale.h). The bars come from PROPS' spike_props.inc through each Spikes object's own world matrix, so they are right wherever
// its prop has gone. What meets a point is judged by the rules a blade is judged by (tip_logic.h for flesh, propstab_logic.h for things), and then held
// by our own six rows in the engine's solver between it and the prop that carries the bar, or the world (impale_logic.h, JointCreateSpit).
//  - The collision of the bundle would hold the thing OFF the point: while it is on the bar its physics ignores that one Spikes object (PhysTouch), and
//    for a moment after, until the point is out of it. The prop that carries the bundle stays solid: it is the stop at the bottom of the bar.
//    The same goes for the other bundles of that prop (up to three stand in one), and for what the bar is found to strain against and that cannot give way:
//    an anchored prop, the prop the spike stands in (impale_logic.h Strained, propguard PropTouches).
//  - The engine has stopped the thing on the tip before we see it: its speed of the last 70 ms is what counts, and the rows drive it on to the depth that
//    energy is worth.
//  - The game's own kill of a living zombie on a spike that stands in the world is not touched.
#include "impale.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "handcoll.h"          // HandCollisionEnemyBodies
#include "heavyprop.h"
#include "impact.h"
#include "impact_logic.h"      // SegSeg
#include "impale_logic.h"
#include "physworld.h"   // PF3: PhysAlive
#include "lidhand.h"           // LidObjWorld
#include "physdmg.h"
#include "physjoint.h"
#include "physrebar.h"
#include "playerbody.h"        // SolidsOf, SolidOfHitbox
#include "propguard.h"
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "propphys_logic.h"
#include "propstab_logic.h"
#include "pushgrab.h"          // PushGrabIsEnemy
#include "solids_logic.h"
#include "tip_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

#include "spike_props.inc"

using hold::V3; using hold::Q;
using heavy::Add; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Cross; using heavy::Len; using heavy::Norm;
constexpr int kRows = static_cast<int>(sizeof(kSpikeBars) / sizeof(kSpikeBars[0]));
constexpr float kAwayM = 18.0f;        // bundles this near the player are looked at (a barrel that rolls off down a hill)
constexpr float kFastMps = 0.4f;       // slower than this against the tip: not looked at
constexpr int kBundles = 24, kOn = 8;

V3 ToV(const float* p) { return { p[0], p[1], p[2] }; }
void FromV(V3 v, float* o) { o[0] = v.x; o[1] = v.y; o[2] = v.z; }
double NowS()
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
}
unsigned g_lines = 0;
bool Say() { return g_lines < 400 && ++g_lines; }

// ---- the bundles near the player ----
struct Bundle {
    void* obj = nullptr; int id = -1;
    void* carrier = nullptr; int carrierId = -1;   // the prop that takes it along while that prop's physics runs, else null (it stands in the world)
    V3 pos, mid, tip[kRows], axis[kRows];
    float scale = 1.0f;
    bool players = false;              // R3: the player set its carrier moving, and it has not come to rest since
    V3 v, w;                           // the carrier's motion at mid
    bool moves = false;
};
Bundle g_b[kBundles];
int g_nb = 0;
struct Seen { void* obj; int id; bool rebar; };
Seen g_seen[128];
int g_seenAt = 0;
bool IsRebar(void* obj, int id)
{
    for (const Seen& s : g_seen) { if (s.obj == obj && s.id == id) { return s.rebar; } }
    char m[64];
    const bool ok = PropMeshName(obj, m, sizeof(m)) && std::strncmp(m, kSpikeBars[0].mesh, std::strlen(kSpikeBars[0].mesh)) == 0;
    g_seen[g_seenAt] = { obj, id, ok };
    g_seenAt = (g_seenAt + 1) % 128;
    return ok;
}
bool PlaceBars(Bundle& b)
{
    float W[12];
    if (!LidObjWorld(b.obj, W)) { return false; }
    const auto turned = [&W](const float* d) { return V3{ W[0] * d[0] + W[1] * d[1] + W[2] * d[2], W[4] * d[0] + W[5] * d[1] + W[6] * d[2], W[8] * d[0] + W[9] * d[1] + W[10] * d[2] }; };
    const V3 at = { W[3], W[7], W[11] };
    b.pos = at;
    for (int i = 0; i < kRows; ++i) {
        const V3 a = turned(kSpikeBars[i].axis);
        const float s = Len(a);
        if (!heavy::Finite(a) || s < 0.2f || s > 5.0f) { return false; }
        b.tip[i] = Add(at, turned(kSpikeBars[i].tip));
        b.axis[i] = Mul(a, 1.0f / s);
        b.mid = Add(b.mid, Mul(b.tip[i], 1.0f / kRows));
        b.scale = s;
    }
    return true;
}
bool Runs(void* obj)
{
    unsigned p = 0;
    bool r = false;
    return BodyGrabPhysProbe(obj, &p, &r) == 1 && r;
}
void Gather(V3 player, ULONGLONG now)
{
    static SpikeRef s_sp[kBundles];
    static int s_n = 0;
    static ULONGLONG s_at = 0;
    static struct { void* carrier; bool players; } s_was[kBundles];
    static int s_nWas = 0;
    if (now - s_at >= 250) {
        s_at = now;
        float c[3];
        FromV(player, c);
        static SpikeRef s_all[64];
        const int n = PropSpikesNear(c, kAwayM, s_all, 64);
        s_n = 0;
        for (int i = 0; i < n && s_n < kBundles; ++i) { if (IsRebar(s_all[i].obj, s_all[i].id)) { s_sp[s_n++] = s_all[i]; } }
    }
    g_nb = 0;
    for (int i = 0; i < s_n; ++i) {
        Bundle& b = g_b[g_nb];
        b = Bundle{};
        b.obj = s_sp[i].obj;
        b.id = s_sp[i].id;
        if (!BodyGrabObjectAlive(b.obj, b.id) || !PlaceBars(b)) { continue; }
        b.carrier = RebarCarrierOf(b.obj, &b.carrierId);
        if (b.carrier && !Runs(b.carrier)) { b.carrier = nullptr; }
        if (b.carrier) {
            float at[3], v[3], w[3];
            FromV(b.mid, at);
            b.moves = HeavyPropBodyMotion(b.carrier, 0, at, v, w);
            if (b.moves) { b.v = ToV(v); b.w = ToV(w); }
            bool was = false;
            for (int k = 0; k < s_nWas; ++k) { was = was || (s_was[k].carrier == b.carrier && s_was[k].players); }
            b.players = ImpactIsPlayers(b.carrier) || (was && b.moves && Len(b.v) > 0.5f);   // it still rolls from that push
        }
        ++g_nb;
    }
    s_nWas = g_nb;
    for (int i = 0; i < g_nb; ++i) { s_was[i] = { g_b[i].carrier, g_b[i].players }; }
}
const Bundle* BundleOf(const void* spike)
{
    for (int i = 0; i < g_nb; ++i) { if (g_b[i].obj == spike) { return &g_b[i]; } }
    return nullptr;
}
impale::Motion MotionOf(const Bundle& b) { return { b.v, b.w, b.mid }; }

// ---- what moved how, just before ----
impale::Memory g_mem[96];
double g_memAt[96] = {};
impale::Memory& MemoryOf(const void* obj, int id, int body, double t)
{
    int old = 0;
    for (int i = 0; i < 96; ++i) {
        if (g_mem[i].obj == obj && g_mem[i].id == id && g_mem[i].body == body) { g_memAt[i] = t; return g_mem[i]; }
        if (g_memAt[i] < g_memAt[old]) { old = i; }
    }
    g_mem[old] = impale::Memory{};
    g_mem[old].obj = obj;
    g_mem[old].id = id;
    g_mem[old].body = body;
    g_memAt[old] = t;
    return g_mem[old];
}

// ---- what is on a bar ----
struct On {
    void* obj = nullptr; int id = -1, body = -1;
    void* spike = nullptr; int spikeId = -1, row = -1;
    void* carrier = nullptr; int carrierId = -1;
    int joint = 0;
    impale::Spit s;
    bool ai = false, leaving = false;
    char what[64] = {};
    ULONGLONG at = 0, touchAt = 0, leftAt = 0, lineAt = 0;
    float deep = 0.0f, most = 0.0f;
    struct Passes { void* obj; int id; bool spike; } pass[8] = {};   // it goes through these meanwhile, besides its own bundle
    impale::Strain strain;
    ULONGLONG lookAt = 0;
};
On g_on[kOn];
struct Cool { const void* a; const void* b; ULONGLONG until; };
Cool g_cool[32];
int g_coolAt = 0;
bool Cooling(const void* a, const void* b, ULONGLONG now)
{
    for (const Cool& c : g_cool) { if (c.a == a && c.b == b && now < c.until) { return true; } }
    return false;
}
void CoolDown(const void* a, const void* b, ULONGLONG until) { g_cool[g_coolAt] = { a, b, until }; g_coolAt = (g_coolAt + 1) % 32; }
bool Busy(const void* obj)
{
    for (const On& o : g_on) { if (o.obj == obj) { return true; } }
    return false;
}

// The solids of a thing in the world, and which of its bodies each belongs to.
int ShapeOf(void* obj, bool ai, pbody::Solid* so, int* bodies, const char** via)
{
    if (!ai) {
        const int n = SolidsOf(obj, pbody::Pose{}, so, pbody::kSolidsMax, via);
        for (int i = 0; i < n; ++i) { bodies[i] = 0; }
        return n;
    }
    BodyGrabHitbox hb[24];
    const int n = BodyGrabRagdollHitboxes(obj, hb, 24);
    for (int i = 0; i < n; ++i) { so[i] = SolidOfHitbox(hb[i]); bodies[i] = hb[i].body; }
    *via = "its hitboxes";
    return n > 0 ? n : 0;
}
bool Pass(On& o, void* obj, int id, bool spike)   // true = new, and done
{
    On::Passes* room = nullptr;
    for (On::Passes& p : o.pass) {
        if (p.obj == obj && p.id == id) { PhysTouch(o.obj, obj, false); return false; }   // said again: the list dies with its physics
        if (!p.obj && !room) { room = &p; }
    }
    if (!room || PhysTouch(o.obj, obj, false) != 1) { return false; }
    *room = { obj, id, spike };
    return true;
}
// The other bundles of the prop this one stands in. Its OWN rebar (a barrel on a spike can carry some) are physrebar.cpp's.
void PassSisters(On& o, const Bundle& b)
{
    for (int i = 0; i < g_nb; ++i) {
        const Bundle& x = g_b[i];
        if (x.obj == b.obj || Len(Sub(x.pos, b.pos)) > impale::kSisterM || RebarCarrierOf(x.obj, nullptr) == o.obj) { continue; }
        if (Pass(o, x.obj, x.id, true) && Say()) { LOG("[IMPALE] %s %p passes through rebar %p too: it stands %.0f cm beside its own", o.what, o.obj, x.obj, Len(Sub(x.pos, b.pos)) * 100.0f); }
    }
}
// The joint between it and whatever holds the bar now; the hole stays where it is in the body.
bool Join(On& o, const Bundle& b)
{
    o.carrier = b.carrier;
    o.carrierId = b.carrier ? b.carrierId : -1;
    o.joint = JointCreateSpit(o.obj, o.body, o.carrier, o.carrier ? 0 : -1);
    if (!o.joint) { return false; }
    hold::Body c;
    o.s.carried = o.carrier != nullptr;
    const bool read = !o.carrier || JointBodyRead(o.carrier, 0, &c);
    o.s.tip = o.carrier ? hold::Rot(hold::Conj(c.q), Sub(b.tip[o.row], c.pos)) : b.tip[o.row];
    o.s.axis = o.carrier ? hold::Rot(hold::Conj(c.q), b.axis[o.row]) : b.axis[o.row];
    o.s.on = true;
    if (!read || !JointSpitSet(o.joint, o.s)) { JointEnd(o.joint); o.joint = 0; return false; }
    return true;
}
struct Hole { V3 at; float goM = 0.0f, mps = 0.0f, holdN = 0.0f, holdNPerM = 0.0f, inN = 0.0f, turnNm = 0.0f; };
bool Stick(void* obj, int id, int body, bool ai, const char* what, const Bundle& b, int row, const Hole& h, ULONGLONG now)
{
    On* o = nullptr;
    for (On& x : g_on) { if (!x.obj) { o = &x; break; } }
    const char* why = nullptr;
    if (!o) { why = "eight things are on spikes already"; }
    else if (PhysTouch(obj, b.obj, false) != 1) { why = "its physics cannot be told to ignore the rebar"; }
    if (why) {
        CoolDown(obj, b.obj, now + 3000);
        if (Say()) { LOG("[IMPALE] *** %s %p reached a point but does not stay: %s ***", what, obj, why); }
        return false;
    }
    *o = On{};
    o->obj = obj;
    o->id = id;
    o->body = body;
    o->ai = ai;
    o->spike = b.obj;
    o->spikeId = b.id;
    o->row = row;
    o->at = o->touchAt = o->lineAt = now;
    std::snprintf(o->what, sizeof(o->what), "%s", what);
    o->s.holdN = h.holdN;
    o->s.holdNPerM = h.holdNPerM;
    o->s.inN = h.inN;
    o->s.turnNm = h.turnNm;
    o->s.maxM = kSpikeBars[row].freeM * b.scale;
    o->s.goM = std::fmin(h.goM, o->s.maxM);
    o->s.goMps = std::fmax(0.3f, std::fmin(h.mps, 12.0f));
    if (Join(*o, b)) {   // the joint first: the first one of a session is what makes the bodies readable
        hold::Body rb;
        if (JointBodyRead(obj, body, &rb)) {   // the hole a hair behind the tip, so that the bar counts as in from the first step
            const V3 past = Mul(b.axis[row], std::fmax(0.0f, 0.008f - Dot(Sub(b.tip[row], h.at), b.axis[row])));
            o->s.hole = hold::Rot(hold::Conj(rb.q), Sub(Sub(h.at, past), rb.pos));
            o->s.way = hold::Rot(hold::Conj(rb.q), b.axis[row]);
            if (JointSpitSet(o->joint, o->s)) {
                float at[3];
                FromV(h.at, at);
                const float up[3] = { 0.0f, 1.0f, 0.0f };
                BodyGrabPushBody(obj, body, at, up);   // awake
                PassSisters(*o, b);
                return true;
            }
        }
        JointSpitSet(o->joint, impale::Spit{});
        JointEnd(o->joint);
    }
    PhysTouch(obj, b.obj, true);
    CoolDown(obj, b.obj, now + 3000);
    if (Say()) { LOG("[IMPALE] *** %s %p: no joint could be made ***", what, obj); }
    *o = On{};
    return false;
}
// What loads the bar so? The thing that cannot give way is left out; the level and what moves by itself are only named.
bool LookWhat(On& o, float N, float kg)   // true = something was left out
{
    bool any = false;
    Touched t[8];
    const int n = PropTouches(o.obj, o.body, t, 8);
    void* stand = RebarCarrierOf(o.spike, nullptr);
    char line[400] = "nothing that can be read";
    int at = 0;
    for (int i = 0; i < n; ++i) {
        int cid = -1;
        const bool spike = t[i].obj && IsRebar(t[i].obj, t[i].id) && RebarCarrierOf(t[i].obj, &cid) != o.obj;
        const bool out = t[i].obj && (spike || t[i].anchored || t[i].obj == stand) && Pass(o, t[i].obj, t[i].id, spike);
        any = any || out;
        if (at >= 0 && at < static_cast<int>(sizeof(line)) - 1) {
            const int w = std::snprintf(line + at, sizeof(line) - at, "%s%s %p x%d (%s)%s", at ? "; " : "", !t[i].obj ? "the level" : t[i].mesh[0] ? t[i].mesh : "?", t[i].obj, t[i].contacts,
                                        t[i].anchored ? "anchored" : t[i].moves ? "it moves" : "fixed", out ? " -> LEFT OUT from now on" : "");
            at = w > 0 ? at + w : -1;
        }
    }
    if (Say()) { LOG("[IMPALE] STRAIN: the bar in %s %p carries %.0f N, it weighs %.0f | it touches: %s", o.what, o.obj, N, 9.81f * kg, line); }
    return any;
}
void Leave(On& o, const char* why, ULONGLONG now)
{
    if (o.joint) { JointSpitSet(o.joint, impale::Spit{}); JointEnd(o.joint); o.joint = 0; }
    if (Say()) {
        LOG("[IMPALE] %s %p came OFF the spike after %.1f s - %s | it was up to %.0f cm on, the bar held with up to %.0f N", o.what, o.obj, (now - o.at) / 1000.0f, why, o.deep * 100.0f, o.most);
    }
    o.leaving = true;
    o.leftAt = now;
    CoolDown(o.obj, o.spike, now + 600);
}
// Is any bar of this bundle still in it? (Only the one it was on: a barrel lies on three.)
bool StillInside(const On& o, const Bundle& b)
{
    pbody::Solid so[pbody::kSolidsMax];
    int bodies[pbody::kSolidsMax];
    const char* via = "";
    const int n = ShapeOf(o.obj, o.ai, so, bodies, &via);
    V3 at, nr;
    float th = 0.0f;
    for (int r = 0; r < kRows && n > 0; ++r) {
        if (solids::Line(so, n, Sub(b.tip[r], Mul(b.axis[r], kSpikeBars[r].freeM * b.scale)), Add(b.tip[r], Mul(b.axis[r], 0.02f)), &at, &nr, &th)) { return true; }
    }
    return false;
}
bool BoxesMeet(void* a, void* b)   // their upright boxes in the world
{
    PropHit x, y;
    if (!PropIndexGet(a, &x) || !PropIndexGet(b, &y)) { return false; }
    for (int k = 0; k < 3; ++k) { if (x.wmn[k] > y.wmx[k] - 0.01f || y.wmn[k] > x.wmx[k] - 0.01f) { return false; } }
    return true;
}
// It is off: each thing it went through is solid for it again once it is out of it (or after `last`). True = none is left.
bool TouchAllAgain(On& o, bool last)
{
    bool none = true;
    for (On::Passes& p : o.pass) {
        if (!p.obj) { continue; }
        if (BodyGrabObjectAlive(p.obj, p.id)) {
            const Bundle* b = p.spike ? BundleOf(p.obj) : nullptr;
            if (!last && (p.spike ? b && StillInside(o, *b) : BoxesMeet(o.obj, p.obj))) { none = false; PhysTouch(o.obj, p.obj, false); continue; }
            PhysTouch(o.obj, p.obj, true);
        }
        p = {};
    }
    return none;
}
void HoldAll(ULONGLONG now)
{
    for (On& o : g_on) {
        if (!o.obj) { continue; }
        if (!BodyGrabObjectAlive(o.obj, o.id)) {
            if (o.joint) { JointEnd(o.joint); }
            if (!o.leaving && Say()) { LOG("[IMPALE] %s %p is gone (destroyed or unloaded) while on a spike", o.what, o.obj); }
            o = On{};
            continue;
        }
        const bool spike = BodyGrabObjectAlive(o.spike, o.spikeId);
        const Bundle* b = spike ? BundleOf(o.spike) : nullptr;
        if (o.leaving) {
            if (now - o.leftAt < 250 || now - o.touchAt < 200) { continue; }
            o.touchAt = now;
            const bool last = now - o.leftAt >= 4000, others = TouchAllAgain(o, last), in = spike && b && !last && StillInside(o, *b);
            if (in) { PhysTouch(o.obj, o.spike, false); }
            if (in || !others) { continue; }
            if (spike) { PhysTouch(o.obj, o.spike, true); }
            o = On{};
            continue;
        }
        if (!spike) { Leave(o, "the game removed the spike", now); continue; }
        if (!PropImpale) { Leave(o, "prop_impale went off", now); continue; }
        if (now - o.touchAt >= 200) {
            o.touchAt = now;
            PhysTouch(o.obj, o.spike, false);
            for (On::Passes& p : o.pass) { if (p.obj) { if (BodyGrabObjectAlive(p.obj, p.id)) { PhysTouch(o.obj, p.obj, false); } else { p = {}; } } }
            if (b) { PassSisters(o, *b); }
        }
        if (!b) { continue; }                      // far off: the joint goes on by itself
        PropGuardWrote(o.obj, propguard::kGrip);   // what a spike lifts does not float
        if (o.joint && !JointAlive(o.joint)) { o.joint = 0; }
        if (o.joint && b->carrier != o.carrier) { JointSpitSet(o.joint, impale::Spit{}); JointEnd(o.joint); o.joint = 0; }   // its barrel woke, or went to sleep
        if (!o.joint) {
            if (!Runs(o.obj)) { continue; }        // it sleeps where it is; the joint comes back with its physics
            if (!Join(o, *b)) { Leave(o, "its joint could not be made again", now); continue; }
        }
        hold::Body body, carrier;
        if (!JointBodyRead(o.obj, o.body, &body) || (o.carrier && !JointBodyRead(o.carrier, 0, &carrier))) { continue; }
        V3 tip;
        const float d = impale::Depth(o.s, body, o.carrier ? &carrier : nullptr, &tip);
        if (Len(Sub(tip, b->tip[o.row])) > 0.15f) { Leave(o, "the spike itself went somewhere else", now); continue; }
        o.deep = std::fmax(o.deep, d);
        float f[3], N = 0.0f;
        if (JointForce(o.joint, f, &N)) { o.most = std::fmax(o.most, N); }
        if (d < 0.004f) { Leave(o, "pulled off along the bar", now); continue; }
        if (o.s.goMps > 0.0f && (d >= o.s.goM - 0.005f || now - o.at > 250)) {
            o.s.goMps = 0.0f;
            JointSpitSet(o.joint, o.s);
            if (Say()) { LOG("[IMPALE] %s %p sits %.0f cm deep (its energy was worth %.0f), it takes %.0f N along the bar to pull it off", o.what, o.obj, d * 100.0f, o.s.goM * 100.0f, impale::PullN(o.s, d)); }
        }
        if (!o.ai && o.s.goMps <= 0.0f && N > 0.0f && impale::Strained(o.strain, N, body.mass, now) && now >= o.lookAt) { o.lookAt = now + (LookWhat(o, N, body.mass) ? 1000 : 10000); }
        if (impale::Seat(o.s, d)) { JointSpitSet(o.joint, o.s); }
        if (now - o.lineAt >= 5000) {
            o.lineAt = now;
            if (Say()) { LOG("[IMPALE] %s %p: %.0f cm on the bar, the bar carries %.0f N (it weighs %.0f)%s", o.what, o.obj, d * 100.0f, N, 9.81f * body.mass, o.carrier ? ", it goes with the spike's prop" : ""); }
        }
    }
}

// ---- PO1 (round 17): what each thing near the bundles is and does, read once an update and shared by every bundle ----
// Before, every bundle read every candidate's shape (a dead body: all its hitboxes) and motion again: bundles x bodies each update (test 15 09:22,
// 3.6 ms an update). Now a thing's motion is read once an update, its shape only when some bundle could really meet it (impale::TooSlow), and the
// shape and motion are shared. The memory of how it came (70 ms) lives with it, per body, across updates.
constexpr int kCands = 48, kCandBodies = 16;
struct Cand {
    void* obj = nullptr; int id = -1; bool ai = false;
    double lastT = -1.0;                       // when it was last asked for: the oldest goes when a new one needs room
    unsigned shapeAt = 0, stateAt = 0;         // the update its shape / its state was read in (0 = never)
    int nb = 0;                                // its bodies, from its last shape
    int body[kCandBodies] = {};
    V3 at[kCandBodies];                        // where each body's motion is read (any point serves: At() carries it rigidly)
    unsigned readAt[kCandBodies] = {};
    bool read[kCandBodies] = {};
    impale::Motion now[kCandBodies];
    impale::Memory mem[kCandBodies];
    int ns = 0;
    pbody::Solid so[pbody::kSolidsMax];
    int bodies[pbody::kSolidsMax] = {};
    const char* via = "";
    bool alive = false, dead = false, placed = false;   // stateAt: an AI's BodyGrabObjectAlive, BodyGrabAiDead == 1, LidObjWorld
    V3 pos;
};
Cand g_cand[kCands];
unsigned g_update = 0;                         // ImpaleTick's count (never 0 while it runs)
struct CostCount { unsigned full = 0, skipped = 0, shapes = 0, cuts = 0, updates = 0; double worstUs = 0.0; } g_cost;
Cand& CandOf(void* obj, int id, bool ai, double t)
{
    int old = 0;
    for (int i = 0; i < kCands; ++i) {
        Cand& c = g_cand[i];
        if (c.obj == obj && c.id == id && c.ai == ai) { c.lastT = t; return c; }
        if (c.lastT < g_cand[old].lastT) { old = i; }
    }
    Cand& c = g_cand[old];
    c = Cand{};
    c.obj = obj;
    c.id = id;
    c.ai = ai;
    c.lastT = t;
    return c;
}
void ReadShape(Cand& c)
{
    if (c.shapeAt == g_update) { return; }
    c.shapeAt = g_update;
    ++g_cost.shapes;
    c.ns = ShapeOf(c.obj, c.ai, c.so, c.bodies, &c.via);
    bool first[kCandBodies] = {};
    for (int i = 0; i < c.ns; ++i) {
        int k = 0;
        while (k < c.nb && c.body[k] != c.bodies[i]) { ++k; }
        if (k == c.nb) {
            if (c.nb >= kCandBodies) { continue; }
            c.body[c.nb] = c.bodies[i];
            c.mem[c.nb] = impale::Memory{};
            c.readAt[c.nb] = 0;
            ++c.nb;
        }
        if (!first[k]) { first[k] = true; c.at[k] = c.so[i].c; }   // at its first solid, where Fastest read it before
    }
}
void ReadMotion(Cand& c, double t)
{
    for (int k = 0; k < c.nb; ++k) {
        if (c.readAt[k] == g_update) { continue; }
        c.readAt[k] = g_update;
        float p[3], v[3], w[3];
        FromV(c.at[k], p);
        c.read[k] = HeavyPropBodyMotion(c.obj, c.body[k], p, v, w);
        if (!c.read[k]) { continue; }
        c.now[k] = { ToV(v), ToV(w), c.at[k] };
        impale::Note(c.mem[k], c.now[k], t);
    }
}
// True = no bar of b can go into it now: it and the bar are too slow at every tip. A body whose motion cannot be read meets nothing (Fastest skips it).
bool TooSlowFor(const Bundle& b, const Cand& c, double t)
{
    const impale::Motion carrier = MotionOf(b);
    for (int r = 0; r < kRows; ++r) {
        const float cm = b.moves ? Len(impale::At(carrier, b.tip[r])) : 0.0f;
        for (int k = 0; k < c.nb; ++k) {
            if (c.read[k] && c.readAt[k] == g_update && !impale::TooSlow(cm, impale::FastestAt(c.mem[k], c.now[k], b.tip[r], t), kFastMps)) { return false; }
        }
    }
    return true;
}

// ---- R2: who comes down on a point ----
struct Meet { int row = -1, part = -1; V3 at, n, v; float against = kFastMps; };   // v = the tip against the thing
// The bar it runs onto fastest. Only what is there within the next physics step counts.
Meet Fastest(const Bundle& b, const Cand& c, double t)
{
    Meet m;
    const pbody::Solid* so = c.so;
    const int* bodies = c.bodies;
    const int n = c.ns;
    struct Mo { int body; impale::Motion now; const impale::Memory* mem; } mo[kCandBodies];
    int nm = 0;
    for (int k = 0; k < c.nb; ++k) { if (c.read[k] && c.readAt[k] == g_update) { mo[nm++] = { c.body[k], c.now[k], &c.mem[k] }; } }
    const impale::Motion carrier = MotionOf(b);
    for (int r = 0; r < kRows && nm; ++r) {
        const V3 T = b.tip[r], u = b.axis[r], from = Sub(T, Mul(u, 0.30f)), to = Add(T, Mul(u, 0.14f));
        float best = 1e9f;
        int part = -1;
        V3 at, nr;
        for (int i = 0; i < n; ++i) {   // one after the other, so that the part that was met is known
            V3 a, q;
            float th = 0.0f;
            if (Len(Sub(so[i].c, T)) > 0.35f + Len(so[i].half) || !solids::Line(so + i, 1, from, to, &a, &q, &th)) { continue; }
            const float along = Dot(Sub(a, from), u);
            if (along < best) { best = along; part = i; at = a; nr = q; }
        }
        if (part < 0) { continue; }
        const Mo* k = nullptr;
        for (int i = 0; i < nm; ++i) { if (mo[i].body == bodies[part]) { k = &mo[i]; } }
        if (!k) { continue; }
        const V3 v = Sub(b.moves ? impale::At(carrier, T) : V3{}, impale::Came(*k->mem, k->now, T, u, t));
        const float against = Dot(v, u), out = Dot(Sub(at, T), u);
        if (against <= m.against || out > 0.01f + against * 0.022f) { continue; }
        m.row = r;
        m.part = part;
        m.at = at;
        m.n = nr;
        m.v = v;
        m.against = against;
    }
    return m;
}
// One bundle and one thing: skipped when neither moves enough, else its shape (once an update) and the bars against it.
Meet Look(const Bundle& b, Cand& c, double t)
{
    if (!c.shapeAt) { ReadShape(c); }          // first sight: which bodies it has
    ReadMotion(c, t);
    if (c.nb > 0 && TooSlowFor(b, c, t)) { ++g_cost.skipped; return Meet{}; }
    ReadShape(c);
    ReadMotion(c, t);                          // a body the new shape names
    ++g_cost.full;
    return c.ns > 0 ? Fastest(b, c, t) : Meet{};
}
void SayVerdict(const char* what, const void* obj, const Bundle& b, const char* verdict, float mps, float kg, float J, float need, float deg, ULONGLONG now)
{
    if (mps < 1.0f) { return; }
    CoolDown(obj, b.obj, now + 400);
    if (Say()) { LOG("[IMPALE] %s %p met a point at %.1f m/s with %.1f kg behind it: %s (%.1f J, it needs %.1f; %.0f deg off the bar)", what, obj, mps, kg, verdict, J, need, deg); }
}
float CarrierKg(const Bundle& b, int row)   // 0 = the world
{
    if (!b.carrier) { return 0.0f; }
    float p[3], d[3];
    FromV(b.tip[row], p);
    FromV(b.axis[row], d);
    PropContactInfo c;
    return PropIndexContact(b.carrier, p, d, &c) && c.effMass > 0.1f ? c.effMass : 10.0f;
}
void Props(const Bundle& b, double t, ULONGLONG now)
{
    PropHit hits[16];
    float c[3];
    FromV(b.mid, c);
    const int n = PropIndexNear(c, 0.9f * b.scale, propidx::kRunning, hits, 16);
    for (int i = 0; i < n; ++i) {
        const PropHit& h = hits[i];
        if (!h.obj || h.obj == b.carrier || h.obj == b.obj || (h.kind & propidx::kWeapon) || h.anchored || h.mass > 200.0f || Busy(h.obj)) { continue; }
        if (std::strncmp(h.cls, "AIRelict", 8) == 0 || Cooling(h.obj, b.obj, now)) { continue; }
        Cand& c = CandOf(h.obj, h.id, false, t);
        const Meet m = Look(b, c, t);
        if (m.row < 0) { continue; }
        const char* via = c.via;
        propstab::In in;
        PropContactInfo part;
        float at[3], back[3];
        FromV(m.at, at);
        FromV(Mul(b.axis[m.row], -1.0f), back);
        if (!PropIndexContact(h.obj, at, back, &part)) { continue; }
        in.mat = propstab::MatOf(part.material, (part.flags & propphys::kPF_pierceable) != 0);
        FromV(m.v, in.vel);
        FromV(b.axis[m.row], in.axis);
        FromV(m.n, in.normal);
        in.kg = impale::BlowKg(part.effMass > 0.05f ? part.effMass : h.mass, CarrierKg(b, m.row));
        in.outM = 0.0f;
        in.widthM = kSpikeBars[m.row].sideM * b.scale;
        in.maxDepthM = kSpikeBars[m.row].freeM * b.scale;
        const propstab::Out o = propstab::Decide(in);
        char what[64], mat[48];
        std::snprintf(what, sizeof(what), "%s", h.mesh);
        std::snprintf(mat, sizeof(mat), "%s", part.material);
        if (o.v != propstab::V::In) {
            static const char* const kSay[] = { "nothing", "it GLANCED off", "it STOPPED on the point", "no point goes into that SOLID part", "in" };
            SayVerdict(what, h.obj, b, kSay[static_cast<int>(o.v)], o.alongMps, in.kg, o.energyJ, o.needJ, o.angleDeg, now);
            continue;
        }
        const propstab::Row row = propstab::RowOf(in.mat);
        Hole hole;
        hole.at = m.at;
        hole.goM = o.depthM;
        hole.mps = m.against;
        hole.holdN = row.holdN;
        hole.holdNPerM = row.holdNPerM * propstab::Clamp(in.widthM / propstab::kRefWidthM, 0.5f, 2.0f);
        hole.inN = row.resistN;
        hole.turnNm = std::fmax(20.0f, o.snapNm);
        void* obj = h.obj;
        if (!Stick(obj, h.id, 0, false, what, b, m.row, hole, now)) { continue; }
        if (Say()) {
            LOG("[IMPALE] %s %p is ON A SPIKE: bar %d of rebar %p (%s), %.1f m/s x %.1f kg = %.0f J into %s (%s), it needs %.1f: %.0f cm deep", what, obj, m.row + 1, b.obj,
                b.carrier ? "carried by its prop" : "in the world", o.alongMps, in.kg, o.energyJ, mat, via, o.needJ, o.depthM * 100.0f);
        }
    }
}
// the AIs near the player, asked ten times a second
struct Ai { void* obj = nullptr; int id = -1; };
Ai g_ai[24];
int g_nAi = 0;
void AisTick(V3 player, ULONGLONG now)
{
    static ULONGLONG s_at = 0;
    if (now - s_at < 100) { return; }
    s_at = now;
    float c[3];
    FromV(player, c);
    void* ais[24];
    const int n = BodyGrabAisNear(c, kAwayM, ais, 24);
    g_nAi = 0;
    for (int i = 0; i < n; ++i) { if (ais[i] && BodyGrabObjectId(ais[i], &g_ai[g_nAi].id)) { g_ai[g_nAi++].obj = ais[i]; } }
}
tip::Tip BarTip(const Bundle& b, int row) { return { kSpikeBars[row].sideM * b.scale, kSpikeBars[row].freeM * b.scale, false }; }
// The hitbox is fatter than the flesh (test 35): that much more before the bar is really in.
constexpr float kFatM = 0.03f;
bool StickBody(const Ai& a, const Bundle& b, int row, int body, V3 at, float depth, float mps, ULONGLONG now)
{
    Hole h;
    h.at = at;
    h.goM = depth + kFatM;
    h.mps = mps;
    h.holdN = 20.0f;   // tip::PullOutN's two parts
    h.holdNPerM = tip::kGripNPerM * BarTip(b, row).widthM / tip::kRefWidthM;
    h.inN = tip::kFleshN;
    h.turnNm = 40.0f;
    return Stick(a.obj, a.id, body, true, "a dead body", b, row, h, now);
}
void Bodies(const Bundle& b, double t, ULONGLONG now)
{
    for (int i = 0; i < g_nAi; ++i) {
        const Ai a = g_ai[i];
        if (Busy(a.obj) || Cooling(a.obj, b.obj, now)) { continue; }
        Cand& c = CandOf(a.obj, a.id, true, t);
        if (c.stateAt != g_update) {               // once an update, not once a bundle
            c.stateAt = g_update;
            float W[12];
            c.alive = PhysAlive(a.obj, a.id, physguard::kImpaleCache);   // PF3: named when refused
            c.dead = c.alive && BodyGrabAiDead(a.obj) == 1;
            c.placed = c.dead && LidObjWorld(a.obj, W);
            if (c.placed) { c.pos = { W[3], W[7], W[11] }; }
        }
        if (!c.dead || !c.placed || Len(Sub(c.pos, b.mid)) > 4.0f) { continue; }
        const Meet m = Look(b, c, t);
        if (m.row < 0) { continue; }
        const int* bodies = c.bodies;
        float at[3], com[3], kg = 0.0f;
        int bi = -1;
        FromV(m.at, at);
        if (BodyGrabBodyNear(a.obj, at, &bi, com, &kg) != 1 || !(kg > 0.0f)) { kg = 5.0f; }
        tip::In in;
        FromV(m.v, in.vel);
        FromV(b.axis[m.row], in.axis);
        in.massKg = impale::BlowKg(kg, CarrierKg(b, m.row));
        in.skinSignedM = 0.0f;
        const tip::Out o = tip::Decide(BarTip(b, m.row), in);
        if (o.v != tip::Verdict::Pierce) {
            SayVerdict("a dead body", a.obj, b, o.v == tip::Verdict::Glance ? "it GLANCED off" : "it STOPPED on the point", o.alongMps, in.massKg, o.energyJ, o.needJ, o.angleDeg, now);
            continue;
        }
        if (StickBody(a, b, m.row, bodies[m.part], m.at, o.depthM, m.against, now) && Say()) {
            LOG("[IMPALE] a dead body %p is ON A SPIKE: bar %d of rebar %p (%s), body %d, %.1f m/s x %.1f kg = %.0f J, it needs %.1f: %.0f cm deep", a.obj, m.row + 1, b.obj,
                b.carrier ? "carried by its prop" : "in the world", bodies[m.part], o.alongMps, in.massKg, o.energyJ, o.needJ, o.depthM * 100.0f);
        }
    }
}

// ---- R3: the points of a prop that moves, and the living ----
// It stays on the point once it is a body: at once, or when this blow's fall has begun.
struct Dying { Ai a; void* spike = nullptr; int row = -1; float depth = 0.0f, mps = 0.0f; ULONGLONG until = 0; };
Dying g_dying[6];
void Living(uintptr_t player, const EnemyBody* e, int ne, double t, ULONGLONG now)
{
    for (int i = 0; i < g_nb; ++i) {
        const Bundle& b = g_b[i];
        if (!b.carrier || !b.moves) { continue; }
        impale::Memory& mem = MemoryOf(b.obj, b.id, -2, t);   // per bundle: the point its motion is given at is the bundle's own
        const impale::Motion mnow = MotionOf(b);
        impale::Note(mem, mnow, t);
        if (!b.players) { continue; }
        for (int k = 0; k < ne; ++k) {
            if (!e[k].ai || e[k].n <= 0 || Len(Sub(ToV(e[k].a[0]), b.mid)) > 3.0f || Cooling(e[k].ai, b.carrier, now)) { continue; }
            if (BodyGrabAiDead(e[k].ai) != 0 || !PushGrabIsEnemy(reinterpret_cast<void*>(player), e[k].ai)) { continue; }
            int row = -1, bone = -1;
            float most = 1.0f;
            V3 vel, at;
            for (int r = 0; r < kRows; ++r) {
                const V3 u = b.axis[r], T = b.tip[r], v = impale::Came(mem, mnow, T, Mul(u, -1.0f), t);   // the fastest it went the way it points
                const float along = Dot(v, u);
                if (!(along > most)) { continue; }
                // what is solid of a standing body is a hand's width outside its bones' capsules: the engine stops the point there
                const V3 from = Sub(T, Mul(u, 0.25f)), to = Add(T, Mul(u, 0.12f + along * 0.02f));
                const impact::V3 A = { from.x, from.y, from.z }, B = { to.x, to.y, to.z };
                for (int s = 0; s < e[k].n; ++s) {
                    float p = 0.0f, q = 0.0f;
                    const impact::V3 C = { e[k].a[s][0], e[k].a[s][1], e[k].a[s][2] }, D = { e[k].b[s][0], e[k].b[s][1], e[k].b[s][2] };
                    if (impact::SegSeg(A, B, C, D, &p, &q) > e[k].r[s]) { continue; }
                    row = r;
                    bone = e[k].bone[s];
                    most = along;
                    vel = v;
                    at = Add(from, Mul(Sub(to, from), p));
                    break;
                }
            }
            if (row < 0) { continue; }
            tip::In in;
            FromV(vel, in.vel);
            FromV(b.axis[row], in.axis);
            in.massKg = CarrierKg(b, row);
            in.skinSignedM = 0.0f;
            const tip::Out o = tip::Decide(BarTip(b, row), in);
            CoolDown(e[k].ai, b.carrier, now + 900);
            physdmg::Strike st;
            st.speed = Len(vel);
            st.into = o.alongMps;
            st.align = st.speed > 0.0f ? o.alongMps / st.speed : 0.0f;
            physdmg::Rescore(st, physdmg::kPoint, in.massKg, PhysDmgCfg());
            const char* boneName = bone >= 0 ? HandCollisionBoneName(bone) : "body";
            if (o.v != tip::Verdict::Pierce || !(st.damage > 0.0f)) {
                if (Say()) { LOG("[IMPALE] a moving spike touched enemy %p's %s at %.1f m/s: %s, no harm", e[k].ai, boneName, o.alongMps, o.v == tip::Verdict::Glance ? "from the side" : "too slow"); }
                continue;
            }
            float origin[3], took = 0.0f;
            FromV(Sub(at, Mul(vel, 0.5f / std::fmax(0.1f, st.speed))), origin);
            const char* why = "";
            const float dmg = PhysDmgFlightHit(player, e[k].ai, st, origin, &took, &why);
            float spot[3], way[3];                     // PX1: a block's rebar that ran in is that block's hit
            FromV(at, spot);
            FromV(vel, way);
            const char* const xr = took != 0.0f ? ImpactXray(reinterpret_cast<void*>(player), e[k].ai, b.carrier, spot, way, st.speed) : "-";
            ImpactDealt(b.carrier, e[k].ai);
            ImpactNoteTouch(e[k].ai);
            if (Say()) {
                LOG("[IMPALE] a spike of prop %p RAN INTO enemy %p's %s at %.1f m/s, %.1f kg behind the point = %.0f J: %.0f damage, it cost %.0f, %.0f cm deep%s%s | x-ray: %s", b.carrier, e[k].ai, boneName,
                    o.alongMps, in.massKg, o.energyJ, dmg, took, o.depthM * 100.0f, BodyGrabAiDead(e[k].ai) == 1 ? " - DEAD" : "", took > 0.0f || !why ? "" : why, xr);
            }
            if (!PropImpale) { continue; }   // R2 off: nothing stays on a point
            Dying* d = &g_dying[0];
            for (Dying& x : g_dying) { if (x.until < d->until) { d = &x; } }
            *d = Dying{ { e[k].ai, e[k].id }, b.obj, row, o.depthM, o.alongMps, now + 1500 };
        }
    }
    for (Dying& d : g_dying) {
        if (!d.a.obj) { continue; }
        const Bundle* b = BundleOf(d.spike);
        if (now > d.until || !b || Busy(d.a.obj) || !BodyGrabObjectAlive(d.a.obj, d.a.id)) { d = Dying{}; continue; }
        if (BodyGrabAiDead(d.a.obj) != 1 || !JointDrivesOk()) { continue; }
        pbody::Solid so[pbody::kSolidsMax];
        int bodies[pbody::kSolidsMax];
        const char* via = "";
        const int n = ShapeOf(d.a.obj, true, so, bodies, &via);
        const V3 T = b->tip[d.row], u = b->axis[d.row];
        for (int i = 0; i < n; ++i) {
            V3 at, nr;
            float th = 0.0f;
            if (!solids::Line(so + i, 1, Sub(T, Mul(u, 0.35f)), Add(T, Mul(u, 0.06f)), &at, &nr, &th)) { continue; }
            if (StickBody(d.a, *b, d.row, bodies[i], at, std::fmax(d.depth, 0.10f), std::fmax(1.0f, d.mps), now) && Say()) {
                LOG("[IMPALE] the enemy %p that was run through stays ON THE SPIKE (body %d)", d.a.obj, bodies[i]);
            }
            d = Dying{};
            break;
        }
    }
}

}  // namespace

bool ImpaleHolds(const void* obj)
{
    for (const On& o : g_on) { if (obj && o.obj == obj && !o.leaving) { return true; } }
    return false;
}
void ImpaleSpikeGone(const void* spike)
{
    const ULONGLONG now = GetTickCount64();
    for (On& o : g_on) { if (o.obj && o.spike == spike && !o.leaving) { Leave(o, "the rebar was pulled out", now); } }
}
int ImpaleBarsNear(const float p[3], float r, BarNow* out, int max)
{
    int n = 0;
    for (int i = 0; i < g_nb && n + kRows <= max; ++i) {
        const Bundle& b = g_b[i];
        if (Len(Sub(b.mid, ToV(p))) > r) { continue; }
        for (int k = 0; k < kRows; ++k) {
            BarNow& x = out[n++];
            x.spike = b.obj;
            x.id = b.id;
            x.row = k;
            FromV(b.tip[k], x.tip);
            FromV(b.axis[k], x.axis);
            x.freeM = kSpikeBars[k].freeM * b.scale;
            x.sideM = kSpikeBars[k].sideM * b.scale;
        }
    }
    return n;
}

void ImpaleTick(uintptr_t player)
{
    COSTP("impale");
    float P[12];
    if (!player || !LidObjWorld(reinterpret_cast<void*>(player), P)) { return; }
    const ULONGLONG now = GetTickCount64();
    const double t = NowS();
    const V3 me = { P[3], P[7], P[11] };
    Gather(me, now);
    HoldAll(now);
    if (!g_nb || (!PropImpale && !PropImpaleLiving)) { return; }
    AisTick(me, now);
    if (PropImpale && JointDrivesOk()) {
        static int s_turn = 0;
        if (++g_update == 0) { g_update = 1; }
        ++g_cost.updates;
        const int start = s_turn < g_nb ? s_turn : 0;
        const double t0 = NowS();
        int done = 0;
        bool cut = false;
        while (done < g_nb) {
            const Bundle& b = g_b[(start + done) % g_nb];
            Props(b, t, now);
            Bodies(b, t, now);
            ++done;
            if (done < g_nb && (NowS() - t0) * 1.0e6 > impale::kBudgetUs) { cut = true; break; }   // the rest go first next update
        }
        const double us = (NowS() - t0) * 1.0e6;
        g_cost.worstUs = std::fmax(g_cost.worstUs, us);
        if (cut) { ++g_cost.cuts; }
        s_turn = impale::NextTurn(start, done, g_nb, cut);
    }
    static ULONGLONG s_costAt = 0;
    if (!s_costAt) { s_costAt = now; }
    if (now - s_costAt >= 60000) {
        s_costAt = now;
        if (g_cost.updates) {
            LOG("[IMPALE] COST 60 s: %u updates looked for things on points | %u bundle-thing pairs checked in full, %u skipped (neither moved enough to go in) | "
                "%u shapes read | %u updates ran over %.0f us and went on with the next bundle next update | worst %.0f us",
                g_cost.updates, g_cost.full, g_cost.skipped, g_cost.shapes, g_cost.cuts, impale::kBudgetUs, g_cost.worstUs);
        }
        g_cost = CostCount{};
    }
    bool any = false;
    for (int i = 0; i < g_nb; ++i) { any = any || g_b[i].carrier; }
    for (const Dying& d : g_dying) { any = any || d.a.obj; }
    if (PropImpaleLiving && any) {
        static EnemyBody s_e[8];
        Living(player, s_e, HandCollisionEnemyBodies(s_e, 8), t, now);
    }
}

}  // namespace dlvr
