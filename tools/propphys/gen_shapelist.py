#!/usr/bin/env python3
# gen_shapelist.py - P1 (PROPS, 2026-12-16): every prop a player can move, and how far the game's one plain shape is from what is drawn.
#
#   python tools/propphys/gen_shapelist.py [--game "<Dying Light folder>"] [--check]
# Reads the game, the world list (tools/worldlist/things.tsv: OURS, and PROP when it is placed) and the two shape tables. Output: shapelist.tsv beside this
# file, the most placed first. Takes a minute or two on many cores.
#
#   plain    what the game makes of it when it is loose: its preset's cylinder or ball, else ONE box (test 45), as big as the mesh
#   gap_mm   the worst distance from that shape's surface to the nearest drawn point; air = the share of the shape that is open to the outside
#   open_l   litres that stay in it when water is poured on it from above; hole_mm = the widest round thing that goes right through it along x, y or z
#   shape    plain = the plain shape stays (GAP or less, nothing open); done = it has rows; todo = it needs them; own = the game builds it from two or
#            more helper boxes of its own (FROM_MESH_HELPERS): propopen.cpp only replaces a single solid, so rows would never go on its body
#   same_as  the mesh further up with the very same drawn points: it gets the same shape
import math, multiprocessing, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
sys.dont_write_bytecode = True
import gen_container as GC           # noqa: E402
import gen_propphys as P             # noqa: E402
import gen_shapes as H               # noqa: E402
import shape_spec as SP               # noqa: E402
import mesh_geom as MG               # noqa: E402
import worldlist as W                # noqa: E402

OUT = os.path.join(HERE, "shapelist.tsv")
GAP = 30                             # mm
HOLE = 0.05                          # m: a narrower hole counts for nothing here (a hand is 8 cm wide)
COLS = ["mesh", "placed", "whose", "what", "kg", "size", "plain", "gap_mm", "air", "open_l", "hole_mm", "hole_axis", "shape", "boxes", "same_as", "note"]

def far2(G, n):
    """squared distance (in cells) of every cell to the nearest set one: Felzenszwalb's lower envelopes, axis by axis"""
    BIG = 10 ** 9
    D = [0 if x else BIG for x in G]
    step = (1, n[0], n[0] * n[1])
    for a in range(3):
        m, s = n[a], step[a]
        others = [o for o in range(3) if o != a]
        for i in range(n[others[0]]):
            for j in range(n[others[1]]):
                o = i * step[others[0]] + j * step[others[1]]
                f = D[o:o + m * s:s]
                if min(f) >= BIG or not any(f): continue
                v, z = [], []
                for q, y in enumerate(f):
                    if y >= BIG: continue
                    while v:
                        x = ((y + q * q) - (f[v[-1]] + v[-1] ** 2)) / (2 * (q - v[-1]))
                        if x > z[-1]: break
                        v.pop(); z.pop()
                    z.append(x if v else -1e18); v.append(q)
                k, out = 0, []
                for q in range(m):
                    while k + 1 < len(v) and z[k + 1] < q: k += 1
                    out.append((q - v[k]) ** 2 + f[v[k]])
                D[o:o + m * s:s] = out
    return D

def disc(cells, w, h):
    """the widest round hole (radius in cells) in a w x h field, 1 = filled, that the filled part encloses; 0 = none"""
    out, q = [c for c in cells], [i for i in range(w * h) if (i % w in (0, w - 1) or i // w in (0, h - 1)) and not cells[i]]
    for i in q: out[i] = 1
    while q:
        i = q.pop()
        for j, ok in ((i - 1, i % w), (i + 1, i % w < w - 1), (i - w, i >= w), (i + w, i < w * (h - 1))):
            if ok and not out[j]: out[j] = 1; q.append(j)
    if all(out): return 0.0
    D = far2(cells, (w, h, 1))
    return math.sqrt(max(d for d, o in zip(D, out) if not o)) - 0.5

def plain_skin(kind, c, h, step):
    """points on the plain shape's surface"""
    if kind == "box":
        for a in range(3):
            i, j = [k for k in range(3) if k != a]
            ni, nj = max(1, math.ceil(2 * h[i] / step)), max(1, math.ceil(2 * h[j] / step))
            for s in (-1, 1):
                for x in range(ni + 1):
                    for y in range(nj + 1):
                        p = [0.0] * 3
                        p[a], p[i], p[j] = c[a] + s * h[a], c[i] + h[i] * (2 * x / ni - 1), c[j] + h[j] * (2 * y / nj - 1)
                        yield tuple(p)
        return
    r, n = max(h[0], h[2]) if kind == "cylinder" else max(h), 48
    if kind == "ball":
        for k in range(25):
            a = math.pi * k / 24
            for t in range(n): yield (c[0] + r * math.sin(a) * math.cos(2 * math.pi * t / n), c[1] + r * math.cos(a), c[2] + r * math.sin(a) * math.sin(2 * math.pi * t / n))
        return
    ny = max(1, math.ceil(2 * h[1] / step)); nr = max(1, math.ceil(r / step))
    for t in range(n):
        x, z = math.cos(2 * math.pi * t / n), math.sin(2 * math.pi * t / n)
        for y in range(ny + 1): yield (c[0] + r * x, c[1] + h[1] * (2 * y / ny - 1), c[2] + r * z)
        for k in range(nr):
            for s in (-1, 1): yield (c[0] + r * x * k / nr, c[1] + s * h[1], c[2] + r * z * k / nr)

def look(arg):
    """(mesh, its numbers, a fingerprint of its drawn points)"""
    m, parts, kind = arg
    note = ""
    try: V, T = MG.drawn(parts)[:2]
    except Exception:                # a skinned mesh, or a form this reader does not know: the fine collision shape is the drawn one, welded
        try: V, T = MG.collision(parts[0x10])[0]; note = "measured on its collision shape"
        except Exception as e: return m, dict(note="not read: %s" % e), None
    used = {i for t in T for i in t}
    lo, hi = ([f(V[i][a] for i in used) for a in range(3)] for f in (min, max))
    c, h = tuple((a + b) / 2 for a, b in zip(lo, hi)), [max(0.001, (b - a) / 2) for a, b in zip(lo, hi)]
    cell = max(0.005, max(h) / 32)
    S = [p for p, _ in H.sample(V, T, cell / 2)]
    n = [int(2 * x / cell) + 4 for x in h]
    o = [c[a] - n[a] * cell / 2 for a in range(3)]
    G = bytearray(n[0] * n[1] * n[2])
    at = lambda p: int((p[0] - o[0]) / cell) + n[0] * (int((p[1] - o[1]) / cell) + n[1] * int((p[2] - o[2]) / cell))
    for p in S: G[at(p)] = 1
    air, q = bytearray(len(G)), [0]; air[0] = 1
    sx, sy = n[0], n[0] * n[1]
    while q:                         # what the outside air reaches
        i = q.pop(); x, y, z = i % sx, i // sx % n[1], i // sy
        for j, ok in ((i - 1, x), (i + 1, x < n[0] - 1), (i - sx, y), (i + sx, y < n[1] - 1), (i - sy, z), (i + sy, z < n[2] - 1)):
            if ok and not air[j] and not G[j]: air[j] = 1; q.append(j)
    r = max(h[0], h[2]) if kind == "cylinder" else max(h)
    def inside(p):
        d = [p[a] - c[a] for a in range(3)]
        if kind == "box": return all(abs(d[a]) <= h[a] for a in range(3))
        if kind == "cylinder": return abs(d[1]) <= h[1] and d[0] ** 2 + d[2] ** 2 <= r * r
        return sum(x * x for x in d) <= r * r
    tot = open_ = 0
    for z in range(n[2]):
        for y in range(n[1]):
            for x in range(n[0]):
                if inside((o[0] + (x + .5) * cell, o[1] + (y + .5) * cell, o[2] + (z + .5) * cell)): tot += 1; open_ += air[x + sx * y + sy * z]
    D = far2(G, n)
    lim = lambda p: tuple(min(max(p[a], o[a] + cell / 2), o[a] + (n[a] - .5) * cell) for a in range(3))
    L = sorted(((D[at(lim(p))], p) for p in plain_skin(kind, c, h, cell)), reverse=True)
    top, best = math.sqrt(L[0][0]), 0.0
    for d, p in [x for x in L if math.sqrt(x[0]) >= top - 2][::max(1, len(L) // 40)] + L[:20]:
        best = max(best, min(math.dist(p, s) for s in S))
    holes = []
    for a in range(3):
        i, j = [k for k in range(3) if k != a]; st = (1, sx, sy)
        F = [int(any(G[x * st[i] + y * st[j] + k * st[a]] for k in range(n[a]))) for y in range(n[j]) for x in range(n[i])]
        holes.append((2 * cell * disc(F, n[i], n[j]), "xyz"[a]))
    w, axis = max(holes)
    p = GC.pool(V, T)
    box = 8000 * h[0] * h[1] * h[2]
    lit = p["litres"] if p and p["litres"] > 0.02 * box and min(p["half"]) > 0.03 and p["depth"] > 0.03 else 0.0
    key = hash(tuple(sorted({tuple(round(x, 3) for x in V[i]) for i in used})))
    return m, dict(size=" x ".join("%.2f" % (2 * x) for x in h), gap_mm="%.0f" % (1000 * best), air="%.0f%%" % (100 * open_ / max(1, tot)), open_l="%.1f" % lit if lit else "",
                   hole_mm="%.0f" % (1000 * w) if w >= HOLE else "", hole_axis=axis if w >= HOLE else "", note=note), key

def usable():
    """{mesh: [placed, whose, what, kg, preset]} of what is loose or can be, the most placed first. A broken-off piece is placed nowhere: it is in when
    its whole is (test 11: one smashed crate left 22 of them, none was listed)"""
    out, T = {}, list(W.read("things")); whole = {r["mesh"] for r in T if int(r["placed"])}
    for r in T:
        if not (r["status"] == "OURS" or r["status"] == "PROP" and (int(r["placed"]) or "#" in r["mesh"] and r["mesh"].split("#")[0] in whole)): continue
        d = out.setdefault(r["mesh"], [0, set(), r["what"], r["kg"], r["preset"]])
        d[0] += int(r["placed"]); d[1].add({"OURS": "ours", "PROP": "game"}[r["status"]]); d[4] = d[4] or r["preset"]
    return dict(sorted(out.items(), key=lambda x: (-x[1][0], x[0])))

def chunk_types(scripts):
    """{(preset, "" or the piece's number): PhysicsVolumeType} of the presets that name one, for the whole and for each broken-off piece"""
    out = {}
    for path, (_, text) in scripts.items():
        if not path.endswith(".chs"): continue
        name, text = os.path.basename(path)[:-4].lower(), re.sub(r"//.*", "", text)
        for k, part in enumerate(re.split(r"\bChunk\s*\(", text)):
            at = re.match(r'\s*"#(\w+)"', part) if k else None
            t = re.findall(r"PhysicsVolumeType\((\w+)\)", part)
            if t and (at or not k): out[name, at[1] if at else ""] = t[-1]
    return out

def helpers(body):
    """how many helper boxes ("oh_...") a mesh carries"""
    try: return sum(b["name"].startswith("oh_") for b in MG.bones(body))
    except Exception: return 0

def table():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    use = usable()
    scripts = P.read_paks(game)[0]; vols = GC.volume_types(scripts)
    kind = lambda pre: {"CYLINDER": "cylinder", "SPHERE": "ball"}.get(vols.get(re.sub(r"\.chs$", "", pre.lower())), "box")
    parts = MG.read_parts(game, set(use)); types, roots = chunk_types(scripts), P.parse_chunk_roots(scripts)
    def own(m):
        whole, _, n = m.partition("#")
        return m in parts and types.get((roots.get(whole), n)) == "FROM_MESH_HELPERS" and helpers(parts[m][0x10]) > 1
    with multiprocessing.Pool(max(1, (os.cpu_count() or 2) - 2)) as pool:
        got = {m: (r, k) for m, r, k in pool.imap_unordered(look, [(m, parts[m], kind(u[4])) for m, u in use.items() if m in parts])}
    first, rows = {}, []
    for m, (placed, whose, what, kg, pre) in use.items():
        r, key = got.get(m, (dict(note="no pack has its mesh"), None))
        r = dict(r, mesh=m, placed=str(placed), whose="+".join(sorted(whose)), what=what, kg=kg, plain=kind(pre))
        if key is not None: r["same_as"] = first.setdefault(key, m); r["same_as"] = "" if r["same_as"] == m else r["same_as"]
        n = H.boxes_of(m)
        if m in SP.PLAIN or r.get("same_as") in SP.PLAIN: r["note"] = SP.PLAIN.get(m) or SP.PLAIN[r["same_as"]]; n = 0
        r["shape"] = "done" if n else "plain" if r.get("note") in SP.PLAIN.values() else "?" if "gap_mm" not in r else "plain" if int(r["gap_mm"]) <= GAP and not r["open_l"] and not r["hole_mm"] else "todo"
        if r["shape"] == "todo" and own(m): r["shape"], r["note"] = "own", "the game's own helper boxes"
        r["boxes"] = str(n or "")
        rows.append(r)
    return rows

def main():
    rows = table()
    txt = "# GENERATED by tools/propphys/gen_shapelist.py - do not edit. Every prop a player can move and how far its one plain shape is off; what the columns mean: there\n"
    txt += "\n".join("\t".join(r) for r in [COLS] + [[r.get(c, "") for c in COLS] for r in rows]) + "\n"
    n = {}
    for r in rows: n[r["shape"]] = n.get(r["shape"], 0) + 1
    print("%d meshes: %s" % (len(rows), ", ".join("%d %s" % (v, k) for k, v in sorted(n.items()))))
    if "--check" in sys.argv:
        same = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("shapelist.tsv is %s" % ("up to date" if same else "*** OUT OF DATE ***"))
        return 0 if same else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote " + OUT)
    return 0

if __name__ == "__main__": sys.exit(main())
