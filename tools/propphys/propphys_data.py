# propphys_data.py - the AUTHORED half of the physical PROP inventory (Jay 2026-12-13: "A barrel should have the same weight and feel
# that a barrel identical to it in real life will have. A hand held propane tank that is full of propane is not very light ... it's
# not realistic to throw it across the map." Charter: docs/plans/2026-12-13-props-department-charter.md).
#
# gen_propphys.py joins this with the GAME's data (its prop presets, physics configs and every mesh in its packs) and writes
# src/ovr2xr/propphys_table.inc + docs/prop-physics-inventory.md.
#
# UNITS: kilograms, metres, kg/m3. A prop's LOCAL BOX is its mesh's bounding box, y up. Positions inside it are FRACTIONS 0..1 of the
# box on each axis (0.5, 0.5, 0.5 = the middle; y 0 = the bottom).
#
# CONFIDENCE: "measured" = a real product listing / standard, cited in `source`; "catalogue" = a standard everyday figure;
# "estimate" = a guess (the label starts with "~"). Never invent a citation.

# ---------------------------------------------------------------------------------------------------------------------------------
# MATERIALS - the SAME columns as MATERIALS in tools/weaponphys/weaponphys_data.py (branch physics-weapons):
#   name | density kg/m3 | hardness 0..1 | edgeMax (keenest edge it holds, 0 = never sharp) | retention | restitution |
#   friction (against a hand) | game surface (data/enums/surface_id.def) | brittle (shatters / crumbles) | note
# SHARED_MATERIALS are copied from the weapons file with the SAME names and numbers (gen_propphys.py checks them against that file when
# the branch is there - a mismatch is an error). Never change one here; ask WEAPONS.
SHARED_MATERIALS = [
    ("steel_blade",      7850, 1.00, 1.00,  1.00, 0.45, 0.35, "Metal",       0, "hardened carbon / stainless blade steel"),
    ("steel_mild",       7850, 0.55, 0.45,  0.40, 0.40, 0.40, "Metal",       0, "mild steel: pipe, rebar, crowbar, wrench, nails"),
    ("steel_tool",       7850, 0.85, 0.70,  0.80, 0.35, 0.40, "Metal",       0, "forged tool steel: hammer / sledge / pick / axe heads"),
    ("cast_iron",        7200, 0.60, 0.10,  0.30, 0.20, 0.40, "Metal",       1, "cast iron: frying pan, old weights"),
    ("aluminium",        2700, 0.25, 0.25,  0.20, 0.35, 0.40, "Metal",       0, "aluminium: bats, golf shafts"),
    ("brass",            8500, 0.30, 0.15,  0.20, 0.30, 0.40, "Metal",       0, "brass / bronze fittings, knuckles"),
    ("copper_wire",      8900, 0.15, 0.00,  0.00, 0.10, 0.50, "Metal",       0, "copper wire / power cable"),
    ("wood_hard",         750, 0.12, 0.08,  0.05, 0.50, 0.60, "Wood",        0, "ash / hickory / oak: handles, bats, hafts"),
    ("wood_soft",         450, 0.06, 0.05,  0.03, 0.40, 0.60, "Wood",        0, "pine / branch / plank / log"),
    ("rubber",           1150, 0.02, 0.00,  0.00, 0.70, 0.95, "Rubber",      0, "rubber handle / grip sleeve"),
    ("leather",           900, 0.03, 0.00,  0.00, 0.20, 0.80, "Flexible",    0, "leather wrap / sheath / strap"),
    ("cord_wrap",         600, 0.02, 0.00,  0.00, 0.15, 0.85, "Flexible",    0, "paracord / cloth / string wrap"),
    ("tape_wrap",        1200, 0.02, 0.00,  0.00, 0.20, 0.75, "Flexible",    0, "duct tape wrap"),
    ("polymer",          1300, 0.10, 0.05,  0.05, 0.40, 0.60, "Plastic",     0, "nylon / polymer: gun frames, grips, baton, tubes"),
    ("polymer_light",     950, 0.05, 0.00,  0.00, 0.50, 0.60, "Plastic",     0, "light plastic: toys, hockey blade, cone"),
    ("concrete",         2400, 0.45, 0.00,  0.00, 0.10, 0.70, "Stone",       1, "concrete chunk (rebar club)"),
    ("stone",            2600, 0.55, 0.20,  0.10, 0.15, 0.60, "Stone",       1, "rock / stone"),
    ("ceramic",          2300, 0.50, 0.00,  0.00, 0.10, 0.50, "Stone",       1, "ceramic / plaster / garden gnome"),
    ("bone",             1900, 0.30, 0.30,  0.20, 0.30, 0.55, "Stone",       1, "bone / skull"),
    ("glass",            2500, 0.55, 0.60,  0.05, 0.05, 0.30, "Glass",       1, "glass"),
    ("cloth",             400, 0.01, 0.00,  0.00, 0.05, 0.80, "Flexible",    0, "gauze / rag / soft toy"),
    ("electronics",      2000, 0.15, 0.00,  0.00, 0.20, 0.50, "Plastic",     0, "batteries / circuit boards / housings"),
    ("energy",            500, 0.00, 0.00,  0.00, 0.00, 0.00, "Fire",        0, "a magic / energy effect volume (no real mass)"),
]

# The materials props need beyond the weapons list. Same columns. A liquid / gas is a CONTENTS material: it adds mass and moves the
# centre of mass, it is never a surface the hand touches.
PROP_MATERIALS = [
    ("steel_sheet",      7850, 0.40, 0.30,  0.20, 0.40, 0.40, "Metal",       0, "thin sheet steel: drums, cans, lockers, car panels (a torn edge cuts)"),
    ("wood_plywood",      600, 0.07, 0.04,  0.03, 0.40, 0.60, "Wood",        0, "plywood / chipboard / pallet boards"),
    ("cardboard",         250, 0.01, 0.00,  0.00, 0.05, 0.70, "Flexible",    0, "corrugated cardboard (the board itself)"),
    ("paper",             800, 0.01, 0.00,  0.00, 0.05, 0.60, "Flexible",    0, "paper: books, newspapers, sack walls"),
    ("foam",               30, 0.00, 0.00,  0.00, 0.30, 0.80, "Flexible",    0, "upholstery / mattress foam"),
    ("fabric_upholstery", 300, 0.01, 0.00,  0.00, 0.10, 0.80, "Flexible",    0, "upholstered seats, sofas, mattresses (fabric + padding)"),
    ("plaster",          1200, 0.20, 0.00,  0.00, 0.05, 0.50, "Stone",       1, "plaster / gypsum: statues, busts"),
    ("polymer_hdpe",      950, 0.06, 0.00,  0.00, 0.45, 0.55, "Plastic",     0, "HDPE / polypropylene: drums, crates, bins, jerry cans, chairs"),
    ("safety_glass",     2500, 0.50, 0.15,  0.05, 0.05, 0.30, "Glass",       1, "tempered glass: shatters into blunt cubes (TV fronts, car windows)"),
    ("glass_crt",        3000, 0.55, 0.50,  0.05, 0.05, 0.30, "Glass",       1, "leaded CRT tube glass (heavy, implodes)"),
    ("straw",             130, 0.00, 0.00,  0.00, 0.10, 0.80, "Flexible",    0, "baled hay / straw"),
    ("lead_acid",        2800, 0.10, 0.00,  0.00, 0.15, 0.50, "Plastic",     0, "lead-acid battery cells in a plastic case"),
    ("liquid_water",     1000, 0.00, 0.00,  0.00, 0.00, 0.00, "Water",       0, "water (contents)"),
    ("liquid_fuel",       740, 0.00, 0.00,  0.00, 0.00, 0.00, "Water",       0, "petrol / diesel (contents); 0.71-0.77 kg/L"),
    ("liquid_chem",      1100, 0.00, 0.00,  0.00, 0.00, 0.00, "Water",       0, "industrial chemicals / oil sludge (contents)"),
    ("gas_pressurised",   500, 0.00, 0.00,  0.00, 0.00, 0.00, "Unknown",     0, "liquefied propane / butane under pressure (contents); 0.49-0.51 kg/L"),
    ("powder",           1440, 0.00, 0.00,  0.00, 0.00, 0.00, "Sand",        0, "cement / sand / flour / grain (contents)"),
    ("ash",               600, 0.00, 0.00,  0.00, 0.00, 0.00, "Ground",      0, "ash and charred wood (contents)"),
]

# ---------------------------------------------------------------------------------------------------------------------------------
# PROP CLASSES (charter 3.2): loose = picked up in one hand | carry = two hands | heavy = push / tip / roll only | fixed = never moves
# (wall-mounted, bolted) | breakable = breaks rather than moves | vehicle_part
CLASSES = ["loose", "carry", "heavy", "fixed", "breakable", "vehicle_part"]
SHAPES = ["box", "cylinder", "sphere", "capsule", "panel"]
FILLS = ["none", "empty", "part", "full"]
# FLAGS (prop and part): handle = a grab point | pierceable = a blade sticks in it | hazard = a bare hand gets cut (nails, broken glass,
# spikes) | breakable | flammable | explosive | leaks (when holed) | conductive | rolls | stackable | sharp = a cutting part (Jay: "sharpness
# belongs to parts" - a spiked barrel cuts with its spikes, its shell is blunt) | keep_engine_mass = the prop keeps the GAME's mass (plan P0.3:
# when a real weight breaks something the game relies on - an explosive barrel, a quest object to push - flag the family here, never a code
# exception; its other data still applies)
FLAGS = ["handle", "pierceable", "hazard", "breakable", "flammable", "explosive", "leaks", "conductive", "rolls", "stackable", "sharp",
         "keep_engine_mass"]
ROLES = ["shell", "lid", "base", "handle", "leg", "seat", "back", "top", "panel", "screen", "wheel", "spike", "nail", "contents", "post",
         "sign", "frame", "door", "body", "valve", "cap", "drawer", "shade", "cable"]
CONFIDENCE = ["measured", "catalogue", "estimate"]

# NEVER PROPS (test 29, MAIN: "exclude doors from props entirely"): a game class starting with one of these, or a mesh name holding one of
# these words, is never a prop - not indexed, no real weight, not counted in coverage. Doors swing on hinges the game animates.
NEVER_CLASSES = ["Door"]          # DoorDI, Door, ...
NEVER_WORDS = ["door", "doors", "gate", "gates"]
# THE GAME'S THROWN WEAPONS IN FLIGHT (test 30, MAIN: grenade 'wn_petard_a', dynamite 'wn_dynamite_a' and smoke 'smoke_granade_static' showed
# as UNLISTED, class Grenade). They are the game's own projectiles: its throw arc, fuse and blast are tuned to the engine's masses, and the
# hand throws them through throwable.cpp, not as props. Never props - an exact game class (fistswap.cpp kLiveVt's live-projectile list).
THROWN_CLASSES = ["Grenade", "MolotovCocktail", "Mine", "ProximityGrenade", "PoisonBomb", "DeveloperGrenade"]
# LOOT (test 31, MAIN: 'drugs.msh' BodyContainer is loot, not a prop): what a body drops to be searched. Never props - exact class.
LOOT_CLASSES = ["BodyContainer"]

# STATIC CLUTTER MADE PHYSICAL (test 32 plan, Jay's decision "both halves"): the families whose placed STATIC copies (simple objects) the
# game's swap list does not name - or names only for another skin - get our own declarations (tools/propphys/clutter/dlvr_clutter.scr,
# spliced into the game's dynamic_objects_settings*.scr by make_clutter.py at packaging). A declared mesh + skin becomes a PhysicsObject
# when one of CLUTTER_REASON's reasons happens to it - and on a hand's squeeze (heavyprop forces the swap). Tyres first, then chairs,
# tables, bins, buckets, drums, crates and boxes. Never a mesh name holding one of CLUTTER_SKIP_WORDS (a stack or pile is many props).
CLUTTER_FAMILIES = ["tyre", "chair_wood", "chair_folding", "chair_plastic", "chair_office", "chair_aluminium", "chair_rattan", "stool",
                    "table_wood", "table_cafe", "table_plastic", "bin_street", "bin_wheelie", "bucket_plastic", "bucket_metal",
                    "drum_steel_empty", "drum_hdpe_empty", "crate_wood", "crate_plastic", "crate_small", "crate_fruit", "box_cardboard",
                    "basket", "toolbox", "cooler_box", "jerry_can_steel_full",
                    # c1: where the corrected meshes went. The list is FROZEN (clutter/approved.tsv): this only decides what gen_propphys.py proposes
                    "drum_wood_empty", "drum_wood_lying", "barrel_wood_broken", "rope_coil", "gas_can_plastic_full", "bucket_wood", "produce_heap",
                    "toolbox_plastic", "carton_stack", "chair_timber", "table_low", "dvd_case", "bin_lid", "bin_steel", "steel_flap", "bin_office", "table_top_board",
                    "table_leg_steel", "office_panel_metal", "table_school", "chair_upholstered", "stool_steel", "steel_grille",
                    # i2: where the meshes went whose size rule had hit its stop
                    "box_cardboard_small", "box_cardboard_big", "carton_crushed", "cardboard_flat", "cardboard_pile", "crate_wood_small", "crate_plank_closed",
                    "crate_plank_open", "crate_pile", "crate_wood_big", "hay_block", "crate_plastic_lid", "crate_plastic_big", "fish_heap", "bin_steel_small",
                    "air_compressor", "toolbox_plastic_empty", "toolbox_plastic_big", "case_powertool", "tyre_pile"]
CLUTTER_SKIP_WORDS = ["stack", "stacks", "pile", "piles", "group", "set", "broken", "wreck", "burned", "burnt", "destr", "destro", "debris",
                      "part", "parts", "lod", "big", "huge", "quest", "paper", "decal", "dlc_quest"]
# LOOT CONTAINERS (MAIN 2026-12-15, from tools/worldlist): the game declares these mesh + skin pairs as Container / ComplexContainer (searched for
# loot). Our PhysicsObject line could take their loot away, so they are left to the game until a test shows otherwise.
CLUTTER_SKIP_PAIRS = {
    ("basket_b", "basket"), ("basket_b", "decorative"), ("basket_b", "old"), ("basket_c", "basket"), ("basket_c", "decorative"),
    ("basket_c", "old"), ("garbage_can_a_open", "default"), ("garbage_can_a_open", "full_of_garbage"), ("office_trash_bin", "default"),
    ("office_trash_bin", "trash"), ("park_trash_bin_a", "default"), ("park_trash_bin_a", "trash"), ("tools_box_a", "default"),
    ("trash_bin_a", "trash"), ("trash_can_c", "trash"),
}
# MAIN'S RULINGS ON THE LIST (2026-12-15, c4): {(mesh, skin): why}. The world list shows the reason, so a pair can come back later.
CLUTTER_RULED_OUT = {}
for _why, _pairs in (
    ("taken off our list: 480 kg and up, no hand moves it", "trash_container_a_new:default trash_container_a_top:default trash_container_b_bags:bluebag "
     "trash_container_b_bags:default furniture_table_b:default furniture_table_c_stone:default furniture_table_d_stone:default treasure_table:default"),
    ("taken off our list: a garbage heap is not one object", "trash_stock_a:default ot_garbage_container_a_trash:default"),
    ("not added to our list (MAIN, c4)", "dvd_a:default dvd_movie_closed:default dvd_movie_closed:dvd_a dvd_movie_closed:dvd_b dvd_movie_closed:dvd_c "
     "dvd_movie_closed:dvd_d dvd_movie_closed:dvd_e dvd_movie_closed:dvd_f dvd_movie_closed:mothers_day_quest dvd_movie_open:default"),
):
    for _p in _pairs.split(): CLUTTER_RULED_OUT[tuple(_p.split(":"))] = _why
CLUTTER_KEEP = {("operation_table_a", "default"): "80 kg: it can be shoved (MAIN, c4)",
                ("brick_a", "default"): "Jay, test 15: the concrete block; only The Following's list has it (P14)"}      # on the list although its family is not a clutter family
# shot | player | vehicle | melee | explosion | ai (not spawn: that would swap every copy at level load)
CLUTTER_REASON = 1 | 2 | 4 | 16 | 32 | 128
# GAME CLASSES THAT KEEP THE ENGINE'S MASS (plan P0.3; test 29: an ExplodingObject gas cylinder written to 140 kg flew off its own blast at
# 8.1 m/s as a 140 kg missile). The game carries, throws and launches these itself (explodingobject.pre: m_IsCarriable, m_PhysicsEffectRatio),
# tuned to its own masses. Their family data (parts, material, hold) still applies; only the engine's mass is left alone.
KEEP_ENGINE_CLASSES = ["ExplodingObject"]

# THE GAME'S BLASTS (data/presets/explodingobject.pre, Data0.pak): family -> (the game's preset, blast range m, m_PhysicsEffectRatio).
# Test 29: a red barrel's blast woke no prop - the blast was guessed from two gibs it threw. When an explosive prop of one of these families
# vanishes, its blast is centred on it with the game's own range and strength (heavyprop.cpp BlastTick).
GAME_BLASTS = {
    "drum_explosive":     ("ExplosiveBarrel", 8.0, 1.5),
    "gas_cylinder_game":  ("GasCylinderBig", 6.0, 1.25),     # GasCylinderSmall is 4.0 / 1.0; the meshes do not say which preset they use
    "extinguisher_10lb":  ("FireExtinguisher", 4.0, 1.0),
    "item_explosive":     ("HR_Carriable_Explosive", 4.5, 1.05),
    "propane_20lb_full":  ("Type (the default)", 5.0, 1.0),
}
# an ExplodingObject whose family has no row above: the preset's defaults (PresetDef "Type": m_BlastRange 5, m_PhysicsEffectRatio 1)
GAME_BLAST_DEFAULT = ("Type (the default)", 5.0, 1.0)

# SOURCES (cited once, referred to by key)
SOURCES = {
    "drum_steel":   "55 gal steel drum 16-25 kg empty, most ~20 kg - drum guides; McMaster-Carr 55 gal steel drums (mcmaster.com/products/drums/capacity~55-gal)",
    "drum_hdpe":    "55 gal HDPE drum 20.4-28 lb empty (Labelmaster 20.4 lb, Greif via US Plastic 21.05 lb, Uline S-9945 22-25 lb, Eagle 23.5 lb)",
    "propane20":    "20 lb propane cylinder: tare 16.5-18.5 lb, full 34-38 lb (pickhvac.com propane tank weight; learnmetrics; NIST SP 2200-01 on tare)",
    "cmu8":         "8x8x16 cored concrete block 28-38 lb (Lowe's listing min 38 lb; engineerfix.com 28-36 lb dry); solid 50-55 lb",
    "cmu12":        "12x8x16 hollow concrete block 52 lb / 23.5 kg (gambrick.com); about 50 lb normal weight, 27 lb lightweight (masonrymagazine.com 2024-01-31)",
    "cone28":       "28 in traffic cone 7 lb standard, 10 lb highway (Mutual Industries 17721-28-7; Safety Sign 19163 / 19164)",
    "pallet":       "48x40 GMA wooden pallet 39-42 lb (Uline H-1218 42 lb, H-1260 40 lb, H-750 40 lb)",
    "signpost":     "U-channel sign post 1.12-2 lb/ft (Compliance Signs CS313682; 10 ft NMC P10GV 20 lb); 30 in aluminium sign ~6-7 lb",
    "jerry20":      "20 L steel jerry can 3.8-4.4 kg empty (BCF 118910 4.3 kg; Manutan 4 kg); petrol 0.71-0.77 kg/L",
    "ext10":        "10 lb ABC extinguisher 17-19 lb total (Kidde weight table; Buckeye 10 lb short ABC listing 17.55 lb shipping)",
    "compressor50": "50 l wheeled belt-drive air compressor, 2.5 hp: Stanley 50 kg, 0.93 x 0.40 x 0.72 m (mygenerator.com.au, costco.com.au); ABAC A29B 50 49 kg (sgs-engineering.com)",
    "toolbox26":    "26 in plastic tool box, 66 x 28 x 32 cm: 3.1 kg (Stanley STST82976-1, wickes.co.uk), 2.7 kg (Stanley, rs-online.com 555-618)",
    "tyre":         "passenger tyre 20-25 lb without rim (Tire Industry Association 2021 average 25 lb)",
    "jersey":       "10 ft concrete Jersey barrier 3,800-4,450 lb (48barriers 4,000-4,400 lb; United Rentals 3,800 lb; Belson JBSE-10 4,450 lb)",
    "crt27":        "27 in CRT TV 77-110 lb (Toshiba 27A14 80.5 lb, 27A45 81.6 lb; Sony KV-27FS120 109 lb)",
    "cement94":     "Portland cement bag 94 lb (US standard sack, ASTM C150 sack weight)",
    "ball_fifa":    "FIFA size 5 ball 410-450 g (FIFA Quality Programme)",
    "brick":        "standard modular clay brick ~2.0-2.7 kg (Brick Industry Association modular 3-5/8 x 2-1/4 x 7-5/8 in)",
    "cart212":      "212 L wire shopping trolley, child seat, 125 mm castors, 1148 x 648 x 1046 mm: 26.6 kg empty, 248 kg load (Wanzl ELX212, meinex.de listing)",
    "birdcage":     "birdcage luggage cart 48 x 24 x 72 in: 150 lb, others 140-165 lb (Forbes Industries 2437, 2428, 2423, 2419)",
    "janitor":      "3-shelf janitor cart with bag 46 x 21.75 x 38.4 in: 22.5 kg (Rubbermaid 6173, commercialrubbermaid.com.au; a US listing says 36 lb)",
    "pram":         "a full pram with its carrycot 10-15 kg (babytraveluk.co.uk guide); one carrycot 4.6 kg (Vardo)",
    "carbattery":   "group 24 lead-acid car battery ~16-20 kg",
}

# ---------------------------------------------------------------------------------------------------------------------------------
# PART: role, material, region (x0, y0, z0, x1, y1, z1 fractions of the local box), share of the prop's mass (shares are normalised),
# flags, name.
def P(role, mat, region=(0, 0, 0, 1, 1, 1), share=1.0, flags=(), name=None):
    assert role in ROLES and all(f in FLAGS for f in flags), (role, flags)
    assert len(region) == 6 and all(0.0 <= v <= 1.0 for v in region), region
    return dict(role=role, mat=mat, region=tuple(float(v) for v in region), share=float(share), flags=tuple(flags), name=name or role)

# MESH PINS (F2, PHYSICS 2026-12-15): a mesh whose name says one thing and whose material another. {mesh: (family, the evidence)} - the
# exact mesh only, before any token. Evidence = the surface id the game's own material carries (the [SURFACE] log line; check_log.py lists
# every mesh whose id disagrees with its family).
MESH_PINS = {
    "barrel_b": ("drum_hdpe_empty", "test 40: surface 0x0D = Plastic (barrel_a: 0x11 = Metal)"),
    # the c1 corrections are added at the end of this file (pin)
}

# CLASS PINS (MAIN 2026-12-15): the same mesh is another thing when the game places it as another class. {(mesh, class): (family, evidence)}.
# The exact mesh and class. A pinned object gets the family's real mass even if its class is in KEEP_ENGINE_CLASSES.
CLASS_PINS = {
    ("barrel_a", "ExplodingObject"): ("drum_explosive", "the red barrel is barrel_a, skin 'color5 red', placed 264 times as ExplodingObject "
                                      "(tools/worldlist); the engine gives barrel_a about 10 kg, lighter than an empty one"),
}

FAMILIES = {}
def fam(key, label, tokens, kg, parts, cls=None, fill="none", contents=None, shape="box", roll=None, com=(0.5, 0.5, 0.5), refVol=0.0,
        flags=(), breaks=None, source="", conf="estimate", hold=None, note=""):
    """tokens: whole-token patterns of the mesh name (see HasToken in propphys_logic.h); kg: the whole prop as found (contents
    included); contents: (material, kg) inside it; roll: 'x' / 'y' / 'z' the axis it rolls about; com: the centre of mass as box
    fractions; refVol: m3 of the real one's local box (meshes of the kind scale their mass by volume, x0.4..x2.5); hold: override the
    hold derived from kg, with a reason in note."""
    assert key not in FAMILIES, key
    assert conf in CONFIDENCE and fill in FILLS and shape in SHAPES and (roll in (None, "x", "y", "z"))
    assert all(f in FLAGS for f in flags), flags
    assert conf != "measured" or source, key
    assert conf != "estimate" or label.startswith("~"), key
    if cls is None:
        cls = "loose" if kg <= 25.0 else ("carry" if kg <= 60.0 else "heavy")
    assert cls in CLASSES, cls
    FAMILIES[key] = dict(key=key, label=label, tokens=tuple(tokens), kg=float(kg), parts=parts, cls=cls, fill=fill, contents=contents,
                         shape=shape, roll=roll, com=tuple(float(c) for c in com), refVol=float(refVol), flags=tuple(flags), breaks=breaks,
                         source=SOURCES.get(source, source), conf=conf, hold=hold, note=note)

# =================================================================================================================================
# CONTAINERS
# =================================================================================================================================
fam("drum_steel_empty", "55 gal steel drum, empty (open or rusty)", ["barrel", "oil_barrel", "drum"], 20.0, [
    P("shell", "steel_sheet", (0, 0.04, 0, 1, 0.96, 1), 0.82, ("pierceable",), "drum wall (rolling hoops)"),
    P("base", "steel_sheet", (0, 0, 0, 1, 0.04, 1), 0.09),
    P("lid", "steel_sheet", (0, 0.96, 0, 1, 1, 1), 0.09, ("handle",), "top rim (the chime is a grip)"),
], shape="cylinder", roll="y", flags=("rolls", "conductive", "pierceable", "stackable"), source="drum_steel", conf="measured",
   note="no size scaling (Jay 2026-12-15: empty steel barrels are the light ones): the game's drums are drawn oversized, x2.5 made them 50 kg")
fam("drum_toxic", "55 gal steel drum with a chemical label, empty", ["barrel_toxic", "toxic_barrel", "chemical_barrel"], 20.0, [
    P("shell", "steel_sheet", (0, 0.04, 0, 1, 0.96, 1), 0.82, ("pierceable",)),
    P("base", "steel_sheet", (0, 0, 0, 1, 0.04, 1), 0.09),
    P("lid", "steel_sheet", (0, 0.96, 0, 1, 1, 1), 0.09, ("handle",)),
], shape="cylinder", roll="y", flags=("rolls", "conductive", "pierceable", "stackable"), source="drum_steel", conf="measured",
   note="Jay 2026-12-15: only the red explosive barrels are full, every other barrel is an empty one (was 230 kg, sealed and full)")
fam("drum_explosive", "~ red explosive drum (game hazard), part full of fuel", ["tntbarrel", "barrel_red", "explosive_barrel",
                                                                                 "barrel_explosive", "gas_barrel"], 120.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.17, ("pierceable",)),
    P("contents", "liquid_fuel", (0.02, 0.02, 0.02, 0.98, 0.55, 0.98), 0.83, ("leaks",)),
], cls="heavy", fill="part", contents=("liquid_fuel", 100.0), shape="cylinder", roll="y", com=(0.5, 0.32, 0.5),
   flags=("rolls", "explosive", "flammable", "leaks"), conf="estimate",
   note="the heavy barrel (Jay 2026-12-15); keeps the game's explosion, only its mass is real; no size scaling, like the empty drum")
fam("drum_hdpe_empty", "55 gal plastic (HDPE) drum, empty", ["barrel_plastic", "plastic_barrel", "drum_plastic"], 10.5, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 1, 1), 1.0, ("pierceable",)),
], shape="cylinder", roll="y", flags=("rolls", "pierceable", "stackable"), source="drum_hdpe", conf="measured",
   note="no size scaling (F2): the game's drums are drawn oversized (barrel_b 0.87 x 1.25 x 0.86 m against 0.61 x 0.61 x 0.89 real) - "
        "a 55 gal drum still weighs 10.5 kg")
fam("drum_burning", "~ 55 gal steel drum used as a fire barrel (ash and wood in the bottom)", ["burning_barrel", "barrel_fire",
                                                                                              "fire_barrel"], 26.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.77, ("pierceable",)),
    P("contents", "ash", (0.03, 0.02, 0.03, 0.97, 0.25, 0.97), 0.23),
], fill="part", contents=("ash", 6.0), shape="cylinder", roll="y", com=(0.5, 0.40, 0.5), flags=("rolls", "conductive"),
   conf="estimate", note="20 kg drum (drum_steel) + ~6 kg ash")
fam("propane_20lb_full", "20 lb propane cylinder, full", ["propane", "propane_tank", "gas_bottle", "gas_tank", "gascanister",
                                                          "gas_canister", "lpg"], 17.0, [
    P("shell", "steel_mild", (0, 0.06, 0, 1, 0.82, 1), 0.40, (), "welded steel cylinder"),
    P("base", "steel_mild", (0.1, 0, 0.1, 0.9, 0.06, 0.9), 0.04, (), "foot ring"),
    P("handle", "steel_mild", (0.1, 0.82, 0.1, 0.9, 1, 0.9), 0.06, ("handle",), "collar (the carry handle)"),
    P("valve", "brass", (0.38, 0.82, 0.38, 0.62, 0.95, 0.62), 0.03),
    P("contents", "gas_pressurised", (0.03, 0.06, 0.03, 0.97, 0.62, 0.97), 0.47, ("leaks",), "~8 kg liquid propane"),
], fill="full", contents=("gas_pressurised", 8.0), shape="cylinder", roll="y", com=(0.5, 0.36, 0.5), refVol=0.040,
   flags=("explosive", "flammable", "leaks", "conductive", "rolls", "handle"), source="propane20", conf="measured",
   note="one hand by the collar; ThrowSpeedCap(17 kg) = 3.8 m/s - a lob of a metre and a half, never across the map")
fam("gas_cylinder_game", "~ portable LPG gas cylinder (the game's carriable explosive), full", ["gas_cylinder"], 24.0, [
    P("shell", "steel_mild", (0, 0.05, 0, 1, 0.85, 1), 0.48),
    P("base", "steel_mild", (0.1, 0, 0.1, 0.9, 0.05, 0.9), 0.04),
    P("handle", "steel_mild", (0.15, 0.85, 0.15, 0.85, 1, 0.85), 0.03, ("handle",), "valve guard (the carry handle)"),
    P("contents", "gas_pressurised", (0.03, 0.05, 0.03, 0.97, 0.70, 0.97), 0.45, ("leaks",), "~11 kg LPG"),
], fill="full", contents=("gas_pressurised", 11.0), shape="cylinder", roll="y", com=(0.5, 0.38, 0.5),
   flags=("explosive", "flammable", "leaks", "rolls", "handle", "keep_engine_mass"), conf="estimate",
   note="an ExplodingObject: the game carries, throws and blasts it at its own mass (keep_engine_mass); ~11 kg LPG bottle, ~13 kg tare")
fam("gas_cylinder_tall", "~ tall industrial gas cylinder (oxygen / acetylene), full", ["oxygen", "acetylene",
                                                                                       "oxygen_tank", "welding_tank"], 60.0, [
    P("shell", "steel_mild", (0, 0, 0, 1, 0.9, 1), 0.92),
    P("cap", "steel_mild", (0.25, 0.9, 0.25, 0.75, 1, 0.75), 0.05, ("handle",), "valve cap"),
    P("contents", "gas_pressurised", (0.05, 0.05, 0.05, 0.95, 0.85, 0.95), 0.03),
], cls="carry", fill="full", contents=("gas_pressurised", 2.0), shape="cylinder", roll="y", com=(0.5, 0.45, 0.5), refVol=0.06,
   flags=("explosive", "rolls", "conductive"), conf="estimate")
fam("jerry_can_steel_full", "20 L steel jerry can, full of petrol", ["jerry", "jerrycan", "jerry_can", "canister", "fuel_can"], 19.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.85, 1), 0.22, ("pierceable",)),
    P("handle", "steel_sheet", (0.1, 0.85, 0.2, 0.9, 1, 0.8), 0.03, ("handle",), "triple handle"),
    P("contents", "liquid_fuel", (0.03, 0.03, 0.03, 0.97, 0.80, 0.97), 0.75, ("leaks",)),
], fill="full", contents=("liquid_fuel", 14.8), shape="box", com=(0.5, 0.40, 0.5), refVol=0.0,
   flags=("flammable", "leaks", "handle", "conductive"), source="jerry20", conf="measured",
   note="4.2 kg can + 20 L x 0.74 kg/L; one standard size - no volume scaling (test 31: the game's 0.64 m fuel_can box scaled it to 39 kg)")
fam("gas_can_plastic_full", "~ 20 L plastic fuel can, full", ["gas_can", "petrol_can", "gascan", "fuel_tank_plastic"], 16.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 0.85, 1), 0.08, ("pierceable",)),
    P("handle", "polymer_hdpe", (0.1, 0.85, 0.2, 0.9, 1, 0.8), 0.02, ("handle",)),
    P("contents", "liquid_fuel", (0.03, 0.03, 0.03, 0.97, 0.8, 0.97), 0.90, ("leaks",)),
], fill="full", contents=("liquid_fuel", 14.8), com=(0.5, 0.40, 0.5), flags=("flammable", "leaks", "handle"),
   source="jerry20", conf="estimate", note="one standard size, no volume scaling (like the steel can)")
fam("extinguisher_10lb", "10 lb ABC fire extinguisher, full", ["fire_extinguisher", "extinguisher"], 8.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.82, 1), 0.55),
    P("valve", "brass", (0.2, 0.82, 0.2, 0.8, 1, 0.8), 0.07, ("handle",), "valve and carry lever"),
    P("contents", "powder", (0.05, 0.03, 0.05, 0.95, 0.75, 0.95), 0.38),
], fill="full", contents=("powder", 4.5), shape="cylinder", com=(0.5, 0.42, 0.5), refVol=0.012, flags=("handle", "conductive"),
   source="ext10", conf="measured")
fam("water_dispenser", "~ water cooler with a full 5 gal jug on top", ["water_dispenser", "water_cooler"], 34.0, [
    P("body", "polymer", (0, 0, 0, 1, 0.70, 1), 0.44),
    P("contents", "liquid_water", (0.2, 0.72, 0.2, 0.8, 1, 0.8), 0.56, ("leaks",), "19 L jug"),
], cls="carry", fill="full", contents=("liquid_water", 19.0), com=(0.5, 0.62, 0.5), flags=("leaks",), conf="estimate",
   note="top-heavy with the jug on: tips easily")
fam("bucket_plastic", "~ 5 gal plastic bucket, empty", ["bucket", "pail"], 1.2, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 0.9, 1), 0.9),
    P("handle", "steel_mild", (0, 0.9, 0.4, 1, 1, 0.6), 0.1, (), "wire bail"),   # no handle flag: Jay 2026-12-15, a bucket is held by its body, anywhere
], shape="cylinder", roll="y", refVol=0.052, flags=("stackable",), conf="estimate")
fam("bucket_metal", "~ galvanised / rusty metal bucket, empty", ["bucket_rust", "bucket_zinc", "bucket_metal", "chiv_bucket",
                                                                 "dlc_bucket"], 2.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.9, 1), 0.9),
    P("handle", "steel_mild", (0, 0.9, 0.4, 1, 1, 0.6), 0.1, ()),   # no handle flag: Jay 2026-12-15, a bucket is held by its body, anywhere
], shape="cylinder", roll="y", refVol=0.058, flags=("conductive",), conf="estimate")
fam("paint_can", "~ 1 gal paint can, part full", ["paint_can", "paint", "paint_bucket"], 3.5, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.15),
    P("contents", "liquid_chem", (0.05, 0.02, 0.05, 0.95, 0.7, 0.95), 0.85, ("leaks",)),
], fill="part", contents=("liquid_chem", 3.0), shape="cylinder", roll="y", com=(0.5, 0.35, 0.5), flags=("leaks", "handle"),
   conf="estimate")
fam("tin_can", "~ food or drink can", ["can", "soda_can", "coke_can", "beer_can", "can_plastic"], 0.4, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 1.0),
], shape="cylinder", roll="y", flags=("rolls",), conf="estimate")
fam("coffee_can", "~ coffee / food tin, part full", ["coffee_can", "food_can"], 0.5, [P("shell", "steel_sheet")], shape="cylinder",
    roll="y", flags=("rolls",), conf="estimate")
fam("bottle_glass", "~ glass bottle, empty", ["bottle", "bottle_glass", "wine_bottle", "beer_bottle", "bottle_trash", "jar"], 0.45, [
    P("body", "glass", (0, 0, 0, 1, 0.75, 1), 0.85, ("breakable",)),
    P("handle", "glass", (0.3, 0.75, 0.3, 0.7, 1, 0.7), 0.15, ("handle", "breakable"), "neck"),
], shape="cylinder", roll="y", com=(0.5, 0.38, 0.5), flags=("breakable", "rolls"), breaks="glass shards (hazard)", conf="estimate")
fam("bottle_fuel", "~ glass bottle of fuel (molotov / explosive bottle)", ["molotov", "bottle_molotov", "bottle_explosive"], 0.9, [
    P("body", "glass", (0, 0, 0, 1, 0.75, 1), 0.45, ("breakable",)),
    P("contents", "liquid_fuel", (0.05, 0.02, 0.05, 0.95, 0.65, 0.95), 0.55),
], fill="full", contents=("liquid_fuel", 0.5), shape="cylinder", com=(0.5, 0.33, 0.5), flags=("breakable", "flammable"),
   conf="estimate")
fam("crate_bottles", "~ plastic crate of glass bottles", ["bottle_crate", "beer_crate"], 8.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 1, 1), 0.25, ("handle",)),
    P("contents", "glass", (0.05, 0.05, 0.05, 0.95, 0.95, 0.95), 0.75, ("breakable",)),
], fill="full", flags=("handle", "stackable"), conf="estimate")
fam("cooler_box", "~ picnic cool box, empty", ["cooler", "icebox", "cool_box"], 4.0, [
    P("shell", "polymer", (0, 0, 0, 1, 0.85, 1), 0.8),
    P("lid", "polymer", (0, 0.85, 0, 1, 1, 1), 0.2, ("handle",)),
], flags=("handle", "stackable"), conf="estimate")
fam("toolbox", "~ steel toolbox with tools", ["toolbox", "tool_box", "tools_box"], 7.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.85, 1), 0.45),
    P("handle", "steel_mild", (0.2, 0.85, 0.4, 0.8, 1, 0.6), 0.05, ("handle",)),
    P("contents", "steel_tool", (0.05, 0.02, 0.05, 0.95, 0.6, 0.95), 0.50),
], fill="full", contents=("steel_tool", 3.5), com=(0.5, 0.35, 0.5), refVol=0.012, flags=("handle", "conductive"), conf="estimate")
fam("ammo_can", "~ steel ammunition can, full", ["ammunition_supplies_box", "ammo_box", "ammo_can", "military_box"], 14.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.9, 1), 0.25),
    P("handle", "steel_mild", (0.3, 0.9, 0.4, 0.7, 1, 0.6), 0.02, ("handle",)),
    P("contents", "brass", (0.05, 0.02, 0.05, 0.95, 0.85, 0.95), 0.73),
], fill="full", contents=("brass", 10.0), com=(0.5, 0.42, 0.5), refVol=0.012, flags=("handle", "stackable", "conductive"),
   conf="estimate")
fam("suitcase_packed", "~ packed suitcase", ["suitcase", "luggage", "car_suitcases", "travel_bag"], 15.0, [
    P("shell", "polymer", (0, 0, 0, 1, 1, 1), 0.35),
    P("handle", "polymer", (0.35, 0.92, 0.4, 0.65, 1, 0.6), 0.02, ("handle",)),
    P("contents", "cloth", (0.05, 0.05, 0.05, 0.95, 0.92, 0.95), 0.63),
], fill="full", contents=("cloth", 9.5), refVol=0.08, flags=("handle", "pierceable"), conf="estimate")
fam("backpack", "~ packed backpack / leisure bag", ["backpack", "rucksack", "leisure_bag", "duffel", "sports_bag"], 6.0, [
    P("shell", "cloth", (0, 0, 0, 1, 1, 1), 0.2, ("handle", "pierceable")),
    P("contents", "cloth", (0.1, 0.05, 0.1, 0.9, 0.9, 0.9), 0.8),
], fill="full", flags=("handle", "pierceable"), conf="estimate")
fam("crate_wood", "~ wooden crate, empty", ["crate", "wooden_box", "wooden_crate", "crate_wood", "box_wooden"], 15.0, [
    P("panel", "wood_soft", (0, 0, 0, 1, 1, 1), 0.92, ("pierceable",), "slats"),
    P("nail", "steel_mild", (0, 0, 0, 1, 1, 1), 0.08, (), "nails and corner straps"),
], refVol=0.25, flags=("pierceable", "breakable", "flammable", "stackable"), breaks="planks and splinters", conf="estimate")
fam("crate_wood_destructible", "~ wooden crate (the game's breakable one)", ["crate_destr", "crate_destro", "crate_a_destr"], 25.0, [
    P("panel", "wood_soft", (0, 0, 0, 1, 1, 1), 0.92, ("pierceable",)),
    P("nail", "steel_mild", (0, 0, 0, 1, 1, 1), 0.08, ("hazard",), "nails (exposed once it breaks)"),
], cls="breakable", refVol=0.25, flags=("pierceable", "breakable", "flammable", "stackable"), breaks="crate chunks (game chunks)",
   conf="estimate")
fam("crate_small", "~ small wooden box", ["small_box", "box_small", "cigar_box"], 3.0, [P("panel", "wood_soft", flags=("pierceable",))],
    refVol=0.020, flags=("pierceable", "breakable", "stackable"), conf="estimate")
fam("crate_fruit", "~ wooden fruit / vegetable crate with produce", ["fruit_crate", "vegetable_crate", "crate_fruit",
                                                                    "crate_vegetables", "market_crate"], 12.0, [
    P("panel", "wood_soft", (0, 0, 0, 1, 1, 1), 0.2, ("pierceable",)),
    P("contents", "liquid_water", (0.05, 0.05, 0.05, 0.95, 0.9, 0.95), 0.8, (), "fruit / vegetables (mostly water)"),
], fill="full", flags=("stackable", "pierceable", "breakable"), conf="estimate")
fam("crate_plastic", "~ plastic tote / crate, empty", ["box_plastic", "plastic_box", "plastic_crate", "tote"], 2.0, [
    P("shell", "polymer_hdpe", flags=("handle",)),
], refVol=0.050, flags=("handle", "stackable"), conf="estimate")
fam("box_metal", "~ steel box / chest, empty", ["metal_box", "steel_box", "metal_chest"], 25.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.85, 1), 0.8),
    P("lid", "steel_sheet", (0, 0.85, 0, 1, 1, 1), 0.2, ("handle",)),
], refVol=0.10, flags=("conductive", "handle"), conf="estimate")
fam("box_cardboard", "~ cardboard box with light contents", ["carton", "carton_box", "cardboard", "cardboard_box", "box_carton",
                                                             "box_rtv", "box_quest", "car_parts_box", "cd_box"], 2.0, [
    P("shell", "cardboard", (0, 0, 0, 1, 1, 1), 0.35, ("pierceable",)),
    P("contents", "paper", (0.05, 0.02, 0.05, 0.95, 0.7, 0.95), 0.65),
], fill="part", refVol=0.050, flags=("pierceable", "flammable", "stackable", "breakable"), conf="estimate")
fam("carton_flat", "~ flattened cardboard", ["carton_flat", "cardboard_flat"], 0.6, [P("panel", "cardboard", flags=("pierceable",))],
    shape="panel", flags=("pierceable", "flammable"), conf="estimate")
fam("sack_cement", "94 lb bag of Portland cement", ["cement_bag", "cement_sack", "cement"], 42.6, [
    P("shell", "paper", (0, 0, 0, 1, 1, 1), 0.01, ("pierceable",)),
    P("contents", "powder", (0.02, 0.0, 0.02, 0.98, 0.9, 0.98), 0.99, ("leaks",)),
], cls="carry", fill="full", contents=("powder", 42.4), com=(0.5, 0.45, 0.5), refVol=0.030, flags=("pierceable", "leaks", "stackable"),
   source="cement94", conf="measured")
fam("sack_grain", "~ 25 kg sack of grain / flour / feed", ["sack", "grain_sack", "flour_sack", "feed_sack", "rice_sack", "seed_sack"],
    25.0, [
    P("shell", "cloth", (0, 0, 0, 1, 1, 1), 0.02, ("pierceable",)),
    P("contents", "powder", (0.02, 0, 0.02, 0.98, 0.9, 0.98), 0.98, ("leaks",)),
], fill="full", contents=("powder", 24.5), com=(0.5, 0.45, 0.5), flags=("pierceable", "leaks", "stackable"), conf="estimate")
fam("sandbag", "~ filled sandbag", ["sandbag", "sand_bag"], 18.0, [
    P("shell", "cloth", (0, 0, 0, 1, 1, 1), 0.02, ("pierceable",)),
    P("contents", "powder", (0.02, 0, 0.02, 0.98, 0.9, 0.98), 0.98, ("leaks",)),
], fill="full", contents=("powder", 17.6), flags=("pierceable", "stackable"), conf="estimate")
fam("garbage_bag", "~ full bin bag", ["garbage_bag", "trash_bag", "bin_bag", "rubbish_bag"], 6.0, [
    P("shell", "polymer_light", (0, 0, 0, 1, 1, 1), 0.05, ("pierceable", "handle")),
    P("contents", "paper", (0.05, 0, 0.05, 0.95, 0.85, 0.95), 0.95),
], fill="full", com=(0.5, 0.40, 0.5), refVol=0.08, flags=("pierceable", "handle"), conf="estimate")
fam("body_bag", "~ body bag with a body", ["body_bag"], 75.0, [
    P("shell", "polymer", (0, 0, 0, 1, 1, 1), 0.03, ("handle", "pierceable")),
    P("contents", "cloth", (0.05, 0.05, 0.05, 0.95, 0.95, 0.95), 0.97, (), "a body"),
], cls="heavy", fill="full", flags=("pierceable",), conf="estimate", note="dragged, not carried")
fam("basket", "~ wicker basket", ["basket", "wicker_basket"], 4.0, [P("shell", "wood_soft", flags=("handle", "pierceable"))],
    refVol=0.40, flags=("handle", "pierceable", "flammable"), conf="estimate", note="2.5 kg per m2 of wicker wall")
fam("basket_seeds", "~ market basket of seeds / produce", ["basket_seeds"], 8.0, [
    P("shell", "wood_soft", (0, 0, 0, 1, 1, 1), 0.12, ("pierceable",)),
    P("contents", "powder", (0.05, 0, 0.05, 0.95, 0.8, 0.95), 0.88),
], fill="full", conf="estimate")
fam("bin_wheelie", "~ wheelie bin, part full", ["trash_bin", "wheelie_bin", "garbage_bin", "rubbish_bin", "trash_container"], 15.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 0.92, 1), 0.6, ("pierceable",)),
    P("lid", "polymer_hdpe", (0, 0.92, 0, 1, 1, 1), 0.1, ("handle",)),
    P("wheel", "rubber", (0, 0, 0.8, 1, 0.15, 1), 0.1),
    P("contents", "paper", (0.05, 0.02, 0.05, 0.95, 0.5, 0.95), 0.2),
], fill="part", com=(0.5, 0.35, 0.5), flags=("handle", "rolls"), conf="estimate")
fam("bin_street", "~ plastic wheeled bin / trash can", ["trashcan", "trash_can", "garbage_can", "street_bin", "trash"], 9.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 1, 1), 0.8, ("pierceable",)),
    P("contents", "paper", (0.05, 0.02, 0.05, 0.95, 0.5, 0.95), 0.2),
], fill="part", com=(0.5, 0.40, 0.5), flags=("rolls",), conf="estimate",
   note="c1: the game's own surface is Plastic and the texture shows moulded plastic with a wheel; the steel bins are bin_steel")
fam("dumpster", "~ 2 yd steel dumpster", ["dumpster", "skip", "waste_container"], 400.0, [
    P("shell", "steel_mild", (0, 0, 0, 1, 0.9, 1), 0.85),
    P("lid", "polymer_hdpe", (0, 0.9, 0, 1, 1, 1), 0.05, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.1, 1), 0.10),
], cls="heavy", com=(0.5, 0.40, 0.5), flags=("conductive",), conf="estimate")

# =================================================================================================================================
# MASONRY, BUILDING MATERIAL, STREET
# =================================================================================================================================
fam("block_cmu", "8x8x16 cored concrete block (cinder block)", ["cinder", "cinderblock", "cinder_block", "concrete_block",
                                                                "cmu", "block_concrete", "pallet_brick"], 16.0, [
    P("body", "concrete", flags=()),
], flags=("stackable",), breaks="concrete chunks", source="cmu8", conf="measured",
   note="dropped 2 m: 16 kg x 9.81 x 2 = 314 J at the bottom. No size scaling (P13): the game's block is 0.20 x 0.20 x 0.42 m, one real size. "
        "The token pallet_brick stood for the blocks of a pallet, but '#' ends no word, so dlc_pallet_brick#02 .. #23 matched a wooden pallet: pinned below")
fam("block_cmu_12", "12x8x16 hollow concrete block", [], 23.5, [P("body", "concrete")], flags=("stackable",), breaks="concrete chunks", source="cmu12",
    conf="measured", note="the block the game lets the player carry, drawn 0.54 x 0.35 x 0.20 m: a third bigger than any real one, so it has the real "
    "one's weight, as the oversized drums have; by its drawn concrete (25.7 L) it would be near 55 kg")
fam("brick", "clay brick", ["brick", "destro_brick", "bricks"], 2.3, [P("body", "ceramic")], refVol=0.0016, flags=("stackable",),
    breaks="brick halves", source="brick", conf="catalogue")
fam("jersey_barrier", "10 ft concrete Jersey barrier", ["barricade_concrete_block", "jersey", "jersey_barrier",
                                                         "concrete_barrier"], 1800.0, [P("body", "concrete")],
    cls="heavy", com=(0.5, 0.40, 0.5), source="jersey", conf="measured")
fam("barrier_water", "~ plastic water-filled barrier, full", ["water_barrier", "barrier_plastic", "plastic_barrier"], 450.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 1, 1), 0.05),
    P("contents", "liquid_water", (0.03, 0.02, 0.03, 0.97, 0.95, 0.97), 0.95, ("leaks",)),
], cls="heavy", fill="full", contents=("liquid_water", 430.0), flags=("leaks",), conf="estimate")
fam("concrete_pipe", "~ concrete pipe section", ["concrete_tube", "concrete_pipe", "culvert"], 900.0, [P("shell", "concrete")],
    cls="heavy", shape="cylinder", roll="z", flags=("rolls",), conf="estimate")
fam("pallet", "48x40 wooden pallet", ["pallet", "europallet", "pallets"], 18.0, [
    P("panel", "wood_plywood", (0, 0.5, 0, 1, 1, 1), 0.6, ("pierceable",), "deck boards"),
    P("frame", "wood_soft", (0, 0, 0, 1, 0.5, 1), 0.35, ("pierceable", "handle"), "stringers (hand holds)"),
    P("nail", "steel_mild", (0, 0, 0, 1, 1, 1), 0.05),
], refVol=0.13, flags=("pierceable", "flammable", "stackable", "handle"), breaks="planks", source="pallet", conf="measured")
fam("plank", "~ 2x4 plank, 8 ft", ["plank", "wood_plank", "beam"], 4.0, [P("body", "wood_soft", flags=("pierceable",))],
    shape="box", flags=("pierceable", "flammable", "handle"), conf="estimate")
fam("planks", "~ a few planks nailed or stacked", ["planks", "planks_deco", "ot_planks_deco", "boards"], 12.0, [
    P("body", "wood_soft", (0, 0, 0, 1, 1, 1), 0.96, ("pierceable",)),
    P("nail", "steel_mild", (0, 0, 0, 1, 1, 1), 0.04, ("hazard", "sharp"), "protruding nails"),
], flags=("pierceable", "flammable", "hazard"), conf="estimate")
fam("pipe_steel", "~ steel pipe length (1.5 m)", ["pipe", "steel_pipe", "metal_pipe", "tube_metal"], 6.0, [
    P("body", "steel_mild", flags=("handle",)),
], shape="cylinder", roll="x", flags=("rolls", "conductive", "handle"), conf="estimate")
fam("rebar", "~ rebar bundle", ["rebar", "rebars"], 8.0, [P("body", "steel_mild", flags=("handle",))], shape="cylinder",
    flags=("conductive",), conf="estimate")
fam("traffic_cone", "28 in traffic cone", ["traffic_cone", "cone", "road_cone"], 3.2, [
    P("base", "rubber", (0, 0, 0, 1, 0.08, 1), 0.55, (), "weighted rubber base"),
    P("shell", "polymer_light", (0.15, 0.08, 0.15, 0.85, 1, 0.85), 0.45, ("handle",), "PVC cone (grab by the top)"),
], shape="cylinder", com=(0.5, 0.18, 0.5), refVol=0.030, flags=("handle", "stackable"), source="cone28", conf="measured")
fam("road_sign_post", "road sign on a 10 ft U-channel post", ["road_sign", "sign_pole", "street_sign", "sign_post", "stop_sign",
                                                              "traffic_sign"], 12.0, [
    P("post", "steel_mild", (0.45, 0, 0.45, 0.55, 0.78, 0.55), 0.75, ("handle",), "U-channel post (grab anywhere)"),
    P("sign", "aluminium", (0, 0.70, 0.45, 1, 1, 0.55), 0.25, ("sharp",), "aluminium sign plate (its edge cuts when swung)"),
], shape="capsule", com=(0.5, 0.58, 0.5), flags=("handle", "conductive"), source="signpost", conf="measured",
   note="9 kg post (10 ft x 2 lb/ft) + 3 kg sign: top-heavy, tips at its real balance point")
fam("sign_loose", "~ loose aluminium sign plate", ["sign", "signboard", "plate_sign", "city_sign"], 3.0, [
    P("panel", "aluminium", flags=("sharp",)),
], shape="panel", flags=("conductive",), conf="estimate")
fam("sign_caution", "~ folding plastic caution sign", ["caution_sign", "wet_floor_sign", "slums_no_entry"], 2.5, [
    P("panel", "polymer", flags=("handle",)),
], com=(0.5, 0.35, 0.5), conf="estimate")
fam("tyre", "passenger car tyre, no rim", ["tire", "tyre", "tires", "tyres"], 10.0, [P("body", "rubber", flags=("handle",))],
    shape="cylinder", roll="x", refVol=0.10, flags=("rolls", "stackable", "handle"), source="tyre", conf="measured")
fam("wheel_rim", "~ car wheel: tyre on a steel rim", ["wheel", "car_wheel", "wheel_car"], 20.0, [
    P("body", "rubber", (0, 0, 0, 1, 1, 1), 0.5),
    P("frame", "steel_mild", (0.2, 0.2, 0.3, 0.8, 0.8, 0.7), 0.5, (), "rim"),
], shape="cylinder", roll="x", refVol=0.10, flags=("rolls", "conductive"), conf="estimate")
fam("bicycle_wheel", "~ bicycle wheel", ["bicycle_wheel", "bike_wheel"], 1.8, [P("frame", "aluminium")], shape="cylinder", roll="x",
    flags=("rolls",), conf="estimate")
fam("bicycle", "~ steel bicycle", ["bicycle", "bike"], 14.0, [
    P("frame", "steel_mild", (0.15, 0.2, 0.4, 0.85, 0.9, 0.6), 0.6, ("handle",)),
    P("wheel", "rubber", (0, 0, 0.45, 1, 0.65, 0.55), 0.4),
], flags=("handle", "conductive"), conf="estimate")
# the regions of shopping_cart are shoping_cart_b's own (gen_cart.py): the grab bar at -z, the basket above y 0.43 m, the wheels under 0.1 m
fam("shopping_cart", "wire shopping trolley, 212 L, empty", ["shopping_cart", "shoping_cart"], 26.6, [
    P("handle", "steel_mild", (0.05, 0.95, 0, 0.95, 1, 0.05), 0.05, ("handle",), "grab bar"),
    P("shell", "steel_mild", (0, 0.4, 0.05, 1, 0.95, 1), 0.5, (), "basket"),
    P("frame", "steel_mild", (0, 0.1, 0.1, 1, 0.43, 0.95), 0.3),
    P("wheel", "rubber", (0, 0, 0.1, 1, 0.1, 0.9), 0.15),
], com=(0.5, 0.45, 0.5), flags=("handle", "conductive", "rolls"), source="cart212", conf="measured", note="the centre of mass is an estimate")
fam("trolley", "~ a trolley of no known kind", ["cart", "trolley"], 25.0, [
    P("frame", "steel_mild", (0, 0.1, 0, 1, 1, 1), 0.85, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.1, 1), 0.15),
], com=(0.5, 0.45, 0.5), flags=("handle", "conductive", "rolls"), conf="estimate")
fam("luggage_cart", "hotel birdcage luggage cart", ["cart_hotel"], 68.0, [
    P("frame", "steel_mild", (0, 0.15, 0, 1, 1, 1), 0.45, ("handle",)),
    P("base", "wood_plywood", (0, 0.11, 0, 1, 0.16, 1), 0.45),
    P("wheel", "rubber", (0, 0, 0.05, 1, 0.11, 0.95), 0.1),
], com=(0.5, 0.3, 0.5), flags=("handle", "conductive", "rolls"), source="birdcage", conf="catalogue")
fam("cleaning_cart", "janitor's cleaning cart", ["cleaning_cart"], 22.5, [
    P("frame", "polymer", (0, 0.08, 0, 1, 1, 1), 0.9, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.08, 1), 0.1),
], com=(0.45, 0.45, 0.5), flags=("handle", "rolls"), source="janitor", conf="catalogue")
fam("pram", "~ baby pram with its cot", ["kid_cart", "pram", "stroller"], 13.0, [
    P("shell", "cloth", (0, 0.4, 0.1, 1, 1, 1), 0.35, ("pierceable",), "cot"),
    P("frame", "steel_mild", (0, 0.15, 0, 1, 0.85, 1), 0.4, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.27, 1), 0.25),
], com=(0.5, 0.4, 0.5), flags=("handle", "rolls", "flammable"), source="pram", conf="estimate")
fam("pram_frame", "~ pram frame without its cot", ["pram_frame"], 8.4, [
    P("frame", "steel_mild", (0, 0.3, 0, 1, 1, 1), 0.6, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.3, 1), 0.4),
], com=(0.5, 0.3, 0.5), flags=("handle", "rolls", "conductive"), source="pram", conf="estimate", note="the pram less its 4.6 kg cot")
fam("pram_cot", "~ pram cot, off its frame", ["pram_cot"], 4.6, [P("shell", "cloth", flags=("pierceable",))], flags=("pierceable", "flammable"),
    source="pram", conf="estimate")
fam("food_cart", "~ street food cart", ["hot_dog_cart"], 100.0, [
    P("shell", "steel_sheet", (0, 0.15, 0, 1, 1, 1), 0.85, ("handle",)),
    P("wheel", "rubber", (0, 0, 0, 1, 0.2, 1), 0.15),
], com=(0.5, 0.35, 0.5), flags=("handle", "conductive", "rolls"), conf="estimate")
fam("farm_cart_wood", "~ bed of a wooden farm cart, no wheels", ["farm_cart"], 150.0, [P("frame", "wood_hard", flags=("pierceable",))], cls="fixed",
    flags=("pierceable", "flammable"), conf="estimate")
fam("rail_wagon", "~ flat rail wagon of the tunnel trains", ["slums_train_cart"], 1000.0, [
    P("base", "steel_mild", (0, 0.3, 0, 1, 1, 1), 0.7), P("wheel", "steel_mild", (0, 0, 0, 1, 0.45, 1), 0.3),
], cls="fixed", flags=("conductive",), conf="estimate")
fam("wheelbarrow", "~ wheelbarrow, empty", ["wheelbarrow", "barrow"], 15.0, [
    P("shell", "steel_sheet", (0, 0.3, 0.2, 1, 0.8, 1), 0.6),
    P("handle", "wood_hard", (0, 0.3, 0, 1, 0.5, 0.3), 0.2, ("handle",)),
    P("wheel", "rubber", (0.35, 0, 0.8, 0.65, 0.35, 1), 0.2),
], flags=("handle",), conf="estimate")
fam("ladder", "~ aluminium step / extension ladder", ["ladder"], 9.0, [P("frame", "aluminium", flags=("handle",))], shape="panel",
    flags=("handle", "conductive"), conf="estimate", note="tall and light: topples at its real balance point")
fam("manhole_cover", "~ cast-iron manhole cover", ["manhole", "manhole_cover"], 70.0, [P("panel", "cast_iron")], cls="heavy",
    shape="cylinder", roll="y", flags=("rolls",), conf="estimate")
fam("bench_park", "~ park bench", ["bench_park", "park_bench", "bench"], 50.0, [
    P("seat", "wood_hard", (0, 0.4, 0, 1, 0.55, 1), 0.45),
    P("frame", "cast_iron", (0, 0, 0, 1, 1, 1), 0.55),
], cls="carry", flags=("pierceable",), conf="estimate")
fam("hay_bale_small", "~ small square hay bale (two-string)", ["hay_cube", "hay_bale", "hay", "dlc_wl_hay_cube", "dlc_wl_hay_bale"],
    23.0, [
    P("body", "straw", flags=("pierceable", "handle")),
], refVol=0.20, flags=("pierceable", "flammable", "stackable", "handle"), conf="estimate", note="50 lb, carried by the strings")
fam("log_firewood", "~ firewood log", ["log", "firewood", "wood_log"], 6.0, [P("body", "wood_hard", flags=("pierceable",))],
    shape="cylinder", roll="x", flags=("pierceable", "flammable", "rolls"), conf="estimate")
fam("pumpkin", "~ large pumpkin", ["pumpkin"], 6.0, [P("body", "liquid_water", flags=("pierceable",))], shape="sphere",
    flags=("pierceable", "breakable", "rolls"), conf="estimate")
fam("scarecrow", "~ scarecrow on its post", ["scarecrow", "dlc_scarecrow"], 8.0, [
    P("post", "wood_soft", (0.45, 0, 0.45, 0.55, 1, 0.55), 0.6),
    P("body", "straw", (0.1, 0.4, 0.3, 0.9, 1, 0.7), 0.4, ("pierceable",)),
], com=(0.5, 0.6, 0.5), flags=("flammable",), conf="estimate")
fam("milk_can", "~ steel milk churn, empty", ["milk_can", "churn"], 9.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.9, 1), 0.9),
    P("handle", "steel_mild", (0, 0.85, 0.4, 1, 1, 0.6), 0.1, ("handle",)),
], shape="cylinder", roll="y", flags=("handle", "rolls", "conductive"), conf="estimate")
fam("mailbox", "~ mailbox on a post", ["mailbox", "dlc_wl_mailbox", "post_box"], 12.0, [
    P("post", "wood_soft", (0.4, 0, 0.4, 0.6, 0.75, 0.6), 0.5),
    P("shell", "steel_sheet", (0, 0.75, 0, 1, 1, 1), 0.5),
], com=(0.5, 0.62, 0.5), conf="estimate")

# =================================================================================================================================
# FURNITURE
# =================================================================================================================================
fam("chair_office", "~ office chair", ["chair_office", "office_chair", "swivel_chair"], 15.0, [
    P("seat", "fabric_upholstery", (0, 0.4, 0, 1, 0.6, 1), 0.3, ("pierceable",)),
    P("back", "fabric_upholstery", (0, 0.6, 0.8, 1, 1, 1), 0.2, ("handle", "pierceable")),
    P("base", "steel_mild", (0, 0, 0, 1, 0.4, 1), 0.5, (), "gas lift and five-star base"),
], com=(0.5, 0.33, 0.5), flags=("handle", "rolls"), conf="estimate")
fam("chair_folding", "~ folding metal chair", ["chair_folding", "folding_chair"], 4.0, [
    P("frame", "steel_mild", flags=("handle",)),
], flags=("handle", "conductive", "stackable"), conf="estimate")
fam("chair_aluminium", "~ aluminium patio chair", ["chair_aluminium", "patio_chair"], 3.5, [P("frame", "aluminium", flags=("handle",))],
    flags=("handle", "stackable"), conf="estimate")
fam("chair_plastic", "~ monobloc plastic chair", ["chair_plastic", "plastic_chair", "monobloc"], 2.5, [
    P("frame", "polymer_hdpe", flags=("handle",)),
], flags=("handle", "stackable"), conf="estimate")
fam("chair_rattan", "~ rattan chair", ["chair_rattan", "rattan"], 5.0, [P("frame", "wood_soft", flags=("handle", "pierceable"))],
    flags=("handle", "pierceable", "flammable"), conf="estimate")
fam("chair_wood", "~ wooden dining / school chair", ["chair", "chairs", "school_chair", "dining_chair"], 6.0, [
    P("leg", "wood_hard", (0, 0, 0, 1, 0.45, 1), 0.35),
    P("seat", "wood_hard", (0, 0.45, 0, 1, 0.52, 1), 0.35, ("pierceable",)),
    P("back", "wood_hard", (0, 0.52, 0.85, 1, 1, 1), 0.30, ("handle",)),
], flags=("handle", "pierceable", "flammable", "breakable"), breaks="chair legs and slats", conf="estimate")
fam("armchair", "~ upholstered armchair", ["armchair", "armchair_lux", "sofa_chair"], 30.0, [
    P("seat", "fabric_upholstery", (0, 0.2, 0, 1, 0.5, 1), 0.5, ("pierceable",)),
    P("frame", "wood_hard", (0, 0, 0, 1, 1, 1), 0.5),
], cls="carry", com=(0.5, 0.40, 0.5), flags=("pierceable", "flammable"), conf="estimate")
fam("sofa", "~ three-seat sofa", ["sofa", "couch"], 50.0, [
    P("seat", "fabric_upholstery", (0, 0.2, 0, 1, 0.5, 1), 0.5, ("pierceable",)),
    P("frame", "wood_hard", (0, 0, 0, 1, 1, 1), 0.5),
], cls="carry", flags=("pierceable", "flammable"), conf="estimate")
fam("stool", "~ stool", ["stool", "bar_stool"], 3.0, [P("frame", "wood_hard", flags=("handle",))], flags=("handle",), conf="estimate")
fam("table_cafe", "~ bistro table (cast base)", ["cafe_table", "bistro_table"], 15.0, [
    P("top", "aluminium", (0, 0.92, 0, 1, 1, 1), 0.25),
    P("base", "cast_iron", (0.2, 0, 0.2, 0.8, 0.1, 0.8), 0.65),
    P("post", "steel_mild", (0.45, 0.1, 0.45, 0.55, 0.92, 0.55), 0.10),
], com=(0.5, 0.18, 0.5), conf="estimate")
fam("table_wood", "~ wooden table", ["table", "dining_table", "kitchen_table", "wooden_table"], 25.0, [
    P("top", "wood_hard", (0, 0.9, 0, 1, 1, 1), 0.6, ("pierceable",)),
    P("leg", "wood_hard", (0, 0, 0, 1, 0.9, 1), 0.4),
], com=(0.5, 0.75, 0.5), flags=("pierceable", "flammable"), conf="estimate")
fam("table_plastic", "~ plastic patio / folding table", ["plastic_table", "folding_table", "table_plastic"], 7.0, [
    P("top", "polymer_hdpe", (0, 0.9, 0, 1, 1, 1), 0.7),
    P("leg", "steel_mild", (0, 0, 0, 1, 0.9, 1), 0.3),
], conf="estimate")
fam("desk", "~ office / school desk", ["desk", "school_desk", "office_desk"], 35.0, [
    P("top", "wood_plywood", (0, 0.92, 0, 1, 1, 1), 0.5, ("pierceable",)),
    P("frame", "steel_mild", (0, 0, 0, 1, 0.92, 1), 0.5),
], cls="carry", com=(0.5, 0.65, 0.5), conf="estimate")
fam("cabinet_filing", "~ steel filing cabinet, empty", ["cabinet", "filing_cabinet", "drawers", "file_cabinet"], 35.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.8),
    P("drawer", "steel_sheet", (0.05, 0.05, 0.9, 0.95, 0.95, 1), 0.2, ("handle",)),
], cls="carry", flags=("handle", "conductive"), conf="estimate")
fam("locker", "~ steel locker, empty", ["locker", "lockers"], 40.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.85),
    P("door", "steel_sheet", (0, 0, 0.9, 1, 1, 1), 0.15, ("handle",)),
], cls="carry", com=(0.5, 0.5, 0.5), flags=("conductive",), conf="estimate", note="tall: tips at its real balance point")
fam("shelf", "~ metal shelving unit", ["shelf", "shelves", "shelving", "rack"], 20.0, [P("frame", "steel_sheet", flags=("handle",))],
    flags=("conductive",), conf="estimate", note="tall and top-light: topples")
fam("bed_mattress", "~ single mattress", ["mattress", "bunk_a_mattress", "cart_mattress"], 25.0, [
    P("body", "fabric_upholstery", flags=("pierceable", "handle")),
], shape="panel", flags=("pierceable", "flammable"), conf="estimate")
fam("pillow", "~ pillow", ["pillow", "cushion", "bunk_a_pillow"], 0.6, [P("body", "foam", flags=("pierceable",))],
    flags=("pierceable", "flammable"), conf="estimate")
fam("hospital_bed", "~ hospital bed on wheels", ["hospital_bed", "medical_bed", "stretcher", "gurney"], 80.0, [
    P("frame", "steel_mild", (0, 0, 0, 1, 0.6, 1), 0.8, ("handle",)),
    P("seat", "fabric_upholstery", (0, 0.6, 0, 1, 0.75, 1), 0.2),
], cls="heavy", flags=("rolls", "handle"), conf="estimate", note="pushed on its wheels")
fam("iv_stand", "~ IV stand on wheels", ["iv_stand", "drip_stand"], 4.0, [P("post", "steel_mild", flags=("handle",))],
    com=(0.5, 0.2, 0.5), flags=("handle", "rolls"), conf="estimate")
fam("rug", "~ rolled carpet / rug", ["carpet", "rug"], 12.0, [P("body", "cloth", flags=("pierceable",))], shape="cylinder",
    flags=("flammable",), conf="estimate")

# =================================================================================================================================
# KITCHEN AND HOME
# =================================================================================================================================
fam("pot_cooking", "~ cooking pot (stainless)", ["pot", "cooking_pot", "saucepan"], 2.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.9, 1), 0.85),
    P("handle", "steel_mild", (0, 0.8, 0, 1, 1, 1), 0.15, ("handle",)),
], flags=("handle", "conductive"), conf="estimate")
fam("pan_cast_iron", "~ cast-iron skillet", ["skillet", "cast_iron_pan"], 2.7, [
    P("shell", "cast_iron", (0.3, 0, 0, 1, 1, 1), 0.85),
    P("handle", "cast_iron", (0, 0, 0.4, 0.3, 1, 0.6), 0.15, ("handle",)),
], flags=("handle",), conf="estimate")
fam("pan_aluminium", "~ aluminium frying pan", ["pan", "frying_pan"], 1.0, [
    P("shell", "aluminium", (0.3, 0, 0, 1, 1, 1), 0.8),
    P("handle", "polymer", (0, 0, 0.4, 0.3, 1, 0.6), 0.2, ("handle",)),
], flags=("handle",), conf="estimate")
fam("kettle", "~ kettle, empty", ["kettle"], 1.2, [P("shell", "steel_sheet", flags=("handle",))], flags=("handle",), conf="estimate")
fam("plate", "~ ceramic plate", ["plate", "plates", "dish"], 0.5, [P("body", "ceramic", flags=("breakable",))], shape="panel",
    flags=("breakable",), breaks="shards", conf="estimate")
fam("mug", "~ mug", ["cup", "mug", "cafe_logo_cup"], 0.3, [P("body", "ceramic", flags=("breakable", "handle"))],
    flags=("breakable", "handle"), conf="estimate")
fam("pottery", "~ clay pot / vase", ["pottery", "vase", "destroyable_pottery", "clay_pot"], 3.0, [
    P("shell", "ceramic", flags=("breakable",)),
], flags=("breakable",), breaks="pottery shards", conf="estimate")
fam("vase_large", "~ large museum vase", ["wase", "museum_wase", "amphora", "urn"], 8.0, [P("shell", "ceramic", flags=("breakable",))],
    flags=("breakable",), conf="estimate")
fam("microwave", "~ microwave oven", ["microwave"], 13.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.8),
    P("door", "safety_glass", (0, 0, 0.9, 0.75, 1, 1), 0.2, ("breakable",)),
], flags=("conductive",), conf="estimate")
fam("fridge", "~ fridge-freezer, empty", ["fridge", "refrigerator", "freezer"], 70.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.85),
    P("door", "steel_sheet", (0, 0, 0.9, 1, 1, 1), 0.15, ("handle",)),
], cls="heavy", com=(0.5, 0.40, 0.5), flags=("conductive",), conf="estimate", note="tall: tips at its balance point")
fam("fridge_mini", "~ mini fridge", ["mini_fridge", "minibar"], 20.0, [P("shell", "steel_sheet")], conf="estimate")
fam("stove", "~ kitchen stove / oven", ["stove", "oven", "cooker"], 55.0, [P("shell", "steel_sheet")], cls="carry",
    com=(0.5, 0.40, 0.5), conf="estimate")
fam("washing_machine", "~ washing machine (concrete counterweight)", ["washing_machine", "washer"], 70.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.6),
    P("base", "concrete", (0.1, 0, 0.1, 0.9, 0.3, 0.9), 0.4, (), "drum counterweight"),
], cls="heavy", com=(0.5, 0.35, 0.5), conf="estimate")
fam("fan_pedestal", "~ pedestal / desk fan", ["fan", "int_fan", "int_fan_small", "desk_fan"], 5.0, [
    P("base", "polymer", (0.2, 0, 0.2, 0.8, 0.1, 0.8), 0.55),
    P("post", "steel_mild", (0.45, 0.1, 0.45, 0.55, 0.7, 0.55), 0.15, ("handle",)),
    P("body", "polymer", (0, 0.7, 0, 1, 1, 1), 0.30, (), "motor and blades"),
], com=(0.5, 0.35, 0.5), flags=("handle",), conf="estimate")
fam("lamp_floor", "~ floor lamp (weighted base)", ["floor_lamp", "standing_lamp"], 5.0, [
    P("base", "cast_iron", (0.25, 0, 0.25, 0.75, 0.05, 0.75), 0.6),
    P("post", "steel_mild", (0.45, 0.05, 0.45, 0.55, 0.85, 0.55), 0.25, ("handle",)),
    P("shade", "polymer_light", (0, 0.85, 0, 1, 1, 1), 0.15),
], com=(0.5, 0.20, 0.5), flags=("handle", "conductive"), conf="estimate")
fam("lamp_desk", "~ desk / lab lamp (weighted base)", ["lamp", "lab_lamp", "desk_lamp", "table_lamp"], 3.0, [
    P("base", "cast_iron", (0.2, 0, 0.2, 0.8, 0.15, 0.8), 0.6),
    P("post", "steel_mild", (0.4, 0.15, 0.4, 0.6, 0.8, 0.6), 0.2, ("handle",)),
    P("shade", "steel_sheet", (0, 0.8, 0, 1, 1, 1), 0.2),
], com=(0.5, 0.25, 0.5), flags=("handle", "conductive", "breakable"), conf="estimate")
fam("lamp_beacon", "~ beacon / alarm light", ["alarm_lamp", "beacon"], 1.0, [P("body", "polymer")], conf="estimate")
fam("lantern", "~ gas lantern / camping lamp", ["lantern", "gas_lamp", "oil_lamp"], 1.2, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.85, 1), 0.85),
    P("handle", "steel_mild", (0.2, 0.85, 0.4, 0.8, 1, 0.6), 0.15, ("handle",)),
], com=(0.5, 0.35, 0.5), flags=("handle", "flammable", "breakable"), conf="estimate")
fam("candle", "~ candle", ["candle", "candles"], 0.2, [P("body", "polymer_light")], flags=("flammable",), conf="estimate")
fam("picture_frame", "~ picture frame", ["photo_frame", "picture_frame", "photograph"], 0.8, [
    P("frame", "wood_soft", (0, 0, 0, 1, 1, 1), 0.6),
    P("screen", "glass", (0.1, 0.1, 0.4, 0.9, 0.9, 0.6), 0.4, ("breakable",)),
], shape="panel", flags=("breakable",), conf="estimate")
fam("clock", "~ wall / mantel clock", ["clock", "clock_wall"], 1.5, [P("body", "wood_soft")], conf="estimate")
fam("books", "~ a stack of books", ["books", "book_pile", "book_stack"], 5.0, [P("body", "paper", flags=("pierceable",))],
    flags=("pierceable", "flammable", "stackable"), conf="estimate")
fam("book", "~ book", ["book", "binder", "clipboard", "files", "folder", "notebook"], 0.5, [P("body", "paper", flags=("pierceable",))],
    shape="panel", flags=("pierceable", "flammable"), conf="estimate")
fam("newspaper", "~ newspaper / papers", ["newspaper", "papers", "destroyable_papers", "destroyable_newspaper", "magazine"], 0.3, [
    P("body", "paper"),
], shape="panel", flags=("flammable",), conf="estimate")
fam("toy", "~ toy", ["toy", "teddy", "doll", "boardgame"], 0.5, [P("body", "polymer_light")], conf="estimate")
fam("ball_football", "football (size 5)", ["soccerball", "football", "soccer_ball", "ball"], 0.43, [P("shell", "rubber")],
    shape="sphere", flags=("rolls",), source="ball_fifa", conf="measured")
fam("ball_beach", "~ beach ball", ["beach_ball"], 0.1, [P("shell", "polymer_light")], shape="sphere", flags=("rolls",),
    conf="estimate")
fam("helmet", "~ helmet", ["helmet", "bike_helmet", "armored_helmet"], 1.4, [P("shell", "polymer")], conf="estimate")
fam("skull", "~ human skull", ["skull", "skulls"], 0.9, [P("body", "bone", flags=("breakable",))], shape="sphere",
    flags=("breakable", "rolls"), conf="estimate")

# =================================================================================================================================
# ELECTRONICS
# =================================================================================================================================
fam("tv_crt", "27 in CRT television", ["tv", "television", "crt_tv", "tv_crt", "camera_tv"], 37.0, [
    P("screen", "glass_crt", (0.05, 0.05, 0.6, 0.95, 0.95, 1), 0.55, ("breakable",), "tube (most of the weight, at the front)"),
    P("shell", "polymer", (0, 0, 0, 1, 1, 1), 0.45),
], cls="carry", com=(0.5, 0.48, 0.62), flags=("breakable", "conductive"), breaks="glass (hazard) and plastic", source="crt27",
   conf="measured", note="front-heavy: the forum quote 'weight so unevenly distributed'")
fam("tv_flat", "~ flat-screen TV", ["tv_led", "tv_lcd", "flat_tv", "lcd_tv", "misc_objects_tv_led"], 12.0, [
    P("screen", "safety_glass", (0, 0, 0.8, 1, 1, 1), 0.4, ("breakable",)),
    P("shell", "polymer", (0, 0, 0, 1, 1, 0.8), 0.6),
], shape="panel", flags=("breakable",), conf="estimate")
fam("monitor_crt", "~ CRT computer monitor", ["monitor", "crt_monitor", "misc_objects_monitor"], 15.0, [
    P("screen", "glass_crt", (0.05, 0.05, 0.6, 0.95, 0.95, 1), 0.55, ("breakable",)),
    P("shell", "polymer", (0, 0, 0, 1, 1, 1), 0.45),
], com=(0.5, 0.5, 0.62), flags=("breakable",), conf="estimate")
fam("computer_tower", "~ desktop computer tower", ["computer", "pc", "pc_tower"], 9.0, [P("shell", "steel_sheet")],
    flags=("conductive",), conf="estimate")
fam("keyboard", "~ keyboard", ["keyboard"], 1.0, [P("body", "polymer")], shape="panel", conf="estimate")
fam("phone", "~ phone", ["phone", "telephone", "mobile"], 0.2, [P("body", "polymer")], conf="estimate")
fam("radio", "~ portable radio", ["radio", "boombox", "radio_set"], 2.0, [P("shell", "polymer", flags=("handle",))],
    flags=("handle",), conf="estimate")
fam("speaker", "~ PA / hi-fi speaker", ["speaker", "loudspeaker", "amp", "amplifier"], 10.0, [P("shell", "wood_plywood")],
    conf="estimate")
fam("typewriter", "~ typewriter", ["typewriter"], 7.0, [P("body", "steel_sheet")], conf="estimate")
fam("generator_portable", "~ portable petrol generator", ["generator", "power_generator"], 50.0, [
    P("frame", "steel_mild", (0, 0, 0, 1, 1, 1), 0.3, ("handle",), "tube frame (the hand holds)"),
    P("body", "steel_mild", (0.1, 0.05, 0.1, 0.9, 0.8, 0.9), 0.6),
    P("contents", "liquid_fuel", (0.2, 0.8, 0.2, 0.8, 1, 0.8), 0.1, ("leaks",)),
], cls="carry", com=(0.5, 0.40, 0.5), flags=("handle", "flammable", "conductive"), conf="estimate")
fam("generator_big", "~ trailer / building generator", ["generator_big", "big_generator"], 1500.0, [P("body", "steel_mild")],
    cls="fixed", conf="estimate")
fam("battery_car", "lead-acid car battery", ["car_battery", "battery", "accumulator", "battery_bomb"], 18.0, [
    P("body", "lead_acid", (0, 0, 0, 1, 0.9, 1), 0.97),
    P("handle", "polymer", (0.3, 0.9, 0.3, 0.7, 1, 0.7), 0.03, ("handle",)),
], flags=("handle", "conductive", "leaks"), source="carbattery", conf="catalogue")
fam("electrical_box", "~ electrical / fuse box (wall-mounted)", ["circuit_box", "fuse_box", "electric_box", "fuse_boxes",
                                                                  "electrical_box"], 15.0, [P("shell", "steel_sheet")],
    cls="fixed", flags=("conductive", "hazard"), conf="estimate", note="wall-mounted: never moves")
fam("vending_machine", "~ vending machine, stocked", ["vending_machine", "vending"], 300.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.85),
    P("screen", "safety_glass", (0.05, 0.3, 0.9, 0.7, 0.95, 1), 0.15, ("breakable",)),
], cls="heavy", com=(0.5, 0.45, 0.5), conf="estimate", note="tips over on whoever pulls it")
fam("atm", "~ ATM", ["atm", "atm_a", "cash_machine"], 400.0, [P("shell", "steel_mild")], cls="fixed", conf="estimate")
fam("bench_grinder", "~ bench grinder", ["bench_grinder"], 10.0, [P("body", "cast_iron")], conf="estimate")
fam("solar_panel", "~ solar panel", ["solar_panel"], 20.0, [
    P("panel", "safety_glass", (0, 0.9, 0, 1, 1, 1), 0.6, ("breakable",)),
    P("frame", "aluminium", (0, 0, 0, 1, 1, 1), 0.4),
], shape="panel", flags=("breakable",), conf="estimate")

# =================================================================================================================================
# CLUTTER, MISC
# =================================================================================================================================
fam("binoculars", "~ binoculars", ["binoculars"], 0.8, [P("body", "polymer")], conf="estimate")
fam("guitar", "~ acoustic guitar", ["guitar"], 3.5, [P("body", "wood_soft", flags=("handle", "breakable"))],
    flags=("handle", "breakable"), conf="estimate")
fam("statue_plaster", "~ plaster bust / small statue", ["bust", "statue", "statuette", "gnome"], 12.0, [
    P("body", "plaster", flags=("breakable",)),
], com=(0.5, 0.45, 0.5), flags=("breakable",), conf="estimate")
fam("dvd_case", "~ DVD case", ["dvd", "dvd_movie_closed", "dvd_box"], 0.1, [P("body", "polymer_light")], shape="panel",
    conf="estimate")
fam("bike_lock", "~ bike lock", ["bike_lock"], 1.0, [P("body", "steel_mild")], conf="estimate")
fam("breadbox", "~ bread box", ["breadbox"], 2.0, [P("shell", "wood_soft")], conf="estimate")
fam("hookah", "~ hookah / shisha pipe", ["hookah", "hoker", "shisha", "nargile"], 2.0, [
    P("base", "glass", (0.2, 0, 0.2, 0.8, 0.35, 0.8), 0.6, ("breakable",)),
    P("post", "brass", (0.4, 0.35, 0.4, 0.6, 1, 0.6), 0.4, ("handle",)),
], com=(0.5, 0.25, 0.5), flags=("breakable", "handle"), conf="estimate")
fam("corrugated_sheet", "~ corrugated steel sheet (2 m)", ["corrugated", "corrugated_sheet", "tin_sheet", "metal_sheet"], 12.0, [
    P("panel", "steel_sheet", flags=("sharp",)),
], shape="panel", flags=("sharp", "conductive"), conf="estimate", note="its torn edge cuts a bare hand")
fam("tarp", "~ tarpaulin", ["tarp", "tarpaulin"], 3.0, [P("panel", "polymer_light")], shape="panel", conf="estimate")
fam("fence_piece", "~ wooden fence section", ["fence_old", "dlc_fence_old", "fence_section", "fence_panel"], 25.0, [
    P("panel", "wood_soft", flags=("pierceable",)),
], cls="breakable", shape="panel", flags=("pierceable", "breakable", "flammable"), breaks="planks", conf="estimate")
fam("chipboard", "~ chipboard sheet", ["chipboard", "dlc_wl_chipboard", "plywood"], 18.0, [P("panel", "wood_plywood",
                                                                                         flags=("pierceable",))],
    shape="panel", flags=("pierceable", "flammable"), conf="estimate")
fam("barrier_wood", "~ wooden barricade / sawhorse", ["barrier_wooden", "sawhorse", "barricade_board", "barricade_plate",
                                                      "ot_barrier"], 15.0, [P("frame", "wood_soft", flags=("pierceable",))],
    flags=("pierceable", "flammable"), conf="estimate")
fam("car_hood", "~ car bonnet / boot lid", ["hood", "bonnet", "boot", "trunk_lid", "ve_sedan_b_boot"], 15.0, [
    P("panel", "steel_sheet"),
], cls="vehicle_part", shape="panel", flags=("conductive",), conf="estimate")
fam("car_bumper", "~ car bumper", ["bumper"], 6.0, [P("panel", "polymer")], cls="vehicle_part", conf="estimate")
fam("car_seat", "~ car seat", ["car_seat", "seat_car"], 15.0, [P("seat", "fabric_upholstery")], cls="vehicle_part", conf="estimate")
fam("engine_block", "~ engine block (4-cylinder, bare)", ["engine_block", "engine"], 90.0, [P("body", "cast_iron")], cls="heavy",
    conf="estimate")
fam("exhaust", "~ exhaust pipe and silencer", ["exhaust", "muffler"], 10.0, [P("body", "steel_sheet")], cls="vehicle_part",
    shape="cylinder", conf="estimate")
fam("plant_pot", "~ plant pot with soil and a plant", ["pot_flower", "flower_pot", "pot_ficus", "pot_palm", "plant_pot",
                                                       "pot_ficus_single", "pot_palm_single", "pot_flower_in"], 12.0, [
    P("shell", "ceramic", (0, 0, 0, 1, 0.5, 1), 0.3, ("breakable",)),
    P("contents", "powder", (0.05, 0.02, 0.05, 0.95, 0.45, 0.95), 0.6, (), "soil"),
    P("body", "wood_soft", (0.2, 0.5, 0.2, 0.8, 1, 0.8), 0.1, (), "the plant"),
], fill="full", contents=("powder", 7.0), com=(0.5, 0.25, 0.5), flags=("breakable",), conf="estimate")
fam("watering_can", "~ metal watering can, empty", ["watering_can"], 1.5, [P("shell", "steel_sheet", flags=("handle",))],
    flags=("handle",), conf="estimate")

# =================================================================================================================================
# BREAKABLE / FIXED PARTS OF BUILDINGS (the game's destroyable presets): they break, they never fly about
# =================================================================================================================================
fam("sunblind", "~ shop awning / sun blind (cloth on a steel frame)", ["sunblind", "sun_blinds", "sun_blind", "awning"], 8.0, [
    P("panel", "cloth", (0, 0.2, 0, 1, 1, 1), 0.4, ("pierceable",)),
    P("frame", "steel_mild", (0, 0, 0, 1, 1, 1), 0.6),
], cls="fixed", shape="panel", flags=("pierceable", "flammable", "breakable"), conf="estimate", note="wall-mounted; tears")
fam("glass_pane", "~ window / roof glass pane", ["glass", "roof_b_glass", "slums_glass", "glass_pane", "window_glass",
                                                 "destroyable_glass", "glass_panel"], 15.0, [
    P("panel", "glass", flags=("breakable", "hazard", "sharp")),
], cls="fixed", shape="panel", flags=("breakable",), breaks="glass shards (hazard)", conf="estimate")
fam("roof_destructible", "~ breakable roof section", ["roof_6x6_destr", "roof_sqr", "roof_str", "roof_cor", "roof_cut", "block_roof",
                                                      "slums_block_roof"], 120.0, [P("panel", "wood_plywood")],
    cls="fixed", shape="panel", flags=("breakable",), conf="estimate")
fam("pillar_destructible", "~ breakable pillar / office wall", ["pillar_dest", "pillar_office", "arena_pillar", "wall_dest"], 300.0, [P("body", "plaster")],
    cls="fixed", flags=("breakable",), conf="estimate")
fam("market_stall", "~ market stall (wood frame, cloth roof)", ["comercial_stand", "commercial_stand", "market_stall"], 40.0, [
    P("frame", "wood_soft", (0, 0, 0, 1, 1, 1), 0.8, ("pierceable",)),
    P("panel", "cloth", (0, 0.8, 0, 1, 1, 1), 0.2),
], cls="breakable", flags=("pierceable", "flammable", "breakable"), conf="estimate")
fam("flag", "~ flag on a pole", ["anim_flag", "flag"], 5.0, [P("panel", "cloth")], cls="fixed", conf="estimate")
fam("car_wreck", "~ wrecked sedan (berserker only)", ["destro_car", "car_wreck"], 1300.0, [P("body", "steel_sheet")], cls="heavy",
    conf="estimate", note="a whole car: heavy / berserker only")
fam("item_explosive", "~ explosive charge item (Hellraid)", ["item_explosive"], 3.0, [P("body", "steel_sheet")],
    flags=("explosive",), conf="estimate")
# test 29's UNLISTED
fam("carafe", "~ glass carafe / jug, empty", ["carafe", "decanter", "jug"], 0.6, [
    P("body", "glass", (0, 0, 0, 1, 0.8, 1), 0.85, ("breakable",)),
    P("handle", "glass", (0.3, 0.8, 0.3, 0.7, 1, 0.7), 0.15, ("handle", "breakable"), "neck"),
], shape="cylinder", com=(0.5, 0.38, 0.5), flags=("breakable", "handle"), breaks="glass shards (hazard)", conf="estimate")
fam("globe", "~ desk globe on a stand", ["globe"], 1.5, [
    P("body", "polymer_light", (0.1, 0.25, 0.1, 0.9, 1, 0.9), 0.45, (), "the sphere"),
    P("base", "steel_sheet", (0.25, 0, 0.25, 0.75, 0.25, 0.75), 0.55, ("handle",), "stand and meridian"),
], com=(0.5, 0.30, 0.5), flags=("handle",), conf="estimate")
fam("window_boarded", "~ boarded / wooden window (breakable)", ["window_wood_dest", "attic_window", "house_attic_window"], 20.0, [
    P("panel", "wood_soft", flags=("pierceable",)),
], cls="fixed", shape="panel", flags=("pierceable", "flammable", "breakable"), breaks="planks", conf="estimate")

# =================================================================================================================================
# c1 (PROPS 2026-12-15): THE CORRECTIONS of docs/world-list.md - meshes whose material or weight the name got wrong. Evidence: "surface" = the
# id the mesh's own skin table or placed copy carries; "texture" = the mesh's own texture looked at; "size" = its box; "volume" = the closed
# volume of its collision shape (mesh_geom.py). Where a surface is only a loose choice of the game's (cardboard as Wood or Stone, a tyre as
# Plastic, a toolbox ...) the real material stays.
# =================================================================================================================================
fam("drum_wood_empty", "~ wooden barrel, empty, standing", ["wooden_barrel", "barrel_wood"], 22.0, [
    P("shell", "wood_soft", (0, 0.04, 0, 1, 0.96, 1), 0.72, ("pierceable",), "staves"),
    P("base", "wood_soft", (0, 0, 0, 1, 0.04, 1), 0.08, ("pierceable",)),
    P("lid", "wood_soft", (0, 0.96, 0, 1, 1, 1), 0.08, ("pierceable", "handle"), "head and rim"),
    P("frame", "steel_mild", (0, 0.1, 0, 1, 0.9, 1), 0.12, (), "hoops"),
], shape="cylinder", roll="y", flags=("rolls", "pierceable", "flammable", "stackable", "breakable"), breaks="staves and hoops", conf="estimate",
   note="Jay's rule: empty and light. 4.2 m2 of 12 mm softwood (0.85 x 1.15 m) = 19-23 kg with hoops; a thick oak wine barrel would be about 50 kg. "
        "No size scaling")
fam("keg_wood_empty", "~ small wooden keg, empty", ["keg"], 4.5, [
    P("shell", "wood_soft", (0, 0.04, 0, 1, 0.96, 1), 0.72, ("pierceable",), "staves"),
    P("base", "wood_soft", (0, 0, 0, 1, 0.04, 1), 0.08, ("pierceable",)),
    P("lid", "wood_soft", (0, 0.96, 0, 1, 1, 1), 0.08, ("pierceable", "handle"), "head and rim"),
    P("frame", "steel_mild", (0, 0.1, 0, 1, 0.9, 1), 0.12, (), "hoops"),
], shape="cylinder", roll="y", flags=("rolls", "pierceable", "flammable", "stackable", "breakable"), breaks="staves and hoops", conf="estimate",
   note="the big barrel's build at barrel_small_ho's own size: 0.81 m2 of 12 mm softwood (0.37 x 0.51 m) and hoops. A thick oak ageing barrel of "
        "this size is sold at 37 lb (14 x 21.75 in): too heavy for Jay's rule")
fam("drum_wood_lying", "~ wooden barrel, empty, lying on its side", ["barrel_wood_lying"], 22.0, [
    P("shell", "wood_soft", (0.04, 0, 0, 0.96, 1, 1), 0.72, ("pierceable",), "staves"),
    P("lid", "wood_soft", (0, 0, 0, 0.04, 1, 1), 0.08, ("pierceable", "handle"), "head"),
    P("base", "wood_soft", (0.96, 0, 0, 1, 1, 1), 0.08, ("pierceable", "handle"), "head (far)"),
    P("frame", "steel_mild", (0.1, 0, 0, 0.9, 1, 1), 0.12, (), "hoops"),
], shape="cylinder", roll="x", flags=("rolls", "pierceable", "flammable", "breakable"), breaks="staves and hoops", conf="estimate",
   note="the same barrel modelled lying along x: it rolls about x")
fam("barrel_wood_broken", "~ broken wooden barrel (staves spread on the ground)", ["barrel_wood_broken"], 22.0, [
    P("panel", "wood_soft", (0, 0, 0, 1, 1, 1), 0.88, ("pierceable",), "staves"),
    P("frame", "steel_mild", (0, 0, 0, 1, 1, 1), 0.12, (), "hoops"),
], flags=("pierceable", "flammable"), conf="estimate")
fam("barrel_stand_wood", "~ wooden barrel stand / its log", ["barrel_stand"], 20.0, [
    P("frame", "wood_soft", (0, 0, 0, 1, 1, 1), 1.0, ("pierceable",)),
], flags=("pierceable", "flammable"), conf="estimate", note="the log alone: 2.49 m x 0.15 m across = 0.044 m3 of softwood = 20 kg")
fam("rope_coil", "~ rope (the binding round a barrel, not the barrel)", ["rope_barrel"], 3.0, [P("body", "cord_wrap")], conf="estimate")
fam("bucket_wood", "~ wooden bucket / tub, empty", ["bucket_medi", "wooden_bucket"], 5.0, [
    P("shell", "wood_soft", (0, 0, 0, 1, 0.9, 1), 0.85, ("pierceable",), "staves"),
    P("handle", "steel_mild", (0, 0.5, 0.4, 1, 1, 0.6), 0.15, (), "hoops and bail"),   # no handle flag: Jay 2026-12-15, a bucket is held by its body, anywhere
], shape="cylinder", roll="y", refVol=0.10, flags=("pierceable", "flammable"), conf="estimate", note="bucket_medi_a: 12.6 l of wood as drawn, chiv_bucket 10.9 l")
fam("produce_heap", "~ a heap of fruit or seeds (what fills a basket)", ["fruits", "seeds"], 20.0, [P("contents", "liquid_water", (0, 0, 0, 1, 1, 1), 1.0,
                                                                                                    (), "fruit / seeds")],
    fill="full", refVol=0.08, conf="estimate", note="about 250 kg per m3 of its box: loose fruit with air, a rounded heap")
fam("toolbox_plastic", "~ plastic toolbox with tools", ["toolbox_plastic"], 7.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 0.85, 1), 0.45),
    P("handle", "polymer_hdpe", (0.2, 0.85, 0.4, 0.8, 1, 0.6), 0.05, ("handle",)),
    P("contents", "steel_tool", (0.05, 0.02, 0.05, 0.95, 0.6, 0.95), 0.50),
], fill="full", contents=("steel_tool", 3.5), com=(0.5, 0.35, 0.5), refVol=0.012, flags=("handle",), conf="estimate")
fam("bin_lid", "~ plastic bin lid", ["bin_lid"], 1.5, [P("panel", "polymer_hdpe", flags=("handle",))], shape="panel", flags=("handle",), conf="estimate")
fam("bin_steel", "~ steel litter bin", ["bin_steel", "bin_metal", "park_trash_bin", "stadium_trash_bin", "trash_compressor"], 20.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 1, 1), 0.85),
    P("contents", "paper", (0.05, 0.02, 0.05, 0.95, 0.5, 0.95), 0.15),
], fill="part", com=(0.5, 0.40, 0.5), refVol=0.60, flags=("conductive",), conf="estimate")
fam("steel_flap", "~ small sheet-steel flap / chute door", ["trash_chute"], 4.0, [P("panel", "steel_sheet")], shape="panel", flags=("conductive",), conf="estimate")
fam("bin_office", "~ plastic waste-paper basket", ["office_trash_bin"], 1.0, [P("shell", "polymer_hdpe", flags=("handle",))], shape="cylinder", roll="y",
    flags=("handle", "stackable"), conf="estimate")
fam("skip_steel", "~ open steel refuse container (skip, 4.4 m)", ["skip_steel"], 1200.0, [
    P("shell", "steel_mild", (0, 0, 0, 1, 1, 1), 0.85), P("contents", "paper", (0.05, 0.05, 0.05, 0.95, 0.9, 0.95), 0.15),
], cls="heavy", fill="part", com=(0.5, 0.40, 0.5), refVol=16.0, flags=("conductive",), conf="estimate")
fam("garbage_heap", "~ a heap of rubbish bags", ["garbage_heap"], 60.0, [P("contents", "paper", (0, 0, 0, 1, 1, 1), 1.0, ("pierceable",), "bags")], cls="heavy",
    fill="full", com=(0.5, 0.35, 0.5), refVol=5.0, flags=("pierceable",), conf="estimate", note="several 6 kg bags in one mesh: never lifted as one")
fam("litter", "~ one piece of litter", ["foliage_trash"], 0.05, [P("body", "paper")], shape="panel", conf="estimate")
fam("stick", "~ a stick", ["foliage_trash_stick"], 0.3, [P("body", "wood_soft")], flags=("flammable",), conf="estimate")
fam("gravel_patch", "~ a few stones on the ground", ["foliage_trash_stone"], 1.5, [P("body", "stone")], conf="estimate")
fam("bottle_plastic", "~ plastic (PET) bottle, empty", ["plastic_bottle", "water_bottle", "foliage_trash_bottle"], 0.04, [
    P("body", "polymer_light", (0, 0, 0, 1, 0.85, 1), 0.9), P("handle", "polymer_light", (0.3, 0.85, 0.3, 0.7, 1, 0.7), 0.1, ("handle",), "neck")],
    shape="cylinder", roll="y", flags=("rolls",), conf="estimate")
# THE SIZE RULE'S STOPS (i2-props, 2026-12-15). A family scales by its box, x0.4..x2.5: these meshes lay beyond a stop, mostly because they are another
# kind of thing. Weights from the DRAWN mesh: litres of its closed planks x 450 kg/m3 softwood; its area x 0.56 kg/m2 corrugated board (FEFCO's C-flute
# example, fefco.org); x 0.95 kg/l polythene. All ~ unless a source is named.
_CARD = lambda: [P("shell", "cardboard", flags=("pierceable",))]
_WOOD = lambda: [P("panel", "wood_soft", (0, 0, 0, 1, 1, 1), 0.94, ("pierceable",), "planks"), P("nail", "steel_mild", (0, 0, 0, 1, 1, 1), 0.06, (), "nails")]
_PAPERY, _WOODY = ("pierceable", "flammable", "breakable"), ("pierceable", "breakable", "flammable", "stackable")
fam("box_cardboard_small", "~ small cardboard box with light contents", [], 0.6, _CARD(), refVol=0.015, flags=_PAPERY, note="0.34 m2 of board = 0.2 kg, the rest is contents")
fam("box_cardboard_big", "~ big cardboard box with light contents", [], 4.2, _CARD(), refVol=0.21, flags=_PAPERY + ("stackable",), note="as carton_stack weighs each of the same boxes")
fam("carton_crushed", "~ a crushed empty carton", [], 0.1, _CARD(), flags=("pierceable", "flammable"), note="0.15 m2 of board")
fam("cardboard_flat", "~ a flattened cardboard box or two", [], 0.7, _CARD(), shape="panel", flags=("pierceable", "flammable"), note="0.8 - 1.8 m2 of board")
fam("cardboard_pile", "~ a pile of 17 flattened cardboard boxes", [], 24.0, _CARD(), flags=("pierceable", "flammable"), note="17 slabs, each a box 0.8 m wide folded to 2.5 m2 of board = 1.4 kg")
fam("crate_wood_small", "~ small wooden box, empty", [], 3.8, _WOOD(), refVol=0.038, flags=_WOODY, note="0.66 - 0.74 m2 of 12 mm board")
fam("crate_plank_closed", "~ heavy plank crate, nailed shut, empty", [], 75.0, _WOOD(), refVol=0.88, flags=_WOODY, note="158 l of planks as drawn, 36 mm thick")
fam("crate_plank_open", "~ heavy plank crate without its lid, empty", [], 60.0, _WOOD(), flags=_WOODY, note="132 l of planks as drawn (119 l for the damaged one)")
fam("crate_pile", "~ a pile of broken fruit crates", [], 80.0, _WOOD(), flags=("pierceable", "flammable"), note="98 planks, about 180 l as drawn")
fam("crate_wood_big", "~ big shipping crate, weighed as empty", [], 80.0, _WOOD(), refVol=1.77, flags=_WOODY, note="8.8 m2 of 20 mm board; what is in it is not known")
fam("hay_block", "~ a big block of hay", [], 60.0, [P("body", "straw", flags=("pierceable", "handle"))], flags=("pierceable", "flammable", "handle"), note="its material is hay, not wood: 0.52 m3 at a bale's 115 kg/m3")
fam("crate_plastic_lid", "~ lid of a plastic tote", [], 0.45, [P("panel", "polymer_hdpe")], shape="panel", note="0.2 m2, 2.5 mm thick")
fam("crate_plastic_big", "~ bottom half of a big plastic equipment crate", [], 8.0, [P("shell", "polymer_hdpe", flags=("handle",))], flags=("handle",), note="2.2 m2, 4 mm thick")
fam("fish_heap", "~ a heap of fish (what fills a plastic box)", [], 4.5, [P("contents", "liquid_water", (0, 0, 0, 1, 1, 1), 1.0, (), "fish")], fill="full", note="5.8 l, three quarters fish")
fam("bin_steel_small", "~ small steel litter bin", [], 10.0, [P("shell", "steel_sheet")], flags=("conductive",), note="1.04 m2 of 1.2 mm sheet")
fam("air_compressor", "wheeled air compressor, 50 l tank", [], 50.0, [
    P("shell", "steel_sheet", (0.1, 0, 0.1, 0.9, 0.5, 0.9), 0.5, (), "tank"), P("contents", "steel_mild", (0.2, 0.45, 0.2, 0.8, 0.85, 0.8), 0.45, (), "motor and pump"),
    P("handle", "steel_mild", (0, 0.85, 0, 1, 1, 0.3), 0.05, ("handle",), "pull bar")], com=(0.5, 0.45, 0.5), flags=("conductive", "handle"), source="compressor50", conf="measured")
fam("toolbox_plastic_empty", "26 in plastic tool box, open and empty", [], 3.1, [P("shell", "polymer_hdpe", flags=("handle",))], flags=("handle",), source="toolbox26", conf="measured")
fam("toolbox_plastic_big", "~ 26 in plastic tool box, shut, some tools in it", [], 8.0, [
    P("shell", "polymer_hdpe", (0, 0, 0, 1, 0.85, 1), 0.36), P("handle", "polymer_hdpe", (0.2, 0.85, 0.4, 0.8, 1, 0.6), 0.03, ("handle",)), P("contents", "steel_tool", (0.05, 0.02, 0.05, 0.95, 0.5, 0.95), 0.61)],
    fill="part", contents=("steel_tool", 4.9), com=(0.5, 0.35, 0.5), flags=("handle",), note="the box itself 3.1 kg (toolbox26); the tools are a guess")
fam("case_powertool", "~ plastic case with a power drill in it", [], 5.0, [P("shell", "polymer_hdpe", (0, 0, 0, 1, 1, 1), 0.4, ("handle",)), P("contents", "steel_tool", (0.1, 0.1, 0.1, 0.9, 0.9, 0.8), 0.6)],
    fill="full", contents=("steel_tool", 3.0), flags=("handle",), note="a hammer drill alone is 2.8 - 3.2 kg (Bosch GBH 2-24, Makita DHR202)")
fam("tyre_pile", "~ three car tyres in one mesh", [], 30.0, [P("body", "rubber", flags=("handle",))], flags=("handle",), note="76.3 l of rubber as drawn = exactly three of tire_a")
# small things for a bucket (i1-props). Weights from the drawn mesh's own volume: ash tray 0.138 l of glass; juice 2.82 l, sauces 1.68 and 0.59 l, full
fam("ash_tray_glass", "~ glass ash tray", [], 0.34, [P("body", "glass")], shape="cylinder", conf="estimate")
fam("shoe", "~ one shoe", [], 0.4, [P("body", "rubber")], conf="estimate")
fam("juice_carton", "~ a big carton of juice, full", [], 2.9, [P("shell", "paper", (0, 0, 0, 1, 1, 1), 0.04), P("contents", "liquid_water", (0.02, 0.02, 0.02, 0.98, 0.95, 0.98), 0.96)],
    conf="estimate")
fam("sauce_bottle_big", "~ big squeeze bottle of sauce, full", [], 1.9, [P("body", "polymer_light", (0, 0, 0, 1, 1, 1), 0.05), P("contents", "liquid_water", (0.02, 0.02, 0.02, 0.98, 0.85, 0.98), 0.95)],
    shape="cylinder", roll="y", conf="estimate")
fam("sauce_bottle_flat", "~ flat squeeze bottle of sauce, full", [], 0.65, [P("body", "polymer_light", (0, 0, 0, 1, 1, 1), 0.06), P("contents", "liquid_water", (0.02, 0.02, 0.02, 0.98, 0.85, 0.98), 0.94)],
    conf="estimate")
fam("cup_paper", "~ paper cup, empty", ["cup_coffee", "cup_cola", "paper_cofee_cup"], 0.015, [P("body", "paper")], shape="cylinder", roll="y", conf="estimate")
fam("tableware_wood", "~ wooden mug / plate", ["wooden_mug", "wooden_plate"], 0.5, [P("body", "wood_hard", flags=("handle",))], flags=("handle",), conf="estimate")
fam("jug_wood", "~ wooden jug, empty", ["wooden_jug"], 1.5, [P("body", "wood_hard", flags=("handle",))], flags=("handle",), conf="estimate")
fam("glass_drinking", "~ drinking glass", ["drinking_glass"], 0.25, [P("body", "glass", flags=("breakable",))], shape="cylinder", roll="y",
    flags=("breakable", "rolls"), breaks="glass shards (hazard)", conf="estimate")
fam("battery_small", "~ small battery / tool battery pack", ["battery_small"], 0.7, [P("body", "electronics")], conf="estimate")
fam("spray_can", "~ aerosol paint can", ["paint_spray"], 0.4, [P("shell", "steel_sheet", share=0.25), P("contents", "liquid_chem", share=0.75)], fill="part",
    shape="cylinder", roll="y", flags=("rolls", "flammable"), conf="estimate")
fam("dvd_row", "~ a row or stack of DVD cases", ["dvd_set"], 4.0, [P("body", "polymer_light")], refVol=0.026, flags=("stackable",), conf="estimate")
fam("dvd_scatter", "~ DVD cases scattered on the floor", ["dvd_scatter"], 2.0, [P("body", "polymer_light")], shape="panel", conf="estimate")
fam("trinket", "~ a loose photo, sheet or badge", ["trinket"], 0.05, [P("body", "paper")], shape="panel", conf="estimate")
fam("detector_small", "~ small ceiling detector", ["detector_small"], 0.2, [P("body", "polymer")], conf="estimate")
fam("office_partition", "~ half-height office partition panel", ["office_wall", "intr_office_wall"], 18.0, [P("panel", "wood_plywood", flags=("pierceable",))],
    cls="fixed", shape="panel", refVol=0.080, flags=("breakable", "pierceable"), conf="estimate")
fam("office_panel_metal", "~ sheet-steel side / front panel of an office desk", ["ot_office_table_cover"], 8.0, [P("panel", "steel_sheet")], shape="panel",
    flags=("conductive",), conf="estimate")
fam("table_top_board", "~ loose desk top (chipboard)", ["table_top"], 10.0, [P("top", "wood_plywood", flags=("pierceable",))], shape="panel",
    flags=("pierceable", "flammable"), conf="estimate", note="0.7 m2 x 25 mm x 600 kg/m3")
fam("table_leg_steel", "~ steel table leg", ["table_leg"], 2.0, [P("leg", "steel_sheet", flags=("handle",))], flags=("handle", "conductive"), conf="estimate")
fam("table_school", "~ school table: steel frame, board top", ["school_table"], 15.0, [
    P("top", "wood_plywood", (0, 0.9, 0, 1, 1, 1), 0.55, ("pierceable",)), P("leg", "steel_mild", (0, 0, 0, 1, 0.9, 1), 0.45, ("handle",)),
], com=(0.5, 0.70, 0.5), flags=("handle",), conf="estimate")
fam("table_wood_large", "~ big solid wooden table", ["table_wood_large"], 600.0, [
    P("top", "wood_hard", (0, 0.8, 0, 1, 1, 1), 0.7, ("pierceable",)), P("leg", "wood_hard", (0, 0, 0, 1, 0.8, 1), 0.3),
], cls="heavy", com=(0.5, 0.65, 0.5), flags=("pierceable", "flammable"), conf="estimate", note="volume: 0.9-1.1 m3 of timber in both")
fam("table_stone", "~ solid stone table", ["table_stone"], 1500.0, [P("body", "stone")], cls="heavy", com=(0.5, 0.60, 0.5), conf="estimate",
    note="volume: 0.65 m3 of stone")
fam("chair_upholstered", "~ plastic / leather padded chair", ["studio_chair"], 8.0, [
    P("leg", "steel_mild", (0, 0, 0, 1, 0.4, 1), 0.4), P("seat", "fabric_upholstery", (0, 0.4, 0, 1, 0.55, 1), 0.3, ("pierceable",)),
    P("back", "polymer", (0, 0.55, 0.8, 1, 1, 1), 0.3, ("handle",))], flags=("handle",), conf="estimate")
fam("stool_steel", "~ steel stool on castors", ["lab_stool_wheels"], 6.0, [P("frame", "steel_mild", flags=("handle",))], com=(0.5, 0.4, 0.5),
    flags=("handle", "rolls", "conductive"), conf="estimate")
fam("wheel_wood", "~ wooden cart wheel with an iron tyre", ["cart_wheel"], 25.0, [
    P("body", "wood_hard", share=0.75), P("frame", "steel_mild", share=0.25, name="iron tyre")], shape="cylinder", roll="z", flags=("rolls",), conf="estimate")
fam("hubcap", "~ wheel trim", ["wheel_rim"], 0.6, [P("panel", "polymer")], shape="cylinder", roll="y", flags=("rolls",), conf="estimate")
fam("toy_wood", "~ wooden toy", ["toy_train", "toy_car", "checkerboard"], 0.6, [P("body", "wood_soft")], conf="estimate")
fam("toy_wood_large", "~ large wooden toy (trike, toy chest)", ["toy_trike", "toy_box"], 5.0, [P("body", "wood_soft", flags=("handle",))], flags=("handle",),
    conf="estimate")
fam("toy_rocker", "~ ride-on wooden animal (1.3 m tall)", ["toy_lama"], 15.0, [P("body", "wood_soft", flags=("handle",))], flags=("handle",), conf="estimate")
fam("shelf_board", "~ loose shelf board", ["cabinet_shelve"], 4.0, [P("panel", "wood_plywood", flags=("pierceable",))], shape="panel", flags=("pierceable",),
    conf="estimate")
fam("shelf_wood", "~ wooden shelving unit", ["shelf_wood"], 30.0, [P("frame", "wood_plywood", flags=("handle", "pierceable"))], flags=("pierceable", "flammable"),
    conf="estimate")
fam("cabinet_wood", "~ wooden cabinet, empty", ["cabinet_wood"], 35.0, [
    P("shell", "wood_plywood", (0, 0, 0, 1, 1, 1), 0.8, ("pierceable",)), P("drawer", "wood_plywood", (0.05, 0.05, 0.9, 0.95, 0.95, 1), 0.2, ("handle",)),
], cls="carry", refVol=0.73, flags=("handle", "pierceable", "flammable"), conf="estimate")
fam("key_cabinet", "~ small steel key cabinet", ["key_locker"], 4.0, [P("shell", "steel_sheet")], refVol=0.023, flags=("conductive",), conf="estimate")
fam("server_rack", "~ full server rack", ["server"], 250.0, [P("shell", "steel_sheet", share=0.4), P("contents", "electronics", share=0.6)], cls="heavy",
    fill="full", flags=("conductive",), conf="estimate")
fam("board_small", "~ one fence slat", ["fence_rail"], 1.5, [P("panel", "wood_soft", flags=("pierceable",))], shape="panel", flags=("pierceable", "flammable"),
    conf="estimate")
fam("fence_long", "~ long wooden fence section (6 m)", ["fence_long"], 90.0, [P("panel", "wood_soft", flags=("pierceable",))], cls="breakable", shape="panel",
    refVol=9.8, flags=("pierceable", "breakable", "flammable"), breaks="planks", conf="estimate")
fam("lamp_large", "~ large lamp on an arm", ["lamp_large"], 15.0, [P("post", "steel_mild", share=0.7), P("shade", "steel_sheet", share=0.3)],
    flags=("conductive", "breakable"), conf="estimate")
fam("sign_neon_large", "~ large neon letter sign (steel and glass)", ["jump_hotel_sign"], 40.0, [
    P("frame", "steel_mild", share=0.8), P("screen", "glass", share=0.2, flags=("breakable",))], cls="carry", flags=("conductive", "breakable"), conf="estimate")
fam("planter_large", "~ large concrete planter with soil and a palm", ["planter_large"], 45.0, [
    P("shell", "concrete", (0.25, 0, 0.25, 0.75, 0.25, 0.75), 0.5), P("contents", "powder", (0.3, 0.02, 0.3, 0.7, 0.23, 0.7), 0.35, (), "soil"),
    P("body", "wood_soft", (0.2, 0.25, 0.2, 0.8, 1, 0.8), 0.15, (), "the palm")], cls="carry", com=(0.5, 0.20, 0.5), conf="estimate")
fam("planter_metal", "~ metal planter with soil", ["metal_pot"], 45.0, [
    P("shell", "steel_sheet", (0, 0, 0, 1, 0.6, 1), 0.2), P("contents", "powder", (0.05, 0.02, 0.05, 0.95, 0.5, 0.95), 0.8, (), "soil")], cls="carry",
    fill="full", com=(0.5, 0.30, 0.5), flags=("conductive",), conf="estimate")
fam("cushion_large", "~ large floor cushion", ["cushion_large"], 2.5, [P("body", "cloth", flags=("pierceable",))], flags=("pierceable", "flammable"), conf="estimate")
fam("slab_concrete", "~ concrete plate 1.2 x 2.3 m", ["slab_concrete"], 970.0, [P("body", "concrete")], cls="heavy", shape="panel", conf="estimate",
    note="volume 0.405 m3 x 2400 kg/m3")
fam("slab_stone", "~ museum stone slab", ["museum_rock_plate"], 2000.0, [P("body", "stone")], cls="heavy", shape="panel", refVol=0.79, conf="estimate",
    note="volume 1.48 m3 x 2600 kg/m3 for the 2.2 x 2.2 m one")
fam("concrete_post", "~ concrete post 1.4 m", ["concrete_post"], 170.0, [P("body", "concrete")], cls="heavy", conf="estimate", note="volume 0.074 m3")
fam("pedestal_stone", "~ stone statue base", ["statue_pedestal", "statue_base"], 2000.0, [P("body", "stone")], cls="fixed", refVol=1.32, conf="estimate",
    note="statue_base: volume 1.82 m3 x 2600 kg/m3")
fam("statue_stone", "~ life-size stone statue", ["statue_king"], 800.0, [P("body", "stone", flags=("breakable",))], cls="heavy", com=(0.5, 0.45, 0.5), conf="estimate",
    note="volume 0.22-0.44 m3")
fam("stone_piece", "~ a broken piece of stone", ["king_broken"], 60.0, [P("body", "stone")], refVol=0.04, conf="estimate",
    note="its box about 60 % full of stone")
fam("pallet_bricks", "~ full pallet of bricks", ["pallet_bricks"], 2000.0, [P("body", "ceramic")], cls="heavy", conf="estimate",
    note="its box less the pallet holds about 890 bricks of 2.3 kg")
fam("cement_pile", "~ a pallet-sized pile of cement bags", ["cement_bag_pile"], 1400.0, [P("contents", "powder", flags=("pierceable",))], cls="heavy", fill="full",
    conf="estimate", note="volume 0.97 m3 x 1440 kg/m3")
fam("pallet_stack", "~ a stack of about eight pallets", ["pallet_stack"], 140.0, [P("frame", "wood_soft", flags=("pierceable",))], cls="heavy",
    flags=("pierceable", "flammable"), conf="estimate")
fam("pallet_truck", "~ hand pallet truck", ["pallet_truck"], 75.0, [P("frame", "steel_mild", (0, 0, 0, 1, 1, 1), 0.9, ("handle",)), P("wheel", "rubber", (0, 0, 0, 1, 0.15, 1), 0.1)],
    cls="heavy", com=(0.5, 0.2, 0.5), flags=("rolls", "handle", "conductive"), conf="estimate")
fam("carton_stack", "~ several cardboard boxes in one mesh", ["carton_stack"], 20.0, [
    P("shell", "cardboard", (0, 0, 0, 1, 1, 1), 0.35, ("pierceable",)), P("contents", "paper", (0.05, 0.02, 0.05, 0.95, 0.9, 0.95), 0.65)], fill="part", cls="carry",
    refVol=1.04, flags=("pierceable", "flammable", "breakable"), conf="estimate", note="5 kg for each 0.6 m box it holds (carton_box_f), by volume")
fam("steel_grille", "~ flat steel grille / gate panel", ["hotel_crate"], 40.0, [P("panel", "steel_mild", flags=("handle",))], cls="carry", shape="panel", refVol=0.445,
    flags=("conductive",), conf="estimate")
fam("roof_glazing", "~ steel-framed roof glazing unit", ["roof_glazing"], 150.0, [
    P("frame", "steel_mild", share=0.4), P("panel", "glass", share=0.6, flags=("breakable", "hazard"))], cls="fixed", flags=("breakable",),
    breaks="glass shards (hazard)", conf="estimate")
# P12 (Jay 2026-12-20: yes to the corrections): nine meshes that had the weight of a much smaller or bigger thing of their name
fam("fence_half", "~ half a wooden fence section (2.2 m)", [], 12.5, [P("panel", "wood_soft", flags=("pierceable",))], cls="breakable", shape="panel",
    flags=("pierceable", "breakable", "flammable"), breaks="planks", conf="estimate", note="half of fence_piece's 25 kg")
fam("glass_wall", "~ glass wall panel, 2.4 x 2.6 m", [], 150.0, [P("panel", "glass", flags=("breakable", "hazard", "sharp"))], cls="fixed", shape="panel",
    flags=("breakable",), breaks="glass shards (hazard)", conf="estimate",
    note="6.1 m2 of 10 mm glass at 25 kg/m2 (engineeringtoolbox.com float glass weight) = 153 kg; the thickness is the guess")
fam("hay_bale_round", "~ big round hay bale, 2.1 m across, 1.2 m wide", [], 500.0, [P("body", "straw", flags=("pierceable",))], cls="heavy", shape="cylinder",
    roll="y", flags=("pierceable", "flammable", "rolls"), conf="estimate",
    note="4.2 m3; a 5 x 4 ft bale weighs 245 kg (Teagasc, Bale size) = 112 kg/m3: 460 kg, denser hay more")
fam("hay_bale_pile", "~ a pile of hay bales in one mesh", [], 138.0, [P("body", "straw", flags=("pierceable",))], cls="heavy",
    flags=("pierceable", "flammable"), conf="estimate", note="six bales of hay_bale_small's 23 kg")
fam("lamp_globe", "~ big hanging globe lamp, 1.1 m across", [], 8.0, [
    P("shade", "polymer", (0, 0, 0, 1, 0.95, 1), 0.85, ("breakable",)), P("post", "steel_sheet", (0.35, 0.95, 0.35, 0.65, 1, 0.65), 0.15, (), "its mount")],
    shape="sphere", flags=("breakable",), conf="estimate")
fam("chair_timber", "~ heavy timber chair with spikes", [], 20.0, [P("frame", "wood_hard", flags=("handle", "pierceable"))],
    flags=("handle", "pierceable", "flammable"), conf="estimate")
fam("table_low", "~ small low wooden table", [], 8.0, [P("top", "wood_hard", (0, 0.89, 0, 1, 1, 1), 0.85, ("handle", "pierceable")),
    P("leg", "wood_hard", (0, 0, 0, 1, 0.89, 1), 0.15, ("handle",))], com=(0.5, 0.85, 0.5), flags=("handle", "pierceable", "flammable"), conf="estimate")
fam("magazine_stacks", "~ a row of magazine stacks", [], 30.0, [P("body", "paper", flags=("pierceable",))], flags=("pierceable", "flammable"), conf="estimate",
    note="13 stacks, 42 L of drawn paper at about 0.7 kg/L")
fam("awning_large", "~ large shop awning (4-5 m)", ["awning_large"], 25.0, [P("panel", "cloth", share=0.4, flags=("pierceable",)), P("frame", "steel_mild", share=0.6)],
    cls="fixed", shape="panel", flags=("pierceable", "flammable", "breakable"), conf="estimate")
fam("museum_case_covered", "~ museum cabinet under a cloth", ["cabinet_blanket"], 80.0, [
    P("shell", "steel_sheet", share=0.6), P("screen", "safety_glass", share=0.3, flags=("breakable",)), P("panel", "cloth", share=0.1)], cls="heavy", conf="estimate")
fam("phone_booth", "~ telephone shelter on its pole", ["phone_shelter"], 150.0, [P("shell", "steel_sheet")], cls="fixed", flags=("conductive",), conf="estimate")

def pin(family, why, meshes):
    """exact meshes -> family, with the evidence"""
    assert family in FAMILIES, family
    for m in meshes.split():
        assert m not in MESH_PINS, m
        MESH_PINS[m] = (family, why)

# --- barrels (Jay: every barrel is empty and light, only the red explosive one is heavy)
pin("drum_wood_empty", "surface Wood; texture barrel_a_medi / barrel_aa = grey staves and hoops", "barrel_a_medi barrel_b_medi barrel_aa barrel_bb")
pin("box_cardboard_small", "0.17 x 0.21 x 0.38 m", "carton_box_c")
pin("box_cardboard_big", "0.60 m cube; a television's box", "carton_box_f box_rtv_a")
pin("carton_crushed", "drawn crushed flat, 3 l", "to_carton_box_a to_carton_box_b to_carton_box_c")
pin("cardboard_flat", "drawn as folded sheets, not as a box", "cardboard_d cardboard_e cardboard_f cardboard_g cardboard_h")
pin("cardboard_pile", "drawn as 17 slabs on each other", "cardboard_a")
pin("crate_wood_small", "surface Wood; size", "wooden_box_b wooden_box_b_ho wooden_box_c")
pin("crate_plank_closed", "surface Wood; thick planks", "crate_medi_b crate_medi_a crate_medi_a_dw")
pin("crate_plank_open", "surface Wood; no lid", "crate_medi_b_opened crate_b_medi_dmg")
pin("crate_pile", "drawn as a pile of slatted crates", "crate_c")
pin("crate_wood_big", "surface Wood; a 1.2 m cube", "crate_full_a crate_full_b")
pin("hay_block", "its materials are hay_plane_a and hay_plane_b", "hay_crate_box_b")
pin("crate_plastic_lid", "surface Plastic; 14 mm thick", "box_plastic_top")
pin("crate_plastic_big", "surface Plastic; size", "dlc_wl_stadium_crate_bottom")
pin("fish_heap", "drawn as a heap without an underside, as the fruit heaps are", "box_plastic_fish")
pin("bin_steel_small", "surface Metal; 0.45 x 0.58 x 0.45 m", "stadium_trash_bin_a")
pin("air_compressor", "surface Metal; drawn with a tank, a motor, two wheels and a pull bar", "trash_compressor_a")
pin("toolbox_plastic_empty", "surface Plastic; drawn open, nothing in it", "tools_box_b tools_box_d")
pin("toolbox_plastic_big", "surface Plastic; the same box shut", "tools_box_a tools_box_c tools_box_a_anm")
pin("case_powertool", "surface Plastic; a flat case with a grip, 0.58 x 0.10 x 0.40 m", "toolbox_a")
pin("tyre_pile", "surface Rubber; drawn as three tyres", "tire_b")
pin("ash_tray_glass", "surface Glass; drawn as a round ash tray with butts in it", "ash_tray_a")
pin("shoe", "drawn as one shoe", "shoe_b")
pin("juice_carton", "surface Plastic; a plain carton 0.14 x 0.26 x 0.08 m", "juice_a")
pin("sauce_bottle_big", "surface Plastic; drawn as a round squeeze bottle", "sauce_a")
pin("sauce_bottle_flat", "surface Plastic; drawn as a flat squeeze bottle", "sauce_b")
pin("keg_wood_empty", "texture and surface Wood; 0.37 x 0.51 m; placed 104 times, all static, none explosive", "barrel_small_ho")
pin("drum_hdpe_empty", "surface Plastic; its texture is a white drum with a black lid", "barrel_toxic_a dlc_wl_barrel_toxic_a")
pin("drum_wood_lying", "the same wooden barrel, 1.15 m long in x", "barrel_c_medi barrel_cc")
pin("barrel_wood_broken", "the same material, 0.33 m high and 2.2 m across", "barrel_d_medi barrel_dd")
# barrel_c stays steel: its node is 'oil_barrel_c', its material barrel_a's; the game's preset is burning_barrel (the Wood is the firewood standing in it)
pin("drum_hdpe_empty", "surface Plastic; barrel_b's own material", "dlc_wl_barrel_b")
pin("drum_hdpe_empty", "surface Plastic (a plastic road barrel)", "dlc_wl_safety_barrel")
pin("barrel_stand_wood", "surface Wood; size", "barrel_stand_a barrel_stand_a_log barrel_stand_a_top")
pin("rope_coil", "its only material is rope_a", "rope_barrel_a")
# --- cans, buckets, boxes
pin("gas_can_plastic_full", "surface Plastic; texture canister_a = a white moulded can", "canister_a canister_a_ho dlc_wl_canister_ho dlc_canister_ho")
pin("bucket_metal", "surface Metal", "bucket_b dlc_wl_bucket_a")
pin("bucket_wood", "surface Wood; material bucket_big_a_wood", "bucket_medi_a bucket_medi_big_a")
pin("bucket_wood", "staves 22 mm thick; its preset breaks with the wooden box's effect and sound", "chiv_bucket dlc_bucket_a")
pin("produce_heap", "surface Mud / Unknown; its only material is the fruit or the seeds", "bucket_big_a_fruits bucket_medi_big_a_fruits basket_a_fruits "
    "basket_a_medi_fruits basket_b_fruits basket_b_medi_fruits basket_c_fruits basket_c_medi_fruits basket_a_seeds_a basket_a_seeds_b basket_b_seeds_a")
pin("carton_stack", "size: two to eight of carton_box_f's 0.6 m boxes, its material", "carton_box_g carton_box_h carton_box_i")
pin("dvd_case", "size 0.15 x 0.13 x 0.01 m, surface Plastic", "cd_box_a")
pin("steel_grille", "surface Metal, 0.07 m thick", "hotel_crate_a hotel_crate_b lighthouse_tower_gate_crate")
# --- bins and rubbish
pin("bin_lid", "size 0.60 x 0.08 x 0.73 m, surface Plastic", "garbage_can_top_a")
pin("bin_steel", "surface Metal", "trash_bin_a park_trash_bin_a park_trash_bin_b")
pin("steel_flap", "surface Metal; size", "trash_bin_a_flap trash_chute trash_chute_flap dlc_trash_chute")
pin("bin_office", "size 0.30 x 0.35 m, surface Plastic", "office_trash_bin")
pin("skip_steel", "size 2.4 x 1.5 x 4.4 m, surface Metal", "trash_container_a_new trash_container_b_bags trash_container_a_top")
pin("garbage_heap", "size: many bags in one mesh", "garbage_bag_b trash_bag_a trash_bag_b trash_stock_a ot_garbage_container_a_trash")
# --- house and office
pin("trinket", "its only material is a paint stain", "barrel_stand_a_top_vis_lang_b")
pin("trinket", "size", "photograph_a table_quest_paper_a teddy_bear_toy_star")
pin("glass_drinking", "size 0.07 m across: a drinking glass, not a window pane", "glass_a glass_b")
pin("battery_small", "size 0.06 x 0.11 m: not a car battery", "battery_a accumulator_a")
pin("dvd_scatter", "size 1.43 x 1.93 m, 0.03 m high", "dvd_set_g")
pin("cabinet_wood", "surface Wood", "furniture_office_cabinet furniture_mk_cabinet_a furniture_mk_cabinet_b furniture_mk_cabinet_c furniture_int_s_dvd")
pin("shelf_board", "size 0.87 x 0.02 x 0.42 m", "furniture_office_cabinet_shelve")
pin("shelf_wood", "surface Wood", "furniture_shelf_a furniture_weapon_rack_a hotel_key_shelf")
pin("table_top_board", "size: 0.04 m thick, no legs", "ot_office_table_c ot_office_table_corner ot_office_table_corner_b")
pin("table_leg_steel", "size 0.04 x 0.83 x 0.05 m", "ot_office_table_leg_b")
pin("table_stone", "surface Stone; volume", "furniture_table_c_stone furniture_table_d_stone")
pin("table_wood_large", "volume; material furniture_table_b_wood (treasure_table's Stone is a loose choice)", "furniture_table_b treasure_table")
pin("hospital_bed", "an operating table on its column", "operation_table_a")
pin("lamp_large", "size", "lamp_b lamp_pot_a ot_jump_lamp_b ot_jump_lamp_b_dam lab_lamp_a")
pin("detector_small", "size 0.13 x 0.02 m", "alarm_lamp_b")
pin("planter_large", "size; material pot_palm_concrete", "pot_palm_a pot_palm_single_a")
pin("cushion_large", "size 0.96 x 0.51 m, material dlc_pillow_a", "dlc_pillow_a")
# --- street and building
pin("wheel_wood", "surface Wood; 1.07 m across", "medi_cart_wheel_a cart_wheel_b")
pin("slab_concrete", "texture slums_plate_a = bare concrete, surface Stone; volume", "slums_plate_a")
pin("concrete_post", "size 0.23 x 1.43 x 0.22 m: the post of the barrier", "slums_concrete_barrier_b")
pin("pallet_bricks", "volume: a whole pallet", "pallet_bricks_a dlc_pallet_brick")
pin("stone_piece", "size", "statue_pedestal_a_wall statue_king_broken_01_a statue_king_broken_02_a statue_king_broken_03_a statue_king_broken_04_a "
    "statue_king_broken_05_a statue_king_broken_06_a")
pin("cement_pile", "volume: a whole pile", "cement_bag_pile_a")
pin("pallet_stack", "size 1.25 x 1.21 x 1.26 m", "pallet_b")
pin("fence_long", "size", "fence_old_a fence_old_cracked_a dlc_fence_old_b dlc_fence_old_b_cracked")
pin("board_small", "size 0.09 x 1.26 x 0.03 m", "dlc_fence_old_c_rail")
pin("corrugated_sheet", "surface Metal", "barricade_plate_a barricade_plate_b")
pin("exhaust", "only the generator's exhaust pipe, 1.5 m", "generator_big_exhaust")
pin("roof_glazing", "size 2.3 x 4.0 m, surface Metal", "hangar_b_roof_b_glass_a hangar_b_roof_b_glass_b hangar_b_roof_b_glass_c")
pin("awning_large", "size", "sunblind_b sunblind_c")
# --- carts (c3): the word "cart" alone made all of these 25 kg
pin("pram_frame", "drawn shape: the frame and wheels of kid_cart_b, no cot", "kid_cart_c")
pin("pram_cot", "drawn shape: a cot alone, no wheels", "kid_cart_d")
pin("farm_cart_wood", "surface Wood; 3.37 x 0.36 x 1.75 m, its wheels are medi_cart_wheel_a", "medi_cart_small_a")
# P12 (Jay 2026-12-20)
pin("fence_half", "half of dlc_fence_old_c", "dlc_fence_old_c_half_a")
pin("roof_glazing", "size 3.3 x 3.3 m, glass in a frame", "museum_glass_floor stadium_glass")
pin("glass_wall", "size 2.4 x 2.6 m, 3 cm thick, no frame", "museum_glass_wall_a")
pin("hay_bale_round", "drawn round, 2.1 m across", "dlc_wl_hay_bale")
pin("hay_bale_pile", "drawn as a pile of bales", "hay_cube_pile_a")
pin("lamp_globe", "drawn as a globe 1.1 m across", "office_hanging_lamp")
pin("chair_timber", "drawn in heavy timber, 1.6 m tall", "furniture_chair_torture_a")
pin("table_low", "size 0.75 x 0.48 x 0.55 m", "furniture_mk_table")
pin("magazine_stacks", "size 0.44 x 0.41 x 0.32 m, materials magazine_stacks_a and _b: 13 stacks side by side (0.3 kg before P11, 5 before P12)", "magazine_shelf_a")
# P13 (Jay 2026-12-20: a proper concrete block)
pin("block_cmu", "0.20 x 0.20 x 0.42 m = 8 x 8 x 16 in; texture brick_a_dif: grey concrete with nine core slots; surface Stone", "brick_a dlc_destro_brick")
pin("block_cmu_12", "0.54 x 0.35 x 0.20 m, drawn with open cells, the same texture; the game's 'Carriable Brick'", "brick_ho brick_hq")
pin("block_cmu", "the single blocks a broken dlc_pallet_brick leaves: each is brick_a's 16.3 L, its material bricks_a (#01 is the wooden pallet)",
    " ".join("dlc_pallet_brick#%02d" % i for i in range(2, 24)))
