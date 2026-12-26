// gripclaim_logic.h - WEAPONS WP2 (round 17): ONE owner per grip press. Pure: no game, no clock. Unit-tested by src/tests/gripclaim_logic_test.cpp.
// Every layer that wants a fresh grip press offers a Claim in the same poll; Decide names the one that gets it, Line writes the one log line.
// The rule, in order:
//   1. a HOLD - something the hand is already doing (a reload step under way, a hold it has not let go of, the holster editor) - keeps the hand;
//      two holds: the first in Who order.
//   2. else the nearest PLACE claim (a slot, a pouch, a weapon under the hand: all with a distance) wins. A weapon claim counts kWeaponBiasM nearer
//      than it is (HP3's rule: a body place takes the press from a weapon under the hand only when the hand is clearly nearer to the place;
//      a tie is the weapon's). Equal distances otherwise: the first in Who order.
//   3. else the first FALLBACK claim (no distance: the loot query's limb wait, a climb, the game's own L1 / R1) in Who order.
// Who order = the order the pad poll asks today (ovr2xr.cpp), so a press with one claimant goes where it goes now.
#pragma once
#include <cstdio>

namespace gripclaim {

enum Who : int {
    kEdit = 0,     // the holster editor
    kVest,         // a vest slot
    kWeaponSlot,   // a weapon holster slot (shoulder, thigh, chest / belt pistol)
    kSatchel,      // the satchel (lower back)
    kPouch,        // the ammo pouch (left hip)
    kChest,        // the left chest (heal)
    kReload,       // the manual reload (the mag, the slide)
    kTwoHand,      // the two-handed grip
    kOffHand,      // the off hand on a shaft
    kHandPass,     // the empty hand on the other hand's weapon (take it / hold it)
    kRegrip,       // the empty hand slides the other hand's melee weapon
    kLid,          // a lid / a chest item
    kLoot,         // loot / body grab (and its limb query)
    kGlove,        // a gravity glove locked on
    kProp,         // a prop / a heavy object
    kClimb,        // climbing
    kDoor,         // a door's handle (DH1)
    kWhoCount
};

inline const char* Name(int who)
{
    static const char* const k[kWhoCount] = { "the holster editor", "the vest slot", "the weapon slot", "the satchel", "the ammo pouch",
                                              "the left chest", "the reload", "the two-handed grip", "the off-hand grip",
                                              "the weapon in the other hand", "the slide along the other hand's weapon", "the lid",
                                              "the loot", "the glove", "the prop", "the climb", "the door" };
    return who >= 0 && who < kWhoCount ? k[who] : "?";
}

inline bool Weapon(int who) { return who == kReload || who == kTwoHand || who == kOffHand || who == kHandPass || who == kRegrip; }

enum class Kind { Hold, Place, Fallback };
struct Claim {
    int who = -1;
    Kind kind = Kind::Place;
    float m = -1.0f;                // metres from the hand, < 0 = not measured (a Place without one is not counted)
    const char* label = nullptr;    // its own name in the line (e.g. "the chest pistol"), null = Name(who)
};

constexpr float kWeaponBiasM = 0.04f;   // = handpass::kSlotNearerM (HP3)

// Does place claim a beat place claim b? A body place beats a weapon only when it is kWeaponBiasM nearer (strictly: a tie is the weapon's,
// as handpass::KeepsPress); otherwise the nearer, and equal distances go by Who order.
inline bool Beats(const Claim& a, const Claim& b)
{
    const bool wa = Weapon(a.who), wb = Weapon(b.who);
    if (!wa && wb) { return a.m + kWeaponBiasM < b.m; }
    if (wa && !wb) { return !(b.m + kWeaponBiasM < a.m); }
    return a.m < b.m || (a.m == b.m && a.who < b.who);
}

// The winner's index in c[0..n), or -1 = nobody claims the press.
inline int Decide(const Claim* c, int n)
{
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (c[i].kind == Kind::Hold && (best < 0 || c[i].who < c[best].who)) { best = i; }
    }
    if (best >= 0) { return best; }
    for (int i = 0; i < n; ++i) {
        if (c[i].kind != Kind::Place || !(c[i].m >= 0.0f)) { continue; }
        if (best < 0 || Beats(c[i], c[best])) { best = i; }
    }
    if (best >= 0) { return best; }
    for (int i = 0; i < n; ++i) {
        if (c[i].kind == Kind::Fallback && (best < 0 || c[i].who < c[best].who)) { best = i; }
    }
    return best;
}

// A press is contested when two or more claims could have it: only then is there a line to write.
inline bool Contested(const Claim* c, int n)
{
    int k = 0;
    for (int i = 0; i < n; ++i) { if (c[i].kind != Kind::Place || c[i].m >= 0.0f) { ++k; } }
    return k >= 2;
}

// "<winner> (0.031 m) WINS | <loser> (0.060 m), <loser> (hold) lose". Returns the characters written.
inline int Line(const Claim* c, int n, int win, char* out, int size)
{
    if (size <= 0) { return 0; }
    out[0] = 0;
    int w = 0;
    auto put = [&](const Claim& x) {
        if (w >= size) { return; }
        const char* nm = x.label ? x.label : Name(x.who);
        int k = x.kind == Kind::Hold ? snprintf(out + w, size - w, "%s (hold)", nm)
              : x.kind == Kind::Fallback ? snprintf(out + w, size - w, "%s (no distance)", nm)
              : snprintf(out + w, size - w, "%s (%.3f m)", nm, static_cast<double>(x.m));
        w += k > 0 ? k : 0;
    };
    if (win >= 0 && win < n) { put(c[win]); if (w < size) { w += snprintf(out + w, size - w, " WINS"); } }
    int losers = 0;
    for (int i = 0; i < n; ++i) {
        if (i == win || (c[i].kind == Kind::Place && !(c[i].m >= 0.0f))) { continue; }
        if (w < size) { w += snprintf(out + w, size - w, losers ? ", " : " | "); }
        ++losers;
        put(c[i]);
    }
    if (losers && w < size) { w += snprintf(out + w, size - w, losers > 1 ? " lose" : " loses"); }
    return w < size ? w : size - 1;
}

// One decision per press: asked at the press's first poll, the same answer for the rest of it, cleared when the grip opens.
// (A late press - the first poll some other layer let it through, heavy::LatePress - is a first poll too: the caller passes edge then.)
struct PressMemo {
    bool open = false;
    bool gives = false;
    // edge = the first poll of this press; decide = the decision, read only at the edge. Returns the press's answer.
    template <class F>
    bool Step(bool down, bool edge, F decide)
    {
        if (!down) { open = gives = false; return false; }
        if (edge || !open) { open = true; gives = decide(); }
        return gives;
    }
};

}  // namespace gripclaim
