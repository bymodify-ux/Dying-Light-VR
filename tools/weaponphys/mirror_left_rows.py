#!/usr/bin/env python3
# mirror_left_rows.py - the weapons' LEFT grips in src/ovr2xr/lid_item_poses.inc must be the mirror image of their right ones (plan section
# 13, M2). Test 46: the 11 knife rows were turned half round (the blade pointed out of the wrong end of the fist). This rewrites ONLY the left
# rotation of a weapon's row that is more than 10 deg from the mirror wm::Hold(P, 0); positions and fingers are left as they are.
#
#   python tools/weaponphys/mirror_left_rows.py [--check]
#
# The file's own generator (tools/lid_item_poses.py) is not in this repo: a new lid_item_poses.inc needs this run again (--check tells).
import math, os, re, sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
POSES = os.path.join(ROOT, "src", "ovr2xr", "lid_item_poses.inc")
CONSTS = os.path.join(ROOT, "src", "ovr2xr", "wieldmirror_consts.inc")
NUM = re.compile(r"([+-][\d.]+)f")
# the two-sided rows of the weapon sets ("game-Knife", ...); loot, boxes and posed things keep Jay's own left hold
ROW = re.compile(r'(\{ "(\w+)",\s*// game-[^\n]*\n\s*\{ \{)([^}]*)(\}, \{)([^}]*)(\} \},\s*\n\s*\{ \{)([^}]*)(\}, \{)([^}]*)\}')

def main():
    c = [float(x) for x in NUM.findall(re.search(r"kWmChh\[12\] = \{([^}]*)\}", open(CONSTS, encoding="utf-8").read()).group(1))]
    C, t = [c[0], c[1], c[2], c[4], c[5], c[6], c[8], c[9], c[10]], [c[3], c[7], c[11]]
    raw = open(POSES, encoding="utf-8", newline="").read()
    fixed, worst, far = [], 0.0, 0.0

    def one(m):
        nonlocal worst, far
        rR, rL, tR, tL = [[float(x) for x in NUM.findall(m.group(k))] for k in (3, 5, 7, 9)]
        P = [v * (-1 if i % 3 == 0 else 1) for i, v in enumerate(rR)]
        X = [sum(C[3 * k + r] * P[3 * k + q] for k in range(3)) for r in range(3) for q in range(3)]
        x = [sum(C[3 * k + r] * (tR[k] - t[k]) for k in range(3)) for r in range(3)]
        far = max(far, math.dist(x, tL))
        tr = sum(a * b for a, b in zip(X, rL))
        deg = math.degrees(math.acos(max(-1.0, min(1.0, (tr - 1) / 2))))
        if deg <= 10.0:
            worst = max(worst, deg)
            return m.group(0)
        fixed.append("%s (%.0f deg)" % (m.group(2), deg))
        return m.group(0)[:m.start(5) - m.start(0)] + " " + ", ".join("%+.6ff" % v for v in X) + " " + m.group(0)[m.end(5) - m.start(0):]

    new, n = ROW.subn(one, raw)
    print("%d weapon rows; off the mirror: %s; the others within %.2f deg, positions within %.2f mm" % (n, ", ".join(fixed) or "none", worst, far * 1000))
    if "--check" in sys.argv: sys.exit(1 if fixed else 0)
    if fixed: open(POSES, "w", encoding="utf-8", newline="").write(new)

main()
