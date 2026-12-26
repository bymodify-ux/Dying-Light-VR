# mesh_geom.py - reads a mesh's SHAPE from the game's resource packs (c2 / c3, PROPS 2026-12-15): the triangles of its two collision blocks
# and its drawn vertices. Read-only; nothing of it is copied into the repo, only the numbers measured from it.
#
# A mesh body (section type 0x10) holds two packed collision blocks, each marked "dkcP", version 6:
#   block 0 = the fine shape (the drawn triangles, welded), block 1 = the coarse shape (a few simple bodies).
#   header 48 bytes, then the payload q: u32 size x2 | box min xyzw | max xyzw... (f32 x8 at q+16) | u32 nodesAt, trisAt, ?, nNodes, nTris, nVerts
#   (the two offsets count from q-32). Nodes are 8 bytes each; the vertices (f32 x3) follow them, aligned to 16; a triangle is u16 a, b, c, flags.
#   THE SIMPLE FORM (i1-props): a block may hold SIMPLE SOLIDS instead of, or beside, triangles. Header u32 at +32 = where they start (from
#   block + 16; 0 = none), +40 = 1 when there are triangles, +44 = how many solids. 64 bytes each: half sizes f32 x3, u16 type, u16 flags, then
#   three rows of rotation + place. Type 0 = ball, 1 = box, 2 = cylinder (axis y). 821 meshes have such a block; collision() turns each solid
#   into triangles, solids() gives them as they are.
#   NOTE: what a LOOSE prop collides as is often neither block: its preset can ask for one plain cylinder or box (gen_container.py).
# THE DRAWN MESH (g-props): section types F0 = vertices, F1 = indices (u16). A vertex is 20 bytes (x, y, z, w as half floats first) or 32
#   (x, y, z as floats first). In the body one record per level of detail: u32 vertices, first index byte, draws, 0, then each draw's index
#   count. Level 0 is the full one and starts at index 0. Draw k wears the body's k-th material; the shadow caster's is not
#   seen. (Until i4 this reader stopped at the shadow caster: the sign of road_sign_stop and the legs of cafe_table_a come after it.)
# A SKINNED MESH (i3-props): one node with geometry (flag 4) per outfit, in order one record each, marked "2FZn". Before the mark: u64 + 1 = where its
#   bone lists stand (per draw u64 offset + 1, u64 count; then u16 node numbers). After it: first vertex byte, 3 x FFFFFFFF, u32 vertices, first index
#   byte, draws, 0, the index counts. A vertex is 40 bytes: x, y, z floats, 4 weights u8, 4 bones u8 = places in ITS DRAW'S list. A node's second matrix
#   (+0x30) takes a point of the mesh into the bone's frame: x runs along the bone, and the node's box is given there.
import math, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
import meshfile  # noqa: E402

MARK = b"dkcP\x06\0\0\0"

def solids(body, c):
    """[(type, (half sizes), 3 rows of 4)] of the block at offset c; [] when it has none"""
    at, _, _, n = struct.unpack_from("<4I", body, c + 32)
    out = []
    for i in range(n):
        q = struct.unpack_from("<3f2H12f", body, c + 16 + at + 64 * i)
        rows = (q[5:9], q[9:13], q[13:17])
        if q[3] > 2 or any(abs(sum(x * x for x in r[:3]) - 1) > 0.02 for r in rows): raise ValueError("block at %d: solid %d does not read as described" % (c, i))
        out.append((q[3], q[:3], rows))
    return out

def solid_mesh(kind, half, rows, n=16):
    """(vertices, triangles) of one solid; a ball is given as a short stack of rings"""
    if kind == 1:
        P = [(x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]
        T = [(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5), (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6), (0, 2, 6), (0, 6, 4), (1, 5, 7), (1, 7, 3)]
    else:
        ring = [(-1, 1), (1, 1)] if kind == 2 else [(math.sin(a * math.pi / 8), math.cos(a * math.pi / 8)) for a in (-3, -2, -1, 0, 1, 2, 3)]
        P = [(r * math.cos(2 * math.pi * k / n), y, r * math.sin(2 * math.pi * k / n)) for y, r in ring for k in range(n)] + [(0, -1, 0), (0, 1, 0)]
        T = [t for j in range(len(ring) - 1) for k in range(n) for a, b in [(j * n + k, j * n + (k + 1) % n)] for t in ((a, a + n, b), (b, a + n, b + n))]
        e, top = len(P) - 2, (len(ring) - 1) * n
        T += [t for k in range(n) for t in ((e, k, (k + 1) % n), (e + 1, top + (k + 1) % n, top + k))]
    return [tuple(sum(r[a] * half[a] * p[a] for a in range(3)) + r[3] for r in rows) for p in P], T

def blocks(body):
    """the offsets of a mesh body's collision blocks"""
    return [m.start() for m in re.finditer(re.escape(MARK), body)]

def collision(body):
    """[(vertices, triangles)] of a mesh body: [0] fine, [1] coarse. ValueError when a block does not read as described above"""
    out = []
    for c in blocks(body):
        q, V, T = c + 48, [], []
        if struct.unpack_from("<I", body, c + 40)[0]:
            nodes_at, tris_at, _, nn, nt, nv = struct.unpack_from("<6I", body, q + 48)
            v0, t0 = (nodes_at - 32 + 8 * nn + 15) & ~15, tris_at - 32
            if t0 - v0 not in range(12 * nv, 12 * nv + 16): raise ValueError("collision block at %d: %d vertices do not fit %d bytes" % (c, nv, t0 - v0))
            V = [struct.unpack_from("<3f", body, q + v0 + 12 * i) for i in range(nv)]
            T = [struct.unpack_from("<3H", body, q + t0 + 8 * i) for i in range(nt)]
            if any(max(t) >= nv for t in T): raise ValueError("collision block at %d: a triangle names a missing vertex" % c)
            lo, hi = struct.unpack_from("<3f", body, q + 16), struct.unpack_from("<3f", body, q + 32)
            if any(v[a] < lo[a] - 0.01 or v[a] > hi[a] + 0.01 for v in V for a in range(3)): raise ValueError("collision block at %d: a vertex outside its box" % c)
        for s in solids(body, c):
            v, t = solid_mesh(*s)
            T += [tuple(i + len(V) for i in x) for x in t]; V += v
        if not T: raise ValueError("collision block at %d: neither triangles nor solids" % c)
        out.append((V, T))
    return out

def pieces(V, T, weld=1e-4):
    """the connected parts of a triangle list, biggest first: [(vertex list, triangle list)] (vertices within `weld` count as one)"""
    key = {}
    ids = [key.setdefault(tuple(round(x / weld) for x in v), i) for i, v in enumerate(V)]
    parent = list(range(len(V)))
    def root(i):
        while parent[i] != i: parent[i] = parent[parent[i]]; i = parent[i]
        return i
    for t in T:
        a, b, c = (root(ids[i]) for i in t)
        parent[b] = a; parent[root(c)] = a
    groups = {}
    for t in T: groups.setdefault(root(ids[t[0]]), []).append(tuple(ids[i] for i in t))
    out = []
    for g in groups.values():
        used = sorted({i for t in g for i in t})
        at = {i: k for k, i in enumerate(used)}
        out.append(([V[i] for i in used], [tuple(at[i] for i in t) for t in g]))
    return sorted(out, key=lambda p: (-len(p[1]), p[0]))

def volume(V, T):
    """m3 enclosed by a closed shell (signed: negative = its triangles face inward)"""
    s = 0.0
    for a, b, c in T:
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = V[a], V[b], V[c]
        s += ax * (by * cz - bz * cy) - ay * (bx * cz - bz * cx) + az * (bx * cy - by * cx)
    return s / 6.0

def read_bodies(game, wanted):
    """{mesh: body bytes} for the wanted mesh names, the first pack that holds one (the game's own order)"""
    out = {}
    for p in meshfile.pack_paths(game):
        if len(out) == len(wanted): break
        pk = meshfile.Pack(p)
        for name, typ, parts in pk.files:
            k = meshfile.norm_mesh(name)
            if typ != 0x10 or k not in wanted or k in out: continue
            for s, _, _, o, sz, _ in parts:
                if pk.secs[s][0] & 0xFF == 0x10: out[k] = bytes(pk.section(s)[o:o + sz]); break
    return out

def read_parts(game, wanted):
    """{mesh: {section type: bytes}} (0x10 body, 0xF0 vertices, 0xF1 indices ...) of the wanted meshes, the first pack that holds one"""
    out = {}
    for p in meshfile.pack_paths(game):
        if len(out) == len(wanted): break
        pk = meshfile.Pack(p)
        for name, typ, parts in pk.files:
            k = meshfile.norm_mesh(name)
            if typ != 0x10 or k not in wanted or k in out: continue
            d = out[k] = {}
            for s, _, _, o, sz, _ in parts: d.setdefault(pk.secs[s][0] & 0xFF, bytes(pk.section(s)[o:o + sz]))
    return out

def draws_of(body, n_index, n_bytes):
    """(vertices, [index count of each draw]) of the full level of detail"""
    U = struct.unpack("<%dI" % (len(body) // 4), body[:len(body) // 4 * 4])
    hit = []
    for a in range(len(U) - 4):
        nv, first, n, zero = U[a:a + 4]
        if first or zero or not 0 < n < 17 or not 2 < nv <= n_bytes // 20 or a + 4 + n > len(U): continue
        c = U[a + 4:a + 4 + n]
        if all(x and x % 3 == 0 for x in c) and sum(c) <= n_index: hit.append((nv, list(c)))
    return hit

def drawn(parts):
    """(vertices, triangles, material names) of what a player sees at full detail. ValueError when it does not fill the mesh's own box"""
    body, vb, ib = parts[0x10], parts[0xF0], parts[0xF1]
    I = struct.unpack("<%dH" % (len(ib) // 2), ib)
    box = meshfile.body(body)
    mats = [m.decode("latin1") for m in re.findall(rb"[A-Za-z0-9_]+(?=\.mat\0)", body, re.I)]
    for nv, counts in draws_of(body, len(I), len(vb)):
        if not nv * 0.9 <= max(I[:sum(counts)]) + 1 <= nv: continue
        for stride, fmt in ((20, "<3e"), (32, "<3f")):
            if nv * stride > len(vb): continue
            V = [struct.unpack_from(fmt, vb, stride * i) for i in range(nv)]
            if any(x != x for v in V for x in v): continue
            if box["centre"] and any(abs(f(v[a] for v in V) - box["centre"][a] - s * box["half"][a]) > 0.03 for a in range(3) for f, s in ((min, -1), (max, 1))): continue
            T, at = [], 0
            for k, c in enumerate(counts):          # draw k wears material k; only the shadow caster is not seen (it may stand in the middle)
                if k >= len(mats): raise ValueError("draw %d has no material" % k)
                if "shadow" not in mats[k].lower(): T += [tuple(I[i:i + 3]) for i in range(at, at + c, 3)]
                at += c
            return V, T, mats
    raise ValueError("the drawn mesh does not read as described")

def drawn_or_hull(parts):
    """(vertices, triangles): the drawn mesh, or its fine collision shape (the same, welded) where that form is not read"""
    try: return drawn(parts)[:2]
    except Exception: return collision(parts[0x10])[0]

FZN = 0x6E5A4632
def bones(body):
    """[dict(name, parent, inv = mesh -> bone 3x4, centre, half, geo)] of every node"""
    n, = struct.unpack_from("<I", body, 0x64)
    base, out = meshfile._ptr(body, 8), []
    for i in range(n):
        o = base + meshfile.NODE * i
        p, = struct.unpack_from("<Q", body, o + 0x78)
        b = struct.unpack_from("<6f", body, o + 0x60)
        out.append(dict(name=meshfile._cstr(body, p - 1).lower() if p else "", parent=struct.unpack_from("<h", body, o + 0xC6)[0],
                        inv=struct.unpack_from("<12f", body, o + 0x30), centre=b[:3], half=b[3:], geo=bool(struct.unpack_from("<H", body, o + 0xC0)[0] & 4)))
    return out

def to_bone(inv, p): return tuple(sum(inv[4 * a + k] * p[k] for k in range(3)) + inv[4 * a + 3] for a in range(3))

def skinned(parts):
    """[(outfit, [(point in the mesh's frame, node number of its heaviest bone)])] of a skinned mesh, full detail. ValueError when it does not read so"""
    body, vb, ib = parts[0x10], parts[0xF0], parts[0xF1]
    B, n = bones(body), len(body) // 4
    U = struct.unpack("<%dI" % n, body[:4 * n])
    outfits, out = [b["name"] for b in B if b["geo"]], []
    for a in range(10, n - 10):
        if U[a] != FZN: continue
        s = next((s for s in range(a + 2, min(a + 18, n - 8)) if U[s:s + 3] == (0xFFFFFFFF,) * 3 and U[s + 3] > 2 and 0 < U[s + 5] < 40 and U[s + 6] == 0), None)
        if s is None: raise ValueError("an outfit's record does not read as described")
        at, nv, first, draws = U[s - 1], U[s + 3], U[s + 4], U[s + 5]
        counts, lists, P, seen = U[s + 7:s + 7 + draws], (U[a - 3] | U[a - 2] << 32) - 1, [], set()
        if at + 40 * nv > len(vb) or first + 2 * sum(counts) > len(ib): raise ValueError("an outfit's record points outside the mesh")
        for d, c in enumerate(counts):
            q, m = struct.unpack_from("<2Q", body, lists + 16 * d)
            names = struct.unpack_from("<%dH" % m, body, q - 1)
            for i in struct.unpack_from("<%dH" % c, ib, first):
                if i in seen: continue
                seen.add(i)
                v = struct.unpack_from("<3f8B", vb, at + 40 * i)
                k = v[7 + max(range(4), key=lambda j: v[3 + j])]
                if k >= m or names[k] >= len(B): raise ValueError("a vertex names a missing bone")
                P.append((v[:3], names[k]))
            first += 2 * c
        out.append(P)
    if len(out) != len(outfits): raise ValueError("%d outfits, %d records" % (len(outfits), len(out)))
    return list(zip(outfits, out))
