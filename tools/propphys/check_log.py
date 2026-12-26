#!/usr/bin/env python3
# check_log.py - read a test's logs for the PROPS department (plan P0 item 4). Run it on every log zip Jay sends:
#
#   python tools/propphys/check_log.py <log zip | folder | file> [...] [--no-save]
#
#  1. HARVEST: every prop the prop index met ('[PROPINDEX] + <class> <ptr> '<mesh>' ...') goes into tools/propphys/seen_props.tsv - mesh,
#     game class, first state, times met, local box, the engine's own mass, the maps it was met on. A log already harvested is skipped
#     (tools/propphys/seen_logs.txt keeps each log's first line), so running a zip twice never double-counts.
#  2. UNLISTED: meshes that no inventory family names (the '[PROPCAT] UNLISTED' lines and every met mesh the table misses), most met
#     first - the next batch of families for propphys_data.py.
#  3. REVIEW: every 'REAL WEIGHT' change bigger than x5 either way (engine X kg -> Y kg) - a wrong family match or a wrong mass shows here.
#  4. P0 PROOF: the table loaded (READY line), SetMass faults, weights written by source, climbing yields (HAND ON PROP vs [CLIMB] WALL grip),
#     grip misses, and the frame interval (the [AFWALT] 5 s windows) for the cost check.
#  5. P2 PROOF: the level probe (READY, and every GRIP MISS that names a static mesh with the game's swap-list verdict), actors waking
#     props ([HEAVY] ACTOR PUSH), weighed-down props yielding the climb back (WEIGHED DOWN - climbable), thrown weapons refused as props.
#  7. SURFACES (F2): every mesh whose logged surface id ([SURFACE] '<mesh>': .. surface param(s) at ..: <id>) disagrees with the surface of
#     its family's main material - a wrong family, or one that needs a row in propphys_data.py's MESH_PINS.
#  6. P3 PROOF: the static swap found (READY), statics swapped into props ([PROPS] SWAP), the session's squeeze summary (the share of misses
#     that touched NOTHING - the pass is under 10 %), the part held and hold mode ([HEAVY] ... HOLDS part), hazards, loot refused.
# The map of a line: the game's own logs say 'Loading level <name>' with the time of day; the physics log's lines carry the same clock.
# Reads only. Writes only seen_props.tsv / seen_logs.txt (names and numbers, never the game's files).
import collections, glob, io, os, re, statistics, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SEEN_PATH = os.path.join(HERE, "seen_props.tsv")
SEEN_LOGS = os.path.join(HERE, "seen_logs.txt")

def norm_mesh(m):
    m = m.strip().strip('"').lower().replace("\\", "/").split("/")[-1]
    while m.endswith(".msh"): m = m[:-4]
    return m

# ------------------------------------------------------------------ the seen file
SEEN_HEAD = ("# props the prop index met in play (tools/propphys/check_log.py): mesh, game class, first state, times met, local box (m), "
             "the engine's own mass (kg, 0 = only a box guess), maps\n")

def load_seen():
    seen = {}
    if os.path.isfile(SEEN_PATH):
        for line in open(SEEN_PATH, encoding="utf-8"):
            if line.startswith("#") or not line.strip(): continue
            f = line.rstrip("\n").split("\t")
            f += [""] * (7 - len(f))
            seen[f[0]] = dict(cls=f[1], kind=f[2], n=int(f[3]), box=f[4], engineKg=float(f[5] or 0.0),
                              maps=set(m for m in f[6].split(",") if m))
    return seen

def save_seen(seen):
    o = io.StringIO()
    o.write(SEEN_HEAD)
    for k in sorted(seen):
        s = seen[k]
        o.write("%s\t%s\t%s\t%d\t%s\t%s\t%s\n" % (k, s["cls"], s["kind"], s["n"], s["box"], ("%.1f" % s["engineKg"]) if s["engineKg"] else "0",
                                                ",".join(sorted(s["maps"]))))
    open(SEEN_PATH, "w", encoding="utf-8", newline="\n").write(o.getvalue())

# ------------------------------------------------------------------ reading logs
def texts(paths):
    """(name, text) of every log in the given zips / folders / files"""
    out = []
    for p in paths:
        if os.path.isdir(p):
            for f in sorted(glob.glob(os.path.join(p, "**", "*.log"), recursive=True)):
                out.append((os.path.relpath(f, p), open(f, encoding="latin1").read()))
        elif p.lower().endswith(".zip"):
            with zipfile.ZipFile(p) as z:
                for n in sorted(z.namelist()):
                    if n.lower().endswith(".log"): out.append((n, z.read(n).decode("latin1")))
        elif os.path.isfile(p):
            out.append((os.path.basename(p), open(p, encoding="latin1").read()))
    return out

def secs(hms):
    h, m, s = hms.split(":")
    return int(h) * 3600 + int(m) * 60 + float(s)

LEVEL = re.compile(r"\{(\d\d:\d\d:\d\d\.\d+)\}.*?Loading level <([^>]+)>")
STAMP = re.compile(r"^\[(\d\d:\d\d:\d\d\.\d+)\] ", re.M)
PROPLINE = re.compile(r"\[(\d\d:\d\d:\d\d\.\d+)\] \[PROPINDEX\] \+ (\w+) [0-9A-Fa-f]+ '([^']*)' - (running|frozen), ([0-9.]+) kg"
                      r"( \(guessed from the box\)| REAL| \(the engine's\))?(?: \(the engine had ([0-9.]+)\))?, box ([0-9.]+) x ([0-9.]+) x ([0-9.]+) m")
UNLISTED = re.compile(r"\[PROPCAT\] UNLISTED '([^']*)' \((\w+), (running|frozen)")
SEELINE = re.compile(r"\[(\d\d:\d\d:\d\d\.\d+)\] \[HEAVY\] SEE (\w+) [0-9A-Fa-f]+ '([^']*)' - (running|frozen), ([0-9.]+) kg")
UNLISTED_T = re.compile(r"\[(\d\d:\d\d:\d\d\.\d+)\] \[PROPCAT\] UNLISTED '([^']*)' \((\w+), (running|frozen), box ([0-9.]+) x ([0-9.]+) x ([0-9.]+) m")
REALW = re.compile(r"\[PROPS\] REAL WEIGHT '([^']*)' \S+ \((.*?), (\w+)(?:, from the ([^)]*))?\): engine ([0-9.]+) kg -> ([0-9.]+) kg")

SURFLINE = re.compile(r"\[SURFACE\] '([^']+)': \d+ surface param\(s\) at [0-9A-Fa-f]+: ([0-9A-Fa-f]{2}) ")

def surface_rows(logs):
    """[(mesh, the game's surface, family, its main material, that material's surface, agrees, the smaller parts that do)] for every mesh with a logged surface id"""
    import gen_propphys as G
    D, table, tokens = G.D, G.load_table_meshes(), G.token_order()
    surfOf = {r[0]: r[7] for r in list(D.SHARED_MATERIALS) + list(D.PROP_MATERIALS)}
    got = {}
    for _, t in logs:
        for m in SURFLINE.finditer(t): got[norm_mesh(m.group(1))] = int(m.group(2), 16)
    rows = []
    for mesh, sid in sorted(got.items()):
        fam = table.get(mesh) or G.family_of(mesh, tokens)[0]
        game = G.SURF[sid] if sid < len(G.SURF) else "id %d" % sid
        if not fam or mesh.startswith("wn_"): continue
        parts = [p for p in D.FAMILIES[fam]["parts"] if p["role"] != "contents"]
        if not parts: continue
        mat = max(parts, key=lambda p: p["share"])["mat"]
        other = sorted(p["role"] for p in parts if surfOf[p["mat"]] == game)   # a smaller part that does match (a bucket's wire handle)
        rows.append((mesh, game, fam, mat, surfOf[mat], game == surfOf[mat], ", ".join(other)))
    return rows

def levels(logs):
    ev = []
    for _, t in logs:
        for m in LEVEL.finditer(t): ev.append((secs(m.group(1)), m.group(2)))
    return sorted(ev)

def map_at(ev, t):
    cur = ""
    for s, name in ev:
        if s <= t: cur = name
        else: break
    return cur

def log_ids(logs):
    return ["%s|%s" % (n, t.split("\n", 1)[0].strip()) for n, t in logs if "[PROPINDEX]" in t]

# ------------------------------------------------------------------ the report
def harvest(paths, save=True, out=sys.stdout):
    logs = texts(paths)
    ev = levels(logs)
    seen = load_seen()
    done = set(open(SEEN_LOGS, encoding="utf-8").read().split("\n")) if os.path.isfile(SEEN_LOGS) else set()
    ids = log_ids(logs)
    fresh = [i for i in ids if i not in done]
    w = out.write
    met = collections.Counter()
    unl = collections.Counter()
    unlInfo = {}
    big, real, faults, ready = [], collections.Counter(), [], []
    onProp, climb, miss, frames = [], [], [], []
    lvReady, actor, weighed, thrown = [], [], [], []
    swapReady, swaps, sqSum, holds, hazard, loot = [], [], [], [], [], []
    for name, t in logs:
        if "[PROPINDEX]" not in t and "[AFWALT]" not in t: continue
        harvestThis = save and ("%s|%s" % (name, t.split("\n", 1)[0].strip())) in fresh
        for m in PROPLINE.finditer(t):
            mesh = norm_mesh(m.group(3))
            if not mesh: continue
            met[mesh] += 1
            mp = map_at(ev, secs(m.group(1)))
            # test 28d's build: a running prop's engine mass had no tag; later builds say "(the engine's)"
            eng = float(m.group(7)) if m.group(7) else (float(m.group(5)) if m.group(6) == " (the engine's)" or (m.group(6) is None and m.group(4) == "running") else 0.0)
            s = seen.setdefault(mesh, dict(cls=m.group(2), kind=m.group(4), n=0, box="%s x %s x %s" % m.group(8, 9, 10), engineKg=0.0,
                                           maps=set()))
            if harvestThis:
                s["n"] += 1
                if mp: s["maps"].add(mp)
                if eng and not s["engineKg"]: s["engineKg"] = eng
        # props the index met after its '+' lines stopped: a hand saw them, or they were unlisted (class, state; box when given)
        for rx, boxed in ((SEELINE, False), (UNLISTED_T, True)):
            for m in rx.finditer(t):
                mesh = norm_mesh(m.group(3) if rx is SEELINE else m.group(2))
                cls = m.group(2) if rx is SEELINE else m.group(3)
                if not mesh or mesh in met: continue
                met[mesh] += 0
                s = seen.setdefault(mesh, dict(cls=cls, kind=m.group(4), n=0, box=("%s x %s x %s" % m.group(5, 6, 7)) if boxed else "?",
                                               engineKg=0.0, maps=set()))
                if harvestThis and s["n"] == 0:
                    s["n"] = 1
                    mp = map_at(ev, secs(m.group(1)))
                    if mp: s["maps"].add(mp)
        for m in UNLISTED.finditer(t):
            k = norm_mesh(m.group(1))
            unl[k] += 1
            unlInfo[k] = "%s, %s" % (m.group(2), m.group(3))
        for m in REALW.finditer(t):
            src = m.group(4) or "?"
            real[src] += 1
            a, b = float(m.group(5)), float(m.group(6))
            if a > 0 and b > 0 and max(a / b, b / a) > 5.0:
                big.append("%s: engine %.1f kg -> %.1f kg (x%.1f, %s, from the %s)" % (norm_mesh(m.group(1)), a, b, b / a, m.group(2), src))
        faults += re.findall(r"\[PROPS\] \*\*\* SetMass FAULTED.*", t)
        faults += re.findall(r"\[PROPS\] REAL WEIGHT .*centre-of-mass write FAULTED.*", t)
        ready += re.findall(r"\[PROPINDEX\] (?:READY|\*\*\* REFUSED).*", t)
        onProp += re.findall(r"\[HEAVY\] HAND ON PROP .*", t)
        climb += re.findall(r"\[CLIMB\] WALL grip.*", t)
        miss += re.findall(r"\[HEAVY\] GRIP MISS .*", t)
        lvReady += re.findall(r"\[PROPINDEX\] level probe .*", t)
        actor += re.findall(r"\[HEAVY\] ACTOR PUSH .*", t)
        weighed += re.findall(r"\[HEAVY\] HAND ON PROP .*WEIGHED DOWN.*", t)
        thrown += re.findall(r"\[PROPINDEX\] - .* is the game's thrown weapon.*", t)
        swapReady += re.findall(r"\[PROPS\] static swap .*", t)
        swaps += re.findall(r"\[PROPS\] SWAP .*", t)
        sqSum += re.findall(r"\[HEAVY\] SQUEEZES \(session\).*", t)
        holds += re.findall(r"\[HEAVY\] \w+ hand HOLDS part .*", t)
        hazard += re.findall(r"\[PROPS\] HAZARD .*", t)
        loot += re.findall(r"\[PROPINDEX\] - .* is loot.*", t)
        frames += [float(x) for x in re.findall(r"\[AFWALT\] window [0-9.]+ s .*?interval mean ([0-9.]+) ms", t)]

    # the families the current table gives each met mesh (the generator's matcher)
    sys.path.insert(0, HERE)
    try:
        import gen_propphys as G
        table = G.load_table_meshes()
        tokens = G.token_order()
        def fam(m):
            if m in table and table[m]: return table[m]
            return G.family_of(m, tokens)[0]
    except Exception as e:   # the report still runs without the generator
        w("(the inventory table could not be read: %s)\n" % e)
        fam = lambda m: None
    try:
        import propphys_data as PD
        never = lambda m, cls: "#" in m or cls.startswith(tuple(PD.NEVER_CLASSES)) or cls in PD.THROWN_CLASSES or cls in PD.LOOT_CLASSES or any(
            w in PD.NEVER_WORDS for w in re.split(r"[_\-\.]+|\d+", m) if w)
    except Exception:
        never = lambda m, cls: False
    # what the log called UNLISTED but the CURRENT data now covers (a family added since) or excludes (a door): reported, not listed
    covered = {}
    for m in list(unl):
        cls = seen.get(m, {}).get("cls", unlInfo.get(m, "").split(",")[0])
        f = fam(m)
        if f or never(m, cls):
            covered[m] = f or "never a prop"
            del unl[m]
    skip = ("AIRelict", "AIRelictParticle", "DroppedItem")
    for mesh in met:
        cls = seen.get(mesh, {}).get("cls", "")
        if cls not in skip and not mesh.startswith("wn_") and not fam(mesh) and not never(mesh, cls):
            unl[mesh] += 0
            unlInfo.setdefault(mesh, "%s, met %d times" % (cls, met[mesh]))

    w("== props check: %d log files, %d level loads (%s)\n" % (len(logs), len(ev), ", ".join(sorted(set(n for _, n in ev))) or "no game log"))
    w("-- P0.1 the table: %s\n" % (ready[-1] if ready else "NO [PROPINDEX] READY line"))
    w("   real weights written: %s | faults: %d%s\n" % (", ".join("%d from the %s" % (n, s) for s, n in sorted(real.items())) or "none",
                                                      len(faults), "" if not faults else "\n     " + "\n     ".join(faults[:10])))
    w("-- P0.6 climbing: %d HAND ON PROP lines, %d [CLIMB] WALL grip lines, %d GRIP MISS lines\n" % (len(onProp), len(climb), len(miss)))
    for l in onProp[:8]: w("     %s\n" % l[:200])
    for l in miss[:8]: w("     %s\n" % l[:200])
    if frames:
        f = sorted(frames)
        w("-- P0.7 cost: %d frame windows, interval mean median %.1f ms (p10 %.1f, p90 %.1f)\n" % (
            len(f), statistics.median(f), f[len(f) // 10], f[min(len(f) - 1, len(f) * 9 // 10)]))
    statics = [l for l in miss if "static mesh '" in l]
    unread = [l for l in miss if "not read as a simple object" in l]
    w("-- P2 level probe: %s\n" % (lvReady[-1] if lvReady else "no [PROPINDEX] level probe line (a pre-P2 build)"))
    w("   GRIP MISS on a named static mesh: %d, on level geometry not read: %d\n" % (len(statics), len(unread)))
    sm = collections.Counter(re.search(r"static mesh '([^']*)' skin '([^']*)'.*? - (.*)", l).group(1, 2, 3) for l in statics)
    for (m, sk, v), n in sm.most_common(20): w("     %3d x %s (%s) - %s\n" % (n, m, sk, v[:150]))
    for l in unread[:5]: w("     %s\n" % l[:220])
    w("-- P2 actors: %d ACTOR PUSH lines\n" % len(actor))
    for l in actor[:10]: w("     %s\n" % l[:220])
    w("-- P2 weighed down: %d WEIGHED DOWN lines; thrown weapons refused: %d\n" % (len(weighed), len(thrown)))
    for l in (weighed[:6] + thrown[:4]): w("     %s\n" % l[:220])
    w("-- P3 static swap: %s\n" % (swapReady[-1] if swapReady else "no [PROPS] static swap line (a pre-P3 build)"))
    ok = [l for l in swaps if "NOW A PHYSICS OBJECT" in l]
    w("   %d SWAP lines, %d made a physics object\n" % (len(swaps), len(ok)))
    sw = collections.Counter(re.sub(r"#\d+", "#N", re.sub(r"[0-9]+\.[0-9]+ m", "X m", l.split(" - ", 1)[-1]))[:170] for l in swaps)
    for l, n in sw.most_common(12): w("     %3d x %s\n" % (n, l))
    w("-- P3 squeezes: %s\n" % (sqSum[-1][:260] if sqSum else "no SQUEEZES summary"))
    w("-- P3 hands on props: %d HOLDS lines, %d HAZARD lines, %d loot refused\n" % (len(holds), len(hazard), len(loot)))
    for l in (holds[:6] + hazard[:3] + loot[:2]): w("     %s\n" % l[:220])
    w("-- props met: %d meshes, %d sightings\n" % (len(met), sum(met.values())))
    w("-- UNLISTED (add these families, most met first): %d\n" % len(unl))
    for m in sorted(unl, key=lambda k: (-(unl[k] + met.get(k, 0)), k)):
        s = seen.get(m)
        w("     %-40s %s%s\n" % (m, unlInfo.get(m, ""), (" | box %s | maps %s" % (s["box"], ",".join(sorted(s["maps"])) or "?")) if s else ""))
    if covered:
        w("   (the log's UNLISTED now covered by the data: %s)\n" % ", ".join("%s -> %s" % kv for kv in sorted(covered.items())))
    w("-- REAL WEIGHT changes over x5 (review): %d\n" % len(big))
    for l in big: w("     %s\n" % l)
    sr = surface_rows(logs)
    off = [r for r in sr if not r[5]]
    w("-- F2 surfaces: %d meshes with a logged surface id and a family, %d DISAGREE with it\n" % (len(sr), len(off)))
    for mesh, game, fam, mat, surf, _, part in off:
        w("     %-34s the game says %-9s %s is %s (%s)%s\n" % (mesh, game + ",", fam, mat, surf, " - only its %s matches" % part if part else ""))
    if save:
        if fresh:
            save_seen(seen)
            with open(SEEN_LOGS, "a", encoding="utf-8", newline="\n") as f:
                for i in fresh: f.write(i + "\n")
            w("-- harvested %d new log file(s) into %s (%d meshes)\n" % (len(fresh), os.path.relpath(SEEN_PATH), len(seen)))
        else:
            w("-- nothing new to harvest (these logs were harvested before)\n")
    return seen

if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args:
        print(__doc__ or "usage: check_log.py <log zip | folder | file> [...] [--no-save]")
        sys.exit(2)
    harvest(args, save="--no-save" not in sys.argv)
