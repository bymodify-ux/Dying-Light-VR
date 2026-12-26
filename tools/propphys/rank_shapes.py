#!/usr/bin/env python3
# rank_shapes.py - P8 (PROPS, 2026-12-19): which props should get fitted boxes next, by what a player really meets. Prints only, writes nothing.
#
#   python tools/propphys/rank_shapes.py [--log "<dlvr_physics.log>"] [--top N]
# SCORE = how often it stands in the Slums, Old Town and their houses (the safe zones are in those maps) x how likely a hand, a foot or a throw meets it.
#   A broken-off piece ("#NN") is placed nowhere: it counts as often as its whole, times BREAKS (most are never broken). MET = the log names it: x 3.
# Only what is further off than 20 mm is listed: the game's plain shape (shapelist.tsv's gap_mm, an opening or a hole) or our boxes (shape_props.inc).
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
sys.dont_write_bytecode = True
import gen_shapes as H               # noqa: E402
import worldlist as W                # noqa: E402

AREA = re.compile(r"^(slums|old_town|ot_)")        # and not The Following, Hellraid, the prison, the stadium and the bonus maps
BREAKS, MET = 0.3, 3.0
TAGS = re.compile(r"\[(PROPINDEX)\] \+|\[(PROP-HOLD|KICK|OPEN|HEAVY)\]")

def met(path):
    """{mesh: {tag: lines}} of a dlvr_physics.log"""
    out = {}
    for l in open(path, encoding="utf-8", errors="replace"):
        t = TAGS.search(l)
        if not t: continue
        for m in set(re.findall(r"'?([A-Za-z0-9_#]+)\.msh", l)):
            d = out.setdefault(m.lower(), {}); k = t[1] or t[2]; d[k] = d.get(k, 0) + 1
    return out

def fits():
    """{mesh: (boxes, worst mm)} of shape_props.inc"""
    t = open(H.OUT, encoding="utf-8").read()
    return {m: (int(n), max(int(a), int(b))) for m, n, a, b in re.findall(r"^//   (\S+)\s+(\d+) boxes,\s+(\d+) /\s+(\d+) mm", t, re.M)}

def use(kg, size):
    """how likely a player picks it up, kicks it or throws it, from its weight and its longest side"""
    k = float(re.sub(r"[^0-9.]", "", kg) or 10.0)
    s = max([float(x) for x in re.findall(r"[0-9.]+", size)] or [1.0])
    return (1.0 if k <= 8 else 0.8 if k <= 25 else 0.4 if k <= 60 else 0.1) * (1.0 if s <= 1.3 else 0.6 if s <= 2.2 else 0.15) * (0.2 if s < 0.12 else 1.0)

def listed():
    L = [l.rstrip("\n").split("\t") for l in open(os.path.join(HERE, "shapelist.tsv"), encoding="utf-8")][1:]
    return {r[0]: dict(zip(L[0], r + [""] * len(L[0]))) for r in L[1:]}

def rows(log=None):
    """[(score, mesh, copies, met, state, gap mm, kg, size)], the best first"""
    here, seen, have = {}, met(log) if log else {}, fits()
    for r in W.read("things"):
        if r["status"] in ("OURS", "PROP"): here[r["mesh"]] = here.get(r["mesh"], 0) + sum(n for m, n in W.maps_of(r).items() if AREA.search(m))
    out = []
    for m, d in listed().items():
        if d["shape"] in ("?", "own") or d.get("note", "").endswith("cylinder stays"): continue
        gap = have[m][1] if m in have else int(d["gap_mm"])
        if gap <= 20 and (m in have or not d["open_l"] and not d["hole_mm"]): continue
        n = here.get(m, 0) + (BREAKS * here.get(m.split("#")[0], 0) if "#" in m else 0)
        out.append((n * use(d["kg"], d["size"]) * (MET if m in seen else 1.0), m, round(n), m in seen, "%d boxes" % have[m][0] if m in have else d["shape"], gap, d["kg"], d["size"]))
    return sorted(out, key=lambda x: (-x[0], x[1]))

def main():
    log = sys.argv[sys.argv.index("--log") + 1] if "--log" in sys.argv else None
    top = int(sys.argv[sys.argv.index("--top") + 1]) if "--top" in sys.argv else 60
    if log:
        S, have, L = met(log), fits(), listed()
        none = sorted(m for m in S if m not in have); wide = sorted(m for m in S if have.get(m, (0, 0))[1] > 20)
        print("the log names %d meshes: %d have boxes within 20 mm, %d have boxes further off, %d have none" % (len(S), len(S) - len(none) - len(wide), len(wide), len(none)))
        print("  further off: " + ", ".join("%s %d" % (m, have[m][1]) for m in wide))
        print("  none, and the plain shape is listed: " + ", ".join("%s %s" % (m, L[m]["gap_mm"]) for m in none if m in L))
        print("  none, and not listed as a prop: " + ", ".join(m for m in none if m not in L))
    print("%4s %7s  %-34s %7s %4s %-9s %7s %7s  %s" % ("", "score", "mesh", "copies", "met", "now", "gap mm", "kg", "size"))
    for k, (s, m, n, t, st, g, kg, z) in enumerate(rows(log)[:top]): print("%4d %7.0f  %-34s %7d %4s %-9s %7d %7s  %s" % (k + 1, s, m, n, "yes" if t else "", st, g, kg, z))
    return 0

if __name__ == "__main__": sys.exit(main())
