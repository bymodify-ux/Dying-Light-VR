# materials.py - THE ONE MATERIAL TABLE for WEAPONS, PROPS and PHYSICS (MAIN, test 30; decision 1 of the weapons plan).
# Owned by MAIN: a change is a REQUEST in TAB_BRIEF.md. Both generators read it:
#   tools/weaponphys/weaponphys_data.py  imports MATERIALS (its generated kWpMaterials[] index IS this order - APPEND ONLY);
#   tools/propphys/gen_propphys.py       checks its own rows against both lists every run.
# Columns: name | density kg/m3 | hardness 0..1 | edgeMax | retention | restitution | friction | game surface | brittle | note.
# MATERIALS = the shared list (weapons and props). PROP_MATERIALS = what only props use (contents: liquids and gases add mass,
# never a touched surface). A name lives in exactly one of the two.

MATERIALS = [
    # name              density hard  edgeMax ret   rest  fric  surface        brittle  note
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
