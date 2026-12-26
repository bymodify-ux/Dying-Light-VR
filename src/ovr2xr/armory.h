// armory.h - the in-game armory (Jay: "a Matrix style armory that contains shelves/containers of every single weapon or item in the
// game"; "we only want a spawner of specific item categories ... Provide a counter ... If an item requires ammo ... provide its
// different ammo types next to the weapon rack"; test vest-17: "when the armory is dismissed, anything not grabbed should be cleared
// ... it is just a model ... Only transferred to a working model if grabbed physically by the user").
//
// THE LIST: the game's own item scripts (DW/Data0.pak + Data3.pak, data/scripts/inventory/*.scr, read once on a worker thread) give
// each item's category, ItemType, DamageType (Cut / Blunt), TwoHanded, model (Mesh) and ammo link (a gun's DefaultBulletId = an ammo
// item's BulletId; bows / crossbows by AmmoType). The game's item registry gives the spawnable ID of each name, checked against the
// game's resolver. Items sharing a model inside a category are shown once.
//
// THE RACK (default): display models only - no physics, no item logic, from a fixed pool that is reused (nothing is created per press
// after the first). A grip on a model spawns THAT item for real at the hand and gives it to the hand (lidhand's world-item take; a
// weapon goes through pickup-equip). Close, another category, or walking away hides every model left. REAL ITEMS mode (test 16's
// behaviour) spawns working items instead; those cannot be cleared. Single player only.
#pragma once

#include <cstdint>

namespace dlvr {

enum ArmoryCategory {
    kArmory1HBlunt = 0, kArmory1HSharp, kArmory2HBlunt, kArmory2HSharp, kArmoryLegendary, kArmoryPistols, kArmoryRifles,
    kArmoryShotguns, kArmoryBows, kArmoryThrowExplosive, kArmoryThrowOther, kArmoryHealth, kArmoryBoosters, kArmoryFood,
    kArmoryCrafting, kArmoryCategoryCount
};
constexpr int kArmoryPageSize = 40;
constexpr int kArmoryAll = kArmoryCategoryCount;   // "All categories": everything at once, on two long walls with the player between them

// Render thread (overlay.cpp's Cheats tab).
const char* ArmoryCategoryName(int cat);
int ArmoryCategoryItems(int cat);   // -1 = the list is not read yet
int ArmoryCategoryAmmo(int cat);    // ammo items the category's weapons use (0 = none)
void ArmoryRequestSpawn(int cat, int page);
void ArmoryRequestClose();
void ArmoryRequestRescan();
void ArmorySetRealItems(bool real);   // false = display models (cleared on close), true = working items (stay)
bool ArmoryRealItems();
bool ArmoryRackOpen();
// The filters (test vest-18, Jay: "provide a rarity selector ... leave an 'all rarities' option"; DLC items the player does not own
// vanish after a shot or two - "missing the required DLC"). Source 0 base game (default), 1 + free events, 2 everything.
// Rarity -1 all (default), 0 Common .. 5 Gold. A change rebuilds the counts and closes an open rack.
int ArmorySource();
void ArmorySetSource(int s);
const char* ArmorySourceName(int s);
int ArmoryRarity();
void ArmorySetRarity(int r);
const char* ArmoryRarityName(int r);
void ArmoryStatus(char* out, int n);
// Game thread, once per local player update (fistswap.cpp, after the vest). Idle with no rack: a few volatile loads.
void ArmoryTick(uintptr_t player);

// PHYSICS R4: the game's own item by its definition name (lower case), made as the rack's grab makes it (the armory's checked game calls) and handed
// to this hand (0 RIGHT, 1 LEFT; it must be empty). m = where it appears, 3x4. Single player only. Game thread. Null = nothing was made, *why says it.
void* ArmoryGive(uintptr_t player, int side, const char* name, const float m[12], const char** why);

// test 31: an inventory item ID -> its definition name in lower case ("machete_gold"); false before the item scripts are read.
bool ArmoryItemNameById(int id, char* out, size_t n);

}  // namespace dlvr
