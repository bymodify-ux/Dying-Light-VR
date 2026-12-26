// physlive.cpp - B5a: the [LIVE] probe (physlive.h). Log only.
#include "physlive.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bodygrab.h"   // BodyGrabAisNear / AiDead / ObjectId / ObjectAlive / HeldLiveAi / RagdollHitboxes / BodyPtr / BodyVel
#include "boneblend.h"  // RigGripWorldRead
#include "lidhand.h"    // LidObjWorld
#include "physbody.h"   // BodyLiveRagdoll / BodyGravityMode
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {

namespace {

constexpr float kNearM = 2.0f;
constexpr ULONGLONG kEveryMs = 250, kHeldEveryMs = 2000;
constexpr unsigned kMaxLines = 400;
constexpr int kSeen = 32;

struct Seen {
    void* ai;
    int id;
    LiveRagdoll r;
    bool alive;
    int held;            // -1 none, 0 right, 1 left
    float root[3];
    ULONGLONG rootAt, loggedAt;
};
Seen g_seen[kSeen];
int g_nSeen = 0;
ULONGLONG g_at = 0;
unsigned g_lines = 0;
bool g_capped = false;

float Dist(const float a[3], const float b[3])
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// what changed between two reads ("" = nothing worth a line)
const char* Changed(const Seen& s, const LiveRagdoll& r, bool alive, int held)
{
    if (s.alive != alive) { return alive ? "came alive" : "DIED"; }
    if (s.held != held) { return held >= 0 ? "GRABBED" : "let go"; }
    if (s.r.hasRagdoll != r.hasRagdoll) { return r.hasRagdoll ? "ragdoll STARTED" : "ragdoll ENDED (walk physics)"; }
    if (std::strcmp(s.r.pClass, r.pClass) != 0) { return "ragdoll class changed"; }
    if (s.r.state != r.state) { return "state changed"; }
    if (s.r.flags != r.flags) { return "flags changed"; }
    if (s.r.gate8D8 != r.gate8D8 || s.r.gate3E4 != r.gate3E4) { return "gates changed"; }
    if (s.r.haveInfluence != r.haveInfluence || (r.haveInfluence && std::fabs(s.r.influence - r.influence) > 0.01f)) {
        return "anim influence changed";
    }
    return "";
}

void Line(Seen& s, const LiveRagdoll& r, bool alive, int held, float handM, const char* why, ULONGLONG now)
{
    if (g_lines >= kMaxLines) {
        if (!g_capped) { g_capped = true; LOG("[LIVE] line cap (%u) reached - the probe goes quiet for this session", kMaxLines); }
        return;
    }
    ++g_lines;
    // its bodies: count, gravity on, mean speed (the hitboxes give the body indices)
    BodyGrabHitbox hb[32];
    const int nh = r.hasRagdoll ? BodyGrabRagdollHitboxes(s.ai, hb, 32) : 0;
    int bodies = 0, grav = 0, gravRead = 0;
    float speed = 0.0f;
    bool seenBody[64] = {};
    for (int i = 0; i < nh; ++i) {
        const int b = hb[i].body;
        if (b < 0 || b >= 64 || seenBody[b]) { continue; }
        seenBody[b] = true;
        float p[3], v[3];
        if (!BodyGrabBodyVel(s.ai, b, p, v)) { continue; }
        ++bodies;
        speed += std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const int g = BodyGravityMode(BodyGrabBodyPtr(s.ai, b));
        if (g >= 0) { ++gravRead; if (g) { ++grav; } }
    }
    if (bodies) { speed /= static_cast<float>(bodies); }
    // its root's speed since the last read
    float W[12], rootV = -1.0f;
    if (LidObjWorld(s.ai, W)) {
        const float now3[3] = { W[3], W[7], W[11] };
        if (s.rootAt && now > s.rootAt) { rootV = Dist(now3, s.root) / (static_cast<float>(now - s.rootAt) * 0.001f); }
        for (int k = 0; k < 3; ++k) { s.root[k] = now3[k]; }
        s.rootAt = now;
    }
    char rd[200];
    if (!r.bound) {
        std::snprintf(rd, sizeof(rd), "no physics bind");
    } else if (!r.hasRagdoll) {
        std::snprintf(rd, sizeof(rd), "NO ragdoll (walk physics)");
    } else if (!r.odeRagdoll) {
        std::snprintf(rd, sizeof(rd), "ragdoll of class %s - not CODEPhysicsRagdoll, its fields left unread", r.pClass);
    } else {
        std::snprintf(rd, sizeof(rd), "CODEPhysicsRagdoll (read from its start since N4): state %d, flags 0x%02X, gates 8D8=%d 3E4=%d, %d bone records", r.state, r.flags,
                      r.gate8D8, r.gate3E4, r.bones);
    }
    char st[160] = "";
    if (r.odeRagdoll) {
        if (r.haveInfluence) {
            std::snprintf(st, sizeof(st), " | settings %s: ANIM INFLUENCE %.3f (s08 %.3f, s18 %.3f, s28 %.3f)", r.cfgClass, r.influence,
                          r.s08, r.s18, r.s28);
        } else {
            std::snprintf(st, sizeof(st), " | settings %s - no influence read", r.cfgClass[0] ? r.cfgClass : "(unreadable)");
        }
    }
    LOG("[LIVE] AI %p (id %d, %s) %s: %.2f m from a hand%s | %s%s | %d bodies, gravity on %d/%d, body speed %.2f m/s, its root %.2f m/s",
        s.ai, s.id, alive ? "ALIVE" : "dead", why, handM, held == 0 ? ", HELD by the RIGHT hand" : held == 1 ? ", HELD by the LEFT hand" : "",
        rd, st, bodies, grav, gravRead, speed, rootV);
    s.loggedAt = now;
}

}  // namespace

void LiveProbeTick(uintptr_t player)
{
    if (!PhysLiveProbe || !player) { return; }
    const ULONGLONG now = GetTickCount64();
    if (now - g_at < kEveryMs) { return; }
    g_at = now;
    // forget AIs that are gone
    for (int i = 0; i < g_nSeen;) {
        if (!BodyGrabObjectAlive(g_seen[i].ai, g_seen[i].id)) { g_seen[i] = g_seen[--g_nSeen]; continue; }
        ++i;
    }
    // candidates: the held live enemies first, then live AIs near either hand
    void* cand[18];
    float candM[18];
    int held[18];
    int nc = 0;
    float palm[2][3];
    bool hand[2];
    for (int s = 0; s < 2; ++s) {
        float c[9];
        hand[s] = RigGripWorldRead(s, palm[s], c, nullptr);
        void* h = BodyGrabHeldLiveAi(s);
        if (h && nc < 18) { cand[nc] = h; candM[nc] = 0.0f; held[nc] = s; ++nc; }   // held: "0.00 m"
    }
    for (int s = 0; s < 2; ++s) {
        if (!hand[s]) { continue; }
        void* ais[8];
        const int na = BodyGrabAisNear(palm[s], kNearM, ais, 8);
        for (int k = 0; k < na && nc < 18; ++k) {
            if (!ais[k]) { continue; }
            int dup = -1;
            for (int j = 0; j < nc; ++j) { if (cand[j] == ais[k]) { dup = j; break; } }
            float W[12];
            const float m = LidObjWorld(ais[k], W) ? [&] { const float p[3] = { W[3], W[7], W[11] }; return Dist(p, palm[s]); }() : kNearM;
            if (dup >= 0) { if (held[dup] < 0 && m < candM[dup]) { candM[dup] = m; } continue; }
            if (BodyGrabAiDead(ais[k]) != 0) { continue; }   // the dead are B1-B4's
            cand[nc] = ais[k]; candM[nc] = m; held[nc] = -1; ++nc;
        }
    }
    for (int i = 0; i < nc; ++i) {
        int id = -1;
        if (!BodyGrabObjectId(cand[i], &id)) { continue; }
        LiveRagdoll r;
        if (!BodyLiveRagdoll(cand[i], &r)) { continue; }
        const bool alive = BodyGrabAiDead(cand[i]) == 0;
        int w = -1;
        for (int j = 0; j < g_nSeen; ++j) { if (g_seen[j].ai == cand[i] && g_seen[j].id == id) { w = j; break; } }
        if (w < 0) {
            if (g_nSeen >= kSeen) { continue; }
            w = g_nSeen++;
            g_seen[w] = Seen{ cand[i], id, r, alive, held[i], {}, 0, 0 };
            Line(g_seen[w], r, alive, held[i], candM[i], "first seen", now);
            continue;
        }
        Seen& s = g_seen[w];
        const char* why = Changed(s, r, alive, held[i]);
        if (!why[0] && held[i] >= 0 && now - s.loggedAt >= kHeldEveryMs) { why = "still held"; }
        if (why[0]) { Line(s, r, alive, held[i], candM[i], why, now); }
        s.r = r;
        s.alive = alive;
        s.held = held[i];
    }
}

}  // namespace dlvr
