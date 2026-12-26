#!/usr/bin/env python3
# gen_cart.py - c3 (PROPS, 2026-12-15): the PARTS of the shopping cart mesh (wheels, grab bar, the basket's inside) and every placed cart with
# what it meets: free to be loosened, nested in another cart, or stuck in the level.
#
#   python tools/propphys/gen_cart.py [--game "<Dying Light folder>"] [--check]
# Reads the game only. Output: src/ovr2xr/cart_props.inc. Takes about half a minute (it builds the world list's boxes).
#
# THE SHAPES: wheels and grab bar from the fine collision shape (the drawn triangles), the basket's inside from the coarse one (its walls are
# thicker, so a thing that fits there fits in both). The basket is proved OPEN by rays from above: in both shapes they land on its floor.
import math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
sys.dont_write_bytecode = True
import mesh_geom as MG               # noqa: E402
import propphys_data as D            # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "cart_props.inc"))
CART = "shoping_cart_b"
PUSHED = [CART, "cart_hotel_a", "cleaning_cart_a", "kid_cart_a", "kid_cart_b", "kid_cart_c"]     # the ones with wheels that a hand pushes

def wheel_of(v, t):
    """(centre, axle (unit, level), radius, width) of a closed disc standing on the ground, else None"""
    lo, hi = [min(p[a] for p in v) for a in range(3)], [max(p[a] for p in v) for a in range(3)]
    if len(v) != 24 or len(t) != 44 or lo[1] > 0.02 or hi[1] > 0.2: return None      # two rings of 12
    c = [sum(p[a] for p in v) / len(v) for a in range(3)]
    sides = {}
    for f in t:
        p, q, r = (v[i] for i in f)
        a, b = [q[k] - p[k] for k in range(3)], [r[k] - p[k] for k in range(3)]
        n = [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
        L = math.hypot(*n)
        if L < 1e-9: continue
        s = sides.setdefault(tuple(round(x / L, 1) + 0.0 for x in n), [0.0] * 4)
        for k in range(3): s[k] += n[k]
        s[3] += L
    n = max(sides.values(), key=lambda s: s[3])
    L = math.hypot(n[0], n[2])
    ax = (n[0] / L, 0.0, n[2] / L)
    if ax[0] < 0: ax = (-ax[0], 0.0, -ax[2])
    al = [sum((p[k] - c[k]) * ax[k] for k in range(3)) for p in v]
    return tuple(c), ax, max(math.sqrt(max(0.0, math.dist(p, c) ** 2 - a * a)) for p, a in zip(v, al)), max(al) - min(al)

def top_hit(V, T, x, z):
    """the height where a ray from above at x, z first meets the shape; None = it falls through"""
    best = None
    for t in T:
        p, q, r = (V[i] for i in t)
        d = (q[0] - p[0]) * (r[2] - p[2]) - (r[0] - p[0]) * (q[2] - p[2])
        if abs(d) < 1e-12: continue
        u = ((x - p[0]) * (r[2] - p[2]) - (r[0] - p[0]) * (z - p[2])) / d
        w = ((q[0] - p[0]) * (z - p[2]) - (x - p[0]) * (q[2] - p[2])) / d
        if u >= 0 and w >= 0 and u + w <= 1:
            y = p[1] + u * (q[1] - p[1]) + w * (r[1] - p[1])
            if best is None or y > best: best = y
    return best

def cavity(V, T):
    """(floor y, [4 floor corners], [4 rim corners], open share) of the biggest coarse piece: its floor = where a ray through the middle lands"""
    v, t = MG.pieces(V, T)[0]
    mid = [(min(p[a] for p in v) + max(p[a] for p in v)) / 2 for a in (0, 2)]
    y = top_hit(v, t, mid[0] + 0.003, mid[1] + 0.003)
    fl = [p for p in v if abs(p[1] - y) < 0.002]
    if len(fl) != 4: raise ValueError("the basket's floor has %d corners" % len(fl))
    top = max(p[1] for p in v)
    rim = []
    for c in fl:
        up = [p for p in v if p[1] > y + 0.5 * (top - y)]
        linked = {v[j] for f in t for i in f for j in f if v[i] == c} & set(up)
        rim.append(min(linked, key=lambda p: math.hypot(p[0] - c[0], p[2] - c[2])))
    q = lambda P: [min(p[0] for p in P), max(p[0] for p in P), min(p[2] for p in P), max(p[2] for p in P)]
    x0, x1, z0, z1 = q(fl); n = hit = 0
    for i in range(1, 10):
        for j in range(1, 10):
            h = top_hit(V, T, x0 + (x1 - x0) * i / 10 + 1e-4, z0 + (z1 - z0) * j / 10 + 1e-4); z = z0 + (z1 - z0) * j / 10
            w = [p for p in fl if abs(p[2] - z1) < 0.05]; back = [p for p in fl if p not in w]        # inside the trapezoid only
            s = (z - z0) / (z1 - z0); lo = min(p[0] for p in back) * (1 - s) + min(p[0] for p in w) * s; hi = max(p[0] for p in back) * (1 - s) + max(p[0] for p in w) * s
            if not lo + 0.01 < x0 + (x1 - x0) * i / 10 < hi - 0.01: continue
            n += 1; hit += h is not None and h < y + 0.06
    return y, sorted(fl, key=lambda p: (p[2], p[0])), sorted(rim, key=lambda p: (p[2], p[0])), hit / n

def state_of(around):
    """(state, what) of one copy: kCart* below"""
    for how, m, fixed in around:
        if how == "spiked": return "kCartSpiked", m
    solid = [m for how, m, fixed in around if how == "in" and fixed and m not in PUSHED]
    if solid: return "kCartStuck", solid[0]
    on = [m for how, m, fixed in around if how == "on" and fixed]
    if on: return "kCartCarries", on[0]
    load = [m for how, m, fixed in around if how == "holds" and fixed and m not in PUSHED]
    if load: return "kCartLoaded", load[0]
    other = [m for how, m, _ in around if how in ("in", "holds") and m in PUSHED]
    if other: return "kCartNested", other[0]
    return "kCartFree", ""

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    import gen_worldlist as W, risk
    fine, coarse = MG.collision(MG.read_bodies(game, {CART})[CART])
    P = MG.pieces(*fine)
    wheels = sorted((x for x in (wheel_of(v, t) for v, t in P) if x), key=lambda x: (x[0][2], x[0][0]))
    if len(wheels) != 4: raise ValueError("%d wheels" % len(wheels))
    bar = max((v for v, _ in P), key=lambda v: min(p[1] for p in v))      # the highest piece
    b0, b1 = [min(p[a] for p in bar) for a in range(3)], [max(p[a] for p in bar) for a in range(3)]
    y, floor, rim, opened = cavity(*coarse)
    fy, hits = [], 0
    for i in range(-2, 3):          # the same proof on the fine shape: rays in the basket's middle
        for j in range(-3, 5):
            h = top_hit(*fine, i * 0.08 + 0.003, j * 0.1 + 0.003)
            hits += 1; fy += [h] if h is not None and h < y + 0.03 else []
    if opened < 1.0 or len(fy) != hits: raise ValueError("the basket is not open: coarse %.2f, fine %d of %d" % (opened, len(fy), hits))
    area = lambda Q: abs(sum(Q[a][0] * Q[b][2] - Q[b][0] * Q[a][2] for a, b in ((0, 1), (1, 3), (3, 2), (2, 0)))) / 2
    litres = 1000 * (area(floor) + area(rim)) / 2 * (sum(p[1] for p in rim) / 4 - y)

    rk = risk.Risk(W.World(game), watch=PUSHED)
    rows = []
    for mp, b, around in rk.copies:
        st, what = state_of(around)
        rows.append((mp, b.key[0], b.pos, b.ax, round(abs(b.h[0] / rk.info(b.key)[1][0]), 3), st, what))
    rows.sort(key=lambda r: (PUSHED.index(r[1]), r[0], r[2]))
    f = lambda v: ("%.3f" % (v + 0.0)).replace("-0.000", "0.000") + "f"
    fs = lambda v: ", ".join(f(x) for x in v)
    count = {m: {s: sum(r[1] == m and r[5] == s for r in rows) for s in ("kCartFree", "kCartNested", "kCartLoaded", "kCartCarries", "kCartStuck", "kCartSpiked")} for m in PUSHED}
    o = ["// GENERATED by tools/propphys/gen_cart.py - do not edit. The shopping cart's parts, and every placed cart with what it meets.",
         "//", "// THE CART (%s), its own frame, metres: y up, stands on y 0, the grab bar at -z, so it is pushed towards +z." % CART,
         "//   The mesh is ONE rigid node: its wheels never turn, and their castors are drawn turned at random (axle = as drawn).",
         "//   Its coarse collision shape has NO wheels: an open basket on two slabs that reach the ground like runners. Its fine shape has them.",
         "//   Which of the two shapes a loosened body gets is NOT in the game's scripts: only a test shows it. The basket is open in both.",
         "struct CartWheel { float at[3], axle[3]; float radiusM, widthM; };", "const CartWheel kCartWheels[] = {"]
    for c, ax, r, w in wheels: o.append("    { { %s }, { %s }, %s, %s }," % (fs(c), fs(ax), f(r), f(w)))
    o += ["};", "const char* const kCartMesh = \"%s\";" % CART,
          "const float kCartRolls[3] = { 0.000f, 0.000f, 1.000f };      // the way it rolls when pushed; it slides sideways along x",
          "const float kCartEmptyKg = %s;                         // %s" % (f(D.FAMILIES["shopping_cart"]["kg"]), D.FAMILIES["shopping_cart"]["source"]),
          "const float kCartMaxLoadKg = 248.000f;                      // the same listing",
          "const float kCartBar[2][3] = { { %s }, { %s } };      // the grab bar's ends" % (
              fs((b0[0], (b0[1] + b1[1]) / 2, (b0[2] + b1[2]) / 2)), fs((b1[0], (b0[1] + b1[1]) / 2, (b0[2] + b1[2]) / 2))),
          "// the basket's INSIDE (%.0f litres): four corners of its floor and the four of its rim above them, in the order back -x, back +x, front -x," % litres,
          "//   front +x. From the coarse shape; the drawn wire floor lies lower, at y %.2f..%.2f." % (min(fy), max(fy)),
          "const float kCartBasketFloor[4][3] = { %s };" % ", ".join("{ %s }" % fs(p) for p in floor),
          "const float kCartBasketRim[4][3] = { %s };" % ", ".join("{ %s }" % fs(p) for p in rim), "",
          "// EVERY PLACED CART (static copies; boxes, not shapes). kCartFree = nothing solid in its box: loosen these. kCartNested = only other carts",
          "//   in its box (a row of nested trolleys: loose together they push each other apart).",
         "//   kCartLoaded = a small fixed thing (a can, a bag, papers) lies in it: loosened alone, the cart leaves that thing hanging in the air.",
         "//   kCartCarries = a fixed thing lies on top of it.",
          "//   kCartStuck = its box goes into something fixed and solid. kCartSpiked = a spike stands in it. `what` = that other mesh."]
    for m in PUSHED: o.append("//   %-16s %3d placed: %s" % (m, sum(count[m].values()), ", ".join("%d %s" % (n, s[5:].lower()) for s, n in count[m].items() if n)))
    o += ["enum CartState { kCartFree, kCartNested, kCartLoaded, kCartCarries, kCartStuck, kCartSpiked };",
          "struct CartSpot { const char* map; const char* mesh; float pos[3], fwd[3]; float scale; CartState state; const char* what; };   // fwd = its +z in the world",
          "const CartSpot kCartSpots[] = {"]
    last = None
    for mp, m, pos, ax, sc, st, what in rows:
        if (m, mp) != last: o.append("    // %s in %s" % (m, mp)); last = (m, mp)
        o.append('    { "%s", "%s", { %s }, { %s }, %s, %s, "%s" },' % (mp, m, fs(pos), fs(ax[2]), f(sc), st, what))
    txt = "\n".join(o + ["};", ""])
    print("cart: 4 wheels, basket %.0f litres, open; %s" % (litres, "; ".join("%s %d free of %d" % (m, count[m]["kCartFree"], sum(count[m].values())) for m in PUSHED)))
    if "--check" in sys.argv:
        same = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("cart_props.inc is %s (%d rows)" % ("up to date" if same else "*** OUT OF DATE ***", len(rows)))
        return 0 if same else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote %s: %d rows" % (OUT, len(rows)))
    return 0

if __name__ == "__main__": sys.exit(main())
