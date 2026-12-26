# mapfile.py - reads what a map places: <map>.sobj (static SIMPLE OBJECTS) and <map>.exp (class objects). Pure parsers: bytes in, rows out.
#
# .sobj ("SO18"; one old menu map is "SO15"): u32 header [1] type table offset, [2] instance offset, [4] type bounds offset, [7] instance
#   count, [9] type count. A type: u16 length + mesh, u16 length + skin, 28 bytes, u16 length + node name, u16 SURFACE ID. Its bounds
#   (48 bytes): centre (3 floats), radius, half size (3 floats), view distances. An instance (48 bytes): position +0, scale +12,
#   rotation +24 (quaternion, 4 x i16 / 32767), type index +34 (u16).
# .exp: nested chunks, each u16 tag + u32 size + data; the whole file is one chunk. Tag 0x76 = one object, with the chunks 0x77 class name,
#   0xDF world matrix (3 rows x 4, column 4 = position), 0x14 id, 0x16 name, 0xA7 preset ("Type;fridge_a" or "Visual;X;Behaviour;Y"),
#   0x89 its child objects (u32 id + u16 each), 0x79 the fields (u8 type, u16 length + name, u32 size, value; 0xFF ends them).
import collections, struct

Type = collections.namedtuple("Type", "mesh skin node surface centre half")          # centre / half: None when the file has no bounds
Inst = collections.namedtuple("Inst", "pos scale quat type")
Obj = collections.namedtuple("Obj", "cls id name preset fields matrix children")

def _text(b, o):
    n, = struct.unpack_from("<H", b, o)
    return b[o + 2:o + 2 + n].decode("latin1"), o + 2 + n

def read_sobj(b):
    """(types, instances) of one .sobj"""
    h = struct.unpack_from("<22I", b, 0)
    magic = b[:4]
    if magic == b"SO18": tOff, iOff, bOff, nInst, nTypes = h[1], h[2], h[4], h[7], h[9]
    elif magic == b"SO15": tOff, iOff, bOff, nInst, nTypes = h[1], h[2], None, h[10], h[13]
    else: raise ValueError("not a simple-object file: %r" % magic)
    raw, o = [], tOff
    for _ in range(nTypes):
        mesh, o = _text(b, o)
        skin, o = _text(b, o)
        node, o = _text(b, o + 28)
        surf, = struct.unpack_from("<H", b, o)
        o += 2
        if magic == b"SO15": o += _so15_tail(b, o, iOff)
        raw.append((mesh, skin, node, surf))
    if o != iOff: raise ValueError("type table ends at %d, the instances start at %d" % (o, iOff))
    types = []
    for i, (mesh, skin, node, surf) in enumerate(raw):
        c = hs = None
        if bOff is not None:
            r = struct.unpack_from("<7f", b, bOff + 48 * i)
            c, hs = r[0:3], r[4:7]
        types.append(Type(mesh, skin, node, surf, c, hs))
    inst = []
    for i in range(nInst):
        o = iOff + 48 * i
        v = struct.unpack_from("<6f4h", b, o)
        t, = struct.unpack_from("<H", b, o + 34)
        if t >= nTypes: raise ValueError("instance %d names type %d of %d" % (i, t, nTypes))
        inst.append(Inst(v[0:3], v[3:6], tuple(x / 32767.0 for x in v[6:10]), t))
    return types, inst

def _so15_tail(b, o, end):
    """the old format keeps more bytes per type: up to the next type's name (a printable name ending in .msh) or the table's end"""
    k = b.find(b".msh", o, end)
    if k < 0: return end - o
    s = k
    while s > o and 32 < b[s - 1] < 127: s -= 1
    while s > o and struct.unpack_from("<H", b, s - 2)[0] != k + 4 - s: s += 1
    return s - 2 - o

def chunks(b, o, end):
    while o + 6 <= end:
        t, n = struct.unpack_from("<HI", b, o)
        if o + 6 + n > end: raise ValueError("chunk 0x%X at %d runs past its parent" % (t, o))
        yield t, o + 6, n
        o += 6 + n
    if o != end: raise ValueError("loose bytes at %d (parent ends at %d)" % (o, end))

def fields(b, o, n):
    end, out = o + n, []
    while o < end:
        t = b[o]; o += 1
        if t == 0xFF: break
        k, o = _text(b, o)
        s, = struct.unpack_from("<I", b, o)
        v = b[o + 4:o + 4 + s]; o += 4 + s
        if t in (12, 26, 31) and s >= 2: v = _text(v, 0)[0]
        out.append((k, v))
    if o != end: raise ValueError("object fields end at %d, not %d" % (o, end))
    return out

def read_exp(b):
    """every class object of one .exp"""
    _, n = struct.unpack_from("<HI", b, 0)
    if 6 + n != len(b): raise ValueError("the root chunk is %d bytes, the file %d" % (n, len(b)))
    for t, o, n in chunks(b, 6, 6 + n):
        if t != 0x76: continue
        d = {}
        for t2, o2, n2 in chunks(b, o, o + n): d.setdefault(t2, (o2, n2))
        kids = ()
        if 0x89 in d:
            o2, n2 = d[0x89]
            kids = tuple(struct.unpack_from("<I", b, o2 + 6 * i)[0] for i in range(n2 // 6))
        yield Obj(_text(b, d[0x77][0])[0], struct.unpack_from("<I", b, d[0x14][0])[0], _text(b, d[0x16][0])[0],
                  _text(b, d[0xA7][0])[0] if 0xA7 in d else "", fields(b, *d[0x79]), struct.unpack_from("<12f", b, d[0xDF][0]), kids)
