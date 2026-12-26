# meshfile.py - reads the MESHES inside the game's resource packs (RP6L .rpack): skins, surface ids, size, parts, collision.
#
# READ-ONLY on the game folder; nothing read here is copied into the repo except names and numbers.
#
# RP6L: header 36 bytes ("RP6L", version, flags, parts, sections, files, names size, names, block), then
#   sections 20 bytes (type byte at +2 of the second u16 pair: 0x10 mesh body, 0x11 pointer table, 0x12 skin table; file offset, size,
#   packed size - 0 = stored), parts 16 bytes (u8 section, u8 flags, u16 file, u32 offset in the section, u32 size, u32), files 12 bytes
#   (u8 parts, -, u8 type 0x10 = mesh, -, u32 index, u32 first part), name offsets, names.
# A mesh body (section type 0x10): u64 pointers stored as offset + 1; +0x00 name, +0x08 nodes, +0x30 the physics geometry ("dkcP").
#   A node is 0xD0 bytes: local 3x4 matrix +0x00, second matrix +0x30, box centre +0x60, box half size +0x6C, name pointer.. +0xC6 parent.
# A skin table (section type 0x12): u32 skins, u32, u32 names offset, u32; the names are NUL-separated text; each skin has 48 bytes.
import glob, os, re, struct, sys, zlib

def norm_mesh(m):
    m = m.strip().strip('"').lower().replace("\\", "/").split("/")[-1]
    while m.endswith(".msh"): m = m[:-4]
    return m

def pack_paths(game):
    """every resource pack of the game, not the mod's own (dlvr_*)"""
    return [p for p in sorted(glob.glob(os.path.join(game, "DW*", "Data", "*.rpack"))) if not os.path.basename(p).lower().startswith("dlvr_")]

class Pack:
    def __init__(self, path):
        self.path, self.files, self.cache = path, [], {}
        with open(path, "rb") as f:
            h = f.read(36)
            if len(h) < 36 or h[:4] != b"RP6L": return
            _, self.ver, self.flags, nParts, nSec, nFiles, fnSize, nFn, _ = struct.unpack("<4s8I", h)
            self.secs = [struct.unpack("<5I", f.read(20)) for _ in range(nSec)]
            self.parts = [struct.unpack("<BBHIII", f.read(16)) for _ in range(nParts)]
            fl = [struct.unpack("<4BII", f.read(12)) for _ in range(nFiles)]
            offs = struct.unpack("<%dI" % nFn, f.read(4 * nFn))
            names = f.read(fnSize)
        for i, (nP, _, typ, _, _, first) in enumerate(fl):
            self.files.append((names[offs[i]:names.index(b"\0", offs[i])].decode("latin1"), typ, self.parts[first:first + nP]))

    def section(self, i):
        if i not in self.cache:
            _, off, size, packed, _ = self.secs[i]
            with open(self.path, "rb") as f:
                f.seek(off)
                self.cache[i] = zlib.decompress(f.read(packed)) if packed else f.read(size)
            if len(self.cache[i]) != size: raise ValueError("%s section %d: %d bytes, %d expected" % (self.path, i, len(self.cache[i]), size))
        return self.cache[i]

    def sec_type(self, i): return self.secs[i][0] & 0xFF

    def meshes(self):
        """(name, {section type: bytes}) of every mesh; only the body and the skin table are read"""
        for name, typ, parts in self.files:
            if typ != 0x10: continue
            d = {}
            for sec, _, _, off, size, _ in parts:
                t = self.sec_type(sec)
                if t in (0x10, 0x12): d[t] = self.section(sec)[off:off + size]
            yield name, d

# ------------------------------------------------------------------ one mesh
NODE = 0xD0

def _ptr(b, o):
    v, = struct.unpack_from("<Q", b, o)
    return v - 1 if v & 1 else None

def _cstr(b, o):
    return b[o:b.index(b"\0", o)].decode("latin1")

def skins(b):
    """([skin name as written], surface id or None). The surface is known for an unplaced mesh only when the table holds ONE surface pair"""
    n, = struct.unpack_from("<I", b, 0)
    names, first = [], len(b)
    for i in range(n):
        p = 8 + 0x30 * i
        s = p + struct.unpack_from("<I", b, p)[0]
        names.append(_cstr(b, s))
        first = min(first, s)
    # the u32s right before the names: 2 bytes (physics surface, hit surface) + 2 flag bytes; a run of several = it depends on the material
    surf = None
    if n and first >= 8:
        a, prev = b[first - 4:first], b[first - 8:first - 4]
        if a[2:] == b"\0\0" and a[1] <= 18 and prev in (b"\1\0\1\0", b"\1\0\2\0", b"\1\0\3\0", b"\1\0\4\0"): surf = a[1]
    return names, surf

def _mul(a, b):
    return [sum(a[i * 4 + k] * b[k * 4 + j] for k in range(3)) + (a[i * 4 + 3] if j == 3 else 0.0) for i in range(3) for j in range(4)]

def body(b):
    """dict(centre, half, nodes, geo, hooks, lockable, collision): the box over the nodes that carry geometry, in the mesh's own frame"""
    n, = struct.unpack_from("<I", b, 0x64)
    base = _ptr(b, 8)
    world, lo, hi, names, geo = [], [1e9] * 3, [-1e9] * 3, [], 0
    for i in range(n):
        o = base + NODE * i
        m = struct.unpack_from("<12f", b, o)
        bx = struct.unpack_from("<6f", b, o + 0x60)
        fl, = struct.unpack_from("<H", b, o + 0xC0)
        par, = struct.unpack_from("<h", b, o + 0xC6)
        p = _ptr(b, o + 0x78)
        names.append(_cstr(b, p).lower() if p else "")
        w = _mul(world[par], m) if 0 <= par < i else list(m)
        world.append(w)
        if not fl & 4 or max(bx[3:]) <= 0: continue
        geo += 1
        for a in range(3):
            c = sum(w[a * 4 + k] * bx[k] for k in range(3)) + w[a * 4 + 3]
            h = sum(abs(w[a * 4 + k]) * bx[3 + k] for k in range(3))
            lo[a], hi[a] = min(lo[a], c - h), max(hi[a], c + h)
    return dict(centre=tuple((lo[a] + hi[a]) / 2 for a in range(3)) if geo else None,
                half=tuple((hi[a] - lo[a]) / 2 for a in range(3)) if geo else None, nodes=n, geo=geo,
                hooks=sum(1 for x in names if re.match(r"(window_)?hook", x)), lockable=any("lockpick" in x for x in names),
                rig=sum(1 for x in names if re.search(r"pelvis|spine|thigh|calf|forearm|clavicle", x)),
                collision=_ptr(b, 0x30) is not None)

def read_meshes(game):
    """{normalised name: dict(raw, packs, skins, surface, + body())} over every pack; the first pack that has a mesh gives its data"""
    out = {}
    for p in pack_paths(game):
        pk = Pack(p)
        short = re.sub(r"_pc$", "", os.path.splitext(os.path.basename(p))[0], flags=re.I)
        for raw, d in pk.meshes():
            k = norm_mesh(raw)
            if k in out:
                if short not in out[k]["packs"]: out[k]["packs"].append(short)
                for s in skins(d[0x12])[0]:   # a DLC pack's copy may carry more skins
                    if s.lower() not in (x.lower() for x in out[k]["skins"]): out[k]["skins"].append(s)
                continue
            sk, surf = skins(d[0x12])
            out[k] = dict(body(d[0x10]), raw=raw, packs=[short], skins=sk, surface=surf)
    return out
