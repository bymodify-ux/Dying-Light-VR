# gen_tips.py - the TIP ROWS of every sharp held weapon (physics plan 7.2 / 9.3: "per-weapon tip rows with a tip DIRECTION"; PHYSICS owns
# them while WEAPONS is paused). Writes src/ovr2xr/tip_table.inc. Data, not code: run it again when bladeline_table.inc or
# weaponphys_data.py change. No game files are read.
#
# INPUTS: src/ovr2xr/bladeline_table.inc (each in-hand mesh's shaft direction, tip and oh_ hit boxes in its Holder frame) and
# tools/weaponphys/weaponphys_data.py (M: mesh -> family; F: the family's parts with their role / edge / flags).
#
# THE RULE (test 36: a pick's point stands ~90 deg off its haft, so the tip is NOT always along the shaft):
#   THRUST  - a family with a pointed BLADE along the shaft (knives, swords, spears): one tip at the measured tip, pointing along the shaft.
#   HEAD    - a family with a pointed / edged HEAD or SPIKE (picks, pickaxes, axes, spiked clubs): the box end standing farthest OUT from
#             the shaft line (only boxes lying across the shaft); the tip points straight out from the shaft there. A second tip on the
#             opposite side when it stands out at least 70 % as far AND the family has no blunt back (a pickaxe's two arms, a double axe;
#             not a pick's hammer face or a felling axe's poll).
#   PLATE   - (test 38: the military shovel had no row) a family whose sharpened PLATE runs along the shaft (spades: a "plate" part with
#             an edge): one EDGE tip at the measured tip, pointing along the shaft - the front rim goes in edge-first.
#             (L2, test 45: eleven axes had no row - their hit boxes all run along the haft and the head is their WIDTH. Then the far rim of
#             the widest such box is the head's edge.)
#   kind    - 0 a blade (goes in along the shaft, comes out easily), 1 a HEAD (goes in by the swing, across the shaft; holds hard),
#             2 a HOOK (a sickle's or a scythe's blade: holds hard too).
#   width   - how wide the tip enters: a blade's width (2 x reach), a head point's thickness, an edge 4 cm; clamped 0.8-5 cm.
#   depth   - how far it can go in: the blade's measured length forward of the guard (thrust, <= 25 cm); a head's stand-out less the
#             haft's radius (3-20 cm).
import math, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import weaponphys_data as D  # noqa: E402

fl = r"(-?[0-9.]+(?:e-?[0-9]+)?)f"


def load_blade(path):
    t = open(path, encoding="utf-8").read()
    box_re = re.compile(r"\{ \{ " + fl + ", " + fl + ", " + fl + r" \}, \{ " + fl + ", " + fl + ", " + fl + r" \}, \{ " + fl + ", " +
                        fl + ", " + fl + r" \} \},")
    boxes = [tuple(float(g) for g in m.groups()) for m in box_re.finditer(t)]
    row_re = re.compile(r'\{ "([^"]+)", \{ ' + fl + ", " + fl + ", " + fl + r" \}, " + fl + r", (\d+), (\d+) \}")
    rows = []
    for m in row_re.finditer(t):
        b0, bn = int(m.group(6)), int(m.group(7))
        rows.append(dict(mesh=m.group(1), dir=[float(m.group(i)) for i in (2, 3, 4)], tip=float(m.group(5)), boxes=boxes[b0:b0 + bn]))
    return rows


def base_mesh(m):
    return re.sub(r"_dm_[a-z]$", "", m)


def family_of(mesh):
    spec = D.M.get(base_mesh(mesh))
    if spec is None:
        return None
    return D.F.get(spec[0] if isinstance(spec, tuple) else spec)


def dot(a, b): return sum(a[i] * b[i] for i in range(3))
def sub(a, b): return [a[i] - b[i] for i in range(3)]
def add(a, b): return [a[i] + b[i] for i in range(3)]
def mul(a, s): return [a[i] * s for i in range(3)]
def norm(a): return math.sqrt(dot(a, a))
def unit(a):
    n = norm(a)
    return [x / n for x in a] if n > 1e-9 else [0.0, 0.0, 0.0]
def radial(p, d): return sub(p, mul(d, dot(p, d)))
def clamp(x, lo, hi): return lo if x < lo else hi if x > hi else x


HOOKS = ("sickle", "scythe", "meat_hook")
# T1 (test 5 09:57:53: the crowbar "STUCK BY ITS EDGE" in a thigh with no rows, then came back to the hand): a family whose pointed HOOK
# part (role "hook") is its tip - the claw end is found as a HEAD is (the box end standing farthest out of the shaft) and holds as a hook
# (kind 2). Only the families named here: the claw hammer / reed knife / meat hook hooks are listed for MAIN, not changed.
HOOK_PART_FAMS = ("crowbar",)


def tips_for(row, fam):
    d = unit(row["dir"])
    parts = fam["parts"]
    out = []
    thrust = [p for p in parts if p["role"] == "blade" and "point" in p["flags"]]
    headRoles = ("head", "spike", "blade", "hook") if fam["key"] in HOOK_PART_FAMS else ("head", "spike", "blade")
    head = [p for p in parts if p["role"] in headRoles and ("point" in p["flags"] or p["edge"] != "none")
            and not (p["role"] == "blade" and "point" in p["flags"])]
    if thrust:
        p = thrust[0]
        # the blade's length: the along-shaft boxes' span forward of the hand (else 60 % of the tip)
        span = 0.0
        for b in row["boxes"]:
            c, l = b[0:3], b[3:6]
            if abs(dot(unit(l), d)) > 0.8:
                span = max(span, 2.0 * norm(l))
        depth = clamp(min(span, 0.6 * row["tip"]) if span > 0.0 else 0.6 * row["tip"], 0.05, 0.25)
        out.append(dict(p=mul(d, row["tip"]), axis=d, width=clamp(2.0 * p["reach"], 0.008, 0.05), depth=depth,
                        edge=p["edge"] != "none", how="thrust"))
    plate = [p for p in parts if p["role"] == "plate" and p["edge"] != "none"]
    if plate and not thrust:
        p = plate[0]
        span = 0.0
        for b in row["boxes"]:
            l = b[3:6]
            if abs(dot(unit(l), d)) > 0.8:
                span = max(span, 2.0 * norm(l))
        out.append(dict(p=mul(d, row["tip"]), axis=d, width=clamp(2.0 * p["reach"], 0.008, 0.05),
                        depth=clamp(min(span, 0.3 * row["tip"]) if span > 0.0 else 0.3 * row["tip"], 0.05, 0.15), edge=True,
                        how="plate"))
    if head:
        hp = head[0]
        isPoint = any("point" in p["flags"] for p in head)
        cands = []
        for b in row["boxes"]:
            c, l, w = b[0:3], b[3:6], b[6:9]
            if abs(dot(unit(l), d)) > 0.8:   # a box along the shaft (the haft, a blade) is not a head
                continue
            for e in (add(c, l), sub(c, l), add(c, w), sub(c, w)):
                cands.append(e)
        if not cands and not isPoint:   # L2: the head is the width of a box along the haft
            for b in row["boxes"]:
                for e in (add(b[0:3], b[6:9]), sub(b[0:3], b[6:9])):
                    if norm(radial(e, d)) >= 0.045:
                        cands.append(e)
        cands.sort(key=lambda e: -norm(radial(e, d)))
        if cands:
            first = cands[0]
            r1 = norm(radial(first, d))
            pick = [first]
            u1 = unit(radial(first, d))
            blunt = any(p["role"] in ("poll", "face") or "face" in p["flags"] for p in parts if p is not hp)
            # a blunt back (a pick's hammer, a felling axe's poll) is not a second tip; nor is anything for a claw (T1: one claw - the
            # broken crowbar's extra box behind the hand is not a second hook)
            for e in ([] if blunt or hp["role"] == "hook" else cands[1:]):
                if norm(radial(e, d)) >= 0.7 * r1 and dot(unit(radial(e, d)), u1) < -0.5:
                    pick.append(e)
                    break
            for e in pick:
                r = norm(radial(e, d))
                if r < 0.04:   # nothing stands out of the shaft (a head in line with it): no head tip
                    continue
                width = clamp(hp["thick"], 0.008, 0.03) if isPoint else 0.04
                t = dict(p=e, axis=unit(radial(e, d)), width=width, depth=clamp(r - 0.02, 0.03, 0.20), edge=not isPoint,
                         how="head")
                if hp["role"] == "hook":   # T1: a claw holds as a hook
                    t["kind"] = 2
                    t["how"] = "hook"
                out.append(t)
    if fam["key"] in HOOKS:
        for t in out:
            t["kind"] = 2
    return out[:3]


def ff(x):
    s = "%.4f" % x
    return ("0.0000" if s == "-0.0000" else s) + "f"


def main():
    rows = load_blade(os.path.join(ROOT, "src", "ovr2xr", "bladeline_table.inc"))
    lines = []
    nMesh = 0
    for row in rows:
        fam = family_of(row["mesh"])
        if not fam:
            continue
        ts = tips_for(row, fam)
        if not ts:
            continue
        nMesh += 1
        for t in ts:
            lines.append('    { "%s", { %s, %s, %s }, { %s, %s, %s }, %s, %s, %d, %d },   // %s %s (%s)' % (
                row["mesh"], ff(t["p"][0]), ff(t["p"][1]), ff(t["p"][2]), ff(t["axis"][0]), ff(t["axis"][1]), ff(t["axis"][2]),
                ff(t["width"]), ff(t["depth"]), 1 if t["edge"] else 0, t.get("kind", 1 if t["how"] == "head" else 0), t["how"], "edge" if t["edge"] else "point", fam["key"]))
    text = ("// GENERATED by tools/weaponphys/gen_tips.py from bladeline_table.inc + weaponphys_data.py - do not edit; run the script.\n"
            "// The tip rows of every sharp held weapon (physics plan 7.2 / 9.3): per mesh (NormMesh names, damaged variants included), up to\n"
            "// 3 tips: the point in the Holder frame (m), the unit direction it pierces along, its width and max depth (m), 1 = an edge,\n"
            "// 0 a blade / 1 a head / 2 a hook (how hard it holds in a body).\n"
            "// Include AFTER tip_logic.h (TipRow).\n"
            "const ::tip::TipRow kTipRows[] = {\n" + "\n".join(lines) + "\n};\n"
            "constexpr unsigned kTipRowsN = sizeof(kTipRows) / sizeof(kTipRows[0]);\n")
    path = os.path.join(ROOT, "src", "ovr2xr", "tip_table.inc")
    open(path, "w", encoding="utf-8", newline="\n").write(text)
    print("tip_table.inc: %d tips over %d meshes" % (len(lines), nMesh))


if __name__ == "__main__":
    main()
