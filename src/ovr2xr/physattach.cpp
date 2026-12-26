// physattach.cpp - B2 + S1 (physattach.h): the grab record on the skin, the hand point getter, the tip judge for stabs.
// Proving lines: [ATTACH] grab START / END (the bone, the skin point vs the hitbox, the trail the body kept behind the hand), [TIP] per
// judged stab (the verdict and why). Engine reads only through physbody.h / bodygrab.h; nothing here writes to the game except the
// stab's small damage (pushgrab's impact hit - the same call the impacts use).
#include "physattach.h"
#include "physspike.h"
#include "physlive.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "arrowpull_logic.h"
#include "bodyattach_logic.h"
#include "bodydrag_logic.h"   // B4: the whole-ragdoll drag
#include "bodygrab.h"     // BodyGrabHeldObject / ObjectId / ObjectAlive / RagdollHitboxes
#include "boneblend.h"    // RigGripWorldRead - where the player's hand really is
#include "physbody.h"     // BodySkinRead / BodyBoneMatrix
#include "physdmg.h"      // PhysDmgProfileOfMesh, PhysicalArmKg - the mass behind a blade
#include "physdmg_logic.h"
#include "pushgrab.h"     // PushGrabImpactHit - the stab's little damage
#include "cheats.h"       // CheatsHurtPlayer - S3: a tip hurts the player (the game's own SetHealth)
#include "controllers.h"  // PulseController
#include "fistswap.h"     // FistSwapHandVelocity
#include "lidhand.h"      // LidObjWorld
#include "propindex.h"    // PropIndexNear - the sharp props around a hand
#include "tip_logic.h"
#include "tip_table.inc"   // the per-weapon tip rows (tools/weaponphys/gen_tips.py)
#include "twohand_logic.h"   // twohand::NormMesh
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

// ---- the published hand points (game thread writes, any thread reads: a seqlock per side) ----
struct Pub {
    volatile LONG seq;
    bool ok;
    float pos[3], nrm[3];
    int bone;
};
Pub g_pub[2] = {};
void Publish(int side, bool ok, const float pos[3], const float nrm[3], int bone)
{
    Pub& p = g_pub[side];
    InterlockedIncrement(&p.seq);   // odd: writing
    p.ok = ok;
    if (ok) { for (int k = 0; k < 3; ++k) { p.pos[k] = pos[k]; p.nrm[k] = nrm[k]; } }
    p.bone = bone;
    InterlockedIncrement(&p.seq);   // even: done
}

// ---- the grab record per side (0 right, 1 left) ----
struct Grab {
    bodyattach::Record r;
    void* ai;
    int elem;
    char bone[24];
    const char* file;
    float trailSum;
    int ticks, lost;
    // B4: the ragdoll we drive
    int nBodies, grabBody;
    float mass[bodydrag::kMaxBodies];
    float prevPt[3];
    double prevS;       // PX3: the real clock (GetTickCount64 moves in 15.6 ms steps: at 90 Hz every third update gave no pull at all)
    float lead[3];      // the skin point from the palm when the drive began; it comes into the hand (bodydrag::ComeIn)
    double leadAt;
    bool driving, broken;
    int drives, capped;
    float forceSum, peakN;
};
volatile LONG g_drives[2] = {};   // PhysAttachDrives: this hand's body is driven by B4 (bodygrab's spring stands down)
Grab g_grab[2] = {};
BodySkin g_skin;   // game thread scratch (~5 KB)
unsigned g_lines = 0;
uintptr_t g_player = 0;   // the PlayerDI from physworld's tick (the stab's damage is the player's)
constexpr unsigned kMaxLines = 400;

// the stab records (S1): kept for B3's pull (a pull-out force from the depth) and the log
constexpr int kStabs = 8;
bodyattach::Record g_stab[kStabs] = {};
int g_stabNext = 0;

const char* SideName(int s) { return s ? "LEFT" : "RIGHT"; }

// The hitbox surface under the same point (the probe's comparison, kept on the START line: how far the old pin point would be off).
float HitboxGap(void* ai, const float p[3])
{
    BodyGrabHitbox hb[32];
    const int nh = BodyGrabRagdollHitboxes(ai, hb, 32);
    float best = 9.0f;
    for (int k = 0; k < nh; ++k) {
        if (hb[k].shape != 1) { continue; }   // spheres only - exact without rotating (the hands / torso / head: test 35's fat ones)
        const float d[3] = { p[0] - hb[k].c[0], p[1] - hb[k].c[1], p[2] - hb[k].c[2] };
        const float g = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - hb[k].prm[0];
        if (std::fabs(g) < std::fabs(best)) { best = g; }
    }
    return best;
}

void EndGrab(int side, const char* why)
{
    Grab& g = g_grab[side];
    if (!g.r.live) { return; }
    if (g_lines < kMaxLines) {
        ++g_lines;
        const ULONGLONG now = GetTickCount64();
        char drv[160] = " | B4 drive: off";
        if (g.drives > 0) {
            std::snprintf(drv, sizeof(drv), " | B4 drive (whole %d-body ragdoll): %d updates, mean %.0f N, peak %.0f N, at the strength cap %d%%%s",
                          g.nBodies, g.drives, g.forceSum / g.drives, g.peakN, 100 * g.capped / g.drives, g.broken ? ", BROKE (too far)" : "");
        }
        LOG("[ATTACH] %s grab END (%s): %s %s held %.1f s - the hand to the skin point: mean %.2f m, max %.2f m over %d updates%s%s",
            SideName(side), why, g.file ? g.file : "?", g.bone, (now - g.r.startMs) / 1000.0, g.ticks ? g.trailSum / g.ticks : 0.0f,
            g.r.peakTrailM, g.ticks, g.lost ? " (the bone was unreadable for some)" : "", drv);
    }
    InterlockedExchange(&g_drives[side], 0);
    g = Grab{};
    const float z[3] = { 0, 0, 0 };
    Publish(side, false, z, z, -1);
}

void StartGrab(int side, void* ai, int id, const float palm[3])
{
    Grab& g = g_grab[side];
    g = Grab{};
    if (!BodySkinRead(ai, id, &g_skin) || !g_skin.arch || g_skin.nBones <= 0) {
        if (g_lines < kMaxLines) {
            ++g_lines;
            LOG("[ATTACH] %s grab of %p: its bones are unreadable (%s) - no record, the pin keeps its own point", SideName(side), ai,
                g_skin.arch ? "no bones on the model" : "no archetype fits");
        }
        return;
    }
    bodyattach::SkinHit h{};
    if (!bodyattach::SkinPick(g_skin.bone, g_skin.nBones, palm, &h)) { return; }
    g.r = bodyattach::Make(bodyattach::Purpose::Grab, ai, id, h, 0.0f, GetTickCount64());
    g.ai = ai;
    g.nBodies = g_skin.nBodies < bodydrag::kMaxBodies ? g_skin.nBodies : bodydrag::kMaxBodies;
    for (int i = 0; i < g.nBodies; ++i) { g.mass[i] = g_skin.mass[i]; }
    g.grabBody = g_skin.bodyOfBone[h.bone];
    g.elem = g_skin.elem[h.bone];
    g.file = g_skin.arch->file;
    const skel::Bone* b = skel::BoneAt(g_skin.arch, h.bone);
    std::snprintf(g.bone, sizeof(g.bone), "%s", b ? b->name : "?");
    const float hg = HitboxGap(ai, palm);
    if (g_lines < kMaxLines) {
        ++g_lines;
        LOG("[ATTACH] %s grab START: %s (%s, %s) bone %s (body %d) - the palm %.1f cm %s its skin; the skin point (%.2f %.2f %.2f), "
            "normal (%.2f %.2f %.2f); the nearest hitbox sphere's surface is %.1f cm from the palm%s",
            SideName(side), g.file, g_skin.alive ? "ALIVE" : "dead", g_skin.cls[0] ? g_skin.cls : "?", g.bone, g_skin.bodyOfBone[h.bone],
            std::fabs(h.signedM) * 100.0f, h.signedM >= 0.0f ? "outside" : "inside", h.world[0], h.world[1], h.world[2], h.worldN[0],
            h.worldN[1], h.worldN[2], hg < 8.9f ? hg * 100.0f : -1.0f,
            g_skin.missing > 0 && g_skin.nBodies > 0 ? " - a DISMEMBERED body" : "");
    }
    Publish(side, true, h.world, h.worldN, h.bone);
}

// ---- B4: the whole ragdoll follows the hand (bodydrag_logic.h) - replaces bodygrab's one-body spring while PhysAttachDrives ----
void DriveGrab(int side, Grab& g, const float pt[3], const float palm[3])
{
    static const double s_f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER qc;
    QueryPerformanceCounter(&qc);
    const double now = static_cast<double>(qc.QuadPart) * s_f;
    const float dt = g.prevS > 0.0 ? static_cast<float>(now - g.prevS) : 0.0f;
    float ptVel[3] = { 0, 0, 0 };
    if (dt > 0.004f && dt < 0.1f) { for (int k = 0; k < 3; ++k) { ptVel[k] = (pt[k] - g.prevPt[k]) / dt; } }
    for (int k = 0; k < 3; ++k) { g.prevPt[k] = pt[k]; }
    g.prevS = now;
    if (!PhysBodyDrag || g.broken || g.nBodies <= 0 || dt <= 0.0f) {
        InterlockedExchange(&g_drives[side], (PhysBodyDrag && !g.broken && g.nBodies > 0) ? 1 : 0);
        return;
    }
    bodydrag::Body b[bodydrag::kMaxBodies] = {};
    for (int i = 0; i < g.nBodies; ++i) {
        b[i].m = g.mass[i];
        if (!BodyGrabBodyVel(g.ai, i, b[i].p, b[i].v)) { b[i].m = 0.0f; }   // unreadable: not pushed
    }
    float hv[3] = { 0, 0, 0 };
    FistSwapHandVelocity(side, hv);
    bodydrag::Cfg cfg;
    cfg.maxN = BodyDragMaxN;
    cfg.hz = BodyDragHz;
    if (!g.driving) { for (int k = 0; k < 3; ++k) { g.lead[k] = pt[k] - palm[k]; } g.leadAt = now; }
    const float in = bodydrag::ComeIn(static_cast<float>(now - g.leadAt)), to[3] = { palm[0] + g.lead[0] * in, palm[1] + g.lead[1] * in, palm[2] + g.lead[2] * in };
    bodydrag::Out o = bodydrag::Drive(b, g.nBodies, g.grabBody, pt, ptVel, to, hv, cfg);
    o.errM = bodymap::Dist(pt, palm);   // it breaks by the hand itself, not by what comes into it
    if (o.broken || o.errM > cfg.breakM) {
        g.broken = true;
        InterlockedExchange(&g_drives[side], 0);
        PulseController(side ? kLeftHand : kRightHand, 1.0f, 120);
        if (g_lines < kMaxLines) {
            ++g_lines;
            LOG("[ATTACH] %s B4 drive BROKE: the %s point is %.2f m from the hand (> %.2f m) - too heavy / caught; the drive lets go "
                "(bodygrab's own rules decide the grab)", SideName(side), g.bone, o.errM, cfg.breakM);
        }
        return;
    }
    InterlockedExchange(&g_drives[side], 1);
    for (int i = 0; i < g.nBodies; ++i) {
        if (!(b[i].m > 0.0f)) { continue; }
        const float* at = i == g.grabBody ? pt : b[i].p;
        const float share = bodydrag::ShareOf(dt), f[3] = { o.f[i][0] * share, o.f[i][1] * share, o.f[i][2] * share };
        BodyGrabPushBody(g.ai, i, at, f);
    }
    if (!g.driving) {
        g.driving = true;
        if (g_lines < kMaxLines) {
            ++g_lines;
            LOG("[ATTACH] %s B4 drive ON: %s %d bodies, %.1f kg, the grab on body %d - PD %.1f Hz, strength cap %.0f N (bodygrab's spring "
                "stands down while PhysAttachDrives) | PX3: the skin point %.0f cm from the palm comes in over %.1f s, damped by mass", SideName(side), g.file ? g.file : "?", g.nBodies, o.massKg, g.grabBody, cfg.hz,
                cfg.maxN, bodydrag::Len(g.lead) * 100.0f, bodydrag::kComeInS);
        }
    }
    ++g.drives;
    g.forceSum += o.mag;
    if (o.mag > g.peakN) { g.peakN = o.mag; }
    if (o.capped) { ++g.capped; }
}

// ---- S3: the player's hand driven onto a sharp point (a spiked prop / barrel / plank: physdmg's prop profile, its kPoint features) ----
// A point the palm meets along its axis fast enough HURTS (the game's own SetHealth through cheats.cpp, a strong buzz); slower, it only
// buzzes lightly (a touch). One hurt per hand per second. COST: per update, one prop query per hand (0.35 m) + the profiles (cached).
ULONGLONG g_hurtAt[2] = {}, g_touchAt[2] = {};
unsigned g_hurts = 0;
void PlayerTipTick()
{
    if (!PlayerTipHurt) { return; }
    const ULONGLONG now = GetTickCount64();
    for (int s = 0; s < 2; ++s) {
        if (now - g_hurtAt[s] < 1000) { continue; }
        float palm[3], c[9], v[3];
        if (!RigGripWorldRead(s, palm, c, nullptr) || !FistSwapHandVelocity(s, v)) { continue; }
        PropHit ph[6];
        const int n = PropIndexNear(palm, 0.35f, ~0u, ph, 6);
        for (int i = 0; i < n; ++i) {
            const physdmg::Profile* pf = ph[i].mesh && ph[i].mesh[0] ? PhysDmgPropProfile(ph[i].obj, ph[i].mesh) : nullptr;
            float W[12];
            if (!pf || !LidObjWorld(ph[i].obj, W)) { continue; }
            for (int k = 0; k < pf->n; ++k) {
                const physdmg::Feat& f = pf->f[k];
                if (f.type != physdmg::kPoint) { continue; }
                float p[3], dir[3];
                for (int r = 0; r < 3; ++r) {
                    p[r] = W[r * 4] * f.p[0] + W[r * 4 + 1] * f.p[1] + W[r * 4 + 2] * f.p[2] + W[r * 4 + 3];
                    dir[r] = W[r * 4] * f.n[0] + W[r * 4 + 1] * f.n[1] + W[r * 4 + 2] * f.n[2];
                }
                float du[3];
                if (!arrowpull::Unit(dir, du)) { continue; }   // a point with no direction: not a tip
                const tip::Out o = tip::Decide(tip::SpikeTip(), tip::HandOntoTip(palm, v, p, du));
                if (o.v == tip::Verdict::Pierce) {
                    const float dmg = tip::PlayerDamage(o, PlayerTipDamageScale);
                    float before = -1.0f, after = -1.0f;
                    const char* why = "";
                    const bool ok = CheatsHurtPlayer(dmg, &before, &after, &why);
                    g_hurtAt[s] = now;
                    ++g_hurts;
                    PulseController(s ? kLeftHand : kRightHand, 1.0f, 180);
                    if (g_lines < kMaxLines) {
                        ++g_lines;
                        LOG("[TIP] PLAYER %s hand onto a point of '%s' at %.2f m/s along it (%.0f deg off, %.1f J, the skin needs %.1f J) -> "
                            "HURT %.1f %s (health %.0f -> %.0f) #%u", s ? "LEFT" : "RIGHT", ph[i].mesh, o.alongMps, o.angleDeg, o.energyJ,
                            o.needJ, dmg, ok ? "dealt" : why, before, after, g_hurts);
                    }
                    break;
                }
                if (o.v == tip::Verdict::Stop && now - g_touchAt[s] >= 500) {
                    g_touchAt[s] = now;
                    PulseController(s ? kLeftHand : kRightHand, 0.35f, 30);
                    if (g_lines < kMaxLines) {
                        ++g_lines;
                        LOG("[TIP] PLAYER %s hand touched a point of '%s' at %.2f m/s - too slow to hurt (%.1f J, needs %.1f J): a touch",
                            s ? "LEFT" : "RIGHT", ph[i].mesh, o.alongMps, o.energyJ, o.needJ);
                    }
                }
            }
            if (now - g_hurtAt[s] < 1000) { break; }
        }
    }
}

}  // namespace

bool PhysAttachDrives(int side) { return side >= 0 && side <= 1 && PhysAttach && PhysBodyDrag && g_drives[side] != 0; }

bool PhysAttachHandPoint(int side, float pos[3], float nrm[3], int* bone)
{
    if (!PhysAttach || side < 0 || side > 1 || !pos || !nrm) { return false; }
    const Pub& p = g_pub[side];
    for (int tries = 0; tries < 4; ++tries) {
        const LONG a = p.seq;
        if (a & 1) { continue; }
        MemoryBarrier();
        const bool ok = p.ok;
        float q[3], n[3];
        for (int k = 0; k < 3; ++k) { q[k] = p.pos[k]; n[k] = p.nrm[k]; }
        const int b = p.bone;
        MemoryBarrier();
        if (p.seq != a) { continue; }
        if (!ok) { return false; }
        for (int k = 0; k < 3; ++k) { pos[k] = q[k]; nrm[k] = n[k]; }
        if (bone) { *bone = b; }
        return true;
    }
    return false;
}

void PhysAttachTick(uintptr_t player)
{
    g_player = player;
    PlayerTipTick();   // S3
    {   // S4 groundwork (physspike.cpp)
        float W[12];
        if (player && LidObjWorld(reinterpret_cast<void*>(player), W)) {
            const float c[3] = { W[3], W[7], W[11] };
            SpikeTick(player, c);
        }
    }
    LiveProbeTick(player);   // B5a (physlive.cpp)
    if (!PhysAttach) {
        for (int s = 0; s < 2; ++s) { EndGrab(s, "physics_attach off"); }
        return;
    }
    for (int s = 0; s < 2; ++s) {
        const int grabHand = s == 0 ? 1 : 0;   // bodygrab's hands: 0 LEFT, 1 RIGHT
        bool relict = false;
        void* held = BodyGrabHeldObject(grabHand, &relict);
        if (held && relict) { held = nullptr; }   // a severed limb: no archetype (its own bones - later)
        int id = -1;
        if (held && !BodyGrabObjectId(held, &id)) { held = nullptr; }
        Grab& g = g_grab[s];
        switch (bodyattach::StepGrab(g.r, held, id)) {
            case bodyattach::GrabStep::Nothing: break;
            case bodyattach::GrabStep::End: EndGrab(s, "let go"); break;
            case bodyattach::GrabStep::Restart: EndGrab(s, "another body"); [[fallthrough]];   // start the new one
            case bodyattach::GrabStep::Start: {
                float palm[3], c[9];
                if (RigGripWorldRead(s, palm, c, nullptr)) { StartGrab(s, held, id, palm); }
                break;
            }
            case bodyattach::GrabStep::Keep: {
                if (!BodyGrabObjectAlive(g.ai, g.r.id)) { EndGrab(s, "the body is gone"); break; }
                bodymap::Mtx34 m;
                if (!BodyBoneMatrix(g.ai, g.elem, &m)) {
                    ++g.lost;
                    const float z[3] = { 0, 0, 0 };
                    Publish(s, false, z, z, -1);
                    break;
                }
                float w[3], n[3];
                bodyattach::WorldOf(g.r, m, w, n);
                Publish(s, true, w, n, g.r.bone);
                float palm[3], c[9];
                if (RigGripWorldRead(s, palm, c, nullptr)) {
                    const float d = bodymap::Dist(palm, w);
                    g.trailSum += d;
                    ++g.ticks;
                    if (d > g.r.peakTrailM) { g.r.peakTrailM = d; }
                    DriveGrab(s, g, w, palm);
                }
                break;
            }
        }
    }
}

bool PhysArrowShaft(void* obj, void* ai, int parentElem, const float origin[3], int kind, float tip[3], float out[3], float* depthM)
{
    if (!obj || !ai || parentElem < 0 || !origin || !tip || !out || !depthM) { return false; }
    int elem = -1;
    float lp[3], ld[3];
    static const void* s_bad[16] = {};
    static int s_badN = 0;
    auto sayOnce = [&](const char* why) {
        for (const void* b : s_bad) { if (b == obj) { return; } }
        s_bad[s_badN++ % 16] = obj;
        if (g_lines < kMaxLines) {
            ++g_lines;
            LOG("[ARROWPULL] %s %p in body %p element %d: %s - the hand takes it by its origin", kind == 2 ? "bolt" : "arrow", obj, ai,
                parentElem, why);
        }
    };
    if (!BodyArrowRecord(obj, &elem, lp, ld)) { sayOnce("no sane stick record"); return false; }
    if (elem != parentElem) { sayOnce("the record's element is not the one it hangs on"); return false; }
    bodyattach::SkinBone b{};
    if (!BodyElemSkin(ai, elem, &b)) { sayOnce("the bone is unreadable"); return false; }
    // the shot in the world (the frame's 3x3 on the local direction), and the two stick points
    float dw[3], du[3];
    for (int r = 0; r < 3; ++r) { dw[r] = b.m.m[r * 4] * ld[0] + b.m.m[r * 4 + 1] * ld[1] + b.m.m[r * 4 + 2] * ld[2]; }
    if (!arrowpull::Unit(dw, du)) { sayOnce("a zero shot direction"); return false; }
    float hitW[3], cenW[3];
    const bodymap::Box bx = bodymap::BoxFrom(b.mn, b.mx);
    bodymap::ToWorld(b.m, lp, hitW);
    bodymap::ToWorld(b.m, bx.c, cenW);
    const int which = arrowpull::ChooseTip(origin, hitW, cenW, du);
    const float* tw = which ? cenW : hitW;
    const float* tl = which ? bx.c : lp;
    // the depth: back against the shot (local) from the tip to the bone box's skin
    float sc[3], back[3];
    for (int k = 0; k < 3; ++k) {
        sc[k] = std::sqrt(b.m.m[k] * b.m.m[k] + b.m.m[4 + k] * b.m.m[4 + k] + b.m.m[8 + k] * b.m.m[8 + k]);
        back[k] = -ld[k];
    }
    float depth = arrowpull::BoxExitM(tl, back, b.mn, b.mx, sc);
    if (!(depth > 0.005f)) { depth = arrowpull::kDefaultDepthM; }
    for (int k = 0; k < 3; ++k) { tip[k] = tw[k]; out[k] = -du[k]; }
    *depthM = depth;
    static const void* s_said[32] = {};
    static int s_saidN = 0;
    bool said = false;
    for (const void* x : s_said) { said = said || x == obj; }
    if (!said && g_lines < kMaxLines) {
        s_said[s_saidN++ % 32] = obj;
        ++g_lines;
        LOG("[ARROWPULL] SHAFT %s %p in body %p element %d: the tip at the %s (%.2f %.2f %.2f), %.1f cm deep in the bone box, the way out "
            "(%.2f %.2f %.2f); the item's origin %.2f m off that line",
            kind == 2 ? "bolt" : "arrow", obj, ai, elem, which ? "bone's centre (a limb)" : "hit point", tw[0], tw[1], tw[2],
            depth * 100.0f, out[0], out[1], out[2], arrowpull::LineDist(origin, tw, du));
    }
    return true;
}

int PhysTipRows(const char* norm, const tip::TipRow** rows)
{
    unsigned f = 0;
    int n = tip::FindTips(norm, kTipRows, kTipRowsN, &f);
    char whole[64];
    if (n <= 0 && physdmg::WornBase(norm, whole, sizeof(whole))) { n = tip::FindTips(whole, kTipRows, kTipRowsN, &f); }   // HIT4: a worn pick has the new one's point
    *rows = n > 0 ? kTipRows + f : nullptr;
    return n;
}

int PhysTipStab(int hand, void* ai, const float tip[3], const float axis[3], const float vel[3], const char* mesh, int itemType, float* out)
{
    if (out) { for (int k = 0; k < 9; ++k) { out[k] = 0.0f; } out[5] = -1.0f; }
    if (!PhysTipModel || !ai || !tip || !axis || !vel || hand < 0 || hand > 1) { return -1; }
    int id = -1;
    if (!BodyGrabObjectId(ai, &id) || !BodySkinRead(ai, id, &g_skin) || !g_skin.arch || g_skin.nBones <= 0) { return -1; }
    // the mass behind the tip: the weapon's measured mass + the arm
    char nm[96] = {};
    float kg = 1.0f;
    if (mesh && twohand::NormMesh(mesh, nm, sizeof(nm))) {
        const physdmg::Profile* pf = PhysDmgProfileOfMesh(nm);
        if (pf && pf->mass > 0.05f) { kg = pf->mass; }
    }
    kg += PhysicalArmKg;
    // THE TIP (test 36: a pick's point stands ~90 deg off its haft): the weapon's own tip rows (tip_table.inc), placed through its Holder -
    // the one nearest the skin is the one going in. No row / no Holder: the caller's tip (the blade's trail end, along hand -> tip) with
    // a default (a knife a point, else an edge).
    tip::Tip t = itemType == 12 ? tip::KnifeTip() : tip::BladeTip();
    float tp[3] = { tip[0], tip[1], tip[2] }, ax[3] = { axis[0], axis[1], axis[2] };
    const char* src = "no tip row - the trail end";
    int row = -1;
    bodyattach::SkinHit h{};
    bool hOk = false;
    unsigned f = 0;
    const int nt = nm[0] ? tip::FindTips(nm, kTipRows, kTipRowsN, &f) : 0;
    float Hm[12];
    uintptr_t model = 0;
    int iid = -1;
    const char* hwhy = "?";
    if (nt > 0 && HeldItemElementWorld(hand, "Holder", Hm, &model, &iid, &hwhy)) {
        for (int i = 0; i < nt; ++i) {
            float p[3], a[3];
            tip::TipToWorld(Hm, kTipRows[f + i], p, a);
            bodyattach::SkinHit hi{};
            if (!bodyattach::SkinPick(g_skin.bone, g_skin.nBones, p, &hi)) { continue; }
            if (!hOk || hi.signedM < h.signedM) {
                h = hi;
                hOk = true;
                row = static_cast<int>(f) + i;
                for (int k = 0; k < 3; ++k) { tp[k] = p[k]; ax[k] = a[k]; }
            }
        }
        if (hOk) {
            t = tip::TipOf(kTipRows[row]);
            src = "its tip row";
        }
    } else if (nt > 0) {
        src = "a tip row, but the Holder is unreadable - the trail end";
    }
    if (!hOk && !bodyattach::SkinPick(g_skin.bone, g_skin.nBones, tp, &h)) { return -1; }
    tip::In in{};
    for (int k = 0; k < 3; ++k) { in.vel[k] = vel[k]; in.axis[k] = ax[k]; }
    in.massKg = kg;
    in.skinSignedM = h.signedM;
    const tip::Out o = tip::Decide(t, in);
    float dmg = 0.0f;
    const char* sent = "";
    if (o.v == tip::Verdict::Pierce) {
        dmg = tip::StickDamage(o, TipDamageScale);
        if (dmg > 0.0f) {
            const float origin[3] = { tp[0] - ax[0] * 0.5f, tp[1] - ax[1] * 0.5f, tp[2] - ax[2] * 0.5f };
            const char* why = "?";
            if (!g_player) { sent = "no player yet"; }
            else if (!PushGrabImpactHit(ai, reinterpret_cast<void*>(g_player), dmg, origin, &why)) { sent = why; }
        }
        g_stab[g_stabNext] = bodyattach::Make(bodyattach::Purpose::Stab, ai, id, h, o.depthM, GetTickCount64());
        g_stabNext = (g_stabNext + 1) % kStabs;
    }
    const skel::Bone* b = skel::BoneAt(g_skin.arch, h.bone);
    // the layer asks every update while the blade is in the (fat) hitbox: an "away" (the tip not at the skin yet) is said at most 2 / s
    static ULONGLONG s_awayAt[2] = {};
    const ULONGLONG nowMs = GetTickCount64();
    const bool quiet = o.v == tip::Verdict::Away && nowMs - s_awayAt[hand] < 500;
    if (o.v == tip::Verdict::Away && !quiet) { s_awayAt[hand] = nowMs; }
    if (!quiet && g_lines < kMaxLines) {
        ++g_lines;
        LOG("[TIP] %s hand: %s (%s by %s, %.1f kg behind it) into %s %s bone %s, %.1f cm %s the skin: %.2f m/s along the tip, %.0f deg off "
            "its axis, %.1f J (the skin needs %.1f J) -> %s%s",
            hand ? "LEFT" : "RIGHT", nm[0] ? nm : (mesh ? mesh : "?"), t.edge ? "edge" : "point", src, kg, g_skin.arch->file,
            g_skin.alive ? "ALIVE" : "dead", b ? b->name : "?", std::fabs(h.signedM) * 100.0f, h.signedM >= 0.0f ? "outside" : "inside",
            o.alongMps, o.angleDeg, o.energyJ, o.needJ, tip::VerdictName(o.v),
            o.v == tip::Verdict::Pierce ? "" : o.v == tip::Verdict::Stop ? " - too little energy: it stops at the skin"
            : o.v == tip::Verdict::Glance ? " - from the side: it slides off" : " - not at the skin / moving out");
        if (o.v == tip::Verdict::Pierce) {
            ++g_lines;
            LOG("[TIP]   PIERCED %.1f cm deep (max %.0f cm), damage %.1f %s; pull-out force %.0f N (B3)", o.depthM * 100.0f,
                t.maxDepthM * 100.0f, dmg, sent[0] ? sent : "sent", tip::PullOutN(t, o.depthM));
        }
    }
    if (out) {
        out[0] = o.depthM;
        out[1] = sent[0] ? 0.0f : dmg;
        out[2] = o.energyJ;
        out[3] = o.needJ;
        out[4] = o.angleDeg;
        out[5] = static_cast<float>(h.bone);
        // a HEAD POINT: a point from a tip row standing off the shaft (> 45 deg from the hand -> tip line) - a pick, a pickaxe
        const float c = ax[0] * axis[0] + ax[1] * axis[1] + ax[2] * axis[2];
        const float al = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
        out[6] = (row >= 0 && !t.edge && al > 1e-6f && c / al < 0.7071f) ? 1.0f : 0.0f;
        out[7] = static_cast<float>(row);
        out[8] = o.v == tip::Verdict::Pierce ? tip::PullOutN(t, o.depthM) : 0.0f;
    }
    return static_cast<int>(o.v);
}

}  // namespace dlvr
