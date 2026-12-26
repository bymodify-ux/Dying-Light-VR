#!/usr/bin/env python3
# gen_shapes.py - i4-props (PROPS, 2026-12-16): solid shapes that fit what is drawn, for props with legs, gaps or a hole. A loose one is ONE solid box
# in the game (test 45: dxBox for the chairs, the table, the sign and the tyre).
#
#   python tools/propphys/gen_shapes.py [--game "<Dying Light folder>"] [--check] [-v]
# Reads the game only. Output: src/ovr2xr/shape_props.inc.
#
# SHAPES says only which part of a mesh becomes which box; every number is fitted to the drawn triangles. THE CHECK, both ways, stops the run:
# Most props have no line there: fit_shapes.py found their boxes (shapefit.tsv, from shape_spec.py's lines), and the same check asks them here.
#   nothing drawn lies more than FIT outside the boxes, and no point of the boxes' outer surface lies more than FIT from something drawn.
import math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gen_grab as A                 # noqa: E402
import mesh_geom as MG               # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "shape_props.inc"))
FIT = 0.02
CODE = 40                            # popen::kMaxBoxes: a mesh with more keeps the plain shape
STEP = 0.008                         # m: the drawn surface is sampled this densely
THIN = 0.014                         # m: a thing falling at 1 m/s goes 20 mm a physics step, a thinner wall lets it through
GRIP = 0.075                         # m: a hand closes round a bar up to this thick

# One line per box or group: (what, kind, pieces, clip, options). pieces = numbers in MG.pieces' order (biggest first); clip = {axis: (low, high)} keeps
# only that stretch of them. kinds: "box" = the tightest turned box; "disc" = n boxes crossed into a 2n-cornered plate (n, share of the radius);
# "ring" = n boxes round a tyre's hole; "tube" = staves round any axis (tube()). trim = the box's faces go in by this much (m) along its thin sides, for a bent or a round part;
# cut = the same by name of the axis, for a part that tapers. reach = {axis: (from, to)}: the box runs from here to there.
SHAPES = {
    "tire_a": [("tyre", "ring", [0], {}, dict(n=10))],      # PR2: 12 -> 10, worst 15.0 -> 17.0 mm, hole and roll kept (gen_cost.py: the costliest pile)
    "tire_b": [("tyre %d" % k, "ring", [k], {}, o) for k, o in enumerate((dict(n=12, trim=0.018, out=-0.2), dict(n=12), dict(n=12, trim=0.018, out=-0.2)))],
    "slums_chair_a": [("seat", "box", [0, 11, 12], {"y": (0.414, 0.5)}, dict(cut={"z": 0.018}))]
        + [("back leg", "box", [k], {}, dict(cut={"x": 0.013, "z": 0.012})) for k in (1, 2)] + [("back rung", "box", [k], {}, dict(trim=0.006)) for k in (3, 4, 5)]
        + [("front leg", "box", [k], {}, {}) for k in (6, 7)] + [("stretcher", "box", [k], {}, {}) for k in (8, 9, 10)],
    "furniture_chair_aluminium_a":
        [("back", "box", [2, 3, 4], {}, {}), ("seat", "box", [5, 6, 7], {}, {})]
        + [("back top", "box", [1], {"y": (1.03, 2.0), "x": s}, dict(trim=0.003)) for s in ((-0.29, 0.0), (0.0, 0.29))]
        + [("back post", "box", [1], {"y": (0.45, 1.045), "x": s}, {}) for s in ((-1, -0.295), (0.295, 1))]
        + [("back leg", "box", [1], {"y": (-1, 0.45), "x": s}, {}) for s in ((-1, 0), (0, 1))]
        + [("front leg", "box", [0], {"y": (-1, 0.345), "x": s, "z": (0.2, 1)}, dict(reach={"y": (0.0, 0.37)})) for s in ((-1, 0), (0, 1))]
        + [("seat rail", "box", [0], {"y": (0.40, 1), "x": s, "z": (-1, 0.2)}, dict(trim=0.004, reach={"z": (-0.212, 0.245)})) for s in ((-1, -0.27), (0.27, 1))]
        + [("front bend", "box", [0], {"y": (0.335, 0.46), "x": s, "z": (0.235, 0.34)}, dict(trim=0.005)) for s in ((-1, 0), (0, 1))]
        + [("cross bar", "box", [0], {"y": (0.40, 1), "z": (-1, -0.2), "x": (-0.272, 0.272)}, dict(cut={"y": 0.003, "z": 0.003}))],
    "cafe_table_a": [("top", "disc", [0], {}, dict(n=5, share=0.96, reach={"y": (0.695, 0.739)})), ("foot", "disc", [1], {"y": (-0.01, 0.033)}, dict(n=4, share=0.94, reach={"y": (0.0, 0.030)})),
                     ("foot", "box", [1], {"x": (-0.153, 0.171), "z": (-0.175, 0.149)}, dict(reach={"y": (0.02, 0.051)})),
                     ("foot", "box", [1], {"x": (-0.079, 0.097), "z": (-0.101, 0.075)}, dict(reach={"y": (0.04, 0.078)})),
                     ("post", "box", [3], {}, dict(trim=0.003))],
    "road_sign_stop": [("post", "box", [3], {}, dict(trim=0.004)), ("plate", "plate", [0], {}, dict(n=4))] + [("clamp", "box", [k], {"x": (-1, -0.012), "z": (-0.06, 0.06)}, {}) for k in (1, 2)],
}

add, dot = A.add, A.dot
cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(v): n = math.sqrt(dot(v, v)); return tuple(x / n for x in v)

def sample(V, T, step=STEP):
    """points on the triangles, no further than `step` from each other: [(point, its share of the area)], row by row along the longest edge"""
    out = []
    for t in T:
        a, b, c = max(((V[t[k]], V[t[(k + 1) % 3]], V[t[(k + 2) % 3]]) for k in range(3)), key=lambda e: math.dist(e[0], e[1]))
        L = math.dist(a, b)
        if L < 1e-9: continue
        area = math.sqrt(sum(x * x for x in cross(add(b, a, -1), add(c, a, -1)))) / 2
        rows = max(1, math.ceil(2 * area / L / step)); P = []
        for i in range(rows + 1):
            p, q = add(a, add(c, a, -1), i / rows), add(b, add(c, b, -1), i / rows)
            n = max(1, math.ceil(math.dist(p, q) / step)) if i < rows else 0
            P += [add(p, add(q, p, -1), j / n if n else 0.0) for j in range(n + 1)]
        out += [(p, area / len(P)) for p in P]
    return out

def hull(Q):
    """the corners of the convex hull of points in a plane"""
    Q = sorted(set((round(x, 6), round(y, 6)) for x, y in Q)); out = []
    if len(Q) < 3: return Q
    for R in (Q, Q[::-1]):
        h = []
        for p in R:
            while len(h) > 1 and (h[-1][0] - h[-2][0]) * (p[1] - h[-2][1]) <= (h[-1][1] - h[-2][1]) * (p[0] - h[-2][0]): h.pop()
            h.append(p)
        out += h[:-1]
    return out

def principal(S):
    """three axes of a weighted point cloud, the longest first (Jacobi)"""
    W = sum(w for _, w in S); m = tuple(sum(p[a] * w for p, w in S) / W for a in range(3))
    C = [[sum((p[a] - m[a]) * (p[b] - m[b]) * w for p, w in S) / W for b in range(3)] for a in range(3)]
    E = [[float(a == b) for b in range(3)] for a in range(3)]
    for _ in range(30):
        p, q = max(((0, 1), (0, 2), (1, 2)), key=lambda k: abs(C[k[0]][k[1]]))
        if abs(C[p][q]) < 1e-15: break
        t = 0.5 * math.atan2(2 * C[p][q], C[q][q] - C[p][p]); c, s = math.cos(t), math.sin(t)
        for k in range(3): C[k][p], C[k][q] = c * C[k][p] - s * C[k][q], s * C[k][p] + c * C[k][q]
        for k in range(3): C[p][k], C[q][k] = c * C[p][k] - s * C[q][k], s * C[p][k] + c * C[q][k]
        for k in range(3): E[k][p], E[k][q] = c * E[k][p] - s * E[k][q], s * E[k][p] + c * E[k][q]
    return [tuple(E[a][k] for a in range(3)) for k in sorted(range(3), key=lambda k: -C[k][k])]

def bounds(P, axes):
    lo = [min(dot(p, u) for p in P) for u in axes]; hi = [max(dot(p, u) for p in P) for u in axes]
    c = (0.0, 0.0, 0.0)
    for u, l, h in zip(axes, lo, hi): c = add(c, u, (l + h) / 2)
    return c, axes, [(h - l) / 2 for l, h in zip(lo, hi)]

def tight(S):
    """the smallest turned box round the points: one axis = the cloud's longest or its thinnest, the other two turned in half degrees"""
    P, best = [p for p, _ in S], None
    pr = principal(S)
    for u in (pr[0], pr[2], (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)):
        a = norm(cross(u, min(((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)), key=lambda e: abs(dot(e, u)))))
        b = cross(u, a); Q = hull([(dot(p, a), dot(p, b)) for p in P])
        def area(t):
            c, s = math.cos(t), math.sin(t); X = [x * c + y * s for x, y in Q]; Y = [y * c - x * s for x, y in Q]
            return (max(X) - min(X)) * (max(Y) - min(Y))
        t = min((math.radians(k / 2) for k in range(0, 180)), key=lambda t: (round(area(t), 7), t))
        box = bounds(P, [u, norm(add(tuple(x * math.cos(t) for x in a), b, math.sin(t))), norm(add(tuple(x * math.cos(t) for x in b), a, -math.sin(t)))])
        v = box[2][0] * box[2][1] * box[2][2]
        if best is None or v < best[0] * 0.995: best = (v, box)
    return best[1]

def tidy(box):
    """the same box with its axes as near to x, y, z as they can be, right-handed"""
    c, ax, h = box
    out, used = [], set()
    for e in range(3):
        k = max((k for k in range(3) if k not in used), key=lambda k: abs(ax[k][e])); used.add(k)
        s = 1.0 if ax[k][e] >= 0 else -1.0
        out.append((tuple(s * x for x in ax[k]), h[k]))
    if dot(cross(out[0][0], out[1][0]), out[2][0]) < 0: out[2] = (tuple(-x for x in out[2][0]), out[2][1])
    return c, [u for u, _ in out], [x for _, x in out]

def plate(c, n_, u, reach, thick, n):
    """n boxes crossed into a 2n-cornered plate with its flat sides at `reach` from the middle; n_ = its axis, u = the way to one side"""
    v, out = cross(n_, u), []
    for k in range(n):
        t = math.pi * k / n
        a = norm(add(tuple(x * math.cos(t) for x in u), v, math.sin(t)))
        out.append((c, [a, n_, cross(a, n_)], [reach, thick, reach * math.tan(math.pi / (2 * n))]))
    return out

def fit(kind, S, o, corners):
    """([boxes], opening or None) of one line of SHAPES"""
    P = [p for p, _ in S]
    if kind == "box":
        c, ax, h = tight(S)
        k = h.index(max(h))
        return [(c, ax, [x if i == k else max(0.004, x - o.get("trim", 0.0)) for i, x in enumerate(h)])], None
    n_ = principal([(p, 1.0) for p in corners])[2]   # flat and round: the thinnest way is the axis. The mesh's corners stand evenly round it, its area does not
    e = "xyz"[max(range(3), key=lambda a: abs(n_[a]))]
    if abs(n_["xyz".index(e)]) > 0.99999: n_ = tuple(float(a == e) for a in "xyz")
    elif n_["xyz".index(e)] < 0: n_ = tuple(-x for x in n_)
    u = norm(cross(n_, min(((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)), key=lambda a: abs(dot(a, n_)))))
    c, _, h = bounds(P, [u, n_, cross(u, n_)])
    r = lambda p: math.sqrt(max(0.0, sum((x - y) ** 2 for x, y in zip(p, c)) - (dot(p, n_) - dot(c, n_)) ** 2))
    n = o["n"]
    if kind == "plate":                              # a plate that IS a polygon: its nearest side says how it is turned
        far = 0.9 * max(map(r, P)); edge = [p for p in P if r(p) > far]
        v = cross(n_, u)
        best = min((math.pi * k / (2 * n) / 40 for k in range(40 * 2)), key=lambda t: max(abs(dot(add(p, c, -1), add(tuple(x * math.cos(t) for x in u), v, math.sin(t)))) for p in edge))
        u = norm(add(tuple(x * math.cos(best) for x in u), v, math.sin(best)))
        return plate(c, n_, u, max(dot(add(p, c, -1), u) for p in P), h[1], n), None
    R = max(map(r, P))
    k = math.cos(math.pi / (2 * n))
    p = add(next(p for p in sorted(corners) if r(p) > 0.998 * R), c, -1)       # the boxes' outer corners stand where the round thing's own do
    p = norm(add(p, n_, -dot(p, n_))); t = math.pi / (2 * n if kind == "disc" else n)
    u = add(tuple(x * math.cos(t) for x in p), cross(n_, p), math.sin(t))
    if kind == "disc": return plate(c, n_, u, R * o.get("share", (1 + k) / 2), h[1], n), None     # half in, half out
    inner, k = min(map(r, P)), math.cos(math.pi / n)
    d0, d1 = inner, R * (k + o.get("out", 0.3) * (1 - k))             # the shoulders are round: a little less than half out
    out, v = [], cross(n_, u)
    for j in range(n):
        t = 2 * math.pi * j / n
        a = norm(add(tuple(x * math.cos(t) for x in u), v, math.sin(t)))
        out.append((add(c, a, (d0 + d1) / 2), [a, n_, cross(a, n_)], [(d1 - d0) / 2, h[1] - o.get("trim", 0.015), d1 * math.tan(math.pi / n)]))
    return out, (c, n_, d0, h[1])

def sides(S, o):
    """(where the hollow's middle is, [the way side i faces], f(i, y) = how far the drawn outside of side i is from the middle at height y)"""
    at, n, e = o["at"], o["n"], o.get("oval", 1.0)                  # oval = its length along x over its width along z: the sides of a long one are turned with it
    W = [norm((math.cos(2 * math.pi * i / n) / e, 0.0, math.sin(2 * math.pi * i / n))) for i in range(n)]
    W = [tuple(0.0 if abs(x) < 1e-9 else x for x in w) for w in W]
    seen = {}
    def out(i, y):
        if (i, y) not in seen:
            for band in (0.006, 0.012, 0.025, 0.05, 0.1):
                P = [(p[0] - at[0]) * W[i][0] + (p[2] - at[1]) * W[i][2] for p, _ in S if abs(p[1] - y) < band]
                if P: break
            seen[i, y] = max(P)
        return seen[i, y]
    return at, W, out

def pot(S, o):
    """walls and floor of a thing that is open on top. o: at (x, z), n sides, ys = the heights between which the walls run straight, wall = their thickness,
    pull = how far the flat sides are drawn in (an n-cornered pot stands out of a round one at its corners), floor = (number of plates, from, to),
    solid = [(number of plates, from, to)]: stretches that are closed"""
    (x0, z0), W, out = sides(S, o); n, ys, wall, pull = o["n"], o["ys"], max(THIN, min(o["wall"], 0.04)), o.get("pull", 1.0)
    mid = lambda i, y: (pull * out(i, y) - o["wall"])                  # the INNER face is the drawn one; a thin wall grows outward
    boxes = []
    for y0, y1 in zip(ys, ys[1:]):
        for i in range(n):
            w, t = W[i], cross(W[i], (0.0, 1.0, 0.0))
            a, b = mid(i, y0), mid(i, y1)
            low, top = (x0 + w[0] * a, y0, z0 + w[2] * a), (x0 + w[0] * b, y1, z0 + w[2] * b)
            up = norm(add(top, low, -1)); nrm = cross(up, t); lo = hi = 0.0
            if dot(nrm, w) < 0: nrm = tuple(-x for x in nrm)
            ends = []
            for y in (y0, y1):
                d0, e = mid(i, y) + wall, []
                for j in (i - 1, (i + 1) % n):
                    sn = dot(t, W[j]); e.append((mid(j, y) + wall - d0 * dot(w, W[j])) / sn if abs(sn) > 1e-4 else 0.0)
                ends.append((min(e), max(e)))
            lo, hi = (0.35 * min(e[k] for e in ends) + 0.65 * max(e[k] for e in ends) if k == 0 else 0.65 * max(e[k] for e in ends) + 0.35 * min(e[k] for e in ends) for k in (0, 1))
            c = add(add(tuple((p + q) / 2 for p, q in zip(low, top)), nrm, wall / 2), t, (lo + hi) / 2)
            boxes.append((c, [nrm, up, cross(nrm, up)], [wall / 2, math.dist(low, top) / 2, (hi - lo) / 2]))
    for k, y0, y1 in [o.get("floor")] * bool(o.get("floor")) + o.get("solid", []):
        hx, hz = (max(abs(p[a] - m) for p, _ in S if y0 - 0.004 <= p[1] <= y1 + 0.004) for a, m in ((0, x0), (2, z0)))
        c, h = (x0, (y0 + y1) / 2, z0), (y1 - y0) / 2
        if n == 4: boxes.append((c, [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)], [hx, h, hz]))
        elif abs(hx - hz) < 0.04 * hx: boxes += plate(c, (0.0, 1.0, 0.0), (1.0, 0.0, 0.0), (hx + hz) / 2 * (1 + math.cos(math.pi / (2 * k))) / 2 if k > 1 else 0.8 * hx, h, k) if k > 1 \
            else [(c, [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)], [0.8 * hx, h, 0.8 * hz])]
        else:
            for j in range(k):
                t = math.pi / 2 * (j + 0.5) / k
                boxes.append((c, [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)], [hx * min(1.0, 1.04 * math.cos(t)), h, hz * min(1.0, 1.04 * math.sin(t))]))
    return boxes

def bent(S, n, N=24):
    """the points of a slightly bent bar or plank in n stretches, cut across its length where each is as straight as can be"""
    u = principal(S)[0]; d = [dot(p, u) for p, _ in S]; lo, far = min(d), max(d) - min(d) + 1e-6
    B = [[] for _ in range(N)]
    for q, x in zip(S, d): B[int((x - lo) / far * N)].append(q)
    def cost(a, b):
        P = [q for s in B[a:b] for q in s][::7]
        if len(P) < 8: return 9.0
        h = bounds([p for p, _ in P], principal(P))[2]; return h[1] * h[2] * (h[1] + h[2])
    C = {(a, b): cost(a, b) for a in range(N) for b in range(a + 2, N + 1)}; best = [{0: (0.0, 0)}]
    for _ in range(n): best.append({b: min((best[-1][a][0] + C[a, b], a) for a in best[-1] if (a, b) in C) for b in range(2, N + 1) if any((a, b) in C for a in best[-1])})
    cut = [N]
    for k in range(n, 0, -1): cut.append(best[k][cut[-1]][1])
    cut = cut[::-1]
    return [[q for s in B[a:b] for q in s] for a, b in zip(cut, cut[1:])]

def drum(S, o):
    """a closed round thing in o["steps"] steps, cut where they follow its outline best, each n plates crossed (n = a list: one number a step, 1 = one square box)"""
    (x0, z0), n = o.get("at", (0.0, 0.0)), o["n"]; m = o.get("steps") or len(n); n = [n] * m if isinstance(n, int) else list(n)
    lo, hi = min(p[1] for p, _ in S), max(p[1] for p, _ in S); N = 60; R = [0.0] * N
    for p, _ in S:
        k = min(N - 1, int((p[1] - lo) / (hi - lo) * N)); R[k] = max(R[k], math.hypot(p[0] - x0, p[2] - z0))
    for k in range(1, N): R[k] = R[k] or R[k - 1]
    least = max(1, math.ceil(THIN / ((hi - lo) / N)))             # a step is never thinner than a box may be
    cost = [[(max(R[a:b]) - min(R[a:b])) ** 4 if b > a else 0.0 for b in range(N + 1)] for a in range(N)]
    best = [{0: (0.0, 0)}]
    for _ in range(m): best.append({b: min((best[-1][a][0] + cost[a][b], a) for a in best[-1] if a + least <= b) for b in range(1, N + 1) if any(a + least <= b for a in best[-1])})
    cut = [N]
    for k in range(m, 0, -1): cut.append(best[k][cut[-1]][1])
    out, cut = [], cut[::-1]
    for n, a, b in zip(n, cut, cut[1:]):
        y0, y1, r = lo + (hi - lo) * a / N, lo + (hi - lo) * b / N, (max(R[a:b]) + min(R[a:b])) / 2
        out += [(c, ax, [max(x, THIN / 2) for x in h]) for c, ax, h in ([((x0, (y0 + y1) / 2, z0), [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)], [0.85 * r, (y1 - y0) / 2, 0.85 * r])] if n == 1 else
            plate((x0, (y0 + y1) / 2, z0), (0.0, 1.0, 0.0), (1.0, 0.0, 0.0), r * (1 + math.cos(math.pi / (2 * n))) / 2, (y1 - y0) / 2, n))]
    return out

def tube(o):
    """n staves round an axis (o["axis"], z when it is not said): at = where that axis stands on the next two axes (x: y and z; y: z and x; z: x and y),
    r = (inner, outer), z = (from, to) along it; to = the radii at the far end, for a barrel's belly; only = the staves that are there, stave j at
    first + 360 j / n degrees from the first of the two axes"""
    k = "xyz".index(o.get("axis", "z")); e, f, g = (tuple(float(a == (k + i) % 3) for a in range(3)) for i in (1, 2, 0))
    n, (z0, z1), near = o["n"], o["z"], o["r"]; far, out = o.get("to", near), []
    for j in o["only"] if "only" in o else range(n):
        t = math.radians(o.get("first", 0.0)) + 2 * math.pi * j / n
        a = add(tuple(x * math.cos(t) for x in e), f, math.sin(t)); side = cross(g, a)
        p, q = (add(add(add((0.0, 0.0, 0.0), e, o["at"][0]), f, o["at"][1]), add(tuple(x * sum(r) / 2 for x in a), g, z)) for r, z in ((near, z0), (far, z1)))
        u = norm(add(q, p, -1)); m = cross(side, u)               # u runs along the stave, m out of it
        out.append((tuple((x + y) / 2 for x, y in zip(p, q)), [m, side, u], [(near[1] - near[0] + far[1] - far[0]) / 4, (near[1] + far[1]) / 2 * math.tan(math.pi / n), math.dist(p, q) / 2]))
    return out

def local(box, p): return [dot(add(p, box[0], -1), u) for u in box[1]]
def outside(box, p):
    """how far a point lies out of a box (0 = in it)"""
    return math.sqrt(sum(max(0.0, abs(x) - h) ** 2 for x, h in zip(local(box, p), box[2])))

class Cloud:
    """the nearest sampled point of the drawn surface, within 12 cm"""
    def __init__(self, S, c=0.02):
        self.c, self.g = c, {}
        for p, _ in S: self.g.setdefault(tuple(int(math.floor(x / c)) for x in p), []).append(p)
    def far(self, p):
        k, best = tuple(int(math.floor(x / self.c)) for x in p), 0.12
        for d in range(7):
            if best <= (d - 1) * self.c: break
            for i in range(-d, d + 1):
                for j in range(-d, d + 1):
                    for l in range(-d, d + 1):
                        if max(abs(i), abs(j), abs(l)) == d:
                            for q in self.g.get((k[0] + i, k[1] + j, k[2] + l), ()): best = min(best, math.dist(p, q))
        return best

def skin(boxes, step=0.01, only=None):
    """points on the outer surface of all the boxes together: (point, box number)"""
    for b, (c, ax, h) in enumerate(boxes):
        if only and b not in only: continue
        bar = h.index(max(h)) if grip(h) else None          # the end of a bar is often an open tube: its edge counts, its middle not
        for a in range(3):
            i, j = [k for k in range(3) if k != a]
            ni, nj = max(1, math.ceil(2 * h[i] / step)), max(1, math.ceil(2 * h[j] / step))
            for s in (-1, 1):
                for x in range(ni + 1):
                    for y in range(nj + 1):
                        if a == bar and 0 < x < ni and 0 < y < nj: continue
                        p = add(add(add(c, ax[a], s * h[a]), ax[i], h[i] * (2 * x / ni - 1)), ax[j], h[j] * (2 * y / nj - 1))
                        if not any(q != b and all(abs(v) < w - 1e-4 for v, w in zip(local(boxes[q], p), boxes[q][2])) for q in range(len(boxes))): yield p, b

def quat(ax):
    """(x, y, z, w) whose Rot takes x, y, z to the three axes: hold::FromR of the matrix with them as columns"""
    m = [[ax[k][r] for k in range(3)] for r in range(3)]
    w = math.sqrt(max(0.0, 1 + m[0][0] + m[1][1] + m[2][2])) / 2
    q = [math.sqrt(max(0.0, 1 + 2 * m[k][k] - m[0][0] - m[1][1] - m[2][2])) / 2 for k in range(3)]
    k = max(range(4), key=lambda i: (q + [w])[i])
    if k == 3: q = [(m[2][1] - m[1][2]) / (4 * w), (m[0][2] - m[2][0]) / (4 * w), (m[1][0] - m[0][1]) / (4 * w)]
    else:
        i, j = (k + 1) % 3, (k + 2) % 3; s = 4 * q[k]
        w = (m[j][i] - m[i][j]) / s; q[i] = (m[i][k] + m[k][i]) / s; q[j] = (m[j][k] + m[k][j]) / s
    return q + [w] if w >= 0 else [-x for x in q] + [-w]

def shapes(V, T, spec):
    """([(what, box)], [openings], drawn sample)"""
    solid = MG.pieces(V, T)
    parts = [sample(v, t) for v, t in solid]
    out, holes = [], []
    for what, kind, pieces, clip, o in spec:
        if kind == "at":                             # a box written out: o = (x from, to, y from, to, z from, to)
            out.append((what, (tuple((o[k] + o[k + 1]) / 2 for k in (0, 2, 4)), [(1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)], [(o[k + 1] - o[k]) / 2 for k in (0, 2, 4)])))
            continue
        if kind == "round":                          # an upright round written out: o = (x, z, radius, y from, to, n crossed boxes with 2n corners)
            x, z, r, y0, y1, n = o; r *= (1 + math.cos(math.pi / 2 / n)) / 2       # its flats as far in as its corners are out
            for j in range(n):
                t = math.pi * j / n
                out.append((what, ((x, (y0 + y1) / 2, z), [(math.cos(t), 0.0, math.sin(t)), (0.0, 1.0, 0.0), (-math.sin(t), 0.0, math.cos(t))], [r, (y1 - y0) / 2, r * math.tan(math.pi / 2 / n)])))
            continue
        S = [(p, w) for k in pieces for p, w in parts[k] if all(lo <= p["xyz".index(a)] <= hi for a, (lo, hi) in clip.items())]
        if not S: raise ValueError("%s: nothing is drawn there" % what)
        if kind == "pot":
            out += [(what if k < (len(o["ys"]) - 1) * o["n"] else "floor", tidy(b)) for k, b in enumerate(pot(S, o))]
            continue
        if kind == "drum":
            out += [(what, tidy(b)) for b in drum(S, o)]
            continue
        if kind == "bent":                           # a bent bar or plank in n straight stretches
            out += [(what, tidy(tight(s))) for s in bent(S, o["n"])]
            continue
        if kind == "tube":
            out += [(what, tidy(b)) for b in tube(o)]
            continue
        boxes, hole = fit(kind, S, o, {tuple(round(x, 4) for x in p) for k in pieces for p in solid[k][0]})
        if hole: holes.append((what,) + hole)
        for c, ax, h in map(tidy, boxes):
            h = [x - o.get("cut", {}).get(a, 0.0) for a, x in zip("xyz", h)]
            for a, (lo, hi) in o.get("reach", {}).items():
                k = "xyz".index(a); c, h = add(c, ax[k], ((lo + hi) / 2 - c[k]) / ax[k][k]), [(hi - lo) / 2 if i == k else x for i, x in enumerate(h)]
            out.append((what, (c, ax, h)))
    return out, holes, [s for p in parts for s in p]

def measure(boxes, S, holes=()):
    """(how far the drawn lies out of the boxes: worst, where), (how far their surface lies from the drawn: worst, where, box). A tyre is open between its
    two beads: the boxes close that gap, so their faces round the hole are not asked"""
    a = max(((min(outside(b, p) for b in boxes), p) for p, _ in S), key=lambda x: x[0])
    c = Cloud(S)
    return a, max(((c.far(p), p, b) for p, b in skin(boxes) if not any(in_hole(h, p) for h in holes)), key=lambda x: x[0])

def settle(boxes, S, holes=()):
    """the boxes with their faces moved, a few millimetres at a time, to where the check is passed best: what is further off than SOFT counts, the worst most by far"""
    SOFT, C, boxes = 0.015, Cloud(S), [(c, ax, list(h)) for c, ax, h in boxes]
    least = [[0.8 * x for x in h] for _, _, h in boxes]         # a thin box lets things through: never less than 4/5 of what was fitted
    seen, P = {}, {}
    for p, _ in S: P.setdefault(tuple(round(x / 0.012) for x in p), p)
    P = [P[k] for k in sorted(P)]
    cost = lambda d: (1000 * max(0.0, d - SOFT)) ** 4
    def off(p):
        k = tuple(round(x, 3) for x in p)
        if k not in seen: seen[k] = C.far(p)
        return seen[k]
    def shell(i, B): return sum(cost(off(p)) for p, _ in skin(B, 0.02, (i,)) if not any(in_hole(h, p) for h in holes))
    D = [[outside(b, p) for p in P] for b in boxes]
    total = lambda: sum(cost(min(x)) for x in zip(*D))
    E = [shell(i, boxes) for i in range(len(boxes))]
    for step in (0.008, 0.004, 0.002):
        for _ in range(8):
            moved = False
            for i in range(len(boxes)):
                reach = math.sqrt(sum(x * x for x in boxes[i][2])) + 0.08
                J = [j for j, p in enumerate(P) if math.dist(p, boxes[i][0]) < reach]        # further off this box changes nothing for them
                rest = [min([D[q][j] for q in range(len(D)) if q != i] or [9.0]) for j in J]
                A = sum(cost(min(D[i][j], y)) for j, y in zip(J, rest))
                for k in range(3):
                    for side in (1, -1):
                        for g in (step, -step):
                            c, ax, h = boxes[i]
                            if h[k] + g / 2 < least[i][k]: continue
                            b = (add(c, ax[k], side * g / 2), ax, [x + g / 2 if a == k else x for a, x in enumerate(h)])
                            d = [outside(b, P[j]) for j in J]
                            a = sum(cost(min(x, y)) for x, y in zip(d, rest)); B = boxes[:i] + [b] + boxes[i + 1:]
                            if a >= A + E[i]: continue
                            e = shell(i, B)
                            if a + e < A + E[i] - 1e-7: 
                                boxes, A, E[i], moved = B, a, e, True
                                for j, x in zip(J, d): D[i][j] = x
            E = [shell(i, boxes) for i in range(len(boxes))]
            if not moved or total() + sum(E) < 1e-9: break
        if total() + sum(E) < 1e-9: break
    return boxes

def in_hole(hole, p):
    _, c, n_, r, h = hole
    d = add(p, c, -1); x = dot(d, n_)
    return abs(x) < h and math.sqrt(max(0.0, dot(d, d) - x * x)) < 1.1 * r

def gap(box, c, n_):
    """how far a box stays from the axis through c along n_"""
    out = 9.0
    for p, _ in skin([box]):
        d = add(p, c, -1); out = min(out, math.sqrt(max(0.0, dot(d, d) - dot(d, n_) ** 2)))
    return out

def grip(h):
    """the thickness of a bar a hand closes round, 0 = none"""
    s = sorted(h)
    return 2 * s[1] if 2 * s[1] <= GRIP and s[2] > 1.2 * s[1] and 2 * s[2] >= A.HAND else 0.0

def free_way(V, T, hole, others):
    """how far a head could go into the hole from each side of it before something stops it: (along the axis, against it), metres, 9 = free"""
    _, c, n_, r, h = hole
    u = norm(cross(n_, min(((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)), key=lambda a: abs(dot(a, n_))))); v = cross(n_, u)
    out = []
    for s in (1.0, -1.0):
        d, best = tuple(s * x for x in n_), 9.0
        for rr in (0.0, 0.5, 0.9):
            for k in range(8 if rr else 1):
                t = 2 * math.pi * k / 8
                o = add(add(c, u, rr * r * math.cos(t)), v, rr * r * math.sin(t))
                w = A.hits(V, T, o, d)
                if w: best = min(best, w[0])
        out.append(best)
    return out

def opening(V, T, o):
    """dict(at (x, z), rim, floor: heights, half: (x, z) inside at the rim, low: the same at the floor, round) of a container as it is DRAWN; o = its line in shape_spec.py"""
    import gen_container as GC
    solid = MG.pieces(V, T); v, t = [], []
    for k in o.get("body", [0]):
        t += [tuple(i + len(v) for i in x) for x in solid[k][1]]; v += solid[k][0]
    q = GC.pool(v, t); g = lambda k: o.get(k, q.get(k)); at, rim, floor = g("at"), g("rim"), g("floor")
    square = o.get("square", q["full"] > 0.94)
    # the narrowest place of the opening's own edge: the top 5 cm, or the upper half of a low thing
    d = min(0.05, (rim - floor) / 2)
    half = [GC.walls(v, t, at, rim - d * k / 4, not square)[0] for k in (1, 2, 3, 4)]
    half = tuple(min(h[a] for h in half) for a in (0, 1))
    # nothing drawn may stand in it: a rolled rim, a post in a corner (a square opening's corners count less, as in shapefit.cpp)
    def q(p):
        a, b = abs(p[0] - at[0]) / half[0], abs(p[2] - at[1]) / half[1]
        return math.hypot(a, b) if not square else (a ** 4 + b ** 4) ** 0.25
    k = min([1.0] + [q(p) for p, _ in sample(v, t, 0.02) if rim - d < p[1] < rim + 0.05])
    half = tuple(x * k for x in half)
    low = GC.walls(v, t, at, floor + 0.12 * (rim - floor), not square)[0]
    return dict(at=at, rim=rim, floor=floor, half=half, low=low, round=not square, edge=d)

def mouth(boxes, w):
    """the radius of the widest round thing that goes in between the boxes, at the opening's edge"""
    out = min(w["half"])
    near = [(c, ax, h) for c, ax, h in boxes if c[1] + sum(abs(u[1]) * x for u, x in zip(ax, h)) > w["rim"] - w["edge"]]
    for p, _ in skin(near, max(0.006, out / 25)):
        if w["rim"] - w["edge"] < p[1] < w["rim"] + 0.002: out = min(out, math.hypot(p[0] - w["at"][0], p[2] - w["at"][1]))
    c = (w["at"][0], w["rim"] - w["edge"] / 2, w["at"][1])
    return 0.0 if any(outside(b, c) == 0 for b in boxes) else out

def leaks(boxes, w, ball=0.015):
    """can a ball this big get out of the container other than through its opening? It starts in the middle and goes cell by cell, under the rim"""
    cell = max(0.006, max(w["half"]) / 40); x0, z0 = w["at"]; y0 = (w["rim"] + w["floor"]) / 2
    B = [(c, ax, h, math.sqrt(dot(h, h)) + ball) for c, ax, h in boxes]
    def free(k):
        p = (x0 + k[0] * cell, y0 + k[1] * cell, z0 + k[2] * cell)
        return not any(math.dist(p, c) < r and outside((c, ax, h), p) < ball for c, ax, h, r in B)
    far = [2 * max(a, b) + 0.1 for a, b in zip(w["half"], w["low"])]; top, low = w["rim"] - ball, w["floor"] - 0.06
    q, seen = [(0, 0, 0)], {(0, 0, 0)}
    if not free((0, 0, 0)): return False
    while q:
        k = q.pop()
        if abs(k[0] * cell) > far[0] or abs(k[2] * cell) > far[1] or y0 + k[1] * cell < low: return True
        for a in range(3):
            for s in (-1, 1):
                n = tuple(v + s * (i == a) for i, v in enumerate(k))
                if n not in seen and y0 + n[1] * cell < top:
                    seen.add(n)
                    if free(n): q.append(n)
    return False

FITTED = os.path.join(HERE, "shapefit.tsv")
def fitted():
    """{mesh: [(how, box)]} of shapefit.tsv"""
    out = {}
    if os.path.isfile(FITTED):
        for l in open(FITTED, encoding="utf-8").read().split("\n")[2:]:
            c = l.split("\t")
            if len(c) < 3: continue
            v = [float(x) for x in c[2].split()]
            out.setdefault(c[0], []).append((c[1], (tuple(v[:3]), [tuple(v[3:6]), tuple(v[6:9]), tuple(v[9:12])], v[12:])))
    return out
def save_fitted(have):
    o = ["# Written by tools/propphys/fit_shapes.py. The boxes it fitted: middle, three axes, half sizes; metres, the mesh's frame. Checked by gen_shapes.py", "mesh\thow\tbox"]
    o += ["%s\t%s\t%s" % (m, how, " ".join("%.5f" % x for x in (*c, *ax[0], *ax[1], *ax[2], *h))) for m in sorted(have) for how, (c, ax, h) in have[m]]
    open(FITTED, "w", encoding="utf-8", newline="\n").write("\n".join(o) + "\n")

def boxes_of(mesh):
    """how many boxes shape_props.inc has for a mesh"""
    return open(OUT, encoding="utf-8").read().split("kShapeRings")[0].count('{ "%s", {' % mesh) if os.path.isfile(OUT) else 0

def asked(V, T, o):
    """the part of a mesh that its boxes must fit: without what shape_spec.py skips, and with "caps" the open ends of its bars closed"""
    v, t = [], []
    for k, (pv, pt) in enumerate(MG.pieces(V, T)):
        if k in o.get("skip", ()): continue
        if o.get("caps"): pv, pt = capped(pv, pt)
        t += [tuple(i + len(v) for i in x) for x in pt]; v += pv
    for x0, x1, y, z0, z1 in o.get("patch", ()):
        t += [(len(v), len(v) + 1, len(v) + 2), (len(v), len(v) + 2, len(v) + 3)]; v = v + [(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)]
    return v, t
def capped(V, T):
    """a piece with each open end closed by a fan of triangles"""
    at, V, T = {}, list(V), list(T); same = [at.setdefault(tuple(round(x, 4) for x in p), i) for i, p in enumerate(V)]; n, go = {}, {}
    for t in T:
        for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
            e = tuple(sorted((same[a], same[b]))); n[e] = n.get(e, 0) + 1
    for (a, b), k in sorted(n.items()):
        if k == 1 and a != b: go.setdefault(a, []).append(b); go.setdefault(b, []).append(a)
    left = set(go)
    while left:
        q = [min(left)]; left.discard(q[0])
        for a in q:
            for b in go[a]:
                if b in left: left.discard(b); q.append(b)
        m = len(V); V.append(tuple(sum(V[i][a] for i in q) / len(q) for a in range(3)))
        T += [(a, b, m) for a in sorted(q) for b in go[a] if a < b]
    return V, T

def under(box): return box[0][1] - sum(abs(u[1]) * x for u, x in zip(box[1], box[2]))
def feet(boxes, S):
    """[(box number, its lowest corner, the lowest drawn point in it)] of the boxes that the thing stands on"""
    low = min(p[1] for p, _ in S); out = []
    for i, b in enumerate(boxes):
        y = under(b)
        if abs(y - low) > 0.025: continue
        k = max(range(3), key=lambda a: abs(b[1][a][1]))
        P = [p[1] for p, _ in S if p[1] < y + 0.06 and all(abs(x) < h + 0.004 for a, (x, h) in enumerate(zip(local(b, p), b[2])) if a != k)]
        if P and min(P) < low + 0.025: out.append((i, y, min(P)))
    return out
def rest(points, at, reach=0.04):
    """(height of the floor under `at` = (x, z), its tilt in degrees) when a body with these corners is put down: the plane on three of them that all others
    are above, with `at` between the three"""
    low = min(p[1] for p in points); P = sorted({tuple(round(x, 4) for x in p) for p in points if p[1] < low + reach}); best = (low, 90.0)
    P = [p for p in P if not any(q[1] <= p[1] and math.hypot(p[0] - q[0], p[2] - q[2]) < 0.004 and q != p for q in P)]
    for i in range(len(P)):
        for j in range(i):
            for k in range(j):
                a, b, c = P[i], P[j], P[k]; n = cross(add(b, a, -1), add(c, a, -1))
                if abs(n[1]) < 1e-7: continue
                s = [(q[0] - p[0]) * (at[1] - p[2]) - (q[2] - p[2]) * (at[0] - p[0]) for p, q in ((a, b), (b, c), (c, a))]
                if min(s) < 0 < max(s): continue
                h = lambda x, z: a[1] - (n[0] * (x - a[0]) + n[2] * (z - a[2])) / n[1]
                y = h(*at)
                if y >= best[0] + 1e-6 or best[1] == 90.0:
                    if all(p[1] > h(p[0], p[2]) - 0.0004 for p in P): best = (y, math.degrees(math.atan(math.hypot(n[0], n[2]) / abs(n[1]))))
    return best
def corners(boxes): return [tuple(c[a] + sum(s[k] * h[k] * ax[k][a] for k in range(3)) for a in range(3)) for c, ax, h in boxes for s in ((i, j, l) for i in (-1, 1) for j in (-1, 1) for l in (-1, 1))]

def stand(boxes, S, dark, tol):
    """the same boxes, each foot as low as it is drawn, or as near to that as the fit allows: else a chair rocks, and a cart's wheels scrape"""
    boxes = list(boxes); C = Cloud(S)
    def worst(i, b):
        B = boxes[:i] + [b] + boxes[i + 1:]; r = math.sqrt(dot(b[2], b[2])) + 0.08
        a = max([min(outside(x, p) for x in B) for p, _ in S[::3] if math.dist(p, b[0]) < r] or [0.0])
        return max([a] + [C.far(p) for p, _ in skin(B, 0.01, (i,)) if not dark(p)])
    for i, y, at in feet(boxes, S):
        if abs(y - at) < 0.0015: continue
        c, ax, h = boxes[i]; k = max(range(3), key=lambda a: abs(ax[a][1])); most = max(worst(i, boxes[i]), tol)
        for part in (1.0, 0.75, 0.5, 0.25):
            d = part * (y - at); g = d / abs(ax[k][1])      # > 0: the box gets longer, down
            if abs(ax[k][1]) < 0.7 or h[k] + g / 2 < THIN / 2: b = (add(c, (0.0, -d, 0.0)), ax, h)
            else: b = (add(c, ax[k], -g / 2 * (1 if ax[k][1] > 0 else -1)), ax, [x + g / 2 if a == k else x for a, x in enumerate(h)])
            if worst(i, b) <= most: boxes[i] = b; break
    return boxes

def flat(boxes, S, dark, tol):
    """the same boxes for a thing that would lean: its biggest plate near the floor is laid level there, and nothing hangs below it. None = that fits nowhere"""
    low = min(p[1] for p, _ in S); C = Cloud(S); best = None
    for i, (c, ax, h) in enumerate(boxes):
        k = max(range(3), key=lambda a: abs(ax[a][1]))
        if abs(ax[k][1]) < 0.9 or under(boxes[i]) > low + 0.03: continue
        a, b = [q for q in range(3) if q != k]; u = norm((ax[a][0], 0.0, ax[a][2])); up = (0.0, 1.0, 0.0)
        top = max(c[1] + h[k], low + THIN); n = [None] * 3; n[k], n[a], n[b] = up, u, cross(u, up); z = list(h); z[k] = (top - low) / 2
        B = []
        for j, x in enumerate(boxes):
            if j == i: x = tidy(((c[0], (top + low) / 2, c[2]), n, z))
            elif under(x) < low + 0.0005: x = (add(x[0], (0.0, low + 0.0005 - under(x), 0.0)), x[1], x[2])
            B.append(x)
        e = max(max(min(outside(x, p) for x in B) for p, _ in S), max(C.far(p) for p, _ in skin(B) if not dark(p)))
        t = rest(corners(B), middle(S))[1]
        if e <= tol and t < 1.0 and (best is None or e < best[0]): best = (e, B)
    return best and best[1]
def middle(S): return tuple(sum(p[k] for p, _ in S) / len(S) for k in (0, 2))

def rolls(boxes, S, axis):
    """(bump, proud) in metres of a barrel that rolls round its axis ("x", "y", "z"): bump = how far its middle must rise to tip over the widest flat of the
    boxes' outline, proud = how far that outline stands out past the drawn one, the worst way round. A true round has 0 and 0"""
    k = "xyz".index(axis); e, f = (k + 1) % 3, (k + 2) % 3
    lo, hi = ([g(p[a] for p, _ in S) for a in (e, f)] for g in (min, max)); m = [(a + b) / 2 for a, b in zip(lo, hi)]
    Q = hull([(p[e] - m[0], p[f] - m[1]) for p in corners(boxes)]); D = hull([(p[e] - m[0], p[f] - m[1]) for p, _ in S]); bump = proud = 0.0
    for a, b in zip(Q, Q[1:] + Q[:1]):
        d = abs(a[0] * b[1] - a[1] * b[0]) / max(1e-9, math.dist(a, b)); bump = max(bump, max(math.hypot(*a), math.hypot(*b)) - d)
    for t in range(360):
        c, s = math.cos(math.radians(t)), math.sin(math.radians(t)); far = lambda H: max(x * c + y * s for x, y in H); proud = max(proud, far(Q) - far(D))
    return bump, proud

def closed(V, T):
    """f(point) = it lies in a hollow that nothing from outside reaches: a box's face in there is never touched"""
    used = {i for t in T for i in t}
    lo, hi = ([f(V[i][a] for i in used) for a in range(3)] for f in (min, max))
    cell = max(0.006, min(0.015, max(h - l for l, h in zip(lo, hi)) / 90))
    n = [int((h - l) / cell) + 4 for l, h in zip(lo, hi)]; o = [(l + h - k * cell) / 2 for l, h, k in zip(lo, hi, n)]
    at = lambda p: [int((p[a] - o[a]) / cell) for a in range(3)]
    sx, sy = n[0], n[0] * n[1]; G = bytearray(sy * n[2])
    for p, _ in sample(V, T, cell / 2): x, y, z = at(p); G[x + sx * y + sy * z] = 2
    G[0] = 1; q = [0]
    while q:
        i = q.pop(); x, y, z = i % sx, i // sx % n[1], i // sy
        for j, ok in ((i - 1, x), (i + 1, x < n[0] - 1), (i - sx, y), (i + sx, y < n[1] - 1), (i - sy, z), (i + sy, z < n[2] - 1)):
            if ok and not G[j]: G[j] = 1; q.append(j)
    def f(p):
        x, y, z = at(p)
        return 0 <= x < n[0] and 0 <= y < n[1] and 0 <= z < n[2] and not G[x + sx * y + sy * z]
    return f

def one(arg):
    """(mesh, [(what, box)], worst drawn out of them, worst box off the drawn, [(hole, ways)], opening) of one mesh: everything main() writes"""
    import shape_spec as SP
    m, parts, fit_ = arg
    V, T = MG.drawn_or_hull(parts)
    if m in SHAPES:
        got, holes, S = shapes(V, T, SHAPES[m])
        a, b = measure([x for _, x in got], S, holes)
        if max(a[0], b[0]) > FIT:
            got = [(w, x) for (w, _), x in zip(got, settle([x for _, x in got], S, holes))]
            a, b = measure([x for _, x in got], S, holes)
            holes = [(w, c, n_, min([r] + [gap(x, c, n_) for q, x in got if q == w]), h) for w, c, n_, r, h in holes]
        return m, got, a, b, [(h, free_way(V, T, h, holes)) for h in holes], None, (0.0, 0.0), None
    o = SP.SPEC.get(m, {}); v, t = asked(V, T, o)
    B = [x for _, x in fit_]; S = sample(v, t); C = Cloud(S); dark = closed(v, t)
    a = max(((min(outside(b, p) for b in B), p) for p, _ in S), key=lambda x: x[0])
    b = max(((C.far(p), p, k) for p, k in skin(B) if not dark(p)), key=lambda x: x[0])
    w = None
    if "open" in o: w = dict(o["open"], low=o["open"]["half"], round=False, edge=0.03)
    elif "body" in o: w = opening(V, T, o)
    if w: w["mouth"] = mouth(B, w); w["leaks"] = "body" in o and "seam" not in o and leaks(B, w)
    y, lean = rest(corners(B), middle(S))
    return m, [("", x) for x in B], a, b, [], w, (y - min(p[1] for p, _ in S), lean), rolls(B, S, o["rolls"]) if "rolls" in o else None

def twins(parts, meshes):
    """{mesh: the first one that is drawn with the very same points}"""
    first, out = {}, {}
    for m in meshes:
        V, T = MG.drawn_or_hull(parts[m])
        k = tuple(sorted({tuple(round(x, 3) for x in V[i]) for t in T for i in t}))
        out[m] = first.setdefault(k, m)
    return out

def main():
    import multiprocessing
    import shape_spec as SP
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    only = sys.argv[sys.argv.index("--only") + 1:] if "--only" in sys.argv else None       # to try a line: nothing is written
    have = fitted()
    names = [m for m in [*SHAPES, *SP.SPEC] if not only or m in only]
    lack = [m for m in names if m not in SHAPES and m not in have]
    if lack and not only: raise SystemExit("not fitted yet (fit_shapes.py): " + ", ".join(lack))
    names = [m for m in names if m not in lack]
    same = {k: v for k, v in SP.SAME.items() if v in names}
    parts = MG.read_parts(game, set(names) | set(same))
    tw = twins(parts, [x for k, v in same.items() for x in (v, k)])
    wrong = [k for k, v in same.items() if tw[k] != v]
    if wrong: raise SystemExit("not the same mesh as shape_spec.py says: " + ", ".join(wrong))
    with multiprocessing.Pool(max(1, (os.cpu_count() or 2) - 1)) as pool: res = {r[0]: r for r in pool.imap_unordered(one, [(m, parts[m], have.get(m)) for m in names])}
    f = lambda v: ("%.3f" % (v + 0.0)).replace("-0.000", "0.000") + "f"
    fq = lambda v: ("%.4f" % (v + 0.0)).replace("-0.0000", "0.0000") + "f"
    rows, rings, opens, sums, bad = [], [], [], [], []
    for m in names:
        _, got, a, b, holes, w, foot, roll = res[m]
        if roll:
            if only or "-v" in sys.argv: print("%-30s rolls round %s: a bump of %.0f mm, %.0f mm proud of the round" % (m, SP.SPEC[m]["rolls"], 1000 * roll[0], 1000 * roll[1]))
            if roll[1] > SP.SPEC[m].get("proud", FIT): bad.append(m); print("%-30s does not roll: a flat stands %.0f mm out past the round" % (m, 1000 * roll[1]))
        if (abs(foot[0]) > 0.010 or foot[1] > 1.5) and "lies" not in SP.SPEC.get(m, {}): bad.append(m); print("%-30s does not stand: %.0f mm off the floor, %.1f degrees" % (m, 1000 * foot[0], foot[1]))
        if "-v" in sys.argv or max(a[0], b[0]) > FIT:
            print("%-30s %2d boxes | drawn out of them %.1f mm at (%.3f %.3f %.3f) | their surface off the drawn %.1f mm at (%.3f %.3f %.3f), box %d" % ((m, len(got), 1000 * a[0]) + a[1] + (1000 * b[0],) + b[1] + (b[2],)))
        if max(a[0], b[0]) > SP.SPEC.get(m, {}).get("tol", FIT): bad.append(m)
        if w and w["mouth"] < 0.8 * min(w["half"]): bad.append(m); print("%-30s its opening is %.3f wide, %.3f between the boxes" % (m, 2 * min(w["half"]), 2 * w["mouth"]))
        if len(got) > CODE: bad.append(m); print("%-30s has %d boxes, the mod takes %d" % (m, len(got), CODE))
        if w and w["leaks"]: bad.append(m); print("%-30s a ball 3 cm wide falls through a seam" % m)
        for n in [m] + [k for k, v in same.items() if v == m]:
            sums.append((n, len(got), a[0], b[0]))
            rows += [(n, what, c, quat(ax), h, grip(h)) for what, (c, ax, h) in got]
            rings += [(n, h, ways) for h, ways in holes]
            if w: opens.append((2 * w["mouth"], n, False, w["round"], (w["at"][0], w["rim"], w["at"][1]), (0.0, 1.0, 0.0), w["half"], w["low"], w["rim"] - w["floor"]))
            opens += [(2 * h[3], n, True, True, h[1], h[2], (h[3], h[3]), (h[3], h[3]), 2 * h[4]) for h, _ in holes]
    if only: return 0
    if bad: raise SystemExit("NOT WRITTEN, more than %.0f mm off or shut, or with a seam: %s" % (1000 * FIT, ", ".join(bad)))
    v3 = lambda v, g=f: "{ %s }" % ", ".join(g(x) for x in v)
    o = ["// GENERATED by tools/propphys/gen_shapes.py - do not edit. Solid shapes that fit what is drawn, for props with legs, gaps, a hole or a hollow.",
         "//",
         "// The mesh's own frame, metres: a placed copy scales it. Boxes only, as propopen.cpp puts them on a body. They overlap where parts meet.",
         "// c = the box's middle, q = its turn (x, y, z, w; hold::Q), half = its half sizes.",
         "// gripM = the part is a bar a hand closes round, this thick; it runs along the box's longest side. The palm faces the bar's axis, the fingers go",
         "//   round it, anywhere along it. 0 = a hand lies flat on it or takes its edge (grab_zones.inc).",
         "// Checked both ways, at most %.0f mm: what is drawn and lies out of the boxes / the boxes' outer surface and what is drawn:" % (1000 * FIT)]
    o += ["//   %-30s %2d boxes, %2.0f / %2.0f mm" % (m, n, math.ceil(1000 * a), math.ceil(1000 * b)) for m, n, a, b in sums]
    for why in sorted({d["why"] for d in SP.SPEC.values() if d.get("skip")}): o += ["// Left out: %s: %s." % (why, ", ".join(m for m, d in SP.SPEC.items() if d.get("skip") and d["why"] == why))]
    o += ["// Wider than %.0f mm: %s, at most %.0f mm: %s." % (1000 * FIT, m, 1000 * d["tol"], d["loose"]) for m, d in SP.SPEC.items() if "tol" in d]
    o += ["// Rolls: %s. How far the middle rises over its widest flat, and how far its outline stands out past the drawn round, mm." % ", ".join("%s %.0f / %.0f" % (m, 1000 * res[m][7][0], 1000 * res[m][7][1]) for m in names if res[m][7])]
    o += ["// A thing 3 cm thick can slip out between the boxes of %s: %s. Of no other container: each was tried with a ball that wide." % (m, d["seam"]) for m, d in SP.SPEC.items() if "seam" in d]
    o += ["constexpr int kShapeMostBoxes = %d;       // of one mesh" % max(n for _, n, _, _ in sums),
          "struct ShapeBox { const char* mesh; float c[3], q[4], half[3], gripM; const char* what; };", "const ShapeBox kShapeBoxes[] = {"]
    o += ['    { "%s", %s, %s, %s, %s, "%s" },' % (m, v3(c), v3(q, fq), v3(h), f(g), w) for m, w, c, q, h, g in rows]
    o += ["};", "",
          "// HOLES a head can go through (K4). c = the middle of the hole, axis = the way it faces: BOTH ways, it goes through. radius = the widest round thing",
          "//   that passes. halfM = half the ring's thickness along the axis. freeM = how far in from the hole's middle until something drawn stops it, along",
          "//   the axis and against it; 9 = nothing does. The open containers' openings are in container_props.inc.",
          "struct ShapeRing { const char* mesh; float c[3], axis[3], radius, halfM, freeM[2]; };", "const ShapeRing kShapeRings[] = {"]
    o += ['    { "%s", %s, %s, %s, %s, %s },' % (m, v3(h[1]), v3(h[2], fq), f(h[3]), f(h[4]), v3(w)) for m, h, w in rings]
    o += ["};", "",
          "// EVERY OPENING, THE NARROWEST FIRST (N3: what goes over a head or into what). Metres, the mesh's frame.",
          "//   passM = the widest round thing that goes in BETWEEN THE BOXES above; the drawn opening is wider: half = its half widths (x, z), at the narrowest of",
          "//   its edge. low = the inside half widths at the bottom: it tapers, or is wider than its mouth. depthM = from the rim to the inside floor, or the ring's",
          "//   whole thickness. through = a ring, open on both sides. c = the middle of the opening (rim height; a ring: its middle), axis = the way out of it.",
          "struct ShapeOpening { const char* mesh; float passM, depthM; bool through, round; float c[3], axis[3], half[2], low[2]; };", "const ShapeOpening kShapeOpenings[] = {"]
    v2 = lambda v: "{ %s }" % ", ".join(f(x) for x in v)
    o += ['    { "%s", %s, %s, %s, %s, %s, %s, %s, %s },' % (m, f(p), f(d), str(th).lower(), str(rd).lower(), v3(c), v3(ax, fq), v2(h), v2(l)) for p, m, th, rd, c, ax, h, l, d in sorted(opens, key=lambda x: (round(x[0], 3), x[1], x[4]))]
    txt = "\n".join(o + ["};", ""])
    print("%d props, %d boxes (at most %d), %d holes, %d openings; the worst fit is %.1f mm" % (len(sums), len(rows), max(n for _, n, _, _ in sums), len(rings), len(opens), 1000 * max(max(a, b) for _, _, a, b in sums)))
    if "--check" in sys.argv:
        ok = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("shape_props.inc is %s" % ("up to date" if ok else "*** OUT OF DATE ***"))
        return 0 if ok else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote " + OUT)
    return 0

if __name__ == "__main__": sys.exit(main())
