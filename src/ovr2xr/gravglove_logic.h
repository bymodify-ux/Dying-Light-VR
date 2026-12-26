// gravglove_logic.h - the gravity gloves' rules (Jay 2026-12-17): what the open palm points at, what is a yank and what is a punch, the flight to the hand,
// and the catch. Pure: no game, no clock. Unit-tested by src/tests/gravglove_logic_test.cpp. World: Y up, metres, seconds.
#pragma once
#include <cmath>
#include <cstdint>

namespace glove {

struct V3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
inline V3 Add(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 Sub(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 Mul(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Len(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Norm(V3 a) { const float l = Len(a); return l > 1e-6f ? Mul(a, 1.0f / l) : V3{}; }

constexpr float kG = 9.81f;
constexpr float kMinM = 0.40f, kMaxM = 7.0f;          // nearer: the hand simply picks it up
// Jay 2026-12-18 (2): "they just spam the arc everywhere to nearly every dropped weapon when the hand slightly turns that way. Let's make it
// a little more intentional, and focused, at the same time creating a large area to pick up the weapon ... that magnetizing effect."
// So: a NARROWER cone to find a thing, held kDwellMs before it is shown; once shown, a WIDE magnet (kStayDeg) keeps it, and only a thing in
// the same pile (kPileM) takes over - by a small margin, so a slight turn of the open palm walks through a pile.
constexpr float kConeNearDeg = 34.0f, kConeFarDeg = 16.0f;   // half the cone to FIND a thing: at a metre / from 4 m on (was 45 / 24)
// GV2, test 13 (Jay: "spread the aim cone towards weapons on the ground out a bit more to make it easier in the heat of battle"): a thing lower than the palm
// is found in a wider cone and shown sooner. Once shown nothing is different: the same magnet, the same pile, one thing a hand.
constexpr float kLowNearDeg = 42.0f, kLowFarDeg = 24.0f;
constexpr unsigned long long kLowDwellMs = 150;
constexpr unsigned long long kScanMs = 120;           // how often a hand looks
constexpr float kStayDeg = 24.0f;                     // what glows already stays on this much further out: the magnet (was 8)
constexpr float kStayFarM = 1.0f;                     // ... and this much further away
constexpr unsigned long long kDwellMs = 220;          // pointed at this long (the same thing) before it is shown: no flicker past things
constexpr float kPileM = 0.8f;                        // things this near what glows are its pile: the palm walks between them
constexpr float kPileHystDeg = 3.0f;                  // ... when the other scores this much better
constexpr float kKeepMps = 3.0f;                      // a reaching hand keeps what glows up to this speed (kCalmMps finds nothing new)
constexpr float kArmDownM = 0.72f, kArmInM = 0.26f;   // the hand this far below the eyes and this near the body: the arm hangs (walking)
                                                      // (test 7: 0.55 / 0.32 rested hands that reached for the floor - 0.55-0.6 m below)
constexpr float kArmUpM = 0.64f, kArmOutM = 0.34f;    // ... and hangs until it is this far up or out again (test 13: one limit for both flickered, 38 times in 40 s)
constexpr unsigned long long kArmDownMs = 500;        // ... this long before a thing already shown is let go (a dip of the hand keeps it)
constexpr float kCalmMps = 1.5f;                      // a faster hand points at nothing: it is about to hit something
constexpr float kFoeNearM = 1.2f;                     // an enemy this near the player, in front of the palm: a thing held from afar is let go
constexpr float kFoeHandM = 0.55f;                    // the hand this near an enemy's middle line: it is for grabbing and shoving that one
constexpr float kFoeConeDeg = 25.0f;                  // an enemy in front of the palm, nearer than the thing: that hand is for the enemy

// The way the palm faces. c = the grip pose's basis, axes in the columns (row-major 3x3); its X runs out of the left palm and into the right one.
inline V3 PalmWay(const float c[9], bool left) { const float s = left ? 1.0f : -1.0f; return { s * c[0], s * c[3], s * c[6] }; }

inline bool Low(V3 palm, V3 p) { return p.y < palm.y; }
inline float ConeDeg(float d, bool low = false)
{
    const float t = (d - 1.0f) / 3.0f, near_ = low ? kLowNearDeg : kConeNearDeg, far_ = low ? kLowFarDeg : kConeFarDeg;
    return near_ + (far_ - near_) * (t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t);
}
inline unsigned long long DwellMs(bool low) { return low ? kLowDwellMs : kDwellMs; }
// Time to look again? A low thing that waits to be shown is looked at the moment its time is up, not at the next round (that made 150 ms into 240).
inline bool ScanDue(unsigned long long sinceScan, bool waits, bool low, unsigned long long sincePend)
{
    return sinceScan >= kScanMs || (waits && low && sinceScan > 0 && sincePend >= kLowDwellMs);
}
inline float OffDeg(V3 palm, V3 way, V3 p)
{
    const V3 d = Sub(p, palm);
    const float l = Len(d) * Len(way), c = l > 1e-6f ? Dot(d, way) / l : -1.0f;
    return std::acos(c < -1.0f ? -1.0f : c > 1.0f ? 1.0f : c) * 57.29578f;
}
// Less is better; under 0 = not in the cone. on = it glows already.
inline float Score(V3 palm, V3 way, V3 p, bool on)
{
    const float d = Len(Sub(p, palm)), off = OffDeg(palm, way, p), more = on ? kStayDeg : 0.0f;
    if (!(d >= kMinM) || d > kMaxM + (on ? kStayFarM : 0.0f) || off > (on ? ConeDeg(d) + more : ConeDeg(d, Low(palm, p)))) { return -1.0f; }   // the magnet is the old one
    const float s = off + 2.0f * d - more;
    return s > 0.0f ? s : 0.0f;
}
// GL1 (round 17): a candidate that is no world object (the dropped mag, a loot item) by its two scores: in the cone as it is, else in by the magnet
// only (what glows already: behind everything in the cone), else out (-1).
inline float CandScore(float plain, float stay) { return plain >= 0.0f ? plain : stay >= 0.0f ? 1000.0f + stay : -1.0f; }
// GL2 (round 17b): is a loot item still the one of its gather? keptId < 0 = no id was read then: the kind check alone decides (as before).
// Else the id must read again, be the same, and the item must not be being destroyed (a freed item's memory may hold another of the same kind).
inline bool SameLoot(int keptId, bool read, int nowId, bool dying) { return keptId < 0 || (read && nowId == keptId && !dying); }
// GL1: a loot pull handed to lidhand's take is over this long after the yank, taken or not (its flight is 250 ms).
constexpr unsigned long long kTakeOverMs = 600;
// Test 8 (Jay: "it almost seem like the gravity feature was not coming out of the hand consistently"): the palm's normal alone points
// straight down when a hand reaches for the floor, so the cone fell at the feet, not where the hand reached. The aim is the palm's
// normal blended with the line from the eyes through the palm (where the hand reaches), kReachWeight of the latter.
constexpr float kReachWeight = 0.5f;
inline V3 AimWay(V3 palmWay, V3 eye, V3 palm)
{
    const V3 reach = Norm(Sub(palm, eye));
    return Norm(Add(Mul(palmWay, 1.0f - kReachWeight), Mul(reach, kReachWeight)));
}
// The arm hangs at the side (walking, Jay: "this effect needs to also stop working when our arms are simply down"): the gloves rest.
inline bool ArmDown(V3 eye, V3 palm, bool was = false)
{
    const float below = eye.y - palm.y, dx = palm.x - eye.x, dz = palm.z - eye.z;
    return below > (was ? kArmUpM : kArmDownM) && std::sqrt(dx * dx + dz * dz) < (was ? kArmOutM : kArmInM);
}
// Which of n ranked things (best first, s = Score's plain value, or > 999 when it is in only by the magnet) to take; cur = the index of
// what glows now (-1: none). Far things never take over from what glows; one in its pile does when it scores kPileHystDeg better.
inline int PileChoice(const V3* p, const float* s, int n, int cur)
{
    if (n <= 0) { return -1; }
    if (cur <= 0) { return 0; }
    if (Len(Sub(p[0], p[cur])) >= kPileM) { return cur; }
    return s[0] + kPileHystDeg < s[cur] ? 0 : cur;
}
// GV2b (test 15): what glowed has left the magnet and another thing is in the cone in the same look. In its pile (apart < kPileM) that is a switch; further
// off it is no switch - the lock ends as LOST and the new thing waits its own DwellMs. apart < 0 = not known (one of the two has no place now): as before.
inline bool FarSwitch(float apart) { return apart >= kPileM; }
// The ranked list of what the palm may take, best first. Full, the worst goes out - never what glows (cur): the wider cone fills the list sooner, and a
// list without it would switch to a thing outside its pile.
struct Cand { const void* o = nullptr; float s = 0.0f; V3 p; };
inline void Put(Cand* b, int& n, int cap, const void* cur, Cand c)
{
    if (n == cap) {
        const int out = b[cap - 1].o == cur ? cap - 2 : cap - 1;
        if (c.o != cur && b[out].s <= c.s) { return; }
        for (int i = out; i + 1 < n; ++i) { b[i] = b[i + 1]; }
        --n;
    }
    int at = n++;
    for (; at > 0 && b[at - 1].s > c.s; --at) { b[at] = b[at - 1]; }
    b[at] = c;
}
// An enemy between the palm and the thing it points at.
inline bool FoeFirst(V3 palm, V3 way, V3 foe, float thingM)
{
    const float d = Len(Sub(foe, palm));
    return d < thingM + 0.3f && OffDeg(palm, way, foe) < kFoeConeDeg;
}
// GV3, test 13 (Jay: "in the heat of battle"): an enemy within 1.2 m used to switch both gloves off, in a fight nearly always. Now only a hand that is AT an
// enemy is for that one, and an enemy in front of the palm (FoeFirst). chest = 1.2 m above the enemy's feet.
inline bool HandAtFoe(V3 palm, V3 chest)
{
    const float dx = palm.x - chest.x, dz = palm.z - chest.z, dy = palm.y - chest.y;
    return std::sqrt(dx * dx + dz * dz) < kFoeHandM && dy > -1.3f && dy < 0.9f;
}
// Held from afar, does this enemy end it? foeM = from the player. One farther than kFoeNearM never did.
inline bool FoeEndsHold(V3 palm, V3 way, V3 chest, float foeM, float thingM)
{
    return HandAtFoe(palm, chest) || (foeM < kFoeNearM && FoeFirst(palm, way, chest, thingM));
}

// ---- whose press is it (GV1) ----
constexpr unsigned long long kCandMs = 400;           // what the palm pointed at this lately counts for the press (it is looked at every 120 ms)
inline bool Fresh(bool pointed, unsigned long long at, unsigned long long now) { return pointed && now - at < kCandMs; }
// Test 13: a hand reaching for the floor passes the satchel, which took the press of all nine locks there and had nothing to put away. An EMPTY hand that
// has locked on keeps its press; one with a weapon in it is the satchel's.
inline bool BeforeSatchel(bool lockedOn, bool holdsWeapon) { return lockedOn && !holdsWeapon; }
// The ammo pouch at the hip gives way too, but not while the OTHER hand holds a gun: the reload comes first. Decided as the grip closes and kept until it
// opens: a press the pouch had before the lock stays the pouch's, one it gave up does not become its own in the middle of the squeeze.
inline bool IsGun(int type) { return type >= 0 && type <= 37 && ((0x2501FC0000ull >> type) & 1ull) != 0; }
struct PouchPress {
    bool down = false, glove = false;
    bool Step(bool isDown, bool gloveHas, int otherHeldType)   // true = the pouch does not see this hand
    {
        if (!isDown || !down) { glove = gloveHas && !IsGun(otherHeldType); }
        down = isDown;
        return glove;
    }
};
// HP6 (test 16: 33 of 52 locks were lost). What ends a shown lock, and what does not.
// 1. A slot that HOLDS something has the press inside its plain radius (Jay: the vest decides first); nothing new is shown there. A lock already shown
//    stays, and an EMPTY slot never counts: 8 of the 9 locks lost "at a holster" were on things on the floor, the hand passing the thigh on its way down.
constexpr float kOwnShoulderM = 0.05f;                // holster.cpp kOwnShoulderSlackM: a hand at its own shoulder reaches this much further
inline float SlotReachM(int slot, int hand, float radius) { return radius + (slot == (hand ? 0 : 1) ? kOwnShoulderM : 0.0f); }
inline bool AtFullSlot(float d, float reach, bool holds) { return holds && d >= 0.0f && d <= reach; }
// 2. Which check failed for what glows. Near = the hand itself is at it: no loss to wait out.
enum class Fail { None, Gone, Near, Far, Angle, Foe, Behind };
inline Fail MagnetFail(V3 palm, V3 way, V3 p)         // the parts of Score(.., on = true)
{
    const float d = Len(Sub(p, palm));
    if (!(d >= kMinM)) { return Fail::Near; }
    if (d > kMaxM + kStayFarM) { return Fail::Far; }
    return OffDeg(palm, way, p) > ConeDeg(d) + kStayDeg ? Fail::Angle : Fail::None;
}
// 3. A look that misses is no loss yet: 4 of the 15 locks lost to the magnet were back on the same thing within 1 s. Under kCandMs, so that a press in the
//    gap still counts. An enemy in the way, the hand at the thing, or the thing gone ends it at once.
constexpr unsigned long long kGapMs = 350;
inline bool GapKeeps(Fail f, unsigned long long sinceSeen) { return (f == Fail::None || f == Fail::Far || f == Fail::Angle || f == Fail::Behind) && sinceSeen < kGapMs; }
// Why a lock ended though nothing was said: free_ = HandFree (0 busy, 2 a closed fist), taken = another layer had the press the whole time.
inline const char* EndWhy(int free_, bool taken)
{
    if (free_ == 0) { return "the hand is busy with something else"; }
    return taken ? "*** the grip closed, but something else took the press (a holster, loot, a lid, an enemy) ***" : "the grip closed without a press for the glove (closed before the lock, or too late)";
}

// ---- the yank ----
constexpr float kYankMps = 1.1f, kPunchMps = 1.0f, kSwingMps = 2.0f;
constexpr float kLeverM = 0.15f;                      // the point that is watched: this far out of the palm, so that a flick of the wrist counts as much as the arm
enum class Move { Still, Yank, Punch };
// tip = the watched point's speed, hand = the hand's, both as the player's body sees them; back = level, from the thing to the player.
// Test 7 (Jay: "eventually I couldnt pick up a sword at all with the gloves"): both sword grabs from afar ended as "the hand strikes" -
// the hand reaches on toward the thing while it closes (~1 m/s). Held from afar, only a real blow lets go (kHeldPunchMps / kHeldSwingMps).
constexpr float kHeldPunchMps = 2.2f, kHeldSwingMps = 3.0f;
inline Move Judge(V3 tip, V3 hand, V3 back, float punchMps = kPunchMps, float swingMps = kSwingMps)
{
    const float away = -Dot(hand, back), s = Len(hand);
    if (away > punchMps) { return Move::Punch; }     // a straight, an uppercut or a shove: it goes away from the player
    const V3 up = { 0.0f, 1.0f, 0.0f };
    const float pull = std::fmax(Dot(tip, back), Dot(tip, Norm(Add(back, up))));
    if (pull > kYankMps && Dot(tip, back) > -0.25f * Len(tip)) { return Move::Yank; }
    return s > swingMps ? Move::Punch : Move::Still;   // a hook goes across
}

// ---- the flight ----
constexpr float kTopMps = 14.0f;
constexpr float kHangS = 0.45f, kHangMps = 4.0f;      // at the hand it waits this long to be caught, following the hand
constexpr float kLastS = 0.08f;                       // the last bit of the way is the hang's
inline float FlightS(float d) { const float t = 0.30f + 0.07f * d; return t < 0.38f ? 0.38f : t > 0.80f ? 0.80f : t; }
inline V3 Cap(V3 v, float most) { const float l = Len(v); return l > most ? Mul(v, most / l) : v; }
// Asked again each update with the time that is left: the same arc while the hand is still, and it follows a hand that moves.
inline V3 ArcVel(V3 from, V3 to, float left)
{
    const V3 d = Sub(to, from);
    return Cap({ d.x / left, d.y / left + 0.5f * kG * left, d.z / left }, kTopMps);
}
enum class Leg { Arc, Hang, Over };
inline Leg LegAt(float t, float flight) { return t < flight - kLastS ? Leg::Arc : t < flight + kHangS ? Leg::Hang : Leg::Over; }
inline V3 HangVel(V3 from, V3 to, V3 handVel) { return Add(Cap(Mul(Sub(to, from), 10.0f), kHangMps), handVel); }

// ---- the catch: the hand has to open after the yank and close again ----
constexpr float kCatchM = 0.38f;
constexpr float kCatchHeldM = 0.25f;
constexpr uint64_t kEarlyMs = 350;                    // closed this long before it arrived still counts
struct Catch { bool opened = false, down = true; uint64_t at = 0; };
inline bool CatchStep(Catch& c, bool down, float dist, uint64_t now)
{
    if (!down) { c.opened = true; }
    if (down && !c.down && c.opened) { c.at = now; }
    c.down = down;
    // test 7 (Jay: "I really struggled with the gravity gloves"): a pipe came to 0.24 m of a closed hand and fell - the close had to
    // fall within kEarlyMs of the arrival. Now a hand closed again since the yank catches whenever it is within kCatchM; one that never
    // opened (the grip held through the yank) catches what flies right into it (kCatchHeldM).
    (void)now;
    return down && dist <= (c.opened ? kCatchM : kCatchHeldM);
}

// The speed of a point over the last ~50 ms. A jump (a turn in steps, a teleport) begins anew.
struct Track {
    V3 p[8]; double t[8] = {}; int n = 0;
    void Add_(V3 q, double now)
    {
        if (n && (now - t[(n - 1) % 8] > 0.1 || Len(Sub(q, p[(n - 1) % 8])) > 0.30f)) { n = 0; }
        p[n % 8] = q; t[n % 8] = now; ++n;
        if (n >= 1 << 20) { n = 8 + n % 8; }
    }
    V3 Vel() const
    {
        if (n < 2) { return {}; }
        const int last = (n - 1) % 8;
        for (int k = 2; k <= (n < 8 ? n : 8); ++k) {
            const int i = (n - k) % 8;
            const double dt = t[last] - t[i];
            if (dt >= 0.045 || k == (n < 8 ? n : 8)) { return dt > 0.01 ? Mul(Sub(p[last], p[i]), static_cast<float>(1.0 / dt)) : V3{}; }
        }
        return {};
    }
};

// Weapons and what is thrown; never ammunition, medicine or a key.
inline bool Wanted(int type, const char* mesh)
{
    if ((type >= 11 && type <= 17) || IsGun(type)) { return true; }
    if (!mesh || mesh[0] != 'w' || mesh[1] != 'n' || mesh[2] != '_') { return false; }
    for (const char* m = mesh; *m; ++m) { if (m[0] == 'a' && m[1] == 'm' && m[2] == 'm' && m[3] == 'o') { return false; } }
    return true;
}

}  // namespace glove
