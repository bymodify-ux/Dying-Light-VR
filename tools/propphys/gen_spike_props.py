#!/usr/bin/env python3
# gen_spike_props.py - c2 (PROPS, 2026-12-15): the BARS of the rebar mesh (point, axis, thickness, length) and every placed rebar with the
# prop it stands through and its transform in that prop's frame. Beside gen_spike_spots.py, whose file keeps its format.
#
#   python tools/propphys/gen_spike_props.py [--game "<Dying Light folder>"] [--check]
# Reads the game only. Output: src/ovr2xr/spike_props.inc.
#
# THE BARS: pursuit_rebar_a's fine collision shape (mesh_geom.py) falls into 22 loose pieces: 11 bars (a 4-sided shaft open at the root, with a
# 4-sided point: 9 vertices, 12 triangles) and 11 flat decals, the holes they come out of. The four skins carry the same geometry: only the
# decal's material differs.
# THE OWNER: the movable prop whose box holds the most bar roots. Proof of the transform: the 11 holes of 243 rebars in an unscaled barrel_a lie
# 0.446 m from the barrel's axis on average, and its wall is at 0.444 m.
import collections, math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gamedata, meshfile, risk      # noqa: E402
import gen_propphys as G             # noqa: E402
import mesh_geom as MG               # noqa: E402
import propphys_data as D            # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "spike_props.inc"))
REBAR = "pursuit_rebar_a"
STEEL = 7850.0       # kg/m3
NEAR = 2.5           # m between the origins: the biggest barrel (scale 1.25) and rebar still fit
OWN = 5              # bar roots (of 11) the owner must hold: below that the boxes only overlap (one ladder hatch in slums, 4)
PAD = 0.03           # m: the prop's box is grown by this when a root is tested
PHYS = ("PhysicsObject", "DestroyablePhysicsObject", "ExplodingObject")

def mid(P): return tuple(sum(p[a] for p in P) / len(P) for a in range(3))

def bars_of(V, T):
    """[dict(root, tip, axis, side, len, free, kg)] of a fine collision shape; ValueError when a piece is neither a bar nor a hole"""
    bars, holes = [], []
    for v, t in MG.pieces(V, T):
        if len(t) == 2 and len(v) == 4: holes.append(mid(v)); continue
        if len(t) != 12 or len(v) != 9: raise ValueError("a piece of %d vertices and %d triangles is no bar" % (len(v), len(t)))
        edges = collections.Counter(tuple(sorted(e)) for f in t for e in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])))
        root = {i for e, n in edges.items() if n == 1 for i in e}       # the open end
        near = collections.defaultdict(set)
        for a, b in edges: near[a].add(b); near[b].add(a)
        tip = [i for i in range(9) if i not in root and not near[i] & root]
        if len(root) != 4 or len(tip) != 1: raise ValueError("a bar without one open end and one point")
        shoulder = [v[i] for i in range(9) if i not in root and i != tip[0]]
        r, s, p = mid([v[i] for i in root]), mid(shoulder), v[tip[0]]
        L = math.dist(r, s)
        side = min(math.dist(a, b) for k, a in enumerate(shoulder) for b in shoulder[k + 1:])
        bars.append(dict(root=r, tip=p, axis=tuple((s[a] - r[a]) / L for a in range(3)), side=side, len=math.dist(r, p),
                         kg=STEEL * side * side * (L + (math.dist(r, p) - L) / 3.0)))
    for b in bars:      # the hole on the bar's line: the point stands `free` metres out of the prop's skin
        best = None
        for h in holes:
            w = [h[a] - b["root"][a] for a in range(3)]
            along = sum(w[a] * b["axis"][a] for a in range(3))
            off = math.sqrt(max(0.0, sum(x * x for x in w) - along * along))
            if best is None or off < best[0]: best = (off, along)
        if best is None or best[0] > b["side"]: raise ValueError("a bar has no hole on its line")
        b["free"] = b["len"] - best[1]
    return sorted(bars, key=lambda b: (round(b["tip"][1], 2), b["tip"][0]))

def inside(w, pos, cols, centre, half):
    """is the world point in the box (grown by PAD) of a mesh placed at pos with the scaled axes cols?"""
    d = [w[a] - pos[a] for a in range(3)]
    for k in range(3):
        n2 = sum(c * c for c in cols[k])
        if n2 < 1e-9: return False
        if abs(sum(d[a] * cols[k][a] for a in range(3)) / n2 - centre[k]) > half[k] + PAD / math.sqrt(n2): return False
    return True

def relative(pp, pc, sp, sc):
    """(scale of the prop, 3x4 rows): a rebar mesh point m lies at rel * (m, 1) metres along the prop's own UNIT axes, from the prop's origin"""
    n = [math.sqrt(sum(c * c for c in pc[k])) for k in range(3)]
    u = [tuple(c / n[k] for c in pc[k]) for k in range(3)]
    d = [sp[a] - pp[a] for a in range(3)]
    return n, [[sum(sc[j][a] * u[k][a] for a in range(3)) for j in range(3)] + [sum(d[a] * u[k][a] for a in range(3))] for k in range(3)]

def placed(d):
    """(mesh, skin, class, position, scaled axes) of every copy a map places with a mesh of its own"""
    for i in d["inst"]:
        t = d["types"][i.type]; ax = risk.axes_of(i.quat)
        yield meshfile.norm_mesh(t.mesh), t.skin.lower(), "static", i.pos, tuple(tuple(c * i.scale[k] for c in ax[k]) for k in range(3))
    for o in d["objs"]:
        f = dict(o.fields); m = f.get("MeshName") or f.get("m_sMeshName") or f.get("m_MeshName"); q = o.matrix
        if isinstance(m, str): yield meshfile.norm_mesh(m), (f.get("SkinName") or "default").lower(), o.cls, (q[3], q[7], q[11]), tuple((q[k], q[k + 4], q[k + 8]) for k in range(3))

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    g = gamedata.Game(game)
    bars = bars_of(*MG.collision(MG.read_bodies(game, {REBAR})[REBAR])[0])
    swap = {}
    for r in g.swaps():
        if r["reason"] and r["cls"] in PHYS and r["where"] == "every map": swap.setdefault(r["mesh"], set()).add(r["skin"])
    for m, s, *_ in G.approved_clutter(): swap.setdefault(G.norm_mesh(m), set()).add(s.lower())
    family = G.load_table_meshes()
    def movable(m): return family.get(m) and D.FAMILIES[family[m]]["cls"] in ("loose", "carry", "heavy")
    near, rebars = [], []
    for mp in sorted(g.maps):
        all_ = list(placed(g.maps[mp])); R = [x for x in all_ if x[0] == REBAR]
        cand = [x for x in all_ if x[0] != REBAR and movable(x[0])]
        for r in R: rebars.append((mp, r, [x for x in cand if math.dist(x[3], r[3]) < NEAR]))
    names = {x[0] for _, _, c in rebars for x in c}
    box = {m: meshfile.body(b) for m, b in MG.read_bodies(game, names).items()}
    rows, alone = [], collections.Counter()
    for mp, (_, _, scls, sp, sc), cand in rebars:
        roots = [tuple(sp[a] + sum(sc[k][a] * b["root"][k] for k in range(3)) for a in range(3)) for b in bars]
        hit = []
        for m, s, c, pp, pc in cand:
            b = box.get(m)
            if not b or not b["centre"]: continue
            n = sum(inside(w, pp, pc, b["centre"], b["half"]) for w in roots)
            if n: hit.append((-n, math.dist(pp, sp), m, s, c, pp, pc))
        if not hit or -min(hit)[0] < OWN: alone[mp] += 1; continue
        for k, (n, _, m, s, c, pp, pc) in enumerate(sorted(hit)):
            scale, rel = relative(pp, pc, sp, sc)
            can = c in PHYS or bool(swap.get(m, set()) & {"", s})
            rows.append((mp, k, m, s, can, scls == "Spikes", -n, pp, scale, sp, rel))
    rows.sort(key=lambda r: (r[0], r[9], r[1]))
    f = lambda x: ("%.3f" % (x + 0.0)).replace("-0.000", "0.000") + "f"
    fs = lambda v: ", ".join(f(x) for x in v)
    first = [r for r in rows if r[1] == 0]
    o = ["// GENERATED by tools/propphys/gen_spike_props.py - do not edit. The bars of the levels' rebar and the props they stand through.",
         "// %d rebars are placed; %d stand through a movable prop (%d of those props can come loose today), %d do not." % (
             len(rebars), len(first), sum(r[4] for r in first), sum(alone.values())),
         "//",
         "// ONE BAR of a spike mesh, in the mesh's own frame (metres; a placed copy SCALES it - most rebars are placed at 1.0 or 1.25):",
         "//   root = the open end inside the prop; tip = the point; axis = unit, root to point; sideM = the square section's side; lenM = root to point;",
         "//   freeM = how far the point stands out of the hole in the prop's skin: the deepest it can go into anything; kg = its own steel at scale 1.",
         "//   bundle: the bars of one number are one rigid mesh and move together. Every skin of pursuit_rebar_a has these same bars.",
         "struct SpikeBar { const char* mesh; int bundle; float root[3], tip[3], axis[3]; float sideM, lenM, freeM, kg; };",
         "const SpikeBar kSpikeBars[] = {"]
    for b in bars: o.append('    { "%s", 0, { %s }, { %s }, { %s }, %s, %s, %s, %s },' % (REBAR, fs(b["root"]), fs(b["tip"]), fs(b["axis"]), f(b["side"]), f(b["len"]), f(b["free"]), f(b["kg"])))
    o += ["};", "",
          "// ONE REBAR IN ONE PROP. owner 1 = the prop that holds the most bar roots (one such row per rebar); 0 = another prop the same rebar also",
          "//   enters (stacked tyres). bars = how many of the bars have their root in this prop's box. canLoosen: the game or dlvr_clutter.scr swaps",
          "//   this mesh + skin for a physics object (0 = it stays static today). liveSpikes: placed as a Spikes object, else a static mesh.",
          "//   propPos / spikePos: world metres, as placed. propScale: along the prop's own axes.",
          "//   rel: a rebar mesh point m (kSpikeBars) lies at rel * (m, 1) METRES along the prop's UNIT axes from the prop's origin (rel holds the",
          "//   rebar's scale). With the prop's world matrix W (rotation only) and position P: world = P + W * (rel * (m, 1)).",
          "struct SpikedProp { const char* map; const char* prop; const char* skin; const char* spike; int owner, bars; bool canLoosen, liveSpikes;",
          "                    float propPos[3], propScale[3], spikePos[3], rel[12]; };",
          "const SpikedProp kSpikedProps[] = {"]
    last = None
    for mp, k, m, s, can, live, n, pp, scale, sp, rel in rows:
        if mp != last: o.append("    // %s" % mp); last = mp
        o.append('    { "%s", "%s", "%s", "%s", %d, %d, %s, %s, { %s }, { %s }, { %s }, { %s } },' % (
            mp, m, s, REBAR, k == 0, n, "true" if can else "false", "true" if live else "false", fs(pp), fs(scale), fs(sp), fs(x for r in rel for x in r)))
    txt = "\n".join(o + ["};", ""])
    c = collections.Counter((r[2], r[4]) for r in first)
    print("%d bars, %.2f kg of steel together; %d rebars, %d with a movable owner: %s; without one: %s" % (
        len(bars), sum(b["kg"] for b in bars), len(rebars), len(first), ", ".join("%s%s %d" % (m, "" if can else " (static)", n) for (m, can), n in sorted(c.items(), key=lambda x: -x[1])),
        ", ".join("%s %d" % x for x in sorted(alone.items()))))
    if "--check" in sys.argv:
        same = os.path.isfile(OUT) and open(OUT, encoding="utf-8", newline="").read() == txt
        print("spike_props.inc is %s (%d rows)" % ("up to date" if same else "*** OUT OF DATE ***", len(rows)))
        return 0 if same else 1
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote %s: %d rows" % (OUT, len(rows)))
    return 0

if __name__ == "__main__": sys.exit(main())
