#!/usr/bin/env python3
# gen_weaponphys.py - builds the PHYSICAL WEAPON INVENTORY (src/ovr2xr/weaponphys_table.inc + docs/weapon-physics-inventory.md).
#
#   python tools/weaponphys/gen_weaponphys.py --game "D:/Steam/steamapps/common/Dying Light"           (writes the files)
#   python tools/weaponphys/gen_weaponphys.py --game "D:/Steam/steamapps/common/Dying Light" --check   (writes nothing; exit 1
#        if any generated file differs from what the data makes now: an edit to weaponphys_data.py not regenerated, a hand edit
#        to a generated file, or a game patch)
#
# The .inc also carries kWpSourceHash (FNV-1a 64 of physdata/materials.py, weaponphys_data.py, this script and bladeline_table.inc,
# CR stripped);
# src/tests/weaponphys_logic_test.cpp recomputes it, so a data edit that was not regenerated fails the unit tests too.
#
# Inputs:
#   - the GAME's item scripts, read straight from the installed paks (DW/Data*.pak, then every DW_DLC*/*.pak; EVERY copy of a script
#     is read - a DLC map's copy does not replace the base game's - and an item defined twice keeps its first, base-game definition),
#     so every weapon item the game can spawn is in the list;
#   - src/ovr2xr/bladeline_table.inc - each in-hand melee mesh's measured shaft, tip and oh_ hit boxes (Holder frame);
#   - tools/weaponphys/weaponphys_data.py - the authored physics: materials, part layouts, real masses, attachments, upgrades.
# Output is deterministic (sorted); the generated files say "do not edit".
import argparse, glob, io, math, os, re, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import weaponphys_data as D  # noqa: E402

# ------------------------------------------------------------------ the game's items
def read_scripts(game):
    paks = []
    for n in ("Data0.pak", "Data1.pak", "Data2.pak", "Data3.pak"):
        p = os.path.join(game, "DW", n)
        if os.path.isfile(p): paks.append(p)
    for d in sorted(glob.glob(os.path.join(game, "DW_DLC*"))):
        paks += sorted(glob.glob(os.path.join(d, "*.pak")))
    files = {}
    for p in paks:
        try:
            z = zipfile.ZipFile(p)
        except zipfile.BadZipFile:
            continue
        for n in z.namelist():
            ln = n.lower().replace("\\", "/")
            if "scripts/inventory/" in ln and ln.endswith(".scr"):
                # every pak's copy is kept: The Following's Data_ride.pak carries its OWN inventory_gen.scr (its map's items) that
                # does not replace the base game's (Harran's SMG lives only in Data0's) - the union of all copies is every item
                files[(len(files), ln)] = (os.path.basename(p), z.read(n).decode("utf-8", "replace"))
    return files, paks

ITEM_RE = re.compile(r'^\s*Item\(\s*"([^"]+)"\s*,\s*(CategoryType_\w+)\s*\)', re.M)
FIELD_RE = re.compile(r'^\s*([A-Za-z_]+)\((.*)\);\s*$')
MULTI = ("RequiredItem",)

def parse_items(files):
    items, order = {}, []
    for path in sorted(files):
        pak, txt = files[path]
        path = path[1]
        txt = re.sub(r"/\*.*?\*/", "", txt, flags=re.S)
        for m in ITEM_RE.finditer(txt):
            name, cat = m.group(1), m.group(2)
            i = txt.find("{", m.end())
            if i < 0: continue
            depth, j = 0, i
            while j < len(txt):
                if txt[j] == "{": depth += 1
                elif txt[j] == "}":
                    depth -= 1
                    if depth == 0: break
                j += 1
            f, mul = {}, {}
            for line in txt[i + 1:j].split("\n"):
                fm = FIELD_RE.match(line.split("//")[0])
                if not fm: continue
                k, v = fm.group(1), fm.group(2).strip()
                if k in MULTI: mul.setdefault(k, []).append(v)
                else: f.setdefault(k, v)
            if name not in items:
                items[name] = dict(name=name, cat=cat, src=path.split("scripts/inventory/")[-1], f={}, multi={})
                order.append(name)
            it = items[name]
            for k, v in f.items(): it["f"].setdefault(k, v)
            for k, v in mul.items(): it["multi"].setdefault(k, v)
    return [items[n] for n in order]

def unq(v): return v.strip().strip('"').strip("'") if v else ""

def norm_mesh(m):
    m = unq(m).lower()
    while m.endswith(".msh"): m = m[:-4]
    if m.endswith("_hq"): m = m[:-3]
    return m

def num(v, d=0.0):
    try: return float(eval(v, {"__builtins__": {}}, {})) if v else d
    except Exception:
        try: return float(re.findall(r"-?[0-9.]+", v)[0])
        except Exception: return d

# ------------------------------------------------------------------ measured geometry
def load_blade(path):
    t = open(path, encoding="utf-8").read()
    fl = r"(-?[0-9.]+)f"
    box_re = re.compile(r"\{ \{ " + fl + ", " + fl + ", " + fl + r" \}, \{ " + fl + ", " + fl + ", " + fl + r" \}, \{ " + fl + ", " +
                        fl + ", " + fl + r" \} \},")
    boxes = [tuple(float(g) for g in m.groups()) for m in box_re.finditer(t)]
    row_re = re.compile(r'\{ "([^"]+)", \{ ' + fl + ", " + fl + ", " + fl + r" \}, " + fl + r", (\d+), (\d+) \}")
    rows = {}
    for m in row_re.finditer(t):
        d = [float(m.group(i)) for i in (2, 3, 4)]
        b0, bn = int(m.group(6)), int(m.group(7))
        rows[m.group(1)] = dict(dir=d, tip=float(m.group(5)), boxes=boxes[b0:b0 + bn])
    return rows

def box_spans(row):
    d = row["dir"]; out = []
    for b in row["boxes"]:
        c, l, w = b[0:3], b[3:6], b[6:9]
        s = sum(c[i] * d[i] for i in range(3))
        L = math.sqrt(sum(x * x for x in l)); W = math.sqrt(sum(x * x for x in w))
        la = abs(sum(l[i] * d[i] for i in range(3))) / max(L, 1e-9)
        wa = abs(sum(w[i] * d[i] for i in range(3))) / max(W, 1e-9)
        ext = L * la + W * wa
        rad = [c[i] - s * d[i] for i in range(3)]
        r = math.sqrt(sum(x * x for x in rad))
        perp = math.sqrt(max(0.0, 1 - la * la)) * L + math.sqrt(max(0.0, 1 - wa * wa)) * W
        out.append(dict(s0=s - ext, s1=s + ext, r=r, out=r + perp, along=la > 0.8))
    return out

# ------------------------------------------------------------------ build one body
def anchors(fam, row):
    tip = row["tip"] if row else (fam["tip"] or D.DEFAULT_TIP.get(fam["key"], 0.5))
    spans = box_spans(row) if row and row["boxes"] else []
    butt = min([s["s0"] for s in spans] + [0.0]) if spans else fam["butt"]
    butt = min(butt, -0.02)
    L = tip - butt
    g = butt + fam["gripFrac"] * L
    src_g = "template"
    if len(spans) >= 2:
        first = min(spans, key=lambda s: s["s0"])
        if first["along"] and first["s1"] < 0.6 * tip and first["s0"] < butt + 0.05:
            g, src_g = first["s1"], "boxes"
    h = butt + fam["headFrac"] * L
    src_h = "template"
    across = [s for s in spans if not s["along"] and s["s0"] > butt + 0.3 * L]
    work = [s for s in spans if s["out"] > 0.05 and s["s0"] > butt + 0.3 * L]
    if across:
        h, src_h = min(s["s0"] for s in across), "boxes"
    elif work:
        h, src_h = min(s["s0"] for s in work), "boxes"
    h = min(max(h, g + 0.01), tip - 0.01)
    reachMeasured = max([s["out"] for s in spans if s["s1"] > h - 0.02] + [0.0]) if spans else 0.0
    return dict(b=butt, t=tip, g=g, h=h, L=L, src_g=src_g, src_h=src_h, reach=reachMeasured)

def place(v, A):
    if isinstance(v, tuple): return A[v[0]] + v[1]
    if isinstance(v, str): return A[v]
    return A["b"] + v * A["L"]

WORK_ROLES = ("blade", "head", "hook", "plate", "body", "barrel", "limb")

def build_body(mesh, fam, massKg, row):
    A = anchors(fam, row)
    parts = []
    for p in fam["parts"]:
        s0, s1 = place(p["s0"], A), place(p["s1"], A)
        if s1 < s0: s0, s1 = s1, s0
        if s1 - s0 < 0.004: s1 = s0 + 0.004
        reach = p["reach"]
        if A["reach"] > 0 and ((p["role"] in WORK_ROLES and p["edge"] != "none") or p["role"] in ("head", "hook")):
            reach = max(reach, min(A["reach"], 0.45))
        parts.append(dict(p, s0=s0, s1=s1, reach=reach))
    # mass by density x volume, scaled to the real mass
    dens = {m[0]: m[1] for m in D.MATERIALS}
    # explicit real-world shares first (SHARES), the rest by density x volume
    sh = D.SHARES.get(fam["key"], {})
    fixed = sum(sh.get(q["role"], 0.0) for q in parts)
    assert fixed < 0.99, (mesh, fixed)
    vol = [0.0 if q["role"] in sh else (q["s1"] - q["s0"]) * max(q["reach"], 0.004) * 2 * q["thick"] * q["fill"] * dens[q["mat"]]
           for q in parts]
    tot = sum(vol)
    for q, v in zip(parts, vol):
        q["mass"] = massKg * (sh[q["role"]] if q["role"] in sh else (1.0 - fixed) * (v / tot if tot > 0 else 0.0))
    return parts, A

def mass_props(parts):
    m = sum(q["mass"] for q in parts)
    com = sum(q["mass"] * 0.5 * (q["s0"] + q["s1"]) for q in parts) / m
    I = 0.0
    for q in parts:
        c = 0.5 * (q["s0"] + q["s1"]); ln = q["s1"] - q["s0"]; r = radial_c(q)
        I += q["mass"] * (ln * ln / 12.0 + q["reach"] ** 2 / 3.0 + (c - com) ** 2 + r * r)
    return m, com, I

def radial_c(q):
    return 0.5 * q["reach"] if q["role"] in ("head", "hook", "spike", "poll", "plate") else 0.0

# ------------------------------------------------------------------ emit
def cstr(s): return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'
def ff(x):
    t = ("%.4f" % x).rstrip("0")
    return (t + "0" if t.endswith(".") else t) + "f" if x != 0 else "0.0f"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True)
    ap.add_argument("--blade", default=os.path.join(ROOT, "src", "ovr2xr", "bladeline_table.inc"))
    ap.add_argument("--out", default=os.path.join(ROOT, "src", "ovr2xr", "weaponphys_table.inc"))
    ap.add_argument("--doc", default=os.path.join(ROOT, "docs", "weapon-physics-inventory.md"))
    ap.add_argument("--json", default=os.path.join(HERE, "page", "data.json"), help="the browsable page's data")
    ap.add_argument("--check", action="store_true", help="write nothing; exit 1 if a generated file is out of date")
    a = ap.parse_args()
    EMIT["check"] = a.check
    files, paks = read_scripts(a.game)
    items = parse_items(files)
    blade = load_blade(a.blade)
    matIdx = {m[0]: i for i, m in enumerate(D.MATERIALS)}

    # every weapon item with a mesh
    weapons = []
    for it in items:
        if it["cat"] not in ("CategoryType_Melee", "CategoryType_Firearm", "CategoryType_Throwable"): continue
        mesh = norm_mesh(it["f"].get("Mesh", ""))
        if not mesh or mesh in D.NOT_WEAPON_MESHES: continue
        weapons.append((it, mesh))
    meshes = sorted({m for _, m in weapons})
    typeOf = {}
    for it, m in weapons: typeOf.setdefault(m, it["f"].get("ItemType", "ItemType_?").replace("ItemType_", ""))

    bodies, allParts, warn = [], [], []
    for mesh in meshes:
        spec = D.M.get(mesh)
        how = "authored"
        if spec is None:
            fk = D.FALLBACK_BY_TYPE.get(typeOf[mesh], "nightstick"); how = "fallback (%s)" % typeOf[mesh]
            warn.append(mesh); spec = fk
        fk, mkg = (spec if isinstance(spec, tuple) else (spec, None))
        fam = D.F[fk]
        mkg = mkg or fam["mass"]
        row = blade.get(mesh)
        parts, A = build_body(mesh, fam, mkg, row)
        m, com, I = mass_props(parts)
        bodies.append(dict(mesh=mesh, fam=fam, mass=m, com=com, I=I, A=A, part0=len(allParts), partN=len(parts), how=how,
                           measured=bool(row), type=typeOf[mesh]))
        allParts += parts
    bodyIdx = {b["mesh"]: i for i, b in enumerate(bodies)}

    # blueprints and upgrades
    attIdx = {x[0]: i for i, x in enumerate(D.ATTACH)}
    bps = []
    for it in items:
        if unq(it["f"].get("CraftplanType", "")) not in ("Weapon", "WeaponDLC"): continue
        el = it["f"].get("Elemental", "")
        elName, elLvl = "None", 0
        if el:
            mm = re.match(r"Elemental_(\w+)\s*,\s*(\d+)", el)
            if mm: elName, elLvl = mm.group(1), int(mm.group(2))
        comps = []
        for r in it["multi"].get("RequiredItem", []):
            mm = re.match(r'"([^"]+)"\s*,\s*(\d+)', r)
            if mm and mm.group(1) in attIdx: comps.append((attIdx[mm.group(1)], int(mm.group(2))))
        base = unq((it["f"].get("BaseItem", "") or "").split(",")[0])
        bps.append(dict(name=it["name"], el=elName if elName in D.ELEMENTALS else "None", lvl=elLvl, comps=comps[:6], base=base))
    ups = []
    for it in items:
        if it["f"].get("ItemType", "") != "ItemType_CraftPart": continue
        tag = it["name"].replace("Craft_Upgrade_", "")
        lv = {"Dam": 0, "Dur": 0, "Bal": 0}
        for k, l2 in re.findall(r"(Dam|Dur|Bal)(L2)?", tag): lv[k] = 2 if l2 else 1
        ups.append(dict(name=it["name"], **lv))

    # ---- the .inc
    o = io.StringIO()
    w = o.write
    w("// GENERATED by tools/weaponphys/gen_weaponphys.py - do not edit. The physical weapon inventory: every weapon mesh the game's\n")
    w("// item scripts use (%d paks read), its parts (role, material, span along the shaft from the Holder, reach, thickness, mass,\n" % len(paks))
    w("// edge, keenness, flags), its mass properties; every weapon item -> its body; blueprint attachments; upgrades.\n")
    w("// Include AFTER weaponphys_logic.h.\n\n")
    w("// FNV-1a 64 of physdata/materials.py + weaponphys_data.py + gen_weaponphys.py + bladeline_table.inc (CR stripped): the test checks it.\n")
    w("const unsigned long long kWpSourceHash = 0x%016xull;\n\n" % source_hash(a.blade))
    w("const ::dlvr::weaponphys::MaterialRow kWpMaterials[] = {\n")
    for m in D.MATERIALS:
        w("    { %s, %s, %s, %s, %s, %s, %s, %d, %d },   // %s\n" % (cstr(m[0]), ff(m[1]), ff(m[2]), ff(m[3]), ff(m[4]), ff(m[5]),
                                                              ff(m[6]), surface_id(m[7]), m[8], m[9]))
    w("};\n\nconst ::dlvr::weaponphys::PartRow kWpParts[] = {\n")
    for q in allParts:
        fl = "|".join("::dlvr::weaponphys::kF_" + x for x in q["flags"]) or "0"
        w("    { %s, %d, %d, %d, %s, %s, %s, %s, %s, %s, %s },\n" % (
            cstr(q["name"]), D.ROLES.index(q["role"]), matIdx[q["mat"]], D.EDGES.index(q["edge"]), fl, ff(q["s0"]), ff(q["s1"]),
            ff(q["reach"]), ff(q["thick"]), ff(q["mass"]), ff(q["sharp"])))
    w("};\n\nconst ::dlvr::weaponphys::BodyRow kWpBodies[] = {\n")
    for b in bodies:
        cls = {"melee": 0, "shield": 1, "body": 2, "gun": 3, "throwable": 4}[b["fam"]["cls"]]
        w("    { %s, %s, %d, %d, %s, %s, %s, %s, %s, %d, %d, %d },   // %s\n" % (
            cstr(b["mesh"]), cstr(b["fam"]["key"]), cls, b["fam"]["hands"], ff(b["mass"]), ff(b["com"]), ff(b["I"]), ff(b["A"]["b"]),
            ff(b["A"]["t"]), b["part0"], b["partN"], 1 if b["measured"] else 0, b["how"]))
    w("};\n\n// Every weapon ITEM (any rarity / tier / skin: they share the body - rarity is not physics) -> its body, and the game's\n")
    w("// own numbers kept only for comparison logs (Damage, Force, HandInertiaFactor, TwoHanded, CraftingSlots).\n")
    w("const ::dlvr::weaponphys::ItemRow kWpItems[] = {\n")
    seen = set()
    for it, mesh in sorted(weapons, key=lambda x: x[0]["name"]):
        if it["name"] in seen: continue
        seen.add(it["name"])
        f = it["f"]
        slots = re.findall(r"\d+", f.get("CraftingSlots", ""))
        w("    { %s, %d, %s, %s, %s, %d, %d },\n" % (cstr(it["name"]), bodyIdx[mesh], ff(num(f.get("Damage"))), ff(num(f.get("Force"))),
                                                   ff(num(f.get("HandInertiaFactor"), 0.0)), 1 if "true" in f.get("TwoHanded", "") else 0,
                                                   int(slots[0]) if slots else 0))
    w("};\n\nconst ::dlvr::weaponphys::AttachRow kWpAttach[] = {\n")
    for x in D.ATTACH:
        fl = "|".join("::dlvr::weaponphys::kF_" + y for y in x[10]) or "0"
        w("    { %s, %d, %d, %d, %d, %s, %s, %s, %d, %s, %s },   // %s\n" % (
            cstr(x[0]), D.ROLES.index(x[1]), matIdx[x[2]], ["strike", "grip", "shaft", "edge"].index(x[3]), x[4], ff(x[5]), ff(x[6]),
            ff(x[7]), D.EDGES.index(x[8]), ff(x[9]), fl, x[11]))
    w("};\n\nconst ::dlvr::weaponphys::BlueprintRow kWpBlueprints[] = {\n")
    for bp in sorted(bps, key=lambda x: x["name"]):
        cs = ", ".join("{ %d, %d }" % c for c in bp["comps"]) or "{ -1, 0 }"
        w("    { %s, %d, %d, %d, { %s } },   // base %s\n" % (cstr(bp["name"]), D.ELEMENTALS.index(bp["el"]), bp["lvl"], len(bp["comps"]),
                                                     cs, bp["base"] or "-"))
    w("};\n\nconst ::dlvr::weaponphys::UpgradeRow kWpUpgrades[] = {\n")
    for u in sorted(ups, key=lambda x: x["name"]):
        w("    { %s, %d, %d, %d },\n" % (cstr(u["name"]), u["Dam"], u["Dur"], u["Bal"]))
    w("};\n\n")
    for n, arr in (("Materials", "kWpMaterials"), ("Parts", "kWpParts"), ("Bodies", "kWpBodies"), ("Items", "kWpItems"),
                   ("Attach", "kWpAttach"), ("Blueprints", "kWpBlueprints"), ("Upgrades", "kWpUpgrades")):
        w("const unsigned kWp%sN = static_cast<unsigned>(sizeof(%s) / sizeof(%s[0]));\n" % (n, arr, arr))
    emit(a.out, o.getvalue())

    write_doc(a.doc, bodies, allParts, weapons, bps, ups, warn, paks)
    write_json(a.json, bodies, allParts, weapons, bps, ups, paks)
    print("bodies %d (measured %d, fallback %d), parts %d, items %d, blueprints %d, upgrades %d" % (
        len(bodies), sum(b["measured"] for b in bodies), len(warn), len(allParts), len(seen), len(bps), len(ups)))
    if warn: print("fallback meshes:", ", ".join(warn))
    if a.check:
        if EMIT["stale"]:
            print("CHECK FAILED - out of date: " + ", ".join(os.path.relpath(x, ROOT) for x in EMIT["stale"]))
            print("  edit tools/weaponphys/weaponphys_data.py only, then run without --check to regenerate.")
            sys.exit(1)
        print("CHECK OK - every generated file matches the data and the game")

EMIT = {"check": False, "stale": []}

def emit(path, text):
    """Write a generated file (LF), or in --check mode compare it with the file on disk."""
    if EMIT["check"]:
        try: old = open(path, encoding="utf-8", newline="").read().replace("\r\n", "\n")
        except OSError: old = None
        if old != text: EMIT["stale"].append(path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w", encoding="utf-8", newline="\n").write(text)

def source_hash(bladePath):
    h = 0xcbf29ce484222325
    for p in (os.path.join(HERE, "..", "physdata", "materials.py"), os.path.join(HERE, "weaponphys_data.py"), os.path.abspath(__file__),
              bladePath):
        for c in open(p, "rb").read().replace(b"\r", b""):
            h = ((h ^ c) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h

def write_json(path, bodies, parts, weapons, bps, ups, paks):
    import json
    itemsBy = {}
    for it, m in weapons:
        f = it["f"]
        itemsBy.setdefault(m, {})[it["name"]] = [round(num(f.get("Damage")), 1), round(num(f.get("Force")), 1),
                                                  unq(f.get("DamageType", "")).replace("DamageType_", "")]
    r4 = lambda x: round(x, 4)
    out = dict(
        paks=len(paks),
        materials=[dict(n=m[0], d=m[1], h=m[2], e=m[3], r=m[4], rs=m[5], f=m[6], s=m[7], b=m[8], note=m[9]) for m in D.MATERIALS],
        roles=D.ROLES, edges=D.EDGES,
        families={k: dict(label=v["label"], cls=v["cls"], hands=v["hands"]) for k, v in D.F.items()},
        bodies=[dict(m=b["mesh"], fam=b["fam"]["key"], mass=r4(b["mass"]), com=r4(b["com"]), I=r4(b["I"]), butt=r4(b["A"]["b"]),
                     tip=r4(b["A"]["t"]), measured=b["measured"],
                     parts=[[q["name"], q["role"], q["mat"], q["edge"], list(q["flags"]), r4(q["s0"]), r4(q["s1"]), r4(q["reach"]),
                             r4(q["thick"]), r4(q["mass"]), q["sharp"]] for q in parts[b["part0"]:b["part0"] + b["partN"]]],
                     items=sorted([[n] + v for n, v in itemsBy.get(b["mesh"], {}).items()])) for b in bodies],
        attach=[dict(c=x[0], role=x[1], mat=x[2], where=x[3], count=x[4], kg=x[5], reach=x[6], thick=x[7], edge=x[8], sharp=x[9],
                     flags=list(x[10]), what=x[11]) for x in D.ATTACH],
        blueprints=[dict(n=b["name"], el=b["el"], lvl=b["lvl"], comps=b["comps"], base=b["base"]) for b in sorted(bps, key=lambda x: x["name"])],
        upgrades=sorted(ups, key=lambda x: x["name"]))
    emit(path, json.dumps(out, separators=(",", ":")))

SURF = ["Unknown", "Flexible", "Fire", "Water", "Snow", "Sand", "Gravel", "Grass", "Ground", "Mud", "Flesh", "Rubber", "Wood", "Plastic",
        "Tarmac", "Glass", "Ice", "Metal", "Stone"]
def surface_id(n): return SURF.index(n)

def write_doc(path, bodies, parts, weapons, bps, ups, warn, paks):
    o = io.StringIO(); w = o.write
    w("# Physical weapon inventory\n\nGENERATED by `tools/weaponphys/gen_weaponphys.py` - do not edit by hand; edit "
      "`tools/weaponphys/weaponphys_data.py` and regenerate.\n\n")
    w("Every weapon mesh the game's item scripts use, as a physical body: its parts along the shaft (metres from the Holder, the hand "
      "point; negative = pommel side), what each part is made of, whether it cuts, pierces or strikes flat, and the mass the real object "
      "has. Every item of any rarity or tier that uses the mesh shares the body: rarity is not physics.\n\n")
    w("- %d bodies (%d measured from the game's own hit boxes, the rest from the family's real dimensions)\n" % (
        len(bodies), sum(b["measured"] for b in bodies)))
    w("- %d weapon items mapped, %d weapon blueprints, %d upgrade parts\n" % (len({i['name'] for i, _ in weapons}), len(bps), len(ups)))
    if warn: w("- fallback (family guessed from the item type - refine in weaponphys_data.py): %s\n" % ", ".join(warn))
    w("\n## Materials\n\n| material | density kg/m3 | hardness | keenest edge | edge retention | grip friction | game surface | brittle |\n"
      "|---|---:|---:|---:|---:|---:|---|---|\n")
    for m in D.MATERIALS:
        w("| %s | %d | %.2f | %.2f | %.2f | %.2f | %s | %s |\n" % (m[0], m[1], m[2], m[3], m[4], m[6], m[7], "yes" if m[8] else ""))
    byCls = {}
    for b in bodies: byCls.setdefault(b["fam"]["cls"], []).append(b)
    names = {"melee": "Melee weapons", "shield": "Shields", "body": "Body", "gun": "Guns, bows and crossbows", "throwable": "Throwables"}
    itemsBy = {}
    for it, m in weapons: itemsBy.setdefault(m, set()).add(it["name"])
    for c in ("melee", "shield", "gun", "throwable", "body"):
        if c not in byCls: continue
        w("\n## %s\n" % names[c])
        for b in sorted(byCls[c], key=lambda x: (x["fam"]["key"], x["mesh"])):
            its = sorted(itemsBy.get(b["mesh"], []))
            w("\n### %s - %s\n\n" % (b["mesh"], b["fam"]["label"]))
            w("%.2f kg | %s-handed | length %.2f m (butt %.2f, tip %.2f) | balance point %.2f m from the hand | inertia about it %.3f kg m2 | "
              "%s geometry | %s | %d items: %s%s\n\n" % (
                  b["mass"], "two" if b["fam"]["hands"] == 2 else "one", b["A"]["t"] - b["A"]["b"], b["A"]["b"], b["A"]["t"], b["com"],
                  b["I"], "measured" if b["measured"] else "family", b["how"], len(its), ", ".join(its[:6]), " ..." if len(its) > 6 else ""))
            w("| part | material | from | to | reach | thick | kg | edge | keen | flags |\n|---|---|---:|---:|---:|---:|---:|---|---:|---|\n")
            for q in parts[b["part0"]:b["part0"] + b["partN"]]:
                w("| %s | %s | %.3f | %.3f | %.3f | %.4f | %.3f | %s | %.2f | %s |\n" % (
                    q["name"], q["mat"], q["s0"], q["s1"], q["reach"], q["thick"], q["mass"], q["edge"], q["sharp"], " ".join(q["flags"])))
    w("\n## Attachments (what a crafting component becomes on a weapon)\n\n| component | role | material | where | pieces | kg each | edge | "
      "flags | what |\n|---|---|---|---|---:|---:|---|---|---|\n")
    for x in D.ATTACH:
        w("| %s | %s | %s | %s | %d | %.3f | %s | %s | %s |\n" % (x[0], x[1], x[2], x[3], x[4], x[5], x[8], " ".join(x[10]), x[11]))
    w("\n## Upgrades (fill the weapon's CraftingSlots - rarity decides how many)\n\n"
      "- **Dam** (damage): honed and weighted. Edges +0.08 / +0.15 keenness, a blunt head +6 / +12 %% mass.\n"
      "- **Dur** (durability): reinforced. Edges dull 1.35x / 1.75x slower, a steel band (50 / 90 g) at the head.\n"
      "- **Bal** (handling): balanced. A pommel counterweight (5 / 9 %% of the weapon) and a wrapped grip (+0.10 / +0.20 friction).\n\n")
    w("| upgrade | Dam | Dur | Bal |\n|---|---:|---:|---:|\n")
    for u in sorted(ups, key=lambda x: x["name"]): w("| %s | %d | %d | %d |\n" % (u["name"], u["Dam"], u["Dur"], u["Bal"]))
    w("\n## Weapon blueprints\n\n| blueprint | elemental | level | components -> attachments | applies to |\n|---|---|---:|---|---|\n")
    for bp in sorted(bps, key=lambda x: x["name"]):
        w("| %s | %s | %d | %s | %s |\n" % (bp["name"], bp["el"], bp["lvl"], ", ".join("%s x%d" % (D.ATTACH[i][0], n) for i, n in bp["comps"]),
                                           bp["base"] or "-"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    emit(path, o.getvalue())

if __name__ == "__main__":
    main()
