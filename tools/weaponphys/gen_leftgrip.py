#!/usr/bin/env python3
# gen_leftgrip.py - builds src/ovr2xr/leftgrip_table.inc: how the game holds every melee weapon and every gun in the
# RIGHT hand, so a weapon first drawn into the LEFT hand can be held as its mirror at once (plan section 10, L1 (a)).
#
#   python tools/weaponphys/gen_leftgrip.py            writes the file
#   python tools/weaponphys/gen_leftgrip.py --check    writes nothing; exit 1 if the file differs
#
# WHY A CLASS IS ENOUGH: each update the engine copies the hand's animated handholder onto the item's Holder (INV-136), so the hold is
# the animation set's, the same for every mesh of it. lid_item_poses.inc names the set of each mesh ("game-Stick", ...) and carries the
# item's ROOT in the socket frame; a mesh whose Holder sits on its root unturned gives the set's hold itself (REP below).
# THE GUNS (plan section 13, M2): their sets and meshes come from the game's own clips (gun_holds.txt, read_gun_holds.py). The two holds that
# are in both sources (Beretta, m16) must be the same, or nothing is written.
# PROOF, printed on every run: (1) the angle of each hold from the hand bone's frame against what the headset measured ([LEFT-GRIP]
# SOURCE lines, tests 29-45: melee 90.1, pistol 103.0, rifle 85.6 deg); (2) each mesh's blade side axis, hold against its own row.
import math, os, re, sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SRC = os.path.join(ROOT, "src", "ovr2xr", "lid_item_poses.inc")
OUT = os.path.join(ROOT, "src", "ovr2xr", "leftgrip_table.inc")
CLASSES = ["game-Stick", "game-Knife", "game-Stick2Close", "game-Stick2Heavy", "game-Beretta", "game-m16"]
REP = {"game-Stick": "wn_khopesh_a", "game-Knife": "wn_short_knife_f", "game-Stick2Close": "wn_golf_club",
       "game-Stick2Heavy": "axe_guardian", "game-Beretta": "wn_pistol_a", "game-m16": "wn_rifle_a"}
MEASURED = {"game-Stick": 90.1, "game-Beretta": 103.0, "game-m16": 85.6, "Shotgun_PA": 103.3}   # deg, the headset's own lines
GUNS = os.path.join(ROOT, "tools", "weaponphys", "gun_holds.txt")
GUN_CLIP = {"m_fpp_beretta_standpos": "game-Beretta", "m_fpp_rifle_a_standpose": "game-m16", "fpp_shotgun_pose": "Shotgun",
            "m_fpp_shotgun_pa_idle": "Shotgun_PA", "m_fpp_submachine_idle": "Submachinegun", "m_fpp_crossbow_standpose": "Crossbow",
            "fpp_chainsaw_a_standpose": "Chainsaw"}

# A mesh whose own root is turned against its Holder (about the shaft): the hold is the Holder's, so the table is right for it too - only
# this check, which compares roots, cannot see that.
TURNED_ROOT = {"dlc_stick_chicken"}

def rows():
    t = open(SRC, encoding="utf-8").read()
    num = re.compile(r"([+-][\d.]+)f")
    pat = re.compile(r'\{ "(\w+)",\s*// (\S+)[^\n]*\n\s*\{ \{([^}]*)\}, \{([^}]*)\} \},\s*\n\s*\{ \{([^}]*)\}, \{([^}]*)\} \}')
    return {m.group(1): (m.group(2), [float(x) for x in num.findall(m.group(3))], [float(x) for x in num.findall(m.group(5))])
            for m in pat.finditer(t)}

def guns():
    """{set: 3x4 hold}, {mesh: set} as the game's clips give them"""
    H, G = {}, {}
    for l in open(GUNS, encoding="utf-8"):
        w = l.split()
        if w[0] == "clip": H[GUN_CLIP[w[1]]] = [float(x) for x in w[2:]]
        elif w[0] == "gun": G[w[1]] = GUN_CLIP[w[2]]
    return H, G

def main():
    R = rows()
    H, G = guns()
    ALL = CLASSES + [c for c in GUN_CLIP.values() if c not in CLASSES]
    for c in CLASSES:
        _, r, t = R[REP[c]]
        h = [v for i in range(3) for v in (r[3 * i], r[3 * i + 1], r[3 * i + 2], t[i])]
        if c in H and max(abs(a - b) for a, b in zip(h, H[c])) > 0.001: sys.exit("%s: the game's clip and Jay's row differ - nothing written" % c)
        H[c] = h
    bad = 0
    for c in ALL:
        r = [H[c][4 * i + k] for i in range(3) for k in range(3)]
        a = math.degrees(math.acos(max(-1.0, min(1.0, (r[0] + r[4] + r[8] - 1) / 2))))
        if c in MEASURED:
            ok = abs(a - MEASURED[c]) < 0.2
            bad += not ok
            print("%-17s %6.2f deg, headset %5.1f  %s" % (c, a, MEASURED[c], "ok" if ok else "*** MISMATCH ***"))
        else:
            print("%-17s %6.2f deg, not measured in a headset" % (c, a))
    worst = 0.0
    n = 0
    for name, (c, r, _) in R.items():
        if c not in REP: continue
        p = R[REP[c]][1]
        d = max(-1.0, min(1.0, sum(p[3 * i] * r[3 * i] for i in range(3))))
        n += 1
        if name not in TURNED_ROOT: worst = max(worst, math.degrees(math.acos(d)))
    print("%d meshes; the side axis (across the edge) of each against its set's hold: worst %.2f deg" % (n, worst))
    if bad or worst > 1.0: sys.exit("the table would not hold a weapon as the game does - nothing written")
    for g, c in G.items():
        if g in R and R[g][0] in REP and R[g][0] != c: sys.exit("%s: %s in Jay's rows, %s in the game" % (g, R[g][0], c))
    rowCls = {name: R[name][0] for name in R if R[name][0] in REP}
    rowCls.update(G)
    n = len(rowCls)
    short = lambda c: c[5:] if c.startswith("game-") else c
    o = ["// GENERATED by tools/weaponphys/gen_leftgrip.py - do not edit. The game's RIGHT hold of each mesh, by animation set: the item's Holder",
         "// in the drawn right socket frame (3x4 row-major). Mesh names lower case, no folder, no .msh.",
         "constexpr int kHoldClassN = %d;" % len(ALL),
         "constexpr const char* kHoldClassName[kHoldClassN] = { %s };" % ", ".join('"%s"' % short(c) for c in ALL),
         "constexpr float kHoldClass[kHoldClassN][12] = {"]
    for c in ALL:
        o.append("    { " + ", ".join("%+.6ff" % v for v in H[c]) + " },   // %s (%s)" % (short(c), REP.get(c) or "the game's clip " + next(k for k in GUN_CLIP if GUN_CLIP[k] == c)))
    o += ["};", "struct HoldRow { const char* mesh; int cls; };", "constexpr HoldRow kHoldRows[] = {"]
    for name in sorted(rowCls): o.append('    { "%s", %d },' % (name, ALL.index(rowCls[name])))
    o += ["};", "constexpr int kHoldRowN = %d;" % n, ""]
    txt = "\n".join(o)
    if "--check" in sys.argv:
        old = open(OUT, encoding="utf-8", newline="").read().replace("\r", "") if os.path.isfile(OUT) else ""
        sys.exit(0 if old == txt else "leftgrip_table.inc is not what the data makes now")
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)

main()
