// playerbody.cpp - the player's own body, solid (playerbody.h).
#include "playerbody.h"
#include "costp.h"   // PERF-P
#include "camhook.h"          // CamHookGetRenderedViewMatrix - [HITCAM] the drawn camera

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"      // the objects near, their bodies and boxes
#include "boneblend.h"     // RigTrackingFrameRead
#include "handcoll.h"      // HandCollisionWorldPos - the player's feet
#include "heavyprop.h"     // HeavyPropObjXf
#include "hitcam_logic.h"
#include "limbparts_logic.h"
#include "holster.h"       // HolsterBodyRead - the headset's neck, the hips, where the body faces
#include "physbody.h"      // BodyElemId, BodyElemSkin
#include "physhold.h"      // HoldSpared
#include "physworld.h"     // RagdollShoveShare
#include "propguard.h"     // PropAnchored, PropGuardWrote
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"
#include "propopen.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using namespace pbody;

constexpr float kSolverStepS = 0.02f;        // the physics steps at 50 Hz: a force given once lasts this long
constexpr float kLooseMaxKg = 120.0f;
constexpr ULONGLONG kAgainMs = 40;           // one push per body in two solver steps: the next reading has to show the last one

PlayerBodyNow g_now;
double g_at = 0.0;
unsigned g_lines = 0, g_pushes = 0;
struct Pushed { void* obj = nullptr; int body = -1; ULONGLONG until = 0; };
Pushed g_pushed[16];

double Clock()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }

bool MayPush(void* obj, int body, ULONGLONG now)
{
    Pushed* s = &g_pushed[0];
    for (Pushed& p : g_pushed) {
        if (p.obj == obj && p.body == body) { if (now < p.until) { return false; } s = &p; break; }
        if (p.until < s->until) { s = &p; }
    }
    *s = { obj, body, now + kAgainMs };
    return true;
}

// the five shapes, where the player is now
bool Follow(uintptr_t player)
{
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f, eye[3], neck[3], hip[3], yaw = 0.0f, feet[3];
    long long qpc = 0;
    if (!RigTrackingFrameRead(anchor, &cby, &sby, head, &qpc) || !HolsterBodyRead(eye, neck, hip, &yaw)) { return false; }
    const double t = Clock();
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    if (t - static_cast<double>(qpc) / static_cast<double>(f.QuadPart) > 0.25) { return false; }   // the arms are not solved now (a cutscene, a menu)
    const auto world = [&](const float p[3]) {
        const float x = p[0] - head[0], y = p[1] - head[1], z = p[2] - head[2];
        return V3{ anchor[0] + x * cby + z * sby, anchor[1] + y, anchor[2] - x * sby + z * cby };
    };
    const float fx = -std::sin(yaw), fz = -std::cos(yaw);   // holster_logic.h: yaw left positive, -z ahead
    const V3 fwd = { fx * cby + fz * sby, 0.0f, -fx * sby + fz * cby };
    const bool okFeet = HandCollisionWorldPos(reinterpret_cast<void*>(player), feet) && anchor[1] - feet[1] > 0.4f && anchor[1] - feet[1] < 2.3f;
    PlayerBodyNow b;
    Build(world(eye), world(neck), world(hip), fwd, okFeet ? feet[1] : anchor[1] - 1.65f, b.cap);
    b.n = kParts;
    b.chest = Mul(Add(b.cap[kChest].a, b.cap[kChest].b), 0.5f);
    b.yaw = std::atan2(sby, cby);
    b.fwd = fwd;
    const float dt = static_cast<float>(t - g_at);
    if (g_now.n && dt > 0.001f && dt < 0.2f) {
        const V3 v = Mul(Sub(b.chest, g_now.chest), 1.0f / dt);
        if (Len(v) < 30.0f) { b.vel = hold::Smooth(g_now.vel, v, dt); }
    }
    g_at = t;
    const bool first = !g_now.n;
    g_now = b;
    if (first && g_lines < 20) {
        ++g_lines;
        LOG("[PBODY] READY - the player's body is solid for held props: eye %.2f m, chest %.2f m, hips %.2f m, knees %.2f m over the feet%s | facing (%.2f %.2f)", world(eye).y - feet[1],
            b.chest.y - feet[1], b.cap[kHips].a.y - feet[1], b.cap[kThighR].b.y - feet[1], okFeet ? "" : " (the feet are GUESSED)", fwd.x, fwd.z);
    }
    return true;
}

// a limb's row in limb_weights.inc, by its own mesh; remembered, for a swung one is asked about at every update
struct Limb { void* obj; int id; const limb::LimbRow* row; int elem[3]; };
const Limb* LimbOf(void* obj)
{
    static Limb s_was[12] = {};
    static int s_at = 0;
    int id = -1;
    if (!BodyGrabObjectId(obj, &id)) { return nullptr; }
    for (const Limb& w : s_was) { if (w.obj == obj && w.id == id) { return w.row ? &w : nullptr; } }
    char mesh[64] = {};
    if (!HeavyPropMeshName(obj, mesh, sizeof(mesh))) { return nullptr; }
    const limb::LimbRow* r = limb::Find(mesh);
    Limb& w = s_was[s_at];
    s_at = (s_at + 1) % 12;
    w = { obj, id, r, { -1, -1, -1 } };
    if (r) {
        const char* const* bone = limb::BonesOf(r->piece);
        char nm[24];
        for (int k = 0; bone && k < 3; ++k) {
            std::snprintf(nm, sizeof(nm), "%c_%s", r->mesh[std::strlen(r->mesh) - 1], bone[k]);   // the mesh has the whole skeleton's bones: the limb's own side
            w.elem[k] = BodyElemId(obj, nm);
        }
    }
    return r ? &w : nullptr;
}
const limb::LimbRow* LimbRowOf(void* obj) { const Limb* l = LimbOf(obj); return l ? l->row : nullptr; }

// the limb's bones where they are now (limb_boxes.inc is in their frames); a head: the mesh's own frame
int LimbBones(void* obj, const Limb& l, limb::BoneNow out[3])
{
    const char* const* bone = limb::BonesOf(l.row->piece);
    int n = 0;
    if (!bone) {
        const limb::LimbBox* r = limb::BoxRow(l.row->mesh, "head");
        float W[12], I[12];
        if (!r || !HeavyPropObjXf(obj, W, I)) { return 0; }
        out[0] = limb::BoneFrom(W, "head", { r->boneC[0], r->boneC[1], r->boneC[2] }, r);
        return 1;
    }
    for (int k = 0; k < 3; ++k) {
        bodyattach::SkinBone s;
        if (l.elem[k] < 0 || !BodyElemSkin(obj, l.elem[k], &s)) { continue; }
        out[n++] = limb::BoneFrom(s.m.m, bone[k], { 0.5f * (s.mn[0] + s.mx[0]), 0.5f * (s.mn[1] + s.mx[1]), 0.5f * (s.mn[2] + s.mx[2]) }, limb::BoxRow(l.row->mesh, bone[k]));
    }
    return n;
}
using MassGet = float(__fastcall*)(void*);
using MassSet = void(__fastcall*)(void*, float);
bool SetMass(MassGet get, MassSet set, void* body, float kg, float* was, float* is)   // SetMass scales the inertia with it
{
    __try {
        *was = get(body);
        if (std::fabs(*was - kg) > 0.02f * kg) { set(body, kg); }
        *is = get(body);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// one moving body against the player: turned back softly
void PushOut(void* obj, int body, const Solid* s, int ns, const char* what, ULONGLONG now, bool prop, bool out)
{
    V3 n;
    int part = -1;
    const float in = Deepest(s, ns, Pose{}, g_now.cap, g_now.n, &n, &part);
    if (in <= 0.0f) { return; }
    float c[3], v[3], m = 0.0f;
    if (!BodyGrabBodyVel(obj, body, c, v)) { return; }
    int bi = -1;
    float bp[3];
    if (BodyGrabBodyNear(obj, c, &bi, bp, &m) != 1 || m > kLooseMaxKg) { return; }
    const V3 vel = ToV(v);
    const float vIn = Dot(Sub(vel, g_now.vel), n), own = Len(vel);
    float J = !out ? OutImpulse(m, in, vIn, own) : prop || own > kOwnMps ? ExpelImpulse(m, in, vIn, own) : 0.0f;   // a body that lies still is left lying
    if (J <= 0.0f || !MayPush(obj, body, now)) { return; }
    if (!prop) {   // K5
        const float dv[3] = { -n.x * J / m, -n.y * J / m, -n.z * J / m };
        J *= RagdollShoveShare(obj, body, v, dv);
        if (J <= 0.0f) { return; }
    }
    const float f[3] = { -n.x * J / kSolverStepS, -n.y * J / kSolverStepS, -n.z * J / kSolverStepS };
    const bool ok = BodyGrabPushBody(obj, body, c, f);
    if (prop) { PropGuardWrote(obj, propguard::kBody, -n.y * J / m); }   // test 6 H2: the body, told apart from a hand's shove
    ++g_pushes;
    if (g_lines < 120) {
        static const char* const kName[kParts] = { "head", "chest", "hips", "right thigh", "left thigh" };
        ++g_lines;
        LOG("[PBODY] %s %p (%.1f kg) came in at %.1f m/s, %.0f mm into the %s - %s with %.1f N s%s", what, obj, m, Len(vel), in * 1000.0f, kName[part], out ? "pushed out" : "turned back", J, ok ? "" : " *** REFUSED ***");
    }
}

void Loose(uintptr_t player, ULONGLONG now)
{
    const float at[3] = { g_now.chest.x, g_now.chest.y, g_now.chest.z };
    PropHit hits[16];
    const int n = PropIndexNear(at, 1.0f, propidx::kRunning, hits, 16);
    for (int i = 0; i < n; ++i) {
        void* o = hits[i].obj;
        if (!o || hits[i].anchored || hits[i].mass > kLooseMaxKg || HoldSpared(o) || HeavyPropPushed(o) || !hits[i].movable) { continue; }
        if (std::strcmp(hits[i].cls, "AIRelictParticle") == 0) { continue; }
        const float c[3] = { 0.5f * (hits[i].wmn[0] + hits[i].wmx[0]), 0.5f * (hits[i].wmn[1] + hits[i].wmx[1]), 0.5f * (hits[i].wmn[2] + hits[i].wmx[2]) };
        int body = -1;
        float bp[3], m = 0.0f;
        Solid s[kSolidsMax];
        const int ns = SolidsOf(o, Pose{}, s, kSolidsMax);
        if (ns > 0 && BodyGrabBodyNear(o, c, &body, bp, &m) == 1) { PushOut(o, body, s, ns, hits[i].mesh, now, true, PlayerBackstop && !(hits[i].kind & propidx::kWeapon)); }
    }
    // ragdolls: a fallen enemy, a thrown one, a corpse - each hitbox by itself. A standing enemy has none. Not the one a hand drags.
    void* ais[6];
    const int na = BodyGrabAisNear(at, 1.5f, ais, 6);
    for (int i = 0; i < na; ++i) {
        void* a = ais[i];
        if (!a || reinterpret_cast<uintptr_t>(a) == player || a == BodyGrabHeldObject(0, nullptr) || a == BodyGrabHeldObject(1, nullptr) || a == BodyGrabHeldLiveAi(0) ||
            a == BodyGrabHeldLiveAi(1)) { continue; }
        BodyGrabHitbox hb[24];
        const int nh = BodyGrabRagdollHitboxes(a, hb, 24);
        for (int k = 0; k < nh; ++k) {
            const BodyGrabHitbox& x = hb[k];
            const Solid s = SolidOfHitbox(x);
            PushOut(a, x.body, &s, 1, "a ragdoll's part of", now, false, PlayerBackstop);
        }
    }
}

}  // namespace

Solid SolidOfHitbox(const BodyGrabHitbox& x)
{
    Solid s;
    s.c = ToV(x.c);
    s.q = { x.q[0], x.q[1], x.q[2], x.q[3] };
    s.half = x.shape == 1 ? V3{ x.prm[0], x.prm[0], x.prm[0] } : x.shape == 2 ? V3{ x.prm[0], x.prm[0], x.prm[0] + 0.5f * x.prm[1] } : V3{ 0.5f * x.prm[0], 0.5f * x.prm[1], 0.5f * x.prm[2] };
    return s;
}

int SolidsOf(void* obj, const Pose& frame, Solid* out, int cap, const char** what)
{
    COSTP("body solids");
    const char* unasked = nullptr;
    if (!what) { what = &unasked; }
    *what = "its bones' boxes";
    const Q iq = Conj(frame.q);
    int n = 0;
    if (BodyGrabIsRelict(obj)) {   // the index's box is the whole body's mesh (0.8 x 1.9 m for a foot): its collision is the truth
        BodyGrabHitbox hb[8];
        const int nh = BodyGrabObjectHitboxes(obj, hb, 8);
        for (int k = 0; k < nh && n < cap; ++k) {
            out[n++] = SolidOfHitbox(hb[k]);
        }
        // it holds and hits where it is drawn: a bone that is not drawn has a box in the ragdoll all the same
        const Limb* l = PropLimbReal ? LimbOf(obj) : nullptr;
        if (l && n > 0 && n <= 8) {
            limb::Box b[8];
            for (int k = 0; k < n; ++k) { b[k] = { out[k].c, out[k].q, out[k].half }; }
            limb::BoneNow bone[3];
            const int nd = limb::Drawn(b, n, bone, LimbBones(obj, *l, bone));
            if (nd > 0) {
                n = nd;
                *what = "its drawn boxes";
                for (int k = 0; k < n; ++k) { out[k] = Solid{}; }
            } else { limb::Trim(b, n, l->row->piece); }   // its bones do not say which box is whose: the cut bone's is told by its length
            for (int k = 0; k < n; ++k) { out[k].c = b[k].c; out[k].q = b[k].q; out[k].half = b[k].half; }
        }
        for (int k = 0; k < n; ++k) {
            out[k].c = Rot(iq, Sub(out[k].c, frame.pos));
            out[k].q = MulQ(iq, out[k].q);
        }
        return n;
    }
    *what = "fitting boxes";
    if (const int no = PropFitSolids(obj, frame, out, cap)) { return no; }
    PropHit p;
    float W[12], I[12];
    if (cap < 1 || !PropIndexGet(obj, &p) || !HeavyPropObjXf(obj, W, I)) { return 0; }
    const float size[3] = { p.lmx[0] - p.lmn[0], p.lmx[1] - p.lmn[1], p.lmx[2] - p.lmn[2] };
    const V3 mid = { 0.5f * (p.lmx[0] + p.lmn[0]), 0.5f * (p.lmx[1] + p.lmn[1]), 0.5f * (p.lmx[2] + p.lmn[2]) };
    const V3 w = { W[0] * mid.x + W[1] * mid.y + W[2] * mid.z + W[3], W[4] * mid.x + W[5] * mid.y + W[6] * mid.z + W[7], W[8] * mid.x + W[9] * mid.y + W[10] * mid.z + W[11] };
    const float R[9] = { W[0], W[1], W[2], W[4], W[5], W[6], W[8], W[9], W[10] };
    const heavy::Shape sh = heavy::ClassifyShape(size);
    Solid& s = out[0];
    s = Solid{};
    s.c = Rot(iq, Sub(w, frame.pos));
    s.q = MulQ(iq, hold::FromR(R));
    s.half = { 0.5f * size[0], 0.5f * size[1], 0.5f * size[2] };
    s.round = sh.kind == heavy::Kind::Round;
    s.axis = s.round ? sh.axis : 1;
    *what = s.round ? "its plain cylinder" : "its plain box";
    return 1;
}

float LimbWeigh(void* obj, int body)
{
    static const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    static const MassGet get = en ? reinterpret_cast<MassGet>(GetProcAddress(en, "?GetMass@IPhBody@@QEBAMXZ")) : nullptr;
    static const MassSet set = en ? reinterpret_cast<MassSet>(GetProcAddress(en, "?SetMass@IPhBody@@QEAAXM@Z")) : nullptr;
    static unsigned s_lines = 0;
    const limb::LimbRow* row = PropLimbReal ? LimbRowOf(obj) : nullptr;
    void* b = BodyGrabBodyPtr(obj, body);
    if (!row || !b || !get || !set) { return 0.0f; }
    float was = 0.0f, is = 0.0f;
    const bool ok = SetMass(get, set, b, row->kg, &was, &is) && std::fabs(is - row->kg) < 0.05f * row->kg;
    if (s_lines < 60) {
        ++s_lines;
        Solid s[8];
        const char* how = "";
        const int n = SolidsOf(obj, Pose{}, s, 8, &how);
        BodyGrabHitbox hb[8];
        const int nh = BodyGrabObjectHitboxes(obj, hb, 8);
        char box[160] = "";
        for (int k = 0, at = 0; k < n && at < 140; ++k) {
            const int w = std::snprintf(box + at, sizeof(box) - at, "%s%.0fx%.0fx%.0f cm", k ? ", " : "", s[k].half.x * 200.0f, s[k].half.y * 200.0f, s[k].half.z * 200.0f);
            if (w < 0) { break; }
            at += w;
        }
        LOG("[LIMB] '%s' taken: %.2f kg -> %.2f kg%s | held and hits with %s: %s (%d of its ragdoll's %d boxes)", row->mesh, was, is, ok ? "" : " *** the weight did not take ***", how, n ? box : "*** no box ***", n, nh);
    }
    return ok ? is : 0.0f;
}

const PlayerBodyNow& PlayerBodyGet() { return g_now; }

int PlayerBodyShapes(PlayerShape out[5])
{
    for (int k = 0; k < g_now.n; ++k) {
        const Cap& c = g_now.cap[k];
        out[k] = { { c.a.x, c.a.y, c.a.z }, { c.b.x, c.b.y, c.b.z }, c.r, k };
    }
    return g_now.n;
}

// ---- S1 (local test 4, Jay: "dramatically shaking the camera, making me sick. Let's lower the shake from enemy attacks"): MEASURE FIRST. ----
// While a hit reaction plays (and 300 ms after it), every update: how far the feet were moved, how far the eye anchor moved against the
// body beyond what the real head did (hitcam::Excess - the game's own jolt), and how far the body yaw turned. One line a reaction, with the
// same numbers from the 5 s before it (no reaction) to compare. Reads only what is already read (RigReactionType, RigTrackingFrameRead,
// HandCollisionWorldPos); writes nothing.
namespace hit {
struct Last { bool on = false; hitcam::V3 eye, feet, head; float cby = 1.0f, sby = 0.0f; bool cam = false; hitcam::V3 off; } g_last;   // off = the rendered camera - the tracked eye
struct Sum { float feetM = 0.0f, feetMax = 0.0f, eyeM = 0.0f, eyeMax = 0.0f, yaw = 0.0f, yawMax = 0.0f, camM = 0.0f, camMax = 0.0f, offMax = 0.0f; unsigned n = 0, nCam = 0; };
Sum g_hit, g_calm;
long g_type = -1;
ULONGLONG g_from = 0, g_off = 0, g_calmFrom = 0;
bool g_in = false;
// S1c (log only): the same camera offset split into drift and back-and-forth, a hit against the last five calm seconds
hitcam::Splitter g_split;
hitcam::Split g_hitSplit;
hitcam::Calm g_calmS;
ULONGLONG g_stepMs = 0;
unsigned g_splitLines = 0;
void SplitTake()
{
    const hitcam::Split s = g_split.Take();
    if (g_in) { g_hitSplit.Join(s); } else { g_calmS.Put(s); }
}
void SplitSay(const char* who, const hitcam::Split& s, char* out, int n)
{
    if (!(s.ms > 0.0f)) { std::snprintf(out, n, "%s: none", who); return; }
    const auto mm = [&s](float x) { return s.PerS(x) * 1000.0f; };
    std::snprintf(out, n, "%s (%.1f s): feet %.0f, eye against the body %.0f mm/s | drift side %.0f up %.0f fore-aft %.0f mm/s | back-and-forth side %.0f up %.0f fore-aft %.0f mm/s | "
        "turns a second %.1f / %.1f / %.1f, swing %.0f / %.0f / %.0f mm (largest %.0f / %.0f / %.0f)", who, s.ms / 1000.0f, mm(s.feetM), mm(s.eyeM), mm(s.driftM[0]), mm(s.driftM[1]),
        mm(s.driftM[2]), mm(s.backM[0]), mm(s.backM[1]), mm(s.backM[2]), s.PerS(static_cast<float>(s.turns[0])), s.PerS(static_cast<float>(s.turns[1])),
        s.PerS(static_cast<float>(s.turns[2])), s.Swing(0) * 1000.0f, s.Swing(1) * 1000.0f, s.Swing(2) * 1000.0f, s.swingMax[0] * 1000.0f, s.swingMax[1] * 1000.0f, s.swingMax[2] * 1000.0f);
}
void SplitLine()   // a hit is over
{
    SplitTake();
    g_split.Break();
    if (g_splitLines >= 200) { return; }
    ++g_splitLines;
    char a[480], b[480], c[480];
    SplitSay("THE HIT", g_hitSplit, a, sizeof(a));
    SplitSay("RUNNING before it", g_calmS.Sum(true), b, sizeof(b));
    SplitSay("ALL CALM before it", g_calmS.Sum(false), c, sizeof(c));
    LOG("[HITCAM] SPLIT reaction %ld, the drawn camera off the tracked eye in the body's frame || %s || %s || %s", g_type, a, b, c);
    g_calmS = hitcam::Calm{};
}
void Add(Sum& s, float feet, float eye, float yaw)
{
    s.feetM += feet; s.feetMax = std::fmax(s.feetMax, feet);
    s.eyeM += eye; s.eyeMax = std::fmax(s.eyeMax, eye);
    s.yaw += std::fabs(yaw); s.yawMax = std::fmax(s.yawMax, std::fabs(yaw));
    ++s.n;
}
void Tick(uintptr_t player)
{
    if (!HitCamProbe || !player) { g_last.on = false; return; }
    const ULONGLONG now = GetTickCount64();
    float feet[3], anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    if (!HandCollisionWorldPos(reinterpret_cast<void*>(player), feet) || !RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr)) { g_last.on = false; return; }
    const long type = RigReactionType();
    const hitcam::V3 e = { anchor[0], anchor[1], anchor[2] }, f = { feet[0], feet[1], feet[2] }, h = { head[0], head[1], head[2] };
    const bool react = hitcam::IsHitReaction(type);
    if (react && !g_in) {   // a hit lands
        SplitTake();   // the calm second so far
        g_split.Break();
        g_hitSplit = hitcam::Split{};
        g_in = true;
        g_type = type;
        g_from = now;
        g_hit = Sum{};
    }
    if (react) { g_off = 0; g_type = type; } else if (g_in && !g_off) { g_off = now; }
    // test 5 S1: the camera that is DRAWN against the eye the headset gives (anchor = the tracked eye in the world): what the game adds to the view
    float cam[12];
    unsigned age = 999;
    const bool camOk = CamHookGetRenderedViewMatrix(cam, &age) && age <= 50;
    const hitcam::V3 off = camOk ? hitcam::Sub({ cam[3], cam[7], cam[11] }, e) : hitcam::V3{};
    if (camOk && hitcam::Len(off) < hitcam::kTeleportM) {
        Sum& s = g_in ? g_hit : g_calm;
        s.offMax = std::fmax(s.offMax, hitcam::Len(off));
        if (g_last.on && g_last.cam) {
            const float step = hitcam::Len(hitcam::Sub(off, g_last.off));
            if (step < hitcam::kTeleportM) { s.camM += step; s.camMax = std::fmax(s.camMax, step); ++s.nCam; }
        }
    }
    if (g_last.on) {
        const hitcam::V3 x = hitcam::Excess(g_last.eye, g_last.feet, g_last.head, e, f, h, cby, sby);
        const float fm = hitcam::Len(hitcam::Sub(f, g_last.feet)), em = hitcam::Len(x), yd = hitcam::YawStepDeg(g_last.cby, g_last.sby, cby, sby);
        if (fm < hitcam::kTeleportM && em < hitcam::kTeleportM) { Add(g_in ? g_hit : g_calm, fm, em, yd); }
        // S1c: only updates whose camera was read, one after the other; a jump or a snap turn begins anew
        const ULONGLONG dt = now - g_stepMs;
        if (!camOk || !(hitcam::Len(off) < hitcam::kTeleportM) || fm >= hitcam::kTeleportM || em >= hitcam::kTeleportM || std::fabs(yd) > hitcam::kSnapDeg || dt > 250) { g_split.Break(); }
        else {
            g_split.Step(hitcam::ToBody(off, cby, sby), static_cast<float>(dt), fm, em);
            if (g_split.Ms() >= hitcam::kPieceMs) { SplitTake(); }
        }
    } else { g_split.Break(); }
    g_stepMs = now;
    g_last = { true, e, f, h, cby, sby, camOk && hitcam::Len(off) < hitcam::kTeleportM, off };
    if (g_in && g_off && now - g_off >= hitcam::kSettleMs) {
        SplitLine();
        g_in = false;
        if (g_lines < 400) {
            ++g_lines;
            const float cs = g_calmFrom ? static_cast<float>(g_from - g_calmFrom) / 1000.0f : 0.0f;
            LOG("[HITCAM] reaction %ld for %llu ms (+%llu settling), %u updates: the FEET were moved %.0f mm (largest %.0f in one update) | the EYE moved %.0f mm "
                "against the body beyond the real head (largest %.0f in one update) | the BODY YAW turned %.1f deg (largest %.1f in one update; a stick turn counts too) || "
                "the DRAWN CAMERA off the tracked eye: moved %.0f mm (largest %.0f in one update, %u updates read), at most %.0f mm off || "
                "the %.1f s before, no reaction (%u updates): feet largest %.0f, eye largest %.0f mm, yaw largest %.1f deg, the drawn camera largest %.0f mm in one update, at most %.0f mm off",
                g_type, g_off - g_from, hitcam::kSettleMs, g_hit.n, g_hit.feetM * 1000.0f, g_hit.feetMax * 1000.0f, g_hit.eyeM * 1000.0f, g_hit.eyeMax * 1000.0f,
                g_hit.yaw, g_hit.yawMax, g_hit.camM * 1000.0f, g_hit.camMax * 1000.0f, g_hit.nCam, g_hit.offMax * 1000.0f, cs, g_calm.n, g_calm.feetMax * 1000.0f,
                g_calm.eyeMax * 1000.0f, g_calm.yawMax, g_calm.camMax * 1000.0f, g_calm.offMax * 1000.0f);
        }
        g_calm = Sum{};
        g_calmFrom = now;
    }
    if (!g_in && (!g_calmFrom || now - g_calmFrom > 5000)) { g_calm = Sum{}; g_calmFrom = now; }   // the calm window: the last 5 s at most
}
}  // namespace hit

void PlayerBodyTick(uintptr_t player)
{
    COSTP("player body");
    hit::Tick(player);
    if (!PlayerBodySolid || !player || !Follow(player)) { g_now = PlayerBodyNow{}; return; }
    Loose(player, GetTickCount64());
}

}  // namespace dlvr
