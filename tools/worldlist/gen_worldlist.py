# gen_worldlist.py - builds the WORLD LIST: a row for every mesh + skin, every inventory item and every object class of the installed game.
#   things.tsv, items.tsv, classes.tsv (this folder) and docs/world-list.md. Deterministic, LF. READ-ONLY on the game folder.
#
#   python tools/worldlist/gen_worldlist.py [--game DIR] [--check]
import collections, io, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gamedata as GD         # noqa: E402  (puts tools/propphys, weaponphys, physdata on the path)
import classify as C          # noqa: E402
import meshfile as MF         # noqa: E402
from meshfile import norm_mesh  # noqa: E402
import gen_propphys as PP     # noqa: E402
import propphys_data as PD    # noqa: E402
import weaponphys_data as WD  # noqa: E402
import check_log as CL        # noqa: E402
import risk as RK             # noqa: E402
import fill as FL             # noqa: E402
import status as ST           # noqa: E402

ROOT = GD.ROOT
DEFAULT_GAME = r"D:\Steam\steamapps\common\Dying Light"
OUT = {"things": os.path.join(HERE, "things.tsv"), "items": os.path.join(HERE, "items.tsv"), "classes": os.path.join(HERE, "classes.tsv"),
       "bad": os.path.join(HERE, "ours_risk.tsv"), "doc": os.path.join(ROOT, "docs", "world-list.md")}
SURF = PP.SURF
THING_COLS = ["mesh", "skin", "written", "source", "placed", "maps", "class", "what", "group", "status", "reason", "route", "proof", "config",
              "preset", "size", "size_from", "family", "kg", "material", "surface", "seen", "risk", "confidence"]
ITEM_COLS = ["item", "name", "category", "source", "world_mesh", "world_skin", "held_mesh", "stack", "family", "kg", "drop", "hands", "confidence"]
CLASS_COLS = ["class", "placed", "maps", "meshes", "kind", "touch", "what", "note", "confidence"]
COLLAPSE = {"character", "gore", "effect", "editor-only", "weapon"}    # groups whose UNUSED skins share one row per mesh (the count is in the row)

class Thing:
    __slots__ = ("mesh", "skin", "raw", "rawskin", "counts", "classes", "surf", "used", "unused")
    def __init__(self, mesh, skin):
        self.mesh, self.skin, self.raw, self.rawskin = mesh, skin, "", ""
        self.counts, self.classes = collections.Counter(), collections.Counter()   # map -> copies, class -> copies
        self.surf, self.used, self.unused = collections.Counter(), set(), 0

class World:
    """everything read from the game, joined per mesh + skin"""
    def __init__(self, game, log=lambda *a: None):
        self.g = GD.Game(game)
        log("paks read: %d maps" % len(self.g.maps))
        self.meshes = MF.read_meshes(game)
        self.named = self.g.names
        self.swaps, self.roots, self.presets = self.g.swaps(), self.g.chunk_roots(), self.g.presets()
        self.cpre, self.items, self.carry, self.texts = self.g.class_presets(), self.g.items(), self.g.carriables(), self.g.texts()
        self.ours = {(norm_mesh(m), s.lower()) for m, s in self.g.ours()}
        self.seen = CL.load_seen()
        self.proof = load_evidence()
        self.things = {}
        self.classes = {}      # class -> dict(n, maps, meshes)
        self.objects = []      # (map, mesh, skin, class, world matrix 3x4, type or None): the placed copies that have a mesh
        self._place()
        self._use()
        self._skins()
        log("%d mesh + skin rows" % len(self.things))

    def thing(self, mesh, skin, raw="", rawskin=None):
        k = (mesh, skin.lower())
        t = self.things.get(k)
        if not t: t = self.things[k] = Thing(*k)
        if raw and not t.raw: t.raw = raw
        if rawskin is not None and not t.rawskin: t.rawskin = rawskin
        return t

    def object_mesh(self, o):
        """(mesh as written, skin, 'own' | 'preset' | '') of a placed object; a door's or a container's mesh is in the preset it was made from"""
        f = dict(o.fields)
        for k in ("MeshName", "m_sMeshName", "m_MeshName"):
            if f.get(k): return f[k], f.get("SkinName") or f.get("m_SkinName") or f.get("m_sSkinName") or "Default", "own"
        p = self.cpre.get(o.cls.lower(), {})
        for v in o.preset.split(";")[1::2]:
            q = p.get(v.lower(), {})
            if q.get("MeshName"): return q["MeshName"], f.get("SkinName") or q.get("SkinName") or "Default", "preset"
        return "", "", ""

    def _place(self):
        for mp in sorted(self.g.maps):
            d = self.g.maps[mp]
            T = [self.thing(norm_mesh(t.mesh), t.skin, t.mesh, t.skin) for t in d["types"]]
            for i in d["inst"]:
                t = T[i.type]
                t.counts[mp] += 1; t.classes["static"] += 1
                if d["types"][i.type].surface is not None: t.surf[d["types"][i.type].surface] += 1
            for t in T: t.used.add("placed")
            for o in d["objs"]:
                c = self.classes.setdefault(o.cls, dict(n=0, maps=set(), meshes=collections.Counter(), preset=0))
                c["n"] += 1; c["maps"].add(mp)
                m, s, how = self.object_mesh(o)
                if not m: continue
                n = norm_mesh(m)
                t = self.thing(n, s, m.replace("\\", "/").split("/")[-1], s)
                t.counts[mp] += 1; t.classes[o.cls] += 1; t.used.add("placed")
                c["meshes"][n] += 1; c["preset"] += how == "preset"
                self.objects.append((mp, n, s.lower(), o.cls, o.matrix))

    def first_skin(self, mesh):
        s = self.meshes.get(mesh, {}).get("skins") or ["Default"]
        return next((x for x in s if x.lower() == "default"), s[0])

    def _use(self):
        """rows that a script needs: the swap list, the physics presets, the items, our own list"""
        for r in self.swaps:
            for s in ([r["skin"]] if r["skin"] else [self.first_skin(r["mesh"])]): self.thing(r["mesh"], s).used.add("swap list")
            if r["replace"]: self.thing(r["replace"], self.first_skin(r["replace"])).used.add("swap list")
        for (m, s) in self.roots: self.thing(m, s or self.first_skin(m)).used.add("physics preset")
        for m, s in self.ours: self.thing(m, s).used.add("our list")
        self.itemMesh = collections.defaultdict(set)      # mesh -> {(item, 'world' | 'held')}
        for i in self.items:
            w, h = item_meshes(i["f"])
            for m, kind in ((w, "world"), (h, "held")):
                if not m: continue
                s = WD_unq(i["f"].get("Skin", "")) or self.first_skin(norm_mesh(m))
                self.itemMesh[norm_mesh(m)].add((i["name"], kind))
                self.thing(norm_mesh(m), s, m, s).used.add("item")
        for i in self.carry:
            m = i["f"].get("pickup_mesh")
            if m:
                self.itemMesh[norm_mesh(m)].add((i["name"], "carried"))
                self.thing(norm_mesh(m), i["f"].get("pickup_skin") or "default", m, i["f"].get("pickup_skin")).used.add("item")

    def _skins(self):
        """every skin of every mesh in the packs; every mesh name that only a script has"""
        have = collections.defaultdict(set)
        for m, s in self.things: have[m].add(s)
        self.hl = 0
        for m, x in self.meshes.items():
            left = []
            for s in x["skins"] or ["Default"]:
                if s.lower() in have[m]:
                    t = self.things[(m, s.lower())]; t.rawskin = t.rawskin or s
                elif s.lower().endswith("_hl"): self.hl += 1
                else: left.append(s)
            if left:
                keep = left[:1] if self.group(m)[0] in COLLAPSE or "#" in m else left
                if len(keep) < len(left) and have[m]:     # a used row exists: the rest is a count on the mesh's first row
                    self.things[(m, min(have[m]))].unused += len(left)
                    continue
                for s in keep: self.thing(m, s, x["raw"], s)
                if len(keep) < len(left): self.things[(m, keep[0].lower())].unused += len(left) - len(keep)
        for m in self.named:
            if m and m not in self.meshes and m not in have: self.thing(m, "", m)

    def group(self, m):
        """(group, words): the name rules, overruled by a skeleton in the mesh file"""
        g, w = C.group_of(m)
        if self.meshes.get(m, {}).get("rig", 0) >= 3 and g not in ("gore", "weapon"): g = "character"
        return g, w

    def preset_of(self, mesh, skin):
        """the physics preset of EXACTLY this mesh + skin (ChunkRoot), or ''"""
        return self.roots.get((mesh, skin)) or self.roots.get((mesh, "")) or ""

    def swap_of(self, mesh, skin):
        """(declarations for this mesh + skin, declarations of the mesh for other skins)"""
        hit = [r for r in self.swapIdx.get(mesh, ())]
        return [r for r in hit if r["skin"] in ("", skin)], [r for r in hit if r["skin"] not in ("", skin)]

    @property
    def swapIdx(self):
        if not hasattr(self, "_si"):
            self._si = collections.defaultdict(list)
            for r in self.swaps: self._si[r["mesh"]].append(r)
        return self._si

    def size(self, t):
        """((x, y, z) whole size, centre, where from): the mesh file's geometry; else the box in the map's type table"""
        x = self.meshes.get(t.mesh)
        if x and x["half"] and max(x["half"]) > 0: return tuple(2 * h for h in x["half"]), x["centre"], "file"
        if not hasattr(self, "_mb"):
            self._mb = {}
            for mp in sorted(self.g.maps):
                for q in self.g.maps[mp]["types"]: self._mb.setdefault(norm_mesh(q.mesh), q)
        q = self._mb.get(t.mesh)
        if q and max(q.half) > 0: return tuple(2 * h for h in q.half), q.centre, "map"
        return None, None, "none"

def WD_unq(v): return v.strip().strip('"').strip("'") if v else ""

def item_meshes(f):
    """(world mesh, held mesh) of an item's fields"""
    g = lambda k: WD_unq(f.get(k, ""))
    return g("DroppedMesh") or g("Mesh"), g("InventoryMeshHq") or g("InventoryMesh") or g("Mesh")

EVIDENCE = os.path.join(HERE, "evidence.tsv")
def load_evidence(path=EVIDENCE):
    """{mesh: (class, copies met, log)}: our own clutter met in a test log as a physics object (worldlist.py harvest <log> writes it)"""
    out = {}
    if os.path.isfile(path):
        for l in open(path, encoding="utf-8"):
            p = l.rstrip("\n").split("\t")
            if len(p) >= 4 and not l.startswith("#"): out[p[0]] = (p[1], int(p[2]), p[3])
    return out

def harvest(paths, log=print):
    """reads test logs (zips, folders, files) with propphys' reader and rewrites evidence.tsv: which of OUR clutter meshes showed up as a
    physics object. A mesh the game's own list names (any skin) proves nothing about our line and is left out."""
    g = GD.Game(DEFAULT_GAME)
    theirs, ours = {r["mesh"] for r in g.swaps()}, {norm_mesh(m) for m, _ in g.ours()}
    found = load_evidence()
    for name, t in CL.texts(paths):
        if "[PROPINDEX]" not in t: continue
        tag = re.search(r"tag (\S+)", t); tag = tag.group(1) if tag else name
        n = collections.Counter()
        for cls, obj, m in set(re.findall(r"\[PROPINDEX\] \+ (\w+) ([0-9A-F]+) '([^']+)'", t)):
            if cls == "PhysicsObject": n[norm_mesh(m)] += 1
        for m, k in n.items():
            if m in ours and m not in theirs and k > found.get(m, ("", 0, ""))[1]: found[m] = ("PhysicsObject", k, tag)
    with open(EVIDENCE, "w", encoding="utf-8", newline="\n") as f:
        f.write("# our clutter meshes met in a test log as a physics object (worldlist.py harvest <log>): mesh, class, objects met, log tag\n")
        for m in sorted(found): f.write("%s\t%s\t%d\t%s\n" % ((m,) + found[m]))
    log("%d meshes of our list are proven by a log" % len(found))

# ------------------------------------------------------------------ family, kg, material
class Physics:
    def __init__(self):
        self.table, self.tokens = PP.load_table_meshes(), PP.token_order()
        self.fam = {f["key"]: f for f in PD.FAMILIES.values()} if isinstance(PD.FAMILIES, dict) else {f["key"]: f for f in PD.FAMILIES}

    def of(self, mesh):
        """(family, kg text, materials, how) from the propphys table (the one in the game); '' when it has no row"""
        k = self.table.get(mesh)
        if k: return self.family(k) + ("",)
        h = FL.of(mesh)                # our own estimate (fill.py): always with ~
        if not h or "#" in mesh: return "", "", "", ""
        if h[0]:
            f, kg, mat = self.family(h[0])
            return f, "~" + kg.lstrip("~"), mat, h[3]
        return "", "~%g" % h[1], h[2], h[3]

    def family(self, k):
        f = self.fam[k]
        share = collections.Counter()
        for p in f["parts"]: share[p["mat"]] += p.get("share") or 0
        mats = [m for m, _ in share.most_common(3)]
        return k, ("" if f["conf"] == "measured" else "~") + "%g" % f["kg"], "+".join(mats)

def weapon_phys(mesh, f, cat):
    """(family, kg) of a weapon mesh: authored in weaponphys_data.M; its fallback by item type is a guess (~)"""
    m = re.sub(r"_hq$", "", mesh)
    v = WD.M.get(m)
    if v:
        fam, kg = v if isinstance(v, (tuple, list)) else (v, None)
        return fam, "%g" % (kg or WD.F[fam]["mass"])
    if cat in ("Melee", "Firearm", "Throwable") and m not in WD.NOT_WEAPON_MESHES:
        k = WD.FALLBACK_BY_TYPE.get(WD_unq(f.get("ItemType", "")).replace("ItemType_", ""))
        if k: return k, "~%g" % WD.F[k]["mass"]
    return "", ""

# ------------------------------------------------------------------ the rows
def fmt_maps(c): return " ".join("%s:%d" % (m, n) for m, n in sorted(c.items(), key=lambda x: (-x[1], x[0])))
def clean(v): return re.sub(r"\s+", " ", str(v)).strip()

def build(game, log=lambda *a: None):
    w = World(game, log)
    ph = Physics()
    w.provenFam = {ph.of(m)[0] for m in w.proof} - {""}
    rk = RK.Risk(w, log)
    things = []
    for k in sorted(w.things):
        t = w.things[k]
        x = w.meshes.get(t.mesh)
        group, what = w.group(t.mesh)
        size, centre, sfrom = w.size(t)
        fam, kg, mat, basis = ph.of(t.mesh)
        conf = "guessed from the name"
        if group in ("character", "building", "terrain", "effect", "editor-only") and basis: fam, kg, mat, basis = "", "", "", ""
        if fam and not basis:
            pinned = [c for c in t.classes if (t.mesh, c) in PD.CLASS_PINS]     # the red barrel: barrel_a placed as ExplodingObject
            if pinned and sum(t.classes[c] for c in pinned) * 2 > sum(t.classes.values()): fam, kg, mat = ph.family(PD.CLASS_PINS[(t.mesh, pinned[0])][0])
            what = ph.fam[fam]["label"]
            if kg and size: kg = ("~" if kg.startswith("~") else "") + "%.3g" % PP.kg_for(ph.fam[fam], size)
        wf, wk = weapon_phys(t.mesh, {}, "")
        if group == "weapon" and wf:
            basis = ""; fam, kg, what, conf = wf, wk, WD.F[wf].get("label", what), "from game data"
        preset = w.preset_of(t.mesh, t.skin)
        r = dict(t=t, mesh=t.mesh, skin=t.skin, group=group, what=what, size=size, sfrom=sfrom, fam=fam, kg=kg, mat=mat, preset=preset, x=x, w=w,
                 items=sorted(w.itemMesh.get(t.mesh, ())), ph=ph)
        r["risk"] = rk.of(t.mesh, t.skin)
        ST.judge(r)
        if r.get("conf"): conf = r["conf"]
        if basis: conf += "; kg estimated: " + basis
        if x: src = "+".join(x["packs"][:3]) + ("+%d more" % (len(x["packs"]) - 3) if len(x["packs"]) > 3 else "")
        else:
            src = "script only: " + ", ".join(sorted(w.named.get(t.mesh, {"?"}))[:3])
        surf = ""
        if t.surf: s, n = t.surf.most_common(1)[0]; surf = "%d %s" % (s, SURF[s] if s < len(SURF) else "?")
        elif x and x["surface"] is not None: surf = "~%d %s" % (x["surface"], SURF[x["surface"]])
        sn = w.seen.get(t.mesh)
        raw = (t.raw or t.mesh) + " | " + (t.rawskin or t.skin or "-")
        if t.unused: raw += " (+%d unused skins)" % t.unused
        pre = w.presets.get(preset) or {}
        things.append([t.mesh, t.skin or "-", raw, src, sum(t.counts.values()), fmt_maps(t.counts),
                       " ".join("%s:%d" % (c, n) for c, n in sorted(t.classes.items(), key=lambda q: (-q[1], q[0]))), r["what"], r["group"] or "unknown",
                       r["status"], r["reason"], r["route"], r["proof"], r["config"], preset and preset + ".chs",
                       "%.2f x %.2f x %.2f" % size if size else "", sfrom, r["fam"], r["kg"], r["mat"], surf,
                       "%s %dx%s" % (sn["cls"], sn["n"], ", engine %g kg" % sn["engineKg"] if sn["engineKg"] else "") if sn else "", RK.text(r["risk"]), conf])
    log("%d things" % len(things))
    items = item_rows(w, ph)
    classes = class_rows(w)
    w.judged = things
    return w, things, items, classes, rk

def item_rows(w, ph):
    out = []
    for i in w.items:
        f = i["f"]
        world, held = (norm_mesh(m) if m else "" for m in item_meshes(f))
        cat = i["cat"].replace("CategoryType_", "")
        name = w.texts.get(WD_unq(f.get("Name", "")).strip("&").lower(), "")
        fam, kg = weapon_phys(world or held, f, cat) if cat in ("Melee", "Firearm", "Throwable") else ("", "")
        if not kg and world: fam, kg, _, _ = ph.of(world)
        drop = "yes" if world and f.get("PhysicsScript") else ("no: no mesh" if not world else "no: no physics script")
        hands = "expected, when loose or placed" if drop == "yes" else "no"
        if world and world not in w.meshes: drop, hands = "no: its mesh is in no pack", "no"
        conf = "from game data" + (", kg guessed" if kg.startswith("~") else "")
        st = WD_unq(f.get("MaxStackCount", "")) or ""
        out.append([i["name"], name, cat, i["pak"], world, WD_unq(f.get("Skin", "")), held if held != world else "", st, fam, kg, drop, hands, conf])
    for i in w.carry:
        f = i["f"]; m = norm_mesh(f.get("pickup_mesh", ""))
        kg = f.get("object_mass", "")
        out.append([i["name"], w.texts.get(f.get("description", "").replace("&amp;", "").replace("&", "").lower(), ""), "Carriable (both arms)", i["pak"], m, f.get("pickup_skin", ""), "", "1",
                    ph.of(m)[0], kg, "yes", "expected, when loose or placed", "from game data (kg is the game's own)"])
    return [[clean(v) for v in r] for r in sorted(out, key=lambda r: (r[0].lower(), r[0]))]

def class_rows(w):
    n = dict(w.classes)
    static = sum(len(d["inst"]) for d in w.g.maps.values())
    rows = [("static", static, len(w.g.maps), collections.Counter(), 0)]
    rows += [(c, d["n"], len(d["maps"]), d["meshes"], d["preset"]) for c, d in n.items()]
    for c in sorted({r["cls"] for r in w.swaps} | {v["cls"] for v in w.seen.values()}):
        if c not in n: rows.append((c, 0, 0, collections.Counter(), 0))
    out = []
    for c, k, maps, ms, pre in sorted(rows, key=lambda r: (-r[1], r[0])):
        kind, what, how = C.class_info(c)
        top = ", ".join("%s %d" % q for q in sorted(ms.items(), key=lambda q: (-q[1], q[0]))[:4])
        note = ("%d meshes: %s" % (len(ms), top) if ms else ("every mesh of the levels' simple objects" if c == "static" else "no mesh of its own"))
        if pre: note += "; %d got their mesh from a preset" % pre
        if not k: note = "never placed: the game makes it in play (swap list or test log)"
        out.append([c, k, maps, len(ms), kind or "unknown", C.KINDS[kind][0] if kind else "unknown", what or "not read yet", note,
                    {"table": "read from its name, presets and meshes", "pattern": "guessed from the name", "": "unknown"}[how]])
    return out

def tsv(cols, rows, head):
    o = io.StringIO()
    o.write("# %s\n%s\n" % (head, "\t".join(cols)))
    for r in rows: o.write("\t".join(clean(v) for v in r) + "\n")
    return o.getvalue()

def outputs(game, log=lambda *a: None):
    import worlddoc
    w, things, items, classes, rk = build(game, log)
    gen = "GENERATED by tools/worldlist/gen_worldlist.py - do not edit. "
    return {OUT["things"]: tsv(THING_COLS, things, gen + "One row per mesh + skin of the game; see docs/world-list.md"),
            OUT["items"]: tsv(ITEM_COLS, items, gen + "One row per inventory item"),
            OUT["classes"]: tsv(CLASS_COLS, classes, gen + "One row per object class; 'static' = the levels' simple objects"),
            OUT["bad"]: tsv(RK.BAD_COLS, RK.bad_rows(rk), gen + "Every placed copy of OUR clutter list that would misbehave when loose: spiked (a Spikes object stands in it),"
                            " pressed (its box goes into something fixed and solid), carries (a fixed thing lies on it). Boxes, not shapes"),
            OUT["doc"]: worlddoc.write(w, things, items, classes, rk)}

def main():
    a = sys.argv[1:]
    game = a[a.index("--game") + 1] if "--game" in a else DEFAULT_GAME
    out = outputs(game, print)
    bad = 0
    for p, t in out.items():
        old = open(p, encoding="utf-8", newline="").read() if os.path.isfile(p) else None
        if "--check" in a:
            if old != t: print("OUT OF DATE: %s" % os.path.relpath(p, ROOT)); bad = 1
            continue
        with open(p, "w", encoding="utf-8", newline="\n") as f: f.write(t)
        print("%s %s (%d lines, %d KB)" % ("wrote" if old != t else "same ", os.path.relpath(p, ROOT), t.count("\n"), len(t) // 1024))
    if "--check" in a and not bad: print("the world list is up to date")
    return bad

if __name__ == "__main__": sys.exit(main())
