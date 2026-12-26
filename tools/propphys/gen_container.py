#!/usr/bin/env python3
# gen_container.py - i1-props (PROPS, 2026-12-15): every prop on our clutter list that is OPEN ON TOP, and the shopping cart: its opening, its
# inside floor, its wall, its litres, and what it collides as - in the mesh file and when it is loose.
#
#   python tools/propphys/gen_container.py [--game "<Dying Light folder>"] [--check]
# Reads the game only. Output: src/ovr2xr/container_props.inc. Takes about a minute.
#
# HOW: water is poured on the drawn mesh from above until it spills (a height field, cells of 4 mm or more). The pool is the inside; the level where
# it spills is the rim. Level rays from the pool's middle then give the walls. Two ways to the litres, the pool and the frustum between
# floor and rim, must agree, or the run stops. NOT_OPEN names the clutter meshes that hold some water but are no container, with the reason.
import heapq, math, os, re, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gen_grab as A                 # noqa: E402
import gen_propphys as P             # noqa: E402
import mesh_geom as MG               # noqa: E402
import propphys_data as D            # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "container_props.inc"))
CART = "shoping_cart_b"
CONTAINERS = ["bucket_b", "bucket_a", "bucket_medi_a", "dlc_wl_bucket_a", "chiv_bucket", "basket_a", "basket_a_medi", "basket_aa", "basket_b_medi",
              "basket_bb", "basket_c_medi", "basket_cc", "basket_d", "box_plastic", "dlc_wl_stadium_crate_bottom", "crate_medi_b_opened", "tools_box_b", "tools_box_d",
              "stadium_trash_bin_a", "park_trash_bin_b", "barrel_c", CART]
NOTE = {"basket_d": "an arched handle crosses the opening", "box_plastic": "a hand hole in each side, under the rim", "barrel_c": "burnt planks lie in it: floor = the middle height of what lies there, some stick up to the rim",
        "tools_box_b": "its lid stands open behind it", "tools_box_d": "its lid stands open behind it", "crate_medi_b_opened": "narrow gaps between its planks",
        "park_trash_bin_b": "a lid with a round hole: rim = the hole, the inside is as wide as the floor and more, up to y 0.9", CART: "measured on its coarse collision shape: the drawn one is open wire"}
NOT_OPEN = {"barrel_b_medi": "a broken barrel, holes in its sides", "barrel_bb": "a broken barrel, holes in its sides", "barrel_c_medi": "a broken barrel, lying",
            "barrel_cc": "a broken barrel, lying", "crate_b_medi_dmg": "a broken crate, one side gone", "crate_c": "a pile of crates", "crate_medi_b": "nailed shut: gaps between its planks",
            "tire_b": "a pile of tyres", "operation_table_a": "a table: its base is hollow", "studio_chair": "a chair"}
NECK = {"park_trash_bin_b": 0.9}     # its top is a lid with a hole: the inside is wide up to this height (m) and the pool sees only the hole
FILLED = {"barrel_c"}                # things lie in it: the floor is the middle height of what lies there, the wall is measured near the rim only
# SMALL THINGS that fit into a bucket and can be loose today: (mesh, how it gets loose). Never a breakable one.
DROP = [("cd_box_a", "ours: a PhysicsObject at once"), ("plastic_bottle_a", "the game's: a PhysicsObject at any touch"), ("carton_box_c", "ours: a PhysicsObject at once"),
        ("water_bottle_a", "after a hit"), ("cup_cola_a", "after a hit"), ("ash_tray_a", "after a hit"), ("shoe_b", "after a hit"),
        ("juice_a", "after a hit"), ("sauce_a", "after a hit"), ("sauce_b", "after a hit")]
LOOSE = {"CYLINDER": "kLooseCylinder", "BOX": "kLooseBox", "SPHERE": "kLooseBall", "FROM_MESH_HELPERS": "kLooseHelpers"}
FAR = -1e9

def field(V, T, c):
    """(heights [z][x] seen from above, x0, z0): cells of size c with one empty cell all round; FAR = nothing there"""
    x0, z0 = min(v[0] for v in V) - c, min(v[2] for v in V) - c
    nx, nz = int((max(v[0] for v in V) - x0) / c) + 2, int((max(v[2] for v in V) - z0) / c) + 2
    H = [[FAR] * nx for _ in range(nz)]
    for t in T:
        a, b, d = (V[i] for i in t)
        den = (b[0] - a[0]) * (d[2] - a[2]) - (d[0] - a[0]) * (b[2] - a[2])
        if abs(den) < 0.05 * math.hypot(den, (b[1] - a[1]) * (d[2] - a[2]) - (b[2] - a[2]) * (d[1] - a[1]), (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0])):
            for p, q in ((a, b), (b, d), (d, a)):           # a steep wall can fall between the cells' middles: its edges are drawn instead
                n = int(2 * math.hypot(q[0] - p[0], q[2] - p[2]) / c) + 1
                for k in range(n + 1):
                    x, y, z = (p[i] + (q[i] - p[i]) * k / n for i in range(3))
                    i, j = int((x - x0) / c), int((z - z0) / c)
                    H[j][i] = max(H[j][i], y)
        if abs(den) < 1e-12: continue
        rng = lambda k, o, n: range(max(1, int((min(a[k], b[k], d[k]) - o) / c)), min(n - 1, int((max(a[k], b[k], d[k]) - o) / c) + 1))
        for j in rng(2, z0, nz):
            z = z0 + (j + 0.5) * c
            for i in rng(0, x0, nx):
                x = x0 + (i + 0.5) * c
                u = ((x - a[0]) * (d[2] - a[2]) - (d[0] - a[0]) * (z - a[2])) / den
                v = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / den
                if u >= -1e-6 and v >= -1e-6 and u + v <= 1 + 1e-6: H[j][i] = max(H[j][i], a[1] + u * (b[1] - a[1]) + v * (d[1] - a[1]))
    return H, x0, z0

def fill(H):
    """the water's height in every cell after pouring until it spills over the edge of the field"""
    h, w = len(H), len(H[0])
    W = [[None] * w for _ in H]
    q = [(H[j][i], j, i) for j in range(h) for i in range(w) if j in (0, h - 1) or i in (0, w - 1)]
    for y, j, i in q: W[j][i] = y
    heapq.heapify(q)
    while q:
        y, j, i = heapq.heappop(q)
        for a, b in ((j + 1, i), (j - 1, i), (j, i + 1), (j, i - 1)):
            if 0 <= a < h and 0 <= b < w and W[a][b] is None:
                W[a][b] = max(y, H[a][b]); heapq.heappush(q, (W[a][b], a, b))
    return W

def pool(V, T):
    """dict(at (x, z), rim y, floor y, litres, full = area / its box, depth) of what stays in the mesh, or None"""
    if not T: return None
    c = max(0.004, max(max(v[a] for v in V) - min(v[a] for v in V) for a in (0, 2)) / 120)
    H, x0, z0 = field(V, T, c)
    W = fill(H)
    wet = [(W[j][i] - H[j][i], j, i) for j in range(len(H)) for i in range(len(H[0])) if H[j][i] > FAR and W[j][i] - H[j][i] > 1e-4]
    if not wet: return None
    deep = max(wet)[0]
    main = [w for w in wet if w[0] > 0.5 * deep]
    rim = statistics.median(W[j][i] for _, j, i in main)
    xs, zs = [x0 + (i + 0.5) * c for _, j, i in main], [z0 + (j + 0.5) * c for _, j, i in main]
    return dict(at=((min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2), rim=rim, floor=statistics.median(H[j][i] for _, j, i in main), middle=statistics.median(H[j][i] for _, j, i in wet), depth=deep,
                litres=1000 * c * c * sum(w[0] for w in wet), half=((max(xs) - min(xs) + c) / 2, (max(zs) - min(zs) + c) / 2), full=len(main) * c * c / ((max(xs) - min(xs) + c) * (max(zs) - min(zs) + c)))

def walls(V, T, at, y, round_):
    """((half x, half z) inside, thickness of the wall or 0 when it is a single sheet) at height y, by level rays"""
    seen, thick = [], []
    for k in range(32):
        if round_:
            a = 2 * math.pi * (k + 0.37) / 32
            d, o = (math.cos(a), 0.0, math.sin(a)), (at[0], y, at[1])
        else:               # eight rays to each side, side by side within 6 cm
            d, s = [(1.0, 0, 0), (-1.0, 0, 0), (0, 0, 1.0), (0, 0, -1.0)][k % 4], 0.017 * (k // 4 - 3.5)
            o = (at[0] + (0 if d[0] else s), y, at[1] + (0 if d[2] else s))
        t = A.hits(V, T, o, d)
        if not t: continue
        seen.append((d, t[0]))
        n = [x - t[0] for x in t[1:] if x - t[0] > 1e-3]
        thick.append(n[0] if n and n[0] < 0.08 else 0.0)
    if round_:          # the ellipse through all the points, least squares: x2 / a2 + z2 / b2 = 1
        Q = [((d[0] * t) ** 2, (d[2] * t) ** 2) for d, t in seen]
        a, b, c, e, f = sum(p * p for p, _ in Q), sum(p * q for p, q in Q), sum(q * q for _, q in Q), sum(p for p, _ in Q), sum(q for _, q in Q)
        det = a * c - b * b
        half = (math.sqrt(det / (e * c - f * b)), math.sqrt(det / (a * f - b * e)))
    else: half = tuple(statistics.median(t for d, t in seen if abs(d[k])) for k in (0, 2))
    return half, statistics.median(thick)

def measure(name, V, T):
    """the whole row of one open mesh"""
    p = pool(V, T)
    round_ = p["full"] < 0.9 and name != CART
    if name in FILLED:
        p["at"] = tuple((max(v[a] for v in V) + min(v[a] for v in V)) / 2 for a in (0, 2))
        p["floor"] = p["middle"]
        o = (p["at"][0], p["rim"] - 0.05, p["at"][1])          # a thing that sticks up stops a ray early: the wall is the last two surfaces
        last = [t[-2:] for a in range(32) for t in [A.hits(V, T, o, (math.cos(a * math.pi / 16 + 0.04), 0.0, math.sin(a * math.pi / 16 + 0.04)))] if len(t) > 1]
        half = (statistics.median(t[0] for t in last),) * 2
        return dict(p, round=True, rimHalf=half, floorHalf=half, wall=statistics.median(t[1] - t[0] for t in last), frustum=p["litres"])
    if name in NECK:
        a, b = p["floor"] + 0.1, NECK[name]
        (low, wall), (top, _) = walls(V, T, p["at"], a, round_), walls(V, T, p["at"], b, round_)
        lit = 1000 * math.pi * ((b - p["floor"]) * ((low[0] + top[0]) / 2) ** 2 + (p["rim"] - b) * p["half"][0] ** 2)
        return dict(p, round=round_, rimHalf=p["half"], floorHalf=low, wall=wall, frustum=lit, litres=lit, pool=p["litres"])
    d = p["rim"] - p["floor"]
    top, wall = walls(V, T, p["at"], p["rim"] - 0.12 * d, round_)
    low, _ = walls(V, T, p["at"], p["floor"] + 0.12 * d, round_)
    up = [(a - b) * 0.12 / 0.76 for a, b in zip(top, low)]            # the walls run straight: carried on to the rim and the floor
    rim, floor = tuple(a + u for a, u in zip(top, up)), tuple(a - u for a, u in zip(low, up))
    k = math.pi if round_ else 4.0
    mid = [(a + b) / 2 for a, b in zip(rim, floor)]
    lit = 1000 * k * d / 6 * (rim[0] * rim[1] + floor[0] * floor[1] + 4 * mid[0] * mid[1])
    return dict(p, round=round_, rimHalf=rim, floorHalf=floor, wall=wall, frustum=lit)

def volume_types(scripts):
    """{preset: the PhysicsVolumeType it asks for, or None}: the object's own setting, before its chunks"""
    out = {}
    for path, (_, t) in sorted(scripts.items()):
        if not path.endswith(".chs"): continue
        t = P.strip_comments(t)
        m = re.search(r"sub\s+main\s*\(\s*\)", t)
        top = re.sub(r"Chunk\w*\(.*", "", P.block(t, m.end())[0] if m else t, flags=re.S)
        v = re.search(r"PhysicsVolumeType\(\s*(\w+)", top)
        out[os.path.splitext(os.path.basename(path))[0]] = v and v.group(1)
    return out

def shape_of(body, i, litres):
    """what collision block i is: open (it holds at least half the litres), closed (triangles), solid (simple solids), none"""
    c = MG.blocks(body)
    if i >= len(c): return "kContNone"
    p = pool(*MG.collision(body)[i])
    if p and p["litres"] >= 0.5 * litres: return "kContOpen"
    return "kContSolid" if MG.solids(body, c[i]) else "kContClosed"

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    scripts = P.read_paks(game)[0]
    roots, vols = P.parse_chunk_roots(scripts), volume_types(scripts)
    clutter = sorted({P.norm_mesh(m) for m, *_ in P.approved_clutter()})
    parts = MG.read_parts(game, set(clutter) | {CART} | {m for m, _ in DROP})
    rows, simple = [], []
    for m in [x for x in clutter if x != CART] + [CART]:   # once, also now that it is one of ours
        b = parts[m][0x10]
        if any(MG.solids(b, c) for c in MG.blocks(b)): simple.append(m)
        V, T = MG.collision(b)[1] if m == CART else MG.drawn(parts[m])[:2]
        if m not in CONTAINERS:
            p = pool(V, T)
            size = [max(v[a] for v in V) - min(v[a] for v in V) for a in range(3)]
            if p and p["litres"] > 3 and p["litres"] > 0.02 * 1000 * size[0] * size[1] * size[2] and m not in NOT_OPEN: raise SystemExit("%s holds %.1f litres: a container, or a reason in NOT_OPEN" % (m, p["litres"]))
            continue
        r = measure(m, V, T)
        r.update(mesh=m, shapes=[shape_of(b, i, r.get("pool", r["litres"])) for i in (0, 1)], preset=roots.get(m, ""), loose=LOOSE.get(vols.get(roots.get(m, "")), "kLooseNotSaid"))
        if abs(r["frustum"] / r["litres"] - 1) > 0.12: raise SystemExit("%s: the pool is %.1f litres, its walls say %.1f" % (m, r["litres"], r["frustum"]))
        rows.append(r)
    rows.sort(key=lambda r: CONTAINERS.index(r["mesh"]))
    f = lambda v: ("%.3f" % (v + 0.0)).replace("-0.000", "0.000") + "f"
    o = ["// GENERATED by tools/propphys/gen_container.py - do not edit. The props that are open on top: what fits inside, and what they collide as.",
         "//",
         "// All in the mesh's own frame, metres, y up; a placed copy scales it. Every opening looks straight up (+y).",
         "//   rim = the middle of the opening, at the height where water would spill; rimHalfX / Z = half its inside width there.",
         "//   floor = the middle of the inside floor, with its own half widths: the walls run straight from one to the other (the taper).",
         "//   round: an ellipse with those half widths, else a box. wallM = thickness of the wall, 0 = a single sheet. litres = up to the rim.",
         "//",
         "// fine / coarse = the mesh's two collision blocks: kContOpen = open like the drawn one, kContClosed = triangles with a closed top,",
         "//   kContSolid = simple solids (boxes, cylinders) that fill it, kContNone = it has no such block.",
         "// loose = what it collides as once it is LOOSE. That is not read from those blocks: chunk_objects_settings.scr gives the mesh a preset",
         "//   (ChunkRoot), and the preset's PhysicsVolumeType names ONE plain shape. Test 43 saw dxCylinder on the four meshes it logged, all four with a cylinder preset.",
         "//   kLooseNotSaid = no preset, or one that names no shape. The game makes ONE BOX of it (test 45's log, five props).",
         "//   So a loose container is SOLID whatever its file holds, until the mod gives its body another shape: a floor and walls from this table.",
         "// Of our %d clutter meshes and the cart %d have a block of simple solids: %s." % (len(clutter), len(simple), ", ".join(simple)),
         "enum ContShape { kContNone, kContOpen, kContClosed, kContSolid };",
         "enum ContLoose { kLooseNotSaid, kLooseCylinder, kLooseBox, kLooseBall, kLooseHelpers };",
         "struct Container { const char* mesh; bool round; float rim[3], rimHalfX, rimHalfZ, floor[3], floorHalfX, floorHalfZ, wallM, litres;",
         "                   ContShape fine, coarse; ContLoose loose; const char* preset; const char* note; };",
         "const Container kContainers[] = {"]
    v3 = lambda at, y: "{ %s }" % ", ".join(f(x) for x in (at[0], y, at[1]))
    for r in rows:
        o.append('    { "%s", %s, %s, %s, %s, %s, %s, %s, %s, %.1ff, %s, %s, %s, "%s", "%s" },' % (
            r["mesh"], "true" if r["round"] else "false", v3(r["at"], r["rim"]), f(r["rimHalf"][0]), f(r["rimHalf"][1]), v3(r["at"], r["floor"]),
            f(r["floorHalf"][0]), f(r["floorHalf"][1]), f(r["wall"]), r["litres"], r["shapes"][0], r["shapes"][1], r["loose"], r["preset"], NOTE.get(r["mesh"], "")))
    o += ["};", "",
          "// WHAT TO DROP INTO A BUCKET: ten small things that can be loose today and do not break. size = its box, metres (x, y, z); kg = our row's weight",
          "//   (~, an estimate). inBucketB = how many of them lie in bucket_b by volume, loosely (60 %) and never more than its litres.",
          "//   \"after a hit\" = the game turns it into a loose ChunkObject when it is shot or struck; until then it is fixed.",
          "struct DropIn { const char* mesh; float size[3], kg; int inBucketB; bool sticksOut; const char* how; };", "const DropIn kDropIns[] = {"]
    b = rows[0]
    tokens = P.token_order()
    for m, how in DROP:
        V = MG.drawn(parts[m])[0]
        s = [max(v[a] for v in V) - min(v[a] for v in V) for a in range(3)]
        lo = sorted(s)
        if math.hypot(lo[0], lo[1]) / 2 > b["rimHalf"][0]: raise SystemExit(m + " does not go into bucket_b")
        o.append('    { "%s", { %s }, %s, %d, %s, "%s" },' % (m, ", ".join(f(x) for x in s), f(P.kg_for(D.FAMILIES[P.family_of(m, tokens)[0]], s)), max(1, int(0.6 * b["litres"] / (1000 * s[0] * s[1] * s[2]))),
                                                          "true" if lo[2] > b["rim"] - b["floor"] else "false", how))
    txt = "\n".join(o + ["};", ""])
    print("%d containers on %d meshes, the two ways to the litres differ by at most %.0f%%" % (len(rows), len(clutter) + 1, 100 * max(abs(r["frustum"] / r["litres"] - 1) for r in rows)))
    if "--check" in sys.argv:
        same = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("container_props.inc is %s" % ("up to date" if same else "*** OUT OF DATE ***"))
        return 0 if same else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote " + OUT)
    return 0

if __name__ == "__main__": sys.exit(main())
