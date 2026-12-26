// propcatalog_logic.h - THE PROP CATALOGUE: what each world prop weighs in real life, where its weight sits, what it is made of, and
// how hard a person can throw it. Pure (no engine calls) - tests/propcatalog_logic_test.cpp.
//
// Jay 2026-12-13: "A barrel should have the same weight and feel that a barrel identical to it in real life will have. A hand held
// propane tank that is full of propane is not very light ... it's not realistic to throw it across the map." Every prop the index
// finds gets its real mass written into the ENGINE's body (IPhBody::SetMass), so the game's own physics - a zombie running into it, a
// blast, a fall, our hands - all push the same real weight.
//
// The game's own masses are density x collision volume with made-up densities (chunk_objects_syntax.def: CARTON_BOX_DENSITY 5,
// WOODEN_BOX_DENSITY 50, METAL_BOX_DENSITY 200 kg/m3 ...) - a road sign came out at 7 kg, a crate at whatever its box gave.
//
// REFERENCE WEIGHTS (looked up 2026-12-13; the rest are standard catalogue figures):
//   55 gal steel drum, empty ............ 16-25 kg (most ~20)          - drum guides / McMaster listings
//   55 gal HDPE plastic drum, empty ..... 20-28 lb (~10-11 kg)         - Uline S-9945, Eagle, Labelmaster listings
//   20 lb propane tank .................. tare 17-18 lb, full 34-38 lb (~17 kg) - pickhvac, learnmetrics, AmeriGas
//   8x8x16 cored concrete block ......... 28-38 lb (~16 kg); solid 50-55 lb - Lowe's, engineerfix
//   28 in traffic cone .................. 7 lb (3.2 kg), 10 lb highway  - Mutual Industries / Safety Sign listings
//   48x40 wooden pallet ................. 39-42 lb (~18 kg)            - Uline H-1218 / H-1260 / H-750
//   U-channel sign post ................. 1.12-2 lb/ft (10 ft ~ 9 kg) + a 30 in aluminium sign ~3 kg - DOT / Safety Sign
//   20 L steel jerry can ................ 3.8-4.4 kg empty, ~19 kg full of petrol (0.74 kg/L) - BCF, Manutan listings
//   10 lb ABC fire extinguisher ......... 17-19 lb total (~8 kg)       - Kidde, Buckeye listings
//   passenger car tyre, no rim .......... 20-25 lb (~10 kg)            - TIA 2021 average
//   10 ft concrete Jersey barrier ....... ~4,000 lb (1,800 kg)          - 48barriers, United Rentals
//   27 in CRT television ................ 77-110 lb (~37 kg)           - Toshiba 27A14 / 27A45, Sony KV-27FS120 specs
//   94 lb bag of Portland cement, 5 gal water jug 19 kg, FIFA ball 0.41-0.45 kg, clay brick ~2.3 kg, car battery ~18 kg.
#pragma once
#include <cmath>
#include <cstddef>

namespace propcat {

enum class Mat : unsigned char { Unknown, Wood, Metal, Plastic, Cardboard, Glass, Concrete, Rubber, Cloth, Ceramic, Paper };

inline const char* MatName(Mat m)
{
    switch (m) {
    case Mat::Wood: return "wood";
    case Mat::Metal: return "metal";
    case Mat::Plastic: return "plastic";
    case Mat::Cardboard: return "cardboard";
    case Mat::Glass: return "glass";
    case Mat::Concrete: return "concrete";
    case Mat::Rubber: return "rubber";
    case Mat::Cloth: return "cloth";
    case Mat::Ceramic: return "ceramic";
    case Mat::Paper: return "paper";
    default: return "unknown";
    }
}

// One kind of prop. `key` matches whole underscore-separated tokens of the mesh name ("barrel" matches barrel_a and burning_barrel, never
// doublebarrel; "traffic_cone" needs both tokens in a row). The FIRST row that matches wins - specific rows sit above generic ones.
struct Spec {
    const char* key;
    float kg;          // the real mass as the prop is found (full / empty as `note` says)
    float refVol;      // m3 of the local box the real one has (0 = no size scaling): a bigger or smaller mesh of the kind scales with its volume
    float comUp;       // the centre of mass along the prop's local up (y), as a fraction of its half-height: -0.6 = low (a cone's rubber
                       // base, a tank's liquid), +0.2 = high (a sign on its post). 0 = the middle.
    Mat mat;
    const char* note;
};

// The table. Masses: see the reference list above; "~" rows are catalogue estimates of the everyday object.
inline const Spec kSpecs[] = {
    // ---- containers of liquid and gas: heavy for their size, weight low in them ----
    { "propane", 17.0f, 0.040f, -0.25f, Mat::Metal, "20 lb tank, full" },
    { "gas_bottle", 17.0f, 0.040f, -0.25f, Mat::Metal, "20 lb propane tank, full" },
    { "gas_tank", 17.0f, 0.040f, -0.25f, Mat::Metal, "20 lb propane tank, full" },
    { "gascanister", 17.0f, 0.040f, -0.25f, Mat::Metal, "propane tank, full" },
    { "gas_cylinder", 60.0f, 0.060f, -0.10f, Mat::Metal, "~ tall industrial cylinder" },
    { "oxygen", 60.0f, 0.060f, -0.10f, Mat::Metal, "~ tall industrial cylinder" },
    { "jerry", 19.0f, 0.030f, -0.30f, Mat::Metal, "20 L steel jerry can, full of petrol" },
    { "canister", 19.0f, 0.030f, -0.30f, Mat::Metal, "20 L can, full" },
    { "gas_can", 16.0f, 0.030f, -0.30f, Mat::Plastic, "20 L plastic fuel can, full" },
    { "fire_extinguisher", 8.0f, 0.012f, -0.10f, Mat::Metal, "10 lb ABC, full" },
    { "extinguisher", 8.0f, 0.012f, -0.10f, Mat::Metal, "10 lb ABC, full" },
    { "water_dispenser", 34.0f, 0.0f, 0.30f, Mat::Plastic, "~ cooler + a full 5 gal jug on top" },
    { "barrel_toxic", 230.0f, 0.30f, -0.15f, Mat::Metal, "55 gal steel drum, sealed and full" },
    { "tntbarrel", 120.0f, 0.30f, -0.10f, Mat::Metal, "~ drum, part full" },
    { "barrel_plastic", 10.5f, 0.30f, 0.0f, Mat::Plastic, "55 gal HDPE drum, empty" },
    { "burning_barrel", 24.0f, 0.30f, -0.30f, Mat::Metal, "55 gal steel drum, ash and wood in the bottom" },
    { "barrel", 20.0f, 0.30f, 0.0f, Mat::Metal, "55 gal steel drum, empty" },
    { "bucket", 1.2f, 0.020f, -0.10f, Mat::Plastic, "~ 5 gal bucket, empty" },
    { "bottle_crate", 8.0f, 0.0f, 0.0f, Mat::Plastic, "~ crate of glass bottles" },
    { "bottle", 0.45f, 0.0f, -0.20f, Mat::Glass, "~ glass bottle" },
    { "molotov", 0.9f, 0.0f, -0.30f, Mat::Glass, "~ bottle of fuel" },
    { "coffee_can", 0.5f, 0.0f, 0.0f, Mat::Metal, "~ food tin" },
    { "can", 0.4f, 0.0f, 0.0f, Mat::Metal, "~ food / drink can" },

    // ---- masonry and building material ----
    { "barricade_concrete_block", 1800.0f, 0.0f, -0.20f, Mat::Concrete, "10 ft Jersey barrier" },
    { "jersey", 1800.0f, 0.0f, -0.20f, Mat::Concrete, "10 ft Jersey barrier" },
    { "concrete_tube", 900.0f, 0.0f, 0.0f, Mat::Concrete, "~ concrete pipe section" },
    { "cinder", 16.0f, 0.0149f, 0.0f, Mat::Concrete, "8x8x16 cored block" },
    { "cinderblock", 16.0f, 0.0149f, 0.0f, Mat::Concrete, "8x8x16 cored block" },
    { "concrete_block", 16.0f, 0.0149f, 0.0f, Mat::Concrete, "8x8x16 cored block" },
    { "brick", 2.3f, 0.0016f, 0.0f, Mat::Ceramic, "~ clay brick" },
    { "cement_bag", 42.6f, 0.030f, -0.10f, Mat::Paper, "94 lb bag of Portland cement" },
    { "pallet", 18.0f, 0.13f, 0.0f, Mat::Wood, "48x40 wooden pallet" },
    { "plank", 4.0f, 0.0f, 0.0f, Mat::Wood, "~ 2x4, 8 ft" },
    { "planks", 12.0f, 0.0f, 0.0f, Mat::Wood, "~ a few planks" },
    { "pipe", 6.0f, 0.0f, 0.0f, Mat::Metal, "~ steel pipe length" },

    // ---- street furniture ----
    { "traffic_cone", 3.2f, 0.030f, -0.60f, Mat::Rubber, "28 in cone (7 lb)" },
    { "cone", 3.2f, 0.030f, -0.60f, Mat::Rubber, "28 in cone (7 lb)" },
    { "road_sign", 12.0f, 0.0f, 0.20f, Mat::Metal, "10 ft U-channel post (2 lb/ft) + a 30 in aluminium sign" },
    { "sign_pole", 12.0f, 0.0f, 0.20f, Mat::Metal, "post + sign" },
    { "caution_sign", 2.5f, 0.0f, -0.20f, Mat::Plastic, "~ folding floor sign" },
    { "sign", 3.0f, 0.0f, 0.0f, Mat::Metal, "~ loose aluminium sign" },
    { "tire", 10.0f, 0.10f, 0.0f, Mat::Rubber, "car tyre, no rim (TIA 2021)" },
    { "tyre", 10.0f, 0.10f, 0.0f, Mat::Rubber, "car tyre, no rim (TIA 2021)" },
    { "bicycle_wheel", 1.8f, 0.0f, 0.0f, Mat::Metal, "~ bicycle wheel" },
    { "wheel", 20.0f, 0.10f, 0.0f, Mat::Rubber, "~ tyre on a steel rim" },
    { "bicycle", 14.0f, 0.0f, 0.0f, Mat::Metal, "~ steel bicycle" },
    { "bike", 14.0f, 0.0f, 0.0f, Mat::Metal, "~ steel bicycle" },
    { "bench_park", 50.0f, 0.0f, 0.0f, Mat::Wood, "~ park bench" },
    { "garbage_bag", 6.0f, 0.08f, -0.30f, Mat::Plastic, "~ full bin bag" },
    { "trash_bag", 6.0f, 0.08f, -0.30f, Mat::Plastic, "~ full bin bag" },
    { "dumpster", 400.0f, 0.0f, -0.20f, Mat::Metal, "~ 2 yd steel dumpster" },
    { "trash_bin", 12.0f, 0.0f, -0.20f, Mat::Plastic, "~ wheelie bin, part full" },
    { "trashcan", 8.0f, 0.0f, -0.20f, Mat::Metal, "~ metal bin" },
    { "car_battery", 18.0f, 0.0f, 0.0f, Mat::Plastic, "lead-acid car battery" },
    { "battery", 18.0f, 0.0f, 0.0f, Mat::Plastic, "~ lead-acid battery" },
    { "generator_big", 1500.0f, 0.0f, -0.20f, Mat::Metal, "~ trailer generator" },
    { "generator", 50.0f, 0.0f, -0.20f, Mat::Metal, "~ portable generator" },

    // ---- boxes and crates (scaled by size: a box twice the volume weighs twice) ----
    { "ammunition_supplies_box", 14.0f, 0.012f, 0.0f, Mat::Metal, "~ steel ammo can, full" },
    { "toolbox", 7.0f, 0.012f, -0.10f, Mat::Metal, "~ steel toolbox with tools" },
    { "metal_box", 25.0f, 0.10f, 0.0f, Mat::Metal, "~ steel box" },
    { "carton", 2.0f, 0.050f, 0.0f, Mat::Cardboard, "~ cardboard box, light contents" },
    { "cardboard", 2.0f, 0.050f, 0.0f, Mat::Cardboard, "~ cardboard box, light contents" },
    { "box_plastic", 2.0f, 0.050f, 0.0f, Mat::Plastic, "~ plastic tote" },
    { "crate_destr", 25.0f, 0.25f, 0.0f, Mat::Wood, "~ wooden crate" },
    { "crate", 15.0f, 0.25f, 0.0f, Mat::Wood, "~ wooden crate, empty" },
    { "wooden_box", 15.0f, 0.25f, 0.0f, Mat::Wood, "~ wooden crate, empty" },
    { "small_box", 3.0f, 0.020f, 0.0f, Mat::Wood, "~ small wooden box" },
    { "suitcase", 15.0f, 0.08f, 0.0f, Mat::Cloth, "~ packed suitcase" },
    { "suitcases", 30.0f, 0.0f, 0.0f, Mat::Cloth, "~ two packed suitcases" },
    { "basket", 1.0f, 0.0f, 0.0f, Mat::Wood, "~ wicker basket" },
    { "hay_cube", 23.0f, 0.10f, 0.0f, Mat::Cloth, "~ small square bale (50 lb)" },
    { "sack", 25.0f, 0.0f, -0.10f, Mat::Cloth, "~ sack of grain" },

    // ---- furniture ----
    { "chair_office", 15.0f, 0.0f, -0.30f, Mat::Plastic, "~ office chair" },
    { "office_chair", 15.0f, 0.0f, -0.30f, Mat::Plastic, "~ office chair" },
    { "chair_folding", 4.0f, 0.0f, 0.0f, Mat::Metal, "~ folding metal chair" },
    { "chair_aluminium", 3.5f, 0.0f, 0.0f, Mat::Metal, "~ aluminium patio chair" },
    { "chair_rattan", 5.0f, 0.0f, 0.0f, Mat::Wood, "~ rattan chair" },
    { "chair_plastic", 2.5f, 0.0f, 0.0f, Mat::Plastic, "~ monobloc chair" },
    { "armchair", 30.0f, 0.0f, -0.10f, Mat::Cloth, "~ upholstered armchair" },
    { "chair", 6.0f, 0.0f, 0.0f, Mat::Wood, "~ wooden chair" },
    { "stool", 3.0f, 0.0f, 0.0f, Mat::Wood, "~ stool" },
    { "cafe_table", 15.0f, 0.0f, -0.30f, Mat::Metal, "~ bistro table (cast base)" },
    { "table", 25.0f, 0.0f, 0.10f, Mat::Wood, "~ wooden table" },
    { "mattress", 25.0f, 0.0f, 0.0f, Mat::Cloth, "~ single mattress" },
    { "pillow", 0.6f, 0.0f, 0.0f, Mat::Cloth, "~ pillow" },
    { "shelf", 20.0f, 0.0f, 0.0f, Mat::Metal, "~ shelving unit" },
    { "cabinet", 35.0f, 0.0f, 0.0f, Mat::Metal, "~ filing cabinet, empty" },
    { "cart", 25.0f, 0.0f, -0.20f, Mat::Metal, "~ trolley / cart" },
    { "stroller", 8.0f, 0.0f, 0.0f, Mat::Metal, "~ pushchair" },

    // ---- lamps and electricals ----
    { "lab_lamp", 3.0f, 0.0f, -0.40f, Mat::Metal, "~ desk / lab lamp, weighted base" },
    { "alarm_lamp", 1.0f, 0.0f, 0.0f, Mat::Metal, "~ beacon light" },
    { "floor_lamp", 5.0f, 0.0f, -0.60f, Mat::Metal, "~ floor lamp, heavy base" },
    { "lamp", 3.0f, 0.0f, -0.40f, Mat::Metal, "~ lamp, weighted base" },
    { "lantern", 1.2f, 0.0f, -0.20f, Mat::Metal, "~ lantern" },
    { "candle", 0.2f, 0.0f, 0.0f, Mat::Unknown, "~ candle" },
    { "tv_led", 12.0f, 0.0f, 0.0f, Mat::Plastic, "~ flat-screen TV" },
    { "tv", 37.0f, 0.0f, 0.0f, Mat::Glass, "27 in CRT television" },
    { "monitor", 15.0f, 0.0f, 0.0f, Mat::Glass, "~ CRT monitor" },
    { "computer", 9.0f, 0.0f, 0.0f, Mat::Metal, "~ desktop tower" },
    { "microwave", 13.0f, 0.0f, 0.0f, Mat::Metal, "~ microwave oven" },
    { "fridge", 70.0f, 0.0f, 0.0f, Mat::Metal, "~ fridge, empty" },
    { "radio", 2.0f, 0.0f, 0.0f, Mat::Plastic, "~ radio" },
    { "typewriter", 7.0f, 0.0f, 0.0f, Mat::Metal, "~ typewriter" },
    { "fan", 5.0f, 0.0f, -0.40f, Mat::Plastic, "~ pedestal fan" },
    { "vending_machine", 300.0f, 0.0f, -0.10f, Mat::Metal, "~ vending machine, stocked" },
    { "atm", 400.0f, 0.0f, -0.20f, Mat::Metal, "~ ATM" },
    { "bench_grinder", 10.0f, 0.0f, 0.0f, Mat::Metal, "~ bench grinder" },

    // ---- small clutter ----
    { "books", 5.0f, 0.0f, 0.0f, Mat::Paper, "~ a stack of books" },
    { "book", 0.5f, 0.0f, 0.0f, Mat::Paper, "~ book" },
    { "binder", 0.5f, 0.0f, 0.0f, Mat::Paper, "~ binder" },
    { "clipboard", 0.3f, 0.0f, 0.0f, Mat::Wood, "~ clipboard" },
    { "newspaper", 0.3f, 0.0f, 0.0f, Mat::Paper, "~ newspaper" },
    { "papers", 0.2f, 0.0f, 0.0f, Mat::Paper, "~ papers" },
    { "pottery", 3.0f, 0.0f, 0.0f, Mat::Ceramic, "~ clay pot" },
    { "vase", 2.0f, 0.0f, 0.0f, Mat::Ceramic, "~ vase" },
    { "wase", 8.0f, 0.0f, 0.0f, Mat::Ceramic, "~ large museum vase" },
    { "pot", 2.0f, 0.0f, 0.0f, Mat::Ceramic, "~ pot" },
    { "soccerball", 0.43f, 0.0f, 0.0f, Mat::Rubber, "FIFA ball (410-450 g)" },
    { "beach_ball", 0.1f, 0.0f, 0.0f, Mat::Plastic, "~ beach ball" },
    { "ball", 0.43f, 0.0f, 0.0f, Mat::Rubber, "~ ball" },
    { "helmet", 1.4f, 0.0f, 0.0f, Mat::Plastic, "~ helmet" },
    { "skull", 0.9f, 0.0f, 0.0f, Mat::Ceramic, "~ human skull" },
    { "binoculars", 0.8f, 0.0f, 0.0f, Mat::Metal, "~ binoculars" },
    { "phone", 0.2f, 0.0f, 0.0f, Mat::Plastic, "~ phone" },
    { "keyboard", 1.0f, 0.0f, 0.0f, Mat::Plastic, "~ keyboard" },
    { "guitar", 3.5f, 0.0f, 0.0f, Mat::Wood, "~ guitar" },
    { "cup", 0.3f, 0.0f, 0.0f, Mat::Ceramic, "~ mug" },
    { "plate", 0.5f, 0.0f, 0.0f, Mat::Ceramic, "~ plate" },
    { "toy", 0.5f, 0.0f, 0.0f, Mat::Plastic, "~ toy" },
};
constexpr size_t kSpecCount = sizeof(kSpecs) / sizeof(kSpecs[0]);

// Effective densities (kg / m3 of the BOUNDING BOX, not of the material - a box is mostly air) for a prop no row names: only from a
// material word in its name. 0 = do not guess (the engine's own mass stays).
inline float BoxDensityOf(Mat m)
{
    switch (m) {
    case Mat::Wood: return 60.0f;        // a hollow wooden crate (an empty 0.25 m3 crate ~15 kg)
    case Mat::Metal: return 150.0f;      // sheet-metal boxes / housings
    case Mat::Plastic: return 40.0f;
    case Mat::Cardboard: return 40.0f;   // a box with light contents (2 kg / 0.05 m3)
    case Mat::Glass: return 300.0f;
    case Mat::Concrete: return 1070.0f;  // a cored block (16 kg in a 0.0149 m3 box)
    case Mat::Ceramic: return 600.0f;
    default: return 0.0f;
    }
}

// the material a name's words suggest (for the fallback) - whole tokens, as Match
inline Mat MatFromWords(const char* name);

// ---- name matching ----
inline char Lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
inline bool TokEnd(char c) { return c == 0 || c == '_' || c == '.' || (c >= '0' && c <= '9'); }

// does `key` occur in `name` starting at a token start and ending at a token end? (case-insensitive)
inline bool HasToken(const char* name, const char* key)
{
    if (!name || !key || !*key) { return false; }
    for (const char* s = name; *s; ++s) {
        if (s != name && s[-1] != '_' && !(s[-1] >= '0' && s[-1] <= '9')) { continue; }
        size_t i = 0;
        while (key[i] && s[i] && Lower(s[i]) == key[i]) { ++i; }
        if (!key[i] && TokEnd(Lower(s[i]))) { return true; }
    }
    return false;
}

// the row for a mesh name (null = none)
inline const Spec* Match(const char* mesh)
{
    if (!mesh || !*mesh) { return nullptr; }
    for (size_t k = 0; k < kSpecCount; ++k) {
        if (HasToken(mesh, kSpecs[k].key)) { return &kSpecs[k]; }
    }
    return nullptr;
}

inline Mat MatFromWords(const char* name)
{
    struct W { const char* w; Mat m; };
    static const W kWords[] = { { "wood", Mat::Wood }, { "wooden", Mat::Wood }, { "metal", Mat::Metal }, { "steel", Mat::Metal },
                                { "rust", Mat::Metal }, { "zinc", Mat::Metal }, { "plastic", Mat::Plastic }, { "carton", Mat::Cardboard },
                                { "glass", Mat::Glass }, { "concrete", Mat::Concrete }, { "stone", Mat::Concrete } };
    for (const W& w : kWords) {
        if (HasToken(name, w.w)) { return w.m; }
    }
    return Mat::Unknown;
}

// ---- the answer for one prop ----
struct Real {
    bool known = false;      // false: leave the engine's mass alone
    float kg = 0.0f;
    float comUp = 0.0f;      // fraction of the half-height
    Mat mat = Mat::Unknown;
    const char* note = "";
    const char* key = "";    // the row that matched ("" = the material fallback)
};

inline float Volume(const float lmn[3], const float lmx[3])
{
    return std::fabs((lmx[0] - lmn[0]) * (lmx[1] - lmn[1]) * (lmx[2] - lmn[2]));
}

// mesh name + the prop's local box -> its real mass. A row with refVol scales with the mesh's volume (clamped x0.4..x2.5 - a
// mesh much bigger or smaller than the kind is still that kind, not a different object); a name with only a material word gets that
// material's box density; anything else stays unknown.
inline Real RealOf(const char* mesh, const float lmn[3], const float lmx[3])
{
    Real r;
    const float vol = Volume(lmn, lmx);
    if (const Spec* s = Match(mesh)) {
        float kg = s->kg;
        if (s->refVol > 0.0f && vol > 1e-6f) {
            float k = vol / s->refVol;
            k = k < 0.4f ? 0.4f : (k > 2.5f ? 2.5f : k);
            kg *= k;
        }
        r.known = true;
        r.kg = kg;
        r.comUp = s->comUp;
        r.mat = s->mat;
        r.note = s->note;
        r.key = s->key;
        return r;
    }
    const Mat m = MatFromWords(mesh);
    const float d = BoxDensityOf(m);
    if (d > 0.0f && vol > 1e-6f) {
        float kg = d * vol;
        kg = kg < 0.1f ? 0.1f : (kg > 2000.0f ? 2000.0f : kg);
        r.known = true;
        r.kg = kg;
        r.mat = m;
        r.note = "from its material and size";
    }
    return r;
}

// ---- what a person can do with it ----
// The fastest a person can throw a mass (m/s): the arm's own effective mass shares the hand's speed with the load, v = vHand * mArm /
// (mArm + m). vHand 25 m/s, mArm 3 kg: a 0.43 kg ball 21.9 m/s, a 7.26 kg shot 7.3 m/s (a fit adult's put), the 17 kg propane tank 3.8 m/s
// (it lands about a metre and a half away), a 16 kg cinder block 3.9 m/s.
constexpr float kHandMaxMps = 25.0f;
constexpr float kArmKg = 3.0f;
inline float ThrowSpeedCap(float kg, bool twoHands = false)
{
    if (!(kg > 0.0f)) { return kHandMaxMps; }
    const float arm = twoHands ? 2.0f * kArmKg : kArmKg;
    return kHandMaxMps * arm / (arm + kg);
}

// How it can be held: one hand up to 25 kg (a packed suitcase), two hands up to 60, above that only pushed, tipped, rolled or dragged.
enum class Hold : unsigned char { OneHand, TwoHands, PushOnly };
inline Hold HoldOf(float kg) { return kg <= 25.0f ? Hold::OneHand : (kg <= 60.0f ? Hold::TwoHands : Hold::PushOnly); }
inline const char* HoldName(Hold h) { return h == Hold::OneHand ? "one hand" : h == Hold::TwoHands ? "two hands" : "push / tip / roll only"; }

// The energy a falling prop lands with (J) from height h (m): m g h. A 16 kg block from 2 m: 314 J. Skull fracture needs roughly 40-70 J
// delivered over a small area - impact.cpp turns this into damage.
inline float DropEnergyJ(float kg, float hM) { return kg * 9.81f * (hM > 0.0f ? hM : 0.0f); }

}  // namespace propcat
