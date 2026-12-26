// physskel.cpp - J3's in-game half: each AI met with a ragdoll logs the archetype its bodies match (skeleton_logic.h, generated from
// the game's ragdoll scripts), once per AI. The live read: its ragdoll's hitboxes (bodygrab), the distinct bodies and their engine
// masses. A living zombie has no ragdoll (walk physics only) - it is logged when it falls. Game thread (physworld's tick), every 2 s,
// AIs within 8 m of the right palm. Log only: nothing here changes the game.
#include "physskel.h"
#include "physworld.h"   // PO4b: PhysAisNearShared

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"
#include "skeleton_logic.h"
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {
constexpr int kSeen = 128;
struct Seen { void* ai; int id; int bodies; ULONGLONG at; };   // logged again when its body count changes (a partial arm, then death)
Seen g_seen[kSeen];
int g_nSeen = 0;
ULONGLONG g_at = 0;
uintptr_t g_player = 0;
unsigned g_lines = 0;

Seen* Find(void* ai, int id)
{
    for (int i = 0; i < g_nSeen; ++i) { if (g_seen[i].ai == ai && g_seen[i].id == id) { return &g_seen[i]; } }
    return nullptr;
}
}  // namespace

void SkeletonCensusTick(uintptr_t player, const float centre[3])
{
    if (!player || g_lines >= 120) { return; }
    if (player != g_player) { g_player = player; g_nSeen = 0; }
    const ULONGLONG now = GetTickCount64();
    if (now - g_at < 2000) { return; }
    g_at = now;
    void* ais[16];
    const int na = PhysAisNearShared(centre, 8.0f, ais, 16);   // PO4b: one level query for the census and the bodymap
    for (int i = 0; i < na; ++i) {
        int id = -1;
        if (!ais[i] || !BodyGrabObjectId(ais[i], &id)) { continue; }
        Seen* seen = Find(ais[i], id);
        if (seen && now - seen->at < 15000) { continue; }   // R2 (round 19): log only - one that is known is looked at again (a lost limb) every 15 s, not every 2
        if (seen) { seen->at = now; }
        BodyGrabHitbox hb[32];
        const int nh = BodyGrabRagdollHitboxes(ais[i], hb, 32);
        if (nh <= 0) { continue; }   // no ragdoll yet (alive and standing): try again next time
        // the distinct bodies and their masses (the body nearest each hitbox's centre)
        int bodies[32];
        float mass[32];
        int nb = 0;
        float total = 0.0f;
        for (int k = 0; k < nh; ++k) {
            bool dup = false;
            for (int m = 0; m < nb && !dup; ++m) { dup = bodies[m] == hb[k].body; }
            if (dup || nb >= 32) { continue; }
            int bi = -1;
            float pos[3], m = 0.0f;
            if (BodyGrabBodyNear(ais[i], hb[k].c, &bi, pos, &m) != 1) { continue; }
            bodies[nb] = hb[k].body;
            mass[nb] = m;
            total += m;
            ++nb;
        }
        if (nb == 0 || (seen && seen->bodies == nb)) { continue; }
        if (seen) { seen->bodies = nb; }
        else if (g_nSeen < kSeen) { g_seen[g_nSeen++] = Seen{ ais[i], id, nb, now }; }
        // b1.1: in BODY order (the hitboxes come in geom order) - a dismembered ragdoll keeps its other bodies in order
        for (int x = 1; x < nb; ++x) {
            for (int y = x; y > 0 && bodies[y - 1] > bodies[y]; --y) {
                const int tb = bodies[y]; bodies[y] = bodies[y - 1]; bodies[y - 1] = tb;
                const float tm = mass[y]; mass[y] = mass[y - 1]; mass[y - 1] = tm;
            }
        }
        bool amb = false;
        int missing = 0;
        const skel::Arch* a = skel::ArchByRagdoll(nb, total, &amb);
        if (!a) {
            int boneOf[32];
            a = skel::ArchByBodies(mass, nb, boneOf, &missing, &amb);
        }
        const bool alive = BodyGrabAiDead(ais[i]) == 0;
        // J4: a LIVING AI with a small ragdoll = the engine's partial arm (FixBone spine3 + the arm) - a physical limb on a standing zombie
        const skel::Arch* part = skel::PartialArm(0);
        if ((!a || missing > 0) && part && nb == skel::BoneCount(part) && std::fabs(total - part->massKg) < 4.0f) {
            ++g_lines;
            LOG("[SKELETON] AI %p (id %d, %s): ragdoll of %d bodies, %.1f kg -> a PARTIAL ARM (%s / left) - J4: the engine runs a physical "
                "limb on this %s AI", ais[i], id, alive ? "ALIVE" : "dead", nb, total, part->file, alive ? "STANDING" : "dead");
            continue;
        }
        char masses[256];
        size_t w = 0;
        for (int m = 0; m < nb && w + 8 < sizeof(masses); ++m) {
            w += static_cast<size_t>(std::snprintf(masses + w, sizeof(masses) - w, "%s%.1f", m ? " " : "", mass[m]));
        }
        ++g_lines;
        char lost[48] = "";
        if (a && missing > 0) { std::snprintf(lost, sizeof(lost), " - DISMEMBERED (%d bones without a body)", missing); }
        LOG("[SKELETON] AI %p (id %d, %s): ragdoll of %d bodies, %.1f kg (%s) -> %s%s%s", ais[i], id,
            alive ? "ALIVE" : "dead", nb, total, masses, a ? a->file : "NO archetype fits", lost,
            a ? (amb ? " (or another 90 kg type: the class map tells them apart)" : "") : "");
    }
}

}  // namespace dlvr
