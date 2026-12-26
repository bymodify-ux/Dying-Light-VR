"""Whether one prop's boxes go into another's: an exact box against box test (separating axes), and the lowest place a prop finds in
a container without touching its boxes. A sampled test steps over a cart's 14 mm wires: this one does not."""
import math


def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def overlap(A, B, e=0.003):
    """boxes (centre, [3 unit axes], [3 halves]) that go into each other by more than e"""
    (ca, aa, ha), (cb, ab, hb) = A, B
    d = [cb[i] - ca[i] for i in range(3)]
    for L in list(aa) + list(ab) + [cross(u, v) for u in aa for v in ab]:
        n = math.sqrt(dot(L, L))
        if n < 1e-6: continue
        L = [x / n for x in L]
        if abs(dot(d, L)) > sum(ha[i] * abs(dot(aa[i], L)) + hb[i] * abs(dot(ab[i], L)) for i in range(3)) - e: return False
    return True


def turned(boxes, yaw=0.0, lying=False, roll=0.0):
    """a prop's boxes (its up = y) stood up, or laid down with its up along z and rolled about it by roll, then turned by yaw about the
    world's up. Radians."""
    def R(v):
        x, y, z = v
        if lying:
            x, y, z = x, -z, y
            x, y = x * math.cos(roll) - y * math.sin(roll), x * math.sin(roll) + y * math.cos(roll)
        return (x * math.cos(yaw) + z * math.sin(yaw), y, -x * math.sin(yaw) + z * math.cos(yaw))
    return [(R(c), [R(a) for a in ax], h) for c, ax, h in boxes]


def reach(boxes, k, side):
    """how far the boxes reach along world axis k: side -1 the least, +1 the most"""
    return side * max(side * c[k] + sum(h[i] * abs(ax[i][k]) for i in range(3)) for c, ax, h in boxes)


def bottom(boxes): return reach(boxes, 1, -1)


def lowest(prop, container, at, ys):
    """the lowest bottom height in ys at which prop (boxes, the middle of its outline at x, z) sits at one of the (x, z) in at without touching
    container's boxes: (y, x, z), or None"""
    mid = [(reach(prop, k, -1) + reach(prop, k, 1)) / 2 for k in range(3)]
    base = bottom(prop)
    best = None
    for x, z in at:
        for y in ys:
            if best and y >= best[0]: break
            P = [((c[0] - mid[0] + x, c[1] - base + y, c[2] - mid[2] + z), ax, h) for c, ax, h in prop]
            if not any(overlap(p, b) for p in P for b in container):
                best = (y, x, z)
                break
    return best
