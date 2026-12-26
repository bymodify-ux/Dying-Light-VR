#!/usr/bin/env python3
# gen_pilelayers.py - PROPS PL1 (round 19): which placed props lie BURIED in a pile, from the map files (Jay 2026-12-23: "OPEN = nothing rests on
# it and a hand can reach it; BURIED = everything else").
#
#   python tools/propphys/gen_pilelayers.py [--game "<Dying Light folder>"]    writes src/ovr2xr/pile_layers.inc (read by pilelayer_logic.h)
#   python tools/propphys/gen_pilelayers.py --check                           exit 1 if it is out of date (run_checks.py)
#
# Every copy of a prop table mesh in the open maps is a box (the mesh file's, turned and scaled as placed). Sorted are the copies that are a physics
# object today; all copies count as neighbours. Walls and terrain do not: their boxes are mostly air, so a prop behind one counts as open.
#   rests on it   over 30 % of the smaller footprint, the other prop starts inside it or up to 6 cm over it and ends higher. One under 5 % of its
#                 weight does not count (a newspaper on a crate)
#   reachable     from at least 2 of the 9 spots on a side or the top, the way straight out is free for half a metre
# A doubtful copy is OPEN: open is how props behave today. Only the buried ones are written.
import argparse, collections, io, math, multiprocessing, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
for p in (HERE, os.path.join(ROOT, "tools", "worldlist")): sys.path.insert(0, p)
sys.dont_write_bytecode = True
OUT = os.path.join(ROOT, "src", "ovr2xr", "pile_layers.inc")
MAPS = ("slums", "old_town")
GAP, SHARE, LIGHT = 0.06, 0.3, 0.05
HAND, WAY, SPOTS = 0.10, (0.10, 0.30, 0.50), 2
CELL = 1.5
BUILT = ("roof_destructible", "pillar_destructible", "window_boarded")     # parts of a building that break: no pile, never buried
STEP, NEAR = 0.02, 2          # the lookup: a position in steps of 2 cm, found again within 2 steps (= pilelayer_logic.h)

class B:
    """a turned box: middle, three unit axes, half sizes, world bounds"""
    __slots__ = ("mesh", "pos", "c", "ax", "h", "lo", "hi", "kg", "sort", "hollow")
    def __init__(self, mesh, pos, c, ax, h, kg=1.0, sort=True, hollow=False):
        self.mesh, self.pos, self.c, self.ax, self.h, self.kg, self.sort, self.hollow = mesh, pos, c, ax, h, kg, sort, hollow
        e = [sum(abs(ax[i][a]) * h[i] for i in range(3)) for a in range(3)]
        self.lo = tuple(c[a] - e[a] for a in range(3)); self.hi = tuple(c[a] + e[a] for a in range(3))

    def holds(self, x, y, z):
        if not (self.lo[0] <= x <= self.hi[0] and self.lo[1] <= y <= self.hi[1] and self.lo[2] <= z <= self.hi[2]): return False
        x -= self.c[0]; y -= self.c[1]; z -= self.c[2]
        return all(abs(x * a[0] + y * a[1] + z * a[2]) <= h for a, h in zip(self.ax, self.h))

    def column(self, x, z):
        """(low, high) of the box over the ground point x, z; None beside it"""
        lo, hi = -1e9, 1e9
        dx, dz = x - self.c[0], z - self.c[2]
        for a, h in zip(self.ax, self.h):
            o = dx * a[0] + dz * a[2]
            if abs(a[1]) < 1e-6:
                if abs(o) > h: return None
                continue
            p, q = (-h - o) / a[1], (h - o) / a[1]
            lo, hi = max(lo, min(p, q)), min(hi, max(p, q))
        return (self.c[1] + lo, self.c[1] + hi) if lo < hi else None

def rests(top, base, n=6):
    """does `top` rest on `base`?"""
    if top.kg < LIGHT * base.kg or top.hi[1] <= base.hi[1] or top.lo[1] > base.hi[1] + GAP: return False
    small = min((top, base), key=lambda b: (b.hi[0] - b.lo[0]) * (b.hi[2] - b.lo[2]))
    x0, x1, z0, z1 = small.lo[0], small.hi[0], small.lo[2], small.hi[2]
    on = foot = 0
    for i in range(n):
        for k in range(n):
            x, z = x0 + (i + 0.5) * (x1 - x0) / n, z0 + (k + 0.5) * (z1 - z0) / n
            if small.column(x, z) is None: continue
            foot += 1
            b, t = base.column(x, z), top.column(x, z)
            on += b is not None and t is not None and b[0] < t[0] <= b[1] + GAP and t[1] > b[1]
    return foot > 0 and on >= SHARE * foot

def reachable(a, near):
    """a hand gets at one of its sides or its top. Spots at the middle and 60 % out; hollow things (shelves, tables, open crates) block nothing"""
    near = [b for b in near if not b.hollow]
    if not near: return True
    for i in range(3):
        u, v = (i + 1) % 3, (i + 2) % 3
        for s in (-1, 1):
            n = [s * q for q in a.ax[i]]
            if n[1] < -0.7: continue            # the underside
            free = 0
            for p in (-0.6, 0, 0.6):
                for q in (-0.6, 0, 0.6):
                    o = [a.c[k] + n[k] * a.h[i] + a.ax[u][k] * p * a.h[u] + a.ax[v][k] * q * a.h[v] for k in range(3)]
                    if not any(b.holds(o[0] + n[0] * d, o[1] + n[1] * d, o[2] + n[2] * d) for d in WAY for b in near): free += 1
                    if free >= SPOTS: return True
    return False

def layers(boxes):
    """{index: 'rests' | 'reach'} of the buried ones among the boxes to sort"""
    grid = collections.defaultdict(list)
    cells = lambda b, g: ((x, z) for x in range(math.floor((b.lo[0] - g) / CELL), math.floor((b.hi[0] + g) / CELL) + 1)
                          for z in range(math.floor((b.lo[2] - g) / CELL), math.floor((b.hi[2] + g) / CELL) + 1))
    for j, b in enumerate(boxes):
        for c in cells(b, 0): grid[c].append(j)
    out, G = {}, max(WAY)
    for i, a in enumerate(boxes):
        if not a.sort: continue
        ids = {j for c in cells(a, G) for j in grid.get(c, ())}; ids.discard(i)
        near = [b for b in (boxes[j] for j in sorted(ids)) if all(b.lo[k] <= a.hi[k] + G and b.hi[k] >= a.lo[k] - G for k in range(3))]
        if any(rests(b, a) for b in near): out[i] = "rests"
        elif not reachable(a, near): out[i] = "reach"
    return out

# ------------------------------------------------------------------ the maps
def map_boxes(w, mp):
    import classify as C, gen_cost, gen_propphys as G, propphys_data as D, risk
    from meshfile import norm_mesh
    table = {m: f for m, f in G.load_table_meshes().items() if f}
    mv = gen_cost.movable_skins()
    d, out, kind = w.g.maps[mp], [], {}
    def add(key, pos, ax, scale, sort):
        if key not in kind:
            size, centre, _ = w.size(w.things[key])
            kind[key] = size and (size, centre or (0, 0, 0), bool(risk.HOLLOW.search("_" + key[0] + "_")), G.kg_for(D.FAMILIES[table[key[0]]], size))
        if not kind[key]: return
        size, centre, hollow, kg = kind[key]
        c = tuple(pos[a] + sum(ax[i][a] * scale[i] * centre[i] for i in range(3)) for a in range(3))
        out.append(B(key[0], tuple(pos), c, ax, tuple(abs(scale[i]) * size[i] / 2 for i in range(3)), kg, sort, hollow))
    keys = [(norm_mesh(t.mesh), t.skin.lower()) for t in d["types"]]
    for i in d["inst"]:
        k = keys[i.type]
        if k[0] in table: add(k, i.pos, risk.axes_of(i.quat), i.scale, k in mv and table[k[0]] not in BUILT)
    for m2, mesh, skin, cls, M in w.objects:
        if m2 != mp or not M or mesh not in table or C.class_info(cls)[0] in ("helper", "effect", "character"): continue
        col = [(M[a], M[4 + a], M[8 + a]) for a in range(3)]
        n = [math.sqrt(sum(q * q for q in c)) or 1.0 for c in col]
        add((mesh, skin), (M[3], M[7], M[11]), tuple(tuple(q / n[a] for q in col[a]) for a in range(3)), n, C.class_info(cls)[0] == "physics" and table[mesh] not in BUILT)
    return out

def fnv16(s):
    h = 2166136261
    for c in s.encode("latin1"): h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return (h ^ (h >> 16)) & 0xFFFF

def pack(b, org): return tuple(int(math.floor((b.pos[a] - org[a]) / STEP + 0.5)) for a in range(3)) + (fnv16(b.mesh),)

def lookup_rows(boxes, buried):
    """(origin, sorted rows, dropped): the buried ones without those an open copy of the same mesh would be mistaken for"""
    org = tuple(math.floor(min(b.pos[a] for b in boxes)) - 1 for a in range(3))
    rows = {pack(boxes[i], org) for i in buried}
    if any(not 0 <= v <= 0xFFFF for r in rows for v in r): raise SystemExit("pile layers: the map is too big for 16 bits")
    drop = set()
    for i, b in enumerate(boxes):
        if not b.sort or i in buried: continue
        x, y, z, h = pack(b, org)
        drop.update(r for r in ((x + p, y + q, z + s, h) for p in range(-NEAR, NEAR + 1) for q in range(-NEAR, NEAR + 1) for s in range(-NEAR, NEAR + 1)) if r in rows)
    return org, sorted(rows - drop), len(drop)

def one_map(a):
    boxes = a[1]
    buried = layers(boxes)
    return (a[0], boxes, buried) + lookup_rows(boxes, buried)

def build(game):
    import gen_worldlist as GW
    w = GW.World(game)
    jobs = [(mp, map_boxes(w, mp)) for mp in MAPS]
    with multiprocessing.Pool(2) as p: return p.map(one_map, jobs, 1)

def text(res):
    o = io.StringIO(); w = o.write
    w("// GENERATED by tools/propphys/gen_pilelayers.py - do not edit. The placed props that lie BURIED in a pile of the open maps: something rests on them, or\n"
      "// no hand gets at them. Whatever is not here is OPEN. Included by pilelayer_logic.h. A row: x, y, z in steps of 2 cm from the map's origin, a hash of the mesh.\n")
    for mp, boxes, buried, org, rows, drop in res:
        n = sum(b.sort for b in boxes)
        why = collections.Counter(buried.values())
        w("// %s: %d placed table props, %d of them physics objects: %d open, %d buried (%d under something, %d out of reach); %d rows (%d left out: an open one stands at the same spot)\n"
          % (mp, len(boxes), n, n - len(buried), len(buried), why["rests"], why["reach"], len(rows), drop))
    for mp, boxes, buried, org, rows, drop in res:
        w("inline constexpr Row k_%s[] = {" % mp)
        for i, r in enumerate(rows): w(("\n    " if i % 8 == 0 else " ") + "{%d,%d,%d,%d}," % r)
        w("\n};\n")
    w("inline constexpr Map kMaps[] = {\n")
    for mp, _, _, org, rows, _ in res: w('    { "%s", { %d.0f, %d.0f, %d.0f }, k_%s, %d },\n' % ((mp,) + org + (mp, len(rows))))
    w("};\n")
    return o.getvalue()

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=r"D:/Steam/steamapps/common/Dying Light")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--show", action="store_true", help="print the numbers per mesh")
    a = ap.parse_args()
    res = build(a.game)
    t = text(res)
    if a.show:
        for mp, boxes, buried, *_ in res:
            n, k = collections.Counter(b.mesh for b in boxes if b.sort), collections.Counter(boxes[i].mesh for i in buried)
            print(mp, " ".join("%s %d/%d" % (m, c, n[m]) for m, c in k.most_common(40)))
    if a.check:
        if not os.path.isfile(OUT) or open(OUT, encoding="utf-8", newline="").read() != t:
            print("OUT OF DATE: src/ovr2xr/pile_layers.inc - run tools/propphys/gen_pilelayers.py"); return 1
        print("pile_layers.inc is up to date"); return 0
    open(OUT, "w", encoding="utf-8", newline="\n").write(t)
    print("wrote %s\n%s" % (os.path.relpath(OUT, ROOT), "\n".join(l for l in t.split("\n") if l.startswith("// ") and "placed table props" in l)))
    return 0

if __name__ == "__main__":
    sys.exit(main())
