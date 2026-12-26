#!/usr/bin/env python3
# blocks.py - what taking single placed copies of one mesh does to the stacks they stand in (test 15 round, P15). Reads the game, prints only.
#
#   python tools/worldlist/blocks.py [--mesh brick_a] [--maps slums slums_demolition old_town] [--spots] [--game <Dying Light folder>]
#
# A block RESTS on another when its underside is at the other's top (-6 .. +8 cm, risk.py's limits) and their footprints overlap. Taking a block
# (one at a time, the rest as the level placed them) is then
#   free     no block rests on it
#   partly   a block rests on it that also rests on another block: it stays held on one side
#   hangs    a block rests on it and on no other BLOCK. Other things under it (a wall, the ground) are not looked for: an upper bound
# clean = free, not pressed, not in another block, and nothing else fixed on it. The '#n' of a SWAP log line is NOT the order in the .sobj.
# pressed = its box goes more than 3 cm into something fixed and solid that is no shelf, table or vehicle (risk.py; an upper bound too)
import argparse, collections, math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import risk as RK        # noqa: E402

LOW, HIGH, NEAR = -0.06, 0.08, 5.0

def rests(b, a):
    """b rests on a"""
    if not LOW <= b.lo[1] - a.hi[1] <= HIGH: return False
    if any(b.lo[k] > a.hi[k] or b.hi[k] < a.lo[k] for k in (0, 2)): return False
    down = RK.Box.__new__(RK.Box)
    down.ax, down.h = b.ax, b.h
    down.c = (b.c[0], b.c[1] - (b.lo[1] - a.hi[1]) - 0.05, b.c[2])
    return RK.overlap(a, down, 0.02)

def near(boxes, r):
    """{index: the others whose middle is within r}, by a grid"""
    g = collections.defaultdict(list)
    for i, b in enumerate(boxes): g[tuple(math.floor(q / r) for q in b.c)].append(i)
    out = {}
    for i, b in enumerate(boxes):
        k = tuple(math.floor(q / r) for q in b.c)
        out[i] = [j for x in (-1, 0, 1) for y in (-1, 0, 1) for z in (-1, 0, 1) for j in g.get((k[0] + x, k[1] + y, k[2] + z), ())
                  if j != i and math.dist(b.c, boxes[j].c) <= r]
    return out

def stacks(boxes):
    """(kind of every box: free | partly | hangs, how many layers its stack has up to the box itself, how many are within 5 m of its middle, itself too)"""
    close = near(boxes, 1.0)
    under = {i: [j for j in close[i] if rests(boxes[i], boxes[j])] for i in close}
    over = collections.defaultdict(list)
    for i, u in under.items():
        for j in u: over[j].append(i)
    kind = ["free" if not over[i] else "hangs" if any(len(under[j]) == 1 for j in over[i]) else "partly" for i in range(len(boxes))]
    layer = {}
    for i in sorted(under, key=lambda i: boxes[i].lo[1]): layer[i] = 1 + max((layer.get(j, 1) for j in under[i]), default=0)
    wide = near(boxes, NEAR)
    return kind, [layer[i] for i in range(len(boxes))], [len(wide[i]) + 1 for i in range(len(boxes))]

def main():
    import gen_worldlist as GW
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=GW.DEFAULT_GAME)
    ap.add_argument("--mesh", default="brick_a")
    ap.add_argument("--maps", nargs="*", default=["slums", "slums_demolition", "old_town"])
    ap.add_argument("--spots", action="store_true", help="every place with three or more blocks that can be taken cleanly")
    a = ap.parse_args()
    w = GW.World(a.game)
    rk = RK.Risk(w, watch=[a.mesh], maps=a.maps)
    for mp in a.maps:
        rows = [(b, near_) for m, b, near_ in rk.copies if m == mp]
        boxes = [b for b, _ in rows]
        if not boxes: print("%s: none placed" % mp); continue
        kind, layer, dense = stacks(boxes)
        hollow = lambda m: bool(RK.HOLLOW.search("_" + m + "_")) or w.group(m)[0] == "vehicle"
        pressed = [any(h == "in" and fx and m != a.mesh and not hollow(m) for h, m, fx in n) for _, n in rows]
        inBlock = [any(h == "in" and m == a.mesh for h, m, fx in n) for _, n in rows]
        other = [any(h == "on" and fx and m != a.mesh for h, m, fx in n) for _, n in rows]
        clean = [k == "free" and not p and not o and not ib for k, p, o, ib in zip(kind, pressed, other, inBlock)]
        c = collections.Counter(kind)
        top = max(range(len(boxes)), key=lambda i: dense[i])
        print("%s: %d %s | nothing of its kind on it %d, partly %d, hangs %d | pressed into another thing %d, into another %s %d | another fixed thing on it %d | CLEAN %d"
              % (mp, len(boxes), a.mesh, c["free"], c["partly"], c["hangs"], sum(pressed), a.mesh, sum(inBlock), sum(other), sum(clean)))
        L = collections.Counter(layer)
        print("  layer of each block: %s | most within %g m of a block's middle: %d, at (%.1f %.1f %.1f)" % (", ".join("%d: %d" % x for x in sorted(L.items())), NEAR, dense[top], *boxes[top].c))
        if a.spots:
            done = set()
            for i in sorted(range(len(boxes)), key=lambda i: -dense[i]):
                if i in done: continue
                g = [j for j in range(len(boxes)) if math.dist(boxes[i].c, boxes[j].c) <= NEAR and j not in done]
                done.update(g)
                f = [j for j in g if clean[j]]
                if len(f) >= 3: print("  spot (%.1f %.1f %.1f): %d blocks, %d clean, up to layer %d, e.g. %s" % (*boxes[i].c, len(g), len(f), max(layer[j] for j in g),
                                      ", ".join("(%.1f %.1f %.1f)" % boxes[j].c for j in f[:3])))
    return 0

if __name__ == "__main__": sys.exit(main())
