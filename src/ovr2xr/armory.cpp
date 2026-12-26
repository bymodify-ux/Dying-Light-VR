// armory.cpp - the in-game armory (see armory.h for the design and Jay's words).
//
// GAME FUNCTIONS (gamedll, Steam 97046bba; each head byte-checked before the first call, refused by name otherwise). Found by reading
// the published Dying-Light-Spawner source in Mods\ (review only - none of its code or data is used) and confirmed in our gamedll:
//   +6F4A20 the item registry getter (TLS - game thread only); the registry's tree root at +0x68, a node's group key at -0x20, its
//           definitions array at -0x18 and count at -0x10, children at +0 / +0x10 (the walk +6F9E40 itself makes: ID >> 16 = group + 2,
//           ID & 0xFFFF = index)
//   +6F9E40 resolve an item ID to its definition (int* id, 0) - every ID we offer must resolve to the very definition we walked
//   +6F27E0 construct an item data block (0xC0 bytes), +6F3350 initialise it from an ID, +6FA610 spawn it as a dropped item at the player
// A definition's name is at +0x18 (char*, length at +0x20).
//
// THREADS: the item scripts are read on a worker thread (g_scriptState 0 -> 1 / -1, then read-only); the registry walk, the rack and
// every game call on the game thread (ArmoryTick); the menu reads counts / status (volatile / SRW lock) and posts requests.
#include "armory.h"
#include "armory_logic.h"          // where things hang and how they fly in

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "calibnative_logic.h"   // the zip directory + InflateRaw (puff) the calibration screen reads Data0.pak with
#include "camhook.h"             // CamHookGetRenderedViewMatrix - the rack faces where you look
#include "cheats.h"              // CheatsAllowedNow - single player only
#include "controllers.h"         // GetControllerSqueeze, PulseController
#include "fistswap.h"            // FistSwapHandEmpty
#include "lidhand.h"             // LidPlaceWorldItem, LidHandForceTake, LidHandWorldPos, LidHandCarrying
#include "promptquad.h"          // PromptModel* - the display models (the vest's display path)
#include "rtticam.h"             // RttiClassNameOf
#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
namespace {

constexpr uintptr_t kRegistryRva = 0x6F4A20, kResolveRva = 0x6F9E40, kConstructRva = 0x6F27E0, kInitRva = 0x6F3350, kSpawnRva = 0x6FA610;
constexpr uintptr_t kConditionRva = 0x6F3530;   // A1b: (data, float condition, bool clamp) - the game's item condition setter
constexpr unsigned char kRegistryHead[] = { 0x48, 0x83, 0xEC, 0x28, 0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00 };
constexpr unsigned char kResolveHead[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x01, 0x48, 0x8B, 0xD9 };
constexpr unsigned char kConstructHead[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x33, 0xFF, 0xC7, 0x01 };
constexpr unsigned char kInitHead[] = { 0x48, 0x8B, 0xC4, 0x55, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00, 0x48, 0x89, 0x58, 0x08 };
constexpr unsigned char kConditionHead[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57,
                                             0x41, 0x54, 0x41, 0x55 };
constexpr unsigned char kSpawnHead[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x78, 0x20, 0x55,
                                         0x41, 0x54, 0x41, 0x56 };
constexpr size_t kRootOff = 0x68, kNameOff = 0x18, kNameLenOff = 0x20, kCtlObjOff = 24;
// The generation context +6F3350 makes: (seed << 10) | (level << 3) | rarity. A1 / A1b: we pass context 0, level 1 and the rarity the
// menu picked (PickTier) - the init draws the seed; then the condition is set to the item's full one (SpawnOne).
constexpr int kMaxAmmoSlots = 16;
constexpr int kAllSlots = 480;            // All categories: the whole list is some 320 different models with every DLC
constexpr int kSlots = kAllSlots > kArmoryPageSize + kMaxAmmoSlots ? kAllSlots : kArmoryPageSize + kMaxAmmoSlots;
constexpr int kBuildPerTick = 4;          // display models made / placed per frame
constexpr int kBuildPerTickAll = 8;
constexpr int kRealPerTick = 3;           // real items spawned per frame (real-items mode)
constexpr float kGrabReachM = 0.16f;      // hand to a model's origin (a weapon's origin is its grip)
constexpr float kWalkAwayM = 8.0f;        // the rack closes itself this far from it
constexpr float kWalkAwayAllM = 15.0f;    // ... the long walls: this far from the line between them, anywhere along it
constexpr float kRackDistM = 1.6f;
constexpr float kAisleHalfM = 1.7f;       // All categories: from the middle of the aisle to either wall
constexpr float kAisleStartM = 0.5f;      // ... the walls begin this far ahead
constexpr float kSectionGapM = 0.7f;      // ... between two categories
// THE ARRIVAL (Jay: "a swooshing effect, similar to the matrix, where the weapons blow in from a distance, moving directly infront of the user")
constexpr float kFlyFromM = 22.0f, kFlyFromAllM = 40.0f;
constexpr double kFlyS = 0.9, kFlyAllS = 1.3;

using RegistryFn = uintptr_t(__fastcall*)();
using ResolveFn = void*(__fastcall*)(int32_t* id, void* unused);
using ConstructFn = void*(__fastcall*)(void* data);
using InitFn = void*(__fastcall*)(void* data, int32_t* id, uint32_t ctx, void*, void*, void*, int32_t tier, int32_t flags);
using ConditionFn = void(__fastcall*)(void* data, float condition, bool clamp);
using SpawnFn = void*(__fastcall*)(void* data, void* player, int32_t ctx);
using WorldPosFn = float*(__fastcall*)(const void* ico, float* out);

RegistryFn g_registry = nullptr;
ResolveFn g_resolve = nullptr;
ConstructFn g_construct = nullptr;
InitFn g_init = nullptr;
SpawnFn g_spawn = nullptr;
ConditionFn g_condition = nullptr;
WorldPosFn g_worldPos = nullptr;
int g_ready = 0;   // 0 not tried, 1 ok, -1 refused

const char* const kCatNames[kArmoryCategoryCount] = {
    "One-handed blunt", "One-handed sharp", "Two-handed blunt", "Two-handed sharp", "Legendary melee", "Pistols & SMGs",
    "Rifles", "Shotguns", "Bows & crossbows", "Explosive throwables", "Other throwables", "Health", "Boosters & potions",
    "Food & drink", "Crafting parts" };
constexpr int kCatAmmo = 100;   // an ammo item (not a menu category)

bool WeaponCat(int c) { return c <= kArmoryBows; }
bool RangedCat(int c) { return c >= kArmoryPistols && c <= kArmoryBows; }

// ---------------------------------------------------------------- the item scripts (worker thread)
struct Script {
    std::string category, itemType, damageType, twoHanded, mesh, invMesh, ammoType, bulletId, defBullet, animPrefix, visibility;
    std::string source;                    // the script file that declared it first (lower case, no folder)
    std::vector<signed char> blockColor;   // every block's Color, in declaration order (0 White .. 5 Platinum, -1 none)
};
std::unordered_map<std::string, Script> g_scripts;   // lower-case item name -> its first-declared fields
volatile LONG g_scriptState = 0;                     // 0 reading, 1 read, -1 failed
char g_scriptWhy[192] = "";
long g_scriptFiles = 0;

std::string Lower(std::string s)
{
    for (char& c : s) { if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c - 'A' + 'a'); } }
    return s;
}
bool IdentChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// `Key(value)` inside a block: the first whole-word occurrence; quotes and spaces trimmed.
std::string Field(const std::string& body, const char* key)
{
    const size_t kl = std::strlen(key);
    size_t p = 0;
    while ((p = body.find(key, p)) != std::string::npos) {
        const bool startOk = p == 0 || !IdentChar(body[p - 1]);
        size_t q = p + kl;
        while (q < body.size() && (body[q] == ' ' || body[q] == '\t')) { ++q; }
        if (startOk && q < body.size() && body[q] == '(') {
            const size_t e = body.find(')', q);
            if (e == std::string::npos) { return {}; }
            std::string v = body.substr(q + 1, e - q - 1);
            size_t a = v.find_first_not_of(" \t\""), b = v.find_last_not_of(" \t\"");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        }
        p += kl;
    }
    return {};
}

void Fill(std::string& dst, const std::string& v) { if (dst.empty() && !v.empty()) { dst = v; } }

// Every `Item("Name", CategoryType_X ...) { ... }` block of one script; a name declared again (tier copies) fills only fields still empty.
int ColorIndex(const std::string& c)
{
    static const char* const kColors[6] = { "Color_White", "Color_Green", "Color_Blue", "Color_Violet", "Color_Orange", "Color_Platinum" };
    for (int i = 0; i < 6; ++i) { if (c == kColors[i]) { return i; } }
    return -1;
}

void ParseScript(const std::string& file, const std::string& t)
{
    size_t p = 0;
    while ((p = t.find("Item", p)) != std::string::npos) {
        const size_t start = p;
        p += 4;
        if (start > 0 && IdentChar(t[start - 1])) { continue; }
        size_t q = p;
        while (q < t.size() && (t[q] == ' ' || t[q] == '\t')) { ++q; }
        if (q >= t.size() || t[q] != '(') { continue; }
        ++q;
        while (q < t.size() && (t[q] == ' ' || t[q] == '\t')) { ++q; }
        if (q >= t.size() || t[q] != '"') { continue; }   // Item(463, "Name") lists are not definitions
        const size_t ne = t.find('"', q + 1);
        if (ne == std::string::npos) { return; }
        const std::string name = t.substr(q + 1, ne - q - 1);
        size_t c = t.find_first_not_of(" \t,", ne + 1);
        if (c == std::string::npos || t.compare(c, 13, "CategoryType_") != 0) { continue; }
        size_t ce = c;
        while (ce < t.size() && IdentChar(t[ce])) { ++ce; }
        const std::string cat = t.substr(c, ce - c);
        const size_t close = t.find(')', ce);
        if (close == std::string::npos) { return; }
        const size_t brace = t.find_first_not_of(" \t\r\n", close + 1);
        if (brace == std::string::npos || t[brace] != '{') { continue; }
        int depth = 1;
        size_t j = brace + 1;
        while (j < t.size() && depth > 0) {
            if (t[j] == '{') { ++depth; } else if (t[j] == '}') { --depth; }
            ++j;
        }
        const std::string body = t.substr(brace + 1, j - brace - 2);
        p = j;
        Script& s = g_scripts[Lower(name)];
        Fill(s.source, file);
        if (s.blockColor.size() < 16) { s.blockColor.push_back(static_cast<signed char>(ColorIndex(Field(body, "Color")))); }
        Fill(s.category, cat);
        Fill(s.itemType, Field(body, "ItemType"));
        Fill(s.damageType, Field(body, "DamageType"));
        Fill(s.twoHanded, Field(body, "TwoHanded"));
        Fill(s.mesh, Field(body, "Mesh"));
        Fill(s.invMesh, Field(body, "InventoryMesh"));
        Fill(s.ammoType, Field(body, "AmmoType"));
        Fill(s.bulletId, Field(body, "BulletId"));
        Fill(s.defBullet, Field(body, "DefaultBulletId"));
        Fill(s.animPrefix, Field(body, "AnimPrefix"));
        Fill(s.visibility, Field(body, "Visibility"));
    }
}

bool ReadWhole(const std::wstring& path, std::vector<uint8_t>& out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) { return false; }
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (256ll << 20);
    if (ok) {
        out.resize(static_cast<size_t>(sz.QuadPart));
        DWORD got = 0;
        ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size();
    }
    CloseHandle(f);
    return ok;
}

// The inventory scripts of one pak into `files` (path -> text; a later pak replaces the same path).
int ReadPak(const std::wstring& path, std::map<std::string, std::string>& files)
{
    std::vector<uint8_t> z;
    if (!ReadWhole(path, z)) { return -1; }
    char why[160] = "";
    const size_t tn = z.size() < 65557 ? z.size() : 65557;
    calibnative::ZipDir zd;
    if (!calibnative::ZipFindDir(z.data() + z.size() - tn, tn, z.size() - tn, &zd, why, sizeof(why))) { return -1; }
    if (zd.cdOff + zd.cdSize > z.size()) { return -1; }
    const uint8_t* cd = z.data() + zd.cdOff;
    size_t p = 0;
    int n = 0;
    static const char kDir[] = "data/scripts/inventory/";
    while (p + 46 <= zd.cdSize && calibnative::Rd32(cd + p) == 0x02014b50u) {
        const size_t nl = calibnative::Rd16(cd + p + 28), el = calibnative::Rd16(cd + p + 30), cl = calibnative::Rd16(cd + p + 32);
        if (p + 46 + nl + el + cl > zd.cdSize) { break; }
        const std::string name = Lower(std::string(reinterpret_cast<const char*>(cd + p + 46), nl));
        const uint16_t method = calibnative::Rd16(cd + p + 10);
        const uint32_t crc = calibnative::Rd32(cd + p + 16), cs = calibnative::Rd32(cd + p + 20), us = calibnative::Rd32(cd + p + 24);
        const uint32_t lo = calibnative::Rd32(cd + p + 42);
        p += 46 + nl + el + cl;
        if (name.compare(0, sizeof(kDir) - 1, kDir) != 0 || name.size() < 5 || name.compare(name.size() - 4, 4, ".scr") != 0) { continue; }
        if (us > (32u << 20) || lo >= z.size()) { continue; }
        uint64_t dataOff = 0;
        if (!calibnative::ZipDataOffset(z.data() + lo, z.size() - lo, lo, &dataOff, why, sizeof(why))) { continue; }
        if (dataOff + cs > z.size()) { continue; }
        std::vector<uint8_t> text;
        if (method == 8) {
            if (!calibnative::InflateRaw(z.data() + dataOff, cs, us, crc, text, why, sizeof(why))) { continue; }
        } else if (method == 0) {
            text.assign(z.data() + dataOff, z.data() + dataOff + cs);
        } else {
            continue;
        }
        files[name].assign(reinterpret_cast<const char*>(text.data()), text.size());
        ++n;
    }
    return n;
}

DWORD WINAPI ScriptThread(void*)
{
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* slash = (n && n < MAX_PATH) ? wcsrchr(exe, L'\\') : nullptr;
    if (!slash) {
        strcpy_s(g_scriptWhy, "the game folder is unknown");
        InterlockedExchange(&g_scriptState, -1);
        return 0;
    }
    slash[1] = 0;
    const std::wstring dir = std::wstring(exe) + L"DW\\";
    std::map<std::string, std::string> files;
    const int a = ReadPak(dir + L"Data0.pak", files), b = ReadPak(dir + L"Data3.pak", files);
    for (const auto& f : files) {
        const size_t sl = f.first.rfind('/');
        ParseScript(sl == std::string::npos ? f.first : f.first.substr(sl + 1), f.second);
    }
    g_scriptFiles = static_cast<long>(files.size());
    sprintf_s(g_scriptWhy, "%d + %d inventory scripts (Data0 / Data3), %zu item names", a, b, g_scripts.size());
    InterlockedExchange(&g_scriptState, g_scripts.empty() ? -1 : 1);
    return 0;
}

// ---------------------------------------------------------------- the sorting
bool Has(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }
bool AnyOf(const std::string& s, const char* const* list)
{
    for (; *list; ++list) { if (Has(s, *list)) { return true; } }
    return false;
}

// lower-case name + its script -> a menu category, kCatAmmo, or -1 (not offered)
int Classify(const std::string& n, const Script& s)
{
    static const char* const kNever[] = { "craftplan", "collectable", "bundle", "bndl", "menu_", "ribbon", "liveops", "outfit", "skin",
        "cash", "challenge", "chllng", "fists", "shockwav", "crowdbump", "tackl", "slide", "stunblo", "spit", "ziplin", "groundpound",
        "landing", "hardcollision", "tutorial", "atest", "devcraft", "_effect", "slotmachine", "special_", "furyram", "darkwand", "_shop",
        "dummy", "test", "fakeitem", "finisher", "misc_", "pursuitbreaker", "papersheet", "selfie", "ram_level", "melee_leg", "vrshove",
        "spikes_", "blister", "gastank", "suicider", "devright", "aaa_", "cloak", "switch", nullptr };
    if (armory::FakeFirecracker(n.c_str())) { return -1; }
    if (n.compare(0, 3, "ai_") == 0 || Has(n, "_ai_") || (n.size() > 3 && n.compare(n.size() - 3, 3, "_ai") == 0) || AnyOf(n, kNever)) {
        return -1;
    }
    if (Lower(s.visibility) == "false" || (s.mesh.empty() && s.invMesh.empty())) { return -1; }
    const std::string& c = s.category;
    const std::string& it = s.itemType;
    if (c == "CategoryType_Melee") {
        if (it == "ItemType_Fists" || it == "ItemType_ThrowingStar") { return -1; }
        if (Has(n, "legendary")) { return kArmoryLegendary; }
        const bool two = Lower(s.twoHanded) == "true" || Has(it, "TwoHanded");
        bool sharp;
        if (s.damageType == "DamageType_Cut" || it == "ItemType_Knife") {
            sharp = true;
        } else if (s.damageType == "DamageType_Blunt") {
            sharp = false;
        } else {
            static const char* const kSharp[] = { "axe", "machete", "knife", "sword", "khopesh", "cleaver", "sickle", "scythe", "saw",
                                                  "blade", "spear", "katana", nullptr };
            sharp = AnyOf(n, kSharp);
        }
        return two ? (sharp ? kArmory2HSharp : kArmory2HBlunt) : (sharp ? kArmory1HSharp : kArmory1HBlunt);
    }
    if (c == "CategoryType_Firearm") {
        if (it == "ItemType_Pistol") { return kArmoryPistols; }
        if (it == "ItemType_Shotgun") { return kArmoryShotguns; }
        if (it == "ItemType_Bow" || it == "ItemType_Crossbow") { return kArmoryBows; }
        return kArmoryRifles;
    }
    if (c == "CategoryType_Throwable" || c == "CategoryType_ThrowableLiquid" || c == "CategoryType_ThrowableFlare") {
        static const char* const kThrow[] = { "ItemType_ThrowingStar", "ItemType_ThrowableKnife", "ItemType_Decoy", "ItemType_Grenade",
            "ItemType_Molotov", "ItemType_Flare", "ItemType_ThrowableRock", "ItemType_ThrowableStone", "ItemType_ThrowableLiquid",
            "ItemType_MagicWandThrowable", "ItemType_DeveloperGrenade", nullptr };
        bool ok = false;
        for (const char* const* k = kThrow; *k; ++k) { if (it == *k) { ok = true; break; } }
        if (!ok) { return -1; }
        static const char* const kBoom[] = { "molotov", "bomb", "grenade", "dynamite", "mine", "firework", "easter_egg", "explosive", nullptr };
        static const char* const kCalm[] = { "smoke", "flash", "decoy", "snowball", nullptr };
        return ((it == "ItemType_Molotov" || AnyOf(n, kBoom)) && !AnyOf(n, kCalm)) ? kArmoryThrowExplosive : kArmoryThrowOther;
    }
    if (c == "CategoryType_Medkit") {
        if (it != "ItemType_Medkit") { return -1; }
        return s.animPrefix == "Snack" ? kArmoryFood : kArmoryHealth;
    }
    if (c == "CategoryType_Powerup") { return it == "ItemType_Injector" ? kArmoryBoosters : -1; }
    if (c == "CategoryType_CraftComponent" || c == "CategoryType_CraftPart") { return kArmoryCrafting; }
    if (c == "CategoryType_Ammo") { return Has(n, "ammo") ? kCatAmmo : -1; }
    return -1;
}

// ---------------------------------------------------------------- the list (game thread)
// THE CANDIDATES (g_all): every offered name with all its registry IDs (tier copies, ascending), its source group and tier colours.
// THE RACK LIST (g_items): g_all through the menu's source / rarity filters, one per model inside a category (base game first, then the
// lowest ID) - rebuilt on the game thread when a filter changes (Refilter). Ammo is never folded and ignores the rarity filter.
constexpr int kMaxTierIds = 8;
struct Item {
    int32_t ids[kMaxTierIds];
    signed char idColor[kMaxTierIds];   // the colour of the script block each ID belongs to (-1 unknown)
    int nIds;
    short cat;
    short weaponKind;   // 1 bow, 2 crossbow (the arrow / bolt rule)
    short source;       // 0 base game, 1 free events / updates, 2 paid DLC
    unsigned char colors;   // bit c = a tier of colour c exists
    char name[64];
    char mesh[96];
    char ammoType[32], bullet[48];   // a weapon's AmmoType / DefaultBulletId, an ammo item's AmmoType / BulletId (lower case)
};
std::vector<Item> g_all, g_items;
volatile LONG g_count[kArmoryCategoryCount];
volatile LONG g_ammoCount[kArmoryCategoryCount];
volatile LONG g_scanned = 0;   // 0 not yet, 1 read, -1 refused

volatile LONG g_reqSeq = 0, g_reqCat = -1, g_reqPage = 0, g_rescanSeq = 0, g_closeSeq = 0, g_realMode = 0, g_rackOpen = 0;
volatile LONG g_filterSource = 0, g_filterRarity = -1, g_filterSeq = 0;
LONG g_seenSeq = 0, g_seenRescan = 0, g_seenClose = 0, g_seenFilter = -1;
char g_status[256] = "The item list is read when you are in the game.";
SRWLOCK g_statusLock = SRWLOCK_INIT;

const char* const kSourceNames[3] = { "Base game only", "Base game + free events", "Everything (DLC needs ownership)" };
const char* const kRarityNames[6] = { "Common (white)", "Uncommon (green)", "Rare (blue)", "Unique (violet)", "Legendary (orange)",
                                      "Gold (platinum)" };

void SetStatus(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    AcquireSRWLockExclusive(&g_statusLock);
    strcpy_s(g_status, b);
    ReleaseSRWLockExclusive(&g_statusLock);
    LOG("[ARMORY] %s", b);
}

short SourceOf(const std::string& file)
{
    if (file.find("dlc") != std::string::npos || file.find("test") != std::string::npos) { return 2; }
    if (file.find("gaas") != std::string::npos || file.find("event") != std::string::npos) { return 1; }
    return 0;
}
bool HeadOk(uintptr_t a, const unsigned char* h, size_t n)
{
    __try { return std::memcmp(reinterpret_cast<const void*>(a), h, n) == 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Resolve()
{
    if (g_ready != 0) { return g_ready == 1; }
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    if (!gd || !en) { return false; }
    const uintptr_t b = reinterpret_cast<uintptr_t>(gd);
    struct H { const char* name; uintptr_t rva; const unsigned char* head; size_t n; } hs[] = {
        { "registry +6F4A20", kRegistryRva, kRegistryHead, sizeof(kRegistryHead) },
        { "resolve +6F9E40", kResolveRva, kResolveHead, sizeof(kResolveHead) },
        { "construct +6F27E0", kConstructRva, kConstructHead, sizeof(kConstructHead) },
        { "init +6F3350", kInitRva, kInitHead, sizeof(kInitHead) },
        { "spawn +6FA610", kSpawnRva, kSpawnHead, sizeof(kSpawnHead) },
        { "condition +6F3530", kConditionRva, kConditionHead, sizeof(kConditionHead) } };
    for (const H& h : hs) {
        if (!HeadOk(b + h.rva, h.head, h.n)) {
            g_ready = -1;
            SetStatus("*** OFF - the game function %s differs (another game build) - no armory ***", h.name);
            return false;
        }
    }
    g_registry = reinterpret_cast<RegistryFn>(b + kRegistryRva);
    g_resolve = reinterpret_cast<ResolveFn>(b + kResolveRva);
    g_construct = reinterpret_cast<ConstructFn>(b + kConstructRva);
    g_init = reinterpret_cast<InitFn>(b + kInitRva);
    g_spawn = reinterpret_cast<SpawnFn>(b + kSpawnRva);
    g_condition = reinterpret_cast<ConditionFn>(b + kConditionRva);
    g_worldPos = reinterpret_cast<WorldPosFn>(GetProcAddress(en, "?GetWorldPosition@IControlObject@@QEBA?AVvec3@@XZ"));
    g_ready = 1;
    HANDLE th = CreateThread(nullptr, 0, ScriptThread, nullptr, 0, nullptr);
    if (th) { CloseHandle(th); } else { strcpy_s(g_scriptWhy, "the reader thread did not start"); InterlockedExchange(&g_scriptState, -1); }
    return true;
}

bool SafeResolve(int32_t id, void** out)
{
    __try { int32_t v = id; *out = g_resolve(&v, nullptr); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeName(void* def, char* out, size_t n)
{
    __try {
        const char* p = *reinterpret_cast<const char* const*>(static_cast<char*>(def) + kNameOff);
        const uint32_t len = *reinterpret_cast<const uint32_t*>(static_cast<char*>(def) + kNameLenOff);
        if (!p || !len || len > 0x1000) { return false; }
        size_t k = 0;
        for (uint32_t i = 0; i < len && k + 1 < n; ++i) {
            char c = p[i];
            if (c >= 'A' && c <= 'Z') { c = static_cast<char>(c - 'A' + 'a'); }
            out[k++] = c;
        }
        out[k] = 0;
        return k > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}  // namespace (reopened below)

// test 31 (PHYSICS P2: attachments / upgrades need the held item's NAME): an inventory item ID -> its definition name, lower case
// (the item scripts' name, e.g. "machete_gold"). False until the armory's resolver is ready or for an unknown ID.
bool ArmoryItemNameById(int id, char* out, size_t n)
{
    if (!out || n < 2) { return false; }
    out[0] = 0;
    void* def = nullptr;
    if (!g_ready || !g_resolve || id < 0 || !SafeResolve(id, &def) || !def) { return false; }
    return SafeName(def, out, n);
}

namespace {
uintptr_t SafeRegistryRoot()
{
    __try {
        const uintptr_t reg = g_registry();
        return reg ? *reinterpret_cast<const uintptr_t*>(reg + kRootOff) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool SafeNode(uintptr_t node, uintptr_t* l, uintptr_t* r, int* group, uintptr_t* defs, uint32_t* count)
{
    __try {
        *l = *reinterpret_cast<const uintptr_t*>(node);
        *r = *reinterpret_cast<const uintptr_t*>(node + 0x10);
        *group = *reinterpret_cast<const int*>(node - 0x20);
        *defs = *reinterpret_cast<const uintptr_t*>(node - 0x18);
        *count = *reinterpret_cast<const uint32_t*>(node - 0x10);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void* SafeDefAt(uintptr_t defs, uint32_t i)
{
    __try { return reinterpret_cast<void* const*>(defs)[i]; } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

// The registry walk joined with the scripts -> g_all. An ID is kept only when the resolver returns that very definition for it.
void Refilter();
void Scan()
{
    const uintptr_t root = SafeRegistryRoot();
    if (!root) { SetStatus("the item registry is not readable yet - retried"); return; }
    std::vector<uintptr_t> stack{ root }, seen;
    std::unordered_map<std::string, int> byName;   // name -> index in g_all (-1 = not offered)
    g_all.clear();
    long walked = 0, refused = 0, noScript = 0, notOffered = 0, tierIds = 0;
    while (!stack.empty() && seen.size() < 8192) {
        const uintptr_t node = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), node) != seen.end()) { continue; }
        seen.push_back(node);
        uintptr_t l = 0, r = 0, defs = 0;
        int group = 0;
        uint32_t count = 0;
        if (!SafeNode(node, &l, &r, &group, &defs, &count)) { continue; }
        if (l) { stack.push_back(l); }
        if (r) { stack.push_back(r); }
        if (!defs || count > 0x10000) { continue; }
        for (uint32_t i = 0; i < count; ++i) {
            void* def = SafeDefAt(defs, i);
            if (!def) { continue; }
            ++walked;
            const int32_t id = static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(group + 2)) << 16) | i);
            void* back = nullptr;
            if (!SafeResolve(id, &back) || back != def) { ++refused; continue; }
            char nm[64];
            if (!SafeName(def, nm, sizeof(nm))) { continue; }
            const std::string name(nm);
            const auto bit = byName.find(name);
            if (bit != byName.end()) {   // another tier copy of a name already met
                if (bit->second >= 0) {
                    Item& it = g_all[bit->second];
                    if (it.nIds < kMaxTierIds) { it.ids[it.nIds++] = id; ++tierIds; }
                }
                continue;
            }
            const auto sit = g_scripts.find(name);
            if (sit == g_scripts.end()) { ++noScript; byName[name] = -1; continue; }
            const Script& s = sit->second;
            const int cat = Classify(name, s);
            if (cat < 0) { ++notOffered; byName[name] = -1; continue; }
            Item it{};
            it.ids[0] = id;
            it.nIds = 1;
            it.cat = static_cast<short>(cat);
            it.source = SourceOf(s.source);
            for (signed char c : s.blockColor) { if (c >= 0) { it.colors |= static_cast<unsigned char>(1u << c); } }
            strncpy_s(it.name, name.c_str(), _TRUNCATE);
            strncpy_s(it.mesh, (s.mesh.empty() ? s.invMesh : s.mesh).c_str(), _TRUNCATE);
            strncpy_s(it.ammoType, Lower(s.ammoType).c_str(), _TRUNCATE);
            strncpy_s(it.bullet, Lower(cat == kCatAmmo ? s.bulletId : s.defBullet).c_str(), _TRUNCATE);
            it.weaponKind = static_cast<short>(s.itemType == "ItemType_Bow" ? 1 : s.itemType == "ItemType_Crossbow" ? 2 : 0);
            byName[name] = static_cast<int>(g_all.size());
            g_all.push_back(it);
        }
    }
    // tier IDs ascending; block k <-> ID k only when the counts agree (else the colour is unknown and only the rarity bits pick it)
    long matched = 0;
    for (Item& it : g_all) {
        std::sort(it.ids, it.ids + it.nIds);
        const Script& s = g_scripts[it.name];
        const bool same = static_cast<int>(s.blockColor.size()) == it.nIds;
        if (same) { ++matched; }
        for (int k = 0; k < it.nIds; ++k) { it.idColor[k] = same ? s.blockColor[k] : static_cast<signed char>(-1); }
    }
    InterlockedExchange(&g_scanned, 1);
    for (const Item& it : g_all) {
        char tiers[96] = "";
        size_t o = 0;
        for (int k = 0; k < it.nIds && o + 12 < sizeof(tiers); ++k) {
            o += static_cast<size_t>(sprintf_s(tiers + o, sizeof(tiers) - o, "%s%d:%d", k ? "," : "", it.ids[k], it.idColor[k]));
        }
        ::dlvr::LogTo("dlvr_armory_items.log", "%s\t%s\t%s\t%s\ttiers %s%s%s", it.cat == kCatAmmo ? "(ammo)" : kCatNames[it.cat],
                      it.source == 0 ? "base" : it.source == 1 ? "event" : "DLC", it.mesh, it.name, tiers, it.bullet[0] ? "\tbullet " : "",
                      it.bullet);
    }
    SetStatus("item list read: %zu names (%ld definitions walked, %ld tier copies, %ld names' tiers matched to their colours, %ld "
              "without a script, %ld not offered, %ld IDs refused) - %s", g_all.size(), walked, tierIds, matched, noScript, notOffered,
              refused, g_scriptWhy);
    g_seenFilter = -1;   // the rack list is built from the new candidates
    Refilter();
}

bool AmmoFits(const Item& a, const Item& w)
{
    return (a.ammoType[0] && std::strcmp(a.ammoType, w.ammoType) == 0) || (a.bullet[0] && std::strcmp(a.bullet, w.bullet) == 0) ||
           (w.weaponKind == 1 && std::strstr(a.name, "arrow")) ||
           (w.weaponKind == 2 && (std::strstr(a.name, "crossbow") || std::strstr(a.name, "bolt")));
}

// g_all -> g_items through the filters, and the menu's counts.
void Refilter()
{
    const int src = static_cast<int>(g_filterSource), rar = static_cast<int>(g_filterRarity);
    std::vector<int> order(g_all.size());
    for (size_t i = 0; i < order.size(); ++i) { order[i] = static_cast<int>(i); }
    // base game first, then the lowest ID - the one kept for a model
    std::stable_sort(order.begin(), order.end(), [](int a, int b) {
        const Item& x = g_all[a];
        const Item& y = g_all[b];
        if (x.source != y.source) { return x.source < y.source; }
        const int rx = armory::ModelRank(Lower(x.name).c_str()), ry = armory::ModelRank(Lower(y.name).c_str());
        if (rx != ry) { return rx < ry; }   // the plain firecracker before the crafted ones
        return x.ids[0] < y.ids[0];
    });
    g_items.clear();
    std::vector<std::string> catMesh;
    for (int i : order) {
        const Item& it = g_all[i];
        if (it.source > src) { continue; }
        if (it.cat != kCatAmmo) {
            if (rar >= 0 && it.colors && !(it.colors & (1u << rar))) { continue; }
            if (rar >= 0 && !it.colors) { continue; }   // a weapon / item with no tier colours only shows under All
            const std::string key = std::to_string(it.cat) + "|" + Lower(it.mesh);
            if (std::find(catMesh.begin(), catMesh.end(), key) != catMesh.end()) { continue; }
            catMesh.push_back(key);
        }
        g_items.push_back(it);
    }
    LONG cnt[kArmoryCategoryCount] = {};
    for (const Item& it : g_items) { if (it.cat >= 0 && it.cat < kArmoryCategoryCount) { ++cnt[it.cat]; } }
    for (int c = 0; c < kArmoryCategoryCount; ++c) { InterlockedExchange(&g_count[c], cnt[c]); }
    for (int c = 0; c < kArmoryCategoryCount; ++c) {
        LONG n = 0;
        if (RangedCat(c)) {
            for (const Item& a : g_items) {
                if (a.cat != kCatAmmo) { continue; }
                for (const Item& w : g_items) { if (w.cat == c && AmmoFits(a, w)) { ++n; break; } }
            }
        }
        InterlockedExchange(&g_ammoCount[c], n);
    }
    LOG("[ARMORY] list for %s / %s: %zu of %zu names", kSourceNames[src < 0 ? 0 : src > 2 ? 2 : src],
        rar < 0 ? "all rarities" : kRarityNames[rar > 5 ? 5 : rar], g_items.size(), g_all.size());
}

// The ID and rarity a spawn uses: the selected rarity's tier (All = the item's best), its own ID when the tiers matched their colours.
void PickTier(const Item& it, int* id, int* rarity)
{
    const int want = static_cast<int>(g_filterRarity);
    int c = want;
    if (c < 0) { for (int k = 5; k >= 0; --k) { if (it.colors & (1u << k)) { c = k; break; } } }
    *rarity = c < 0 ? 0 : c;
    *id = it.ids[0];
    for (int k = 0; k < it.nIds; ++k) { if (it.idColor[k] == c) { *id = it.ids[k]; break; } }
}

// ---------------------------------------------------------------- the rack (game thread)
// DISPLAY MODELS: one engine model per mesh name, made the first time that mesh is wanted and reused after (test vest-17 re-meshed one
// pool and the engine kept showing the first meshes - Jay: "the floating armory model was still a pistol"). Bounded by the list size.
struct Cached { PromptModel vis; char mesh[96]; bool inUse; };
std::vector<Cached> g_cache;
constexpr size_t kCacheMax = 600;
void* g_cacheLevel = nullptr;

struct Slot {
    int item = -1;       // index in g_items
    int cache = -1;      // index in g_cache
    float m[12] = {};
    bool active = false, built = false, taken = false, hover[2] = { false, false };
    double at = -1.0;    // when its model set off (s); < 0 = it has arrived
    int left = 1;        // how many of it there still are
    bool next = false;   // the next one of it is on its way (a short one)
};
Slot g_slot[kSlots];
int g_nSlots = 0, g_buildAt = 0, g_rackCat = -1, g_built = 0, g_buildFail = 0;
float g_rackA[3] = {}, g_rackB[3] = {};      // the line the rack stands on
float g_flyDir[3] = {};                     // where it comes from: straight ahead of the player as the button was pressed
bool g_rackReal = false;                    // this rack is made of real items
uintptr_t g_rackPlayer = 0;
bool g_prevDown[2] = { false, false };

bool FeetOf(uintptr_t player, float out[3])
{
    if (!g_worldPos) { return false; }
    __try { return g_worldPos(reinterpret_cast<const void*>(player + kCtlObjOff), out) != nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

double NowS()
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
}

void Basis(const float r[3], const float f[3], const float p[3], float lean, float m[12])
{
    // columns: right, up, back (toward the viewer) - the item faces the viewer, its top leaning `lean` to the right
    const float s = std::sin(lean), c = std::cos(lean);
    m[0] = r[0] * c; m[1] = r[0] * s; m[2] = -f[0]; m[3] = p[0];
    m[4] = -s;       m[5] = c;        m[6] = 0.0f;  m[7] = p[1];
    m[8] = r[2] * c; m[9] = r[2] * s; m[10] = -f[2]; m[11] = p[2];
}

// A wall: its first column's place on the floor, the viewer's right along it, the way the viewer looks at it.
struct Wall { float o[3], r[3], f[3]; };
armory::Grid GridOf(int cat)
{
    if (cat == kArmory2HBlunt || cat == kArmory2HSharp || cat == kArmoryLegendary) { return armory::Melee(true); }
    if (cat == kArmory1HBlunt || cat == kArmory1HSharp) { return armory::Melee(false); }
    return armory::Plain(cat == kArmoryRifles || cat == kArmoryShotguns || cat == kArmoryBows);
}

// A model showing `mesh`, not in use by another slot: reused, else made. -1 = none could be had.
int AcquireModel(uintptr_t player, const char* mesh)
{
    void* level = nullptr;
    PromptModelPlayerLevel(reinterpret_cast<void*>(player), &level);
    if (level != g_cacheLevel) {   // a new level: the old models went with the old one
        g_cache.clear();
        g_cacheLevel = level;
    }
    for (size_t i = 0; i < g_cache.size(); ++i) {
        Cached& c = g_cache[i];
        if (c.inUse || _stricmp(c.mesh, mesh) != 0) { continue; }
        if (!PromptModelAlive(c.vis)) { c.vis = {}; c.mesh[0] = 0; continue; }
        c.inUse = true;
        return static_cast<int>(i);
    }
    if (g_cache.size() >= kCacheMax) {
        LOG("[ARMORY] *** %zu display models already made - '%s' not shown ***", g_cache.size(), mesh);
        return -1;
    }
    Cached c{};
    if (!PromptModelCreate(reinterpret_cast<void*>(player), mesh, c.vis)) { return -1; }
    strncpy_s(c.mesh, mesh, _TRUNCATE);
    c.inUse = true;
    g_cache.push_back(c);
    return static_cast<int>(g_cache.size() - 1);
}

void ReleaseModel(int i)
{
    if (i < 0 || i >= static_cast<int>(g_cache.size())) { return; }
    Cached& c = g_cache[i];
    if (c.vis.object && PromptModelAlive(c.vis)) { PromptModelSetVisible(c.vis, false); }
    c.inUse = false;
}

void HideAll()
{
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = g_slot[i];
        ReleaseModel(s.cache);
        s.cache = -1;
        s.active = s.built = s.taken = false;
        s.at = -1.0;
        s.left = 1;
        s.next = false;
        s.hover[0] = s.hover[1] = false;
        s.item = -1;
    }
    g_nSlots = g_buildAt = 0;
}

// physics fork test 2 (the player): crafting parts come in a stack like the throwables - grab one, the next comes in behind it
int StockOf(int cat) { return cat == kArmoryThrowExplosive || cat == kArmoryThrowOther || cat == kArmoryCrafting ? armory::kThrowStock : 1; }

void Close(const char* why)
{
    int left = 0, took = 0;
    for (int i = 0; i < g_nSlots; ++i) {
        if (!g_slot[i].active) { continue; }
        const Slot& s = g_slot[i];
        const int cat = s.item >= 0 && s.item < static_cast<int>(g_items.size()) ? g_items[s.item].cat : -1;
        took += StockOf(cat) - (s.taken ? 0 : s.left);
        if (!s.taken) { ++left; }
    }
    const bool was = g_rackOpen != 0;
    HideAll();
    InterlockedExchange(&g_rackOpen, 0);
    if (was) { SetStatus("armory closed (%s): %d taken, %d cleared (%zu display models kept hidden for reuse)", why, took, left, g_cache.size()); }
}

bool SafeItemContext(const unsigned char* data, uint32_t* out)
{
    __try { *out = *reinterpret_cast<const uint32_t*>(data + 0x28); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// A1b: the item's full condition, as the game reads it right after its own init (+BD605B): the embedded item at data +0x18, its
// vtable +0xA28 (the same call +6F3530 clamps with). 0 or less = an item without a condition (ammo, throwables).
float FullCondition(unsigned char* data)
{
    using MaxFn = float(__fastcall*)(void* self);
    __try {
        void* self = data + 0x18;
        void** vt = *reinterpret_cast<void***>(self);
        if (!vt) { return -1.0f; }
        return reinterpret_cast<MaxFn>(vt[0xA28 / sizeof(void*)])(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1.0f; }
}

// duraBack (optional): [0] the condition the item got (data +4 = the item's +0x44 once it is an InventoryItem: its ItemInfo is at +0x40),
// [1] the full condition (-1 = the item has none).
void* SpawnOne(uintptr_t player, int32_t id, int rarity, uint32_t* ctxBack, float* duraBack = nullptr)
{
    alignas(16) unsigned char data[0xC0] = {};
    void* obj = nullptr;
    __try {
        g_construct(data);
        int32_t v = id;
        // A1 (test 4, Jay: "every melee weapon from the armory is broken at once"): the context (127 << 3 | rarity) made every item at
        // level 127. Context 0 = the init draws the seed itself and clamps the level asked to the item's own GenLevelMin / GenLevelMax
        // (its vtable +0x188 / +0x190), then ORs the rarity in (the 8th argument).
        // A1b (test 5: "rarity 0, tier 1"): level 1 IS every item's top level - every item script says GenLevelMin(1) / GenLevelMax(1)
        // (1121 of them, none other), and the game's own call makes level 1 too. Items without the range used to keep 127; now all get 1.
        g_init(data, &v, 0u, nullptr, nullptr, nullptr, 1, static_cast<int32_t>(rarity & 7));
        // A1b: what was missing - the game's own item maker (+BD604F) follows the init with the item's full condition (+BD605B) and
        // +6F3530 (set it, re-pick the condition's ID). Ours stopped after the init, so the item kept whatever condition it had.
        const float full = FullCondition(data);
        if (full > 0.0f && g_condition) { g_condition(data, full, false); }
        if (duraBack) { duraBack[0] = *reinterpret_cast<const float*>(data + 4); duraBack[1] = full; }
        if (ctxBack && !SafeItemContext(data, ctxBack)) { *ctxBack = 0xFFFFFFFFu; }
        obj = g_spawn(data, reinterpret_cast<void*>(player), 6);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    return obj;
}

void Hang(const Wall& w, const armory::Grid& g, int i, int item)
{
    if (g_nSlots >= kSlots) { return; }
    const armory::Spot at = armory::At(g, i);
    const float p[3] = { w.o[0] + w.r[0] * at.x + w.f[0] * at.back, w.o[1] + at.y, w.o[2] + w.r[2] * at.x + w.f[2] * at.back };
    Slot& s = g_slot[g_nSlots++];
    s.item = item;
    s.left = StockOf(g_items[item].cat);
    Basis(w.r, w.f, p, g.lean, s.m);
    s.active = true;
}

// All categories: one after the other, always on the wall that is shorter so far. Returns the length of the longer one.
float PlanAll(const float feet[3], const float f[3], const float rr[3], int* items, int* ammo)
{
    std::vector<std::vector<int>> sect(kArmoryCategoryCount + 1);
    for (int k = 0; k < static_cast<int>(g_items.size()); ++k) {
        const int c = g_items[k].cat;
        if (c >= 0 && c < kArmoryCategoryCount) { sect[c].push_back(k); continue; }
        if (c != kCatAmmo) { continue; }
        for (const Item& w : g_items) { if (RangedCat(w.cat) && AmmoFits(g_items[k], w)) { sect[kArmoryCategoryCount].push_back(k); break; } }
    }
    *items = *ammo = 0;
    float used[2] = { kAisleStartM, kAisleStartM };
    for (int n = 0; n <= kArmoryCategoryCount; ++n) {   // the ammunition right behind the guns and bows
        const int c = n <= kArmoryBows ? n : n == kArmoryBows + 1 ? kArmoryCategoryCount : n - 1;
        const std::vector<int>& list = sect[c];
        if (list.empty()) { continue; }
        const armory::Grid g = GridOf(c);
        const int side = used[1] < used[0] ? 1 : 0;      // 0 = the wall on the right, 1 = on the left
        const float wide = static_cast<float>(armory::Cols(g, static_cast<int>(list.size())) - 1) * g.colW, out = side ? -kAisleHalfM : kAisleHalfM;
        Wall w{};
        // whoever faces the right wall has the way ahead on the left: its columns run back toward the start
        const float along = side ? used[side] : used[side] + wide;
        for (int k = 0; k < 3; ++k) {
            w.o[k] = feet[k] + f[k] * along + rr[k] * out;
            w.f[k] = side ? -rr[k] : rr[k];
            w.r[k] = side ? f[k] : -f[k];
        }
        for (int i = 0; i < static_cast<int>(list.size()); ++i) { Hang(w, g, i, list[i]); }
        (c == kArmoryCategoryCount ? *ammo : *items) += static_cast<int>(list.size());
        used[side] += wide + kSectionGapM;
    }
    return (used[0] > used[1] ? used[0] : used[1]) - kSectionGapM;
}

void Plan(uintptr_t player, int cat, int page)
{
    Close("a new category");
    const bool all = cat == kArmoryAll;
    float cam[12];
    unsigned age = 0;
    float feet[3] = {};
    const bool feetOk = FeetOf(player, feet);
    if (!CamHookGetRenderedViewMatrix(cam, &age) || !feetOk) {
        SetStatus("*** cannot place the rack - %s ***", feetOk ? "no camera frame yet" : "the player position is unreadable");
        return;
    }
    float f[3] = { -cam[2], 0.0f, -cam[10] };   // column 2 = back: forward is its negative, levelled
    const float fl = std::sqrt(f[0] * f[0] + f[2] * f[2]);
    if (fl < 1e-3f) { SetStatus("*** cannot place the rack - looking straight up or down; look ahead and try again ***"); return; }
    f[0] /= fl; f[2] /= fl;
    const float r[3] = { -f[2], 0.0f, f[0] };
    const float rs = (cam[0] * r[0] + cam[8] * r[2]) < 0.0f ? -1.0f : 1.0f;   // the camera's own right column decides the sign
    const float rr[3] = { r[0] * rs, 0.0f, r[2] * rs };
    g_nSlots = 0;
    int n = 0, na = 0, total = 0;
    if (all) {
        const float len = PlanAll(feet, f, rr, &n, &na);
        total = n;
        if (g_nSlots <= 0) { SetStatus("All categories: nothing to show with these filters"); return; }
        if (n + na > g_nSlots) { LOG("[ARMORY] *** only %d of %d things fit on the two walls ***", g_nSlots, n + na); }
        for (int k = 0; k < 3; ++k) { g_rackA[k] = feet[k]; g_rackB[k] = feet[k] + f[k] * len; }
        LOG("[ARMORY] two walls, %.1f m long, %.1f m apart", len, 2.0f * kAisleHalfM);
    } else {
        std::vector<int> list;
        int skip = page * kArmoryPageSize;
        for (int k = 0; k < static_cast<int>(g_items.size()); ++k) {
            if (g_items[k].cat != cat) { continue; }
            ++total;
            if (skip > 0) { --skip; continue; }
            if (static_cast<int>(list.size()) < kArmoryPageSize) { list.push_back(k); }
        }
        if (list.empty()) { SetStatus("%s: nothing on page %d (%d items with these filters)", kCatNames[cat], page + 1, total); return; }
        const armory::Grid g = GridOf(cat);
        n = static_cast<int>(list.size());
        const float half = 0.5f * static_cast<float>(armory::Cols(g, n) - 1) * g.colW;
        Wall w{};
        for (int k = 0; k < 3; ++k) {
            w.r[k] = rr[k];
            w.f[k] = f[k];
            w.o[k] = feet[k] + f[k] * kRackDistM - rr[k] * half;
            g_rackA[k] = w.o[k];
            g_rackB[k] = w.o[k] + rr[k] * 2.0f * half;
        }
        for (int i = 0; i < n; ++i) { Hang(w, g, i, list[i]); }
        if (RangedCat(cat)) {   // the ammo this page's weapons use, on a small rack to the right (2 columns)
            for (int k = 0; k < static_cast<int>(g_items.size()) && na < kMaxAmmoSlots; ++k) {
                const Item& a = g_items[k];
                if (a.cat != kCatAmmo) { continue; }
                bool fits = false;
                for (int w2 : list) { if (AmmoFits(a, g_items[w2])) { fits = true; break; } }
                if (!fits) { continue; }
                const int c = na % 2, row = na / 2;
                const float x = half + 0.6f + c * 0.3f, y = 1.5f - 0.25f * row;
                const float p[3] = { feet[0] + f[0] * kRackDistM + rr[0] * x, feet[1] + y, feet[2] + f[2] * kRackDistM + rr[2] * x };
                Slot& s = g_slot[g_nSlots++];
                s.item = k;
                Basis(rr, f, p, 0.0f, s.m);
                s.active = true;
                ++na;
            }
        }
    }
    g_rackReal = g_realMode != 0 && !all;   // hundreds of real things in the world at once: never
    for (int k = 0; k < 3; ++k) { g_flyDir[k] = f[k]; }
    g_rackCat = cat;
    g_rackPlayer = player;
    g_built = g_buildFail = 0;
    InterlockedExchange(&g_rackOpen, 1);
    const int rar = static_cast<int>(g_filterRarity);
    SetStatus("%s page %d: %d items + %d ammo (of %d) | %s, %s - %s", ArmoryCategoryName(cat), page + 1, n, na, total,
              kSourceNames[g_filterSource], rar < 0 ? "all rarities" : kRarityNames[rar],
              g_rackReal ? "REAL items (they stay)" : "display models: grab one to take it");
}

// The models on their way: straight in from far ahead, all in step, each one by its own clock.
void Fly()
{
    const bool all = g_rackCat == kArmoryAll;
    const double now = NowS(), dur = all ? kFlyAllS : kFlyS;
    const float from = all ? kFlyFromAllM : kFlyFromM;
    for (int i = 0; i < g_nSlots; ++i) {
        Slot& s = g_slot[i];
        if (s.at < 0.0 || !s.built || s.taken || s.cache < 0) { continue; }
        const float go = armory::ToGo(static_cast<float>((now - s.at) / (s.next ? armory::kNextS : dur))) * (s.next ? armory::kNextFromM : from);
        float m[12];
        std::memcpy(m, s.m, sizeof(m));
        for (int k = 0; k < 3; ++k) { m[4 * k + 3] += g_flyDir[k] * go; }
        PromptModelPlace(g_cache[s.cache].vis, m);
        if (go <= 0.0f) { s.at = -1.0; s.next = false; }
    }
}

void Build(uintptr_t player)
{
    const bool all = g_rackCat == kArmoryAll;
    for (int k = 0; k < (all ? kBuildPerTickAll : kBuildPerTick) && g_buildAt < g_nSlots; ++k) {
        Slot& s = g_slot[g_buildAt++];
        if (!s.active || s.item < 0) { continue; }
        const Item& it = g_items[s.item];
        if (g_rackReal) {
            int id = 0, rarity = 0;
            PickTier(it, &id, &rarity);
            uint32_t ctx = 0;
            void* obj = SpawnOne(player, id, it.cat == kCatAmmo ? 0 : rarity, &ctx);
            if (!obj) { LOG("[ARMORY] %s (%d): *** the spawn returned nothing / faulted ***", it.name, id); ++g_buildFail; continue; }
            LidPlaceWorldItem(obj, s.m, true);
            s.taken = true;   // a real item is the game's from here (never cleared)
            ++g_built;
            continue;
        }
        s.cache = AcquireModel(player, it.mesh);
        float far_[12];   // it sets off far ahead (Fly)
        std::memcpy(far_, s.m, sizeof(far_));
        for (int j = 0; j < 3; ++j) { far_[4 * j + 3] += g_flyDir[j] * (all ? kFlyFromAllM : kFlyFromM); }
        const bool ok = s.cache >= 0 && PromptModelPlace(g_cache[s.cache].vis, far_) && PromptModelSetVisible(g_cache[s.cache].vis, true);
        if (!ok) {
            ++g_buildFail;
            LOG("[ARMORY] %s: *** display model '%s' could not be made / placed - not on the rack ***", it.name, it.mesh);
            ReleaseModel(s.cache);
            s.cache = -1;
            s.active = false;
            continue;
        }
        s.built = true;
        s.at = NowS();
        ++g_built;
    }
    if (g_buildAt >= g_nSlots && g_nSlots > 0) {
        static int s_saidFor = -1;
        const int sig = g_rackCat * 100000 + g_nSlots * 100 + g_built;
        if (s_saidFor != sig) {
            s_saidFor = sig;
            LOG("[ARMORY] %s: %d on the rack%s | %zu display models exist", ArmoryCategoryName(g_rackCat), g_built,
                g_buildFail ? " - some failed (see above)" : "", g_cache.size());
        }
    }
}

void Grabs(uintptr_t player)
{
    for (int side = 0; side < 2; ++side) {
        float sq = 0.0f;
        const bool down = GetControllerSqueeze(side == 0 ? kRightHand : kLeftHand, sq) && sq >= 0.5f;
        const bool edge = down && !g_prevDown[side];
        g_prevDown[side] = down;
        float hw[3];
        if (!LidHandWorldPos(side, hw)) { continue; }
        int best = -1;
        float bestD = kGrabReachM;
        for (int i = 0; i < g_nSlots; ++i) {
            Slot& s = g_slot[i];
            if (!s.active || !s.built || s.taken || s.at >= 0.0) { s.hover[side] = false; continue; }   // (nor while it still flies)
            const float dx = hw[0] - s.m[3], dy = hw[1] - s.m[7], dz = hw[2] - s.m[11];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < bestD) { bestD = d; best = i; }
        }
        for (int i = 0; i < g_nSlots; ++i) {
            const bool now = i == best;
            if (now && !g_slot[i].hover[side]) { PulseController(side == 0 ? kRightHand : kLeftHand, 0.25f, 15); }
            g_slot[i].hover[side] = now;
        }
        if (!edge || best < 0) { continue; }
        Slot& s = g_slot[best];
        const Item& it = g_items[s.item];
        const char* hand = side == 0 ? "right" : "left";
        if (LidHandCarrying(side)) {
            LOG("[ARMORY] GRAB %s hand on %s: refused - the hand already carries an item", hand, it.name);
            PulseController(side == 0 ? kRightHand : kLeftHand, 0.9f, 25);
            continue;
        }
        if (WeaponCat(it.cat) && !FistSwapHandEmpty(player, side)) {
            LOG("[ARMORY] GRAB %s hand on %s: refused - the hand holds a weapon (empty it first)", hand, it.name);
            PulseController(side == 0 ? kRightHand : kLeftHand, 0.9f, 25);
            continue;
        }
        int id = 0, rarity = 0;
        PickTier(it, &id, &rarity);
        if (it.cat == kCatAmmo) { rarity = 0; }
        uint32_t ctx = 0;
        float dura[2] = { -1.0f, -1.0f };
        void* obj = SpawnOne(player, id, rarity, &ctx, dura);
        if (!obj) {
            LOG("[ARMORY] GRAB %s hand on %s (%d): *** the spawn returned nothing / faulted ***", hand, it.name, id);
            continue;
        }
        float m[12];
        std::memcpy(m, s.m, sizeof(m));
        m[3] = hw[0]; m[7] = hw[1]; m[11] = hw[2];
        const int placed = LidPlaceWorldItem(obj, m, true);
        LidHandForceTake(side, obj);
        if (--s.left > 0) {   // the next one of it comes in from right behind
            s.at = NowS();
            s.next = true;
            s.hover[0] = s.hover[1] = false;
            float back[12];
            std::memcpy(back, s.m, sizeof(back));
            for (int j = 0; j < 3; ++j) { back[4 * j + 3] += g_flyDir[j] * armory::kNextFromM; }
            if (s.cache >= 0) { PromptModelPlace(g_cache[s.cache].vis, back); }
            LOG("[ARMORY] %s: %d of %d left", it.name, s.left, StockOf(it.cat));
        } else {
            if (s.cache >= 0) { PromptModelSetVisible(g_cache[s.cache].vis, false); }
            s.taken = true;
        }
        char cls[96] = {};
        RttiClassNameOf(reinterpret_cast<uintptr_t>(obj), cls, sizeof(cls));
        LOG("[ARMORY] GRAB %s hand: %s '%s' (%s) id %d of %d tier(s), asked rarity %d (%s) -> the game's item context %08X (rarity %u, "
            "level %u), durability %.2f of %.2f, model %s -> real %s %p at the hand (%s) -> handed to lidhand", hand,
            it.cat == kCatAmmo ? "(ammo)" : kCatNames[it.cat], it.name, it.source == 0 ? "base" : it.source == 1 ? "event" : "DLC", id,
            it.nIds, rarity, kRarityNames[rarity], ctx, ctx == 0xFFFFFFFFu ? 0u : (ctx & 7u) % 6u, ctx == 0xFFFFFFFFu ? 0u : (ctx >> 3) & 0x7Fu,
            dura[0], dura[1], it.mesh, cls[0] ? cls : "(no RTTI)", obj,
            placed == 2 ? "placed, physics off" : placed == 1 ? "placed, physics still on" : "*** not placed ***");
    }
}

}  // namespace

const char* ArmoryCategoryName(int cat) { return cat >= 0 && cat < kArmoryCategoryCount ? kCatNames[cat] : cat == kArmoryAll ? "All categories" : "?"; }
int ArmoryCategoryItems(int cat)
{
    if (cat == kArmoryAll && g_scanned == 1) {
        int n = 0;
        for (int c = 0; c < kArmoryCategoryCount; ++c) { n += static_cast<int>(g_count[c]); }
        return n;
    }
    if (cat < 0 || cat >= kArmoryCategoryCount || g_scanned != 1) { return -1; }
    return static_cast<int>(g_count[cat]);
}
int ArmoryCategoryAmmo(int cat)
{
    if (cat < 0 || cat >= kArmoryCategoryCount || g_scanned != 1) { return -1; }
    return static_cast<int>(g_ammoCount[cat]);
}
void ArmoryRequestSpawn(int cat, int page)
{
    InterlockedExchange(&g_reqCat, cat);
    InterlockedExchange(&g_reqPage, page);
    InterlockedIncrement(&g_reqSeq);
}
void ArmoryRequestClose() { InterlockedIncrement(&g_closeSeq); }
void ArmoryRequestRescan() { InterlockedIncrement(&g_rescanSeq); }
void ArmorySetRealItems(bool real) { InterlockedExchange(&g_realMode, real ? 1 : 0); }
bool ArmoryRealItems() { return g_realMode != 0; }
bool ArmoryRackOpen() { return g_rackOpen != 0; }
int ArmorySource() { return static_cast<int>(g_filterSource); }
void ArmorySetSource(int s) { InterlockedExchange(&g_filterSource, s < 0 ? 0 : s > 2 ? 2 : s); InterlockedIncrement(&g_filterSeq); }
const char* ArmorySourceName(int s) { return kSourceNames[s < 0 ? 0 : s > 2 ? 2 : s]; }
int ArmoryRarity() { return static_cast<int>(g_filterRarity); }
void ArmorySetRarity(int r) { InterlockedExchange(&g_filterRarity, r < -1 ? -1 : r > 5 ? 5 : r); InterlockedIncrement(&g_filterSeq); }
const char* ArmoryRarityName(int r) { return r < 0 ? "All rarities" : kRarityNames[r > 5 ? 5 : r]; }
void ArmoryStatus(char* out, int n)
{
    AcquireSRWLockShared(&g_statusLock);
    strncpy_s(out, static_cast<size_t>(n), g_status, _TRUNCATE);
    ReleaseSRWLockShared(&g_statusLock);
}

void* ArmoryGive(uintptr_t player, int side, const char* name, const float m[12], const char** why)
{
    const char* dummy = nullptr;
    if (!why) { why = &dummy; }
    if (!player || side < 0 || side > 1 || !name || !m) { *why = "bad arguments"; return nullptr; }
    if (!CheatsAllowedNow()) { *why = "single player only"; return nullptr; }
    if (!Resolve() || g_scanned != 1) { *why = "the item list is not read"; return nullptr; }
    if (LidHandCarrying(side) || !FistSwapHandEmpty(player, side)) { *why = "the hand is not empty"; return nullptr; }
    const Item* it = nullptr;
    for (const Item& x : g_all) { if (!std::strcmp(x.name, name)) { it = &x; break; } }
    if (!it || it->nIds < 1) { *why = "no such item"; return nullptr; }
    uint32_t ctx = 0;
    void* obj = SpawnOne(player, it->ids[0], it->idColor[0] > 0 ? it->idColor[0] : 0, &ctx);
    if (!obj) { *why = "the spawn returned nothing / faulted"; return nullptr; }
    const int placed = LidPlaceWorldItem(obj, m, true);
    LidHandForceTake(side, obj);
    LOG("[ARMORY] GIVE %s hand: '%s' id %d -> %p (%s) -> handed to lidhand", side == 0 ? "right" : "left", it->name, it->ids[0], obj,
        placed == 2 ? "placed, physics off" : placed == 1 ? "placed, physics still on" : "*** not placed ***");
    *why = "";
    return obj;
}

void ArmoryTick(uintptr_t player)
{
    if (!player) { return; }
    const LONG rs = InterlockedCompareExchange(&g_rescanSeq, 0, 0);
    const LONG rq = InterlockedCompareExchange(&g_reqSeq, 0, 0);
    const LONG cs = InterlockedCompareExchange(&g_closeSeq, 0, 0);
    const LONG fs = InterlockedCompareExchange(&g_filterSeq, 0, 0);
    if (g_scanned == 1 && rs == g_seenRescan && rq == g_seenSeq && cs == g_seenClose && fs == g_seenFilter && !g_rackOpen) { return; }
    if (!Resolve()) { g_seenSeq = rq; g_seenRescan = rs; g_seenClose = cs; return; }
    if (cs != g_seenClose) { g_seenClose = cs; Close("Close pressed"); }
    if (g_rackOpen && player != g_rackPlayer) { Close("the player changed (a load)"); }
    if (rs != g_seenRescan) { g_seenRescan = rs; InterlockedExchange(&g_scanned, 0); }
    if (g_scanned != 1) {
        if (g_scriptState == 0) { return; }   // the scripts are still being read
        if (g_scriptState < 0) {
            static bool s_said = false;
            if (!s_said) { s_said = true; SetStatus("*** the item scripts could not be read (%s) - no armory ***", g_scriptWhy); }
            g_seenSeq = rq;
            return;
        }
        static ULONGLONG s_last = 0;
        const ULONGLONG now = GetTickCount64();
        if (now - s_last < 2000) { return; }
        s_last = now;
        Scan();
        g_seenFilter = fs;
        if (g_scanned != 1) { return; }
    }
    if (fs != g_seenFilter) {   // a filter changed: the list again; an open rack is closed (its slots index the old list)
        g_seenFilter = fs;
        Close("a filter changed");
        Refilter();
    }
    if (rq != g_seenSeq) {
        g_seenSeq = rq;
        const int cat = static_cast<int>(g_reqCat), page = static_cast<int>(g_reqPage);
        if (!CheatsAllowedNow()) {
            SetStatus("the armory is single-player only");
        } else if (cat >= 0 && cat <= kArmoryAll) {
            Plan(player, cat, page < 0 ? 0 : page);
        }
    }
    if (!g_rackOpen) { return; }
    Build(player);
    if (!g_rackReal) {
        Fly();
        Grabs(player);
    }
    float feet[3];
    if (FeetOf(player, feet) && armory::Away(feet, g_rackA, g_rackB) > (g_rackCat == kArmoryAll ? kWalkAwayAllM : kWalkAwayM)) { Close("you walked away"); }
    if (g_rackReal && g_buildAt >= g_nSlots) { InterlockedExchange(&g_rackOpen, 0); g_nSlots = 0; }   // real items: nothing to keep
}

}  // namespace dlvr
