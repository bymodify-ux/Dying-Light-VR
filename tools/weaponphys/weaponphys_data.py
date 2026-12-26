# weaponphys_data.py - the AUTHORED half of the physical weapon inventory (Jay 2026-12-13: "build physical bodies for every single
# weapon in the game ... grab anywhere on the weapons, and all sides will affect the enemies or environment ... a wood hilt that has a
# metal sickle edge, a rubber handle wrapped around a metal machete ... these physics extend the weapon's body parts as attachments
# are attached ... rarity no longer determines damage: force, speed, weight, dull or sharp, material").
#
# gen_weaponphys.py joins this with the GAME's data (every Item(...) in the inventory scripts of the installed paks, so every weapon the
# game can spawn is covered) and the measured geometry of each in-hand mesh (bladeline_table.inc: shaft direction, tip, oh_ hit boxes).
#
# UNITS: metres, kilograms, kg/m3. Shaft positions s are metres along the weapon's shaft from its Holder (the hand point the game
# draws it from): s < 0 is the pommel / butt side, s > 0 toward the working end.
#
# HOW A PART IS PLACED. Each family is a list of parts. A part's span [s0, s1] uses ANCHORS measured from the mesh:
#   'b' = the butt (the lowest box start, else the family's butt), 't' = the tip (the mesh's measured tip),
#   'g' = the grip end (the handle box's end when the boxes show one, else gripFrac of the length),
#   'h' = the head start (the first box across the shaft / the working box, else headFrac of the length).
# An anchor may carry an offset in metres: ('g', 0.02). A plain float is a fraction of the b..t length from the butt.
# reach = how far the part stands out from the shaft line (m) on its working side; thick = its thickness (m); fill = how solid its
# bounding slab is (a hollow pipe 0.35, a solid bar 0.8); mass is shared over the parts by density x volume, then scaled so the whole
# weapon weighs the family's real mass.

# ---------------------------------------------------------------------------------------------------------------------------------
# MATERIALS live in MAIN's tools/physdata/materials.py (the one table for WEAPONS, PROPS and PHYSICS - test 30).
import os as _os, sys as _sys
_sys.path.insert(0, _os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "physdata"))
from materials import MATERIALS  # noqa: E402,F401  - MAIN's one table, tools/physdata/materials.py (test 30)

# ---------------------------------------------------------------------------------------------------------------------------------
# PART ROLES (what the part IS - the physics decides what it DOES from role + edge + material):
ROLES = ["grip", "haft", "guard", "pommel", "blade", "head", "poll", "spike", "face", "barrel", "plate", "body", "stock", "limb",
         "string", "chain", "hook", "attachment"]
# EDGES: none | single (one cutting rim; the spine side is resolved at runtime from the swing trail) | double (both rims) |
# inner (the concave rim of a curved blade: sickle, scythe, hook) | outer (the convex rim: khopesh, curved axe bit) |
# serrated (saw teeth: tear more than slice) | chain (powered saw chain)
EDGES = ["none", "single", "double", "inner", "outer", "serrated", "chain"]
# FLAGS on a part: point = its far end pierces | face = a flat striking face | hazard = grabbing it bare cuts the hand |
# nograb = cannot be held there (an energy effect, a string) | powered = moves on its own (chainsaw chain) | hollow = a tube
FLAGS = ["point", "face", "hazard", "nograb", "powered", "hollow"]

def P(role, mat, s0, s1, reach, thick, fill=0.8, edge="none", sharp=0.0, flags=(), name=None):
    assert role in ROLES and edge in EDGES and all(f in FLAGS for f in flags), (role, edge, flags)
    assert isinstance(fill, float) and isinstance(sharp, float) and (edge == "none" or sharp > 0), (role, edge, sharp)
    return dict(role=role, mat=mat, s0=s0, s1=s1, reach=reach, thick=thick, fill=fill, edge=edge, sharp=sharp, flags=tuple(flags),
                name=name or role)

# ---------------------------------------------------------------------------------------------------------------------------------
# FAMILIES. mass = the real weapon's mass (kg). butt / gripFrac / headFrac are used only when the mesh has no boxes. hands = 1 / 2 the
# natural way it is used (the game's TwoHanded is kept separately). Parts in drawing order from the butt.
F = {}
def fam(key, label, mass, parts, butt=-0.10, gripFrac=0.25, headFrac=0.80, hands=1, cls="melee", note="", tip=None):
    F[key] = dict(key=key, label=label, mass=mass, parts=parts, butt=butt, gripFrac=gripFrac, headFrac=headFrac, hands=hands,
                  cls=cls, note=note, tip=tip)

# The working length (tip, m from the Holder) of a family whose meshes have no measured row (guns, shields, throwables): the real
# object's length forward of the hand.
DEFAULT_TIP = {
    "pistol": 0.17, "revolver": 0.25, "smg": 0.40, "rifle": 0.60, "shotgun": 0.70, "launcher": 0.55, "chainsaw": 0.80,
    "bow": 0.55, "crossbow": 0.45, "shield_round": 0.40, "shield_riot": 0.60, "fists": 0.06, "knuckles": 0.10,
    "throw_knife": 0.20, "throw_axe": 0.25, "shuriken": 0.05, "grenade": 0.06, "canister": 0.45, "rock": 0.08,
    "soft_throwable": 0.08, "bottle": 0.25, "dynamite": 0.20, "mine": 0.10, "wand": 0.30, "blob": 0.06, "toy": 0.30,
    "meat_hook": 0.18, "hand_saw": 0.50,
}

# ---- knives and short blades ----
fam("knife_short", "short knife (fixed blade, rubber/polymer handle)", 0.16, [
    P("pommel", "steel_mild", 'b', ('b', 0.01), 0.012, 0.018),
    P("grip", "rubber", ('b', 0.01), 'g', 0.013, 0.020, 0.8, name="rubber handle over the tang"),
    P("guard", "steel_mild", 'g', ('g', 0.008), 0.020, 0.008),
    P("blade", "steel_blade", ('g', 0.008), 't', 0.016, 0.0035, 0.55, "single", 0.85, ("point", "hazard")),
], gripFrac=0.40)
fam("knife_long", "long knife / bowie (wood or micarta scales)", 0.30, [
    P("pommel", "brass", 'b', ('b', 0.012), 0.014, 0.020),
    P("grip", "wood_hard", ('b', 0.012), 'g', 0.014, 0.022, 0.85, name="wood scales riveted on a full tang"),
    P("guard", "brass", 'g', ('g', 0.01), 0.028, 0.008),
    P("blade", "steel_blade", ('g', 0.01), 't', 0.020, 0.0045, 0.55, "single", 0.85, ("point", "hazard")),
], gripFrac=0.30)
fam("cleaver", "meat cleaver (wood handle, heavy rectangular blade)", 0.50, [
    P("grip", "wood_hard", 'b', 'g', 0.014, 0.022, 0.85, name="wood handle"),
    P("blade", "steel_blade", 'g', 't', 0.075, 0.005, 0.85, "single", 0.65, ("hazard",), name="cleaver blade (wide, no point)"),
], gripFrac=0.45)
fam("machete", "machete (rubber-wrapped handle, thin long blade)", 0.55, [
    P("grip", "rubber", 'b', 'g', 0.015, 0.024, 0.85, name="rubber handle over the steel tang"),
    P("blade", "steel_blade", 'g', 't', 0.035, 0.003, 0.65, "single", 0.75, ("point", "hazard")),
], gripFrac=0.27)
fam("machete_heavy", "heavy / custom machete (tape-wrapped grip, thick blade)", 0.75, [
    P("grip", "tape_wrap", 'b', 'g', 0.016, 0.026, 0.85, name="taped grip"),
    P("guard", "steel_mild", 'g', ('g', 0.01), 0.030, 0.006),
    P("blade", "steel_blade", ('g', 0.01), 't', 0.040, 0.0045, 0.65, "single", 0.75, ("point", "hazard")),
], gripFrac=0.30)
fam("reed_knife", "reed knife / brush hook (wood handle, hooked blade)", 0.45, [
    P("grip", "wood_hard", 'b', 'g', 0.015, 0.024, 0.85),
    P("blade", "steel_blade", 'g', 'h', 0.030, 0.0035, 0.6, "single", 0.7, ("hazard",)),
    P("hook", "steel_blade", 'h', 't', 0.055, 0.0035, 0.5, "inner", 0.7, ("point", "hazard"), name="hooked end (concave edge)"),
], gripFrac=0.35, headFrac=0.80)
fam("sickle", "sickle (wood handle, curved steel blade, edge on the INSIDE curve)", 0.30, [
    P("grip", "wood_hard", 'b', 'g', 0.016, 0.026, 0.85, name="wood handle"),
    P("blade", "steel_blade", 'g', 't', 0.20, 0.003, 0.25, "inner", 0.8, ("point", "hazard"),
      name="curved blade: the concave rim cuts, the convex back is blunt"),
], gripFrac=0.30)
fam("khopesh", "khopesh (bronze-style sickle sword, edge on the OUTER curve)", 1.00, [
    P("grip", "leather", 'b', 'g', 0.016, 0.026, 0.85, name="leather-wrapped grip"),
    P("haft", "steel_blade", 'g', 'h', 0.020, 0.008, 0.8, name="straight blunt shank"),
    P("blade", "steel_blade", 'h', 't', 0.060, 0.005, 0.5, "outer", 0.7, ("point", "hazard"), name="hooked blade, convex rim cuts"),
], gripFrac=0.18, headFrac=0.50)
fam("hand_saw", "hand saw (plastic pistol grip, toothed blade)", 0.45, [
    P("grip", "polymer", 'b', 'g', 0.050, 0.025, 0.45, name="closed plastic pistol grip"),
    P("blade", "steel_blade", 'g', 't', 0.060, 0.0009, 0.8, "serrated", 0.9, ("hazard",), name="toothed blade (tears, no stab)"),
], gripFrac=0.25)
fam("meat_hook", "meat hook (steel hook, wood T-handle)", 0.25, [
    P("grip", "wood_hard", 'b', 'g', 0.050, 0.025, 0.7, name="wood T-handle"),
    P("hook", "steel_mild", 'g', 't', 0.06, 0.008, 0.6, "inner", 0.5, ("point", "hazard"), name="pointed steel hook"),
], butt=-0.04, gripFrac=0.30)
fam("knuckles", "claw knuckles (brass knuckle with blades)", 0.35, [
    P("grip", "brass", 'b', 'g', 0.05, 0.012, 0.6, name="knuckle bow (worn on the fist)"),
    P("blade", "steel_blade", 'g', 't', 0.03, 0.003, 0.6, "single", 0.8, ("point", "hazard"), name="claw blades"),
], butt=-0.03, gripFrac=0.40)

# ---- swords ----
fam("sword_short", "short sword / gladius (double edge, cord-wrapped grip)", 0.90, [
    P("pommel", "steel_mild", 'b', ('b', 0.025), 0.022, 0.022),
    P("grip", "cord_wrap", ('b', 0.025), 'g', 0.015, 0.026, 0.85, name="cord-wrapped grip"),
    P("guard", "steel_mild", 'g', ('g', 0.015), 0.060, 0.010, 0.7, name="cross guard"),
    P("blade", "steel_blade", ('g', 0.015), 't', 0.024, 0.005, 0.6, "double", 0.8, ("point", "hazard")),
], gripFrac=0.22)
fam("sword_single", "single-edged sword (falchion / messer / dao, leather grip)", 1.05, [
    P("pommel", "steel_mild", 'b', ('b', 0.02), 0.020, 0.022),
    P("grip", "leather", ('b', 0.02), 'g', 0.015, 0.026, 0.85, name="leather grip"),
    P("guard", "steel_mild", 'g', ('g', 0.012), 0.045, 0.010, 0.7),
    P("blade", "steel_blade", ('g', 0.012), 't', 0.030, 0.0055, 0.6, "single", 0.8, ("point", "hazard"),
      name="single-edged blade, blunt spine"),
], gripFrac=0.22)
fam("sword_long", "longsword (two-hand grip, double edge)", 1.40, [
    P("pommel", "steel_mild", 'b', ('b', 0.035), 0.025, 0.025),
    P("grip", "leather", ('b', 0.035), 'g', 0.016, 0.028, 0.85, name="long leather grip (two hands)"),
    P("guard", "steel_mild", 'g', ('g', 0.02), 0.10, 0.012, 0.6, name="cross guard (quillons)"),
    P("blade", "steel_blade", ('g', 0.02), 't', 0.024, 0.006, 0.6, "double", 0.8, ("point", "hazard")),
], gripFrac=0.20, hands=2)
fam("sword_great", "greatsword / zweihander", 2.80, [
    P("pommel", "steel_mild", 'b', ('b', 0.04), 0.03, 0.03),
    P("grip", "leather", ('b', 0.04), 'g', 0.018, 0.030, 0.85),
    P("guard", "steel_mild", 'g', ('g', 0.025), 0.15, 0.015, 0.6),
    P("haft", "steel_blade", ('g', 0.025), ('g', 0.18), 0.022, 0.008, 0.8, name="ricasso (unsharpened, a second grip)"),
    P("blade", "steel_blade", ('g', 0.18), 't', 0.030, 0.007, 0.6, "double", 0.75, ("point", "hazard")),
], gripFrac=0.22, hands=2)
fam("scythe", "war scythe (wood haft, curved blade, edge on the inside)", 2.20, [
    P("haft", "wood_hard", 'b', 'h', 0.018, 0.032, 0.85, name="long wood haft (grab anywhere)"),
    P("blade", "steel_blade", 'h', 't', 0.12, 0.003, 0.4, "inner", 0.8, ("point", "hazard")),
], gripFrac=0.20, headFrac=0.55, hands=2)
fam("polearm", "polearm / glaive (wood shaft, blade head with spike)", 2.50, [
    P("pommel", "steel_mild", 'b', ('b', 0.04), 0.02, 0.03, name="steel butt cap"),
    P("haft", "wood_hard", ('b', 0.04), 'h', 0.018, 0.032, 0.85, name="wood shaft (grab anywhere)"),
    P("blade", "steel_blade", 'h', 't', 0.045, 0.006, 0.55, "single", 0.75, ("point", "hazard"), name="glaive blade"),
], headFrac=0.78, hands=2)
fam("sword_scifi", "sci-fi energy sword (polymer hilt, glowing blade)", 1.20, [
    P("grip", "polymer", 'b', 'g', 0.018, 0.030, 0.8, name="hilt"),
    P("blade", "steel_blade", 'g', 't', 0.030, 0.006, 0.6, "double", 0.85, ("point", "hazard")),
], gripFrac=0.25, hands=2)

# ---- axes ----
fam("axe_hatchet", "hatchet (wood handle, steel head: one bit + blunt poll)", 0.70, [
    P("grip", "wood_hard", 'b', 'g', 0.016, 0.026, 0.85, name="wood handle"),
    P("haft", "wood_hard", 'g', 'h', 0.015, 0.024, 0.85),
    P("head", "steel_tool", 'h', 't', 0.085, 0.012, 0.55, "outer", 0.65, ("hazard",), name="axe bit (sharp)"),
    P("poll", "steel_tool", 'h', 't', 0.030, 0.022, 0.8, "none", 0.0, ("face",), name="poll (blunt back of the head)"),
], gripFrac=0.45, headFrac=0.72)
fam("axe_felling", "fire / felling axe (long wood haft, heavy head: bit + poll)", 2.70, [
    P("grip", "wood_hard", 'b', 'g', 0.018, 0.030, 0.85, name="haft knob and lower grip"),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85, name="haft (grab anywhere)"),
    P("head", "steel_tool", 'h', 't', 0.11, 0.014, 0.55, "outer", 0.6, ("hazard",), name="axe bit"),
    P("poll", "steel_tool", 'h', 't', 0.045, 0.030, 0.8, "none", 0.0, ("face",), name="poll / pick (fire-axe back)"),
], gripFrac=0.30, headFrac=0.78, hands=2)
fam("axe_bearded", "bearded / viking axe (long haft, wide thin bit, small poll)", 1.80, [
    P("grip", "wood_hard", 'b', 'g', 0.017, 0.028, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.016, 0.026, 0.85),
    P("head", "steel_tool", 'h', 't', 0.16, 0.008, 0.45, "outer", 0.7, ("hazard",), name="bearded bit"),
    P("poll", "steel_tool", 'h', 't', 0.025, 0.025, 0.8, "none", 0.0, ("face",)),
], gripFrac=0.30, headFrac=0.62, hands=2)
fam("axe_double", "double-bitted battle axe (two sharp bits)", 2.60, [
    P("grip", "leather", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85),
    P("head", "steel_tool", 'h', 't', 0.14, 0.010, 0.5, "double", 0.65, ("hazard",), name="two bits (both sides cut)"),
], gripFrac=0.30, headFrac=0.62, hands=2)
fam("axe_onehand_war", "one-handed war axe (metal-banded haft)", 1.00, [
    P("grip", "leather", 'b', 'g', 0.016, 0.026, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.015, 0.024, 0.85),
    P("head", "steel_tool", 'h', 't', 0.10, 0.010, 0.5, "outer", 0.7, ("hazard",)),
    P("poll", "steel_tool", 'h', 't', 0.030, 0.020, 0.8, "none", 0.0, ("face",)),
], gripFrac=0.30, headFrac=0.55)

# ---- hammers, maces, clubs with heads ----
fam("hammer_claw", "claw hammer (wood handle, steel head: flat face + split claw)", 0.60, [
    P("grip", "wood_hard", 'b', 'g', 0.016, 0.026, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.014, 0.022, 0.85),
    P("face", "steel_tool", 'h', 't', 0.045, 0.028, 0.8, "none", 0.0, ("face",), name="striking face"),
    P("hook", "steel_tool", 'h', 't', 0.075, 0.020, 0.5, "inner", 0.3, ("point",), name="split claw (hooks, tears)"),
], gripFrac=0.50, headFrac=0.80)
fam("sledge", "sledgehammer (long haft, heavy steel head, two faces)", 4.50, [
    P("grip", "wood_hard", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85, name="haft (grab anywhere)"),
    P("head", "steel_tool", 'h', 't', 0.090, 0.065, 0.85, "none", 0.0, ("face",), name="head: two flat faces"),
], gripFrac=0.30, headFrac=0.82, hands=2)
fam("sledge_spiked", "spiked war hammer (two-handed, face + rear spike)", 3.20, [
    P("grip", "leather", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85),
    P("face", "steel_tool", 'h', 't', 0.060, 0.050, 0.85, "none", 0.0, ("face",), name="hammer face"),
    P("spike", "steel_tool", 'h', 't', 0.11, 0.02, 0.4, "none", 0.0, ("point", "hazard"), name="rear beak spike"),
], gripFrac=0.30, headFrac=0.78, hands=2)
fam("warhammer_1h", "one-handed war hammer (face + spike)", 1.20, [
    P("grip", "leather", 'b', 'g', 0.016, 0.026, 0.85),
    P("haft", "steel_mild", 'g', 'h', 0.012, 0.020, 0.6),
    P("face", "steel_tool", 'h', 't', 0.045, 0.035, 0.85, "none", 0.0, ("face",)),
    P("spike", "steel_tool", 'h', 't', 0.08, 0.016, 0.4, "none", 0.0, ("point", "hazard")),
], gripFrac=0.35, headFrac=0.70)
fam("mace", "flanged mace (steel shaft, flanged head)", 1.30, [
    P("grip", "leather", 'b', 'g', 0.016, 0.026, 0.85),
    P("haft", "steel_mild", 'g', 'h', 0.013, 0.022, 0.6, flags=("hollow",)),
    P("head", "steel_tool", 'h', 't', 0.055, 0.11, 0.55, "none", 0.0, ("face",), name="flanged head (any side strikes)"),
], gripFrac=0.30, headFrac=0.70)
fam("mace_2h", "two-handed spiked mace", 2.60, [
    P("grip", "leather", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85),
    P("head", "steel_tool", 'h', 't', 0.07, 0.14, 0.55, "none", 0.0, ("face",)),
    P("spike", "steel_tool", ('h', 0.03), 't', 0.10, 0.02, 0.3, "none", 0.0, ("point", "hazard"), name="head spikes"),
], gripFrac=0.30, headFrac=0.72, hands=2)
fam("scepter", "scepter (ornate metal rod, heavy finial)", 1.00, [
    P("grip", "brass", 'b', 'g', 0.014, 0.024, 0.8),
    P("haft", "brass", 'g', 'h', 0.012, 0.020, 0.8),
    P("head", "brass", 'h', 't', 0.05, 0.10, 0.6, "none", 0.0, ("face",), name="finial"),
], gripFrac=0.30, headFrac=0.45)
fam("skullmace", "skull mace (wood club with a skull head)", 2.00, [
    P("grip", "leather", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.020, 0.034, 0.85),
    P("head", "bone", 'h', 't', 0.075, 0.15, 0.55, "none", 0.0, ("face",), name="skull head"),
    P("spike", "steel_mild", ('h', 0.05), 't', 0.10, 0.015, 0.3, "none", 0.0, ("point", "hazard"), name="nails through the skull"),
], gripFrac=0.25, headFrac=0.50, hands=2)
fam("spiked_club", "spiked club (wood club, steel spikes at the end)", 1.00, [
    P("grip", "tape_wrap", 'b', 'g', 0.016, 0.028, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.020, 0.034, 0.85),
    P("head", "wood_hard", 'h', 't', 0.045, 0.06, 0.85, "none", 0.0, ("face",)),
    P("spike", "steel_mild", 'h', 't', 0.09, 0.008, 0.3, "none", 0.0, ("point", "hazard"), name="spikes"),
], gripFrac=0.30, headFrac=0.55)
fam("pick", "pick hammer (short haft, steel head: point + chisel)", 0.80, [
    P("grip", "rubber", 'b', 'g', 0.015, 0.024, 0.85),
    P("haft", "steel_mild", 'g', 'h', 0.012, 0.018, 0.6),
    P("head", "steel_tool", 'h', 't', 0.09, 0.018, 0.5, "none", 0.0, ("point", "hazard"), name="pick point (pierces)"),
    P("face", "steel_tool", 'h', 't', 0.04, 0.025, 0.8, "none", 0.0, ("face",), name="blunt back"),
], gripFrac=0.45, headFrac=0.78)
fam("pickaxe", "pickaxe (long haft, two pointed arms)", 2.70, [
    P("grip", "wood_hard", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.028, 0.85),
    P("head", "steel_tool", 'h', 't', 0.14, 0.022, 0.5, "none", 0.0, ("point", "hazard"), name="two pointed arms (both pierce)"),
], gripFrac=0.30, headFrac=0.82, hands=2)

# ---- blunt shafts and clubs ----
fam("pipe", "steel pipe (hollow, both ends blunt)", 1.20, [
    P("haft", "steel_mild", 'b', 't', 0.017, 0.034, 0.35, flags=("hollow",), name="pipe (grab anywhere)"),
], gripFrac=0.25)
fam("pipe_fitting", "pipe with a fitting (elbow / tee at the end)", 1.40, [
    P("haft", "steel_mild", 'b', 'h', 0.017, 0.034, 0.35, flags=("hollow",)),
    P("head", "cast_iron", 'h', 't', 0.06, 0.045, 0.6, "none", 0.0, ("face",), name="pipe fitting (heavy end)"),
], headFrac=0.80)
fam("rebar", "rebar club (steel bar set in a concrete chunk)", 6.50, [
    P("grip", "steel_mild", 'b', 'g', 0.008, 0.016, 0.8, name="bare rebar (ribbed)"),
    P("haft", "steel_mild", 'g', 'h', 0.008, 0.016, 0.8),
    P("head", "concrete", 'h', 't', 0.12, 0.20, 0.7, "none", 0.0, ("face",), name="concrete block (crumbles)"),
], gripFrac=0.30, headFrac=0.70, hands=2)
fam("rebar_bar", "bent rebar (steel bar)", 2.20, [
    P("grip", "tape_wrap", 'b', 'g', 0.010, 0.020, 0.85),
    P("haft", "steel_mild", 'g', 't', 0.010, 0.020, 0.8, flags=("point",), name="rebar (rough cut end)"),
], gripFrac=0.25, hands=2)
fam("crowbar", "crowbar (steel bar: hooked claw + flat chisel end)", 1.30, [
    P("pommel", "steel_mild", 'b', ('b', 0.06), 0.03, 0.02, 0.6, "none", 0.0, ("point",), name="flat chisel end"),
    P("haft", "steel_mild", ('b', 0.06), 'h', 0.012, 0.022, 0.8, name="hex bar (grab anywhere)"),
    P("hook", "steel_mild", 'h', 't', 0.07, 0.022, 0.6, "inner", 0.2, ("point",), name="gooseneck claw"),
], headFrac=0.80)
fam("wrench", "pipe wrench (steel, heavy jaw)", 0.90, [
    P("grip", "steel_mild", 'b', 'g', 0.016, 0.022, 0.7, name="I-beam handle"),
    P("head", "cast_iron", 'g', 't', 0.05, 0.03, 0.7, "none", 0.0, ("face",), name="jaw (heavy, toothed)"),
], gripFrac=0.65)
fam("baton", "police baton (polymer, rubber grip)", 0.55, [
    P("grip", "rubber", 'b', 'g', 0.016, 0.032, 0.85),
    P("haft", "polymer", 'g', 't', 0.014, 0.028, 0.85, name="baton shaft"),
], gripFrac=0.35)
fam("nightstick", "nightstick / truncheon (hard wood)", 0.70, [
    P("grip", "wood_hard", 'b', 'g', 0.016, 0.032, 0.85),
    P("haft", "wood_hard", 'g', 't', 0.017, 0.034, 0.85),
], gripFrac=0.30)
fam("branch", "tree branch (green wood, a side knot)", 0.70, [
    P("haft", "wood_soft", 'b', 't', 0.022, 0.040, 0.85, name="branch (grab anywhere)"),
    P("spike", "wood_soft", 'h', ('h', 0.08), 0.06, 0.025, 0.5, "none", 0.0, ("point",), name="broken side branch"),
], headFrac=0.72)
fam("plank", "wood plank / table leg (soft wood)", 0.90, [
    P("haft", "wood_soft", 'b', 't', 0.035, 0.025, 0.9, name="plank (grab anywhere)"),
])
fam("plank_nailed", "wood plank with nails", 1.00, [
    P("haft", "wood_soft", 'b', 't', 0.035, 0.025, 0.9),
    P("spike", "steel_mild", 'h', 't', 0.07, 0.004, 0.2, "none", 0.0, ("point", "hazard"), name="nails"),
], headFrac=0.55)
fam("bat_wood", "wooden baseball bat (ash, taped handle)", 0.90, [
    P("pommel", "wood_hard", 'b', ('b', 0.02), 0.030, 0.06, 0.8, name="knob"),
    P("grip", "tape_wrap", ('b', 0.02), 'g', 0.014, 0.028, 0.9, name="taped handle"),
    P("haft", "wood_hard", 'g', 'h', 0.022, 0.044, 0.9, name="taper"),
    P("barrel", "wood_hard", 'h', 't', 0.033, 0.066, 0.9, "none", 0.0, ("face",), name="barrel (sweet spot)"),
], gripFrac=0.25, headFrac=0.55, hands=2)
fam("bat_alu", "aluminium baseball bat (rubber grip, hollow)", 0.85, [
    P("pommel", "aluminium", 'b', ('b', 0.02), 0.030, 0.06, 0.5, name="knob"),
    P("grip", "rubber", ('b', 0.02), 'g', 0.014, 0.028, 0.9, name="rubber grip"),
    P("haft", "aluminium", 'g', 'h', 0.022, 0.044, 0.3, flags=("hollow",)),
    P("barrel", "aluminium", 'h', 't', 0.033, 0.066, 0.25, "none", 0.0, ("face", "hollow")),
], gripFrac=0.25, headFrac=0.55)
fam("bat_nailed", "baseball bat with nails", 1.00, [
    P("grip", "tape_wrap", 'b', 'g', 0.014, 0.028, 0.9),
    P("haft", "wood_hard", 'g', 'h', 0.022, 0.044, 0.9),
    P("barrel", "wood_hard", 'h', 't', 0.033, 0.066, 0.9, "none", 0.0, ("face",)),
    P("spike", "steel_mild", 'h', 't', 0.075, 0.004, 0.15, "none", 0.0, ("point", "hazard"), name="nails"),
], gripFrac=0.25, headFrac=0.40, hands=2)
fam("paddle", "boat oar (long wood shaft, flat blade)", 1.60, [
    P("grip", "wood_hard", 'b', 'g', 0.018, 0.032, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.018, 0.032, 0.85, name="shaft (grab anywhere)"),
    P("plate", "wood_hard", 'h', 't', 0.09, 0.015, 0.9, "none", 0.0, ("face",), name="oar blade (flat slap, thin edge)"),
], gripFrac=0.15, headFrac=0.60, hands=2)
fam("shovel", "shovel (wood haft, steel spade)", 1.90, [
    P("grip", "polymer", 'b', 'g', 0.05, 0.03, 0.4, name="D-handle"),
    P("haft", "wood_hard", 'g', 'h', 0.017, 0.030, 0.85),
    P("plate", "steel_mild", 'h', 't', 0.11, 0.002, 0.9, "single", 0.30, ("face", "point"),
      name="spade (flat face; the front rim chops)"),
], gripFrac=0.08, headFrac=0.70, hands=2)
fam("shovel_military", "folding entrenching tool (sharpened spade)", 1.00, [
    P("grip", "polymer", 'b', 'g', 0.016, 0.028, 0.8),
    P("haft", "steel_mild", 'g', 'h', 0.013, 0.022, 0.5, flags=("hollow",)),
    P("plate", "steel_tool", 'h', 't', 0.075, 0.003, 0.9, "double", 0.45, ("face", "point"), name="spade (side rims sharpened)"),
], gripFrac=0.35, headFrac=0.62)
fam("golf_club", "golf club (graphite/steel shaft, steel head)", 0.45, [
    P("grip", "rubber", 'b', 'g', 0.012, 0.024, 0.85),
    P("haft", "steel_mild", 'g', 'h', 0.007, 0.012, 0.35, flags=("hollow",)),
    P("head", "steel_tool", 'h', 't', 0.07, 0.03, 0.6, "none", 0.0, ("face",), name="club head (heavy, thin)"),
], gripFrac=0.25, headFrac=0.88, hands=2)
fam("hockey_stick", "hockey stick (wood shaft, curved blade)", 0.60, [
    P("grip", "tape_wrap", 'b', 'g', 0.015, 0.025, 0.85),
    P("haft", "wood_hard", 'g', 'h', 0.015, 0.025, 0.85),
    P("plate", "wood_hard", 'h', 't', 0.12, 0.018, 0.8, "none", 0.0, ("face",), name="blade"),
], gripFrac=0.20, headFrac=0.80, hands=2)
fam("rake", "garden rake (wood haft, steel tines)", 1.30, [
    P("haft", "wood_hard", 'b', 'h', 0.015, 0.028, 0.85),
    P("head", "steel_mild", 'h', 't', 0.18, 0.02, 0.3, "none", 0.0, ("point", "hazard"), name="tines (many points)"),
], headFrac=0.85, hands=2)
fam("frying_pan", "cast-iron frying pan", 1.50, [
    P("grip", "wood_hard", 'b', 'g', 0.014, 0.022, 0.8),
    P("plate", "cast_iron", 'g', 't', 0.13, 0.04, 0.35, "none", 0.0, ("face",), name="pan (flat bottom, rim)"),
], gripFrac=0.45)
fam("guitar", "electric guitar (maple neck, solid wood body)", 3.60, [
    P("grip", "wood_hard", 'b', 'g', 0.025, 0.03, 0.8, name="neck (hold here)"),
    P("body", "wood_hard", 'g', 't', 0.17, 0.045, 0.8, "none", 0.0, ("face",), name="guitar body"),
    P("string", "steel_mild", 'b', 'g', 0.02, 0.002, 0.05, flags=("nograb",)),
], butt=-0.40, gripFrac=0.55, hands=2)
fam("gnome", "garden gnome (concrete, held by the legs)", 4.00, [
    P("grip", "ceramic", 'b', 'g', 0.04, 0.08, 0.8, name="legs"),
    P("body", "ceramic", 'g', 't', 0.10, 0.18, 0.7, "none", 0.0, ("face",), name="gnome body (shatters)"),
], gripFrac=0.25, hands=2)
fam("signpost", "sign / stand (steel post, heavy plate or base)", 5.00, [
    P("haft", "steel_mild", 'b', 'h', 0.016, 0.03, 0.4, flags=("hollow",), name="post (grab anywhere)"),
    P("plate", "steel_mild", 'h', 't', 0.12, 0.02, 0.6, "none", 0.0, ("face",), name="sign / base plate (thin rim chops)"),
], headFrac=0.85, hands=2)
fam("cane", "walking cane (metal-capped, ornamental handle)", 0.70, [
    P("grip", "brass", 'b', ('b', 0.12), 0.04, 0.03, 0.7, name="eagle head handle"),
    P("haft", "wood_hard", ('b', 0.12), 't', 0.012, 0.024, 0.85),
], hands=1)
fam("toy", "toy / novelty (light plastic or rubber)", 0.50, [
    P("grip", "polymer_light", 'b', 'g', 0.016, 0.026, 0.8),
    P("body", "polymer_light", 'g', 't', 0.04, 0.05, 0.6, "none", 0.0, ("face",)),
], gripFrac=0.20)
fam("chicken_stick", "rubber chicken on a stick", 0.45, [
    P("haft", "wood_hard", 'b', 'g', 0.013, 0.022, 0.85),
    P("body", "rubber", 'g', 't', 0.06, 0.08, 0.5, "none", 0.0, ("face",), name="rubber chicken"),
], gripFrac=0.25)
fam("saw_on_stick", "buzz saw blade on a pole (two-handed)", 3.00, [
    P("grip", "tape_wrap", 'b', 'g', 0.018, 0.030, 0.85),
    P("haft", "steel_mild", 'g', 'h', 0.016, 0.030, 0.4, flags=("hollow",)),
    P("head", "steel_blade", 'h', 't', 0.12, 0.002, 0.9, "serrated", 0.85, ("hazard",), name="circular saw blade (all round)"),
], gripFrac=0.25, headFrac=0.85, hands=2)
fam("wrench_blade", "wrench with a welded blade", 1.10, [
    P("grip", "tape_wrap", 'b', 'g', 0.016, 0.024, 0.8),
    P("head", "steel_mild", 'g', 't', 0.05, 0.03, 0.6, "none", 0.0, ("face",)),
    P("blade", "steel_blade", ('g', 0.05), 't', 0.07, 0.004, 0.5, "single", 0.7, ("point", "hazard"), name="welded blade"),
], gripFrac=0.45)

# ---- shields and fists ----
fam("shield_round", "round wood shield (steel boss and rim)", 4.50, [
    P("grip", "wood_hard", 'b', 'g', 0.02, 0.025, 0.8, name="grip bar behind the boss"),
    P("plate", "wood_hard", 'b', 't', 0.40, 0.015, 0.9, "none", 0.0, ("face",), name="shield face (bash with the face or the rim)"),
    P("face", "steel_mild", 'g', ('g', 0.05), 0.08, 0.05, 0.5, "none", 0.0, ("face",), name="steel boss"),
], butt=-0.10, gripFrac=0.35, cls="shield")
fam("shield_riot", "riot / door shield (large plate)", 5.50, [
    P("grip", "polymer", 'b', 'g', 0.02, 0.025, 0.8),
    P("plate", "polymer", 'b', 't', 0.30, 0.008, 0.95, "none", 0.0, ("face",)),
], gripFrac=0.20, cls="shield")
fam("fists", "bare fist (the hand itself)", 0.45, [
    P("face", "bone", 'b', 't', 0.045, 0.09, 0.6, "none", 0.0, ("face",), name="knuckles"),
], butt=-0.02, cls="body")

# ---- firearms (the shaft = the bore, from the grip forward; pistol-whip and butt strikes) ----
fam("pistol", "semi-auto pistol (polymer frame, steel slide)", 0.80, [
    P("grip", "polymer", 'b', 'g', 0.016, 0.030, 0.8, name="grip / magazine well"),
    P("body", "steel_mild", 'g', 't', 0.020, 0.030, 0.6, "none", 0.0, ("face",), name="slide and barrel (muzzle strike)"),
], butt=-0.05, gripFrac=0.25, cls="gun")
fam("revolver", "revolver (steel frame, wood grips)", 1.20, [
    P("grip", "wood_hard", 'b', 'g', 0.017, 0.030, 0.8),
    P("body", "steel_mild", 'g', 't', 0.022, 0.040, 0.6, "none", 0.0, ("face",), name="frame, cylinder, barrel"),
], butt=-0.06, gripFrac=0.25, cls="gun")
fam("smg", "submachine gun (steel receiver, folding stock)", 3.00, [
    P("stock", "steel_mild", 'b', ('b', 0.20), 0.04, 0.02, 0.3, "none", 0.0, ("face",), name="stock (butt strike)"),
    P("grip", "polymer", ('b', 0.20), 'g', 0.017, 0.030, 0.8),
    P("body", "steel_mild", 'g', 't', 0.035, 0.045, 0.6, "none", 0.0, ("face",), name="receiver / barrel"),
], butt=-0.25, gripFrac=0.45, cls="gun", hands=2)
fam("rifle", "assault rifle (steel receiver, polymer furniture)", 3.60, [
    P("stock", "polymer", 'b', ('b', 0.25), 0.07, 0.04, 0.6, "none", 0.0, ("face",), name="stock (butt stroke)"),
    P("grip", "polymer", ('b', 0.25), 'g', 0.017, 0.030, 0.8, name="pistol grip"),
    P("body", "steel_mild", 'g', ('t', -0.25), 0.04, 0.05, 0.6, name="receiver / handguard (second-hand grip)"),
    P("barrel", "steel_mild", ('t', -0.25), 't', 0.012, 0.02, 0.6, "none", 0.0, ("face",), name="barrel / muzzle"),
], butt=-0.35, gripFrac=0.35, cls="gun", hands=2)
fam("shotgun", "pump shotgun (wood furniture, steel barrel)", 3.40, [
    P("stock", "wood_hard", 'b', ('b', 0.30), 0.07, 0.04, 0.8, "none", 0.0, ("face",), name="wood stock (butt stroke)"),
    P("grip", "wood_hard", ('b', 0.30), 'g', 0.017, 0.030, 0.8),
    P("body", "steel_mild", 'g', ('t', -0.35), 0.035, 0.045, 0.6, name="receiver / pump (second-hand grip)"),
    P("barrel", "steel_mild", ('t', -0.35), 't', 0.013, 0.025, 0.5, "none", 0.0, ("face", "hollow"), name="barrel / muzzle"),
], butt=-0.40, gripFrac=0.35, cls="gun", hands=2)
fam("launcher", "grenade launcher (heavy steel tube)", 3.00, [
    P("stock", "polymer", 'b', ('b', 0.20), 0.06, 0.04, 0.6, "none", 0.0, ("face",)),
    P("grip", "polymer", ('b', 0.20), 'g', 0.017, 0.030, 0.8),
    P("barrel", "steel_mild", 'g', 't', 0.025, 0.05, 0.4, "none", 0.0, ("face", "hollow")),
], butt=-0.30, gripFrac=0.40, cls="gun", hands=2)
fam("chainsaw", "chainsaw (powered chain on a steel bar)", 5.50, [
    P("grip", "polymer", 'b', 'g', 0.05, 0.03, 0.5, name="rear handle"),
    P("body", "polymer", 'g', 'h', 0.09, 0.15, 0.6, name="motor housing / front handle"),
    P("blade", "steel_blade", 'h', 't', 0.04, 0.008, 0.8, "chain", 0.9, ("hazard", "powered"), name="bar and chain (cuts while running)"),
], butt=-0.15, gripFrac=0.20, headFrac=0.45, cls="gun", hands=2)
fam("bow", "composite bow (riser + limbs + string)", 1.20, [
    P("grip", "wood_hard", 'b', 'g', 0.02, 0.03, 0.8, name="riser grip"),
    P("limb", "wood_hard", 'g', 't', 0.04, 0.012, 0.6, "none", 0.0, ("face",), name="limbs (flex - a weak strike)"),
    P("string", "cord_wrap", 'b', 't', 0.003, 0.002, 0.5, flags=("nograb",)),
], butt=-0.55, gripFrac=0.53, cls="gun", hands=2)
fam("crossbow", "crossbow (stock, steel prod, string)", 3.20, [
    P("stock", "wood_hard", 'b', 'g', 0.05, 0.04, 0.8, "none", 0.0, ("face",)),
    P("body", "wood_hard", 'g', ('t', -0.08), 0.03, 0.04, 0.8, name="tiller / rail"),
    P("limb", "steel_mild", ('t', -0.08), 't', 0.30, 0.012, 0.4, "none", 0.0, ("face",), name="prod (bow arms)"),
], butt=-0.30, gripFrac=0.35, cls="gun", hands=2)

# ---- throwables ----
fam("throw_knife", "throwing knife (one-piece steel)", 0.15, [
    P("grip", "cord_wrap", 'b', 'g', 0.012, 0.012, 0.7, name="cord-wrapped handle"),
    P("blade", "steel_blade", 'g', 't', 0.014, 0.004, 0.55, "double", 0.75, ("point", "hazard")),
], gripFrac=0.40, cls="throwable")
fam("throw_axe", "throwing tomahawk (short haft, light head)", 0.55, [
    P("grip", "wood_hard", 'b', 'g', 0.015, 0.024, 0.85),
    P("head", "steel_tool", 'h', 't', 0.07, 0.008, 0.5, "outer", 0.65, ("hazard",)),
    P("poll", "steel_tool", 'h', 't', 0.03, 0.02, 0.8, "none", 0.0, ("point",), name="spike poll"),
], butt=-0.12, gripFrac=0.55, headFrac=0.70, cls="throwable")
fam("shuriken", "throwing star (flat steel, points all round)", 0.08, [
    P("blade", "steel_blade", 'b', 't', 0.05, 0.002, 0.5, "double", 0.7, ("point", "hazard"), name="star (every point pierces)"),
], butt=-0.05, cls="throwable")
fam("grenade", "hand grenade / bomb (steel or tin casing)", 0.40, [
    P("body", "steel_mild", 'b', 't', 0.03, 0.06, 0.7, "none", 0.0, ("face",)),
], butt=-0.04, cls="throwable")
fam("canister", "gas cylinder / tank (heavy steel)", 6.00, [
    P("body", "steel_mild", 'b', 't', 0.12, 0.24, 0.35, "none", 0.0, ("face", "hollow")),
], butt=-0.25, cls="throwable", hands=2)
fam("rock", "rock / stone", 1.20, [
    P("body", "stone", 'b', 't', 0.05, 0.10, 0.8, "none", 0.0, ("face",)),
], butt=-0.05, cls="throwable")
fam("soft_throwable", "soft throwable (flesh, plant, snow, slime)", 0.40, [
    P("body", "cloth", 'b', 't', 0.05, 0.10, 0.8, "none", 0.0, ("face",)),
], butt=-0.05, cls="throwable")
fam("bottle", "glass bottle (molotov / poison bomb)", 0.60, [
    P("grip", "glass", 'b', 'g', 0.015, 0.03, 0.4, name="neck"),
    P("body", "glass", 'g', 't', 0.04, 0.08, 0.4, "none", 0.0, ("face",), name="body (shatters)"),
], butt=-0.05, gripFrac=0.35, cls="throwable")
fam("dynamite", "dynamite bundle (paper, sand-weighted)", 0.50, [
    P("body", "cloth", 'b', 't', 0.03, 0.05, 0.9, "none", 0.0, ("face",)),
], butt=-0.05, cls="throwable")
fam("mine", "land mine (steel pan)", 2.00, [
    P("body", "steel_mild", 'b', 't', 0.12, 0.06, 0.6, "none", 0.0, ("face",)),
], butt=-0.05, cls="throwable")
fam("wand", "magic wand (wood, energy effect)", 0.30, [
    P("grip", "wood_hard", 'b', 'g', 0.010, 0.016, 0.85),
    P("haft", "wood_hard", 'g', 't', 0.008, 0.012, 0.85),
], butt=-0.05, gripFrac=0.40, cls="throwable")
fam("blob", "thrown blob / energy ball (no hard body)", 0.20, [
    P("body", "energy", 'b', 't', 0.04, 0.08, 0.8, "none", 0.0, ("nograb",)),
], butt=-0.04, cls="throwable")

# ---------------------------------------------------------------------------------------------------------------------------------
# MESH -> FAMILY. Every in-hand mesh the game uses for a weapon (Item Mesh(...)). Mesh names are normalised (lower case, no .msh, no
# _hq). Where the family's real mass does not fit one mesh, (family, mass) overrides it. A mesh that is not listed falls back by
# ItemType (FALLBACK_BY_TYPE) and is flagged "fallback" in the inventory so it is easy to find and refine.
M = {
    # knives
    "wn_short_knife_a": "knife_short", "wn_short_knife_b": "knife_short", "wn_short_knife_c": "knife_short",
    "wn_short_knife_d": "knife_short", "wn_short_knife_e": "knife_short", "wn_short_knife_f": ("knife_short", 0.20),
    "wn_long_knife_a": "knife_long", "wn_long_knife_b": "knife_long", "wn_long_knife_c": "knife_long",
    "wn_long_knife_d": "knife_long", "wn_long_knife_e": "knife_long",
    "wn_cleaver_a": "cleaver", "wn_cleaver_b": "cleaver", "wn_cleaver_c": "cleaver", "wn_cleaver_d": "cleaver",
    "wn_cleaver_e": ("cleaver", 0.60), "wn_cleaver_rust": ("machete_heavy", 0.90),
    "wn_machete_a": "machete", "wn_machete_b": "machete_heavy", "wn_machete_c": "machete", "wn_machete_d": "machete",
    "wn_machete_e": "machete_heavy", "wn_machete_e_retrowave": "machete", "wn_machete_f": "machete_heavy",
    "wn_machete_g": "machete", "wn_machete_unturned": "machete",
    "wn_reed_knife_a": "reed_knife", "wn_reed_knife_b": "reed_knife", "wn_reed_knife_c": "reed_knife",
    "wn_sickle_a": "sickle", "wn_sickle_b": ("sickle", 0.35), "wn_sickle_c": ("sickle", 0.35), "wn_sickle_d": "sickle",
    "wn_sickle_e": "sickle",
    "wn_khopesh_a": "khopesh", "wn_khopesh_b": "khopesh", "wn_khopesh_hellraid": "khopesh",
    "wn_hand_saw_a": "hand_saw", "wn_meat_hook_a": "meat_hook", "wn_lacerator": ("machete_heavy", 1.00),
    "wn_mokapaw_a": "knuckles",
    # swords
    "wn_short_sword_a": "sword_short", "wn_short_sword_b": "sword_short", "wn_short_sword_c": "sword_single",
    "wn_short_sword_d": ("hand_saw", 0.90), "wn_short_sword_dao": "sword_single", "wn_short_sword_dark_knight": "sword_short",
    "wn_short_sword_knight": "sword_short", "wn_short_sword_viking": "sword_short",
    "wn_falchion_a": "sword_single", "wn_falchion_b": "sword_single", "wn_messer_a": "sword_single", "wn_messer_b": "sword_single",
    "wn_sword_f": "sword_short", "wn_sword_h_onehanded": ("sword_short", 1.20), "wn_sword_m_onehanded": "sword_single",
    "wn_long_sword_a": "sword_long", "wn_long_sword_b": "sword_long", "wn_long_sword_c": "sword_great",
    "wn_longsword_a": "sword_long", "wn_longsword_b": "sword_long", "wn_longsword_c": "sword_long",
    "wn_sword_scifi": "sword_scifi", "dlc_toy_sword": ("toy", 0.40),
    "wn_scythe_a": "scythe", "wn_polearm_a": "polearm", "wn_polearm_b": "polearm",
    # axes
    "wn_short_axe_a": "axe_hatchet", "wn_short_axe_b": "axe_hatchet", "wn_short_axe_c": "axe_hatchet",
    "wn_short_axe_d": "axe_hatchet", "wn_short_axe_e": "axe_hatchet",
    "wn_axe_f": ("axe_onehand_war", 0.90), "wn_axe_g": ("axe_onehand_war", 0.85), "wn_axe_h_onehanded": "axe_onehand_war",
    "wn_axe_a": "axe_felling", "wn_axe_b": "axe_felling", "wn_axe_c": "axe_felling", "wn_axe_d": "axe_felling",
    "wn_axe_e": "axe_felling", "wn_axe_b_twohanded_hr": ("axe_felling", 3.00), "wn_axe_u": ("axe_double", 2.80),
    "wn_axe_viking_b": "axe_bearded", "wn_hl_axe_d": "axe_double", "wn_hl_axe_gaas": "axe_double",
    "axe_guardian": ("axe_double", 3.20),
    # hammers, maces, picks
    "wn_hammer_a": "hammer_claw", "wn_hammer_b": "hammer_claw", "wn_hammer_c": "hammer_claw", "wn_hammer_d": "hammer_claw",
    "wn_hammer_e": ("hammer_claw", 0.70), "wn_hammer_i": ("spiked_club", 1.10),
    "wn_hammer_big_a": "sledge", "wn_hammer_big_b": "sledge", "wn_hammer_big_c": "sledge", "wn_hammer_big_d": "sledge",
    "wn_hammer_big_e": "sledge", "wn_hammer_big_f": "sledge", "wn_hammer_big_f_goon": ("sledge", 7.00),
    "wn_hammer_big_g": "sledge", "wn_hammer_big_hellraid_a": ("sledge_spiked", 4.00),
    "weapon_hammer_big_a_thug.msh": ("sledge", 7.00), "weapon_hammer_big_a_thug": ("sledge", 7.00),
    "wn_warhammer_b_onehanded": "warhammer_1h", "wn_warhammer_e": "sledge_spiked",
    "wn_mace_a": ("mace", 1.10), "wn_mace_a_onehanded": "mace", "wn_mace_hellraid": "mace_2h", "wn_mace_scepter": "scepter",
    "wn_skullmace_a": "skullmace", "wn_spikewpn_a": "spiked_club", "wn_spikewpn_b": ("spiked_club", 1.10),
    "wn_pick_a": "pick", "wn_pick_b": "pick", "wn_pick_c": "pick", "wn_pick_d": "pick", "wn_pick_e": "pick", "wn_pick_f": "pick",
    "wn_pickaxe_a": "pickaxe", "wn_pickaxe_b": "pickaxe",
    # blunt
    "wn_pipe_a": "pipe_fitting", "wn_pipe_b": "pipe_fitting", "wn_pipe_c": "pipe", "wn_pipe_intro": "pipe_fitting",
    "wn_night_club": ("pipe_fitting", 1.10),
    "wn_rebar_a": "rebar", "wn_rebar_b": ("rebar", 5.00), "wn_rebar_c": ("rebar_bar", 3.50), "wn_rebar_01_thug": ("rebar", 9.00),
    "wn_crowbar_a": "crowbar", "wn_little_gordon": ("crowbar", 1.40), "wn_christmascandy": ("crowbar", 1.20),
    "wn_wrench_a": "wrench", "wn_wrench_b": "wrench", "wn_wrench_c": ("wrench", 0.70), "wn_wrench_kiss": ("wrench", 1.10),
    "wn_swrench_a": "wrench_blade",
    "wn_batton_a": "baton", "wn_the_constable": ("nightstick", 0.80), "wn_eaglecane": "cane", "wn_cep_test": "nightstick",
    "wn_branch_a": "branch", "wn_log_a": "plank", "wn_log_b": "plank_nailed", "wn_log_c": "plank", "wn_log_d": ("plank", 1.10),
    "wn_baseballbat_a": "bat_alu", "wn_baseballbat_b": "bat_wood", "wn_baseballbat_c": "bat_nailed",
    "wn_hockeystick_unturned": "hockey_stick", "wn_golf_club": "golf_club", "wn_rake_unturned": "rake",
    "wn_paddle_a": "paddle", "wn_showel_a": "shovel", "wn_showel_b": "shovel", "wn_military_showel_a": "shovel_military",
    "wn_frying_pan": "frying_pan", "wn_electric_guitar_a": "guitar", "wn_dwarf": "gnome", "wn_stand_a": "signpost",
    "wn_buzz_killer": "saw_on_stick", "wn_chickenstick": "chicken_stick", "dlc_stick_chicken": "chicken_stick",
    # shields and fists
    "wn_shield_c": "shield_riot", "wn_shield_selfmade": "shield_round", "wn_shield_viking_a": "shield_round",
    "weapon_fists": "fists",
    # guns
    "wn_pistol_a": "pistol", "wn_pistol_b": "pistol", "wn_pistol_d": "pistol", "wn_pistol_e": "pistol",
    "wn_pistol_harraneagle": "pistol", "wn_pistol_scifi": "pistol", "wn_shisha_gun": ("pistol", 0.60),
    "wn_revolver_schofield": "revolver", "wn_revolver_sixshooter": "revolver", "wn_revolver_walker": ("revolver", 2.00),
    "wn_submachine_a": "smg", "wn_submachine_b": "smg", "wn_submachine_d": "smg", "wn_submachine_rust": "smg",
    "wn_smg_harraneagle": "smg",
    "wn_rifle_a": "rifle", "wn_rifle_b": "rifle", "wn_rifle_b_reddot": "rifle", "wn_rifle_c": "rifle",
    "wn_rifle_comando": "rifle", "wn_rifle_d": "rifle", "wn_rifle_retrowave": "rifle", "wn_rifle_rust": "rifle",
    "wn_shotgun_a": "shotgun", "wn_shotgun_b": "shotgun", "wn_shotgun_c": "shotgun", "wn_shotgun_d": "shotgun",
    "wn_shotgun_e": "shotgun", "wn_shotgun_f": "shotgun", "wn_shotgun_g": "shotgun",
    "wn_grenadelauncher_a": "launcher", "wn_chainsaw_a": "chainsaw",
    "wn_bow_classic_composite_a": "bow", "wn_bow_composite_a": "bow", "wn_bow_composite_b": "bow", "wn_bow_dark": "bow",
    "dlc_wn_crossbow_a": "crossbow", "dlc_wn_crossbow_a_upgrade_a": "crossbow", "wn_crossbow_f": "crossbow",
    # throwables
    "wn_throwing_knife_a": "throw_knife", "wn_throwing_knife_b": "throw_knife",
    "wn_throwing_axe_a": "throw_axe", "wn_throwing_axe_b": "throw_axe", "wn_throwing_axe_c": "throw_axe",
    "wn_shuriken_a": "shuriken", "wn_shuriken_b": "shuriken",
    "wn_grenade_a": "grenade", "wn_grenade_b": "grenade", "wn_bomb_b": ("grenade", 0.60), "smoke_granade_static": "grenade",
    "cola_can_use": ("grenade", 0.25), "item_burning_a_th": "grenade", "item_freeze_a_th": "grenade", "item_acid_a_th": "grenade",
    "wn_dynamite_a": "dynamite", "landmine_a": "mine", "gas_cylinder_a": "canister", "wn_petard_a": ("grenade", 0.30),
    "armored_rock": "rock", "bottle_e_explosive": "bottle", "wn_snowball_a": ("soft_throwable", 0.20), "head": ("soft_throwable", 4.5),
    "knar_a": "soft_throwable", "spit_grenade_blob": "blob", "wand_acid_area_a": "wand", "wand_fire_freeze": "wand",
    "paper_aircraft_b": ("toy", 0.01),
}
FALLBACK_BY_TYPE = {
    "Knife": "knife_short", "Stick": "nightstick", "TwoHandedCloseStick": "sword_long", "TwoHandedHeavyStick": "sledge",
    "Hook": "meat_hook", "Knuckles": "knuckles", "Shield": "shield_round", "Fists": "fists", "ThrowingStar": "throw_knife",
    "Pistol": "pistol", "Rifle": "rifle", "Shotgun": "shotgun", "Bow": "bow", "Crossbow": "crossbow", "Grenade": "grenade",
    "ThrowableKnife": "throw_knife", "ThrowableRock": "rock", "ThrowableStone": "rock", "Molotov": "bottle", "PoisonBomb": "bottle",
    "Decoy": "grenade", "Mine": "mine", "MagicWandThrowable": "wand", "DeveloperGrenade": "grenade", "BloodBlister": "soft_throwable",
    "ToxicSpit": "blob", "Special": "nightstick",
}
# ItemTypes / meshes that are NOT weapons (worn cosmetics thrown as Fists, mesh-less engine attacks): kept out of the body table.
NOT_WEAPON_MESHES = {"bucket_b", "bucket_rust", "cap_police", "chiv_bucket", "chivalry_helmet", "construction_helmet", "cotillion",
                     "gas_mask", "headcover_ghost_mask", "lifering_a", "magic_hat", "pumpkin_hat", "quazi_mashroom", "ribbon",
                     "skeleton_head", "teddy_bear_a", "traffic_cone_a", "unturnedhead_zombie", "zombie_farmer_hat",
                     "zombie_fire_helmet", "wn_shotgun_a_tpp", "cigarette_a", "upgrade_mode_box_a", "blueprint"}

# ---------------------------------------------------------------------------------------------------------------------------------
# ATTACHMENTS - what a crafting component physically IS once it is built onto a weapon. A blueprint (Craftplan_*, CraftplanType
# Weapon) lists its components (RequiredItem); each becomes one or more attachment parts. where: 'strike' = over the weapon's working
# end (its blade / head / barrel - the last non-grip part), 'grip' = over the grip, 'shaft' = just above the grip, 'edge' = along the
# edge if it has one, else over the strike zone. count = how many pieces one unit adds. role/edge/flags as the parts.
#   comp                  role         mat            where    count  each_kg  reach  thick  edge       sharp flags                  what
ATTACH = [
    ("Craft_Nails",        "spike",     "steel_mild",  "strike", 6,     0.006,   0.035, 0.004, "none",    0.0,  ("point", "hazard"), "nails driven through the striking end"),
    ("Craft_RazorBlade",   "blade",     "steel_blade", "edge",   2,     0.012,   0.020, 0.001, "serrated",0.95, ("hazard",),         "saw / razor blades bolted along the striking end"),
    ("Craft_MetalScrap",   "plate",     "steel_mild",  "strike", 1,     0.080,   0.010, 0.003, "none",    0.0,  ("face",),           "scrap-metal plate banding (adds weight, protects the core)"),
    ("Craft_DuctTape",     "attachment","tape_wrap",   "grip",   1,     0.020,   0.002, 0.002, "none",    0.0,  (),                  "tape wrap on the grip (better hold) and binding"),
    ("Craft_String",       "attachment","cord_wrap",   "shaft",  1,     0.010,   0.002, 0.002, "none",    0.0,  (),                  "cord binding"),
    ("Craft_Gauze",        "attachment","cloth",       "strike", 1,     0.015,   0.005, 0.005, "none",    0.0,  (),                  "cloth wrapped on the head (a wick for fire mods)"),
    ("Craft_Batteries",    "attachment","electronics", "shaft",  1,     0.100,   0.025, 0.025, "none",    0.0,  (),                  "battery pack strapped above the grip"),
    ("Craft_PowerCable",   "attachment","copper_wire", "strike", 1,     0.060,   0.006, 0.006, "none",    0.0,  (),                  "copper cable wound on the striking end (shock contacts)"),
    ("Craft_PlasticTube",  "attachment","polymer",     "shaft",  1,     0.030,   0.012, 0.002, "none",    0.0,  ("hollow",),         "plastic tube (insulator / fuel line)"),
    ("Craft_Electronics",  "attachment","electronics", "shaft",  1,     0.040,   0.020, 0.015, "none",    0.0,  (),                  "circuit / igniter housing"),
    ("Craft_TinCan",       "attachment","steel_mild",  "strike", 1,     0.030,   0.020, 0.001, "none",    0.0,  ("face",),           "tin can shell (fuel / chemical reservoir)"),
    ("Craft_Insecticide",  "attachment","steel_mild",  "shaft",  1,     0.150,   0.025, 0.025, "none",    0.0,  ("hollow",),         "aerosol canister (fuel for fire / poison mods)"),
    ("Craft_Bleach",       "attachment","polymer",     "shaft",  1,     0.120,   0.025, 0.025, "none",    0.0,  ("hollow",),         "bleach bottle reservoir (poison / chemical)"),
    ("Craft_Alcohol",      "attachment","glass",       "shaft",  1,     0.100,   0.020, 0.020, "none",    0.0,  ("hollow",),         "alcohol vial (fuel)"),
    ("Craft_Sugar",        "attachment","cloth",       "strike", 1,     0.010,   0.003, 0.003, "none",    0.0,  (),                  "sugar paste coating (no strike change)"),
    ("Craft_ToxicPlant",   "attachment","cloth",       "strike", 1,     0.005,   0.002, 0.002, "none",    0.0,  (),                  "toxic plant coating"),
    ("Craft_Lichen",       "attachment","cloth",       "strike", 1,     0.005,   0.002, 0.002, "none",    0.0,  (),                  "lichen coating"),
    ("Craft_Shroom",       "attachment","cloth",       "strike", 1,     0.005,   0.002, 0.002, "none",    0.0,  (),                  "mushroom coating"),
    ("Craft_UnderwaterAlgae","attachment","cloth",     "strike", 1,     0.005,   0.002, 0.002, "none",    0.0,  (),                  "algae coating"),
    ("Craft_PrimeTissue",  "attachment","cloth",       "strike", 1,     0.010,   0.003, 0.003, "none",    0.0,  (),                  "volatile tissue coating"),
    ("ZZZZ3_Component_SteelTubing","attachment","steel_mild","shaft",1, 0.180,   0.018, 0.002, "none",    0.0,  ("hollow", "face"),  "steel tube sleeve over the shaft (stiffer, heavier)"),
    ("ZZZZ3_Component_NutsBolts","spike","steel_mild", "strike", 4,     0.015,   0.020, 0.010, "none",    0.0,  ("face",),           "nuts and bolts studding the head (blunt knobs)"),
    ("Gaas_Soldier1_Leftover","attachment","cloth",    "strike", 1,     0.005,   0.002, 0.002, "none",    0.0,  (),                  "biological coating"),
]
# UPGRADES (Craft_Upgrade_* - the "mode box" parts that fill a weapon's CraftingSlots; rarity = how many slots). Their physical steps
# (Dam = honed edges + a weighted head, Dur = edges dull slower + a steel band, Bal = a pommel counterweight + a wrapped grip) live in
# ONE place: src/ovr2xr/weaponphys_logic.h kStepDam / kStepDur / kStepBal.
ELEMENTALS = ["None", "Poison", "ShockElectricity", "ImpactElectricity", "Burning", "Bleeding", "Freezing"]

# ---------------------------------------------------------------------------------------------------------------------------------
# MASS SHARES - the fraction of the weapon's real mass in a part (by role), where box volume misleads: a head's box is looser than the
# steel in it, and a handle hides a steel tang. Parts not listed share the rest by density x volume.
SHARES = {
    "knife_short": {"grip": 0.25, "pommel": 0.06, "guard": 0.05}, "knife_long": {"grip": 0.25, "pommel": 0.08, "guard": 0.07},
    "cleaver": {"grip": 0.15}, "machete": {"grip": 0.20}, "machete_heavy": {"grip": 0.20, "guard": 0.04},
    "reed_knife": {"grip": 0.20, "hook": 0.25}, "sickle": {"grip": 0.30}, "khopesh": {"grip": 0.15, "haft": 0.25},
    "hand_saw": {"grip": 0.25}, "meat_hook": {"grip": 0.35}, "knuckles": {"grip": 0.70},
    "sword_short": {"pommel": 0.10, "grip": 0.10, "guard": 0.08}, "sword_single": {"pommel": 0.10, "grip": 0.10, "guard": 0.07},
    "sword_long": {"pommel": 0.14, "grip": 0.10, "guard": 0.10}, "sword_great": {"pommel": 0.10, "grip": 0.08, "guard": 0.08, "haft": 0.10},
    "scythe": {"blade": 0.30}, "polearm": {"pommel": 0.05, "blade": 0.35}, "sword_scifi": {"grip": 0.20},
    "axe_hatchet": {"head": 0.45, "poll": 0.15}, "axe_felling": {"head": 0.42, "poll": 0.25}, "axe_bearded": {"head": 0.40, "poll": 0.08},
    "axe_double": {"head": 0.60}, "axe_onehand_war": {"head": 0.45, "poll": 0.12},
    "hammer_claw": {"face": 0.40, "hook": 0.18}, "sledge": {"head": 0.80}, "sledge_spiked": {"face": 0.55, "spike": 0.15},
    "warhammer_1h": {"face": 0.40, "spike": 0.15}, "mace": {"head": 0.55}, "mace_2h": {"head": 0.50, "spike": 0.10},
    "scepter": {"head": 0.40}, "skullmace": {"head": 0.35, "spike": 0.05}, "spiked_club": {"head": 0.30, "spike": 0.08},
    "pick": {"head": 0.40, "face": 0.15}, "pickaxe": {"head": 0.70},
    "pipe_fitting": {"head": 0.30}, "rebar": {"head": 0.85}, "crowbar": {"pommel": 0.10, "hook": 0.20}, "wrench": {"head": 0.55},
    "branch": {"spike": 0.05}, "plank_nailed": {"spike": 0.05}, "bat_nailed": {"spike": 0.06},
    "paddle": {"plate": 0.35}, "shovel": {"plate": 0.45, "grip": 0.08}, "shovel_military": {"plate": 0.45}, "golf_club": {"head": 0.45},
    "hockey_stick": {"plate": 0.20}, "rake": {"head": 0.30}, "frying_pan": {"grip": 0.06}, "guitar": {"body": 0.75, "string": 0.01},
    "gnome": {"grip": 0.15}, "signpost": {"plate": 0.50}, "cane": {"grip": 0.25}, "chicken_stick": {"body": 0.40},
    "saw_on_stick": {"head": 0.30}, "wrench_blade": {"head": 0.35, "blade": 0.20},
    "shield_round": {"grip": 0.03, "face": 0.12}, "shield_riot": {"grip": 0.04},
    "pistol": {"grip": 0.30}, "revolver": {"grip": 0.20}, "smg": {"stock": 0.12, "grip": 0.10},
    "rifle": {"stock": 0.15, "grip": 0.08, "barrel": 0.22}, "shotgun": {"stock": 0.20, "grip": 0.08, "barrel": 0.27},
    "launcher": {"stock": 0.12, "grip": 0.08}, "chainsaw": {"grip": 0.10, "blade": 0.20}, "bow": {"grip": 0.45, "string": 0.02},
    "crossbow": {"limb": 0.25, "stock": 0.30}, "throw_knife": {"grip": 0.30}, "throw_axe": {"head": 0.50, "poll": 0.15},
    "bottle": {"grip": 0.15}, "wand": {"grip": 0.50},
}

# ---- engine-mass checks (tools/weaponphys/check_log.py): a dropped weapon's engine physics body vs the table, over x2 apart, that is
# EXPLAINED rather than fixed. The engine's number is the dropped copy's physics body, not a design weight; the table keeps real-world.
ENGINE_MASS_NOTES = {
    "wn_bow_composite_a": "engine 17 kg for a hand bow is a physics-body default, not a weight; a composite recurve is about 1.2 kg",
    "wn_pistol_a": "engine 0.32 kg is lighter than an empty polymer pistol; real loaded pistols 0.7-0.9 kg (wn_pistol_b reads 0.72)",
    "wn_submachine_a": "engine 0.75 kg; a real submachine gun is 2.5-3.5 kg loaded",
    "wn_machete_b": "the engine weighs every machete about 0.3 kg; a real heavy-bladed machete is 0.6-0.8 kg",
    "wn_military_showel_a": "engine 0.47 kg; a steel folding entrenching tool is about 1.0-1.2 kg",
    "wn_sickle_a": "JAY TO JUDGE: the engine weighs the sickles 0.7-1.0 kg (heavier than its machetes); a real hand sickle is 0.25-0.4 kg",
    "wn_sickle_b": "JAY TO JUDGE: see wn_sickle_a",
    "wn_sickle_d": "JAY TO JUDGE: see wn_sickle_a",
    "wn_sickle_e": "JAY TO JUDGE: see wn_sickle_a",
    # test 29 (decided by WEAPONS, 2026-12-13 - the table keeps real-world weights; the engine's are density guesses)
    "wn_axe_a": "engine 1.07 kg; a 0.85 m fire axe (steel pick-head, hardwood haft) is 2.5-2.9 kg (6 lb class)",
    "wn_axe_e": "engine 0.84 kg; same 0.86 m fire axe as wn_axe_a, 2.5-2.9 kg",
    "wn_longsword_a": "engine 2.9 kg; a 1.07 m two-hand longsword is 1.1-1.6 kg (the engine's double is its box-volume guess)",
    "wn_longsword_b": "engine 2.85 kg; same longsword as wn_longsword_a",
    "wn_pipe_a": "engine 0.46 kg; 0.53 m of 1-inch steel pipe (34 mm OD, as the hit box) is about 1.3 kg before its iron fitting",
    "wn_pipe_c": "engine 0.14 kg is lighter than a 0.57 m aluminium tube; 1-inch steel pipe is 2.5 kg/m (table keeps 1.2 kg)",
    "wn_rebar_a": "engine 1.42 kg; the concrete lump's hit boxes are 0.27 x 0.25 m and 0.17 x 0.14 m - even at 40 % fill that is over "
                  "5 kg of concrete before the bar (the table's 6.5 kg is a sledgehammer-class two-hander)",
    "wn_rifle_a": "engine 10.8 kg is a density guess; an assault rifle is 3.3-4.3 kg loaded",
}

# ---- physdmg's oh_ box profile (check_log.py section 3) disagreeing with the table, investigated and decided
PROFILE_NOTES = {
    "wn_hl_axe_d": "physdmg's 3 points are box ENDS, not a spike: the haft box ends flush with the head (0.774 m vs the bits' "
                   "0.766 m) and the other two are the bits' upper corners. A double-bitted axe with no top spike - the table is right",
}

# ---- meshes held in play that are not weapons (check_log.py does not ask for a body). A held object still hits things: if it
# should, it gets a family in M instead.
HELD_NOT_WEAPONS = {
    "radio_switch": "the story radio (quest item, in the hand only during the scripted call)",
    "walkie_talkie_a": "the story walkie-talkie (quest item, no Melee / Firearm / Throwable item uses it)",
}
