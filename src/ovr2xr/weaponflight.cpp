// weaponflight.cpp - F2 (weaponflight.h).
#include "weaponflight.h"
#include "weaponflight_logic.h"
#include "weaponbody_logic.h"
#include "weaponcut_logic.h"
#include "tip_logic.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "boneblend.h"       // ItemMeshName
#include "impact.h"          // ImpactNoteTouch
#include "lidhand.h"         // LidObjWorld, LidObjSetVel
#include "lodge_logic.h"     // ThrownN
#include "physattach.h"      // PhysTipRows
#include "physbody.h"        // BodySkinRead
#include "physdmg.h"
#include "propindex.h"
#include "pushgrab.h"
#include "stabstick.h"       // StabStickAttach, StabStickHolds
#include "twohand_logic.h"   // NormMesh
#include "throwable.h"       // ThrowableCharge, ThrowableGoOffIn
#include "weaponbody.h"
#include "xray.h"
#include "xray_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

using wflight::Dot; using wflight::Len;

constexpr int kPts = 96;
struct Flight {
    void* obj = nullptr;
    int   id = -1, by = 0, aimed = -1;
    bool  gameHits = false, built = false, haveH = false;
    wflight::Life life;
    char  mesh[64] = {};
    const physdmg::Profile* prof = nullptr;
    const tip::TipRow* tips = nullptr;
    int   nTips = 0;
    float kg = 0.0f, reach = 0.0f, mid[3] = {}, top = 0.0f;
    float p[kPts][3], r[kPts];       // the shape as balls, in its frame
    int   np = 0;
    float H[12] = {};
    LONGLONG qpc = 0;
    int   hit[6] = {}, nHit = 0;     // whom this flight has hit
    char  said[200] = {};
    void* ai = nullptr;              // F3: the enemy a live charge stays with
    int   aiId = -1, elem = -1;
    float local[3] = {}, held[3] = {};
    ULONGLONG since = 0;
    bool  soon = false, again = false;
};
Flight g_f[12];
unsigned g_lines = 0;
bool Line() { return g_lines < 400 ? (++g_lines, true) : false; }
const char* ByName(int by) { return by == xray::kKicked ? "KICKED" : "THROWN"; }

double Seconds(LONGLONG q) { static const double f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return 1.0 / static_cast<double>(x.QuadPart); }(); return static_cast<double>(q) * f; }
LONGLONG Qpc() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }

void EndFlight(Flight& f, const char* how)
{
    if (Line()) {
        LOG("[FLIGHT] %s %s (%.2f kg) up to %.1f m/s, %s%s: %s%s", ByName(f.by), f.mesh[0] ? f.mesh : "an item", f.kg, f.top,
            f.aimed > 0 ? "aimed" : f.aimed == 0 ? "not aimed" : "its aim is in its own line", f.gameHits ? ", the game's own throw" : "", f.said[0] ? f.said : "hit nobody, ", how);
    }
    f = Flight{};
}

// F3: a live charge on an enemy. False = it has gone off, or let go.
bool ClingTick(Flight& f, ULONGLONG now)
{
    bodymap::Mtx34 m;
    float W[12];
    const ULONGLONG held = now - f.since;
    if (f.soon && !f.again && held > wflight::kGoOffLateMs) { f.again = true; ThrowableGoOffIn(f.obj, 0.0f); }
    if (ThrowableCharge(f.obj) <= 0) { EndFlight(f, "it went off"); return false; }
    if (held > wflight::kClingMaxMs) { EndFlight(f, "*** it did not go off ***"); return false; }
    if (!BodyGrabObjectAlive(f.ai, f.aiId) || !BodyBoneMatrix(f.ai, f.elem, &m) || !LidObjWorld(f.obj, W)) { return true; }
    float want[3], v[3];
    wflight::At(m.m, f.local, want);
    const float at[3] = { W[3], W[7], W[11] };
    const LONGLONG q = Qpc();
    wflight::ClingVel(at, f.held, want, static_cast<float>(Seconds(q - f.qpc)), v);
    f.qpc = q;
    for (int k = 0; k < 3; ++k) { f.held[k] = want[k]; }
    LidObjSetVel(f.obj, v);
    return true;
}

// Its shape, weight and points, once its model is there.
bool Shape(Flight& f, const float H[12])
{
    char raw[96] = {}, nm[96] = {};
    PropHit ph;
    const bool known = PropIndexGet(f.obj, &ph);
    if (!ItemMeshName(reinterpret_cast<uintptr_t>(f.obj), raw, sizeof(raw)) && known && ph.mesh) { strncpy_s(raw, ph.mesh, _TRUNCATE); }
    if (!twohand::NormMesh(raw, nm, sizeof(nm))) { strncpy_s(nm, raw, _TRUNCATE); }
    wbody::Cap cap[wbody::kMaxCaps];
    const int nc = WeaponShapeOf(f.obj, nm, H, cap);
    if (nc <= 0) { return false; }
    strncpy_s(f.mesh, nm, _TRUNCATE);
    for (int i = 0; i < nc && f.np < kPts; ++i) {
        const float d[3] = { cap[i].b[0] - cap[i].a[0], cap[i].b[1] - cap[i].a[1], cap[i].b[2] - cap[i].a[2] };
        int n = 1 + static_cast<int>(std::ceil(Len(d) / std::fmax(0.05f, 1.5f * cap[i].r)));
        if (n > 12) { n = 12; }
        for (int k = 0; k < n && f.np < kPts; ++k) {
            const float t = n > 1 ? static_cast<float>(k) / (n - 1) : 0.5f;
            for (int c = 0; c < 3; ++c) { f.p[f.np][c] = cap[i].a[c] + d[c] * t; }
            f.r[f.np++] = cap[i].r;
            f.reach = std::fmax(f.reach, Len(f.p[f.np - 1]) + cap[i].r);
        }
    }
    f.prof = PhysDmgProfileOfMesh(nm);
    f.nTips = PhysTipRows(nm, &f.tips);
    f.kg = PhysDmgMassOfMesh(nm);
    if (!(f.kg > 0.05f)) { f.kg = known && ph.mass > 0.05f && ph.mass < 60.0f ? ph.mass : 0.6f; }
    if (f.prof) {
        for (int k = 0; k < 3; ++k) { f.mid[k] = f.prof->shaft[k] * f.prof->comS; }
    } else {
        for (int i = 0; i < f.np; ++i) { for (int k = 0; k < 3; ++k) { f.mid[k] += f.p[i][k] / f.np; } }
    }
    return f.built = true;
}

struct Touch { bool on = false; float t = 0.0f, signedM = 0.0f, p[3] = {}, at[3] = {}, n[3] = {}; int bone = -1; const tip::TipRow* tip = nullptr; wcut::Enter_ in{}; };

// Where it first meets this body on its way from A to B, with what of it, and whether a point or a bit of it goes in there.
Touch Meets(const Flight& f, const BodySkin& k, const float A[12], const float B[12], float dt, const float vel[3])
{
    Touch best;
    const int n = wflight::Steps(A, B, f.reach);
    for (int s = 1; s <= n; ++s) {
        const float t = static_cast<float>(s) / n;
        float H[12];
        wflight::Mix(A, B, t, H);
        for (int i = 0; i < f.nTips; ++i) {
            float w[3], ax[3], v[3];
            tip::TipToWorld(H, f.tips[i], w, ax);
            bodyattach::SkinHit h{};
            if (!bodyattach::SkinPick(k.bone, k.nBones, w, &h) || h.bone < 0 || h.signedM > tip::kTouchM) { continue; }
            wflight::PointVel(A, B, dt, f.mid, vel, f.tips[i].p, v);
            const float d[3] = { f.tips[i].p[0] - f.mid[0], f.tips[i].p[1] - f.mid[1], f.tips[i].p[2] - f.mid[2] };
            // a head is off the middle of its shaft, and turns with the blow; a thrust runs down the weapon's own line: all of it is behind it
            const float kg = f.prof && f.tips[i].kind == 1 ? wflight::FreeKg(f.kg, wflight::ComInertia(*f.prof), Len(d)) : f.kg;
            const wcut::Enter_ e = wcut::Enter(f.tips[i], v, ax, kg, WeaponEdgeAt(f.prof, f.tips[i].p));
            if (!e.on || (best.tip && best.in.depth >= e.depth)) { continue; }
            best.on = true;
            best.t = t;
            best.tip = &f.tips[i];
            best.in = e;
            best.bone = h.bone;
            best.signedM = h.signedM;
            for (int c = 0; c < 3; ++c) { best.p[c] = f.tips[i].p[c]; best.at[c] = h.world[c]; best.n[c] = h.worldN[c]; }
        }
        if (best.tip) { return best; }
        for (int i = 0; i < f.np; ++i) {
            float w[3];
            wflight::At(H, f.p[i], w);
            bodyattach::SkinHit h{};
            if (!bodyattach::SkinPick(k.bone, k.nBones, w, &h) || h.bone < 0 || h.signedM > f.r[i] || (best.on && h.signedM - f.r[i] >= best.signedM)) { continue; }
            best.on = true;
            best.t = t;
            best.bone = h.bone;
            best.signedM = h.signedM - f.r[i];
            for (int c = 0; c < 3; ++c) { best.p[c] = f.p[i][c]; best.at[c] = h.world[c]; best.n[c] = h.worldN[c]; }
        }
        if (best.on) { return best; }
    }
    return best;
}

// One enemy, one hit. True = the flight is over (it sits in the body).
bool Land(Flight& f, uintptr_t player, void* ai, int id, const BodySkin& k, const Touch& h, const float A[12], const float B[12], float dt, const float vel[3])
{
    void* const pl = reinterpret_cast<void*>(player);
    float v[3];
    wflight::PointVel(A, B, dt, f.mid, vel, h.p, v);
    const float mps = Len(v), fly = Len(vel);
    const skel::Bone* b = k.arch ? skel::BoneAt(k.arch, h.bone) : nullptr;
    const char* bone = b ? b->name : "?";
    const char* xr = "-";
    if (f.gameHits) {                        // its damage, its stick: the game's
        XrayStrike(ai, pl, h.at, vel, fly, f.by, &xr);
        std::snprintf(f.said, sizeof(f.said), "reached enemy %d's %s at %.1f m/s (the game's hit), x-ray: %s, ", id, bone, fly, xr);
        if (f.nHit < 6) { f.hit[f.nHit++] = id; }
        return false;
    }
    const int charge = ThrowableCharge(f.obj);
    if (charge > 0) {                        // F3: the x-ray, then the blast; the blast does the damage
        XrayStrike(ai, pl, h.at, vel, fly, xray::kBlast, &xr);
        ImpactNoteTouch(ai);
        if (f.nHit < 6) { f.hit[f.nHit++] = id; }
        float W[12], P[12], H[12], a[3], b2[3];
        const bool placed = LidObjWorld(f.obj, W);
        float away = 0.0f;
        if (LidObjWorld(pl, P)) { const float d[3] = { P[3] - h.at[0], P[7] + 0.9f - h.at[1], P[11] - h.at[2] }; away = Len(d); }
        const char* then = "it breaks";
        if (charge != 2 && placed && k.elem[h.bone] >= 0) {
            wflight::Mix(A, B, h.t, H);
            wflight::At(H, f.mid, a);
            wflight::At(B, f.mid, b2);
            const float* M = k.bone[h.bone].m.m;
            float d[3];
            for (int c = 0; c < 3; ++c) { f.held[c] = W[4 * c + 3] + a[c] - b2[c]; d[c] = f.held[c] - M[4 * c + 3]; }
            wflight::Back(M, d, f.local);
            f.ai = ai;
            f.aiId = id;
            f.elem = k.elem[h.bone];
            f.since = GetTickCount64();
            f.qpc = Qpc();
            f.soon = charge == 1 && wflight::Shorten(away) && ThrowableGoOffIn(f.obj, wflight::kGoOffS);
            then = f.soon ? "it stays there and goes off in 0.5 s" : charge == 3 ? "it stays there, its own trigger sets it off"
                 : wflight::Shorten(away) ? "*** its fuse could not be set *** it stays there with its own" : "it stays there with its own fuse (you are too near)";
            const float still[3] = {};
            LidObjSetVel(f.obj, still);
        }
        if (Line()) {
            LOG("[FLIGHT] %s LIVE %s -> enemy %d's %s at %.1f m/s, %.1f m from you | x-ray: %s | %s", ByName(f.by), f.mesh[0] ? f.mesh : "charge", id, bone, fly, away, xr, then);
        }
        std::snprintf(f.said, sizeof(f.said), "touched enemy %d live, ", id);
        return false;
    }
    const physdmg::StrikeCfg cfg = PhysDmgCfg();
    physdmg::Strike st;
    const char* kind = "";
    if (h.tip) {
        st.speed = st.into = h.in.mps;
        st.align = h.in.cosA;
        physdmg::Rescore(st, h.in.chop && h.tip->edge ? physdmg::kEdge : physdmg::kPoint, f.kg, cfg);
        kind = h.in.chop ? "CHOP" : "PIERCE";
    } else {
        wcut::In in{};
        float H[12];
        wflight::Mix(A, B, h.t, H);
        in.prof = f.prof;
        in.kg = f.kg;
        in.r = 0.08f;
        for (int c = 0; c < 3; ++c) { in.p[c] = h.p[c]; }
        wflight::Back(H, v, in.v);
        wflight::Back(H, h.n, in.n);
        const wcut::Out o = wcut::Judge(in, cfg);
        if (o.kind == wcut::Kind::Touch) { return false; }   // along it, not into it: it may still hit
        st = o.st;
        const float d[3] = { h.p[0] - f.mid[0], h.p[1] - f.mid[1], h.p[2] - f.mid[2] };
        physdmg::Rescore(st, st.type, f.prof ? wflight::FreeKg(f.kg, wflight::ComInertia(*f.prof), Len(d)) : f.kg, cfg);
        kind = wcut::KindName(o.kind);
    }
    if (f.nHit < 6) { f.hit[f.nHit++] = id; }
    float origin[3], took = -1.0f;
    for (int c = 0; c < 3; ++c) { origin[c] = h.at[c] - vel[c] / std::fmax(fly, 0.1f) * 10.0f; }
    const char* how = "-";
    const float damage = PhysDmgFlightHit(player, ai, st, origin, &took, &how);
    XrayStrike(ai, pl, h.at, vel, fly, f.by, &xr);
    ImpactNoteTouch(ai);
    bool stuck = false;
    float depth = 0.0f, holds = 0.0f;
    if (h.tip) {                             // put where it met the skin, as deep as its energy drives it
        float W[12], ax[3], tipNow[3], tipThen[3], axNow[3], H[12];
        wflight::Mix(A, B, h.t, H);
        tip::TipToWorld(H, *h.tip, tipThen, ax);
        tip::TipToWorld(B, *h.tip, tipNow, axNow);
        depth = h.in.depth;
        if (LidObjWorld(f.obj, W)) {
            StabPick pick;
            float in[3];
            for (int c = 0; c < 3; ++c) { in[c] = tipThen[c] + ax[c] * (depth + h.signedM); W[4 * c + 3] += in[c] - tipNow[c]; pick.outW[c] = -ax[c]; }
            pick.body = ai;
            pick.elem = k.elem[h.bone];
            pick.boneD = 0.0f;
            pick.hitD = -depth;
            pick.depthM = depth;
            bool hard = false;               // any head or hook on it, as stabstick.cpp asks when it is taken hold of
            for (int i = 0; i < f.nTips; ++i) { hard = hard || f.tips[i].kind != 0; }
            pick.pullN = holds = lodge::ThrownN(depth, h.tip->kind != 0, hard);
            strncpy_s(pick.bone, bone, _TRUNCATE);
            strncpy_s(pick.mesh, f.mesh, _TRUNCATE);
            BodyGrabBodyId(ai, &pick.bodyId);
            stuck = pick.elem >= 0 && StabStickAttach(pick, f.obj, W);
        }
    }
    const char* sw = "no";
    if ((stuck || fly * f.kg >= 6.0f) && BodyGrabAiDead(ai) == 0) { PushGrabStagger(ai, pl, origin, &sw); }
    if (!stuck) {
        float off[3];
        wflight::BounceOff(vel, h.n, off);
        LidObjSetVel(f.obj, off);
    }
    char end[64] = "came off it";
    if (stuck) { std::snprintf(end, sizeof(end), "STUCK in it, %.0f cm deep, holds with %.0f N", depth * 100.0f, holds); }
    if (Line()) {
        LOG("[FLIGHT] %s %s -> enemy %d's %s at %.1f m/s (that part of it %.1f): %s, %.2f kg behind it, %.0f J -> %.1f damage (%s), took %.1f%s | x-ray: %s | stagger: %s | %s", ByName(f.by),
            f.mesh[0] ? f.mesh : "an item", id, bone, fly, mps, kind, st.mEff, st.energy, damage, how, took, BodyGrabAiDead(ai) ? ", KILLED" : "", xr, sw, end);
    }
    std::snprintf(f.said, sizeof(f.said), "hit %d enem%s, %.1f m/s at the last, ", f.nHit, f.nHit == 1 ? "y" : "ies", fly);
    return stuck;
}

// The enemies on its way from A to B. True = the flight is over.
bool Sweep(Flight& f, uintptr_t player, const float A[12], const float B[12], float dt, const float vel[3])
{
    float a[3], b[3], c[3];
    wflight::At(A, f.mid, a);
    wflight::At(B, f.mid, b);
    const float way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    for (int k = 0; k < 3; ++k) { c[k] = 0.5f * (a[k] + b[k]); }
    void* ais[8];
    const int n = BodyGrabAisNear(c, 1.4f + f.reach + 0.5f * Len(way), ais, 8);
    static BodySkin s_k;                     // game thread
    for (int i = 0; i < n; ++i) {
        int id = -1;
        if (!ais[i] || reinterpret_cast<uintptr_t>(ais[i]) == player || !BodyGrabObjectId(ais[i], &id) || BodyGrabAiDead(ais[i]) != 0) { continue; }
        bool had = false;
        for (int k = 0; k < f.nHit; ++k) { had = had || f.hit[k] == id; }
        if (had || !PushGrabIsEnemy(ais[i], reinterpret_cast<void*>(player)) || !BodySkinRead(ais[i], id, &s_k) || s_k.nBones <= 0) { continue; }
        const Touch h = Meets(f, s_k, A, B, dt, vel);
        if (h.on && Land(f, player, ais[i], id, s_k, h, A, B, dt, vel)) { return true; }
        if (f.ai) { return false; }          // a live charge stays with the first it touches
    }
    return false;
}

}  // namespace

bool WeaponFlightNote(void* obj, int by, bool gameHits, int aimed)
{
    int id = -1;
    if (!WeaponFlight || !obj || !BodyGrabObjectId(obj, &id)) { return false; }
    Flight* s = &g_f[0];
    for (Flight& f : g_f) { if (f.obj == obj && f.id == id) { s = &f; break; } if (!f.obj) { if (s->obj) { s = &f; } } else if (s->obj && f.life.at < s->life.at) { s = &f; } }
    if (s->obj && (s->obj != obj || s->nHit)) { EndFlight(*s, s->obj == obj ? "then sent off again" : "more than 12 in the air: no longer followed"); }
    *s = Flight{};
    s->obj = obj;
    s->id = id;
    s->by = by;
    s->gameHits = gameHits;
    s->aimed = aimed;
    s->life.at = GetTickCount64();
    return true;
}

void WeaponFlightTick(uintptr_t player)
{
    const ULONGLONG now = GetTickCount64();
    for (Flight& f : g_f) {
        if (!f.obj) { continue; }
        if (!player || !BodyGrabObjectAlive(f.obj, f.id)) {
            EndFlight(f, "it is gone (taken, or used up)");
            continue;
        }
        if (f.ai) { ClingTick(f, now); continue; }
        if (StabStickHolds(f.obj)) { EndFlight(f, "stuck"); continue; }
        float p[3], v[3], H[12];
        if (!BodyGrabBodyVel(f.obj, 0, p, v) || !WeaponShapeFrame(f.obj, H)) {
            if (now - f.life.at > wflight::kGraceMs) { EndFlight(f, "its body is at rest"); }
            continue;
        }
        const float mps = Len(v);
        f.top = std::fmax(f.top, mps);
        if (!f.built && !Shape(f, H) && now - f.life.at > wflight::kGraceMs) { EndFlight(f, "*** it has no shape ***"); continue; }
        const LONGLONG q = Qpc();
        const float dt = f.haveH ? static_cast<float>(Seconds(q - f.qpc)) : 0.0f;
        bool over = false;
        if (f.built && f.haveH && mps >= wflight::kHitMps && dt > 1e-4f && dt < 0.1f) {
            float a[3], b[3];
            wflight::At(f.H, f.mid, a);
            wflight::At(H, f.mid, b);
            const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            if (Len(d) < wflight::kJumpMps * dt) {
                // the game's own hit takes it out of the air before we see it there: looked at one update ahead
                float B[12];
                std::memcpy(B, H, sizeof(B));
                const bool ahead = f.gameHits || ThrowableCharge(f.obj) == 2;   // a molotov too: the x-ray before it breaks
                for (int k = 0; k < 3 && ahead; ++k) { B[4 * k + 3] += v[k] * std::fmax(dt, 0.02f); }
                over = Sweep(f, player, f.H, B, dt, v);
            }
        }
        if (over) { EndFlight(f, "stuck"); continue; }
        if (f.ai) { continue; }
        std::memcpy(f.H, H, sizeof(f.H));
        f.qpc = q;
        f.haveH = true;
        const wflight::End e = wflight::LifeStep(f.life, mps, now);
        if (e != wflight::End::No) { EndFlight(f, e == wflight::End::Old ? "4 s are over" : "at rest"); }
    }
}

}  // namespace dlvr
