// lodge_logic.h - L1 (PHYSICS, 2026-12-15): when does a weapon lodged in a body leave the hand or the body? Pure; tests/lodge_logic_test.cpp.
// Test 40: three lodges were TORN AWAY 25-61 ms after the entry with a gap of ~0.5 m. The drawn grip is pinned where the tip went in, the
// real hand still runs at the thrust's speed (7-11 m/s = 0.1 m every 10 ms) and the struck bone recoils: the gap is the thrust's own.
// So the gap is split along the way out:
//   INTO the body     the follow-through: free up to kIntoFreeM
//   OUT of the body   the pull: PullCheckN's alone, free up to the stretch that frees the weapon and a little more
//   SIDEWAYS          the hand has drifted off
// and only what is left over, for kOverMs without a break and never in the first kGraceMs, takes the weapon from the hand.
#pragma once
#include <cmath>

namespace lodge {

constexpr unsigned kGraceMs = 250;       // the thrust itself: nothing leaves the hand or the body
constexpr unsigned kOverMs = 150;        // a tear must last: one bad bone / grip read or a hit reaction's jerk is no tear
constexpr float kIntoFreeM = 0.90f;      // an arm's follow-through
constexpr float kOutSpareM = 0.10f;      // past the stretch that frees it (the hand may be slower than the pull needs)
constexpr float kDefaultPullN = 95.0f;   // a weapon with no record of its entry (thrown, the game's own lodge): tip_logic's 20 + 750 N/m at 10 cm

struct Gap { float along, side, over; };   // along > 0 = out; over = what counts toward a tear
// hand - pin, the unit way out, and the stretch (m) at which the pull frees it
inline Gap Split(const float hand[3], const float pin[3], const float out[3], float freeStretchM)
{
    const float d[3] = { hand[0] - pin[0], hand[1] - pin[1], hand[2] - pin[2] };
    Gap g{};
    g.along = d[0] * out[0] + d[1] * out[1] + d[2] * out[2];
    const float s2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - g.along * g.along;
    g.side = s2 > 0.0f ? std::sqrt(s2) : 0.0f;
    const float a = g.along >= 0.0f ? g.along - (freeStretchM + kOutSpareM) : -g.along - kIntoFreeM;
    const float e = a > 0.0f ? a : 0.0f;
    g.over = std::sqrt(g.side * g.side + e * e);
    return g;
}

struct Tear { unsigned long long since = 0; };   // when the gap went over, 0 = it is not
// One update. ageMs: since the lodge began; flung: the body is moving off fast (it needs a smaller gap, but the same time).
inline bool Torn(Tear& t, unsigned long long nowMs, unsigned long long ageMs, float overM, float loseM, bool flung)
{
    const bool over = overM >= loseM || (flung && overM >= 0.25f);
    if (ageMs < kGraceMs || !over) { t.since = 0; return false; }
    if (!t.since) { t.since = nowMs ? nowMs : 1; return false; }
    return nowMs - t.since >= kOverMs;
}
// May the pull free it yet? (not inside the thrust)
inline bool MayPull(unsigned long long ageMs) { return ageMs >= kGraceMs; }

// ---- S2: a blade is never torn off with the body ----
// The weapon sits in the bone's frame; the hand is a spring on it (kNPerM, arrowpull's closed hand). What moves them apart - the hand
// pulling, or the body going away - pulls the blade back along the way it went in, as far as it takes to bring the pull under the grip of
// the flesh. slide: how far it is out of where it sits (m).
// L2 (test 45: 22 of 30 lodges came out below the force they needed, 17 at 0 N, after 0.2 s): ONLY the pull along the way out takes it out.
// The sideways part is the body's (BodyPush): it staggers, or is dragged.
constexpr float kNPerM = 1200.0f;
constexpr float kHandMaxN = 500.0f;      // a hand's grip on a handle (41 cm of gap)
constexpr unsigned kHeadGraceMs = 500;   // an axe's swing carries on for longer than a thrust
constexpr float kLostM = 0.80f;          // the hand this far from the handle, for kLostMs: Jay was shoved or carried off - it comes along
constexpr unsigned kLostMs = 250;
// The flesh's grip at a depth: a blade comes out much more easily than a head (an axe, a pick) or a hook in as deep.
constexpr float kBladeN = 12.0f, kBladeNPerM = 700.0f, kHeadMul = 2.5f, kHeadMaxN = 420.0f;
inline float PullN(float depthM, bool holdsHard)
{
    const float b = kBladeN + kBladeNPerM * (depthM > 0.0f ? depthM : 0.0f);
    return !holdsHard ? b : b * kHeadMul < kHeadMaxN ? b * kHeadMul : kHeadMaxN;
}
inline unsigned GraceMs(bool holdsHard) { return holdsHard ? kHeadGraceMs : kGraceMs; }
// Physics fork test 11 (Jay: "the axe getting stuck in zombies"): a SWUNG head in a BODY. Test 10: 26 - 44 cm in, 317 N to free it, nothing
// for the first 0.5 s, once torn from the hand. It still bites and holds for a moment, but no deeper than kHeadSeatM on its own, and a
// short tug (11 cm of pull) frees it. Wood and thrown weapons keep PullN / GraceMs.
constexpr float kBodyHeadMul = 1.4f, kBodyHeadMaxN = 130.0f, kHeadSeatM = 0.14f;
constexpr float kBodyBladeMaxN = 90.0f;  // AX2: a sword 25 cm in held with 187 N, harder than any axe; Jay: swords come out more easily
inline float BodyPullN(float depthM, bool holdsHard)
{
    const float b = PullN(depthM, false);
    return !holdsHard ? (b < kBodyBladeMaxN ? b : kBodyBladeMaxN) : b * kBodyHeadMul < kBodyHeadMaxN ? b * kBodyHeadMul : kBodyHeadMaxN;
}
// The force a weapon in a BODY holds with, whatever put it there: a thrown one, or one left in and taken again, came with PullN's (420 N, twice that in
// bone: 70 cm of pull - out of one arm's reach). pullN <= 0: no record of it.
inline float HoldN(float pullN, bool holdsHard)
{
    const float n = pullN > 0.0f ? pullN : kDefaultPullN, cap = holdsHard ? kBodyHeadMaxN : kBodyBladeMaxN;
    return n < cap ? n : cap;
}
// F1b: what a thrown weapon's record says: the force it will be held with. The limit is the WEAPON's, as at the take (a pick's blade side counts as a pick),
// the grip is the part's that went in. HoldN of it is what HoldN of the bare PullN gave: the hold does not change.
inline float ThrownN(float depthM, bool partHard, bool weaponHard) { return HoldN(PullN(depthM, partHard), weaponHard); }
// What it still sinks after the touch: hitM = how far in it was drawn already.
inline float HeadMore(float hitM, float moreM, bool holdsHard)
{
    if (!holdsHard) { return moreM; }
    const float left = kHeadSeatM - hitM;
    return left <= 0.0f ? 0.0f : moreM < left ? moreM : left;
}
struct Lost { unsigned long long since = 0; };
inline bool HandLost(Lost& l, unsigned long long now, unsigned long long ageMs, float gapM)
{
    if (gapM < kLostM || ageMs < kHeadGraceMs) { l.since = 0; return false; }
    if (!l.since) { l.since = now ? now : 1; return false; }
    return now - l.since >= kLostMs;
}
// What the hand does to the body it is stuck in: the gap less its part along the way out (that one pulls at the blade). Newtons, world.
inline float BodyPush(const float gap[3], const float out[3], float f[3])
{
    float a = gap[0] * out[0] + gap[1] * out[1] + gap[2] * out[2];
    a = a > 0.0f ? a : 0.0f;
    for (int k = 0; k < 3; ++k) { f[k] = kNPerM * (gap[k] - out[k] * a); }
    const float l = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l > kHandMaxN) { for (int k = 0; k < 3; ++k) { f[k] *= kHandMaxN / l; } return kHandMaxN; }
    return l;
}
// A standing enemy has no ragdoll to drag: held to one side it takes a step that way, harder pulled a stumble. 0 nothing, 1 a step, 2 a stumble.
constexpr float kStepN = 100.0f, kStumbleN = 280.0f;
constexpr unsigned kPushMs = 120, kPushAgainMs = 1200;
struct Push { unsigned long long since = 0, last = 0; float most = 0.0f; };
inline int PushStep(Push& p, unsigned long long now, float n)
{
    if (n < kStepN) { p.since = 0; p.most = 0.0f; return 0; }
    if (!p.since) { p.since = now ? now : 1; }
    p.most = n > p.most ? n : p.most;
    if (now - p.since < kPushMs || (p.last && now - p.last < kPushAgainMs)) { return 0; }
    const int how = p.most >= kStumbleN ? 2 : 1;
    p.last = now; p.since = 0; p.most = 0.0f;
    return how;
}
struct SlideIn {
    float along;                         // the hand from where the weapon sat (slide 0), along the way out: out of the body +
    float depth;                         // how deep it sat (m)
    float pullN;                         // the flesh's grip at that depth
    bool  thrust;                        // the first GraceMs: the hand's own recoil does not pull it out
};
struct Slide { float slide; bool out; float forceN; };
inline float GripN(float pullN, float depth, float slide)
{
    const float left = depth > 0.01f ? 1.0f - (slide > 0.0f ? slide : 0.0f) / depth : 0.0f;
    return left <= 0.0f ? 0.0f : pullN * (0.3f + 0.7f * left);   // it holds less the less of it is in
}
inline Slide SlideStep(float slide, const SlideIn& in)
{
    Slide o{ slide, false, 0.0f };
    const float d = in.depth > 0.01f ? in.depth : 0.01f;
    if (in.thrust) { return o; }
    float s = slide > 0.0f ? slide : 0.0f;
    const float s0 = s;
    for (; s < d; s += 0.0025f) {
        const float al = in.along - s;
        const float f = al > 0.0f ? kNPerM * al : 0.0f;
        if (s <= s0) { o.forceN = f; }
        if (f <= GripN(in.pullN, d, s)) { break; }
    }
    if (s > s0) { o.slide = s < d ? s : d; }
    o.out = s >= d;
    return o;
}
// The way in that is still to go after the first touch of the flesh: slide falls to 0 at the speed it came with.
inline float SinkStep(float slide, float mps, float dt)
{
    const float s = slide - (mps > 1.0f ? mps : 1.0f) * dt;
    return s > 0.0f ? s : 0.0f;
}

// ---- S2: a grip that opens in the jolt of a pierce ----
constexpr unsigned kJoltMs = 250, kOpenMs = 200;
struct GripGuard { unsigned long long pierceAt = 0, openAt = 0; bool jolt = false; };
// down = the grip reads closed. True = treat it as closed.
inline bool GripStays(GripGuard& g, unsigned long long now, bool down)
{
    if (down) { g.openAt = 0; return true; }
    if (!g.openAt) { g.openAt = now ? now : 1; g.jolt = g.pierceAt && now >= g.pierceAt && now - g.pierceAt <= kJoltMs; }
    return g.jolt && now - g.openAt < kOpenMs;
}

// ---- S2: a weapon left in a body that carries it off ----
constexpr float kNearM = 4.0f, kGoneM = 10.0f, kCarriedM = 3.0f;
// player / seen = how far the weapon is from the player / from the last place it was near them. A player who walks away from a body that
// lies still leaves the weapon in it.
inline bool CarriedOff(float player, float seen) { return player > kGoneM && seen > kCarriedM; }

// X1a (Jay: "impale and get stuck into enemies when using the sharp side"): the weapon's own TIP ROWS (tip_table.inc - the axe's head
// edge, the pickaxe's point) decide at a let-go too, not the whole weapon's "sharp or blunt". A row under the skin (within the
// hitbox's 2 cm of slack, as the old pick) sticks it by that row; rows that are all out: the blunt rest never sticks.
constexpr float kRowInM = 0.02f;
inline bool RowIn(float skinM) { return skinM <= kRowInM; }
// A lodge that ends because the hand is gone from it (CAME ALONG) STAYS IN when the weapon has tip rows and is still this far in.
constexpr float kStaysInM = 0.005f;
// X1b (Jay: "they occasionally tear from the grip if the enemy recoils"): ONE hand on a lodged weapon is torn off when the BODY pulls
// away (its bone moving from the hand at kRecoilMps or more - the player's own yank leaves the bone still) and the hand's spring
// carries kGripN or more (1200 N/m: 0.25 m of stretch) for kTearMs. Two hands are not torn off: they are dragged.
constexpr float kGripN = 300.0f, kHandSpringNPerM = 1200.0f, kRecoilMps = 0.8f;
constexpr unsigned kTearMs = 60;
struct Recoil { unsigned long long since = 0; };
inline bool TornOff(Recoil& r, unsigned long long now, bool two, float gapM, float pinAwayMps)
{
    if (two || pinAwayMps < kRecoilMps || gapM * kHandSpringNPerM < kGripN) { r.since = 0; return false; }
    if (!r.since) { r.since = now ? now : 1; return false; }
    return now - r.since >= kTearMs;
}
// X1b ("It could drag me with them if both my hands are still gripping"): both hands on it and the body pulling away (kDragFromMps or
// more): the player is pulled toward it, flat, at the body's speed away plus 6 m/s per metre of gap past 0.15 m, at most 1.5 m/s
// (MAIN's cap), eased in and out over 0.2 s.
constexpr float kDragMaxMps = 1.5f, kDragEaseS = 0.2f, kDragSlackM = 0.15f, kDragPerM = 6.0f, kDragFromMps = 0.3f;
inline bool DragWanted(bool two, bool alive, float pinAwayMps) { return two && alive && pinAwayMps >= kDragFromMps; }
inline float DragEase(float k, bool on, float dt)
{
    k += (on ? dt : -dt) / kDragEaseS;
    return k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
}
// toPin: from the hand to the pin (world, any length); out: the player's x/z velocity (y is up), before the ease
inline float DragSpeed(float pinAwayMps, float gapM)
{
    const float v = (pinAwayMps > 0.0f ? pinAwayMps : 0.0f) + (gapM > kDragSlackM ? (gapM - kDragSlackM) * kDragPerM : 0.0f);
    return v < kDragMaxMps ? v : kDragMaxMps;
}
inline bool DragWay(const float toPin[3], float speed, float out[2])
{
    const float l = std::sqrt(toPin[0] * toPin[0] + toPin[2] * toPin[2]);
    if (!(l > 1e-3f)) { out[0] = out[1] = 0.0f; return false; }
    out[0] = toPin[0] / l * speed;
    out[1] = toPin[2] / l * speed;
    return true;
}
inline bool StaysIn(bool on, bool hasRows, bool world, bool prop, float inM) { return on && hasRows && !world && !prop && inM > kStaysInM; }
}  // namespace lodge
