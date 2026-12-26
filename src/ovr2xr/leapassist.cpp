// leapassist.cpp - leap_help (Jay, test 48: the light pole by the petrol station took 5 to 8 tries). See leapassist.h.
//
// WHY it was hard: the pole (mesh pole_climb_a, plain scenery, no climbing object of the game's) has a flat top about 0.22 m wide, and our climb-up always
// carried the body 0.45 m past the edge - over the far side. A jump onto it had no help at all.
// WHERE the points come from: the static objects of the map as the engine loads it (decalseat.cpp's hook). Nothing is read from the game's files and
// nothing is changed. A point is used only when a ray still finds something standing there.
// HOW it steers: in the air the walk follows the velocity it is sent with a force that grows with the air-control factor (engine +3D87D6: factor cubed).
// While it helps, the factor is 1 (the game's own setter, our token) and the velocity sent is the one that lands on the point. Up and down stay the game's.
#include "leapassist.h"
#include "leapassist_logic.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <vector>

#include "climbing.h"        // ClimbActive, ClimbAirHold, ClimbAnyRay
#include "coopnet.h"
#include "grapplerope.h"
#include "roomscale.h"       // RoomscaleResolvePlayerWalk
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
bool LeapHelp = true;

namespace {
using leap::V3;

struct Chunk { void* self = nullptr; ULONGLONG at = 0; std::vector<leap::Perch> p; };
SRWLOCK g_lock = SRWLOCK_INIT;
std::vector<Chunk> g_chunks;          // newest last, at most kMaxChunks
constexpr size_t kMaxChunks = 8;
constexpr unsigned kMaxTypes = 65536, kMaxInstances = 4000000;
constexpr float kListM = 25.0f;       // the points this near are looked at every frame
constexpr int kNear = 24;

struct Near { leap::Perch p; int seen = 0; };   // seen: 0 not asked, 1 a ray found it, -1 nothing there
// game thread only
Near g_near[kNear];
int g_nNear = 0;
ULONGLONG g_nearAt = 0;
V3 g_nearPos{};
bool g_on = false, g_settling = false, g_havePrev = false;
int g_airFrames = 0;
leap::Perch g_aimed{};
V3 g_prev{}, g_vel{}, g_cmd{}, g_at{};
ULONGLONG g_onAt = 0, g_settleAt = 0;
LARGE_INTEGER g_qpc{}, g_qpf{};
unsigned g_lines = 0;
volatile LONG g_airPub = 0;           // 1 = the player is in the air (LeapHandPoint)

using CountFn = unsigned(__fastcall*)(void*);
using NameFn = const char*(__fastcall*)(void*, unsigned);

// the kinds of every type: names through the engine's own accessors (slots +0x78 count, +0x88 mesh), the ones climbing.cpp's CatTest calls
bool Kinds(void* self, signed char* kind, unsigned cap, unsigned* n)
{
    __try {
        const uintptr_t vt = *static_cast<const uintptr_t*>(self);
        const unsigned c = reinterpret_cast<CountFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x78))(self);
        if (!c || c > cap) { return false; }
        const NameFn name = reinterpret_cast<NameFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x88));
        for (unsigned i = 0; i < c; ++i) { kind[i] = static_cast<signed char>(leap::KindOf(name(self, i))); }
        *n = c;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// one instance: position +0, scale +12, rotation +24 (4 x i16 / 32767), type +34 (tools/worldlist/mapfile.py, the same 48 bytes)
bool Instance(const unsigned char* at, float f[6], float q[4], unsigned* type)
{
    __try {
        short s[4];
        unsigned short t;
        std::memcpy(f, at, 24);
        std::memcpy(s, at + 24, 8);
        std::memcpy(&t, at + 34, 2);
        for (int i = 0; i < 4; ++i) { q[i] = s[i] / 32767.0f; }
        *type = t;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Gather(V3 feet, ULONGLONG now)
{
    if (now - g_nearAt < 1000 && leap::Len(leap::Sub(feet, g_nearPos)) < 4.0f) { return; }
    Near old[kNear];
    const int nOld = g_nNear;
    for (int i = 0; i < nOld; ++i) { old[i] = g_near[i]; }
    g_nearAt = now;
    g_nearPos = feet;
    g_nNear = 0;
    AcquireSRWLockShared(&g_lock);
    for (const Chunk& c : g_chunks) {
        for (const leap::Perch& p : c.p) {
            const V3 q = leap::NearestH(p, feet);
            if (leap::LenH(leap::Sub(q, feet)) > kListM || std::fabs(q.y - feet.y) > kListM || g_nNear >= kNear) { continue; }
            Near n;
            n.p = p;
            for (int i = 0; i < nOld; ++i) { if (leap::Len(leap::Sub(old[i].p.a, p.a)) < 0.01f && old[i].seen > 0) { n.seen = 1; } }
            g_near[g_nNear++] = n;
        }
    }
    ReleaseSRWLockShared(&g_lock);
}
// something stands there: a short ray down through the top. The engine's ray, the player left out.
bool Stands(uintptr_t player, Near& n, V3 at)
{
    if (n.seen) { return n.seen > 0; }
    const float a[3] = { at.x, at.y + 0.25f, at.z }, b[3] = { at.x, at.y - 0.25f, at.z };
    n.seen = ClimbAnyRay(player, a, b) ? 1 : -1;
    return n.seen > 0;
}
void End(uintptr_t player, const char* why)
{
    if (!g_on && !g_settling) { return; }
    if (g_lines < 200) {
        ++g_lines;
        LOG("[LEAP] END - %s after %llu ms | feet (%.2f %.2f %.2f), the middle (%.2f %.2f %.2f): %.2f m off sideways, %.2f m up | speed %.2f up %.2f m/s, "
            "the last sent %.2f m/s", why, GetTickCount64() - g_onAt, g_prev.x, g_prev.y, g_prev.z, g_at.x, g_at.y, g_at.z,
            leap::LenH(leap::Sub(g_prev, g_at)), g_prev.y - g_at.y, leap::LenH(g_vel), g_vel.y, leap::LenH(g_cmd));
    }
    g_on = g_settling = false;
    ClimbAirHold(player, false);
}
}  // namespace

void LeapHarvest(void* self, const unsigned char* arr, unsigned count)
{
    if (!self || !arr || !count || count > kMaxInstances) { return; }
    std::vector<signed char> kind(kMaxTypes);
    unsigned types = 0;
    if (!Kinds(self, kind.data(), kMaxTypes, &types)) {
        LOG("[LEAP] the static objects' names could not be read (%u instances) - no leap points from this load", count);
        return;
    }
    Chunk c;
    c.self = self;
    c.at = GetTickCount64();
    unsigned per[leap::kKindCount] = {}, refused = 0;
    for (unsigned i = 0; i < count; ++i) {
        float f[6], q[4];
        unsigned t = 0;
        if (!Instance(arr + 48ull * i, f, q, &t)) { break; }
        if (t >= types || kind[t] < 0) { continue; }
        leap::Perch p;
        if (!leap::Place(kind[t], { f[0], f[1], f[2] }, { f[3], f[4], f[5] }, q, &p)) { ++refused; continue; }
        ++per[kind[t]];
        c.p.push_back(p);
    }
    LOG("[LEAP] map load: %u static objects of %u types | leap points: %u poles, %u hotel signs, %u street lamps, %u billboard lamps (%u tilted or odd-sized "
        "left out) | leap_help %d", count, types, per[0], per[1], per[2] + per[3], per[4], refused, LeapHelp ? 1 : 0);
    AcquireSRWLockExclusive(&g_lock);
    for (size_t i = 0; i < g_chunks.size(); ++i) { if (g_chunks[i].self == self) { g_chunks.erase(g_chunks.begin() + static_cast<ptrdiff_t>(i)); break; } }
    if (!c.p.empty()) {
        if (g_chunks.size() >= kMaxChunks) { g_chunks.erase(g_chunks.begin()); }
        g_chunks.push_back(std::move(c));
    }
    ReleaseSRWLockExclusive(&g_lock);
}

bool LeapWalk(uintptr_t player, const float in[3], float out[3], bool moveCtl)
{
    if (!LeapHelp) {
        if (g_on || g_settling) { End(player, "switched off"); }
        InterlockedExchange(&g_airPub, 0);
        return false;
    }
    uintptr_t local = 0, full = 0, body = 0;
    int group = -99;
    float f3[3];
    if (!RoomscaleResolvePlayerWalk(local, full, body, group) || local != player || !ClimbPlayerFeet(player, f3) || CoopNetPeers(nullptr, 0) != 0) {
        End(player, "the player's walk could not be read, or a partner joined");
        InterlockedExchange(&g_airPub, 0);
        g_havePrev = false;
        return false;
    }
    // in the air: the walk's own flag (full +0x9C0 bit 1; the engine's air force above tests the same bit)
    unsigned char bits = 0;
    __try { bits = *reinterpret_cast<const unsigned char*>(full + 0x9C0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    const bool air = (bits >> 1) & 1;
    const V3 feet = { f3[0], f3[1], f3[2] };
    const ULONGLONG now = GetTickCount64();
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    if (!g_qpf.QuadPart) { QueryPerformanceFrequency(&g_qpf); }
    const float dt = g_qpc.QuadPart ? static_cast<float>(static_cast<double>(q.QuadPart - g_qpc.QuadPart) / g_qpf.QuadPart) : 0.0f;
    if (!g_havePrev || dt > 0.25f) {
        g_qpc = q;
        g_prev = feet;
        g_vel = {};
        g_havePrev = true;
    } else if (dt >= 0.004f) {
        const V3 d = leap::Sub(feet, g_prev);
        if (leap::Len(d) > 1e-5f || !air) {                      // no physics step between two calls reads as no movement: kept
            V3 v = leap::Mul(d, 1.0f / dt);
            if (leap::Len(v) > 60.0f) { v = {}; }                // moved by a load or a teleport
            g_vel = air && g_airFrames > 2 ? leap::Add(leap::Mul(g_vel, 0.4f), leap::Mul(v, 0.6f)) : v;
            g_qpc = q;
            g_prev = feet;
        }
    }
    g_airFrames = air ? g_airFrames + 1 : 0;
    const bool climb = ClimbActive();
    InterlockedExchange(&g_airPub, air && !climb ? 1 : 0);
    if (climb || !moveCtl) { End(player, climb ? "a hand took hold" : "something else moves the player"); return false; }

    if (g_settling) {                                            // landed: stopped, drawn onto the middle, then free
        if (now - g_settleAt > leap::kSettleMs || (air && g_vel.y > 1.0f)) { End(player, air ? "jumped on" : "LANDED on the leap point"); return false; }
        const V3 s = leap::Settle(feet, g_at);
        out[0] = s.x; out[1] = in[1]; out[2] = s.z;
        g_cmd = s;
        return true;
    }
    if (!air) {
        if (g_on) {
            if (leap::Landed(feet, g_at, false)) {
                g_on = false;
                g_settling = true;
                g_settleAt = now;
                const V3 s = leap::Settle(feet, g_at);
                out[0] = s.x; out[1] = in[1]; out[2] = s.z;
                return true;
            }
            End(player, "came down BESIDE the leap point");
        }
        return false;
    }
    if (g_airFrames < 4) { return false; }                       // a speed measured over a few frames, not a step on the stairs
    Gather(feet, now);
    V3 v = g_vel;
    if (g_on) { v.x = g_cmd.x; v.z = g_cmd.z; }                  // our own command, not its noise
    leap::Aim best;
    if (g_on) {
        best = leap::AimAt(g_aimed, feet, v, true);
        if (best.ok && leap::LenH({ in[0], 0, in[2] }) > 2.0f && in[0] * best.vel.x + in[2] * best.vel.z < 0.0f && best.dist > 0.6f) {
            End(player, "the stick pulls the other way");
            g_airFrames = -60;                                   // ... and means it: no help for the rest of a short jump
            return false;
        }
        if (!best.ok) { End(player, "the jump no longer fits it"); return false; }
    } else {
        Near* hit = nullptr;
        for (int i = 0; i < g_nNear; ++i) {
            const leap::Aim a = leap::AimAt(g_near[i].p, feet, v, false);
            if (a.ok && (!best.ok || a.change < best.change) && Stands(player, g_near[i], a.at)) { best = a; hit = &g_near[i]; }
        }
        if (!hit) { return false; }
        g_on = true;
        g_onAt = now;
        g_aimed = hit->p;
        g_cmd = { g_vel.x, 0, g_vel.z };
        ClimbAirHold(player, true);
        if (g_lines < 200) {
            ++g_lines;
            LOG("[LEAP] HELP onto a %s - %.2f m away, %.2f m %s the feet, %.2f s to the landing | speed (%.2f %.2f %.2f) %.2f m/s, needed %.2f m/s: a change of %.2f",
                leap::kKinds[hit->p.kind].mesh, best.dist, std::fabs(best.at.y - feet.y), best.at.y > feet.y ? "above" : "under", best.t, g_vel.x, g_vel.y,
                g_vel.z, leap::LenH(g_vel), leap::LenH(best.vel), best.change);
        }
    }
    g_at = best.at;
    g_cmd = leap::Steer(best, feet, g_cmd, dt);
    out[0] = g_cmd.x;
    out[1] = in[1];
    out[2] = g_cmd.z;
    return true;
}

bool LeapInAir() { return g_airPub != 0; }

bool LeapHandPoint(uintptr_t player, const float hand[3], int step, float out[3])
{
    if (!LeapHelp || !g_airPub || step < 0 || step > 2 || !player) { return false; }
    const V3 h = { hand[0], hand[1], hand[2] };
    if (!leap::Fin(h)) { return false; }
    for (int i = 0; i < g_nNear; ++i) {
        if (!leap::HandNear(g_near[i].p, h)) { continue; }
        V3 d = leap::Sub(leap::HoldPoint(g_near[i].p, h), h);
        const float l = leap::Len(d);
        const float m = leap::kHandStepM * static_cast<float>(step + 1);
        if (l < m - leap::kHandStepM + 0.02f || l < 1e-3f) { return false; }
        d = leap::Mul(d, (m < l ? m : l) / l);
        out[0] = h.x + d.x; out[1] = h.y + d.y; out[2] = h.z + d.z;
        return true;
    }
    return false;
}

void LeapOnTop(const float mid[3])
{
    if (!LeapHelp) { return; }
    g_at = { mid[0], mid[1], mid[2] };
    g_on = false;
    g_settling = true;
    g_onAt = g_settleAt = GetTickCount64();
}

bool LeapTopMiddle(const float lip[3], float mid[3])
{
    if (!LeapHelp) { return false; }
    const V3 l = { lip[0], lip[1], lip[2] };
    bool ok = false;
    AcquireSRWLockShared(&g_lock);
    for (const Chunk& c : g_chunks) {
        for (const leap::Perch& p : c.p) {
            V3 m;
            if (leap::TopOf(p, l, &m)) { mid[0] = m.x; mid[1] = m.y; mid[2] = m.z; ok = true; break; }
        }
        if (ok) { break; }
    }
    ReleaseSRWLockShared(&g_lock);
    return ok;
}
}  // namespace dlvr
