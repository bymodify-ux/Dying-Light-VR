#!/usr/bin/env python3
# check_log.py - checks the physical weapon inventory against what the GAME did in a test (WEAPONS P0 item 2).
#
#   python tools/weaponphys/check_log.py <log zip | mod_logs folder | log file ...> [--record]
#
#   --record  also merge every raw mesh spelling met (and the body it must find) into src/tests/weaponphys_met_meshes.inc, the
#             fixture weaponphys_logic_test runs FindBody over (P1: the name join). Run it on every new test's zip.
#
# Reads dlvr_physics.log and dlvr_ovr2xr.log (from the zip Jay sends, or a folder, or the files) and the inventory's own
# generated data (tools/weaponphys/page/data.json - regenerate first if weaponphys_data.py changed), and reports:
#   1. MASS     every "[PHYSDMG] '<mesh>' weighed by the engine: X kg" against the table's mass; over x2 apart is FLAGGED.
#               The engine number is a dropped copy's physics body (Havok), often not a real weight - a flag is a question
#               ("is the table or the engine wrong?"), answered in weaponphys_data.py or in the notes, never by copying it blindly.
#   2. MISSING  every mesh met in play ([PHYSDMG] PROFILE, [AFWCAT] WeaponVis, weighed by the engine, [PROPINDEX] DroppedItem)
#               that has no body. Pass = zero weapon meshes missing.
#   3. PROFILE  every body whose edges / points physdmg's oh_ box profile disagrees with (P1: the profile should come from here).
#   4. NAMES    the raw mesh spellings met (_hq, _dm_b, .msh) - FindBody must accept each one in P1.
#   5. SURFACE  the engine's own surface ids on the mesh ([SURFACE] '<mesh>.msh': N surface param(s)) against the materials'
#               surfaces - information only (the id meaning per mesh part is not reverse-engineered yet).
# Exit code: 1 when a weapon mesh is missing or a mass is flagged (over x2 and not explained in weaponphys_data.ENGINE_MASS_NOTES),
# else 0.
import io, json, os, re, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from weaponphys_data import ENGINE_MASS_NOTES, HELD_NOT_WEAPONS, PROFILE_NOTES  # noqa: E402  - written up there = explained
SURF = ["Unknown", "Flexible", "Fire", "Water", "Snow", "Sand", "Gravel", "Grass", "Ground", "Mud", "Flesh", "Rubber", "Wood", "Plastic",
        "Tarmac", "Glass", "Ice", "Metal", "Stone"]
LOGS = ("dlvr_physics.log", "dlvr_ovr2xr.log")
NOT_WEAPONS = re.compile(r"^(player_|body_|zombie|hand|arm_|fpp_|item_bag|crate|box_)")   # + weaponphys_data.HELD_NOT_WEAPONS


def read_logs(args):
    out = {}
    for a in args:
        if a.lower().endswith(".zip"):
            with zipfile.ZipFile(a) as z:
                for n in z.namelist():
                    if os.path.basename(n) in LOGS:
                        out[os.path.basename(n)] = z.read(n).decode("utf-8", "replace")
        elif os.path.isdir(a):
            for root, _, files in os.walk(a):
                for f in files:
                    if f in LOGS:
                        out[f] = open(os.path.join(root, f), encoding="utf-8", errors="replace").read()
        else:
            out[os.path.basename(a)] = open(a, encoding="utf-8", errors="replace").read()
    return out


def norm(raw):
    """The spelling the table uses: no folder, no .msh, no _hq; damaged meshes (_dm_b) fall back to the clean one."""
    m = raw.strip().strip("'").lower().replace("\\", "/").split("/")[-1]
    if m.endswith(".msh"):
        m = m[:-4]
    if m.endswith("_hq"):
        m = m[:-3]
    return m


def lookup(m, bodies):
    if m in bodies:
        return m
    i = m.find("_dm_")
    if i > 0 and m[:i] in bodies:
        return m[:i]
    return None


def main():
    if len(sys.argv) < 2:
        print(__doc__ if __doc__ else "usage: check_log.py <log zip | folder | files>")
        return 2
    record = "--record" in sys.argv
    logs = read_logs([a for a in sys.argv[1:] if a != "--record"])
    if not logs:
        print("no dlvr_physics.log / dlvr_ovr2xr.log found in", sys.argv[1:])
        return 2
    data = json.load(open(os.path.join(HERE, "page", "data.json"), encoding="utf-8"))
    bodies = {b["m"]: b for b in data["bodies"]}
    mats = {m["n"]: m for m in data["materials"]}
    text = "\n".join(logs.values())
    print("check_log: %s | inventory %d bodies" % (", ".join("%s %d lines" % (k, v.count("\n")) for k, v in sorted(logs.items())),
                                                   len(bodies)))

    met = {}   # raw spelling -> where
    def saw(raw, where):
        met.setdefault(raw.strip("'"), set()).add(where)

    weighed = {}
    for mm in re.finditer(r"\[PHYSDMG\] '([^']+)' weighed by the engine: ([\d.]+) kg", text):
        weighed.setdefault(mm.group(1), []).append(float(mm.group(2)))
        saw(mm.group(1), "weighed")
    profiles = {}
    for mm in re.finditer(r"\[PHYSDMG\] PROFILE '([^']+)'[^\n]*?-> (\d+) edges, (\d+) points, (\d+) blunt faces[^\n]*?\| ([\d.]+) kg", text):
        profiles[mm.group(1)] = (int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), float(mm.group(5)))
        saw(mm.group(1), "profile")
    for mm in re.finditer(r"WeaponVis '([\w.]+)'", text):
        saw(mm.group(1), "held")
    for mm in re.finditer(r"\[PROPINDEX\] \+ DroppedItem \S+ '([^']+)'", text):
        saw(mm.group(1), "dropped")
    surfaces = {}
    for mm in re.finditer(r"\[SURFACE\] '([^']+)': (\d+) surface param\(s\) at \S+: ([0-9A-F ]+)", text):
        n, b = int(mm.group(2)), bytes.fromhex(mm.group(3).replace(" ", ""))
        ids = [int.from_bytes(b[4 * i:4 * i + 4], "little") for i in range(min(n, len(b) // 4))]
        surfaces[norm(mm.group(1))] = ids

    flagged, missing = 0, []
    # ---- 1. MASS
    print("\n== 1. MASS: engine (a dropped copy's physics body) against the table")
    for raw in sorted(weighed):
        k = lookup(norm(raw), bodies)
        eng = sum(weighed[raw]) / len(weighed[raw])
        if not k:
            print("  %-28s engine %.2f kg | NO BODY" % (raw, eng))
            continue
        tab = bodies[k]["mass"]
        r = max(eng, tab) / max(1e-6, min(eng, tab))
        note = ENGINE_MASS_NOTES.get(k)
        bad = r > 2.0 and not note
        flagged += bad
        verdict = "*** FLAGGED (over x2) - fix weaponphys_data.py or explain it in ENGINE_MASS_NOTES ***" if bad else \
            ("explained: " + note if r > 2.0 else "ok")
        print("  %-28s engine %.2f kg | table %.2f kg | x%.1f %s" % (raw, eng, tab, r, verdict))

    # ---- 2. MISSING
    print("\n== 2. MISSING: meshes met in play with no body")
    for raw in sorted(met):
        n = norm(raw)
        if lookup(n, bodies):
            continue
        weapon = not NOT_WEAPONS.match(n) and n not in HELD_NOT_WEAPONS
        if weapon:
            missing.append(n)
        print("  %-32s (%s)%s" % (raw, ", ".join(sorted(met[raw])), " *** WEAPON WITH NO BODY ***" if weapon else
                                           " - not a weapon" + (": " + HELD_NOT_WEAPONS[n] if n in HELD_NOT_WEAPONS else "")))
    if not any(not lookup(norm(r), bodies) for r in met):
        print("  none - every mesh met has a body")

    # ---- 3. PROFILE
    print("\n== 3. PROFILE: physdmg's oh_ box profile against the table (edges / points / mass)")
    for raw in sorted(profiles):
        k = lookup(norm(raw), bodies)
        e, p, f, kg = profiles[raw]
        if not k:
            print("  %-28s physdmg %d edges %d points %.2f kg | NO BODY" % (raw, e, p, kg))
            continue
        b = bodies[k]
        te = sum(1 for q in b["parts"] if q[3] != "none")
        tp = sum(1 for q in b["parts"] if "point" in q[4])
        notes = []
        if (e > 0) != (te > 0):
            notes.append("edges: physdmg %d, table %d" % (e, te))
        if (p > 0) != (tp > 0):
            notes.append("points: physdmg %d, table %d" % (p, tp))
        if max(kg, b["mass"]) / max(1e-6, min(kg, b["mass"])) > 2:
            notes.append("mass: physdmg %.2f kg, table %.2f kg" % (kg, b["mass"]))
        if notes and PROFILE_NOTES.get(k) and any(x.startswith(("edges", "points")) for x in notes):
            notes.append("decided: " + PROFILE_NOTES[k])
        print("  %-28s %s" % (raw, "DISAGREES - " + "; ".join(notes) + " (P1: physdmg takes the table's)" if notes else "agrees"))

    # ---- 4. NAMES
    print("\n== 4. NAMES: raw spellings met -> the body FindBody must find (P1)")
    for raw in sorted(met):
        k = lookup(norm(raw), bodies)
        if k and raw != k:
            print("  %-34s -> %s" % (raw, k))

    # ---- 5. SURFACE
    print("\n== 5. SURFACE: engine surface ids on the mesh against the table's materials (information only)")
    for m in sorted(surfaces):
        k = lookup(m, bodies)
        if not k:
            continue
        eng = sorted({SURF[i] if i < len(SURF) else "id%d" % i for i in surfaces[m]})
        tab = sorted({mats[q[2]]["s"] for q in bodies[k]["parts"]})
        print("  %-28s engine %s | table %s" % (m, ", ".join(eng), ", ".join(tab)))

    if record:
        path = os.path.normpath(os.path.join(HERE, "..", "..", "src", "tests", "weaponphys_met_meshes.inc"))
        rows = {}
        if os.path.isfile(path):
            for mm in re.finditer(r'\{ "([^"]+)", "([^"]+)" \}', open(path, encoding="utf-8").read()):
                rows[mm.group(1)] = mm.group(2)
        before = len(rows)
        for raw in met:
            k = lookup(norm(raw), bodies)
            if k:
                rows[raw] = k
        out = ["// GENERATED by tools/weaponphys/check_log.py --record - every mesh spelling met in a test's logs and the body FindBody",
               "// must return for it (merged across tests; never edit by hand). Included by weaponphys_logic_test.cpp.",
               "struct MetMesh { const char* raw; const char* body; };",
               "const MetMesh kMetMeshes[] = {"]
        out += ['    { "%s", "%s" },' % (r, rows[r]) for r in sorted(rows)]
        out += ["};", ""]
        open(path, "w", encoding="utf-8", newline="\n").write("\n".join(out))
        print("\n== RECORDED %d mesh spellings (%d new) in %s" % (len(rows), len(rows) - before, os.path.relpath(path)))

    print("\n== RESULT: %d mass(es) flagged, %d weapon mesh(es) with no body -> %s" % (
        flagged, len(missing), "PASS" if not flagged and not missing else "FAIL"))
    return 1 if flagged or missing else 0


if __name__ == "__main__":
    sys.exit(main())
