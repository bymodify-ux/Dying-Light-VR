// deathkeep_logic.h - what a death does to the weapons (WEAPONS round 18). Jay: "holstered weapons and the inventory are NEVER lost on death".
// WD1 (test 16): at deaths #5 and #6 the grip let go during the death animation and [TOSS] threw the held weapon into the world (16:44:43.061,
// 1.6 s into death #5; 16:46:09.778, 1.0 s into death #6) - gone from the inventory, so its holster had nothing to find after the respawn. And a
// slot that still remembered a weapon that had left the inventory (thrown before the death) took the next weapon of the same kind stored on
// another slot (16:34 / 16:37: the pickaxe, ID 795, stored on the right thigh came back on the left shoulder). The IDs do not change at a respawn:
// they are the item's kind ("ID is not a unique instance"), and 447 / 795 were found again after every death.
// WD2: death_lose_hand_weapon (default off) - the weapon(s) in the hands leave the inventory at the death; the holsters and the rest stay.
#pragma once
#include <cstdint>

namespace deathkeep {

// The player's ReactionController type (boneblend RigReactionType): 10..19 = a death (cinlook's DEATHLOOK reads the same).
inline bool IsDeathReaction(long type) { return type >= 10 && type <= 19; }

// Dying from the first death reaction until the game hands us a new player object (the respawn): the reaction can end before the respawn.
// WD3 (round 19): the object alone is not enough - a co-op revive keeps it, and a respawn can land on the old address; `dying` then stayed true
// for good and no let-go worked. So also alive again after kQuietMs of KNOWN reactions that are no death, and in any case after kHardMs. Test 16's
// six respawns came 12.0-12.3 s after the death's start, with the reaction running nearly all of it. The times count ticks, each at most
// kStepMs, so a menu or a loading screen in the middle does not use them up.
constexpr unsigned long long kQuietMs = 5000, kHardMs = 30000, kStepMs = 250;
enum class End { None, NewPlayer, Quiet, Hard };
struct Latch {
    uintptr_t player = 0;
    bool dying = false;
    bool spent = false;                      // the hard end came while the death reaction still ran: the same death does not start again
    unsigned long long last = 0, quiet = 0, total = 0;
    End ended = End::None;                   // how the last Update ended a death (None = it did not)
    // true once, at the start of a death
    bool Update(long reaction, uintptr_t playerNow, unsigned long long now)
    {
        const bool death = IsDeathReaction(reaction);
        const unsigned long long d = last && now > last ? now - last : 0, dt = d < kStepMs ? d : kStepMs;
        last = now;
        ended = End::None;
        if (dying) {
            total += dt;
            quiet = death ? 0 : quiet + (reaction >= -1 ? dt : 0);   // -99 = not read: says nothing
            if (playerNow != player) { ended = End::NewPlayer; }
            else if (quiet >= kQuietMs) { ended = End::Quiet; }
            else if (total >= kHardMs) { ended = End::Hard; spent = death || reaction < -1; }
            if (ended != End::None) { dying = false; }
        }
        if (spent && (playerNow != player || (!death && reaction >= -1))) { spent = false; }
        if (!dying && !spent && playerNow && death) {
            dying = true;
            player = playerNow;
            quiet = total = 0;
            return true;
        }
        return false;
    }
};
// A let-go while dying keeps the weapon in the hand (no toss, drop, throw or stab): the respawn puts it back on the holster it came from.
inline bool KeepOnLetGo(bool dying) { return dying; }

// WD2: the hand's item is lost at the death only with the option on and only if it is a weapon (not the fists, not an empty hand).
inline bool LoseAtDeath(bool option, bool handHasItem, bool isWeapon, bool isFists) { return option && handHasItem && isWeapon && !isFists; }

// A weapon of kind `storedId` was just stored on slot `storedSlot`. Another slot that only REMEMBERS the same kind (it holds no item now: a weapon
// that left the inventory, or a slot freed after 20 tries) forgets it, so it cannot take this weapon at the next respawn.
inline bool StaleSameKind(int slot, int storedSlot, int storedId, int slotKeepId, bool slotHoldsItem)
{
    return slot != storedSlot && !slotHoldsItem && storedId >= 0 && slotKeepId == storedId;
}

}  // namespace deathkeep
