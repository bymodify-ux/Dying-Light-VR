#!/usr/bin/env python3
# gen_grab.py - g-props (PROPS, 2026-12-15): where a hand can hold a prop, measured on the mesh a player sees (mesh_geom.drawn).
#
#   python tools/propphys/gen_grab.py [--game "<Dying Light folder>"] [--check]
# Reads the game only. Output: src/ovr2xr/grab_zones.inc.
#
# ZONES below names only WHICH places of a mesh are held (its rim, the bar of its hand hole ...). Every number is measured by rays on the drawn
# triangles, and a zone that does not lie on the surface stops the run. Adding a prop = one line in ZONES.
import math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import mesh_geom as MG               # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "grab_zones.inc"))
HAND = 0.07          # m: a shorter place is no grip for a hand
ON = 0.015           # m: how far a zone may lie from the drawn surface

SIDES = ("-x", "+x", "-z", "+z")
BOX = [("wall", s) for s in SIDES] + [("bottom", s) for s in SIDES]                       # a closed box: flat hands on its sides, fingers under its edges
FLAT = [("slab", s) for s in SIDES]                                                       # a flat thing: pinched at its edges
OPEN = [("rim", s) for s in SIDES] + [("bottom", s) for s in SIDES]                       # an open crate: its upper edges
DRUM = [("ring", "rim", "top"), ("ring", "wall", 0.5), ("ring", "edge", "bottom")]
BOTTLE = lambda neck, body: [("ring", "handle", neck), ("ring", "wall", body)]            # heights as shares of the mesh's
BACK = lambda s: [("top", s)] + [("seat", q) for q in SIDES if q != s]             # a chair: its back's upper edge, the sides of its seat
ZONES = {
    # the four test objects (PHYSICS G2 / G3)
    "bucket_b": [("without", 1)] + DRUM, "barrel_a": DRUM, "carton_box_a": BOX, "tire_a": [("tyre",)],
    # the 30 most placed props a hand can hold (tools/worldlist: OURS and PROP; no walls, fences, pillars)
    "newspaper_b": FLAT, "carton_box_h": BOX, "newspaper_a": FLAT, "carton_box_g": BOX, "wooden_box_a": BOX, "files_a": FLAT, "carton_box_f": BOX,
    "box_plastic": [("hole", s) for s in SIDES] + OPEN, "carton_box_i": BOX, "carton_box_d": BOX, "files_e": FLAT, "barrel_a_medi": DRUM, "files_b": FLAT,
    "bucket_a": [("without", 1)] + DRUM, "school_chair_a": BACK("-z"), "cd_box_a": FLAT, "carton_box_c": BOX, "school_table_a": [("seat", s) for s in SIDES],
    "crate_b": OPEN, "slums_chair_a": BACK("-x"), "wooden_box_b": BOX, "crate_destr_a": BOX, "box_plastic_closed": [("hole", s) for s in SIDES] + BOX,
    "ot_office_table_cover_b": [("top", "-z"), ("top", "+z")], "chair_rattan_a": BACK("-z"),
    "fuel_can": [("bars",), ("wall", "-x"), ("wall", "+x")], "bottle_e": BOTTLE(0.85, 0.35), "water_dispenser_bottle_a": BOTTLE(0.93, 0.15),
    "water_bottle_a": BOTTLE(0.93, 0.5), "ot_office_table_c": FLAT,
    # i4: with their fitting shapes (gen_shapes.py). road_sign_stop has no row: its post is a bar, held anywhere (shape_props.inc, gripM)
    "furniture_chair_aluminium_a": BACK("-z"), "cafe_table_a": [("ring", "lip", 0.978)], "tire_b": [("tyre", k) for k in (0, 1, 2)],
}
TEST = ("bucket_b", "barrel_a", "carton_box_a", "tire_a")

add = lambda a, b, k=1.0: tuple(a[i] + k * b[i] for i in range(3))
dot = lambda a, b: sum(a[i] * b[i] for i in range(3))
mean = lambda P: tuple(sum(p[a] for p in P) / len(P) for a in range(3))
def unit(side): return tuple((1.0 if side[0] == "+" else -1.0) if a == "xyz".index(side[1]) else 0.0 for a in range(3))

def hits(V, T, o, d):
    """the distances along the ray o + t d (d a unit vector), t > 0, in order: every surface it goes through"""
    out = []
    for t in T:
        p, q, r = V[t[0]], V[t[1]], V[t[2]]
        e, f = add(q, p, -1), add(r, p, -1)
        h = (d[1] * f[2] - d[2] * f[1], d[2] * f[0] - d[0] * f[2], d[0] * f[1] - d[1] * f[0])
        a = dot(e, h)
        if abs(a) < 1e-12: continue
        s = add(o, p, -1); u = dot(s, h) / a
        if u < -1e-6 or u > 1 + 1e-6: continue
        c = (s[1] * e[2] - s[2] * e[1], s[2] * e[0] - s[0] * e[2], s[0] * e[1] - s[1] * e[0])
        v = dot(d, c) / a
        if v < -1e-6 or u + v > 1 + 1e-6: continue
        w = dot(f, c) / a
        if w > 0: out.append(w)
    return sorted(out)

def off(V, T, p):
    """how far a point is from the surface"""
    best = 9.0
    for t in T:
        a, b, c = V[t[0]], V[t[1]], V[t[2]]
        ab, ac, ap = add(b, a, -1), add(c, a, -1), add(p, a, -1)
        d00, d01, d11, d20, d21 = dot(ab, ab), dot(ab, ac), dot(ac, ac), dot(ap, ab), dot(ap, ac)
        den = d00 * d11 - d01 * d01
        if den > 1e-14:
            v, w = (d11 * d20 - d01 * d21) / den, (d00 * d21 - d01 * d20) / den
            if v >= 0 and w >= 0 and v + w <= 1:
                best = min(best, math.dist(p, add(add(a, ab, v), ac, w))); continue
        for x, y in ((a, b), (b, c), (c, a)):
            e = add(y, x, -1); n = dot(e, e)
            k = min(1.0, max(0.0, dot(add(p, x, -1), e) / n)) if n > 0 else 0.0
            best = min(best, math.dist(p, add(x, e, k)))
    return best

class Mesh:
    def __init__(self, V, T):
        self.V, self.T = V, T
        used = [V[i] for i in {i for t in T for i in t}]
        self.lo, self.hi = tuple(min(p[a] for p in used) for a in range(3)), tuple(max(p[a] for p in used) for a in range(3))
        self.mid = tuple((a + b) / 2 for a, b in zip(self.lo, self.hi))

    def first(self, p, n):
        """the first surface met when coming from outside against the direction n at p's other coordinates, or None"""
        o = add(p, n, 4.0 - dot(p, n))
        h = hits(self.V, self.T, o, tuple(-c for c in n))
        return add(o, n, -h[0]) if h else None

    def through(self, p, d):
        """the thickness of what stands behind the surface point p in the direction d (two surfaces), 0 = thicker than a hand closes on"""
        h = [x for x in hits(self.V, self.T, add(p, d, -0.002), d) if x > 0.0022]
        return h[0] - 0.002 if h and h[0] < 0.08 else 0.0

    def run(self, along, at):
        """the longest stretch along the axis `along` where at(s) is a steady surface point: (end, end)"""
        a, n = "xyz".index(along), 41
        best, cur = [], []
        for i in range(n):
            s = self.lo[a] + (self.hi[a] - self.lo[a]) * (i + 0.5) / n
            p = at(s)
            if p and cur and max(abs(p[k] - cur[-1][k]) for k in range(3) if k != a) > 0.012: cur = []
            cur = cur + [p] if p else []
            if len(cur) > len(best): best = cur
        while len(best) > 2:      # a straight line must stay on it: shorten a bent stretch from the end that is further out
            x, y = best[0], best[-1]
            bad = max(math.dist(p, add(x, add(y, x, -1), (p[a] - x[a]) / (y[a] - x[a]))) for p in best)
            if bad <= ON * 0.8: break
            best = best[1:] if abs(best[0][a] - self.mid[a]) > abs(best[-1][a] - self.mid[a]) else best[:-1]
        if len(best) < 2 or math.dist(best[0], best[-1]) < HAND: return None
        return best[0], best[-1]

def across(side): return "z" if side[1] == "x" else "x"
def put(side, s, y): return (0.0, y, s) if side[1] == "x" else (s, y, 0.0)
NONE, UP, DOWN = (0.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, -1.0, 0.0)

def z(kind, what, a, b, palm, fingers, thick=0.0, shape="kGrabLine", radius=0.0, swings=False):
    return dict(kind=kind, what=what, a=a, b=b, palm=palm, fingers=fingers, thick=thick, shape=shape, radius=radius, swings=swings)

def wall(m, side, share=0.5, kind="kGrabWall"):
    n = unit(side); y = m.lo[1] + share * (m.hi[1] - m.lo[1])
    face = dot(m.hi if sum(n) > 0 else m.lo, n) - (0.08 if kind == "kGrabWall" else 9.0)      # not the inside of the far wall, seen through a gap
    r = m.run(across(side), lambda s: (lambda p: p if p and dot(p, n) > face else None)(m.first(put(side, s, y), n)))
    return r and z(kind, "side " + side, *r, tuple(-c for c in n), NONE)

def side_wall(m, side):
    """a side at half height; when little is there (the gap of a slatted crate), the nearby height with the longest stretch"""
    best = None
    for h in (0.5, 0.45, 0.55, 0.4, 0.6, 0.35, 0.65):
        r = wall(m, side, h); L = math.dist(r["a"], r["b"]) if r else 0.0
        if r and (best is None or L > best[0] + 0.02): best = (L, r)
        a = "xyz".index(across(side))
        if best and best[0] > 0.5 * (m.hi[a] - m.lo[a]): break
    return best and best[1]

def slab(m, side, share=0.5):
    """the edge of something flat: thumb on top, fingers under it"""
    r = wall(m, side, share, "kGrabEdge")
    if not r: return None
    n = unit(side); c = mean((r["a"], r["b"]))
    up = add(c, n, -0.02)
    h = hits(m.V, m.T, up, UP); d = hits(m.V, m.T, up, DOWN)
    t = [x for x in (h[-1] + d[-1], h[0] + d[0]) if x < 0.08] if h and d else []      # a stack's whole height when a hand spans it, else the one layer
    r.update(what="edge " + side, palm=UP, fingers=tuple(-q for q in n), thick=t[0] if t else 0.0)
    return r

def seat(m, side):
    """the edge of a chair's seat: its height is where a ray from above lands a little in front of the middle of the chair"""
    n = unit(side)
    h = hits(m.V, m.T, (m.mid[0], m.hi[1] + 1.0, m.mid[2]), DOWN)
    if not h: return None
    r = slab(m, side, (m.hi[1] + 1.0 - h[0] - 0.012 - m.lo[1]) / (m.hi[1] - m.lo[1]))
    if r: r["what"] = "seat or table top " + side
    return r

def corner(m, side, top, kind, what):
    """the upper or lower edge on one side: at every step the surface point that is furthest out and up (or down) at once, in the last 12 cm"""
    n = unit(side); face = dot(m.hi if sum(n) > 0 else m.lo, n)
    back = what.startswith("back")          # a chair's back may lean far inside the box
    def at(s):
        best = None
        for k in range(1, 31):
            y = m.hi[1] - 0.004 * k if top else m.lo[1] + 0.004 * k
            p = m.first(put(side, s, y), n)
            if not p or not back and dot(p, n) < face - 0.08: continue
            v = dot(p, n) + (y if top else -y)
            if best is None or v > best[0] + 1e-6: best = (v, p)
        return best and best[1]
    r = m.run(across(side), at)
    if not r: return None
    inn = tuple(-c for c in n); c = add(mean(r), DOWN if top else UP, 0.01)
    p = m.first(c, n)
    return z(kind, what + " " + side, *r, DOWN if top else UP, inn, m.through(p, inn) if p and top else 0.0)

def ring(m, kind, h, axis=1, skip=None):
    """a circle round the axis at a height (a share, or top / bottom): centre and radius from 48 rays"""
    H = m.hi[axis] - m.lo[axis]
    y = m.hi[axis] - 0.012 if h == "top" else m.lo[axis] + 0.012 if h == "bottom" else m.lo[axis] + h * H
    c = list(m.mid); c[axis] = y; o = [a for a in range(3) if a != axis]
    if h == "top":        # the highest height where the outside closes all round (a bent rim, an ear)
        for k in range(1, 30):
            c[axis] = m.hi[axis] - 0.004 * k
            w = [hits(m.V, m.T, *_spoke(c, o, j, 24)) for j in range(24)]
            if all(w) and max(x[0] for x in w) - min(x[0] for x in w) < 2 * ON: break
        else: raise ValueError("no closed rim")
    for _ in range(4):
        P = []
        for j in range(48):
            q, d = _spoke(c, o, j, 48)
            w = hits(m.V, m.T, q, d)
            if not w: raise ValueError("the ring at %s is open" % h)
            P.append(add(q, d, w[0]))
        for a in o: c[a] += 2 * sum(p[a] - c[a] for p in P) / len(P) if max(math.dist(p, c) for p in P) - min(math.dist(p, c) for p in P) > 0.004 else 0.0
    R = [math.dist(p, c) for p in P]
    if max(R) - min(R) > 2 * ON: raise ValueError("the ring at %s is not round: %.3f..%.3f" % (h, min(R), max(R)))
    ax = [0.0] * 3; ax[axis] = 1.0
    r = sum(R) / len(R)
    if kind == "wall": return z("kGrabWall", "round the side", tuple(c), tuple(ax), (-1.0, 0.0, 0.0), (0.0, 0.0, 1.0), 0.0, "kGrabRing", r)
    if kind == "handle": return z("kGrabHandle", "neck", tuple(c), tuple(ax), (-1.0, 0.0, 0.0), (0.0, 0.0, 1.0), 2 * r, "kGrabRing", r)
    if kind == "lip": return z("kGrabEdge", "edge of the round top", tuple(c), tuple(ax), (0.0, 1.0, 0.0), (-1.0, 0.0, 0.0), 0.0, "kGrabRing", r)
    if kind == "edge": return z("kGrabEdge", "bottom edge", tuple(c), tuple(ax), (0.0, 1.0, 0.0), (-1.0, 0.0, 0.0), 0.0, "kGrabRing", r)
    th = sorted(m.through(p, tuple((c[a] - p[a]) / math.dist(p, c) for a in range(3))) for p in P)[len(P) // 2]
    return z("kGrabRim", "top rim", tuple(c), tuple(ax), (0.0, -1.0, 0.0), (-1.0, 0.0, 0.0), th, "kGrabRing", r)

def _spoke(c, o, j, n):
    """a ray from far outside to the axis: (origin, direction)"""
    w = 2 * math.pi * (j + 0.5) / n
    d = [0.0] * 3; d[o[0]], d[o[1]] = -math.cos(w), -math.sin(w)
    return tuple(c[a] - 4.0 * d[a] for a in range(3)), tuple(d)

def _at_x(a, b, x):
    k = (x - a[0]) / (b[0] - a[0])
    return add(a, add(b, a, -1), k)

def hole(m, side):
    """the bar above a hand hole in a crate's side: the widest gap in the wall, and what is left between it and the top"""
    n = unit(side); a = "xyz".index(across(side))
    face = dot(m.hi if sum(n) > 0 else m.lo, n)
    solid = lambda s, y: (lambda p: p is not None and dot(p, n) > face - 0.02)(m.first(put(side, s, y), n))
    best = None
    for i in range(6, 19):
        y = m.lo[1] + (m.hi[1] - m.lo[1]) * i / 20
        run = []; cur = []
        for j in range(81):
            s = m.lo[a] + (m.hi[a] - m.lo[a]) * (j + 0.5) / 81
            cur = [] if solid(s, y) else cur + [s]
            if len(cur) > len(run): run = cur
        if run and (best is None or run[-1] - run[0] > best[1] - best[0] + 0.004): best = (run[0], run[-1], y)
    if not best or best[1] - best[0] < 0.05 or best[1] - best[0] > 0.2: return None
    s = (best[0] + best[1]) / 2; y = best[2]
    while not solid(s, y):
        y += 0.002
        if y > m.hi[1]: return None
    y0 = y
    while solid(s, y + 0.002) and y < m.hi[1]: y += 0.002
    mid = (y0 + y) / 2
    P = [m.first(put(side, q, mid), n) for q in (best[0], best[1])]
    if None in P: return None
    return z("kGrabHandle", "hand hole " + side, *P, tuple(-c for c in n), DOWN, y - y0)      # the bar's height: fingers through the hole, closed on it

def bars(m):
    """the petrol can's middle grip bar: the highest bar over a gap, in the can's middle plane"""
    thin = 0 if m.hi[0] - m.lo[0] < m.hi[2] - m.lo[2] else 2
    long_ = 2 - thin
    P = []
    for i in range(60):
        s = m.lo[long_] + (m.hi[long_] - m.lo[long_]) * (i + 0.5) / 60
        o = [0.0, m.hi[1] + 1.0, 0.0]; o[thin], o[long_] = m.mid[thin], s
        h = hits(m.V, m.T, tuple(o), DOWN)
        if len(h) >= 4 and h[1] - h[0] < 0.05 and h[2] - h[1] > 0.015: P.append((add(tuple(o), DOWN, (h[0] + h[1]) / 2), h[1] - h[0]))
    if len(P) < 2 or math.dist(P[0][0], P[-1][0]) < HAND: raise ValueError("no grip bar over a gap")
    th = sorted(t for _, t in P)[len(P) // 2]; side = [0.0] * 3; side[thin] = 1.0
    return z("kGrabHandle", "middle grip bar", P[0][0], P[-1][0], DOWN, tuple(side), th)

def tyre(m):
    """axis x: the tread all round, and the bead on both sides (fingers hooked through the hole)"""
    out = [ring(m, "wall", 0.5, 0)]
    out[0]["what"] = "tread"
    c = out[0]["a"]; R = out[0]["radius"]
    for sg in (-1.0, 1.0):
        n = (sg, 0.0, 0.0); P = []
        for j in range(24):
            w = 2 * math.pi * (j + 0.5) / 24; d = (0.0, math.cos(w), math.sin(w))
            lo, hi = 0.0, None
            for k in range(1, 80):       # from the axis outward: the first radius where a ray along x meets rubber
                p = m.first(add((0.0, c[1], c[2]), d, R * k / 80), n)
                if p: hi = (R * k / 80, p[0]); break
            if hi is None: raise ValueError("no bead")
            P.append(hi)
        r = [p[0] for p in P]
        if max(r) - min(r) > 2 * ON: raise ValueError("the bead is not round: %.3f..%.3f" % (min(r), max(r)))
        rr = sum(r) / 24 + 0.004
        x = sorted(m.first(add((0.0, c[1], c[2]), (0.0, math.cos(w), math.sin(w)), rr), n)[0] for w in [2 * math.pi * (j + 0.5) / 24 for j in range(24)])[12]
        out.append(z("kGrabRim", "bead %sx" % ("-" if sg < 0 else "+"), (x, c[1], c[2]), n, (0.0, -1.0, 0.0), (-1.0, 0.0, 0.0), 0.0, "kGrabRing", rr))
    return out

def lying_tyre(V, T, k):
    """the zones of connected piece k, a tyre that lies any way: turned until its axis is x, measured, turned back"""
    import gen_shapes as H
    v, t = MG.pieces(V, T)[k]
    a = H.principal([(p, 1.0) for p in {tuple(round(x, 4) for x in p) for p in v}])[2]
    b = H.norm(H.cross(a, min(((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)), key=lambda e: abs(dot(e, a))))); c = H.cross(a, b)
    out = tyre(Mesh([(dot(p, a), dot(p, b), dot(p, c)) for p in v], t))
    back = lambda p: add(add(tuple(p[0] * x for x in a), b, p[1]), c, p[2])
    for r in out: r.update(a=back(r["a"]), b=back(r["b"]), what=r["what"].replace("x", "") + " of tyre %d" % k)
    return out

def points(r):
    """points of a zone, to test against the surface"""
    if r["shape"] == "kGrabLine": return [add(r["a"], add(r["b"], r["a"], -1), k / 8) for k in range(9)]
    n = r["b"]; e = min(range(3), key=lambda a: abs(n[a])); P = []
    u = tuple(float(a == e) - n[e] * n[a] for a in range(3)); l = math.sqrt(dot(u, u)); u = tuple(x / l for x in u)
    v = (n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0])
    for j in range(24):
        w = 2 * math.pi * (j + 0.5) / 24
        P.append(add(add(r["a"], u, r["radius"] * math.cos(w)), v, r["radius"] * math.sin(w)))
    return P

def zones_of(V, T, spec):
    """([zones], [places that are not there]) of one mesh"""
    out, none = [], []
    if spec[0][0] == "without":         # a bucket's wire handle, its connected piece number n: never a zone (Jay: a bucket is held by its body)
        v = {tuple(p) for p in MG.pieces(V, T)[spec[0][1]][0]}
        T, spec = [t for t in T if not all(tuple(V[i]) in v for i in t)], spec[1:]
    m = Mesh(V, T)
    for s in spec:
        if s[0] == "ring": r = ring(m, s[1], s[2])
        elif s[0] == "tyre": out += lying_tyre(V, T, s[1]) if len(s) > 1 else tyre(m); continue
        elif s[0] == "bars": r = bars(m)
        elif s[0] == "hole": r = hole(m, s[1])
        elif s[0] == "wall": r = side_wall(m, s[1])
        elif s[0] == "slab": r = slab(m, s[1])
        elif s[0] == "seat": r = seat(m, s[1])
        elif s[0] == "rim": r = corner(m, s[1], True, "kGrabRim", "top rim")
        elif s[0] == "top": r = corner(m, s[1], True, "kGrabEdge", "back top" if any(q[0] == "seat" for q in spec) else "top edge")
        elif s[0] == "bottom": r = corner(m, s[1], False, "kGrabEdge", "bottom edge")
        if r: out.append(r)
        else: none.append(" ".join(str(q) for q in s))
    for r in out:
        worst = max(off(V, T, p) for p in points(r))
        if worst > ON + (r["thick"] / 2 if r["kind"] == "kGrabHandle" else 0.0): raise ValueError("%s lies %.3f m off the surface" % (r["what"], worst))
        r["off"] = worst
    return out, none

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    parts = MG.read_parts(game, set(ZONES))
    f = lambda v: ("%.3f" % (v + 0.0)).replace("-0.000", "0.000") + "f"
    fs = lambda v: ", ".join(f(x) for x in v)
    rows, bad = [], []
    for m, spec in ZONES.items():
        V, T, _ = MG.drawn(parts[m])
        try: r, none = zones_of(V, T, spec)
        except ValueError as e: bad.append("%s: %s" % (m, e)); continue
        if not r: bad.append("%s: no zone" % m)
        rows.append((m, r))
        if none: print("%-26s has no %s" % (m, ", ".join(none)))
    if bad: raise SystemExit("NOT WRITTEN\n" + "\n".join(bad))
    o = ["// GENERATED by tools/propphys/gen_grab.py - do not edit. Where a hand can hold a prop, measured on the mesh a player sees: every",
         "// zone lies within %.0f mm of the drawn surface. The mesh's own frame, metres: a placed copy scales it." % (ON * 1000),
         "//",
         "// kind: kGrabHandle = made to be held, the hand closes round it; kGrabRim = the edge of an opening or a lip, fingers hook over it;",
         "//   kGrabEdge = the edge of a solid thing; kGrabWall = a flat or round side: one hand only presses, it takes two to lift.",
         "// shape kGrabLine: the zone runs from a to b. palm = the way the palm FACES, fingers = the way the fingertips go from there, both in the",
         "//   mesh's frame; fingers 0 0 0 = any way along the wall.",
         "// shape kGrabRing: a circle, a = its centre, b = its axis, radiusM. Here palm and fingers are given AT THE HAND'S OWN PLACE on the ring, as",
         "//   (outward from the axis, along b, round the ring): palm -1 0 0 = it faces the axis; fingers 0 0 1 = round it, either way.",
         "// thickM = what the hand closes on (a bar's thickness, a wall's); 0 = too thick to close on.",
         "// The prop always follows the hand: no zone swings. A bucket's wire handle is no zone, it is held by its body.",
         "enum GrabKind { kGrabHandle, kGrabRim, kGrabEdge, kGrabWall };", "enum GrabShape { kGrabLine, kGrabRing };",
         "struct GrabZone { const char* mesh; GrabKind kind; GrabShape shape; float a[3], b[3], radiusM, thickM, palm[3], fingers[3]; const char* what; };",
         "const GrabZone kGrabZones[] = {"]
    for m, r in rows:
        if m == next(iter(k for k in ZONES if k not in TEST)): o.append("    // ---- the 30 most placed props a hand can hold")
        for q in r: o.append('    { "%s", %s, %s, { %s }, { %s }, %s, %s, { %s }, { %s }, "%s" },' % (
            m, q["kind"], q["shape"], fs(q["a"]), fs(q["b"]), f(q["radius"]), f(q["thick"]), fs(q["palm"]), fs(q["fingers"]), q["what"]))
    txt = "\n".join(o + ["};", ""])
    n = sum(len(r) for _, r in rows)
    print("%d meshes, %d zones, the worst %.1f mm off the surface" % (len(rows), n, 1000 * max(q["off"] - (q["thick"] / 2 if q["kind"] == "kGrabHandle" else 0) for _, r in rows for q in r)))
    if "--check" in sys.argv:
        same = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("grab_zones.inc is %s" % ("up to date" if same else "*** OUT OF DATE ***"))
        return 0 if same else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote %s" % OUT)
    return 0

if __name__ == "__main__": sys.exit(main())
