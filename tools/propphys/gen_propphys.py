#!/usr/bin/env python3
# gen_propphys.py - builds the PHYSICAL PROP INVENTORY (src/ovr2xr/propphys_table.inc + docs/prop-physics-inventory.md).
#
#   python tools/propphys/gen_propphys.py --game "D:/Steam/steamapps/common/Dying Light" [--logs <log zip or folder> ...]
#
# Inputs, all READ-ONLY (charter rule 5 - nothing is written to the game folder and none of its files are copied into the repo):
#   - the game's PROP PRESETS from the installed paks (DW/Data0-3.pak, then every DW_DLC*/*.pak; a later pak's copy wins):
#       data/scripts/destroyableobjects/*.chs + chunkscripts/*.chs, data/scripts/dynamicobjects/*.chs (density, physics config, mass,
#       chunks, health, sounds), chunk_objects_syntax.def (the named densities), data/odephysics/single/*.phx (the physics configs);
#   - every MESH name in the game's resource packs (DW*/Data/*.rpack, RP6L file table, type 0x10) and the pack it ships in;
#   - each map's placed meshes (data/maps/<map>/<map>.sobj in the paks): where a mesh is used;
#   - PLAY HARVEST: tools/propphys/seen_props.tsv (committed) plus any --logs given - every '[PROPINDEX] + <class> <ptr> '<mesh>''
#     line of a test log is a mesh the prop index met as a real physics object;
#   - tools/propphys/propphys_data.py - the authored physics (materials, families, parts, real masses with sources).
# Output is deterministic (sorted); the generated files say "do not edit".
import argparse, glob, io, os, re, struct, subprocess, sys, zipfile, zlib, collections

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import propphys_data as D  # noqa: E402

SURF = ["Unknown", "Flexible", "Fire", "Water", "Snow", "Sand", "Gravel", "Grass", "Ground", "Mud", "Flesh", "Rubber", "Wood", "Plastic",
        "Tarmac", "Glass", "Ice", "Metal", "Stone"]   # = gen_weaponphys.py's SURF (data/enums/surface_id.def order)

# ------------------------------------------------------------------ the paks
def pak_list(game):
    paks = [os.path.join(game, "DW", n) for n in ("Data0.pak", "Data1.pak", "Data2.pak", "Data3.pak")]
    paks = [p for p in paks if os.path.isfile(p)]
    for d in sorted(glob.glob(os.path.join(game, "DW_DLC*"))):
        paks += sorted(glob.glob(os.path.join(d, "*.pak")))
    return paks

def read_paks(game):
    """script texts (later pak wins), each map's .sobj mesh counts and its static (simple object) mesh-skin types"""
    scripts, sobj, stypes = {}, {}, {}
    for p in pak_list(game):
        try:
            z = zipfile.ZipFile(p)
        except (zipfile.BadZipFile, OSError):
            continue
        for n in z.namelist():
            ln = n.lower().replace("\\", "/")
            if (("scripts/destroyableobjects/" in ln or "scripts/dynamicobjects/" in ln) and ln.endswith((".chs", ".def"))) or \
               ("scripts/dynamicobjects/" in ln and ln.endswith(".scr")) or \
               re.search(r"chunk_objects_settings\w*\.scr$", ln) or ("odephysics/single/" in ln and ln.endswith(".phx")):
                scripts[ln] = (os.path.basename(p), z.read(n).decode("latin1"))
            elif ln.startswith("data/maps/") and ln.endswith(".sobj"):
                b = z.read(n)
                sobj[ln.split("/")[2]] = (os.path.basename(p), sobj_meshes(b))
                stypes[ln.split("/")[2]] = sobj_types(b)
    return scripts, sobj, stypes

SOBJ_RE = re.compile(rb'([\x01-\x7f])\x00([A-Za-z0-9_\-\.]{1,120}?\.msh)')
def sobj_meshes(b):
    c = collections.Counter()
    for m in SOBJ_RE.finditer(b):
        name = m.group(2)
        if len(name) == m.group(1)[0]:
            c[norm_mesh(name.decode("latin1"))] += 1
    return c

# The .sobj's mesh-skin records (u16 length + mesh name, u16 length + skin name): the level's SIMPLE OBJECT types - static instanced
# meshes the game draws and collides with but never moves, unless its DynamicObjectsManager swaps one for a physics object (P2 research).
SOBJ_TYPE_RE = re.compile(rb'([\x01-\x7f])\x00([A-Za-z0-9_\-\.]{1,120}?\.msh)([\x01-\x40])\x00')
def sobj_types(b):
    """{(normalised mesh, lower-case skin): (the mesh as written, the skin as written)}"""
    out = {}
    for m in SOBJ_TYPE_RE.finditer(b):
        name, sl = m.group(2), m.group(3)[0]
        if len(name) != m.group(1)[0]: continue
        skin = b[m.end():m.end() + sl]
        if len(skin) == sl and re.fullmatch(rb"[A-Za-z0-9_\-\. ]+", skin):
            raw, rs = name.decode("latin1"), skin.decode("latin1")
            out.setdefault((norm_mesh(raw), rs.lower()), (raw, rs))
    return out

# ------------------------------------------------------------------ the game's static -> physics swaps (DynamicObjectsManager)
# data/scripts/dynamicobjects/dynamic_objects_settings*.scr: `use DeclareX(mesh = "..", skin = "..", reason = ..)` - when one of the
# reasons happens to a placed static copy of that mesh + skin (a shot, the player walking into it, an AI, a vehicle, melee, a blast), the
# game hides the static copy and spawns the class named here in its place (ReplaceStaticByPtr). Skin "" = any skin.
DYN_SUBS = {   # dynamic_objects_syntax.def: sub -> (class, default reason name)
    "DeclarePhysics": ("PhysicsObject", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareDestroyable": ("DestroyableObject", "DYNOBJ_REASON_ALL_NO_AI"),
    "DeclareDestroyablePhysics": ("DestroyablePhysicsObject", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareChunk": ("ChunkObject", "DYNOBJ_REASON_ALL_NO_AI"),
    "DeclareBreakingWindow": ("BreakingWindow", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareMeshContainer": ("Container", "DYNOBJ_REASON_ALL_NO_AI"),
    "DeclareMeshComplexContainer": ("ComplexContainer", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareMeshComplexContainerExclude": ("ComplexContainer", "NEVER_DYNAMIC"),
    "DeclareMeshItemSpawner": ("ItemSpawner", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareMeshItemSpawnerRandom": ("ItemSpawnerRandom", "DYNOBJ_REASON_ALL_NO_AI"),
    "DeclareMeshLadder": ("LadderDI", "DYNOBJ_REASON_ALL_NO_AI"), "DeclareMeshClimbingPole": ("LadderDI", "DYNOBJ_REASON_ALL_NO_AI"),
    "DeclareMeshLadderExclude": ("LadderDI", "NEVER_DYNAMIC"), "DeclareMeshSpikes": ("Spikes", "DYNOBJ_REASON_ALL"),
    "Declare": (None, "DYNOBJ_REASON_ALL"), "DeclareWithPreset": (None, "DYNOBJ_REASON_ALL"),
    "DeclareMeshSkins": (None, "DYNOBJ_REASON_ALL_NO_AI"), "DeclareMeshSkinsWithPreset": (None, "DYNOBJ_REASON_ALL_NO_AI"),
}
DYN_REASON_BITS = ["shot", "player", "vehicle", "envtarget", "melee", "explosion", "", "ai", "armored", "spawn"]   # bit i = 1 << i

def parse_dynobj(scripts):
    """[(mesh, skin, cls, reason, scope)] - scope 0 = every level (common default()), 1 = only the levels of extra_levels()"""
    reasons = {}
    for path, (_, t) in scripts.items():
        if path.endswith("dynamic_objects_reason.def"):
            for m in re.finditer(r"export\s+int\s+(\w+)\s*=\s*(\d+)", t): reasons[m.group(1)] = int(m.group(2))
    def reason_of(expr):
        v = 0
        for tok in expr.split("|"):
            tok = tok.strip()
            if tok.isdigit(): v |= int(tok)
            elif tok in reasons: v |= reasons[tok]
            else: raise SystemExit("dynamic objects: unknown reason %r" % tok)
        return v
    rows, unknown = {}, set()   # scope 2 rows (OUR clutter declarations) are added by clutter_rows()
    for path, (_, raw) in sorted(scripts.items()):
        if "scripts/dynamicobjects/dynamic_objects_settings" not in path or not path.endswith(".scr"): continue
        scope = 0 if path.endswith("_common.scr") else 1
        for m in re.finditer(r"\buse\s+(Declare\w*)\s*\(([^)]*)\)", strip_comments(raw)):
            sub, args = m.group(1), dict((k, v.strip()) for k, v in re.findall(r"(\w+)\s*=\s*(\"[^\"]*\"|[^,]+)", m.group(2)))
            if sub not in DYN_SUBS: unknown.add(sub); continue
            cls, dflt = DYN_SUBS[sub]
            cls = args.get("class", '"%s"' % cls).strip('"') if cls is None else cls
            mesh = norm_mesh(args.get("mesh", '""').strip('"'))
            skin = args.get("skin", '""').strip('"').lower() if not sub.startswith("DeclareMesh") or "skin" in args else ""
            if not mesh: continue
            key = (mesh, skin, scope)
            if key not in rows or scope:   # a map's own list wins over the common one
                rows[key] = (mesh, skin, cls, reason_of(args.get("reason", dflt)), scope)
    if unknown: raise SystemExit("dynamic objects: unknown declare subs %s - add them to DYN_SUBS" % sorted(unknown))
    return sorted(rows.values())

def extra_levels(scripts):
    """the levels that load the lists of scope 1: gamedll loads dynamic_objects_settings_<level>.scr when it exists, else dynamic_objects_settings.scr"""
    out = []
    for path in scripts:
        m = re.search(r"/dynamic_objects_settings_(\w+)\.scr$", path)
        if m and m.group(1) != "common": out.append(m.group(1))
    return sorted(out)

def reason_names(r):
    return "never" if r == 0 else "|".join(n for i, n in enumerate(DYN_REASON_BITS) if n and r & (1 << i))

def norm_mesh(m):
    m = m.strip().strip('"').lower().replace("\\", "/").split("/")[-1]
    while m.endswith(".msh"): m = m[:-4]
    return m

# ------------------------------------------------------------------ the game's prop presets (.chs)
def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return "\n".join(l.split("//")[0] for l in t.split("\n"))

def parse_constants(scripts):
    k = {}
    for path, (_, t) in scripts.items():
        if path.endswith(".def"):
            for m in re.finditer(r"export\s+float\s+(\w+)\s*=\s*([-0-9.]+)", t): k[m.group(1)] = float(m.group(2))
    return k

def block(t, start):
    i = t.find("{", start)
    if i < 0: return "", start
    depth, j = 0, i
    while j < len(t):
        if t[j] == "{": depth += 1
        elif t[j] == "}":
            depth -= 1
            if depth == 0: return t[i + 1:j], j
        j += 1
    return t[i + 1:], len(t)

def val(t, key, consts):
    m = re.search(r"\b" + key + r"\(\s*([^)]*?)\s*\)", t)
    if not m: return None
    v = m.group(1).strip().strip('"')
    if v in consts: return consts[v]
    try: return float(v)
    except ValueError: return v

def parse_presets(scripts):
    consts = parse_constants(scripts)
    out = {}
    for path, (pak, raw) in sorted(scripts.items()):
        if not path.endswith(".chs"): continue
        t = strip_comments(raw)
        name = os.path.splitext(os.path.basename(path))[0]
        m = re.search(r"sub\s+main\s*\(\s*\)", t)
        main, _ = block(t, m.end()) if m else (t, 0)
        top = re.sub(r'Chunk\(.*', "", main, flags=re.S)   # the object's own settings come before its chunks
        chunks = re.findall(r'Chunk\(\s*"([^"]*)"\s*,\s*"([^"]*)"', main)
        dens, mass = val(top, "Density", consts), val(top, "Mass", consts)
        out[name] = dict(name=name, pak=pak, src=path.split("data/scripts/")[-1],
                         density=dens if isinstance(dens, float) else None,
                         mass=mass if isinstance(mass, float) else None,
                         phx=(val(top, "PhysicsScript", consts) or ""), health=val(top, "Health", consts),
                         chunks=len(chunks), chunkCls=sorted(set(c[1] for c in chunks)),
                         sound=(val(top, "CollisionSound", consts) or ""), joint=bool(re.search(r"JointToTerrain\(\s*true", top)))
    return out, consts

# ------------------------------------------------------------------ meshes in the resource packs (RP6L)
def rpack_meshes(path):
    with open(path, "rb") as f:
        head = f.read(36)
        if len(head) < 36 or head[:4] != b"RP6L": return []
        _, ver, flags, nParts, nSec, nFiles, fnSize, nFn, blk = struct.unpack("<4s8I", head)
        f.seek(36 + 20 * nSec + 16 * nParts)
        files = [struct.unpack("<4BII", f.read(12)) for _ in range(nFiles)]
        offs = struct.unpack("<%dI" % nFn, f.read(4 * nFn))
        names = f.read(fnSize)
    out = []
    for i, fl in enumerate(files):
        if fl[2] != 0x10: continue   # 0x10 = mesh (0x20 texture, 0x40 animation, 0x42 animation set)
        s = offs[i]
        out.append(norm_mesh(names[s:names.index(b"\0", s)].decode("latin1")))
    return out

def read_rpacks(game):
    meshes = collections.defaultdict(set)
    for p in sorted(glob.glob(os.path.join(game, "DW*", "Data", "*.rpack"))):
        for m in rpack_meshes(p):
            meshes[m].add(os.path.relpath(p, game).replace("\\", "/"))
    return meshes

# ------------------------------------------------------------------ play harvest (check_log.py owns seen_props.tsv)
import check_log  # noqa: E402

def load_table_meshes(path=None):
    """{mesh: family key or None} from the generated table on disk (check_log.py's matcher)"""
    t = open(path or os.path.join(ROOT, "src", "ovr2xr", "propphys_table.inc"), encoding="utf-8").read()
    fams = re.findall(r'^\s+\{ "(\w+)", "', t.split("kPpFamilies[]")[1].split("};")[0], re.M)
    rows = re.findall(r'\{ "([^"]+)", (-?\d+), -?\d+, \d+, \d+ \}', t.split("kPpMeshes[]")[1])
    return {m: (fams[int(f)] if int(f) >= 0 else None) for m, f in rows}

# ------------------------------------------------------------------ matching (= propphys_logic.h HasToken / the token order)
def has_token(name, key):
    name = name.lower()
    n, k = len(name), len(key)
    for s in range(n):
        if s and not (name[s - 1] == "_" or name[s - 1].isdigit()): continue
        if name.startswith(key, s):
            e = s + k
            if e == n or name[e] in "_." or name[e].isdigit(): return True
    return False

def token_order():
    rows = []
    for fi, (key, f) in enumerate(D.FAMILIES.items()):
        for t in f["tokens"]:
            rows.append((t, key, fi))
    # the most specific token first: more words, then longer, then the family's order in the data file
    rows.sort(key=lambda r: (-r[0].count("_"), -len(r[0]), r[2], r[0]))
    seen, out = set(), []
    for t, key, fi in rows:
        if t in seen: raise SystemExit("token '%s' is in two families" % t)
        seen.add(t)
        out.append((t, key))
    return out

def family_of(mesh, tokens):
    if mesh in D.MESH_PINS: return D.MESH_PINS[mesh][0], "(pinned)"
    for t, key in tokens:
        if has_token(mesh, t): return key, t
    return None, None

# never props (other code owns them, or they are not objects): limbs and gore (bodygrab), weapons (WEAPONS), characters, effects
EXCLUDE_PREFIX = ("wn_", "wl_", "zombie", "player", "npc", "body_remains", "survivor", "bandit", "volatile", "biter", "viral", "goon",
                  "toad", "bomber", "screamer", "demolisher", "night_hunter", "anm_", "cin_", "fx_", "decal", "helper", "dummy", "marker",
                  "barrier_sphere", "light_", "dynamiclight", "lod_", "m_fpp", "fpp_", "tpp_")
# the candidate pool: a mesh is "prop-like" when one of its words is an object word (every family token's words + these) and none is
# an architecture word
EXTRA_WORDS = {"box", "crate", "barrel", "chair", "table", "bottle", "can", "bucket", "lamp", "sign", "tire", "tyre", "pallet", "bag",
               "sack", "basket", "toy", "book", "books", "cup", "plate", "pot", "vase", "radio", "tv", "monitor", "computer", "fan",
               "cart", "trolley", "bike", "bicycle", "ladder", "cone", "brick", "plank", "pipe", "bench", "stool", "shelf", "cabinet",
               "drawer", "fridge", "microwave", "stove", "mattress", "pillow", "suitcase", "luggage", "toolbox", "canister", "tank",
               "jerry", "extinguisher", "generator", "battery", "helmet", "skull", "clock", "frame", "candle", "lantern", "kettle", "pan",
               "mug", "jar", "carton", "cardboard", "trash", "garbage", "bin", "dumpster", "hay", "log", "pumpkin", "cooler", "phone",
               "keyboard", "speaker", "typewriter", "guitar", "statue", "bust", "binoculars", "rug", "carpet", "hookah", "tarp", "sandbag"}
ARCH_WORDS = {"wall", "walls", "roof", "floor", "ceiling", "building", "house", "stairs", "stair", "window", "terrain", "tree",
              "foliage", "grass", "bush", "plant", "rock", "cliff", "road", "street", "pave", "pavement", "bridge", "tunnel", "sewer",
              "pillar", "column", "beam", "girder", "facade", "fronts", "balcony", "railing", "rail", "catwalk", "scaffolding", "arc",
              "chimney", "antenna", "billboard", "poster", "graffiti", "highrise", "hangar", "tower", "slope", "ramp", "kerb", "curb",
              "fence", "gate", "door", "shop", "stall", "awning", "canopy", "pipes", "cable", "cables", "wires", "ivy", "horizon",
              "water", "sky", "cloud", "clouds", "light", "projector", "proj", "interior", "int", "ext", "part", "parts", "detail",
              "details", "destr", "debris", "rubble", "chunk", "chunks", "shadow", "clip", "collision", "nav", "blocker", "barricade",
              "car", "van", "truck", "bus", "sedan", "ve", "tram", "boat", "ship", "barge", "heli", "plane", "tracks", "chandelier",
              "hanging", "ceil", "lofter", "buildterrain", "staircase", "elevator", "flowerbed", "magic", "trigger", "anim", "lod",
              "lods", "plg", "raise", "skew", "baldachain", "grating", "advertising", "neon", "cork", "monument", "highway", "stand",
              "tripod", "pole", "decal", "flag"}

def words(m): return [w for w in re.split(r"[_\-\.]+|\d+", m) if w]

def never_prop(m):
    """a door (NEVER_WORDS) or a broken piece ('crate_destr_a#05': a chunk of a breakable - never the whole family) is no prop of its own"""
    return "#" in m or any(w in D.NEVER_WORDS for w in words(m))

def prop_like(m, famWords):
    if m.startswith(EXCLUDE_PREFIX) or never_prop(m): return False
    ws = words(m)
    if any(w in ARCH_WORDS for w in ws): return False
    return any(w in famWords or w in EXTRA_WORDS for w in ws)

# ------------------------------------------------------------------ materials
def _git_show(spec):
    try:
        return subprocess.run(["git", "-C", ROOT, "show", spec], capture_output=True, text=True, timeout=30).stdout
    except Exception:
        return ""

def _rows(txt, name):
    m = re.search(r"^%s = \[.*?^\]" % name, txt, flags=re.S | re.M)
    if not m: return {}
    ns = {}
    exec(m.group(0), ns)   # a list literal of tuples from our own repo
    return {r[0]: r for r in ns[name]}

def check_shared_materials():
    """Our materials must equal the shared list's. Where it lives (plan P1.4): MAIN's joined tools/physdata/materials.py (this worktree, then
    branch blend-1.2), else the weapons list on branch physics-weapons. Every row with a name in both must be identical, and every weapons
    row must be in SHARED_MATERIALS. Never edited here."""
    ours = {r[0]: r for r in list(D.SHARED_MATERIALS) + list(D.PROP_MATERIALS)}
    local = os.path.join(ROOT, "tools", "physdata", "materials.py")
    sources = []
    if os.path.isfile(local): sources.append(("tools/physdata/materials.py", open(local, encoding="utf-8").read()))
    sources.append(("blend-1.2:tools/physdata/materials.py", _git_show("blend-1.2:tools/physdata/materials.py")))
    sources.append(("physics-weapons:tools/weaponphys/materials_weapons.py", _git_show("physics-weapons:tools/weaponphys/materials_weapons.py")))
    sources.append(("physics-weapons:tools/weaponphys/weaponphys_data.py", _git_show("physics-weapons:tools/weaponphys/weaponphys_data.py")))
    for where, txt in sources:
        if not txt: continue
        theirs = {}
        for name in ("MATERIALS", "SHARED_MATERIALS", "WEAPON_MATERIALS", "PROP_MATERIALS"): theirs.update(_rows(txt, name))
        if not theirs: continue
        for n, r in theirs.items():
            if n in ours and tuple(ours[n][:9]) != tuple(r[:9]): raise SystemExit("material %s differs from %s" % (n, where))
        weapons = _rows(txt, "MATERIALS") if "weaponphys/" in where else {n: r for n, r in theirs.items() if n not in dict((x[0], x) for x in D.PROP_MATERIALS)}
        missing = [n for n in weapons if n not in {r[0] for r in D.SHARED_MATERIALS} and n not in ours]
        if missing: raise SystemExit("materials in %s missing here: %s" % (where, ", ".join(missing)))
        return "materials checked against %s: %d shared rows identical" % (where, sum(1 for n in theirs if n in ours))
    return "materials NOT checked (no tools/physdata/materials.py and no branch physics-weapons)"

def materials():
    rows = list(D.SHARED_MATERIALS) + list(D.PROP_MATERIALS)
    names = [r[0] for r in rows]
    dup = [n for n, c in collections.Counter(names).items() if c > 1]
    if dup: raise SystemExit("material name used twice: %s" % dup)
    return rows

def kg_for(f, size):
    """= propphys_logic.h KgFor: the family's weight, scaled by the mesh's box (x0.4..x2.5) when the family gives a real one's volume"""
    v = size[0] * size[1] * size[2]
    return f["kg"] * (min(2.5, max(0.4, v / f["refVol"])) if f["refVol"] > 0 and v > 1e-6 else 1.0)

# ------------------------------------------------------------------ the approved clutter list
APPROVED = os.path.join(HERE, "clutter", "approved.tsv")
def approved_clutter(path=APPROVED):
    """[(mesh as written, skin as written, family in the comment, maps, its own reason or None)] in the file's order: the only lines dlvr_clutter.scr may
    hold. A line with its own reason is for every map but The Following"""
    out = []
    for n, l in enumerate(open(path, encoding="utf-8").read().splitlines(), 1):
        if not l.strip() or l.startswith("#"): continue
        c = l.split("\t")
        if len(c) not in (4, 5) or not all(x.isdigit() for x in c[3:]): raise SystemExit("approved.tsv line %d: 4 or 5 columns expected" % n)
        out.append((c[0], c[1], c[2], int(c[3]), int(c[4]) if len(c) == 5 else None))
    keys = [(norm_mesh(r[0]), r[1].lower()) for r in out]
    if len(set(keys)) != len(keys): raise SystemExit("approved.tsv names a pair twice")
    return out

# ------------------------------------------------------------------ the game's own mesh -> preset map
CHUNK_ROOT_RE = re.compile(r'ChunkRoot\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*"([^"]+)"')
def parse_chunk_roots(scripts):
    """{mesh: preset} from chunk_objects_settings*.scr, ChunkRoot(mesh, skin, preset.chs). The row for skin "" wins, else the first by name"""
    by = collections.defaultdict(dict)
    for path, (_, t) in sorted(scripts.items()):
        if not re.search(r"chunk_objects_settings\w*\.scr$", path): continue
        for m, s, c in CHUNK_ROOT_RE.findall(strip_comments(t)):
            by[norm_mesh(m)].setdefault(s.lower(), os.path.splitext(c.lower().split("/")[-1])[0])
    return {m: d.get("", d[min(d)]) for m, d in by.items()}

# ------------------------------------------------------------------ emit
def ff(x):
    s = ("%.4f" % x).rstrip("0").rstrip(".")
    if "." not in s: s += ".0"
    return s + "f"

def cstr(s): return '"' + s.replace("\\", "\\\\").replace('"', "'") + '"'

def flag_expr(flags, prefix="kPF_"):
    return " | ".join("::dlvr::propphys::" + prefix + f for f in flags) if flags else "0"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=r"D:/Steam/steamapps/common/Dying Light")
    ap.add_argument("--logs", nargs="*", default=[], help="test log zips / folders / files to harvest first (check_log.py)")
    ap.add_argument("--check", action="store_true", help="write nothing; fail (exit 1) if the generated files are out of date")
    ap.add_argument("--out", default=os.path.join(ROOT, "src", "ovr2xr", "propphys_table.inc"))
    ap.add_argument("--doc", default=os.path.join(ROOT, "docs", "prop-physics-inventory.md"))
    a = ap.parse_args()

    shared = check_shared_materials()
    mats = materials()
    matIdx = {r[0]: i for i, r in enumerate(mats)}
    scripts, sobj, stypes = read_paks(a.game)
    presets, consts = parse_presets(scripts)
    dyn = parse_dynobj(scripts)
    rmeshes = read_rpacks(a.game)
    if a.logs and not a.check:
        check_log.harvest(a.logs, save=True)
    seen = check_log.load_seen()
    tokens = token_order()
    famKeys = list(D.FAMILIES)
    for m, (k, _) in D.MESH_PINS.items():
        if k not in D.FAMILIES: raise SystemExit("MESH_PINS: '%s' names no family '%s'" % (m, k))
    for (m, c), (k, _) in D.CLASS_PINS.items():
        if k not in D.FAMILIES: raise SystemExit("CLASS_PINS: '%s' / %s names no family '%s'" % (m, c, k))
    famIdx = {k: i for i, k in enumerate(famKeys)}
    famWords = set(w for f in D.FAMILIES.values() for t in f["tokens"] for w in words(t))

    # maps each mesh is placed in
    usedIn = collections.defaultdict(list)
    for mp in sorted(sobj):
        for m, c in sobj[mp][1].items(): usedIn[m].append(mp)

    # the game's preset for a mesh: its own ChunkRoot map and nothing else (c1: the guess by name was wrong or unfounded for 47 meshes)
    roots = parse_chunk_roots(scripts)
    if not roots: raise SystemExit("no ChunkRoot rows read - did the game's chunk_objects_settings*.scr move?")
    def preset_of(m):
        return roots.get(m) if roots.get(m) in presets else None
    # a mesh named like a preset stays in the table (its family may need it), with no preset
    pnames = sorted(presets, key=lambda n: -len(n))
    def named_like_preset(m):
        return any(m.startswith(n) and (len(m) == len(n) or m[len(n)] in "_0123456789") for n in pnames)

    # ---- the pools
    allMeshes = set(rmeshes) | set(usedIn)
    seenPool = {m for m, s in seen.items() if s["cls"] not in ("AIRelict", "AIRelictParticle", "DroppedItem") and not m.startswith("wn_")
                and not never_prop(m) and not s["cls"].startswith(tuple(D.NEVER_CLASSES)) and s["cls"] not in D.THROWN_CLASSES and s["cls"] not in D.LOOT_CLASSES}
    presetPool = {m for m in allMeshes if preset_of(m) and not m.startswith(EXCLUDE_PREFIX) and not never_prop(m)}
    likePool = {m for m in allMeshes if named_like_preset(m) and not m.startswith(EXCLUDE_PREFIX) and not never_prop(m)}
    candPool = {m for m in allMeshes if prop_like(m, famWords)} | seenPool | presetPool | likePool | {m for m in D.MESH_PINS if "#" in m and m in allMeshes}   # a pinned broken piece has its row
    rows = {}
    for m in sorted(candPool):
        key, tok = family_of(m, tokens)
        rows[m] = dict(mesh=m, fam=key, tok=tok, preset=preset_of(m), packs=sorted(rmeshes.get(m, ())), maps=usedIn.get(m, []),
                       seen=seen.get(m))

    def coverage(pool):
        n = len(pool)
        fam = sum(1 for m in pool if rows[m]["fam"])
        return n, fam, n - fam

    # ---- parts and families
    allParts, famRows = [], []
    for key in famKeys:
        f = D.FAMILIES[key]
        tot = sum(p["share"] for p in f["parts"]) or 1.0
        p0 = len(allParts)
        for p in f["parts"]:
            if p["mat"] not in matIdx: raise SystemExit("family %s part %s: unknown material %s" % (key, p["name"], p["mat"]))
            allParts.append(dict(p, share=p["share"] / tot))
        famRows.append((key, f, p0, len(f["parts"])))

    # ---- static clutter made physical (P3): our declarations for the clutter families' placed static copies the game does not swap
    clutter = {}
    for mp in sorted(stypes):
        for (m, sk), (raw, rs) in stypes[mp].items():
            r = rows.get(m)
            if not r or r["fam"] not in D.CLUTTER_FAMILIES or "#" in m: continue
            if any(wd in D.CLUTTER_SKIP_WORDS for wd in words(m)) or never_prop(m): continue
            if (m, sk.lower()) in D.CLUTTER_SKIP_PAIRS or (m, sk.lower()) in D.CLUTTER_RULED_OUT: continue
            if dyn_status(dyn, m, sk)[0] not in ("other skin", "not listed"): continue
            c = clutter.setdefault((m, sk), dict(raw=raw, skin=rs, fam=r["fam"], maps=set()))
            c["maps"].add(mp)
    # only the pairs MAIN approved are written: what the data would add or drop is printed, never applied
    approved = approved_clutter()
    wantedPairs = set(clutter)
    have = {(norm_mesh(m), sk.lower()) for m, sk, _, _, _ in approved}
    proposals = [("add", k) for k in sorted(wantedPairs - have)] + [("drop", k) for k in sorted(have - wantedPairs - set(D.CLUTTER_KEEP))]
    clutter = {(norm_mesh(m), sk.lower()): dict(raw=m, skin=sk, fam=f, nmaps=n, own=r) for m, sk, f, n, r in approved}   # in the file's order
    reasonOf = lambda c: D.CLUTTER_REASON if c["own"] is None else c["own"]
    clutterRows = [(m, sk, "PhysicsObject", reasonOf(clutter[(m, sk)]), 2) for (m, sk) in sorted(clutter)]
    # the table holds one row per mesh + skin, except LEVEL_SCOPED (MAIN, round 17): our own-reason line is not loaded in The Following, so there
    # the game's own any-skin row (scope 1) stays next to ours and is the true one. Any other overlap stops the generator.
    LEVEL_SCOPED = {"brick_a"}
    for m, sk in clutter:
        both = [r for r in dyn if r[0] == m and r[1] in ("", sk)]
        if both and (m not in LEVEL_SCOPED or clutter[(m, sk)]["own"] is None or any(r[4] != 1 or r[1] for r in both)):
            raise SystemExit("clutter: our row %s '%s' would shadow the game's %s - only a level-scoped own-reason row may" % (m, sk, both))
    dynAll = sorted(dyn + clutterRows)
    cl = io.StringIO(); cw = cl.write
    cw("// GENERATED by tools/propphys/gen_propphys.py from tools/propphys/propphys_data.py (CLUTTER_FAMILIES) - do not edit.\n"
       "// The Dying Light VR props: static clutter the game never swaps for a physics object (its dynamic_objects_settings*.scr names\n"
       "// neither the mesh nor this skin) becomes a PhysicsObject when shot, touched by the player, a vehicle, melee, a blast or an AI -\n"
       "// and on a hand's squeeze. tools/propphys/make_clutter.py adds `import \"dlvr_clutter.scr\"` and `use dlvr_clutter();` to the game's\n"
       "// settings files (their main()) at packaging - the way they import and use the common list. %d mesh-skin pairs, %d meshes.\n\n" % (len(clutter), len(set(m for m, _ in clutter))))
    cw("import \"dynamic_objects_syntax.def\"\n\nsub dlvr_clutter()\n{\n")
    def lines(own):
        for c in clutter.values():
            if (c["own"] is not None) != own: continue
            cw('    use DeclarePhysics(mesh = "%s", skin = "%s", reason = %d);   // %s, %d map%s\n' % (
                c["raw"], c["skin"], reasonOf(c), c["fam"], c["nmaps"], "" if c["nmaps"] == 1 else "s"))
        cw("}\n")
    lines(False)
    cw("\n// Used by the default settings file only, so not in The Following: its own list declares these for any skin, touches included, and an exact\n"
       "// skin like ours would replace that. Here no touch (player 2, AI 128) sets them loose; a hand's squeeze still does.\n"
       "sub dlvr_clutter_no_following()\n{\n")
    lines(True)

    o = io.StringIO(); w = o.write
    w("// GENERATED by tools/propphys/gen_propphys.py - do not edit. The physical prop inventory: materials (the weapons list's rows\n"
      "// first, identical), prop families with their parts (role, material, region of the local box, mass share, flags), the token\n"
      "// order the mesh matcher uses, and every prop mesh the game ships or play met with its family and the game's own preset.\n"
      "// %d paks and %d resource packs read. Include AFTER propphys_logic.h.\n\n" % (len(pak_list(a.game)),
                                                                                   len(glob.glob(os.path.join(a.game, "DW*", "Data", "*.rpack")))))
    w("const ::dlvr::propphys::MaterialRow kPpMaterials[] = {\n")
    for r in mats:
        w("    { %s, %s, %s, %s, %s, %s, %s, %d, %d },   // %s\n" % (cstr(r[0]), ff(r[1]), ff(r[2]), ff(r[3]), ff(r[4]), ff(r[5]), ff(r[6]),
                                                                  SURF.index(r[7]), r[8], r[9]))
    w("};\n\nconst ::dlvr::propphys::PartRow kPpParts[] = {\n")
    for p in allParts:
        rg = p["region"]
        w("    { %s, %d, %d, { %s, %s, %s }, { %s, %s, %s }, %s, %s },\n" % (
            cstr(p["name"]), D.ROLES.index(p["role"]), matIdx[p["mat"]], ff(rg[0]), ff(rg[1]), ff(rg[2]), ff(rg[3]), ff(rg[4]), ff(rg[5]),
            ff(p["share"]), flag_expr(p["flags"])))
    w("};\n\nconst ::dlvr::propphys::FamilyRow kPpFamilies[] = {\n")
    for key, f, p0, pn in famRows:
        cm, ckg = (matIdx[f["contents"][0]], f["contents"][1]) if f["contents"] else (-1, 0.0)
        w("    { %s, %s, %d, %s, %d, %s, %d, %d, %d, { %s, %s, %s }, %s, %d, %d, %s, %d },\n" % (
            cstr(key), cstr(f["label"]), D.CLASSES.index(f["cls"]), ff(f["kg"]), D.FILLS.index(f["fill"]), ff(ckg), cm,
            D.SHAPES.index(f["shape"]), " xyz".index(f["roll"]) if f["roll"] else 0, ff(f["com"][0]), ff(f["com"][1]), ff(f["com"][2]),
            ff(f["refVol"]), p0, pn, flag_expr(f["flags"]), D.CONFIDENCE.index(f["conf"])))
    w("};\n\n// never props (doors): a game class starting with one of these, or a mesh name holding one of these words\n")
    w("const char* const kPpNeverClasses[] = { %s };\n" % ", ".join(cstr(c) for c in D.NEVER_CLASSES))
    w("const char* const kPpNeverWords[] = { %s };\n" % ", ".join(cstr(c) for c in D.NEVER_WORDS))
    w("// part roles and prop flags in the data's order (propphys_logic.h Role / kPF_* must match; the test checks)\n")
    w("const char* const kPpRoleNames[] = { %s };\n" % ", ".join(cstr(r) for r in D.ROLES))
    w("const char* const kPpFlagNames[] = { %s };\n" % ", ".join(cstr(r) for r in D.FLAGS))
    w("// loot a body drops (exact class) - never props\n")
    w("const char* const kPpLootClasses[] = { %s };\n" % ", ".join(cstr(c) for c in D.LOOT_CLASSES))
    w("// the game's thrown weapons in flight (fistswap kLiveVt): their arcs and fuses are the game's - never props (exact class)\n")
    w("const char* const kPpThrownClasses[] = { %s };\n" % ", ".join(cstr(c) for c in D.THROWN_CLASSES))
    w("// game classes whose engine mass is kept (their family data still applies)\n")
    w("const char* const kPpKeepEngineClasses[] = { %s };\n" % ", ".join(cstr(c) for c in D.KEEP_ENGINE_CLASSES))
    w("// the same mesh as another thing when the game places it as this class (exact mesh + class) - its family's real mass is written\n")
    w("const ::dlvr::propphys::ClassPinRow kPpClassPins[] = {\n")
    for (m, c), (k, _) in sorted(D.CLASS_PINS.items()): w("    { %s, %s, %d },   // %s\n" % (cstr(m), cstr(c), famIdx[k], k))
    w("};\n")
    w("// the game's blasts (explodingobject.pre): family, preset, range m, physics effect ratio\n")
    w("const ::dlvr::propphys::BlastRow kPpBlasts[] = {\n")
    for key, (pre, rng, ratio) in sorted(D.GAME_BLASTS.items(), key=lambda kv: famIdx[kv[0]]):
        w("    { %d, %s, %s, %s },   // %s\n" % (famIdx[key], cstr(pre), ff(rng), ff(ratio), key))
    w("};\n")
    pre, rng, ratio = D.GAME_BLAST_DEFAULT
    w("const ::dlvr::propphys::BlastRow kPpBlastDefault = { -1, %s, %s, %s };   // any other ExplodingObject\n" % (cstr(pre), ff(rng), ff(ratio)))
    w("\n// the matcher's order: the most specific token first (more words, then longer)\n"
      "const ::dlvr::propphys::TokenRow kPpTokens[] = {\n")
    for t, key in tokens:
        w("    { %s, %d },\n" % (cstr(t), famIdx[key]))
    pk = sorted(presets)
    w("};\n\n// the game's own prop presets (data/scripts/destroyableobjects | dynamicobjects): density kg/m3 (0 = not set), mass (0 = not\n"
      "// set), chunks it breaks into, joint to the ground\n"
      "const ::dlvr::propphys::PresetRow kPpPresets[] = {\n")
    for n in pk:
        p = presets[n]
        w("    { %s, %s, %s, %d, %d },   // %s %s\n" % (cstr(n), ff(p["density"] or 0.0), ff(p["mass"] or 0.0), p["chunks"], int(p["joint"]),
                                                      p["pak"], p["phx"]))
    w("};\n\n// every prop mesh, sorted by name: family (-1 = none matched), the game's preset (-1 = none), how often play met it, maps it\n"
      "// is placed in\n"
      "const ::dlvr::propphys::MeshRow kPpMeshes[] = {\n")
    for m in sorted(rows):
        r = rows[m]
        w("    { %s, %d, %d, %d, %d },\n" % (cstr(m), famIdx[r["fam"]] if r["fam"] else -1, pk.index(r["preset"]) if r["preset"] else -1,
                                          r["seen"]["n"] if r["seen"] else 0, len(r["maps"])))
    w("};\n\n// the game's static -> physics swaps (data/scripts/dynamicobjects/dynamic_objects_settings*.scr, DynamicObjectsManager): a placed\n"
      "// static copy of mesh + skin (\"\" = any skin) becomes `cls` when one of the reasons happens to it (bit i: %s); scope 0 = every\n"
      "// level, 1 = only the levels of kPpDynExtraLevels, 2 = OURS (tools/propphys/clutter/dlvr_clutter.scr, in the package). Sorted by mesh.\n" % ", ".join("%d %s" % (i, n) for i, n in enumerate(DYN_REASON_BITS) if n))
    w("const ::dlvr::propphys::DynObjRow kPpDynObjs[] = {\n")
    for mesh, skin, cls, reason, scope in dynAll:
        w("    { %s, %s, %s, %du, %d },   // %s\n" % (cstr(mesh), cstr(skin), cstr(cls), reason, scope, reason_names(reason)))
    w("};\n\n// the levels (ILevel::GetLevelName) that load the lists of scope 1; in any other level such a row is not on the map's list and its swap is refused.\n"
      "// Installed: wasteland = The Following\n")
    w("const char* const kPpDynExtraLevels[] = { %s };\n" % ", ".join(cstr(l) for l in extra_levels(scripts)))
    outputs = [(a.out, o.getvalue()), (os.path.join(HERE, "clutter", "dlvr_clutter.scr"), cl.getvalue())]

    cov = dict(seen=coverage(seenPool), preset=coverage(presetPool), cand=coverage(candPool))
    outputs.append((a.doc, write_doc(mats, famRows, allParts, rows, presets, cov, sobj, rmeshes, seenPool, presetPool, candPool, shared,
                                     a.game, dyn, stypes, clutter)))
    if a.check:
        stale = [p for p, text in outputs if not os.path.isfile(p) or open(p, encoding="utf-8", newline="").read() != text]
        for p in stale: print("OUT OF DATE: %s - run tools/propphys/gen_propphys.py" % os.path.relpath(p, ROOT))
        if stale: sys.exit(1)
        print("generated files are up to date")
    else:
        for p, text in outputs:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w", encoding="utf-8", newline="\n").write(text)
    print(shared)
    print("materials %d, families %d, parts %d, tokens %d, presets %d, meshes %d, static->physics swaps %d (+%d ours: %d meshes)" % (
        len(mats), len(famRows), len(allParts), len(tokens), len(presets), len(rows), len(dyn), len(clutterRows),
        len(set(m for m, *_ in clutterRows))))
    for what, (m, sk) in proposals: print("clutter: the data would %s %s '%s' (%s) - not done, ask MAIN" % (what, m, sk, rows[m]["fam"] if m in rows else "-"))
    for k, lab in (("seen", "met in play"), ("preset", "with a game preset"), ("cand", "prop-like meshes in the packs")):
        n, f, u = cov[k]
        print("coverage %-30s %5d meshes, %5d with a family row (%.0f%%), %5d unknown" % (lab, n, f, 100.0 * f / max(n, 1), u))

def dyn_status(dyn, mesh, skin):
    """('swaps', row) a declaration for this mesh + skin; ('other skin', row) only for another skin; ('never', None) none"""
    hit = [r for r in dyn if r[0] == mesh]
    for r in hit:
        if r[1] in ("", skin): return ("swaps" if r[3] else "listed as never"), r
    return ("other skin", hit[0]) if hit else ("not listed", None)

def write_doc(mats, famRows, parts, rows, presets, cov, sobj, rmeshes, seenPool, presetPool, candPool, shared, game, dyn, stypes, clutter):
    o = io.StringIO(); w = o.write
    w("# Prop physics inventory\n\nGENERATED by `tools/propphys/gen_propphys.py` - do not edit. The authored data is "
      "`tools/propphys/propphys_data.py`; the charter is `docs/plans/2026-12-13-props-department-charter.md`.\n\n")
    w("Every movable object gets its real weight, where the weight sits, its parts and materials. Rows marked `~` are estimates; "
      "`measured` rows cite a real product listing or standard.\n\n")
    w("## Coverage\n\n| pool | meshes | with a family row | share | unknown |\n|---|---:|---:|---:|---:|\n")
    for k, lab in (("seen", "met in play as physics props (test logs)"), ("preset", "named by one of the game's prop presets"),
                   ("cand", "all prop-like meshes in the game's packs (upper bound)")):
        n, f, u = cov[k]
        w("| %s | %d | %d | %.0f%% | %d |\n" % (lab, n, f, 100.0 * f / max(n, 1), u))
    w("\nThe game's data does not mark which placed meshes are movable (every mesh carries the same script marker), so coverage is "
      "counted over three pools. **The first is the truth** (the prop index met them as physics objects); it grows with every test "
      "log (`--logs`). The third over-counts: it includes static clutter that only looks like a prop.\n\n%s.\n\n" % shared)
    w("### Per map (prop-like meshes placed there)\n\n| map | placed prop-like meshes | with a family row |\n|---|---:|---:|\n")
    for mp in sorted(sobj):
        ms = [m for m in sobj[mp][1] if m in candPool]
        f = sum(1 for m in ms if rows[m]["fam"])
        w("| %s | %d | %d (%.0f%%) |\n" % (mp, len(ms), f, 100.0 * f / max(len(ms), 1)))
    w("\n## Static clutter: which placed meshes the game can turn into props (P2 research)\n\n"
      "A level places most clutter as **simple objects**: static instanced meshes the game draws and collides with but never moves. The "
      "counts below read the .sobj mesh-skin records as those types (an inference from the file; the P2 in-game probe names the real ones). Only a mesh + skin listed in the game's `dynamic_objects_settings*.scr` is ever swapped for a physics object "
      "(`DynamicObjectsManager::ReplaceStaticByPtr` hides the static copy and spawns the class), and only for the listed reasons. A bucket "
      "listed for skin `Dynamic` stays static where the level placed it with skin `Default`. Columns: prop-like mesh-skin types placed; "
      "swapped by some reason; swapped when the player walks into it or touches it; listed for another skin only; not listed.\n\n"
      "| map | prop-like static types | game swaps | on player contact | other skin only | not listed |\n|---|---:|---:|---:|---:|---:|\n")
    for mp in sorted(stypes):
        ts = [(m, sk) for m, sk in stypes[mp] if m in candPool]
        if not ts: continue
        st = [dyn_status(dyn, m, sk) for m, sk in ts]
        w("| %s | %d | %d | %d | %d | %d |\n" % (mp, len(ts), sum(1 for s, _ in st if s == "swaps"),
                                               sum(1 for s, r in st if s == "swaps" and r[3] & 2), sum(1 for s, _ in st if s == "other skin"),
                                               sum(1 for s, _ in st if s == "not listed")))
    w("\n### The test-30 warehouse (slums_int_warehouse): prop-like static types with a family row\n\n| mesh | skin | family | the game's list |\n|---|---|---|---|\n")
    for m, sk in sorted(stypes.get("slums_int_warehouse", ())):
        if m in candPool and rows[m]["fam"]:
            s, r = dyn_status(dyn, m, sk)
            v = s if not r else "%s: %s %s for skin `%s` (%s)" % (s, "becomes" if r[3] else "never", r[2], r[1] or "any", reason_names(r[3]))
            if (m, sk) in clutter: v += " -> **OURS: PhysicsObject** (dlvr_clutter.scr)"
            w("| %s | %s | %s | %s |\n" % (m, sk, rows[m]["fam"], v))
    w("\n## Materials\n\n| material | density kg/m3 | hardness | keenest edge | edge retention | restitution | grip friction | game "
      "surface | brittle | note |\n|---|---:|---:|---:|---:|---:|---:|---|---|---|\n")
    for r in mats:
        w("| %s | %g | %g | %g | %g | %g | %g | %s | %s | %s |\n" % (r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], "yes" if r[8] else "",
                                                                  r[9]))
    w("\n## Families\n\n")
    for key, f, p0, pn in famRows:
        w("### %s - %s\n\n" % (key, f["label"]))
        c = " + %s %.1f kg" % (f["contents"][0], f["contents"][1]) if f["contents"] else ""
        w("- **%.2f kg** as found (%s%s), class `%s`, %s, roll %s, centre of mass (%.2f, %.2f, %.2f) of the box%s\n" % (
            f["kg"], f["fill"], c, f["cls"], f["shape"], f["roll"] or "-", f["com"][0], f["com"][1], f["com"][2],
            ", scales from %.4f m3" % f["refVol"] if f["refVol"] else ""))
        w("- confidence **%s**%s\n" % (f["conf"], (": " + f["source"]) if f["source"] else ""))
        if f["flags"]: w("- flags: %s\n" % ", ".join(f["flags"]))
        if f["breaks"]: w("- breaks into: %s\n" % f["breaks"])
        if f["note"]: w("- note: %s\n" % f["note"])
        w("- tokens: %s\n" % ", ".join("`%s`" % t for t in f["tokens"]))
        w("- parts: %s\n" % "; ".join("%s (%s, %.0f%%%s)" % (p["name"], p["mat"], 100 * p["share"],
                                                               ", " + "/".join(p["flags"]) if p["flags"] else "")
                                        for p in parts[p0:p0 + pn]))
        ms = sorted(m for m, r in rows.items() if r["fam"] == key)
        w("- meshes (%d): %s\n\n" % (len(ms), ", ".join(ms[:60]) + (" ..." if len(ms) > 60 else "")))
    w("## Unknown meshes met in play (add these first)\n\n")
    un = sorted((m for m in seenPool if not rows[m]["fam"]), key=lambda m: -(rows[m]["seen"]["n"] if rows[m]["seen"] else 0))
    w(", ".join("%s (%s)" % (m, rows[m]["seen"]["cls"]) for m in un) or "none")
    w("\n\n## Unknown prop-like meshes with a game preset\n\n")
    w(", ".join(sorted(m for m in presetPool if not rows[m]["fam"])) or "none")
    w("\n\n## The game's prop presets\n\n| preset | pak | density kg/m3 | mass | physics config | chunks | joint to ground |\n"
      "|---|---|---:|---:|---|---:|---|\n")
    for n in sorted(presets):
        p = presets[n]
        w("| %s | %s | %s | %s | %s | %d | %s |\n" % (n, p["pak"], "%g" % p["density"] if p["density"] is not None else "",
                                                   "%g" % p["mass"] if p["mass"] is not None else "", p["phx"], p["chunks"],
                                                   "yes" if p["joint"] else ""))
    return o.getvalue()

if __name__ == "__main__":
    main()
