// physhold.cpp - safe hands and the one hold (physhold.h).
#include "physhold.h"
#include "costp.h"   // PERF-P
#include "cart.h"              // R5

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"          // ObjectAlive / BodyPtr / BodyVel / PushBody / SqueezeOf
#include "heavyprop.h"         // HeavyPropObjXf, HeavyHandForceN, HeavyPropBodyMotion
#include "lidhand.h"           // LidObjWorld
#include "palmlay_logic.h"     // G3
#include "physhold_logic.h"
#include "headwear_logic.h"
#include "playerbody.h"        // H1: where the player's own body stops it
#include "boneblend.h"         // RigGripWorldRead, the drawn hand
#include "controllers.h"       // G3: the wrist itself
#include "physjoint.h"
#include "proppush_logic.h"    // G5: what one hand pushes
#include "physrebar.h"         // PhysTouch
#include "physworld.h"         // PhysWorldRayOwner
#include "propindex.h"
#include "headwear.h"          // N3: what goes over a head
#include "propopen.h"          // G4: what lies in a held container
#include "solids_logic.h"
#if __has_include("../common/buildrva.h")
#include "../common/buildrva.h"
#define DLVR_HOLD_GD_RVA(rva) ::dlvr::buildrva::Gd(rva)
#else
#define DLVR_HOLD_GD_RVA(rva) (rva)
#endif
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using hold::Q;
using heavy::V3;

const char* Side(int h) { return h ? "LEFT" : "RIGHT"; }
V3 ToV(const float a[3]) { return { a[0], a[1], a[2] }; }
void FromV(V3 v, float o[3]) { o[0] = v.x; o[1] = v.y; o[2] = v.z; }
double Clock()   // s; GetTickCount64 moves in 15.6 ms steps - too coarse for a speed between two updates
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}

// ==== G1 ====
struct Held { void* obj = nullptr; int id = -1; int body = -1; };
Held g_held[2], g_last[2];           // in the hand now; what left it last
ULONGLONG g_leftMs[2] = {};
hold::Closing g_closing[2];
bool g_mayStrike[2] = { true, true };

// the props the player does not touch: from the grip until they are let go and clear of the body
struct Safe { void* obj = nullptr; int id = -1; int body = -1; ULONGLONG at = 0; bool said = false; ULONGLONG inMs = 0; };   // inMs = last seen lying in a held container
Safe g_safe[24];
bool Carried(const Safe& s, ULONGLONG now) { return s.inMs && now - s.inMs < 400; }
unsigned g_grabLines = 0, g_jumpLines = 0;

// The toss's way (lidhand.cpp: gamedll +BACA30): the game's own list of objects the PLAYER passes through, each for so many seconds. It is asked as
// well as the physics' own list (PhysTouch): the first is the player's side, the second the pair test of the physics step.
using IgnoreFn = void(__fastcall*)(void* player, void* co, float seconds);
bool IgnoreHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[16] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0, 0, 0, 0, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48 };
    __try {
        for (int i = 0; i < 16; ++i) { if ((i < 5 || i > 8) && p[i] != kHead[i]) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
IgnoreFn PlayerIgnore()
{
    static bool s_tried = false;
    static IgnoreFn s_fn = nullptr;
    if (s_tried) { return s_fn; }
    const uintptr_t gd = reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    if (!gd) { return nullptr; }
    s_tried = true;
    const uintptr_t at = gd + DLVR_HOLD_GD_RVA(0xBACA30);
    if (IgnoreHeadOk(reinterpret_cast<const unsigned char*>(at))) { s_fn = reinterpret_cast<IgnoreFn>(at); }
    LOG("[GRAB] the game's player-ignore list: %s", s_fn ? "found" : "*** NOT found - only the physics' own list is used ***");
    return s_fn;
}
bool CallIgnore(IgnoreFn fn, uintptr_t player, void* obj)
{
    __try { fn(reinterpret_cast<void*>(player), static_cast<char*>(obj) + 24, 1.0f); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The contacts of a body: all, and those whose other side is the player.
using IntFn = int(__fastcall*)(void*);
using AtFn = void*(__fastcall*)(void*, int);
using PtrFn = void*(__fastcall*)(void*);
struct ContactApi { IntFn num; AtFn joint; AtFn side; PtrFn owner; };
bool ReadContacts(const ContactApi& a, void* body, uintptr_t player, int* all, int* withPlayer)
{
    __try {
        const int n = a.num(body);
        *all = n;
        for (int i = 0; i < n && i < 64; ++i) {
            void* j = a.joint(body, i);
            for (int s = 0; j && s < 2; ++s) {
                void* b = a.side(j, s);
                if (b && b != body && a.owner(b) == reinterpret_cast<void*>(player + 24)) { ++*withPlayer; }
            }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Contacts(void* body, uintptr_t player, int* all, int* withPlayer)
{
    static ContactApi a = {};
    *all = *withPlayer = 0;
    if (!a.num) {
        const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
        if (!en) { return false; }
        a.num = reinterpret_cast<IntFn>(GetProcAddress(en, "?GetNumContactJoints@IPhBody@@QEBAHXZ"));
        a.joint = reinterpret_cast<AtFn>(GetProcAddress(en, "?GetContactJoint@IPhBody@@QEBAPEAUIPhJointContact@@H@Z"));
        a.side = reinterpret_cast<AtFn>(GetProcAddress(en, "?GetBody@IPhJoint@@QEBAPEAUIPhBody@@H@Z"));
        a.owner = reinterpret_cast<PtrFn>(GetProcAddress(en, "?GetOwner@IPhBody@@QEBAPEAVIControlObject@@XZ"));
    }
    return body && a.num && a.joint && a.side && a.owner && ReadContacts(a, body, player, all, withPlayer);
}

// The prop's gap to the player's body (m); 99 when it cannot be read.
float BodyGap(uintptr_t player, void* obj, char* mesh, size_t n)
{
    float P[12];
    PropHit p;
    std::snprintf(mesh, n, "?");
    const bool known = PropIndexGet(obj, &p);
    if (known) { std::snprintf(mesh, n, "%s", p.mesh); }
    if (!LidObjWorld(reinterpret_cast<void*>(player), P)) { return 99.0f; }
    if (BodyGrabIsRelict(obj)) {   // H2: the index's box is the whole enemy's - its body, 0.25 m round it
        float c[3], v[3];
        if (!BodyGrabBodyVel(obj, 0, c, v)) { return 99.0f; }
        const float mn[3] = { c[0] - 0.25f, c[1] - 0.25f, c[2] - 0.25f }, mx[3] = { c[0] + 0.25f, c[1] + 0.25f, c[2] + 0.25f };
        return hold::GapToPlayer({ P[3], P[7], P[11] }, mn, mx);
    }
    if (!known) { return 99.0f; }
    return hold::GapToPlayer({ P[3], P[7], P[11] }, p.wmn, p.wmx);
}

void SafeTick(uintptr_t player, ULONGLONG now)
{
    for (int h = 0; h < 2; ++h) {
        if (!PropSafeHands || !g_held[h].obj) { continue; }
        Safe* s = nullptr;
        bool have = false;
        for (Safe& x : g_safe) { if (x.obj == g_held[h].obj && x.id == g_held[h].id) { have = true; } else if (!x.obj && !s) { s = &x; } }
        if (!have && s) { *s = Safe{ g_held[h].obj, g_held[h].id, g_held[h].body, 0, false }; }
    }
    // G4: what lies in a held container moves with the hand too: it must not push the player either
    static ULONGLONG s_look = 0;
    if (PropSafeHands && now - s_look >= 100 && (g_held[0].obj || g_held[1].obj)) {
        s_look = now;
        for (int h = 0; h < 2; ++h) {
            void* in[12];
            const int n = g_held[h].obj && (h == 0 || g_held[1].obj != g_held[0].obj) ? PropOpenContents(g_held[h].obj, in, 12) : 0;
            for (int i = 0; i < n; ++i) {
                int id = -1;
                Safe* s = nullptr;
                Safe* was = nullptr;
                if (!BodyGrabObjectId(in[i], &id)) { continue; }
                for (Safe& x : g_safe) { if (x.obj == in[i] && x.id == id) { was = &x; } else if (!x.obj && !s) { s = &x; } }
                if (!was && s) { *s = Safe{ in[i], id, 0, 0, false }; was = s; }
                if (was) { was->inMs = now; }
            }
        }
    }
    for (Safe& s : g_safe) {
        if (!s.obj) { continue; }
        if (!PhysAlive(s.obj, s.id, physguard::kHoldKept)) { s = Safe{}; continue; }
        const bool held = PropSafeHands && (s.obj == g_held[0].obj || s.obj == g_held[1].obj || Carried(s, now) || HeadWorn(s.obj));
        if (s.at && now - s.at < (held ? 200u : 50u)) { continue; }   // both lists again: the physics' own dies with it, the game's runs out after 1 s
        s.at = now;
        char mesh[64];
        const float gap = BodyGap(player, s.obj, mesh, sizeof(mesh));
        if (!held && gap > hold::kClearM) {
            const int back = PhysTouch(s.obj, reinterpret_cast<void*>(player), true);
            if (g_grabLines < 300) {
                ++g_grabLines;
                LOG("[GRAB] %s %p was let go and is %.2f m clear of the body: it touches the player again%s", mesh, s.obj, gap,
                    back == 1 ? "" : back == 2 ? " (its physics had stopped)" : " *** the physics' list could not be changed ***");
            }
            s = Safe{};
            continue;
        }
        const int phys = PhysTouch(s.obj, reinterpret_cast<void*>(player), false);
        const IgnoreFn fn = PlayerIgnore();
        const bool game = fn && CallIgnore(fn, player, s.obj);
        if (!s.said && g_grabLines < 300) {
            s.said = true;
            ++g_grabLines;
            LOG("[GRAB] %s %p passes through the player while %s: the physics' list %s, the game's list %s", mesh, s.obj, Carried(s, now) ? "it lies in a held container" : "it is held", phys == 1 ? "yes" : "*** NO ***",
                game ? "yes" : "*** NO ***");
        }
    }
}

// [GRAB]: once a second while a prop is held, and every jump of the player's speed.
void GrabLog(uintptr_t player, ULONGLONG now)
{
    static uintptr_t s_player = 0;
    static int s_state = 0;       // 0 nothing, 1 a position, 2 a speed too
    static V3 s_pos, s_vel;
    static double s_at = 0.0;
    static ULONGLONG s_line = 0;
    const double t = Clock();
    if (s_player != player) { s_player = player; s_state = 0; }
    if (s_state && t - s_at < 0.045) { return; }
    float P[12];
    if (!LidObjWorld(reinterpret_cast<void*>(player), P)) { s_state = 0; return; }
    const V3 p = { P[3], P[7], P[11] }, was = s_vel;
    const float dt = static_cast<float>(t - s_at);
    bool jump = false;
    const V3 v = s_state && dt < 0.5f ? heavy::Mul(heavy::Sub(p, s_pos), 1.0f / dt) : V3{};
    if (!s_state || dt >= 0.5f || heavy::Len(v) > 60.0f) {   // the first reading, or the game put the player somewhere else
        s_state = 1;
        s_vel = {};
    } else {
        jump = s_state == 2 && heavy::Len(heavy::Sub(v, was)) > hold::kJumpMps;
        s_vel = v;
        s_state = 2;
    }
    s_pos = p;
    s_at = t;
    const bool holding = g_held[0].obj || g_held[1].obj;
    if (!jump && (!holding || now - s_line < 1000)) { return; }
    if (jump ? g_jumpLines >= 200 : g_grabLines >= 300) { return; }
    ++(jump ? g_jumpLines : g_grabLines);
    if (!jump) { s_line = now; }
    char txt[2][200] = {};
    for (int h = 0; h < 2; ++h) {
        const bool in = g_held[h].obj != nullptr;
        const Held& o = in ? g_held[h] : g_last[h];
        if (!o.obj || (!in && now - g_leftMs[h] > 3000) || !BodyGrabObjectAlive(o.obj, o.id)) { std::snprintf(txt[h], sizeof(txt[h]), "nothing"); continue; }
        char mesh[64];
        const float gap = BodyGap(player, o.obj, mesh, sizeof(mesh));
        int all = 0, mine = 0;
        const bool ok = Contacts(BodyGrabBodyPtr(o.obj, o.body), player, &all, &mine);
        std::snprintf(txt[h], sizeof(txt[h]), "%s%s, %.2f m from the body, %s%d contacts, %d with the player", in ? "" : "just let go of ", mesh, gap, ok ? "" : "(unreadable) ", all,
                      mine);
    }
    if (jump) {
        LOG("[GRAB] *** the player's speed JUMPED %.1f -> %.1f m/s (%.1f %.1f %.1f) in %.0f ms *** | RIGHT: %s | LEFT: %s", heavy::Len(was), heavy::Len(v), v.x, v.y, v.z, dt * 1000.0f,
            txt[0], txt[1]);
    } else {
        LOG("[GRAB] player %.1f m/s | RIGHT: %s | LEFT: %s", heavy::Len(v), txt[0], txt[1]);
    }
}

// ==== G2 ====
struct InHand {
    void* obj = nullptr;
    int   id = -1, body = -1, joint = 0;
    char  mesh[64] = {};
    float kg = 0.0f;
    bool  noLift = false;
    V3    local;               // the point, in the body's frame
    V3    objLocal;            // ... and in the object's (what is drawn)
    bool  first = true;        // the first update: the hand's pose now is the pose it took it with
    Q     rel;                 // the body as turned in the hand
    V3    lead;                // the point from the palm when the hold (or its number of hands) began (hold::Reel)
    double leadAt = 0.0;
    V3    palm, target, vel;   // the palm; where its point should be, and how fast that moves
    Q     turn;                // the hand's turn
    bool  lay = false;         // G3: the drawn hand lies on the prop, turned layTo in the body's frame (from layFrom, over kLayS); turn = the controller's
    Q     layFrom, layTo;
    float spread = 0.0f;       // how far the palm is from its place on the prop (two hands closer or wider than their points)
    double began = 0.0;
    uint64_t slip = 0;
    float load = 0.0f;
    hold::Ease ease;           // K2: caught on something
    // for the log: this second's, and the whole hold's
    ULONGLONG lineMs = 0;
    unsigned steps0 = 0;
    float worst = 0.0f, worstAll = 0.0f, spinMax = 0.0f, handMax = 0.0f, tremble = 0.0f, peakN = 0.0f;
    V3    ref;
    bool  refOk = false;
    double off = 0.0;          // when it was last 3 cm away from the hand
};
InHand g_hand[2];
// A prop in one or two hands: one target for all of it.
struct Carry {
    void* obj = nullptr;
    int   body = -1;
    pbody::Solid solid[pbody::kSolidsMax];    // its shape, in the body's frame
    int   ns = 0;
    pbody::Stop stop;          // ... against the player's body
    hold::TwoHands two;
    int   hands = 0;
    Q     asked;
    V3    spin;
    double at = 0.0;           // the last solve
    float dt = 0.0f;
    bool  limb = false;
    bool  calm = false;        // K2: two hands, one turn
    hold::Calm still;
    hold::Follow one;          // PX3: one hand, without its tremble
    V3    mid, midVel;         // the middle of the two places, and how fast it moves
    int   back = 0;            // K3: the joint by which the player's body pushes it
    float backMost = 0.0f;     // this second's, N
    int   backN = 0;
    ULONGLONG backMs = 0;
};
Carry g_carry[2];
constexpr float kLeanN = 1500.0f, kLeanHeavyN = 600.0f;   // the player's body never gives way; what is only pushed is leaned on, not thrown
unsigned g_holdLines = 0;

V3 Through(const float W[12], V3 p)
{
    return { W[0] * p.x + W[1] * p.y + W[2] * p.z + W[3], W[4] * p.x + W[5] * p.y + W[6] * p.z + W[7], W[8] * p.x + W[9] * p.y + W[10] * p.z + W[11] };
}

Carry* CarryOf(void* obj, int body)
{
    for (Carry& c : g_carry) { if (c.obj == obj && c.body == body) { return &c; } }
    return nullptr;
}

// The wrist's turn from the controller. The drawn hand cannot say it while it is laid on the prop: the rig hands back what it was given, and the prop
// would turn with itself. Any fixed turn between the two drops out (Hand::rel and TwoHands compare a hand only with itself).
bool WristTurn(int h, Q* out)
{
    float anchor[3], head[3], cby = 1.0f, sby = 0.0f;
    XrPosef p{};
    if (!GetControllerGripPose(h ? kLeftHand : kRightHand, p) || !RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr)) { return false; }
    const Q q = { p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w };
    const float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(n > 0.9f && n < 1.1f)) { return false; }
    *out = hold::NormQ(hold::MulQ(hold::Exp({ 0.0f, std::atan2(sby, cby), 0.0f }), q));
    return true;
}
constexpr double kLayS = 0.12;
// How the hand will lie on it, worked out once, at the grip. at = the held point, into = the surface's way from the palm (null / 0 = unknown).
void LayBegin(InHand& g, int h, bool limb, const float at[3], const float into[3], const float W[12], const float I[12], Q bq)
{
    float H[12], elbow[3], fore[9], wrist[3], hand[9];
    Q w;
    if (!PropPalmLay || !RigDrawnHolderRead(h, H) || !RigArmAnchorRead(h, elbow, fore, wrist, hand, nullptr) || !WristTurn(h, &w)) { return; }
    const V3 x = { hand[0], hand[3], hand[6] }, z = { hand[2], hand[5], hand[8] }, held = heavy::Sub({ H[3], H[7], H[11] }, ToV(wrist));
    const float side = heavy::Dot(held, z) >= 0.0f ? 1.0f : -1.0f, along = heavy::Dot(held, x) >= 0.0f ? 1.0f : -1.0f;   // the grip point lies in the palm, toward the fingers
    const V3 faces = heavy::Mul(z, side);
    const auto turned = [](const float M[12], V3 v) {
        return heavy::Norm(V3{ M[0] * v.x + M[1] * v.y + M[2] * v.z, M[4] * v.x + M[5] * v.y + M[6] * v.z, M[8] * v.x + M[9] * v.y + M[10] * v.z });
    };
    lay::Lie l;
    l.what = "flat on its surface";
    if (!limb && lay::ZoneAt(g.mesh, Through(I, ToV(at)), turned(I, faces), &l)) {
        l.palm = turned(W, l.palm);
        if (heavy::Len(l.fingers) > 0.5f) { l.fingers = turned(W, l.fingers); }
    } else if (into && heavy::Len(ToV(into)) > 0.5f && heavy::Dot(ToV(into), faces) > 0.0f) {
        l.palm = heavy::Norm(ToV(into));
    } else {
        return;   // held with the back of the hand, or the surface is not known: as the wrist has it
    }
    l.fingers = heavy::Mul(l.fingers, along);
    const Q drawn = hold::FromR(hand), laid = lay::LayHand(drawn, l, side);
    g.lay = true;
    g.layFrom = hold::MulQ(hold::Conj(bq), drawn);
    g.layTo = hold::MulQ(hold::Conj(bq), laid);
    if (g_holdLines < 400) {
        ++g_holdLines;
        LOG("[PROP-HOLD] %s palm lies on %s: %s, turned %.0f deg to it", Side(h), g.mesh, l.what, heavy::Len(hold::Log(hold::MulQ(laid, hold::Conj(drawn)))) * 57.3f);
    }
}

// Where the prop should be now, from every hand that holds it. Once per update: the second hand reads what the first one worked out.
void Solve(Carry& c, const float pos[3], Q bq, double t)
{
    const float dt = static_cast<float>(t - c.at);
    if (c.at > 0.0 && dt < 0.002f) { return; }
    const bool timed = c.at > 0.0 && dt < 0.2f;
    c.at = t;
    c.dt = timed ? dt : 0.0f;
    InHand* g[2];
    int n = 0;
    bool fresh = false;
    for (int h = 0; h < 2; ++h) {
        InHand& x = g_hand[h];
        float p[3], R[9];
        if (x.obj != c.obj || x.body != c.body || !x.joint) { continue; }
        if (RigGripWorldRead(h, p, R, nullptr)) {
            x.palm = ToV(p);
            if (!x.lay) { x.turn = hold::FromR(R); } else if (!WristTurn(h, &x.turn) && x.first) { x.lay = false; x.turn = hold::FromR(R); }
        } else if (x.first) { continue; }
        if (x.first) { x.first = false; fresh = true; }
        g[n++] = &x;
    }
    if (!n) { return; }
    if (n != c.hands || fresh) {   // a hand came or went: everything starts from how the prop is now
        c.hands = n;
        c.two = hold::TwoHands{};
        c.still = hold::Calm{};
        c.one = hold::Follow{};
        for (int i = 0; i < n; ++i) {
            g[i]->rel = hold::MulQ(hold::Conj(g[i]->turn), bq);
            g[i]->lead = heavy::Sub(heavy::Add(ToV(pos), hold::Rot(bq, g[i]->local)), g[i]->palm);
            g[i]->leadAt = t;
        }
        c.asked = bq;
        fresh = true;
    }
    Q ask = hold::MulQ(g[0]->turn, g[0]->rel);
    if (n == 2) {
        const V3 palms[2] = { g[0]->palm, g[1]->palm };
        const Q turns[2] = { g[0]->turn, g[1]->turn };
        if (!c.two.on && hold::TwoHandsBegin(c.two, palms, bq, turns)) { c.asked = bq; }
        if (c.two.on) {
            ask = hold::TwoHandsTurn(c.two, palms, turns);
            if (PropCalmHold) { hold::TwoHandsRebase(c.two, palms, ask, turns); }
        }
    }
    const bool steady = PropCalmHold && n == 1;
    if (steady) { hold::FollowStep(c.one, g[0]->palm, ask, c.dt); ask = c.one.turn; }
    c.calm = PropCalmHold && n == 2 && heavy::Len(heavy::Sub(g[1]->local, g[0]->local)) >= hold::kLineMinM;
    V3 palm[2], local[2];
    for (int i = 0; i < n; ++i) { palm[i] = heavy::Add(steady ? c.one.at : g[i]->palm, heavy::Mul(g[i]->lead, hold::Reel(static_cast<float>(t - g[i]->leadAt)))); local[i] = g[i]->local; }
    if (PropCalmHold && n == 2) {   // what still hands tremble is not asked for
        const V3 mid = heavy::Mul(heavy::Add(palm[0], palm[1]), 0.5f);
        hold::CalmStep(c.still, mid, ask, c.dt);
        const V3 by = heavy::Sub(c.still.mid, mid);
        for (V3& p : palm) { p = heavy::Add(p, by); }
        ask = c.still.turn;
    }
    const V3 want = hold::OnePlace(palm, local, n, ask);
    PlayerBodyNow me = PlayerBodyGet();
    if (me.n > 0 && HeadWearPasses(c.obj)) { me.cap[pbody::kHead] = headwear::Thin(me.cap[pbody::kHead]); }   // N3: its own head goes in, up to the crown
    const V3 at = pbody::StopAt(c.stop, want, ask, c.solid, c.ns, me.cap, me.n, me.chest, me.yaw, GetTickCount64(), timed ? dt : 0.0f, PlayerBackstop);
    const V3 middle = heavy::Add(at, hold::Rot(ask, n == 2 ? heavy::Mul(heavy::Add(local[0], local[1]), 0.5f) : local[0]));
    if (fresh) { c.midVel = {}; } else if (timed) { c.midVel = hold::Smooth(c.midVel, heavy::Mul(heavy::Sub(middle, c.mid), 1.0f / dt), dt); }
    c.mid = middle;
    for (int i = 0; i < n; ++i) {
        const V3 tgt = heavy::Add(at, hold::Rot(ask, local[i]));
        if (fresh) { g[i]->vel = {}; } else if (timed) { g[i]->vel = hold::Smooth(g[i]->vel, heavy::Mul(heavy::Sub(tgt, g[i]->target), 1.0f / dt), dt); }
        g[i]->target = tgt;
        g[i]->spread = heavy::Len(heavy::Sub(heavy::Add(want, hold::Rot(ask, local[i])), g[i]->palm));
    }
    if (fresh) { c.spin = {}; } else if (timed) { c.spin = hold::Smooth(c.spin, heavy::Mul(hold::Log(hold::MulQ(ask, hold::Conj(c.asked))), 1.0f / dt), dt); }
    c.asked = ask;
    // K3: the player's body against the prop itself, wherever the hands have got it to
    if (c.back) {
        hold::Drive d;
        d.on = d.backstop = true;
        d.vel = hold::Asked(me.vel, hold::kStillMps);
        d.forceN = g[0]->noLift ? kLeanHeavyN : kLeanN;
        d.nTouch = PlayerBackstop && me.n > 0 && c.ns > 0 ? pbody::Touches(c.solid, c.ns, { ToV(pos), bq }, me.cap, me.n, d.touch) : 0;
        c.backN = d.nTouch;
        if (!JointDriveSet(c.back, d)) { c.back = 0; }
        float f[3], N = 0.0f;
        if (c.back && JointForce(c.back, f, &N)) { c.backMost = std::fmax(c.backMost, N); }
        const ULONGLONG now = GetTickCount64();
        if (now - c.backMs >= 1000) {
            if (c.backMost > 1.0f && g_holdLines < 400) {
                ++g_holdLines;
                LOG("[PBODY] %s leans on the player: pushed off with up to %.0f N, %d places near the skin now", g[0]->mesh, c.backMost, c.backN);
            }
            c.backMs = now;
            c.backMost = 0.0f;
        }
    }
}

void DropCarry(Carry& c)
{
    if (c.back) { JointDriveSet(c.back, hold::Drive{}); JointEnd(c.back); }
    c = Carry{};
}
void StopPulling(InHand& g)
{
    if (!g.joint) { return; }
    JointDriveSet(g.joint, hold::Drive{});   // at once: the joint itself goes at the next sweep
    JointEnd(g.joint);
    g.joint = 0;
}

}  // namespace

void HoldNote(int h, void* obj, int id, int body)
{
    if (h < 0 || h > 1) { return; }
    if (g_held[h].obj && g_held[h].obj != obj) { g_last[h] = g_held[h]; g_leftMs[h] = GetTickCount64(); }
    g_held[h] = obj ? Held{ obj, id, body } : Held{};
}
bool HoldSpared(const void* obj)
{
    if (HeadWorn(obj)) { return true; }   // N3
    if (!PropSafeHands || !obj) { return false; }
    const ULONGLONG now = GetTickCount64();
    for (int h = 0; h < 2; ++h) { if (g_held[h].obj == obj || (g_last[h].obj == obj && now - g_leftMs[h] < 300)) { return true; } }
    for (const Safe& s : g_safe) { if (s.obj == obj && Carried(s, now)) { return true; } }
    return false;
}
bool HoldTaken(const void* obj)
{
    if (!obj) { return false; }
    const ULONGLONG now = GetTickCount64();
    if (g_held[0].obj == obj || g_held[1].obj == obj || HeadWorn(obj)) { return true; }
    for (const Safe& s : g_safe) { if (s.obj == obj && Carried(s, now)) { return true; } }
    return false;
}
bool HandMayStrike(int h) { return !PropSafeHands || h < 0 || h > 1 || g_mayStrike[h]; }

bool HoldSurfacePoint(uintptr_t player, void* obj, const float palm[3], float reach, float out[3], float* gap, const char** how, float into[3])
{
    V3 way;
    if (into) { into[0] = into[1] = into[2] = 0.0f; }
    *gap = 99.0f;
    *how = "its shape cannot be read";
    const bool limb = BodyGrabIsRelict(obj);
    if (limb || PropHasFit(obj)) {   // H2: its own boxes, one per bone; N2: the boxes that fit what is drawn. No ray: a sleeping bucket's collision is solid
        pbody::Solid s[pbody::kSolidsMax];
        const int n = SolidsOf(obj, pbody::Pose{}, s, pbody::kSolidsMax, how);
        if (n > 0) {
            V3 on;
            *gap = solids::Nearest(s, n, ToV(palm), &on);
            FromV(on, out);
            way = heavy::Sub(on, ToV(palm));
            if (into && heavy::Len(way) > 0.005f) { FromV(heavy::Norm(way), into); }
            return *gap <= reach;
        }
        if (limb) { return false; }
    }
    PropHit p;
    float W[12], I[12];
    if (!PropIndexGet(obj, &p) || !HeavyPropObjXf(obj, W, I)) { return false; }
    // 1. its real collision: rays out of the palm (the axes, the diagonals, and straight at the nearest point of its box), each also back from its
    //    far end - a palm inside a bucket sees its walls from within only that way
    V3 d[16];
    int n = 0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            for (int z = -1; z <= 1; ++z) {
                const int c = (x != 0) + (y != 0) + (z != 0);
                if (c == 1 || c == 3) { d[n++] = heavy::Norm({ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z) }); }
            }
        }
    }
    const float size[3] = { p.lmx[0] - p.lmn[0], p.lmx[1] - p.lmn[1], p.lmx[2] - p.lmn[2] };
    const heavy::Shape shape = heavy::ClassifyShape(size);
    const V3 at = ToV(palm), onBox = Through(W, hold::OnShape(p.lmn, p.lmx, shape, Through(I, at))), to = heavy::Sub(onBox, at);
    if (heavy::Len(to) > 1e-3f) { d[n++] = heavy::Norm(to); }
    float best = 99.0f;
    for (int i = 0; i < n; ++i) {
        float end[3];
        FromV(heavy::Add(at, heavy::Mul(d[i], reach + 0.05f)), end);
        for (int back = 0; back < 2; ++back) {
            float hit[3], nrm[3];
            void* owner = nullptr;
            if (!PhysWorldRayOwner(player, back ? end : palm, back ? palm : end, hit, nrm, &owner) || owner != obj) { continue; }
            const float g = heavy::Len(heavy::Sub(ToV(hit), at));
            if (g < best) {
                best = g;
                std::memcpy(out, hit, sizeof(hit));
                *how = "its collision";
                way = ToV(nrm);
                if (heavy::Dot(way, d[i]) < 0.0f) { way = heavy::Mul(way, -1.0f); }   // away from the palm, whichever side the ray came from
            }
        }
    }
    // 2. no ray saw it: its box or cylinder
    if (best > 90.0f) {
        best = heavy::Len(to);
        FromV(onBox, out);
        way = heavy::Len(to) > 0.005f ? to : V3{};
        *how = shape.kind == heavy::Kind::Round ? "its cylinder, no ray hit it" : "its box, no ray hit it";
    }
    if (into && heavy::Len(way) > 1e-4f) { FromV(heavy::Norm(way), into); }
    *gap = best;
    return best <= reach;
}

void HoldSafetyTick(uintptr_t player)
{
    COSTP("hold (all of it)");
    const ULONGLONG now = GetTickCount64();
    for (int h = 0; h < 2; ++h) {
        g_mayStrike[h] = hold::MayStrike(g_closing[h], BodyGrabSqueezeOf(h ? 0 : 1), now);
        if (g_held[h].obj && !PhysAlive(g_held[h].obj, g_held[h].id, physguard::kHoldKept)) { g_held[h] = Held{}; }
        if (g_last[h].obj && !PhysAlive(g_last[h].obj, g_last[h].id, physguard::kHoldKept)) { g_last[h] = Held{}; }
    }
    if (!player) { HeadWearTick(0); return; }
    PropOpenTick(player);
    SafeTick(player, now);
    HeadWearTick(player);
    GrabLog(player, now);
}

bool HoldByJoint() { return PropHoldJoint && JointDrivesOk(); }

bool HoldBegin(int h, void* obj, int id, int body, const float at[3], const char* mesh, float kg, bool noLift, const float into[3])
{
    if (h < 0 || h > 1 || !HoldByJoint()) { return false; }
    float W[12], I[12], pos[3], q[4];
    const bool limb = BodyGrabIsRelict(obj);   // drawn with its body (its object's own matrix is the whole enemy's)
    if (!limb && !HeavyPropObjXf(obj, W, I)) { return false; }
    InHand& g = g_hand[h];
    StopPulling(g);
    g = InHand{};
    g.joint = JointCreateDrive(obj, body);
    if (!g.joint || !JointBodyPose(obj, body, pos, q)) { StopPulling(g); return false; }
    g.obj = obj;
    g.id = id;
    g.body = body;
    g.kg = kg;
    g.noLift = noLift;
    std::snprintf(g.mesh, sizeof(g.mesh), "%s", mesh ? mesh : "?");
    g.local = hold::Rot(hold::Conj({ q[0], q[1], q[2], q[3] }), heavy::Sub(ToV(at), ToV(pos)));
    if (!limb) { g.objLocal = Through(I, ToV(at)); }
    LayBegin(g, h, limb, at, into, W, I, { q[0], q[1], q[2], q[3] });
    Carry* c = CarryOf(obj, body);
    if (!c) {
        c = CarryOf(nullptr, -1);
        if (!c) { c = &g_carry[0]; }
        DropCarry(*c);
        c->obj = obj;
        c->body = body;
        c->limb = limb;
        c->ns = SolidsOf(obj, { ToV(pos), { q[0], q[1], q[2], q[3] } }, c->solid, pbody::kSolidsMax);
        if (PlayerBackstop && PlayerBodySolid && c->ns > 0) { c->back = JointCreateDrive(obj, body); }
    }
    c->at = 0.0;
    g.began = g.off = Clock();
    g.lineMs = GetTickCount64();
    BodyGrabLogShapes(obj, g.mesh);
    if (!limb) { HeadWearHeld(obj, id, body, kg, g.mesh); }
    if (g_holdLines < 400) {
        ++g_holdLines;
        LOG("[PROP-HOLD] %s hand holds %s %p (%.1f kg) by joint #%d, %.2f m from its body's centre | at most %.0f N and %.0f Nm%s", Side(h), g.mesh, obj, kg, g.joint, heavy::Len(g.local),
            HeavyHandForceN, PropHoldTorqueNm, noLift ? " | PUSH / TIP ONLY" : "");
    }
    return true;
}

void HoldStep(int h, HoldNow* out)
{
    *out = HoldNow{};
    InHand& g = g_hand[h];
    const double t = Clock();
    const ULONGLONG now = GetTickCount64();
    float pos[3], q4[4], W[12], I[12];
    Carry* c = g.obj ? CarryOf(g.obj, g.body) : nullptr;
    if (!c || !g.joint) { out->ended = "no joint"; return; }
    if (!JointAlive(g.joint)) { out->ended = "its physics stopped (the joint went with it)"; return; }
    if (!JointBodyPose(g.obj, g.body, pos, q4) || (!c->limb && !HeavyPropObjXf(g.obj, W, I))) { out->ended = "its body cannot be read"; return; }
    const Q bq = { q4[0], q4[1], q4[2], q4[3] };
    Solve(*c, pos, bq, t);
    if (g.first) { out->ended = "the hand cannot be read"; return; }
    const bool both = c->hands == 2;
    hold::Drive d;
    d.on = true;
    d.local = g.local;
    d.at = g.target;
    d.vel = hold::Asked(g.vel, hold::kStillMps);
    d.turn = c->asked;
    d.spin = hold::Asked(c->spin, hold::kStillRadS);
    d.forceN = std::fmax(10.0f, g.noLift && PropBigPush ? std::fmin(HeavyHandForceN, push::kHandN) : HeavyHandForceN);   // what it only pushes: 300 N a hand
    d.torqueNm = std::fmax(1.0f, PropHoldTorqueNm);
    d.noLift = g.noLift;
    const float handN = d.forceN;
    if (c->calm) {   // K2: both hold their places; ONE of them asks for the turn about the line, with both wrists' strength
        InHand& o = g_hand[1 - h];
        const V3 spin = d.spin;
        d.vel = heavy::Add(hold::Asked(c->midVel, hold::kStillMps), heavy::Cross(spin, heavy::Sub(g.target, c->mid)));
        d.turns = h == 0 ? hold::Turns::About : hold::Turns::None;
        d.axis = heavy::Norm(heavy::Sub(o.local, g.local));
        d.torqueNm *= 2.0f;
        d.forceN = hold::EasedN(g.ease, heavy::Len(heavy::Sub(heavy::Add(ToV(pos), hold::Rot(bq, g.local)), g.target)), g.kg, handN, now, c->dt);
    } else { g.ease = hold::Ease{}; }
    {   // R5: a cart on its wheels: pushed, pulled and steered by the place that is held; its wheels say how it stands
        const float risen = g.target.y - heavy::Add(ToV(pos), hold::Rot(bq, g.local)).y, lift = CartLiftN(g.obj, std::fabs(risen), handN);
        if (lift > 0.0f) { d.upN = lift; d.turns = hold::Turns::None; }
    }
    if (!JointDriveSet(g.joint, d)) { out->ended = "the joint is gone"; return; }
    // ---- what came of it ----
    const V3 point = heavy::Add(ToV(pos), hold::Rot(bq, g.local)), drawnAt = c->limb ? point : Through(W, g.objLocal);
    const float gap = heavy::Len(heavy::Sub(point, g.target));
    if (hold::Slips(g.slip, std::fmax(gap, g.spread), now) || heavy::Len(heavy::Sub(point, g.palm)) > hold::kTornM) {
        out->ended = c->stop.moved > 0.3f ? "it slipped from the hand (the player's own body held it back)" : "it slipped from the hand (too heavy, or caught on something)";
        return;
    }
    FromV(point, out->at);
    // a body at rest is not stepped: any push wakes it (bodygrab raises it to the engine's own wake limit; on a moving body it is nothing)
    if (gap > 0.004f || heavy::Len(g.vel) > hold::kStillMps || heavy::Len(c->spin) > hold::kStillRadS) {
        const float f[3] = { 0.0f, 0.01f * g.kg, 0.0f };
        BodyGrabPushBody(g.obj, g.body, out->at, f);
    }
    float fN[3], N = 0.0f;
    if (JointForce(g.joint, fN, &N)) { g.load = std::fmin(1.0f, N / d.forceN); g.peakN = std::fmax(g.peakN, N); }
    out->load = g.load;
    out->gap = gap;
    FromV(drawnAt, out->pin);
    if (g.lay) {
        out->laid = true;
        hold::ToR(hold::MulQ(bq, lay::Between(g.layFrom, g.layTo, static_cast<float>((t - g.began) / kLayS))), out->rot);
    }
    // ---- the log ----
    float v[3], w[3];
    const float spin = HeavyPropBodyMotion(g.obj, g.body, out->at, v, w) ? heavy::Len(ToV(w)) : 0.0f;
    if (gap > 0.03f) { g.off = t; }
    g.worst = std::fmax(g.worst, gap);
    g.worstAll = std::fmax(g.worstAll, gap);
    g.spinMax = std::fmax(g.spinMax, spin);
    g.handMax = std::fmax(g.handMax, heavy::Len(g.vel));
    if (!g.refOk) { g.refOk = true; g.ref = point; }
    g.tremble = std::fmax(g.tremble, heavy::Len(heavy::Sub(point, g.ref)));
    if (now - g.lineMs >= 1000) {
        const unsigned steps = JointDriveSteps(g.joint);
        if (g_holdLines < 400) {
            ++g_holdLines;
            char still[64] = "", two[64] = "", body[96] = "";
            if (both) { std::snprintf(two, sizeof(two), " (both hands, the palm %.0f mm from its place)", g.spread * 1000.0f); }
            if (c->stop.moved > 0.005f) {
                static const char* const kPart[pbody::kParts] = { "head", "chest", "hips", "right thigh", "left thigh" };
                std::snprintf(body, sizeof(body), " | RESTS AGAINST the player's %s, held %.0f mm off", c->stop.part >= 0 ? kPart[c->stop.part] : "body", c->stop.moved * 1000.0f);
            }
            if (g.handMax < 0.10f) { std::snprintf(still, sizeof(still), " | the hand still: the prop moved %.1f mm", g.tremble * 1000.0f); }
            LOG("[PROP-HOLD] %s %s%s: %.0f mm off (worst %.0f), spin up to %.1f rad/s, pull %.0f N%s, %u solver steps in %.2f s%s%s", Side(h), g.mesh, two, gap * 1000.0f,
                g.worst * 1000.0f, g.spinMax, N, N >= handN ? " = AT ITS LIMIT" : g.ease.u > 0.5f ? " (CAUGHT on something: eased)" : "", steps - g.steps0, (now - g.lineMs) / 1000.0f, still, body);
        }
        g.steps0 = steps;
        g.lineMs = now;
        g.worst = g.spinMax = g.handMax = g.tremble = 0.0f;
        g.refOk = false;
    }
}

void HoldEnd(int h, const char* why)
{
    if (h < 0 || h > 1) { return; }
    InHand& g = g_hand[h];
    if (g.obj && g_holdLines < 400) {
        ++g_holdLines;
        const double t = Clock();
        LOG("[PROP-HOLD] %s let go of %s after %.1f s - %s | never more than %.0f mm off (over 30 mm last %.1f s before the end), peak pull %.0f N", Side(h), g.mesh, t - g.began, why,
            g.worstAll * 1000.0f, t - g.off, g.peakN);
    }
    StopPulling(g);
    g = InHand{};
    for (Carry& c : g_carry) {
        if (c.obj && !(g_hand[0].obj == c.obj && g_hand[0].body == c.body) && !(g_hand[1].obj == c.obj && g_hand[1].body == c.body)) { DropCarry(c); }
    }
}

}  // namespace dlvr
