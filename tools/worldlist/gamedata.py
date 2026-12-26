# gamedata.py - everything the WORLD LIST reads from the installed game's paks: which script names a mesh, the static -> object swap list,
# the mesh -> physics preset map, the class presets, the maps, the inventory items and their English names. READ-ONLY on the game folder.
# The parsers of tools/propphys and tools/weaponphys are imported, never edited.
import collections, os, re, struct, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
for p in ("propphys", "weaponphys", "physdata"): sys.path.insert(0, os.path.join(ROOT, "tools", p))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import gen_propphys as PP     # noqa: E402
import gen_weaponphys as WP   # noqa: E402
import mapfile                # noqa: E402
from meshfile import norm_mesh  # noqa: E402

TEXT = (".scr", ".def", ".pre", ".chs", ".loot", ".xml", ".phx", ".ppfx", ".ini", ".gameconfig")
MSH = re.compile(r'([A-Za-z0-9_\-\.#\+][A-Za-z0-9_\-\.#\+ ]*)\.msh', re.I)

def is_map_pak(name):
    """Data_ride.pak, Data_horror.pak ...: one bonus map's own copies; they are loaded for that map only and do not replace the base game's"""
    return name.lower().startswith("data_")

class Game:
    def __init__(self, game):
        self.game = game
        self.paks = PP.pak_list(game)
        self.files = {}     # path -> (pak, text): the copy that wins (a later pak's; a bonus map's pak only adds)
        self.copies = []    # (pak, path, text) of every inventory script copy
        self.maps = {}      # map -> dict(pak, types, inst, objs)
        self.names = collections.defaultdict(set)    # mesh -> the files that name it: every copy in every pak, replaced ones too
        for p in self.paks:
            pak = os.path.basename(p)
            with zipfile.ZipFile(p) as z:
                for i in z.infolist():
                    n = i.filename.lower().replace("\\", "/")
                    ext = os.path.splitext(n)[1]
                    if n.startswith("data/maps/") and ext in (".sobj", ".exp"):
                        m = self.maps.setdefault(n.split("/")[2], dict(pak=pak, types=[], inst=[], objs=[]))
                        if ext == ".sobj": m["types"], m["inst"] = mapfile.read_sobj(z.read(i))
                        else: m["objs"] = list(mapfile.read_exp(z.read(i)))
                    elif ext in TEXT:
                        t = z.read(i).decode("latin1")
                        if ".msh" in t.lower():
                            kind = "map:" + ext[1:] if n.startswith("data/maps/") else os.path.basename(n)
                            for m in MSH.findall(t): self.names[norm_mesh(m)].add(kind)
                        if "scripts/inventory/" in n: self.copies.append((pak, n, t))
                        if n in self.files and is_map_pak(pak): continue
                        self.files[n] = (pak, t)
                    elif ext in (".dat", ".osc", ".bel", ".startprop", ".pci"):
                        for m in re.findall(rb"[A-Za-z0-9_\-#]+\.msh", z.read(i), re.I): self.names[norm_mesh(m.decode("latin1"))].add(ext[1:])

    def glob(self, rx):
        r = re.compile(rx)
        return sorted((n, v[0], v[1]) for n, v in self.files.items() if r.search(n))

    # -------------------------------------------------------------- static -> object swaps (DynamicObjectsManager)
    def swaps(self):
        """[dict(mesh, skin, cls, reason, where, replace, preset)]: the game's declarations. INCLUDES the container lists
        (scripts/inventory/dynamic_objects_containers*.scr, imported by the settings files), which gen_propphys.parse_dynobj does not read."""
        reasons = {}
        for _, _, t in self.glob(r"dynamic_objects_reason\.def$"):
            reasons.update((a, int(b)) for a, b in re.findall(r"export\s+int\s+(\w+)\s*=\s*(\d+)", t))
        out = []
        for n, pak, raw in self.glob(r"dynamic_objects_(settings|containers)\w*\.scr$"):
            where = "every map" if n.endswith(("_common.scr", "containers.scr")) else "The Following" if "wasteland" in n else "gaas_slums (a map that is not installed)"
            if "testmap" in n: continue
            for sub, args in re.findall(r"\buse\s+(Declare\w*)\s*\(([^)]*)\)", PP.strip_comments(raw)):
                a = {k: v.strip() for k, v in re.findall(r'(\w+)\s*=\s*("[^"]*"|[^,]+)', args)}
                cls, dflt = PP.DYN_SUBS[sub]
                if cls is None: cls = a.get("class", '""').strip('"')
                r = 0
                for tok in a.get("reason", dflt).split("|"):
                    tok = tok.strip()
                    r |= int(tok) if tok.isdigit() else reasons[tok]
                mesh = norm_mesh(a.get("mesh", '""'))
                if not mesh: continue
                # DeclareMeshSkins ignores its skin argument (dynamic_objects_syntax.def has no such parameter): every skin
                skin = "" if sub.startswith("DeclareMeshSkins") else a.get("skin", '""').strip('"')
                out.append(dict(mesh=mesh, skin=skin.lower(), cls=cls, reason=r, where=where, file=os.path.basename(n),
                                replace=norm_mesh(a.get("mesh_replacement", '""')), preset=a.get("preset", '""').strip('"')))
        return out

    def ours(self):
        """our clutter list: [(mesh as written, skin as written)]"""
        with open(os.path.join(ROOT, "tools", "propphys", "clutter", "dlvr_clutter.scr"), encoding="utf-8") as f: t = f.read()
        return re.findall(r'use DeclarePhysics\(mesh = "([^"]+)", skin = "([^"]*)"', t)

    # -------------------------------------------------------------- mesh -> physics preset (.chs), exact
    def chunk_roots(self):
        """{(mesh, skin or ""): preset} from chunk_objects_settings*.scr: ChunkRoot(mesh, skin, preset.chs) - the game's own map"""
        out = {}
        for n, pak, t in self.glob(r"chunk_objects_settings\w*\.scr$"):
            for m, s, c in re.findall(r'ChunkRoot\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*"([^"]+)"', PP.strip_comments(t)):
                out.setdefault((norm_mesh(m), s.lower()), os.path.splitext(c.lower())[0])
        return out

    def presets(self):
        scripts = {n: v for n, v in self.files.items() if "scripts/destroyableobjects/" in n or "scripts/dynamicobjects/" in n}
        return PP.parse_presets(scripts)[0]

    # -------------------------------------------------------------- the presets of placed classes (a door's mesh is in its preset)
    def class_presets(self):
        """{class lower: {preset lower: {field: value}}}"""
        out = {}
        for n, pak, t in self.glob(r"presets/[^/]+\.pre$"):
            cls = os.path.basename(n)[:-4].replace("__", "::")
            d = out.setdefault(cls, {})
            t = PP.strip_comments(t)
            for m in re.finditer(r'Preset\(\s*"([^"]+)"\s*\)', t):
                b, _ = PP.block(t, m.end())
                d[m.group(1).lower()] = dict(re.findall(r'SetField\(\s*"([^"]+)"\s*,\s*"([^"]*)"', b))
        return out

    # -------------------------------------------------------------- items
    def items(self):
        """[item] (weaponphys' parser). The same file in two paks: the later pak's copy wins; a bonus map's own copy only adds what is missing"""
        last = {}
        for pak, n, t in self.copies:
            if not is_map_pak(pak): last[n] = (pak, t)
        files = {}
        for k, (n, (pak, t)) in enumerate(sorted(last.items())): files[(0, k, n)] = (pak, t)
        for k, (pak, n, t) in enumerate(c for c in self.copies if is_map_pak(c[0])): files[(1, k, n)] = (pak, t)
        rows = WP.parse_items({(a * 100000 + k, n): v for (a, k, n), v in files.items() if n.endswith(".scr")})
        where = {}
        for key in sorted(files):
            if not key[2].endswith(".scr"): continue
            for m in WP.ITEM_RE.finditer(re.sub(r"/\*.*?\*/", "", files[key][1], flags=re.S)): where.setdefault(m.group(1), files[key][0])
        for r in rows: r["pak"] = where.get(r["name"], "?")
        return rows

    def carriables(self):
        out = []
        for n, pak, t in self.glob(r"inventory/carriableobjects\.xml$"):
            t = re.sub(r"<!--.*?-->", "", t, flags=re.S)
            for i, b in re.findall(r'<item id="([^"]+)">(.*?)</item>', t, re.S):
                out.append(dict(name=i, pak=pak, f=dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', b))))
        return out

    def texts(self):
        """{key lower: English text} (DataEn.pak, common_texts_all.bin: u32 1, u32 count, then u16 length + key, u16 length + UTF-16)"""
        out = {}
        p = os.path.join(self.game, "DW", "DataEn.pak")
        if not os.path.isfile(p): return out
        with zipfile.ZipFile(p) as z:
            for n in sorted(z.namelist()):
                if not re.search(r"texts_(all|pc)\.bin$", n.lower()): continue
                b = z.read(n)
                count, o = struct.unpack_from("<I", b, 4)[0], 8
                for _ in range(count):
                    k, = struct.unpack_from("<H", b, o)
                    key = b[o + 2:o + 2 + k].decode("latin1"); o += 2 + k
                    v, = struct.unpack_from("<H", b, o)
                    out.setdefault(key.lower(), b[o + 2:o + 2 + 2 * v].decode("utf-16-le", "replace")); o += 2 + 2 * v
        return out
