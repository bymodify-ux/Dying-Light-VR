# status.py - ONE word per row of things.tsv, with the reason, and the route that would turn it into a prop.
# Order matters: facts from the game's data first (our list, the swap list, the class a copy is placed as), then what must not be touched, then
# what is no object at all, then the judgement "would the swap work".
import re
import classify as C
import gen_propphys as PP
import propphys_data as PD

PHYS = {"PhysicsObject", "DestroyablePhysicsObject", "JointDestroyableObject", "MpcObject", "ExplodingObject"}
BREAK = {"ChunkObject", "DestroyableObject"}
BIG = 3.0          # m: a longer thing is a structure part or a vehicle, not something a hand moves
TINY = 0.02
DEFAULT_CONFIG = "single_physics_object.phx (default)"

def judge(r):
    """fills status, reason, route, proof, config, conf in the row's dict"""
    w, t, m, s, g = r["w"], r["t"], r["mesh"], r["skin"], r["group"]
    x, size = r["x"], r["size"]
    preset = r["preset"]
    phx = (w.presets.get(preset) or {}).get("phx", "") if preset else ""
    if phx and not phx.endswith(".phx"): phx += ".phx"
    r.update(config=phx or "", proof="", route="blocked", conf="")
    def out(status, reason, route="blocked", conf="", proof="", config=None):
        # MAIN 2026-12-15: the swap list (the game's and ours) names static simple objects; no log shows a ModelObject swapping
        mo = t.classes.get("ModelObject", 0)
        if mo and status in ("OURS", "PROP", "SWAPPABLE"): reason += "; %d placed as ModelObject: not reached, until a log shows one swapping" % mo
        ruled = PD.CLUTTER_RULED_OUT.get((m, s))
        if ruled and status != "OURS": reason += "; " + ruled
        r.update(status=status, reason=reason, route=route, proof=proof, conf=conf or r["conf"])
        if config is not None: r["config"] = config
    static = t.classes.get("static", 0)
    kinds = {}
    for c, n in t.classes.items():
        if c != "static": kinds.setdefault(C.class_info(c)[0] or "unknown", []).append((c, n))
    nk = lambda *ks: sum(n for k in ks for _, n in kinds.get(k, ()))
    names = lambda *ks: ", ".join("%d %s" % (n, c) for k in ks for c, n in sorted(kinds.get(k, ()), key=lambda q: (-q[1], q[0])))
    guarded = nk("logic", "container", "vehicle", "character", "unknown")
    hit, other = w.swap_of(m, s)
    live = [h for h in hit if h["reason"]]
    # a settings file is loaded by the map's name (dynamic_objects_settings_<map>.scr, gamedll); _gaas_slums fits no installed map. A list that
    # only The Following loads does nothing for copies in the other maps: with most copies elsewhere the row is judged as not swapped, with a note
    elsewhere = ""
    if live and not any(h["where"] == "every map" for h in live):
        own = sum(n for mp, n in t.counts.items() if mp == "wasteland") if any(h["where"] == "The Following" for h in live) else 0
        if t.counts and own * 2 < sum(t.counts.values()):
            elsewhere = "; the game itself swaps it for a %s, but only in %s" % (live[0]["cls"], " / ".join(sorted({h["where"] for h in live})))
            live = []
    cls = live[0]["cls"] if live else ""
    when = PP.reason_names(live[0]["reason"]) if live else ""
    where = "" if not live or any(h["where"] == "every map" for h in live) else " (only in %s)" % ", ".join(sorted({h["where"] for h in live}))
    also = "; %s stay as they are" % names("logic", "container", "vehicle", "character", "unknown") if guarded else ""
    proven = w.proof.get(m)
    famProof = "expected" + (" (another %s is proven)" % r["fam"] if r["fam"] and r["fam"] in w.provenFam else "")

    # ---- 1. broken pieces
    if "#" in m: return out("PROP", "a broken-off piece: the game makes it loose when the whole breaks", "none", "from game data")
    # ---- 2. our own list
    if (m, s) in w.ours:
        note = ""
        if cls: note = "; the game ALSO declares it itself as %s" % cls
        elif hit: note = "; the game lists it as never"
        return out("OURS", "our clutter list makes it a PhysicsObject%s%s" % (note, also), "none", "from game data",
                   "proven for the mesh: a %s in the log of %s" % (proven[0], proven[2]) if proven else famProof, r["config"] or DEFAULT_CONFIG)
    # ---- 3. the game's swap list
    if cls in PHYS: return out("PROP", "the game swaps its level copies for a %s on %s%s%s" % (cls, when, where, also), "none", "from game data")
    if cls in BREAK: return out("PROP", "the game makes it a %s on %s: it stands fixed until it breaks into loose pieces%s%s" % (cls, when, where, also), "none", "from game data")
    if cls in ("Container", "ComplexContainer"): return out("PROTECTED", "the game makes it a %s: a container that is searched for loot%s%s" % (cls, where, also), conf="from game data")
    if cls in ("ItemSpawner", "ItemSpawnerRandom"): return out("ITEM", "the game turns it into an item to pick up (%s)%s" % (cls, where), "spawn", "from game data")
    if cls: return out("PROTECTED", "the game makes it a %s: %s" % (cls, C.class_info(cls)[1] or "game logic"), conf="from game data")
    # ---- 4. placed as a class with logic, with no static copy that a swap could take
    if guarded and guarded >= static + nk("model", "lamp", "physics", "break", "item"):
        return out("PROTECTED", "placed as %s: %s" % (names("logic", "container", "vehicle", "character", "unknown"),
                   C.class_info(max(((n, c) for k in ("logic", "container", "vehicle", "character", "unknown") for c, n in kinds.get(k, ())))[1])[1] or "class not read yet"), conf="from game data")
    # ---- 5. no object at all
    if g in ("effect", "editor-only"): return out("NOT-A-THING", {"effect": "an effect, decal or light card", "editor-only": "an invisible helper of the editor or the game code"}[g] + " by its name", "blocked")
    if x is None and not t.counts and not r["items"]:
        if re.match(r".*_-?\d+x-?\d+$", m): return out("STRUCTURE", "a terrain tile by its name; no pack has its mesh")
        return out("NOT-A-THING", "only a name in a script: no pack has a mesh with it, so it cannot be shown or made physical")
    # ---- 6. the game's own physics
    if nk("physics", "break") and nk("physics", "break") >= static:
        c = kinds.get("physics") or kinds.get("break")
        return out("PROP", "placed as %s%s" % (names("physics", "break"), also), "none", "from game data")
    # ---- 7. must not be loosened
    why = C.protect_name(m)
    if g == "character": return out("PROTECTED", "a person, an infected or a part of one: the AI and ragdoll code own it")
    if why and "by its name" in why and why.startswith(("a door", "a switch")) and re.search(r"_(wall|fence|house|fronts|roof|ceil|floor|marq|pizza_fence)_", "_" + m + "_") and not re.search(
            r"_(door|gate|hatch|switch)(_[a-z0-9]{1,2}|_anm|_anim)*_$", "_" + m + "_"): why = None    # a wall WITH a doorway is a wall
    part = g in ("vehicle part", "furniture") and why and why.startswith("a door")      # a car's or a cabinet's door opens nothing: no game logic
    if why and not part: return out("PROTECTED", why + also)
    if g in ("building", "terrain"): return out("STRUCTURE", "part of a %s" % g if g == "building" else "terrain or road")
    if g == "plant" : return out("STRUCTURE", "a plant that grows in the ground or on a wall: loosened, it would fall over")
    # ---- 8. items
    if g == "weapon" or r["items"]:
        if not static:
            what = "inventory item " + ", ".join(sorted({i for i, _ in r["items"]})[:3]) if r["items"] else "a weapon or ammunition mesh no item uses"
            if not r["items"]: return out("NEEDS-WORK", what + ", and it is not placed: an item would have to be made for it")
            return out("ITEM", what + ": loose only when it is dropped or placed as an item", "spawn", "from game data")
    if g == "vehicle": return out("NEEDS-WORK", "a whole vehicle: it needs a body of several parts and a mass of hundreds of kg")
    if g == "gore": return out("NEEDS-WORK", "a body or body part as a plain model: the game's own bodies are ragdolls, this one has no joints")
    if not g: return out("UNKNOWN", "nothing in its name or in the game's data says what it is")
    # ---- 9. could it be loosened?
    if x is None and not static and not nk("model", "lamp", "item"): return out("NEEDS-WORK", "no pack has its mesh: it cannot be shown")
    miss = []
    if not size: miss.append("its size is not known")
    else:
        if max(size) > BIG: miss.append("it is %.1f m long" % max(size))
        if min(size) < 0.012 and max(size) > 0.5 or min(size) < 0.004 and max(size) > 0.3: miss.append("it has no thickness: a painted sheet")
        if max(size) < TINY: miss.append("it is too small to hold")
    if C.hung(m): miss.append("by its name it hangs on or is fixed to something, and would drop")
    if part: miss.append("it is the door of a %s and sits on it" % ("vehicle" if g == "vehicle part" else "piece of furniture"))
    if x and x["nodes"] > 1 and x["geo"] > 1 and re.search(r"_(anm|anim)$", m): miss.append("it is an animated model of %d parts" % x["geo"])
    if nk("lamp") and nk("lamp") >= static: miss.append("placed as a lamp (%s): its light is a part of the object" % names("lamp"))
    if not static:
        if nk("model"): miss.append("placed only as %s, which the swap list is not known to reach" % names("model"))
        elif nk("item"): return out("ITEM", "placed as %s" % names("item"), "spawn", "from game data")
        elif not nk("lamp"): miss.append("no copy of it is placed in any map, so there is nothing to swap: it would have to be spawned")
    cfg = r["config"] or DEFAULT_CONFIG
    note = "; the game swaps it with another skin (%s as %s)" % (", ".join(sorted({o["skin"] for o in other})[:3]), other[0]["cls"]) if other else ""
    note += elsewhere
    # not a blocker: cardboard_c / d / e and cd_box_a have none and came loose in test 40, and most dropped items have none
    if x and not x["collision"] and not preset: note += "; its mesh has no collision shape of its own, so a touch or a shot may not set the swap off"
    if hit and not elsewhere: note += "; the game lists it as NEVER to be swapped"
    if miss: return out("NEEDS-WORK", "; ".join(miss) + note + also, "clutter+config" if static else "spawn", proof="expected", config=cfg)
    return out("SWAPPABLE", "static in the level, one object, %.2f m at most%s%s" % (max(size), note, also), "clutter", proof=famProof, config=cfg)
