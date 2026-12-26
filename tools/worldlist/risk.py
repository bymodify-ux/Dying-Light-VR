# risk.py - the test-40 lesson: what stands in, against and on the placed copies that a swap would loosen.
#
# Every copy is a box: the mesh file's box (else the map's), turned and scaled as it is placed. For each static copy of a row that could be loosened:
#   spiked    a Spikes object (class Spikes, or a level mesh the swap list turns into one) has its origin or its middle inside the copy's box
#             (+5 cm); without a size, 0.45 m around the copy's origin
#   touching  the box goes more than 3 cm into the box of another object that stays FIXED and has a collision shape
#   carries   another object's underside lies on the top of the box (-6 .. +8 cm) with its middle over it; "fixed" ones would be left in the air
#   climbed   the mesh has ledge points (hook nodes) the player climbs by
#   pressed   touching, and the neighbour is no shelf, table, rack or vehicle: those are mostly air, and a thing in one only stands there
# A box is not a shape: a can under a table or a cup in a shelf lies inside the box of it, so touching is an upper bound. Buildings, terrain, plants, decals,
# bodies and helpers are left out as neighbours: their boxes are mostly air, and nearly everything stands in one.
import collections, math, re
import classify as C
import gamedata  # noqa: F401  (puts tools/physdata on the path)

NEAR_GROUPS = {"prop", "item", "weapon", "container", "furniture", "vehicle", "vehicle part"}
MAX_CAND, MAX_OTHER = 3.5, 9.0
PEN, CELL = 0.03, 2.0

HOLLOW = re.compile(r"_(shel(f|ves)|table|desk|bench|rack|cabinet|stand|furniture|fireplace|cage|wardrobe|cart|fridge|freezer|chest|bar|bed|bunk|container|locker|lockers|kiosk"
                    r"|basket|crate_\w*open\w*|stall|chair|armchair|couch|torture|hanger|rail|trailer|suitcases)_")

def axes_of(quat):
    """the three world directions of the mesh's x, y, z axes (rows), from a .sobj quaternion x y z w. Checked on 2,738 car doors: 96% lie in their car"""
    x, y, z, w = quat
    return ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
            (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
            (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))

class Box:
    __slots__ = ("pos", "c", "ax", "h", "lo", "hi", "key", "fixed", "solid", "cand", "spike", "hollow")
    def __init__(self, pos, ax, scale, centre, half, key):
        self.pos, self.ax, self.key = pos, ax, key
        self.h = tuple(abs(scale[i]) * half[i] for i in range(3))
        k = [scale[i] * centre[i] for i in range(3)]
        self.c = tuple(pos[a] + sum(ax[i][a] * k[i] for i in range(3)) for a in range(3))
        e = [sum(abs(ax[i][a]) * self.h[i] for i in range(3)) for a in range(3)]
        self.lo = tuple(self.c[a] - e[a] for a in range(3)); self.hi = tuple(self.c[a] + e[a] for a in range(3))

    def holds(self, p, grow):
        d = (p[0] - self.c[0], p[1] - self.c[1], p[2] - self.c[2])
        return all(abs(d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) <= h + grow for a, h in zip(self.ax, self.h))

def overlap(a, b, pen=PEN):
    """two turned boxes go at least `pen` into each other (separating axes)"""
    d = [b.c[i] - a.c[i] for i in range(3)]
    L = list(a.ax) + list(b.ax)
    for u in a.ax:
        for v in b.ax:
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            m = math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])
            if m > 1e-3: L.append((n[0] / m, n[1] / m, n[2] / m))
    for n in L:
        r = sum(abs(n[0] * u[0] + n[1] * u[1] + n[2] * u[2]) * h for u, h in zip(a.ax, a.h)) + sum(
            abs(n[0] * u[0] + n[1] * u[1] + n[2] * u[2]) * h for u, h in zip(b.ax, b.h))
        if abs(n[0] * d[0] + n[1] * d[1] + n[2] * d[2]) > r - pen: return False
    return True

class Risk:
    def __init__(self, w, log=lambda *a: None, watch=(), maps=None):
        self.w, self.watch = w, set(watch)
        self.copies = []       # of the watched meshes, one per placed static copy: (map, box, [(how, the other box's mesh, fixed)]), how = spiked | in | holds | on
        self.r = collections.defaultdict(lambda: dict(n=0, spiked=0, spikes=collections.Counter(), touching=0, pressed=0, press=collections.Counter(), touch=collections.Counter(), carries=0, carriesFixed=0,
                                                      carry=collections.Counter(), carryF=collections.Counter(), climbed=0))
        self.ourBad = []       # (map, mesh, skin, x, y, z, what, other mesh) of our own list's copies
        self.kind = {}
        self.spikeMesh = {r["mesh"] for r in w.swaps if r["cls"] == "Spikes"}
        for mp in sorted(maps or w.g.maps): self._map(mp)
        for k, r in self.r.items(): r["climbed"] = r["n"] if w.meshes.get(k[0], {}).get("hooks") else 0
        log("risk: %d rows checked" % len(self.r))

    def info(self, key):
        """(centre, half, candidate, fixed, solid, spike, counts as a neighbour) of a mesh + skin"""
        if key in self.kind: return self.kind[key]
        w, (m, s) = self.w, key
        size, centre, _ = w.size(w.things[key])
        g = w.group(m)[0]; ours = key in w.ours; x = w.meshes.get(m)
        loose = ours or any(h["reason"] and h["where"] == "every map" and h["cls"] in ("PhysicsObject", "DestroyablePhysicsObject", "JointDestroyableObject", "MpcObject")
                            for h in w.swap_of(m, s)[0])
        mx = max(size) if size else 0
        v = (centre, tuple(q / 2 for q in size) if size else None, ours or (g in NEAR_GROUPS and 0 < mx <= MAX_CAND), not loose, bool(x and x["collision"]), m in self.spikeMesh,
             ours or (g in NEAR_GROUPS and 0 < mx <= MAX_OTHER))
        self.kind[key] = v
        return v

    def _map(self, mp):
        w, d = self.w, self.w.g.maps[mp]
        from meshfile import norm_mesh
        keys = [(norm_mesh(t.mesh), t.skin.lower()) for t in d["types"]]
        boxes, spikes = [], []
        def add(key, pos, ax, scale, static, cls):
            centre, half, cand, fixed, solid, spike, near = self.info(key)
            if not (cand or near or spike or cls == "Spikes"): return
            b = Box(pos, ax, scale, centre or (0, 0, 0), half or (0.45, 1.0, 0.45), key)
            b.cand, b.fixed, b.solid, b.spike = cand and static, fixed, solid, spike or cls == "Spikes"
            b.hollow = self.w.group(key[0])[0] == "vehicle" or bool(HOLLOW.search("_" + key[0] + "_"))
            if b.spike: spikes.append(b)
            elif near or b.cand: boxes.append(b)
        ones = {}
        for i in d["inst"]:
            key = keys[i.type]
            v = self.info(key)
            if v[2] or v[5] or v[6]: add(key, i.pos, axes_of(i.quat), i.scale, True, "static")
        for m2, mesh, skin, cls, M in w.objects:
            if m2 != mp or not M: continue
            if cls != "Spikes" and C.class_info(cls)[0] in ("helper", "effect", "character"): continue
            col = [(M[a], M[4 + a], M[8 + a]) for a in range(3)]
            n = [math.sqrt(sum(q * q for q in c)) or 1.0 for c in col]
            key = (mesh, skin)
            b4 = len(boxes)
            add(key, (M[3], M[7], M[11]), tuple(tuple(q / n[a] for q in col[a]) for a in range(3)), n, False, cls)
            if len(boxes) > b4:
                k = C.class_info(cls)[0]
                boxes[-1].fixed = k not in ("physics", "item")      # a class object is not swapped by the list: it stays what it is
        grid = collections.defaultdict(list)
        for q, lst in ((0, boxes), (1, spikes)):
            for b in lst:
                for cx in range(math.floor(b.lo[0] / CELL), math.floor(b.hi[0] / CELL) + 1):
                    for cz in range(math.floor(b.lo[2] / CELL), math.floor(b.hi[2] / CELL) + 1): grid[(cx, cz)].append((q, b))
        for b in boxes:
            if not b.cand: continue
            r = self.r[b.key]; r["n"] += 1
            spike = touch = press = None; carried = []; seen = set()
            for cx in range(math.floor((b.lo[0] - .1) / CELL), math.floor((b.hi[0] + .1) / CELL) + 1):
                for cz in range(math.floor((b.lo[2] - .1) / CELL), math.floor((b.hi[2] + .1) / CELL) + 1):
                    for q, o in grid.get((cx, cz), ()):
                        if o is b or id(o) in seen: continue
                        seen.add(id(o))
                        if o.lo[0] > b.hi[0] + .1 or o.hi[0] < b.lo[0] - .1 or o.lo[2] > b.hi[2] + .1 or o.hi[2] < b.lo[2] - .1 or o.lo[1] > b.hi[1] + .1 or o.hi[1] < b.lo[1] - .1: continue
                        if q:
                            if not spike and (b.holds(o.pos, 0.05) or b.holds(o.c, 0.05)): spike = o
                            continue
                        if -0.06 <= o.lo[1] - b.hi[1] <= 0.08 and b.lo[0] <= o.c[0] <= b.hi[0] and b.lo[2] <= o.c[2] <= b.hi[2]: carried.append(o); continue
                        if o.fixed and o.solid and not press and not (touch and o.hollow) and overlap(b, o):
                            if o.hollow: touch = o
                            else: press = o
            if b.key[0] in self.watch: self.copies.append((mp, b, self._around(b, grid)))
            mine = b.key in w.ours
            if spike:
                r["spiked"] += 1; r["spikes"][spike.key[0]] += 1
                if mine: self.ourBad.append((mp,) + b.key + b.pos + ("spiked", spike.key[0]))
            if touch or press:
                r["touching"] += 1; r["touch"][(press or touch).key[0]] += 1
                if press:
                    r["pressed"] += 1
                    if mine and not spike: self.ourBad.append((mp,) + b.key + b.pos + ("pressed", press.key[0]))
            if carried:
                fx = [o for o in carried if o.fixed]
                r["carries"] += 1; r["carriesFixed"] += bool(fx); r["carry"][carried[0].key[0]] += 1
                if fx: r["carryF"][fx[0].key[0]] += 1
                if mine and fx and not spike and not press: self.ourBad.append((mp,) + b.key + b.pos + ("carries", fx[0].key[0]))

    def _around(self, b, grid):
        """everything a watched copy meets (the loop above stops at the first); holds = a smaller thing whose middle is inside its box"""
        out, seen = [], set()
        for cx in range(math.floor((b.lo[0] - .1) / CELL), math.floor((b.hi[0] + .1) / CELL) + 1):
            for cz in range(math.floor((b.lo[2] - .1) / CELL), math.floor((b.hi[2] + .1) / CELL) + 1):
                for q, o in grid.get((cx, cz), ()):
                    if o is b or id(o) in seen: continue
                    seen.add(id(o))
                    if any(o.lo[a] > b.hi[a] + .1 or o.hi[a] < b.lo[a] - .1 for a in range(3)): continue
                    if q:
                        if b.holds(o.pos, 0.05) or b.holds(o.c, 0.05): out.append(("spiked", o.key[0], True))
                    elif -0.06 <= o.lo[1] - b.hi[1] <= 0.08 and b.lo[0] <= o.c[0] <= b.hi[0] and b.lo[2] <= o.c[2] <= b.hi[2]: out.append(("on", o.key[0], o.fixed))
                    elif o.solid and overlap(b, o): out.append(("holds" if b.holds(o.c, 0.0) and max(o.h) < 0.75 * max(b.h) else "in", o.key[0], o.fixed))
        return sorted(out)

    def of(self, mesh, skin): return self.r.get((mesh, skin), {})

def top(c):
    m, n = min(c.items(), key=lambda x: (-x[1], x[0]))
    return "%s %d" % (m, n)

def text(r):
    if not r: return ""
    s = []
    if r["spiked"]: s.append("spiked %d of %d (%s)" % (r["spiked"], r["n"], top(r["spikes"])))
    if r["touching"]: s.append("touching %d of %d, %d pressed into something solid (%s)" % (r["touching"], r["n"], r["pressed"], top(r["touch"])))
    if r["carries"]: s.append("carries %d of %d, %s" % (r["carries"], r["n"], "%d with a fixed thing on it (%s)" % (r["carriesFixed"], top(r["carryF"])) if r["carriesFixed"] else "all loose (%s)" % top(r["carry"])))
    if r["climbed"]: s.append("climbed %d (its mesh has ledge points)" % r["climbed"])
    return "; ".join(s)

BAD_COLS = ["map", "mesh", "skin", "x", "y", "z", "risk", "other"]
def bad_rows(rk):
    """every placed copy of our own list that is spiked, pressed into something fixed, or has a fixed thing on it (one line per copy, the worst first)"""
    o = {"spiked": 0, "pressed": 1, "carries": 2}
    return [[b[0], b[1], b[2] or "-", "%.2f" % b[3], "%.2f" % b[4], "%.2f" % b[5], b[6], b[7]] for b in sorted(rk.ourBad, key=lambda b: (o[b[6]],) + tuple(b))]

def mismatches(T):
    """[row]: a placed row whose family is made of something else than the engine's surface id says (shared material table, tools/physdata/materials.py).
    A row agrees when ONE of the family's three main materials has the surface. Surface 0 (Unknown) says nothing and is left out."""
    from materials import MATERIALS, PROP_MATERIALS
    surf = {m[0]: str(m[7]).split("_")[-1].lower() for m in list(MATERIALS) + list(PROP_MATERIALS)}
    # the engine has no paper surface and gives paper, cardboard, cloth and straw Wood or Plastic: no contradiction
    soft = {m for m, s in surf.items() if s == "flexible"}
    out = []
    for r in T:
        if not int(r["placed"]) or not r["material"] or not r["surface"] or r["surface"].startswith(("~", "0 ")): continue
        if r["material"].split("+")[0] in soft and r["surface"].split()[1] in ("Wood", "Plastic"): continue
        if r["surface"].split()[1].lower() not in {surf.get(m, "") for m in r["material"].split("+")}: out.append(r)
    return out

def loot_conflicts(w):
    """[(mesh, skin, class, file)] our list loosens something the game declares as a container with loot (or another thing with logic)"""
    out = []
    for m, s in sorted(w.ours):
        for h in w.swap_of(m, s)[0]:
            if h["reason"] and h["cls"] in ("Container", "ComplexContainer", "BodyContainer", "ItemSpawner", "ItemSpawnerRandom"): out.append((m, s, h["cls"], h["file"], h["where"]))
    return out

def doc(p, T, w, rk):
    """the risk part of docs/world-list.md"""
    num = lambda r, k: rk.r.get((r["mesh"], r["skin"]), {}).get(k, 0)
    O = [r for r in T if r["status"] == "OURS"]
    n = collections.Counter(b[6] for b in rk.ourBad)
    p("\n## Our own clutter list: the copies that would misbehave\n")
    p("%d of the %d rows have at least one such copy. `tools/worldlist/ours_risk.tsv` gives every one with its map and position: %d spiked, %d pressed into something fixed and solid, %d with a fixed thing on it (a copy is listed once, by its worst risk)."
      % (len({b[1:3] for b in rk.ourBad}), len(O), n["spiked"], n["pressed"], n["carries"]))
    p("A box is not a shape, so `pressed` is an upper bound; `spiked` is exact about where the spike stands.\n")
    p("### Spiked\n\n| mesh | skin | static copies | spiked | by | maps |\n|---|---|---:|---:|---|---|")
    for r in sorted((r for r in O if num(r, "spiked")), key=lambda r: (-num(r, "spiked"), r["mesh"], r["skin"])):
        q = rk.r[(r["mesh"], r["skin"])]
        mp = collections.Counter(b[0] for b in rk.ourBad if b[1:3] == (r["mesh"], r["skin"]) and b[6] == "spiked")
        p("| %s | %s | %d | %d | %s | %s |" % (r["mesh"], r["skin"], q["n"], q["spiked"], ", ".join("%s %d" % x for x in q["spikes"].most_common()), ", ".join("%s %d" % x for x in sorted(mp.items(), key=lambda x: (-x[1], x[0])))))
    p("\n### Pressed into something fixed, or carrying something fixed: the 25 worst\n\n| mesh | skin | static copies | pressed | fixed thing on it | mostly |\n|---|---|---:|---:|---:|---|")
    for r in sorted(O, key=lambda r: (-num(r, "pressed") - num(r, "carriesFixed"), r["mesh"], r["skin"]))[:25]:
        q = rk.r[(r["mesh"], r["skin"])]
        p("| %s | %s | %d | %d | %d | %s |" % (r["mesh"], r["skin"], q["n"], q["pressed"], q["carriesFixed"], ", ".join(top(c) for c in (q["press"], q["carryF"]) if c)))
    L = loot_conflicts(w)
    p("\n### Rows the game declares as containers\n\nThe game's own list makes these %d a container with loot (`dynamic_objects_containers*.scr`); ours makes the same mesh + skin a PhysicsObject and is read first. Which one wins is not known: a test must show it.\n" % len(L))
    p("| mesh | skin | the game's class | where |\n|---|---|---|---|")
    for m, s, c, f, wh in L: p("| %s | %s | %s | %s |" % (m, s, c, wh))
    M = mismatches([dict(r, placed=str(r["placed"])) for r in T])
    for title, sel in (("our list", {"OURS"}), ("the game's own props and the swappable rows, the 40 most placed", {"PROP", "SWAPPABLE"})):
        X = sorted((r for r in M if r["status"] in sel), key=lambda r: (-int(r["placed"]), r["mesh"], r["skin"]))
        p("\n## Family material against the engine's surface: %s (%d rows)\n\nEither the family is wrong for this mesh, or the game gave it an odd surface. Paper, cardboard and cloth on Wood or Plastic are left out: the engine has no paper surface.\n\n| mesh | skin | copies | family | made of | the game's surface |\n|---|---|---:|---|---|---|" % (title, len(X)))
        for r in X[:None if sel == {"OURS"} else 40]: p("| %s | %s | %s | %s | %s | %s |" % (r["mesh"], r["skin"], r["placed"], r["family"], r["material"], r["surface"]))
