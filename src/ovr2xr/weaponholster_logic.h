#pragma once

#include <cmath>

namespace dlvr {
namespace weaponholster {

inline float DistanceSquared(const float hand[3], const float centre[3], const float offset[3])
{
    const float x = hand[0] - centre[0] - offset[0];
    const float y = hand[1] - centre[1] - offset[1];
    const float z = hand[2] - centre[2] - offset[2];
    return x * x + y * y + z * z;
}

inline int NearestZone(const float distancesSquared[], const float radii[], int count = 4)
{
    int best = -1;
    float bestDistance = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (distancesSquared[i] <= radii[i] * radii[i] &&
            (best < 0 || distancesSquared[i] < bestDistance)) {
            best = i;
            bestDistance = distancesSquared[i];
        }
    }
    return best;
}

// WEAPONS HO1 (round 19, test 16's 300 presses): which slot a grip press at the body means. A press that can DO something there (an empty hand at a
// full slot, a weapon in the hand at a free one) reaches a little further than one that can not: the misses that were meant lay 0.1 - 5.5 cm outside.
// 7 cm would have taken a climb grip (16:23:42, 6.8 cm outside). First the plain radii as before; only when they give nothing, or a slot the press can
// do nothing at, the longer reach. reach = the slot was found by it.
constexpr float kPressSlackM = 0.06f;
constexpr float kPressSlackSmallM = 0.04f;   // the chest and belt pistols: the vest's own places are close by
struct PressPick { int slot = -1; bool reach = false; };
inline PressPick PickForPress(const float distancesSquared[], const float radii[], const bool occupied[], bool handHolds, int count)
{
    PressPick p;
    p.slot = NearestZone(distancesSquared, radii, count);
    if (p.slot >= 0 && occupied[p.slot] != handHolds) { return p; }
    float best = 0.0f;
    int found = -1;
    for (int i = 0; i < count; ++i) {
        const float r = radii[i] + (i < 4 ? kPressSlackM : kPressSlackSmallM);
        if (occupied[i] == handHolds || !(distancesSquared[i] <= r * r)) { continue; }
        if (found < 0 || distancesSquared[i] < best) { found = i; best = distancesSquared[i]; }
    }
    if (found >= 0) { p.slot = found; p.reach = true; }
    return p;
}

inline void ModelTransform(const float position[3], const float degrees[3], float out[12])
{
    constexpr float radians = 0.01745329251994329577f;
    const float cx = std::cos(degrees[0] * radians), sx = std::sin(degrees[0] * radians);
    const float cy = std::cos(degrees[1] * radians), sy = std::sin(degrees[1] * radians);
    const float cz = std::cos(degrees[2] * radians), sz = std::sin(degrees[2] * radians);
    out[0] = cz * cy; out[1] = cz * sy * sx - sz * cx; out[2] = cz * sy * cx + sz * sx; out[3] = position[0];
    out[4] = sz * cy; out[5] = sz * sy * sx + cz * cx; out[6] = sz * sy * cx - cz * sx; out[7] = position[1];
    out[8] = -sy; out[9] = cy * sx; out[10] = cy * cx; out[11] = position[2];
}

// The grip targets: the weapon slots (0..7) and the satchel (8 - a weapon put there goes back to the inventory).
// 0 / 1 the shoulders, 2 / 3 the thighs (the four original slots, hand-placed: WeaponSlotPos); test 33 (Jay's J4 / J5):
// 4 / 5 the CHEST PISTOL on the vest's left / right column (it takes that column's two vest slots), 6 / 7 the LEFT / RIGHT BELT
// above the hip holster (a pistol here, or a vest item on the same spot - one or the other). 4..7 sit where the vest's slots are.
constexpr int kSlots = 8;
constexpr int kBodySlots = 4;      // the hand-placed ones (WeaponSlotPos, the weapon editor, the markers)
constexpr int kChestLeft = 4, kChestRight = 5, kBeltLeft = 6, kBeltRight = 7;
constexpr int kSatchel = 8;
constexpr int kTargets = 9;
constexpr int kPistolType = 18;    // ItemType Pistol (reload_guns.h kItemTypePistol: the pistols and the Walker revolver)

// The pistol slots (4..7) take a pistol only, and only while the vest slots they share are empty.
inline bool PistolOnly(int slot) { return slot >= kChestLeft && slot <= kBeltRight; }
// The vest slots a pistol slot covers (vest.cpp: 0 upper left, 1 upper right, 2 lower left, 3 lower right, 4 waist pouch,
// 5 left belt, 6 right belt). *b = -1 when it covers one. False for the other slots.
inline bool VestSlotsOf(int slot, int* a, int* b)
{
    switch (slot) {
    case kChestLeft:  *a = 0; *b = 2; return true;
    case kChestRight: *a = 1; *b = 3; return true;
    case kBeltLeft:   *a = 5; *b = -1; return true;
    case kBeltRight:  *a = 6; *b = -1; return true;
    default: return false;
    }
}
// The pistol slot covering a vest slot, -1 none.
inline int PistolSlotOfVest(int vestSlot)
{
    switch (vestSlot) {
    case 0: case 2: return kChestLeft;
    case 1: case 3: return kChestRight;
    case 5: return kBeltLeft;
    case 6: return kBeltRight;
    default: return -1;
    }
}
// May this slot take part in a grip right now? Occupied = always (a draw); a free shoulder / thigh = always; a free pistol slot only
// for a hand holding a pistol, with its vest slots empty (an empty hand there is the vest's).
inline bool SlotEligible(int slot, bool occupied, int heldType, bool vestFree)
{
    if (occupied || !PistolOnly(slot)) { return true; }
    return heldType == kPistolType && vestFree;
}

struct GripState {
    bool primed = false;
    bool down = false;
    bool owned = false;
};

struct GripResult {
    bool owned;
    int request;
};

inline GripResult StepGrip(GripState& state, bool active, bool down, int zone)
{
    GripResult result{ false, -1 };
    if (!active) {
        result.owned = state.owned;
        return result;
    }
    if (!state.primed) {
        state.primed = true;
    } else if (down && !state.down && zone >= 0 && zone < kTargets) {
        state.owned = true;
        result.request = zone;
    }
    if (!down) { state.owned = false; }
    state.down = down;
    result.owned = state.owned;
    return result;
}

enum class Action { RefuseOccupied, RefuseEmpty, Store, Draw };

// Two-hand slots (plan 2026-12-11): either hand stores its own held weapon in an empty slot, or draws a slot's weapon into itself
// when that hand is empty. handEmpty = the right hand holds the fists / the left hand holds nothing; handHasItem = something is
// selected in that hand. The other hand never matters (the engine's SetSelectedItem decides which pairs it accepts).
inline Action DecideHand(bool slotOccupied, bool handEmpty, bool handHasItem)
{
    if (slotOccupied) { return handEmpty ? Action::Draw : Action::RefuseOccupied; }
    return handHasItem && !handEmpty ? Action::Store : Action::RefuseEmpty;
}

// A slot's weapon showing up in a hand that we did not draw it into (the game re-selecting it after a load, a throw, a safe zone):
// put the hand back to empty (right: the fists, left: nothing). Wait while the game is busy (unavailable / a throw).
enum class ExternalSelection { None, Wait, RestoreRight, ClearLeft };

inline ExternalSelection ResolveExternalSelection(bool rightSelected, bool leftSelected, bool available, bool throwableBusy)
{
    if (!rightSelected && !leftSelected) { return ExternalSelection::None; }
    if (!available || throwableBusy) { return ExternalSelection::Wait; }
    return rightSelected ? ExternalSelection::RestoreRight : ExternalSelection::ClearLeft;
}

// The pending request word crossing from the pad thread: target 0..4 and hand 0..1 -> 1..10 (0 = none).
inline int EncodeRequest(int slot, int hand) { return 1 + slot + kTargets * (hand ? 1 : 0); }
inline bool DecodeRequest(int word, int* slot, int* hand)
{
    if (word < 1 || word > 2 * kTargets) { return false; }
    *slot = (word - 1) % kTargets;
    *hand = (word - 1) / kTargets;
    return true;
}

// Grip-to-hold: a weapon this hand took by grip (a holster draw, a pickup) stays while the grip is held; the grip opening with that
// same weapon still in the hand drops it. Armed only when the grip was down at the take; anything else disarms it.
enum class HoldStep { None, Drop, Disarm };
inline HoldStep StepHold(bool armed, bool gripKnown, bool gripDown, bool sameItemInHand)
{
    if (!armed) { return HoldStep::None; }
    if (!sameItemInHand) { return HoldStep::Disarm; }
    if (!gripKnown || gripDown) { return HoldStep::None; }
    return HoldStep::Drop;
}

}  // namespace weaponholster
}  // namespace dlvr
