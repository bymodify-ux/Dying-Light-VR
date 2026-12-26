// Held piercing weapons and props - see propstab.h. The rules are propstab_logic.h (what goes in), arrowpull_logic.h (the pull) and
// lodge_logic.h (the grace, the drift).
// COST: per hand holding a blade: one index query (a grid look-up) per tip and update; near a prop up to two engine rays per tip; lodged,
// one transform read and one grip read.
#include "propstab.h"
#include "costp.h"   // PERF-P

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "arrowpull_logic.h"
#include "bodygrab.h"      // BodyGrabObjectId / ObjectAlive, BodyGrabBodyNear, BodyGrabBodyVel
#include "boneblend.h"     // HeldItemElementWorld, ItemMeshName, RigGripWorldRead, RigDrawnHolderRead
#include "climbing.h"      // ClimbOwnsArms
#include "controllers.h"   // PulseController
#include "fistswap.h"      // FistSwapHeldItem, FistSwapLiveObject
#include "heavyprop.h"     // HeavyPropObjXf, HeavyPropPubCorr
#include "heavyprop_logic.h"
#include "impact.h"        // ImpactNoteTouch
#include "lever_logic.h"
#include "lodge_logic.h"
#include "offhand.h"
#include "physattach.h"    // PhysTipRows
#include "physdmg.h"       // PhysDmgProfileOfMesh, PhysDmgMeshSharp, PhysicalArmKg
#include "physdmg_logic.h" // SurfaceName (W1 probe)
#include "playerbody.h"    // SolidsOf
#include "propopen.h"      // PropHasFit
#include "solids_logic.h"
#include "physworld.h"     // PhysWorldRayOwner, PhysWorldPubWas, PhysWorldHoldingObject
#include "propguard.h"
#include "propguard_logic.h"
#include "propindex.h"
#include "propindex_logic.h"  // propidx::Kind
#include "propphys_logic.h"   // kPF_pierceable
#include "propstab_logic.h"
#include "stabstick.h"     // StabStickLodged, StabStickHolds
#include "tip_logic.h"
#include "twohand.h"
#include "weaponbody.h"    // WeaponBodyGhost
#include "twohand_logic.h" // NormMesh
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

// PropStab, PropStabLeave, PropLever, PropLeverTorqueMax live in physsettings.inc (the layer owns it, the plugin mirrors it)

namespace {

using namespace propstab;

constexpr float kLoseM = 0.60f;        // sideways past this: the hand has left the weapon's reach (lodge_logic's drift)
constexpr unsigned kAskMs = 60;        // a contact is asked this long for enough energy before its verdict is said

void Buzz(int h, float amp, int ms) { PulseController(h ? kLeftHand : kRightHand, amp > 1.0f ? 1.0f : amp, ms); }
float Len(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
const char* Side(int h) { return h ? "LEFT" : "RIGHT"; }

struct Lodged {
    bool on = false;
    bool world = false;        // P3: an empty hand on a weapon that was left in the prop
    void* obj = nullptr;
    int id = -1;
    uintptr_t item = 0;        // the held item: it leaves the hand = the lodge is over
    float entryL[3] = {}, outL[3] = {}, gripL[3] = {}, gripR[9] = {};   // in the prop's frame
    float pullN = 0.0f, snapNm = 0.0f, depthM = 0.0f;
    float prevPin[3] = {}, prevCtl[3] = {};
    ULONGLONG at = 0, prevMs = 0, pulseMs = 0;
    lodge::Tear tear;
    lever::Snap snap;          // P2
    bool hard = false;         // a head or a hook (tip_table's kind): its swing carries on for longer than a thrust
    bool fixed = false;        // anchored / a fixed family: the lever never moves it
    int wake = 0;              // 0 not asked, 1 asked, 2 running, -1 it does not start
    float kg = 0.0f, inertia = 0.1f, peakN = 0.0f, peakNm = 0.0f;
    ULONGLONG logMs = 0, noteMs = 0;
    char mesh[64] = {}, prop[64] = {}, part[32] = {};
};
Lodged g_l[2];
bool g_out[2] = {};            // P3: a resumed hold ended with the weapon coming out (the layer asks once)

// the tips as they were last update, and the contact being asked
struct Track {
    uintptr_t item = 0;
    float p[3][3] = {};
    int n = 0;
    ULONGLONG ms = 0, cool = 0;
    void* obj = nullptr;       // the prop the tip is at
    ULONGLONG since = 0, last = 0;
    bool said = false;
};
Track g_t[2];

SRWLOCK g_pinLock = SRWLOCK_INIT;
bool g_pinOn[2] = {};
float g_pinPos[2][3] = {}, g_pinRot[2][9] = {};
ULONGLONG g_pinMs[2] = {};
void Pin(int h, bool on, const float p[3] = nullptr, const float r[9] = nullptr)
{
    AcquireSRWLockExclusive(&g_pinLock);
    g_pinOn[h] = on;
    if (on) {
        std::memcpy(g_pinPos[h], p, sizeof(g_pinPos[h]));
        std::memcpy(g_pinRot[h], r, sizeof(g_pinRot[h]));
        g_pinMs[h] = GetTickCount64();
    }
    ReleaseSRWLockExclusive(&g_pinLock);
}

void End(int h, const char* why)
{
    Lodged& L = g_l[h];
    if (!L.on) { return; }
    const ULONGLONG now = GetTickCount64();
    LOG("[PROPSTAB] %s %s out of %s after %.1f s - %s", Side(h), L.mesh, L.prop, (now - L.at) / 1000.0f, why);
    if (L.peakN > 0.0f) { LOG("[LEVER] %s on %s ended - %s | at most %.0f N, %.0f Nm", Side(h), L.prop, why, L.peakN, L.peakNm); }
    L = Lodged{};
    Pin(h, false);
    g_t[h] = Track{};
    g_t[h].cool = now + 500;
}

bool TwoHands(int h) { return h == 0 ? TwoHandGripping() : OffHandGripping(); }

// ---- the surface under a tip ----
struct Surface { float p[3], n[3]; float outM; const char* via; float throughM = -1.0f; };   // throughM = how thick it is there, -1 = not said
// The prop's own surface along the tip's axis: the engine's ray from behind the tip; a prop whose physics does not run may have no
// collision of its own - its box (or the cylinder in it) then.
bool SurfaceOf(uintptr_t player, const PropHit& h, const float tip[3], const float ax[3], const float W[12], const float I[12], Surface* s)
{
    float from[3], to[3], nrm[3];
    for (int k = 0; k < 3; ++k) { from[k] = tip[k] - ax[k] * 0.30f; to[k] = tip[k] + ax[k] * 0.05f; }
    if (PropHasFit(h.obj)) {   // N2: the boxes that fit what is drawn, awake or asleep (a sleeping bucket's own collision is solid: a blade would stick in the air)
        pbody::Solid so[pbody::kSolidsMax];
        pbody::V3 at, n;
        const int ns = SolidsOf(h.obj, pbody::Pose{}, so, pbody::kSolidsMax, &s->via);
        if (!solids::Line(so, ns, { from[0], from[1], from[2] }, { to[0], to[1], to[2] }, &at, &n, &s->throughM)) { return false; }
        s->p[0] = at.x; s->p[1] = at.y; s->p[2] = at.z;
        s->n[0] = n.x; s->n[1] = n.y; s->n[2] = n.z;
        s->outM = 0.0f;
        for (int k = 0; k < 3; ++k) { s->outM += (s->p[k] - tip[k]) * ax[k]; }
        return true;
    }
    void* owner = nullptr;
    if (PhysWorldRayOwner(player, from, to, s->p, nrm, &owner)) {
        bool mine = owner == h.obj;
        if (!mine && !owner) {
            mine = true;
            for (int k = 0; k < 3; ++k) { if (s->p[k] < h.wmn[k] - 0.02f || s->p[k] > h.wmx[k] + 0.02f) { mine = false; } }
        }
        if (!mine) { return false; }   // something else is in the way
        const float l = Len(nrm);
        if (!(l > 0.5f)) { return false; }
        s->outM = 0.0f;
        for (int k = 0; k < 3; ++k) { s->n[k] = nrm[k] / l; s->outM += (s->p[k] - tip[k]) * ax[k]; }
        s->via = "a ray";
        return true;
    }
    if (h.kind & propidx::kRunning) { return false; }
    float q[3], sz[3];
    Pt(I, tip, q);
    for (int k = 0; k < 3; ++k) { sz[k] = h.lmx[k] - h.lmn[k]; }
    const heavy::Shape sh = heavy::ClassifyShape(sz);
    heavy::V3 c, n;
    const float d = heavy::LocalContact(h.lmn, h.lmx, sh.kind == heavy::Kind::Round, sh.axis, { q[0], q[1], q[2] }, &c, &n);
    if (d > kTouchM || d < -0.30f) { return false; }
    const float cl[3] = { c.x, c.y, c.z }, nl[3] = { n.x, n.y, n.z };
    Pt(W, cl, s->p);
    if (!Dir(W, nl, s->n)) { return false; }
    s->outM = d;
    s->via = "its box";
    return true;
}

void Weigh(Lodged& L, const PropHit& p)
{
    L.kg = p.mass;
    L.fixed = p.anchored || !p.movable;
    PropPhysInfo ph;
    if (PropIndexPhys(p.obj, &ph)) { L.inertia = std::fmin(ph.inertia[0], std::fmin(ph.inertia[1], ph.inertia[2])); }
}

void Begin(uintptr_t player, int h, const PropHit& p, uintptr_t item, const char* mesh, const float W[12], const float I[12], const Surface& s,
           const float ax[3], const Out& o, const char* part)
{
    float gp[3], gc[9];
    if (!RigGripWorldRead(h, gp, gc, nullptr)) { return; }
    Lodged& L = g_l[h];
    L = Lodged{};
    L.obj = p.obj;
    L.id = p.id;
    L.item = item;
    const float back[3] = { -ax[0], -ax[1], -ax[2] };
    Pt(I, s.p, L.entryL);
    if (!Dir(I, back, L.outL)) { return; }
    // the drawn grip where the tip sits at its depth
    float g[3];
    for (int k = 0; k < 3; ++k) { g[k] = gp[k] + ax[k] * (o.depthM + s.outM); }
    Pt(I, g, L.gripL);
    Rot(I, gc, L.gripR);
    L.pullN = o.pullN;
    L.snapNm = o.snapNm;
    L.depthM = o.depthM;
    L.at = GetTickCount64();
    std::snprintf(L.mesh, sizeof(L.mesh), "%s", mesh);
    std::snprintf(L.prop, sizeof(L.prop), "%s", p.mesh);
    std::snprintf(L.part, sizeof(L.part), "%s", part);
    g_out[h] = false;
    Weigh(L, p);
    L.on = true;
    float r[9];
    Rot(W, L.gripR, r);
    Pin(h, true, g, r);
    Buzz(h, 1.0f, 60);
    (void)player;
}

// ---- W1 PROBE (log only): what a sharp tip meets that is no prop - the level's mesh and its surface id (wood or not?) ----
struct Ran { unsigned sharp = 0, moving = 0, props = 0, level = 0, levelSaid = 0; } g_ran;   // since the last RAN line
ULONGLONG g_levelAsk[2] = {};
propstab::Readings g_readStab, g_readNear;
// W1b: how the ids stand against what the meshes' names say (each mesh once)
struct Tally { unsigned wood = 0, agree = 0, against = 0, other = 0, named = 0, told = 0; } g_tally;   // named = the name says wood and the id does not
void Count(const char* mesh, int surf)
{
    const int says = NameSaysWood(mesh);
    if (LevelRowOf(surf)) { ++g_tally.wood; g_tally.agree += says == 1; g_tally.against += says == 0; } else { ++g_tally.other; g_tally.named += says == 1; }
}
void LevelLook(uintptr_t player, int h, const float tip[3], const float ax[3], float into, In in, const char* weapon, ULONGLONG now)
{
    if (!PropStabLevelProbe || now - g_levelAsk[h] < 100) { return; }   // fourteen short rays: ten times a second at most
    g_levelAsk[h] = now;
    PropLevelHit lh;
    if (!PropIndexLevelAt(player, tip, &lh, 0.12f) || !lh.level || lh.gap > 0.12f) { return; }   // the real tip may be some cm past the surface the drawn one is held at
    ++g_ran.level;
    const char* mesh = lh.simple ? lh.mesh : "";
    if (!g_readStab.New(mesh, lh.surf)) { return; }   // each mesh and material once
    if (g_readNear.New(mesh, lh.surf)) { Count(mesh, lh.surf); }
    ++g_ran.levelSaid;
    const float d[3] = { lh.point[0] - tip[0], lh.point[1] - tip[1], lh.point[2] - tip[2] }, dl = Len(d);
    const float facing = dl > 1e-3f ? (d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2]) / dl : 1.0f;
    // what the rule would do with this stab at the surface: the nearest point's way in stands for its normal
    for (int k = 0; k < 3; ++k) { in.normal[k] = dl > 1e-3f ? -d[k] / dl : -ax[k]; }
    in.outM = 0.0f;
    const LevelOut r = DecideLevel(in, lh.surf, mesh, false);
    char would[120];
    if (r.would) { std::snprintf(would, sizeof(would), "the rule WOULD put it in %.0f mm, pull-out %.0f N (%s)", r.o.depthM * 1000.0f, r.o.pullN, r.why); }
    else { std::snprintf(would, sizeof(would), "the rule would leave it out: %s (%.1f of %.1f J)", r.why, r.o.energyJ, r.o.needJ); }
    LOG("[PROPSTAB] LEVEL: a sharp tip met '%s' material %d (%s) | skin '%s', %s #%d | the %s hand's %s at %.2f m/s along its axis, the surface %.1f cm off, %.0f deg from its axis | %s | log only",
        mesh, lh.surf, physdmg::SurfaceName(lh.surf), lh.simple ? lh.skin : "", lh.simple ? "simple object" : lh.why, lh.id, Side(h), weapon, into, lh.gap * 100.0f,
        std::acos(std::fmax(-1.0f, std::fmin(1.0f, facing))) * 57.2958f, would);
}
// W1b: more readings in one session - what level is near a hand, weapon or none. One hand every 0.5 s, only where it has moved on; each mesh and material once.
void NearLook(uintptr_t player, ULONGLONG now)
{
    static ULONGLONG s_at = 0;
    static int s_h = 0;
    static float s_was[2][3] = {};
    if (!PropStabLevelProbe || now - s_at < 500 || g_readNear.n >= propstab::Readings::kMax) { return; }
    s_at = now;
    const int h = s_h;
    s_h = 1 - s_h;
    float g[3], c[9];
    if (!RigGripWorldRead(h, g, c, nullptr)) { return; }
    const float m[3] = { g[0] - s_was[h][0], g[1] - s_was[h][1], g[2] - s_was[h][2] };
    if (Len(m) < 0.25f) { return; }
    std::memcpy(s_was[h], g, sizeof(g));
    PropLevelHit lh;
    if (!PropIndexLevelAt(player, g, &lh, 0.35f) || !lh.level) { return; }
    const char* mesh = lh.simple ? lh.mesh : "";
    if (!g_readNear.New(mesh, lh.surf)) { return; }
    Count(mesh, lh.surf);
    const int says = NameSaysWood(mesh);
    LOG("[PROPSTAB] MATERIAL %d (%s): '%s' | %s | its name says %s | %.0f cm from the %s hand | reading %d, log only", lh.surf, physdmg::SurfaceName(lh.surf), mesh, lh.simple ? lh.skin : lh.why,
        says == 1 ? "WOOD" : says == 0 ? "something else" : "nothing", lh.gap * 100.0f, Side(h), g_readNear.n);
}
void RanTick(ULONGLONG now)
{
    static ULONGLONG s_at = 0;
    static bool s_ready = false;
    if (!s_ready) {
        s_ready = true;
        s_at = now;
        LOG("[PROPSTAB] READY - prop_stab %s, prop_lever %s, prop_stab_leave %s, prop_stab_level_probe %s: a sharp tip moving in at 0.3 m/s or more is tested against "
            "props within 6 cm%s", PropStab ? "ON" : "OFF", PropLever ? "ON" : "OFF", PropStabLeave ? "ON" : "OFF", PropStabLevelProbe ? "ON" : "OFF",
            PropStabLevelProbe ? ", and the level within 12 cm (its mesh and surface id, logged only)" : "");
        return;
    }
    if (now - s_at < 60000) { return; }
    s_at = now;
    static unsigned s_lines = 0;
    if (g_ran.sharp && s_lines < 120) {
        ++s_lines;
        LOG("[PROPSTAB] RAN the last 60 s: %u updates with a sharp weapon in a hand, %u with a tip moving in, %u props met, %u level hits (%u told)", g_ran.sharp, g_ran.moving,
            g_ran.props, g_ran.level, g_ran.levelSaid);
    }
    if (g_tally.wood + g_tally.other != g_tally.told) {   // only when it grew
        g_tally.told = g_tally.wood + g_tally.other;
        LOG("[PROPSTAB] MATERIALS so far: %u level meshes read with the wood id (the name says wood too: %u, says something else: %u), %u with another id (the name says wood: %u)",
            g_tally.wood, g_tally.agree, g_tally.against, g_tally.other, g_tally.named);
    }
    g_ran = Ran{};
}

// ---- a blade in the hand, not lodged: is a tip going into a prop? ----
void TryTick(uintptr_t player, int h, ULONGLONG now)
{
    Track& t = g_t[h];
    int type = -1;
    const uintptr_t item = FistSwapHeldItem(player, h, &type);
    if (!PropStab || !item || type < 11 || type > 17 || now < t.cool || StabStickLodged(h) || ClimbOwnsArms() || WeaponBodyGhost(h)) { t.n = 0; t.obj = nullptr; return; }
    float H[12];
    uintptr_t model = 0;
    int id = -1;
    const char* why = "?";
    char raw[96] = {}, nm[96] = {};
    if (!HeldItemElementWorld(h, "Holder", H, &model, &id, &why) || !model || !ItemMeshName(model, raw, sizeof(raw)) ||
        !twohand::NormMesh(raw, nm, sizeof(nm))) { t.n = 0; return; }
    // the tips in the world, where the REAL hand puts them (the drawn weapon may be held out of the surface)
    float off[3] = {}, p[3][3], ax[3][3];
    if (!HeavyPropPubCorr(h, off)) { PhysWorldPubWas(h, off); }
    tip::Tip tp[3];
    int kind[3] = {};
    int n = 0;
    const tip::TipRow* rows = nullptr;
    const int nr = PhysTipRows(nm, &rows);
    for (int i = 0; i < nr && n < 3; ++i, ++n) { tip::TipToWorld(H, rows[i], p[n], ax[n]); tp[n] = tip::TipOf(rows[i]); kind[n] = rows[i].kind; }
    if (!n) {   // no tip row: a knife or a sharp blade by its trail end; blunt things never lodge
        float T[12];
        uintptr_t m2 = 0;
        if ((type != 12 && PhysDmgMeshSharp(nm) != 1) || !HeldItemElementWorld(h, "DTrailStart1", T, &m2, &id, &why)) { t.n = 0; return; }
        for (int k = 0; k < 3; ++k) { p[0][k] = T[k * 4 + 3]; ax[0][k] = T[k * 4 + 3] - H[k * 4 + 3]; }
        const float l = Len(ax[0]);
        if (!(l > 0.05f)) { t.n = 0; return; }
        for (float& x : ax[0]) { x /= l; }
        tp[0] = type == 12 ? tip::KnifeTip() : tip::BladeTip();
        n = 1;
    }
    for (int i = 0; i < n; ++i) { for (int k = 0; k < 3; ++k) { p[i][k] -= off[k]; } }
    const float dt = (now - t.ms) / 1000.0f;
    const bool velOk = t.item == item && t.n == n && dt > 0.004f && dt < 0.1f;
    float vel[3][3] = {};
    if (velOk) { for (int i = 0; i < n; ++i) { for (int k = 0; k < 3; ++k) { vel[i][k] = (p[i][k] - t.p[i][k]) / dt; } } }
    if (t.item != item || t.n != n || dt > 0.004f) { t.item = item; t.n = n; t.ms = now; std::memcpy(t.p, p, sizeof(t.p)); }
    if (t.obj && now - t.last > 200) { t.obj = nullptr; }
    if (!velOk) { return; }
    ++g_ran.sharp;
    float kg = 1.0f;
    if (const physdmg::Profile* pf = PhysDmgProfileOfMesh(nm)) { if (pf->mass > 0.05f) { kg = pf->mass; } }
    const bool two = TwoHands(h);
    kg += PhysicalArmKg * (two ? 2.0f : 1.0f);
    for (int i = 0; i < n; ++i) {
        const float into = vel[i][0] * ax[i][0] + vel[i][1] * ax[i][1] + vel[i][2] * ax[i][2];
        if (into < 0.3f) { continue; }
        ++g_ran.moving;
        PropHit hits[6];
        const int nh = PropIndexNear(p[i], 0.06f, propidx::kAnyPhys, hits, 6);
        if (nh <= 0) {   // W1 probe: no prop near this tip - the level?
            In in;
            const float haft[3] = { p[i][0] + off[0] - H[3], p[i][1] + off[1] - H[7], p[i][2] + off[2] - H[11] };
            const float hl = Len(haft);
            in.form = FormOf(tp[i].edge, hl > 0.05f ? (haft[0] * ax[i][0] + haft[1] * ax[i][1] + haft[2] * ax[i][2]) / hl : 1.0f);
            for (int k = 0; k < 3; ++k) { in.vel[k] = vel[i][k]; in.axis[k] = ax[i][k]; }
            in.kg = kg;
            in.widthM = tp[i].widthM;
            in.maxDepthM = tp[i].maxDepthM;
            LevelLook(player, h, p[i], ax[i], into, in, nm, now);
        }
        int tested = 0;
        for (int j = 0; j < nh && tested < 2; ++j) {
            const PropHit& ph = hits[j];
            if (!ph.obj || reinterpret_cast<uintptr_t>(ph.obj) == player || StabStickHolds(ph.obj) || (PhysWorldHoldingObject(ph.obj) && !HeavyPropHoldsObject(ph.obj)) ||
                FistSwapLiveObject(reinterpret_cast<uintptr_t>(ph.obj)) || std::strstr(ph.cls, "Exploding")) { continue; }
            float W[12], I[12];
            Surface s{};
            if (!HeavyPropObjXf(ph.obj, W, I)) { continue; }
            ++tested;
            if (!SurfaceOf(player, ph, p[i], ax[i], W, I, &s)) { continue; }
            PropContactInfo c;
            if (!PropIndexContact(ph.obj, s.p, ax[i], &c)) { continue; }
            In in;
            in.mat = c.part >= 0 ? MatOf(c.material, (c.flags & dlvr::propphys::kPF_pierceable) != 0) : Mat::Solid;
            const float haft[3] = { p[i][0] + off[0] - H[3], p[i][1] + off[1] - H[7], p[i][2] + off[2] - H[11] };
            const float hl = Len(haft);
            in.form = FormOf(tp[i].edge, hl > 0.05f ? (haft[0] * ax[i][0] + haft[1] * ax[i][1] + haft[2] * ax[i][2]) / hl : 1.0f);
            float pv[3] = {}, pc[3];
            if (ph.kind & propidx::kRunning) { BodyGrabBodyVel(ph.obj, 0, pc, pv); }
            for (int k = 0; k < 3; ++k) { in.vel[k] = vel[i][k] - pv[k]; in.axis[k] = ax[i][k]; in.normal[k] = s.n[k]; }
            in.kg = kg;
            in.outM = s.outM;
            in.widthM = tp[i].widthM;
            in.maxDepthM = tp[i].maxDepthM;
            float el[3], dl[3];
            Pt(I, s.p, el);
            in.throughM = s.throughM >= 0.0f ? s.throughM : Dir(I, ax[i], dl) ? Through(ph.lmn, ph.lmx, el, dl) : 0.0f;
            const Out o = Decide(in);
            if (o.v == V::Away) { continue; }
            t.last = now;
            const char* part = c.part >= 0 ? c.partName : "?";
            const char* mat = c.part >= 0 ? c.material : "no family";
            if (t.obj != ph.obj) {
                t.obj = ph.obj; t.since = now; t.said = false;
                ++g_ran.props;
                static unsigned s_met = 0;
                if (s_met++ < 120) {   // W1: proof that a tip met a prop at all
                    LOG("[PROPSTAB] %s hand: a sharp tip met prop '%s' (%s, part %s of %s) at %.2f m/s along its axis%s", Side(h), ph.mesh, ph.cls, part, mat, into,
                        ph.anchored ? " - ANCHORED" : !ph.movable ? " - FIXED" : "");
                }
            }
            if (o.v == V::In) {
                Begin(player, h, ph, item, nm, W, I, s, ax[i], o, part);
                if (!g_l[h].on) { return; }
                g_l[h].hard = kind[i] != 0;
                LOG("[PROPSTAB] %s %s into %s '%s' (%s): %.1f J, needs %.1f -> IN %.0f cm, pull-out %.0f N | %s at %.2f m/s, %.0f deg off its axis, "
                    "%.1f kg behind it%s, the surface by %s, %.0f cm to the far side%s, snaps out at %.0f Nm", Side(h), nm, ph.mesh, part, mat, o.energyJ,
                    o.needJ, o.depthM * 100.0f, o.pullN, FormName(in.form), o.alongMps, o.angleDeg, kg, two ? " (two hands)" : "", s.via,
                    in.throughM * 100.0f, ph.anchored ? " | the prop is ANCHORED: it will not move" : !ph.movable ? " | a FIXED prop" : "", o.snapNm);
                return;
            }
            if (!t.said && now - t.since >= kAskMs) {
                t.said = true;
                LOG("[PROPSTAB] %s %s at %s '%s' (%s): %.1f J, needs %.1f -> %s | %s at %.2f m/s, %.0f deg off its axis, the surface by %s", Side(h), nm,
                    ph.mesh, part, mat, o.energyJ, o.needJ, o.v == V::Solid ? "nothing goes into it" : o.v == V::Glance ? "it slides off" : "it stops there",
                    FormName(in.form), o.alongMps, o.angleDeg, s.via);
            }
            return;
        }
    }
}

// ---- P2: the lever ----
// The prop's physics must run to be moved: a frozen one is started the game's own way (the grip's), an anchored or a fixed one never.
bool LeverReady(Lodged& L, int h, ULONGLONG now)
{
    if (L.fixed || PropAnchored(L.obj)) { L.fixed = true; return false; }
    if (L.wake < 0) { return false; }
    unsigned pend = 0;
    bool running = false;
    if (BodyGrabPhysProbe(L.obj, &pend, &running) != 1) { return false; }
    if (running) { L.wake = 2; return true; }
    if (L.wake == 1) {
        if (now - L.noteMs > 500) {
            L.wake = -1;
            LOG("[LEVER] %s on %s: its physics did not start within 0.5 s - it stays put", Side(h), L.prop);
        }
        return false;
    }
    if (!HeavyUnfix) { L.wake = -1; return false; }
    const char* why = "?";
    PropGuardWrote(L.obj, propguard::kLever);   // test 6 H2: the blade's wake is the player's
    const int r = BodyGrabWakePhysics(L.obj, &why);
    LOG("[LEVER] %s on %s: the blade frees it - %s (%s)", Side(h), L.prop, r == 1 ? "physics started" : r == 0 ? "not yet" : "*** FAULT ***", why);
    if (r < 0 || (r == 0 && !std::strstr(why, "queued"))) { L.wake = -1; return false; }
    L.wake = 1;
    L.noteMs = now;
    PropIndexTouch(L.obj);
    return false;   // its body is there from the next update on
}
// True = the lodge ended (the blade snapped out).
bool LeverTick(Lodged& L, int h, ULONGLONG now, const float W[12], const float pin[3], const float rot[9], const float cp[3], const float cc[9],
               const float relHand[3], bool two)
{
    float entry[3], at[3], com[3], vel[3] = {}, ang[3] = {}, f[3], m = 0.0f;
    Pt(W, L.entryL, entry);
    int bi = -1;
    const bool moves = LeverReady(L, h, now) && BodyGrabBodyNear(L.obj, entry, &bi, com, &m) == 1 && HeavyPropBodyMotion(L.obj, bi, pin, vel, ang);
    lever::Cfg c;
    c.handCapN = HeavyHandForceN;
    c.torqueMaxNm = PropLeverTorqueMax;
    if (moves && m > 0.0f) { L.kg = m; }
    float rel[3], dir[3], eff = L.kg;
    for (int k = 0; k < 3; ++k) { rel[k] = -relHand[k]; dir[k] = cp[k] - pin[k]; }   // the grip point's velocity minus the hand's
    const float gap = Len(dir);
    PropContactInfo ci;
    if (moves && gap > 1e-3f) {
        for (float& x : dir) { x /= gap; }
        if (PropIndexContact(L.obj, pin, dir, &ci) && ci.effMass > 0.0f) { eff = ci.effMass; }
    }
    const lever::Push p = lever::Pull(c, entry, pin, cp, rel, eff, two ? 2 : 1);
    if (!p.ok) { return false; }
    float twist = 0.0f;
    if (moves) {
        for (int k = 0; k < 3; ++k) { at[k] = p.at[k]; f[k] = p.f[k]; }
        BodyGrabPushBody(L.obj, bi, at, f);
        float err[3];
        lever::RotError(rot, cc, err);
        const lever::Couple t = lever::Twist(c, err, ang, L.inertia, two ? 2 : 1);
        if (t.ok) {
            twist = t.nm;
            for (int s = -1; s <= 1; s += 2) {
                for (int k = 0; k < 3; ++k) { at[k] = entry[k] + t.arm[k] * s; f[k] = t.f[k] * s; }
                BodyGrabPushBody(L.obj, bi, at, f);
            }
        }
        PropGuardWrote(L.obj, propguard::kLever);
        HeavyPropNotePlayer(L.obj, L.kg);
        if (now - L.noteMs >= 1000) { L.noteMs = now; ImpactNoteTouch(L.obj); }
    }
    L.peakN = std::fmax(L.peakN, p.pullN);
    L.peakNm = std::fmax(L.peakNm, p.torqueNm);
    if (now - L.logMs >= 1000) {
        L.logMs = now;
        LOG("[LEVER] %s on %s (%.1f kg): pull %.0f N, torque %.0f Nm%s, twist %.0f Nm, prop %.1f rad/s, gap %.0f cm%s%s", Side(h), L.prop, L.kg, p.pullN,
            p.torqueNm, p.capped ? " (AT THE LIMIT)" : "", twist, Len(ang), gap * 100.0f, two ? ", two hands" : "",
            moves ? "" : L.fixed ? " | it does not move: part of the level" : " | its physics does not run");
    }
    if (now - L.at >= lodge::GraceMs(L.hard) && lever::Snapped(L.snap, now, p.wantNm, L.snapNm)) {
        char why[140];
        std::snprintf(why, sizeof(why), "SNAPPED OUT sideways (%.0f Nm, it holds %.0f Nm)", p.wantNm, L.snapNm);
        Buzz(h, 1.0f, 120);
        g_out[h] = L.world;
        End(h, why);
        return true;
    }
    return false;
}

// ---- lodged ----
void HoldTick(uintptr_t player, int h, ULONGLONG now)
{
    Lodged& L = g_l[h];
    int type = -1;
    if (!BodyGrabObjectAlive(L.obj, L.id)) { End(h, "the prop is gone (broken or swapped)"); return; }
    if (!L.world && FistSwapHeldItem(player, h, &type) != L.item) { End(h, "the weapon left the hand"); return; }
    if (!PropStab && !L.world) { End(h, "prop_stab off"); return; }
    if (ClimbOwnsArms()) { End(h, "the climb took the hands"); return; }
    float W[12], I[12], cp[3], cc[9];
    if (!HeavyPropObjXf(L.obj, W, I) || !RigGripWorldRead(h, cp, cc, nullptr)) { End(h, "the prop or the grip is unreadable"); return; }
    float pin[3], rot[9], out[3];
    Pt(W, L.gripL, pin);
    Rot(W, L.gripR, rot);
    if (!Dir(W, L.outL, out)) { End(h, "a bad transform"); return; }
    Pin(h, true, pin, rot);
    const float dt = L.prevMs ? (now - L.prevMs) / 1000.0f : 0.0f;
    float rel[3] = {};
    if (dt > 0.004f && dt < 0.1f) { for (int k = 0; k < 3; ++k) { rel[k] = ((cp[k] - L.prevCtl[k]) - (pin[k] - L.prevPin[k])) / dt; } }
    if (!L.prevMs || dt > 0.004f) { for (int k = 0; k < 3; ++k) { L.prevCtl[k] = cp[k]; L.prevPin[k] = pin[k]; } L.prevMs = now; }
    const bool two = !L.world && TwoHands(h);
    const bool both = two || (L.world && g_l[1 - h].on && g_l[1 - h].world && g_l[1 - h].obj == L.obj);   // both hands on the weapon left in it
    const unsigned long long age = now - L.at;
    const arrowpull::Pull ap = arrowpull::PullCheckN(pin, cp, rel, out, L.pullN, false, both);
    if (ap.out && (L.world || age >= lodge::GraceMs(L.hard))) {
        char why[160];
        std::snprintf(why, sizeof(why), "PULLED OUT by force (%.0f N along the way it went in, it needed %.0f N%s)", ap.forceN, ap.needN, both ? ", two hands" : "");
        Buzz(h, 1.0f, 70);
        g_out[h] = L.world;
        End(h, why);
        return;
    }
    if (PropLever && LeverTick(L, h, now, W, pin, rot, cp, cc, rel, two)) { return; }
    const lodge::Gap gap = lodge::Split(cp, pin, out, ap.needN / arrowpull::kHandNPerM);
    if (lodge::Torn(L.tear, now, age >= lodge::GraceMs(L.hard) ? age : 0, gap.over, kLoseM, false)) {
        char why[120];
        std::snprintf(why, sizeof(why), "the hand went %.2f m past its reach: it came out with the hand", gap.over);
        Buzz(h, 1.0f, 120);
        g_out[h] = L.world;
        End(h, why);
        return;
    }
    if (now - L.pulseMs >= 60 && ap.forceN > 0.0f) {
        L.pulseMs = now;
        const float k = ap.forceN / (ap.needN > 1.0f ? ap.needN : 1.0f);
        Buzz(h, k > 1.0f ? 0.7f : 0.1f + 0.6f * k, 25);
    }
}

}  // namespace

void PropStabTick(uintptr_t player)
{
    COSTP("prop stab");
    if (!player) { return; }
    const ULONGLONG now = GetTickCount64();
    RanTick(now);
    NearLook(player, now);
    for (int h = 0; h < 2; ++h) {
        if (g_l[h].on) { HoldTick(player, h, now); } else { TryTick(player, h, now); }
    }
}
void PropStabReset(const char* why) { for (int h = 0; h < 2; ++h) { End(h, why); } }
bool PropStabLodged(int hand) { return hand >= 0 && hand <= 1 && g_l[hand].on; }
bool PropStabLodgedIn(int hand, const void* obj) { return PropStabLodged(hand) && g_l[hand].obj == obj; }
bool PropStabRecord(int hand, PropLodge* out)
{
    if (!out || !PropStabLeave || !PropStabLodged(hand) || g_l[hand].world || !BodyGrabObjectAlive(g_l[hand].obj, g_l[hand].id)) { return false; }
    const Lodged& L = g_l[hand];
    *out = PropLodge{};
    out->prop = L.obj;
    out->id = L.id;
    std::memcpy(out->entryL, L.entryL, sizeof(out->entryL));
    std::memcpy(out->outL, L.outL, sizeof(out->outL));
    out->pullN = L.pullN;
    out->snapNm = L.snapNm;
    out->depthM = L.depthM;
    std::snprintf(out->mesh, sizeof(out->mesh), "%s", L.prop);
    std::snprintf(out->what, sizeof(out->what), "%s", L.mesh);
    std::snprintf(out->part, sizeof(out->part), "%s", L.part);
    return true;
}
bool PropStabResume(int hand, const PropLodge* rec)
{
    float W[12], I[12], gp[3], gc[9];
    PropHit p;
    // PropIndexGet checks the object is alive; the id that it is still the same one
    if (hand < 0 || hand > 1 || !rec || !rec->prop || g_l[hand].on || !BodyGrabObjectAlive(rec->prop, rec->id) || !PropIndexGet(rec->prop, &p) ||
        !HeavyPropObjXf(rec->prop, W, I) || !RigGripWorldRead(hand, gp, gc, nullptr)) { return false; }
    Lodged& L = g_l[hand];
    L = Lodged{};
    L.world = true;
    L.obj = rec->prop;
    L.id = rec->id;
    std::memcpy(L.entryL, rec->entryL, sizeof(L.entryL));
    std::memcpy(L.outL, rec->outL, sizeof(L.outL));
    Pt(I, gp, L.gripL);
    Rot(I, gc, L.gripR);
    L.pullN = rec->pullN;
    L.snapNm = rec->snapNm;
    L.depthM = rec->depthM;
    L.at = GetTickCount64();
    std::snprintf(L.mesh, sizeof(L.mesh), "%s", rec->what);
    std::snprintf(L.prop, sizeof(L.prop), "%s", rec->mesh);
    std::snprintf(L.part, sizeof(L.part), "%s", rec->part);
    Weigh(L, p);
    L.on = true;
    g_out[hand] = false;
    Pin(hand, true, gp, gc);
    LOG("[PROPSTAB] %s hand took hold of %s in %s '%s' again: pull-out %.0f N, snaps out at %.0f Nm", Side(hand), L.mesh, L.prop, L.part, L.pullN, L.snapNm);
    return true;
}
int PropStabWorldState(int hand)
{
    if (hand < 0 || hand > 1) { return 0; }
    if (g_out[hand]) { g_out[hand] = false; return 2; }
    return g_l[hand].on && g_l[hand].world ? 1 : 0;
}
void PropStabEnd(int hand, const char* why)
{
    if (hand >= 0 && hand <= 1 && g_l[hand].world) { End(hand, why); }
}
bool PropStabHandPin(int side, float pos[3], float rot[9])
{
    if (side < 0 || side > 1) { return false; }
    AcquireSRWLockShared(&g_pinLock);
    const bool ok = g_pinOn[side] && GetTickCount64() - g_pinMs[side] < 150;
    if (ok) { std::memcpy(pos, g_pinPos[side], sizeof(g_pinPos[side])); std::memcpy(rot, g_pinRot[side], sizeof(g_pinRot[side])); }
    ReleaseSRWLockShared(&g_pinLock);
    return ok;
}

}  // namespace dlvr
