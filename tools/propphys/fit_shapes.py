#!/usr/bin/env python3
# fit_shapes.py - PROPS i4 (2026-12-16): fits boxes to the meshes named and keeps them in shapefit.tsv. Run by hand, only when a prop is new or its line
# in shape_spec.py has changed; gen_shapes.py then checks them against the mesh with code of its own and writes shape_props.inc.
#
#   python tools/propphys/fit_shapes.py [--game "<Dying Light folder>"] mesh ...      or --missing: all that shape_spec.py names and the table lacks
#   --level = only cut the feet of all boxes in the table to the drawn ones
#   --again = only tighten the boxes that the table has (after a change of how shapefit.cpp weighs things)
#   --fewer [mesh ...] = P9: the same props in fewer boxes. Taken only when the worst distance, by gen_shapes.py's own check, stays within SLACK of what it is
#             and inside the prop's stated limit, it stands as before, its opening stays, and no open space is filled in (filled()). Prints before and after
# Builds shapefit.cpp with the Visual Studio build tools, in a temporary folder. Three ways to begin, the best result is kept:
#   grown boxes; lines like gen_shapes.py's SHAPES; walls and a floor (an open container, with the numbers of shape_spec.py's line); one box for each drawn part.
import itertools, math, multiprocessing, os, subprocess, struct, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gen_container as GC           # noqa: E402
import gen_shapes as H               # noqa: E402
import mesh_geom as MG               # noqa: E402
import shape_spec as SP              # noqa: E402

MOST = 12
SLACK = 0.002
VCVARS = r"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

def build(d):
    bat = os.path.join(d, "b.bat")
    open(bat, "w").write('@call "%s" >nul 2>nul\ncd /d "%s"\ncl /nologo /O2 /fp:fast /std:c++17 /EHsc /W4 "%s" /Fe:shapefit.exe\n' % (os.environ.get("VCVARS64", VCVARS), d, os.path.join(HERE, "shapefit.cpp")))
    r = subprocess.run(["cmd", "/c", bat], capture_output=True, text=True)
    if not os.path.isfile(os.path.join(d, "shapefit.exe")): raise SystemExit("shapefit.cpp did not build:\n" + r.stdout + r.stderr)

def run(d, name, start=None, most=MOST, keep=None, tol=None):
    """(boxes, worst mm) of one run"""
    a = [os.path.join(d, "shapefit.exe"), os.path.join(d, name + ".bin"), str(most)]
    if start is not None:
        f = os.path.join(d, name + ".start"); a.append(f)
        open(f, "w").write("".join(" ".join("%.6f" % x for x in (*c, *ax[0], *ax[1], *ax[2], *h)) + "\n" for c, ax, h in start))
    elif keep or tol: a.append("-")
    if keep or tol: a.append(keep or "-")
    if tol: a.append("%.4f" % (tol - 0.0015))
    try: L = subprocess.run(a, capture_output=True, text=True, timeout=1500).stdout.split("\n")
    except subprocess.TimeoutExpired: return [], 9.0
    h = L[0].split(); out = []
    for l in L[1:]:
        v = [float(x) for x in l.split()]
        if len(v) == 15: out.append((tuple(v[:3]), [tuple(v[3:6]), tuple(v[6:9]), tuple(v[9:12])], v[12:]))
    return out, max(float(h[2]), float(h[3])) if out else 9.0

def walls(V, T, o):
    """the starts of an open container: [boxes]"""
    solid = MG.pieces(V, T); v, t = [], []
    for k in o.get("body", [0]):
        t += [tuple(i + len(v) for i in x) for x in solid[k][1]]; v += solid[k][0]
    S = [(p, w) for p, w in H.sample(v, t) if all(lo <= p["xyz".index(x)] <= hi for x, (lo, hi) in o.get("clip", {}).items())]
    q = GC.pool(v, t)
    at, rim, floor, square = (o.get(k, q[k] if k in q else None) for k in ("at", "rim", "floor", "square"))
    if square is None: square = q["full"] > 0.94
    bot, top = min(p[1] for p, _ in S), o.get("top", rim)
    wall = o["wall"] if "wall" in o else min(0.04, max(0.0, GC.walls(v, t, at, rim - 0.15 * (rim - floor), not square)[1]))
    ext = [max(abs(p[a] - c) for p, _ in S) for a, c in ((0, at[0]), (2, at[1]))]; oval = ext[0] / ext[1]
    if square or abs(oval - 1) < 0.05: oval = 1.0
    extra = [H.tidy(b) for ks in o.get("arch", []) for b in arch(*solid[ks])] + [H.tidy(H.tight(H.sample(*solid[k]))) for k in o.get("box", [])]
    out = []
    for n in ([4] if square else o.get("n", (8, 10, 12))):
        _, _, side = H.sides(S, dict(at=at, n=n, oval=oval))
        Y = [bot + (top - bot) * k / 24 for k in range(25)]; Y[0] += 0.001; Y[-1] -= 0.001
        prof = [sum(side(i, y) for i in range(n)) / n for y in Y]
        for first in {0, min(range(25), key=lambda k: abs(Y[k] - floor)) if floor - bot > 0.03 else 0}:
            for segs in (1, 2, 3, 4):
                best = None
                for mids in itertools.combinations(range(first + 1, 24), segs - 1):
                    ks = [first, *mids, 24]
                    e = max(abs(prof[j] - (prof[a] + (prof[b] - prof[a]) * (j - a) / (b - a))) for a, b in zip(ks, ks[1:]) for j in range(a, b + 1))
                    if best is None or e < best[0]: best = (e, ks)
                if best is None or best[0] > 0.04: continue
                fk = 1 if square else max(1, min(6, math.ceil(math.pi / (2 * math.acos(max(0.0, 1 - 0.032 / max(ext))))))) if oval == 1 else 4
                low = bot if first or floor - bot < 0.02 else floor - 0.02
                b = dict(at=at, n=n, oval=oval, ys=tuple(Y[j] for j in best[1]), wall=wall, pull=1.0 if square else 0.97, floor=(fk, min(low, floor - 0.014), floor))
                if first and floor - bot > 0.08:               # closed below its floor: plates, in as many steps as it tapers
                    m = max(1, min(5, math.ceil((max(prof[:first + 1]) - min(prof[:first + 1])) / 0.035)))
                    b["floor"] = None; b["solid"] = [(fk, bot + (floor - bot) * k / m, bot + (floor - bot) * (k + 1) / m) for k in range(m)]
                B = [H.tidy(x) for x in H.pot(S, b)]
                if all(min(h) > 0 for _, _, h in B): out.append(B + extra)
                if best[0] < 0.006: break
    return out

def arch(v, t):
    """a handle: its two legs and its back, one box each"""
    S = H.sample(v, t); u = H.principal(S)[0]; m = [H.dot(p, u) for p, _ in S]; a, b = min(m), max(m); w = 0.28 * (b - a)
    return [H.tight(s) for s in ([x for x, d in zip(S, m) if d < a + w], [x for x, d in zip(S, m) if a + w <= d <= b - w], [x for x, d in zip(S, m) if d > b - w]) if s]

def level(g, v, t, o):
    S = H.sample(v, t); return g[0], H.stand([H.tidy(b) for b in g[1]], S, H.closed(v, t), o.get("limit", 0.0195)), g[2]

def job(a):
    """plus = lines (as gen_shapes.py's SHAPES) whose parts are done by them alone: wheels, so that the rest is fitted freely"""
    d, m, (V, T), o = a; o = dict(o); plus, extra = o.pop("plus", None), o.pop("extra", None)
    if extra and not o.get("again"):
        W = [H.tidy((c, ax, [max(x, H.THIN / 2) for x in h])) for c, ax, h in (x for _, x in H.shapes(V, T, extra)[0])]; r = job((d, m, (V, T), o))
        return r[0], (r[1][0], r[1][1] + W, r[1][2]) if r[1] else None, r[2]
    if plus and not o.get("again"):
        done = {k for l in plus for k in l[2]}; W = [x for _, x in H.shapes(V, T, plus)[0]]
        r = job((d, m, (V, T), dict(o, skip=sorted({*o.get("skip", []), *done, *o.get("hidden", [])}), most=o.get("most", MOST) - len(W))))
        return r[0], (r[1][0], r[1][1] + W, r[1][2]) if r[1] else None, r[2]
    solid = MG.pieces(V, T); n = m.replace("#", "_"); skip = set(o.get("skip", []))
    v, t = H.asked(V, T, o)
    open(os.path.join(d, n + ".bin"), "wb").write(struct.pack("<2I", len(v), len(t)) + b"".join(struct.pack("<3f", *x) for x in v) + b"".join(struct.pack("<3I", *x) for x in t))
    parts, most = [p for k, p in enumerate(solid) if k not in skip], o.get("most", MOST)
    ok = o.get("tol", 0.02) - 0.0006; o = dict(o); o["limit"] = ok; o["tol"] = o.get("fine", 0.015 if o.get("lines") and "body" not in o else o.get("tol"))     # a start written by hand is pulled in closer than its limit
    shut, keep = lambda g: 0, None
    if "body" in o:                  # a thing that small can be solid and still be near what is drawn: its opening must stay open
        w = H.opening(V, T, o)
        keep = ",".join("%.4f" % x for x in (*w["at"], 0.88 * w["half"][0], 0.88 * w["half"][1], w["rim"] - w["edge"], w["rim"] + 0.05, w["round"]))
        memo = {}                    # the same for a seam that lets a 3 cm ball through
        shut = lambda g: memo.setdefault(id(g[1]), max(0.0, 0.85 - H.mouth(g[1], w) / min(w["half"])) * 1000 + (60 if "seam" not in o and H.leaks(g[1], w) else 0))
    # the fewest boxes that fit; a millimetre counts a little, and grown walls can leave slits: two boxes dearer than built ones
    score = lambda g: (g[2] > ok) * (100 + 1e4 * g[2]) + shut(g) + len(g[1]) + 5 * max(0, len(g[1]) - most) + 300 * max(0.0, g[2] - 0.6 * ok) + (2 if g[0] == "grown" and "body" in o else 0)
    if o.get("again"):
        g = ("again",) + run(d, n, o["again"], min(len(o["again"]), max(most, 12) if len(o["again"]) > H.CODE else 99), keep, o.get("tol"))
        return m, level(g, v, t, o) if g[1] and shut(g) < 60 else None, ["%d/%.1f%s" % (len(g[1]), 1000 * g[2], "/shut" if shut(g) else "")]
    got, good = [], lambda: any(g[1] and score(g) <= most + 4 for g in got)
    if "body" in o and not o.get("lines"):
        for s in sorted(walls(V, T, o), key=len):
            if len(s) > 45 or good(): break
            got.append(("walls",) + run(d, n, s, most, keep, o.get("tol")))
    if o.get("lines"):
        L, s = [x for _, x in H.shapes(V, T, o["lines"])[0]], H.sample(v, t)
        a, b = H.measure(L, s); dark, C = H.closed(v, t), H.Cloud(s)
        L = [(c, ax, [max(x, H.THIN / 2) for x in h]) for c, ax, h in map(H.tidy, L)]
        if o.get("raw"): return m, ("lines", L, 0.0), ["as written"]
        got.append(("start", L, max(a[0], max(C.far(p) for p, _ in H.skin(L) if not dark(p)))))
    if o.get("lines"): got.append(("lines",) + run(d, n, [x for _, x in H.shapes(V, T, o["lines"])[0]], most, keep, o.get("tol")))
    if not good() and o.get("parts", 2 <= len(parts) <= 60): got.append(("parts",) + run(d, n, [H.tidy(H.tight(H.sample(*p, 0.02))) for p in parts], most, keep, o.get("tol")))
    if not good() and o.get("grown", True): got.append(("grown",) + run(d, n, None, most, keep, o.get("tol")))
    got = [g for g in got if g[1]]
    if not got: return m, None, []
    g = min(got, key=score)
    return m, level(g, v, t, o), ["%s %d/%.1f%s" % (w, len(b), 1000 * e, "/shut" if shut((w, b, e)) else "") for w, b, e in got]

def filled(new, old, S, dark, step=0.012):
    """how far from anything drawn the new boxes fill open air that the old ones left open (m; 0.12 = that or more)"""
    C, worst = H.Cloud(S), 0.0
    for b in new:
        n = [max(1, math.ceil(2 * x / step)) for x in b[2]]
        for k in itertools.product(*(range(i + 1) for i in n)):
            p = b[0]
            for a in range(3): p = H.add(p, b[1][a], b[2][a] * (2 * k[a] / n[a] - 1))
            if dark(p) or any(H.outside(x, p) <= 0.002 for x in old): continue
            worst = max(worst, C.far(p))
    return worst

def fewer(a):
    d, m, parts, o, old = a; V, T = MG.drawn_or_hull(parts); fit = lambda B: H.one((m, parts, [("", b) for b in B]))
    r = fit(old); was = max(r[2][0], r[3][0]); lim = min(was + SLACK, o.get("tol", H.FIT)); n = m.replace("#", "_")
    if lim > 0.0445: return m, len(old), was, None, "wider than shapefit.cpp looks"
    v, t = H.asked(V, T, o); S = H.sample(v, t); dark = H.closed(v, t); keep = None
    open(os.path.join(d, n + ".bin"), "wb").write(struct.pack("<2I", len(v), len(t)) + b"".join(struct.pack("<3f", *x) for x in v) + b"".join(struct.pack("<3I", *x) for x in t))
    if "body" in o:
        w = r[5]; keep = ",".join("%.4f" % x for x in (*w["at"], 0.88 * w["half"][0], 0.88 * w["half"][1], w["rim"] - w["edge"], w["rim"] + 0.05, w["round"]))
    B = run(d, n, old, 1, keep, lim + 0.0006)[0]             # grown ones were tried too: never fewer (P9)
    if not B or len(B) >= len(old): return m, len(old), was, None, "no box can go"
    B = level(("pruned", B, 0.0), v, t, dict(o, limit=lim))[1]; q = fit(B); now = max(q[2][0], q[3][0]); w, foot = q[5], q[6]
    if now > lim: why = "%d boxes: %.1f mm" % (len(B), 1000 * now)
    elif "lies" not in o and (abs(foot[0]) > 0.010 or foot[1] > 1.5): why = "%d boxes: does not stand" % len(B)
    elif w and (w["mouth"] < r[5]["mouth"] - 0.001 or w["leaks"] and not r[5]["leaks"]): why = "%d boxes: its opening" % len(B)
    else:
        f = filled(B, old, S, dark)
        if f <= max(lim, H.FIT): return m, len(old), was, (B, now), "ok"
        why = "%d boxes: fills open space, %.0f mm off" % (len(B), 1000 * f)
    return m, len(old), was, None, why

def lower(a):
    m, (V, T), o, B = a; v, t = H.asked(V, T, o)
    S, dark, tol = H.sample(v, t), H.closed(v, t), o.get("tol", 0.02) - 0.0005
    B = H.stand(B, S, dark, tol); y, lean = H.rest(H.corners(B), H.middle(S))
    if "lies" not in o and (lean > 1.0 or abs(y - min(p[1] for p, _ in S)) > 0.005): B = H.flat(B, S, dark, tol) or B
    return m, B

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    have = H.fitted()
    want = [m for m in SP.SPEC if m not in have] if "--missing" in sys.argv else [a for a in sys.argv[1:] if not a.startswith("--") and a != game]
    if "--fewer" in sys.argv and not want: want = [m for m in SP.SPEC if m in have and len(have[m]) >= 8 and not SP.SPEC[m].get("raw")]
    parts = MG.read_parts(game, set(want))
    if "--level" in sys.argv:
        parts = MG.read_parts(game, set(have))
        with multiprocessing.Pool(max(1, (os.cpu_count() or 2) - 1)) as pool:
            for m, B in pool.imap_unordered(lower, [(m, MG.drawn_or_hull(parts[m])[:2], SP.SPEC[m], [b for _, b in have[m]]) for m in have]): have[m] = [(w, b) for (w, _), b in zip(have[m], B)]
        H.save_fitted(have)
        return 0
    with tempfile.TemporaryDirectory() as d:
        build(d)
        if "--fewer" in sys.argv:
            J = [(d, m, parts[m], SP.SPEC[m], [b for _, b in have[m]]) for m in want]; n = [0, 0, 0]
            with multiprocessing.Pool(max(1, (os.cpu_count() or 2) - 1)) as pool:
                for m, k, was, g, why in pool.imap_unordered(fewer, J):
                    print("%-30s %2d boxes %4.1f mm -> %s   (%s)" % (m, k, 1000 * was, "%2d boxes %4.1f mm" % (len(g[0]), 1000 * g[1]) if g else "stays", why), flush=True)
                    if g: have[m] = [(have[m][0][0], H.tidy(b)) for b in g[0]]; H.save_fitted(have); n = [n[0] + 1, n[1] + k, n[2] + len(g[0])]
            print("%d of %d props in fewer boxes: %d before, %d after" % (n[0], len(J), n[1], n[2]))
            return 0
        J = [(d, m, MG.drawn_or_hull(parts[m]), dict(SP.SPEC.get(m, {}), again=[x for _, x in have[m]] if "--again" in sys.argv else None)) for m in want]
        with multiprocessing.Pool(max(1, (os.cpu_count() or 2) - 1)) as pool:
            for m, g, all_ in pool.imap_unordered(job, J):
                if not g: print("%-30s NOTHING   (%s)" % (m, "; ".join(all_)), flush=True); continue
                print("%-30s %-5s %2d boxes %.1f mm%s   (%s)" % (m, g[0], len(g[1]), 1000 * g[2], "" if g[2] <= SP.SPEC.get(m, {}).get("tol", 0.02) - 0.0006 else "  *** TOO FAR", "; ".join(all_)), flush=True)
                if g[0] == "again" and g[2] > SP.SPEC.get(m, {}).get("tol", 0.02) - 0.0006: continue     # what the table has stays
                have[m] = [(("%s" % (have[m][0][0] if g[0] == "again" else g[0])), H.tidy(b)) for b in g[1]]
                H.save_fitted(have)          # after each, so that a stopped run keeps what it has
    return 0

if __name__ == "__main__": sys.exit(main())
