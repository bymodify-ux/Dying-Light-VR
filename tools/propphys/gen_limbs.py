#!/usr/bin/env python3
# gen_limbs.py - i2-props (PROPS, 2026-12-15): the real weight of every cut-off limb. The engine gives each of them 3.0 kg.
#
#   python tools/propphys/gen_limbs.py [--game "<Dying Light folder>"] [--check]
# Reads the game only. Output: src/ovr2xr/limb_weights.inc, src/ovr2xr/limb_boxes.inc (i3: what is DRAWN of each bone, in the bone's frame).
#
# WHAT A PIECE HOLDS, read from the meshes: a limb comes off with everything below the cut, and the cut lies just above the joint. The leg meshes are
# drawn in a standing person's frame (the ground at y 0, the knee at 0.52 for men), so their upper end says where they are cut: "upperleg" at
# 0.60 - 0.77 m, the lower third of the thigh, NOT the hip; "lowerleg" at 0.51 - 0.64, the knee; "foot" at 0.17 - 0.29, above the ankle. The arms
# likewise: "upperarm" ends 7 - 8 cm above "lowerarm". The thin end of a thigh or an arm holds less than its share of the length: SHARE below.
# PROOF BY VOLUME (2026-12-15, the drawn flesh and clothes x 1.07 kg/l against the sums here): zombie woman's arm 1.8 and 1.7 kg, her forearm and
# hand 1.5 and 1.3, a zombie man's leg 7.8 and 6.4, his lower leg 6.7 and 4.5. Clothes and shoes are drawn loose, so the mesh holds more.
import os, re, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import mesh_geom as MG               # noqa: E402

OUT = os.path.normpath(os.path.join(HERE, "..", "..", "src", "ovr2xr", "limb_weights.inc"))
BOXES = os.path.join(os.path.dirname(OUT), "limb_boxes.inc")
# percent of the body's weight, ONE segment of one side: (men, women). Plagenhoef, Evans, Abdelnour 1983, table 4, p. 171 (the table's scan at
# bionumbers.hms.harvard.edu, id 115457)
SEGMENTS = {"hand": (0.65, 0.50), "forearm": (1.87, 1.57), "upperarm": (3.25, 2.90), "foot": (1.43, 1.33), "calf": (4.75, 5.35), "thigh": (10.50, 11.75), "head": (8.26, 8.20)}
BODY = (73.0, 62.0)                  # kg: the mean man and woman exrx.net/Kinesiology/Segments.html gives beside such a table
# piece -> {bone: share of that segment's weight in it}; the shares below 1 are estimates from the cut's place
SHARE = {"hand": {"hand": 1.0}, "lowerarm": {"forearm": 1.0, "hand": 1.0}, "upperarm": {"upperarm": 0.25, "forearm": 1.0, "hand": 1.0},
         "foot": {"calf": 0.15, "foot": 1.0}, "lowerleg": {"calf": 1.0, "foot": 1.0}, "upperleg": {"thigh": 0.25, "calf": 1.0, "foot": 1.0}, "head": {"head": 1.0}}
CUT = {"upperleg": (0.60, 0.78), "lowerleg": (0.50, 0.65), "foot": (0.15, 0.30)}       # where the mesh may end, metres above the ground
WHOLE_ARM = {"zombie_woman_handl", "zombie_woman_b_handl"}        # called a hand, drawn as the arm up to y 1.39: weighed as "upperarm"
MESH = re.compile(r"^((?:zombie|survivor)\w*?)_(upperarm|lowerarm|hand|upperleg|lowerleg|foot|head)([lr]?)$")

def kg(segment, woman): return SEGMENTS[segment][woman] / 100 * BODY[woman]
def piece_kg(piece, woman): return sum(k * kg(s, woman) for s, k in SHARE[piece].items())

SEG = {"upperarm": "upperarm", "forearm": "forearm", "hand": "hand", "thigh": "thigh", "calf": "calf", "foot": "foot"}       # the bones that carry a body

def limb_boxes(parts, head):
    """[(bone, file box centre, half, drawn centre, half, how far the widest outfit stands out of it)], from the cut to the tip"""
    B = MG.bones(parts[0x10])
    if head:             # rigid: the mesh's own frame. An outfit is a face, a hair or a cap: the faces count
        faces = [b for b in B if b["geo"] and re.match(r"head(_|$)", b["name"])] or [b for b in B if b["geo"]]
        V = MG.collision(parts[0x10])[0][0]
        lo, hi = [min(v[a] for v in V) for a in range(3)], [max(v[a] for v in V) for a in range(3)]
        sets = [([b["centre"][a] - b["half"][a] for a in range(3)], [b["centre"][a] + b["half"][a] for a in range(3)]) for b in faces]
        return [("head", [(p + q) / 2 for p, q in zip(lo, hi)], [(q - p) / 2 for p, q in zip(lo, hi)]) + merge(sets)]
    def seg(i):
        while i >= 0 and B[i]["name"][2:] not in SEG: i = B[i]["parent"]
        return i
    got, n = {}, 0
    for _, P in MG.skinned(parts):
        n += 1
        per = {}
        for p, i in P:
            k = seg(i)
            if k < 0: raise ValueError("a vertex hangs on %s, no limb bone" % B[i]["name"])
            per.setdefault(k, []).append(MG.to_bone(B[k]["inv"], p))
        for k, L in per.items(): got.setdefault(k, []).append(([min(x[a] for x in L) for a in range(3)], [max(x[a] for x in L) for a in range(3)]))
    out = []
    for k in sorted(got):
        most = max(hi[0] - lo[0] for lo, hi in got[k])
        if most < 0.03 or len(got[k]) < 0.4 * n: continue        # the seam to the next bone, or one odd outfit: not drawn as a rule
        sets = [s for s in got[k] if s[1][0] - s[0][0] > 0.5 * most]       # not the wrist end of a glove, when others show the whole forearm
        out.append((B[k]["name"][2:], B[k]["centre"], B[k]["half"]) + merge(sets))
    return out

def merge(sets):
    """(centre, half, out): the middle outfit's bounds, and the widest one's overhang"""
    lo, hi = ([statistics.median(s[e][a] for s in sets) for a in range(3)] for e in (0, 1))
    out = max(max(max(lo[a] - s[0][a], s[1][a] - hi[a]) for a in range(3)) for s in sets)
    return [(p + q) / 2 for p, q in zip(lo, hi)], [(q - p) / 2 for p, q in zip(lo, hi)], out

def write(path, txt):
    if "--check" in sys.argv:
        same = os.path.isfile(path) and open(path, encoding="utf-8", newline="").read() == txt
        print("%s is %s" % (os.path.basename(path), "up to date" if same else "*** OUT OF DATE ***"))
        return 0 if same else 1
    open(path, "w", encoding="utf-8", newline="\n").write(txt)
    print("wrote " + path)
    return 0

def main():
    game = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else "D:/Steam/steamapps/common/Dying Light"
    names = set()
    for p in MG.meshfile.pack_paths(game):
        names |= {m for m in (MG.meshfile.norm_mesh(n) for n, t, _ in MG.meshfile.Pack(p).files if t == 0x10) if MESH.match(m)}
    parts, rows, odd = MG.read_parts(game, names), [], []
    for m in sorted(names):
        who, piece, _ = MESH.match(m).groups()
        b = MG.meshfile.body(parts[m][0x10])
        if piece in CUT:
            top = b["centre"][1] + b["half"][1]
            if not CUT[piece][0] <= top <= CUT[piece][1]: odd.append("%s ends at %.2f m" % (m, top))
        if (piece == "hand" and 2 * b["half"][1] > 0.3) != (m in WHOLE_ARM): odd.append("%s is %.2f m high" % (m, 2 * b["half"][1]))
        if m in WHOLE_ARM: piece = "upperarm"
        rows.append((m, "woman" in who, piece, piece_kg(piece, "woman" in who)))
    f = lambda v: "%.2ff" % v
    o = ["// GENERATED by tools/propphys/gen_limbs.py - do not edit. Real weights of cut-off limbs (AIRelict; the engine gives each 3.0 kg).",
         "//",
         "// A limb comes off with everything below the cut, and the cut lies just above the joint: \"upperleg\" is foot, calf and the lower third of the",
         "//   thigh, \"upperarm\" hand, forearm and the lower third of the upper arm, \"foot\" has the ankle on it. Read from the meshes.",
         "// Weights: shares of body weight by Plagenhoef, Evans, Abdelnour 1983, table 4; men %.0f kg, women %.0f kg. The cut segment's share is an" % BODY,
         "//   estimate. Nothing is taken off for a drained or rotten limb. \"head\" is head and neck.",
         "// BEWARE: the ragdoll's box of a cut bone still has the WHOLE bone's length (thigh 0.42 m, upper arm 0.29 m), but only its lower third is drawn:",
         "//   the far end of that box is empty air. Hold and hit with the third next to the knee or the elbow.",
         "struct LimbPart { const char* piece; const char* bone; float drawnShare; float manKg, womanKg; };     // drawnShare = of the bone's length",
         "const LimbPart kLimbParts[] = {"]
    for p, shares in SHARE.items():
        for s, k in shares.items(): o.append('    { "%s", "%s", %s, %s, %s },' % (p, s, {0.25: "0.33f", 0.15: "0.28f"}.get(k, "1.00f"), f(k * kg(s, 0)), f(k * kg(s, 1))))
    o += ["};",
          "// EVERY LIMB MESH of people and zombies; piece = the key into kLimbParts. Not here, no weight is known: men_bones_* and skeleton parts (bare",
          "//   bone), zombie_head_part_* (bits of a burst head), the boss's head.",
          "struct LimbRow { const char* mesh; const char* piece; bool woman; float kg; };", "const LimbRow kLimbs[] = {"]
    for m, w, p, k in rows: o.append('    { "%s", "%s", %s, %s },' % (m, p, "true" if w else "false", f(k)))
    txt = "\n".join(o + ["};", ""])
    print("%d limb meshes, %s" % (len(rows), "each cut where it should be" if not odd else "CHECK: " + "; ".join(odd)))
    if odd: return 1
    boxes = {m: limb_boxes(parts[m], p == "head") for m, _, p, _ in rows}
    apart = 0.0
    for m, bs in boxes.items():        # left and right are mirrored: y turns round
        if not m.endswith("l") or m[:-1] + "r" not in boxes or m in WHOLE_ARM: continue
        for a in bs:
            for b in (b for b in boxes[m[:-1] + "r"] if b[0] == a[0]): apart = max([apart] + [abs(a[4][k] - b[4][k]) for k in range(3)])
    print("limb boxes: left and right differ by at most %.0f mm in half size" % (1000 * apart))
    g = lambda v: ("%.3f" % (v + 0.0)).replace("-0.000", "0.000") + "f"
    g3 = lambda v: "{ %s }" % ", ".join(g(x) for x in v)
    o = ["// GENERATED by tools/propphys/gen_limbs.py - do not edit. What is DRAWN of each bone of a cut-off limb.",
         "//",
         "// All in the BONE'S OWN FRAME, metres: x runs along the bone, from its upper joint at 0 to the next one; a scaled zombie scales it.",
         "//   boneC, boneHalf = the bone's box in the mesh file (a head: its collision hull). [BODYMAP] shows the same numbers as \"skin c / half\".",
         "//     The ragdoll's box of that bone should be it; no log has shown that yet. It tells which of the limb's boxes a row is for.",
         "//   c, half = the box of what is drawn: the middle one of the outfits this mesh has. widestM = how far the widest outfit stands out of it.",
         "// From a ragdoll box to the drawn one: centre + turned(c - boneC), the same turn, half.",
         "// A BONE WITHOUT A ROW IS NOT DRAWN (by fewer than 2 outfits in 5): a \"foot\" has no calf, a \"hand\" no forearm, a survivor woman's leg no thigh:\n"
         "//   the stump hangs on the next bone and is in that one's box. The ragdoll box of a missing bone is air.",
         "// The fingers are in the hand's box, the toes in the foot's. A head: the mesh's own frame, y up, z to the face.",
         "struct LimbBox { const char* mesh; const char* bone; float boneC[3], boneHalf[3], c[3], half[3], widestM; };", "const LimbBox kLimbBoxes[] = {"]
    for m in boxes:
        for b in boxes[m]: o.append('    { "%s", "%s", %s, %s, %s, %s, %s },' % ((m, b[0]) + tuple(g3(x) for x in b[1:5]) + (g(b[5]),)))
    return write(OUT, txt) | write(BOXES, "\n".join(o + ["};", ""]))

if __name__ == "__main__": sys.exit(main())
