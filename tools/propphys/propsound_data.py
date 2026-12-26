# propsound_data.py - PROPS PS1 (round 19, Jay 2026-12-25): what each kind of prop sounds like. Authored; gen_propsound.py checks and emits it.
#
# SETS: name -> sample stems. A stem stands for every "<stem>_NN" of the banks that are loaded in the open maps; the generator refuses a stem that
# is in no bank, a loop, and leaves out a variant longer than MAX_MS. Nearly all are the game's own "falls on the ground" samples, which the
# game ships and hardly ever plays: its collision script asks for hit_metal_XX and the like, and those are not in the banks.
MAX_MS = 3000
SETS = {
    "barrel_metal":   ["barrel_metal_collision_ground"],
    "barrel_plastic": ["barrel_plastic_collision_ground"],
    "can_metal":      ["canister_metal_collision_ground", "ambience_drop_lid_metal"],
    "can_plastic":    ["canister_plastic_collision_ground"],
    "gas":            ["gas_cylinder_collision_ground"],
    "wood":           ["wood_medium_collision_ground", "blunt_wood"],
    "wood_chair":     ["wood_medium_collision_ground", "baseball_wood_collision_ground"],
    "chair_mix":      ["hit_wood_baseball_metal", "hit_metal_post", "canister_metal_collision_ground"],   # metal on wood, and plain metal
    "metal_solid":    ["hit_metal_post", "blunt_metal"],
    "sheet":          ["mailbox_fall", "hit_mailbox"],
    "grid":           ["grid_metal_hit_heavy"],
    "car":            ["car_collision_ground"],
    "stone":          ["brick_collision_ground"],
    "stone_small":    ["stone_small_collision_ground"],
    "rubber":         ["hit_traffic_cone", "hit_traffic_cone_heavy"],
    "glass":          ["ambience_drop_glass"],
    "bottle_glass":   ["ambience_drop_bottle_glass"],
    "bottle_plastic": ["ambience_drop_bottle_plastic"],
    "furniture":      ["furniture_fall", "wood_medium_collision_ground"],
    "soft":           ["hay_cube_collision_ground"],
    "hay":            ["hay_bale_collision_ground"],
    "produce":        ["pumpkin_fall"],
    "body":           ["body_zombie_collision_ground_light"],
    "thud":           ["blunt_sand"],                       # the game's own answer for an unknown surface (inventorystuff.scr, SRF_Unknown)
    "flesh_light":    ["hit_blunt_light"],                  # a blunt weapon on a body: the second sound of a hit on someone
    "flesh_heavy":    ["hit_blunt_heavy"],
}

# class -> (set against the world, set against flesh, set when it rolls or scrapes, loudness 0..1, the kg at which it sounds as recorded,
#           how well the enemies hear it 0..1, 1 = no flesh thump: too soft to hurt)
CLASSES = {
    "default":        ("thud", "thud", "thud", 0.70, 5.0, 0.50, 0),
    "metal_barrel":   ("barrel_metal", "barrel_metal", "barrel_metal", 1.00, 20.0, 1.00, 0),
    "plastic_barrel": ("barrel_plastic", "barrel_plastic", "barrel_plastic", 0.85, 10.0, 0.70, 0),
    "metal_bucket":   ("can_metal", "can_metal", "can_metal", 0.85, 2.0, 0.90, 0),
    "plastic_bucket": ("can_plastic", "can_plastic", "can_plastic", 0.70, 1.5, 0.55, 0),
    "wooden_crate":   ("wood", "wood", "wood", 0.90, 15.0, 0.80, 0),
    "wooden_chair":   ("wood_chair", "wood_chair", "wood_chair", 0.85, 6.0, 0.80, 0),
    "metal_chair":    ("chair_mix", "chair_mix", "chair_mix", 0.90, 5.0, 0.90, 0),
    "carton":         ("soft", "soft", "soft", 0.30, 2.0, 0.00, 1),
    "tyre":           ("rubber", "rubber", "rubber", 0.75, 10.0, 0.45, 0),
    "stone":          ("stone", "stone", "stone", 0.95, 3.0, 0.95, 0),
    "pebble":         ("stone_small", "stone_small", "stone_small", 0.70, 0.5, 0.80, 0),
    "glass":          ("glass", "glass", "glass", 0.80, 1.0, 0.90, 0),
    "glass_bottle":   ("bottle_glass", "bottle_glass", "bottle_glass", 0.80, 0.5, 0.90, 0),
    "plastic_bottle": ("bottle_plastic", "bottle_plastic", "bottle_plastic", 0.45, 0.1, 0.30, 1),
    "sheet_metal":    ("sheet", "sheet", "sheet", 0.95, 15.0, 1.00, 0),
    "metal_solid":    ("metal_solid", "metal_solid", "metal_solid", 0.90, 6.0, 1.00, 0),
    "heavy_metal":    ("car", "sheet", "sheet", 1.00, 300.0, 1.00, 0),
    "gas_cylinder":   ("gas", "gas", "gas", 0.95, 20.0, 1.00, 0),
    "cart":           ("grid", "grid", "grid", 0.90, 25.0, 1.00, 0),
    "furniture":      ("furniture", "wood", "wood", 0.90, 30.0, 0.80, 0),
    "soft":           ("soft", "soft", "soft", 0.40, 5.0, 0.00, 1),
    "sack":           ("hay", "hay", "soft", 0.60, 25.0, 0.30, 0),
    "produce":        ("produce", "produce", "soft", 0.70, 6.0, 0.40, 0),
    "body":           ("body", "body", "soft", 0.70, 75.0, 0.40, 0),
    "paper":          ("soft", "soft", "soft", 0.12, 1.0, 0.00, 1),
}

# material (tools/physdata/materials.py) -> class: a family that is not named below goes by its heaviest material, contents not counted
MATERIAL_CLASS = {
    "steel_blade": "metal_solid", "steel_mild": "metal_solid", "steel_tool": "metal_solid", "cast_iron": "metal_solid", "brass": "metal_solid",
    "copper_wire": "metal_solid", "aluminium": "sheet_metal", "steel_sheet": "sheet_metal", "wood_hard": "wooden_crate", "wood_soft": "wooden_crate",
    "wood_plywood": "wooden_crate", "rubber": "tyre", "leather": "soft", "cord_wrap": "soft", "tape_wrap": "soft", "cloth": "soft", "foam": "soft",
    "fabric_upholstery": "soft", "polymer": "plastic_bucket", "polymer_light": "plastic_bucket", "polymer_hdpe": "plastic_bucket",
    "electronics": "plastic_bucket", "lead_acid": "plastic_bucket", "concrete": "stone", "stone": "stone", "plaster": "stone", "bone": "pebble",
    "ceramic": "stone", "glass": "glass", "safety_glass": "glass", "glass_crt": "glass", "cardboard": "carton", "paper": "paper", "straw": "sack",
    "energy": "default",
}
CONTENTS = {"liquid_water", "liquid_fuel", "liquid_chem", "gas_pressurised", "powder", "ash"}

# propcat::Mat words in a name nothing knows ("some_metal_thing") -> class
WORD_CLASS = {"Wood": "wooden_crate", "Metal": "sheet_metal", "Plastic": "plastic_bucket", "Cardboard": "carton", "Glass": "glass", "Concrete": "stone",
              "Ceramic": "stone"}

# class -> the families that sound like it whatever their heaviest material is
FAMILY_CLASS = {
    "metal_barrel": "drum_steel_empty drum_toxic drum_explosive drum_burning",
    "plastic_barrel": "drum_hdpe_empty bin_wheelie bin_street water_dispenser barrier_water",
    "metal_bucket": "bucket_metal paint_can tin_can coffee_can jerry_can_steel_full milk_can pot_cooking pan_aluminium kettle watering_can spray_can "
                    "lantern hubcap extinguisher_10lb item_explosive hookah globe",
    "plastic_bucket": "gas_can_plastic_full suitcase_packed cleaning_cart toolbox_plastic toolbox_plastic_big case_powertool tv_flat candle lamp_globe",
    "plastic_bottle": "bottle_plastic sauce_bottle_big sauce_bottle_flat dvd_case toy ball_beach",
    "glass_bottle": "bottle_glass bottle_fuel crate_bottles carafe",
    "glass": "plate mug picture_frame tv_crt monitor_crt",
    "wooden_chair": "chair_wood chair_rattan chair_timber stool table_low tableware_wood jug_wood toy_wood guitar",
    "metal_chair": "chair_folding chair_aluminium chair_office chair_upholstered stool_steel table_school table_cafe table_plastic iv_stand",
    "furniture": "armchair sofa table_wood table_wood_large desk shelf_wood cabinet_wood bench_park",
    "gas_cylinder": "propane_20lb_full gas_cylinder_game gas_cylinder_tall",
    "cart": "shopping_cart trolley luggage_cart food_cart pram pram_frame wheelbarrow bicycle hospital_bed pallet_truck steel_grille",
    "sheet_metal": "ammo_can toolbox mailbox bin_steel bin_steel_small microwave washing_machine vending_machine planter_metal air_compressor "
                   "museum_case_covered electrical_box ladder server_rack",
    "heavy_metal": "dumpster skip_steel car_wreck rail_wagon atm generator_big",
    "stone": "plant_pot planter_large pallet_bricks",
    "pebble": "gravel_patch ash_tray_glass",
    "sack": "sack_cement sack_grain sandbag cement_pile basket_seeds bed_mattress",
    "produce": "pumpkin produce_heap fish_heap",
    "body": "body_bag",
    "carton": "box_cardboard carton_stack juice_carton pillow",
    "soft": "garbage_bag garbage_heap ball_football shoe",
}
