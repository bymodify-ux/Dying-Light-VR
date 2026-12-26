#!/usr/bin/env python3
# table_health.py - P11 (PROPS, 2026-12-19): is the prop table sound? Reads the game and our tables, writes nothing. Part of run_checks.py.
#
#   python tools/propphys/table_health.py [--game "<Dying Light folder>"] [-v]
# STOPS the checks: a mesh spelled two ways in one table; a shape, pin or opening whose mesh no pack has; a part whose material is not in the table;
#   a family with no weight; a box that stands out of its drawn model by more than its stated limit; a weight or size out of line that KNOWN does not name.
# LISTS only: shapes that can never go on a body (the game's own helper boxes), usable meshes without a family.
# OUT OF LINE is asked within one kind (family): kilograms per litre of the mesh's own box more than OFF times the kind's middle value, or under 1 / OFF of it.
import math, os, re, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
sys.dont_write_bytecode = True
import gen_propphys as P             # noqa: E402
import gen_shapelist as L            # noqa: E402
import gen_shapes as H               # noqa: E402
import mesh_geom as MG               # noqa: E402
import propphys_data as D            # noqa: E402
import rank_shapes as R              # noqa: E402
import shape_spec as SP              # noqa: E402

OFF = 4.0
# out of line and looked at: {mesh: why it is right, or what MAIN has to decide}
KNOWN = {
    "files_a": "right: a thin folder", "files_b": "right: a thin folder", "book_anm": "a booklet, 0.5 kg is at most 0.4 too much",
    "dlc_fence_old_c": "right: 4.2 m of slats, the 6 m one has 36 kg", "dlc_fence_old_c_cracked": "right: the same",
    "slums_glass_a": "right: a pane 1 cm thick", "slums_glass_b": "right: a pane 1 cm thick", "wall_str_06_l0_dd_a_glass": "right: a pane 1 cm thick",
    "ot_office_glass_panel": "ASK: 1.65 x 3.0 m of glass has 15 kg; 10 mm thick it is 120",
    "pottery_i": "right: a small clay jug", "roof_str_0303_ot_t_historic_barrier": "right: a balustrade 3.3 m long, only its kind's name is off",
}

# rows whose mesh no pack has: the Hellraid map places both, no kind knows them, so they carry no weight of ours
GONE = {"tomb_board_text_a", "trough_b"}

def two_ways(names):
    """[(a, b)] of names that differ only in case, in .msh or in _ and -"""
    seen, out = {}, []
    for m in names:
        k = re.sub(r"\.msh$", "", m.lower()).replace("-", "_").replace("__", "_").strip("_ ")
        if seen.setdefault(k, m) != m: out.append((seen[k], m))
    return out

def out_of_line(rows, off=OFF):
    """[(mesh, kind, times the middle)] of (mesh, kind, kg, litres), asked in kinds of three or more"""
    kinds, out = {}, []
    for m, k, kg, l in rows:
        if k and kg > 0 and l > 0: kinds.setdefault(k, []).append((m, kg / l))
    for k, v in sorted(kinds.items()):
        if len(v) < 3: continue
        mid = statistics.median(x for _, x in v)
        out += [(m, k, x / mid) for m, x in v if not 1 / off <= x / mid <= off]
    return out

def sticks_out(boxes, V, T):
    """how far the boxes' corners stand out of the drawn model's own box (m)"""
    used = {i for t in T for i in t}; lo, hi = ([f(V[i][a] for i in used) for a in range(3)] for f in (min, max))
    return max(max(lo[a] - p[a], p[a] - hi[a]) for p in H.corners(boxes) for a in range(3))

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    bad, F, lst, tokens, table, packs = [], H.fitted(), R.listed(), P.token_order(), P.load_table_meshes(), P.read_rpacks(game)
    say = lambda what, rows: print("%-58s %s" % (what, "none" if not rows else "%d: %s" % (len(rows), "; ".join(map(str, rows if "-v" in sys.argv else rows[:12])) + (" ..." if len(rows) > 12 and "-v" not in sys.argv else ""))))
    shaped = [*H.SHAPES, *SP.SPEC, *SP.SAME]
    t = [x for names in (shaped, list(D.MESH_PINS), list(lst), list(table)) for x in two_ways(names)]
    say("a mesh spelled two ways", t); bad += t
    own = re.findall(r'^    \{ "([^"]+)"', open(os.path.join(HERE, "..", "..", "src", "ovr2xr", "container_props.inc"), encoding="utf-8").read(), re.M)
    want = {*shaped, *D.MESH_PINS, *own}; parts = MG.read_parts(game, want)
    t = sorted(want - set(parts)); say("a shape, pin or container without a mesh in any pack", t); bad += t
    t = sorted({m for m in table if m not in packs} ^ GONE); say("a row of the table without a mesh in any pack", t); bad += t
    mats = {m["key"] if isinstance(m, dict) else m[0] for m in P.materials()}
    t = sorted({"%s: %s" % (k, p["mat"]) for k, f in D.FAMILIES.items() for p in f["parts"] if p["mat"] not in mats} | {"%s: no parts" % k for k, f in D.FAMILIES.items() if not f["parts"]})
    say("a part without a known material", t); bad += t
    t = sorted(k for k, f in D.FAMILIES.items() if not f["kg"] > 0); say("a family without a weight", t); bad += t
    t = []
    for m, B in F.items():
        d = sticks_out([b for _, b in B], *MG.drawn_or_hull(parts[m])) if m in parts else 0.0
        if d > SP.SPEC[m].get("tol", H.FIT): t.append("%s %.0f mm" % (m, 1000 * d))
    say("a box that stands out of its drawn model past its limit", t); bad += t
    rows = []
    for m, d in lst.items():
        z = [float(x) for x in re.findall(r"[0-9.]+", d["size"])]; kg = re.sub(r"[^0-9.]", "", d["kg"])
        if len(z) == 3 and kg and "#" not in m: rows.append((m, P.family_of(m, tokens)[0], float(kg), 1000 * math.prod(max(x, 0.01) for x in z)))
    t = out_of_line(rows); new = ["%s (%s) x%.2f" % x for x in t if x[0] not in KNOWN]
    say("a weight out of line for its kind", new); bad += new
    say("   looked at (KNOWN)", ["%s x%.2f: %s" % (m, x, KNOWN[m]) for m, _, x in t if m in KNOWN])
    gone = sorted(set(KNOWN) - {x[0] for x in t}); say("   in KNOWN, but in line", gone); bad += gone
    say("usable, but no family knows it", sorted(m for m, d in lst.items() if "#" not in m and not P.family_of(m, tokens)[0]))
    scripts = P.read_paks(game)[0]; types, roots = L.chunk_types(scripts), P.parse_chunk_roots(scripts)
    say("boxes that cannot go on the body: the game's helper boxes", sorted(m for m in shaped if m in parts and types.get((roots.get(m.split("#")[0]), m.partition("#")[2])) == "FROM_MESH_HELPERS" and L.helpers(parts[m][0x10]) > 1))
    print("table_health: %s" % ("*** %d WRONG ***" % len(bad) if bad else "sound"))
    return 1 if bad else 0

if __name__ == "__main__": sys.exit(main())
