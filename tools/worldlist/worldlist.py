# worldlist.py - the WORLD LIST from the command line: every mesh, every item, and what it takes to make one a prop. Prints only.
#
#   python tools/worldlist/worldlist.py find <text>          meshes and items whose name, words or family hold the text
#   python tools/worldlist/worldlist.py why <mesh> [skin]    everything known about one row, in plain sentences (a mesh or an item id)
#   python tools/worldlist/worldlist.py plan <mesh> [skin]   the exact lines that would make it a prop, and the risks (changes nothing)
#   python tools/worldlist/worldlist.py page                 writes the searchable page world-list.html next to this file (local, not in git)
#   python tools/worldlist/worldlist.py wanted <file>        the plan of everything marked on that page (its "Save the list" file)
#   python tools/worldlist/worldlist.py stats [map]          totals by group and status
#   python tools/worldlist/worldlist.py harvest <log zip>    reads which of our clutter meshes a test log proves (writes evidence.tsv)
#   python tools/worldlist/worldlist.py --check              fails when the files are out of date with the installed game
import collections, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True

def read(name):
    with open(os.path.join(HERE, name + ".tsv"), encoding="utf-8") as f: L = f.read().split("\n")
    cols = L[1].split("\t")
    return [dict(zip(cols, l.split("\t"))) for l in L[2:] if l]

def norm(m):
    m = m.lower().replace("\\", "/").split("/")[-1]
    return m[:-4] if m.endswith(".msh") else m

def maps_of(r): return {a: int(b) for a, b in (x.rsplit(":", 1) for x in r["maps"].split())}

def find(text):
    q = text.lower().split()
    T = [r for r in read("things") if all(w in " ".join((r["mesh"], r["skin"], r["what"], r["family"])).lower() for w in q)]
    I = [r for r in read("items") if all(w in " ".join((r["item"], r["name"], r["world_mesh"], r["family"])).lower() for w in q)]
    T.sort(key=lambda r: (-int(r["placed"]), r["mesh"], r["skin"]))
    print("%d mesh rows%s" % (len(T), " (the 60 most placed)" if len(T) > 60 else ""))
    for r in T[:60]:
        print("  %-34s %-16s %6s placed  %-11s %-9s %-14s %6s kg  %s%s" % (r["mesh"], r["skin"][:16], r["placed"], r["status"], r["group"][:9], r["route"], r["kg"] or "?", r["what"],
                                                                  "  ! " + r["risk"] if r["risk"] else ""))
    print("%d items%s" % (len(I), " (the first 40)" if len(I) > 40 else ""))
    for r in I[:40]: print("  %-40s %-28s %-16s mesh %-26s drop %s" % (r["item"], r["name"][:28], r["category"], r["world_mesh"] or "-", r["drop"]))
    return not (T or I)

def sentences(r, rows, items):
    """one things row in plain sentences"""
    s = []
    skin = "" if r["skin"] == "-" else " (skin '%s')" % r["skin"]
    s.append("%s%s: %s. Group: %s." % (r["mesh"], skin, r["what"], r["group"]))
    s.append("Status %s: %s." % (r["status"], r["reason"]))
    if int(r["placed"]):
        m = maps_of(r); top = sorted(m.items(), key=lambda x: (-x[1], x[0]))
        s.append("%s copies are placed in %d map%s: %s%s. Placed as %s." % (r["placed"], len(m), "" if len(m) == 1 else "s", ", ".join("%s %d" % x for x in top[:5]),
                 " and %d more" % (len(top) - 5) if len(top) > 5 else "", r["class"].replace(" ", ", ")))
    else: s.append("No copy is placed in any map.")
    s.append("Its files: %s." % r["source"])
    s.append("Size %s m (%s)." % (r["size"], {"file": "from the mesh file", "map": "from the map file", "log": "from a test log"}.get(r["size_from"], "")) if r["size"] else "Its size is not known.")
    if r["kg"] or r["family"]:
        s.append("Weight %s kg%s, material %s%s." % (r["kg"].lstrip("~") or "?", " (an estimate)" if r["kg"].startswith("~") else "", r["material"].replace("+", " + ") or "not known", ", as '%s'" % r["family"] if r["family"] else ""))
    else: s.append("No weight or material is known yet.")
    if r["surface"]: s.append("The game's surface is %s%s." % (r["surface"].lstrip("~"), " (read from the mesh file alone, 97% sure)" if r["surface"].startswith("~") else ""))
    if r["preset"]: s.append("The game has a physics preset for it: %s%s." % (r["preset"], ", config " + r["config"] if r["config"] else ""))
    elif r["config"]: s.append("Physics config: %s." % r["config"])
    s.append({"none": "Nothing needs doing: it is a prop already.", "blocked": "It should not be made a prop: see the status.", "spawn": "To have it loose it must be dropped or spawned.",
              "clutter": "One line in the clutter list would make it a prop.", "clutter+config": "A clutter line plus what is missing above would make it a prop.",
              "chunk": "It needs a destroyable preset."}.get(r["route"], "Route: " + r["route"] + ".") + (" Proof: %s." % r["proof"] if r["proof"] else ""))
    if r["seen"]: s.append("Met in test logs as %s." % r["seen"])
    if r["risk"]: s.append("Risk: %s." % r["risk"])
    it = [i for i in items if r["mesh"] in (i["world_mesh"], i["held_mesh"])]
    if it: s.append("Items with this mesh: %s%s." % (", ".join("%s%s" % (i["item"], " '%s'" % i["name"] if i["name"] else "") for i in it[:6]), " and %d more" % (len(it) - 6) if len(it) > 6 else ""))
    o = [x["skin"] for x in rows if x["mesh"] == r["mesh"] and x["skin"] != r["skin"]]
    if o: s.append("Other skins: %s%s." % (", ".join(o[:8]), " and %d more" % (len(o) - 8) if len(o) > 8 else ""))
    if "unused skins" in r["written"]: s.append("This row also stands for the skins nothing uses: %s." % r["written"][r["written"].rindex("(+") + 2:-1])
    s.append("How sure: %s." % r["confidence"])
    return s

def pick(mesh, skin=None):
    """(the row that fits best, all rows): the named skin, else the most placed one"""
    rows = read("things"); m = norm(mesh)
    hit = [r for r in rows if r["mesh"] == m]
    if skin is not None: hit = [r for r in hit if r["skin"] == skin.lower()]
    hit.sort(key=lambda r: (-int(r["placed"]), r["skin"] != "default", r["skin"]))
    return (hit[0] if hit else None), rows

def why(mesh, skin=None):
    r, rows = pick(mesh, skin)
    items = read("items")
    if r:
        for l in sentences(r, rows, items): print(l)
        return 0
    it = [i for i in items if i["item"].lower() == mesh.lower()]
    for i in it:
        print("%s: the item '%s', category %s, from %s. Stack %s." % (i["item"], i["name"] or "no display name", i["category"], i["source"], i["stack"] or "not given"))
        print("World mesh %s, held mesh %s. Weight %s kg. Dropping it makes a world object: %s. Hands: %s. How sure: %s." % (
            i["world_mesh"] or "none", i["held_mesh"] or "the same", i["kg"] or "?", i["drop"], i["hands"], i["confidence"]))
    if not it: print("no row '%s'%s; try: worldlist.py find %s" % (mesh, " with skin '%s'" % skin if skin else "", mesh.split("_")[0]))
    return not it

REASON = 183      # what sets our clutter off: shot, player, vehicle, melee, explosion, AI (tools/propphys/propphys_data.py CLUTTER_REASON)

def plan(mesh, skin=None):
    """prints what it takes to make a row a prop. MAIN reviews it and builds the clutter file; this writes nothing."""
    r, rows = pick(mesh, skin)
    if not r:
        it = [i for i in read("items") if i["item"].lower() == mesh.lower()]
        if not it: print("no row '%s'%s" % (mesh, " with skin '%s'" % skin if skin else "")); return 1
        print("%s is an inventory item ('%s'). It has no level copy of its own: it becomes loose when it is dropped (the game drops it: %s). World mesh: %s; kg %s." % (
            it[0]["item"], it[0]["name"] or "no display name", it[0]["drop"], it[0]["world_mesh"] or "none", it[0]["kg"] or "?"))
        return 0
    raw, rs = r["written"].split(" (+")[0].split(" | ")
    raw = raw if raw.lower().endswith(".msh") else raw + ".msh"
    n = maps_of(r)
    print("PLAN for %s, skin '%s' (%s; %s placed in %d maps). Nothing is changed by this." % (r["mesh"], r["skin"], r["what"], r["placed"], len(n)))
    print("Status %s: %s." % (r["status"], r["reason"]))
    if r["route"] == "none": print("It is a prop already; no line is needed.")
    elif r["route"] == "blocked": print("Do not: the route is blocked. No line is given on purpose.")
    elif r["route"] == "spawn": print("The swap list cannot help: no level copy to swap. It must be dropped as an item or spawned.")
    else:
        print("\n1. The clutter line (tools/propphys/clutter/dlvr_clutter.scr, made by CLUTTER_FAMILIES in propphys_data.py):")
        print('    use DeclarePhysics(mesh = "%s", skin = "%s", reason = %d);   // %s, %d map%s' % (raw, rs, REASON, r["family"] or r["what"], len(n), "" if len(n) == 1 else "s"))
        print("2. The physics config: %s%s." % (r["config"], " (from the game's preset %s)" % r["preset"] if r["preset"] else ""))
        if r["family"]: print("3. The family row: '%s' is there already (%s kg, %s)." % (r["family"], r["kg"], r["material"]))
        else:
            print("3. A family row is missing. Needed in propphys_data.py: key, label '%s', tokens ('%s',), kg %s, materials %s" % (r["what"], r["mesh"], r["kg"] or "?", r["material"] or "?"))
            if r["kg"]: print("   The kg is our estimate: %s." % r["confidence"].split("kg estimated: ")[-1])
            print("   Known for it: size %s m, the game's surface %s." % (r["size"] or "?", r["surface"] or "?"))
        if r["route"] == "clutter+config": print("4. Still missing: see the status above.")
    same = [x for x in rows if x["mesh"] == r["mesh"] and x["skin"] != r["skin"] and int(x["placed"])]
    if same and r["route"].startswith("clutter"): print("Each skin needs its own line. Also placed: %s." % ", ".join("%s (%s, %s)" % (x["skin"], x["placed"], x["status"]) for x in same[:8]))
    print("\nRisks: %s." % (r["risk"] or ("none found by the position check" if int(r["placed"]) else "not placed, nothing to check")))
    if "carries" in r["risk"] and "fixed thing" in r["risk"]: print("  A fixed thing on top would be left in the air when this moves.")
    if "spiked" in r["risk"]: print("  A spiked copy sticks to or floats on its spike when it comes loose (test 40's barrels).")
    if "pressed" in r["risk"] and ", 0 pressed" not in r["risk"]: print("  A copy pressed into something fixed can jump out or jam when it comes loose.")
    if "climbed" in r["risk"]: print("  The player climbs by it: a loose one may give way under a climb.")
    print("Proof: %s." % (r["proof"] or "none needed"))
    return 0

def wanted(path):
    """a list marked on the HTML page (world-list-wanted.tsv: mesh, skin, note): the plan of every line"""
    bad = 0
    with open(path, encoding="utf-8-sig") as f: L = [l.rstrip("\r\n").split("\t") for l in f if l.strip() and not l.startswith("#")]
    for i, l in enumerate(L):
        if i: print("\n" + "-" * 78)
        bad += bool(plan(l[0], l[1] if len(l) > 1 else None))
        if len(l) > 2 and l[2]: print("Note: %s" % l[2])
    print("\n%d marked, %d not found" % (len(L), bad))
    return bool(bad)

def stats(mp=None):
    T = read("things")
    if mp:
        T = [dict(r, placed=str(maps_of(r).get(mp, 0))) for r in T if mp in maps_of(r)]
        if not T: print("no map '%s'" % mp); return 1
    def table(title, key):
        a, b, c = collections.Counter(), collections.Counter(), collections.Counter()
        for r in T:
            a[r[key]] += 1; n = int(r["placed"])
            if n: b[r[key]] += 1; c[r[key]] += n
        print("\n%-14s %8s %12s %12s" % (title, "rows", "placed rows", "copies"))
        for k in sorted(a, key=lambda k: (-a[k], k)): print("%-14s %8d %12d %12d" % (k, a[k], b[k], c[k]))
        print("%-14s %8d %12d %12d" % ("total", sum(a.values()), sum(b.values()), sum(c.values())))
    print("%s: %d mesh + skin rows, %d meshes" % (mp or "the whole game", len(T), len({r["mesh"] for r in T})))
    table("status", "status"); table("group", "group")
    if mp: return 0
    S = ["PROP", "OURS", "SWAPPABLE", "NEEDS-WORK", "ITEM", "PROTECTED", "STRUCTURE", "NOT-A-THING", "UNKNOWN"]
    M = collections.defaultdict(collections.Counter)
    for r in T:
        for k, n in maps_of(r).items(): M[k][r["status"]] += n
    print("\ncopies per map\n%-26s %s" % ("map", " ".join("%10s" % s[:10] for s in S)))
    for k in sorted(M, key=lambda k: (-sum(M[k].values()), k)): print("%-26s %s" % (k, " ".join("%10d" % M[k][s] for s in S)))
    I = read("items"); print("\nitems: %d; %s" % (len(I), ", ".join("%s %d" % x for x in collections.Counter(i["category"] for i in I).most_common())))
    return 0

def main(a):
    if "--check" in a:
        import gen_worldlist
        sys.argv = [sys.argv[0], "--check"] + a[1:] if a[0] == "--check" else sys.argv
        return gen_worldlist.main()
    if len(a) >= 2 and a[0] == "find": return find(" ".join(a[1:]))
    if len(a) in (2, 3) and a[0] == "why": return why(*a[1:])
    if len(a) in (2, 3) and a[0] == "plan": return plan(*a[1:])
    if a == ["page"]:
        import page
        return page.main()
    if len(a) == 2 and a[0] == "wanted": return wanted(a[1])
    if a and a[0] == "stats": return stats(*a[1:2])
    if len(a) >= 2 and a[0] == "harvest":
        import gen_worldlist
        return gen_worldlist.harvest(a[1:])
    print("\n".join(l[2:].rstrip() for l in open(__file__, encoding="utf-8") if l.startswith("#")))
    return 2

if __name__ == "__main__": sys.exit(main(sys.argv[1:]))
