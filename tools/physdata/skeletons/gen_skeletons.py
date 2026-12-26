#!/usr/bin/env python3
"""gen_skeletons.py - J3: a skeleton per zombie type, generated from the game's own ragdoll scripts.

Reads (read-only, from the game's paks - every Data*.pak and DLC pak; nothing from them is stored) every
data/odephysics/ragdoll/*.phx and data/odephysics/walkfly/walk_*.phx, resolves their !include chains and override layers,
and writes src/ovr2xr/skeleton_table.inc: per ARCHETYPE (one ragdoll script) its physical bones (shape, relative mass,
radius scale, mass share), joints (type, axes, stops), collision helpers, the partial-limb flags (FixBone, MaxLifeTime),
and the walk capsules; plus the AI-class -> archetype map.

Usage:  python tools/physdata/skeletons/gen_skeletons.py --game "D:/Steam/steamapps/common/Dying Light" [--report]

Shapes are NOT sized in the scripts: UseBone("head", "sphere", 2) sizes the shape from the mesh's own bone at runtime, so
the sizes come from the live model (bodygrab's hitboxes). What a script gives: which bones are bodies, their shape kind,
relative mass and radius scale, the joints and their limits, the total mass.

The AI-class map (CLASS_MAP below) is from PHYSICS' static read of gamedll_x64_rwdi.dll (2026-11-29) on 2026-12-14: every
<X>LogicModule's vtable slot 274 is GetPhysicsFile(out, type) (type 2 = ragdoll). Classes that do not override it use the
base LogicModule's (+85090), which takes the file from the AI's own data (the editor field 'c:RAGDOLL') - that is how
ragdoll_ai_ram / _longlasting / _hanging / _simple are chosen; those rows are marked 'data'. J5: Dying Light 2 = new rows.
"""
import argparse
import glob
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
OUT = os.path.join(ROOT, "src", "ovr2xr", "skeleton_table.inc")

# AI class (LogicModule RTTI name, without 'LogicModule') -> ragdoll script, from gamedll slot 274 (see the docstring).
# hellraid: the shared function +2B1C10 picks ragdoll_ai_hellraid.phx when the AI's owner reports the Hellraid mode
# (vfunc +0xBD8), else ragdoll_ai.phx.
CLASS_MAP = [
    # class           ragdoll                      walk                 how      gamedll
    ("Armored",      "ragdoll_ai_armored.phx",    "walk_ai_armored.phx", "code", "+278940"),
    ("Spitter",      "ragdoll_ai_spitter.phx",    "walk_ai.phx",         "code", "+2E8500"),
    ("Zombie",       "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("Infected",     "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("Human",        "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("Thug",         "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("Prime",        "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("Caster",       "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("HiveBrood",    "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
    ("BtzSuicider",  "ragdoll_ai.phx",            "walk_ai.phx",         "code", "+2B1C10"),
]
DEFAULT_ARCH = "ragdoll_ai.phx"

CALL = re.compile(r'^\s*!?([A-Za-z_][A-Za-z0-9_]*)\s*\((.*)\)\s*$')
SECTION = re.compile(r'^\s*([A-Za-z_][A-Za-z0-9_]*)\s*\((.*)\)\s*$')


def strip_comment(line):
    out, q = [], False
    i = 0
    while i < len(line):
        c = line[i]
        if c == '"':
            q = not q
        if not q and line.startswith("//", i):
            break
        out.append(c)
        i += 1
    return "".join(out).strip()


def split_args(s):
    args, cur, depth, q = [], [], 0, False
    for c in s:
        if c == '"':
            q = not q
            cur.append(c)
        elif not q and c == '[':
            depth += 1
            cur.append(c)
        elif not q and c == ']':
            depth -= 1
            cur.append(c)
        elif not q and depth == 0 and c == ',':
            args.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
    if "".join(cur).strip():
        args.append("".join(cur).strip())
    out = []
    for a in args:
        if a.startswith('"') and a.endswith('"'):
            out.append(a[1:-1])
        elif a.startswith('['):
            out.append([float(x) for x in a.strip('[]').split(',') if x.strip()])
        else:
            try:
                out.append(float(a))
            except ValueError:
                out.append(a)
    return out


class Pak:
    """Every file under data/odephysics/ in the game's paks, by lower-case basename (later paks win, as the game loads)."""

    def __init__(self, game):
        dw = os.path.join(game, "DW")
        paks = sorted(glob.glob(os.path.join(dw, "Data*.pak")))
        paks = [p for p in paks if re.match(r'Data\d+\.pak$', os.path.basename(p))]
        paks += sorted(glob.glob(os.path.join(game, "DW", "*", "*.pak")))   # DLC folders, if any
        self.files = {}
        self.src = {}
        for p in paks:
            try:
                z = zipfile.ZipFile(p)
            except zipfile.BadZipFile:
                continue
            for i in z.infolist():
                n = i.filename.replace("\\", "/").lower()
                if not n.startswith("data/odephysics/") or not n.endswith((".phx", ".scr")):
                    continue
                self.files[os.path.basename(n)] = z.read(i).decode("latin-1")
                self.src[os.path.basename(n)] = (os.path.basename(p), n)
        self.paks = [os.path.basename(p) for p in paks]

    def get(self, name):
        return self.files.get(os.path.basename(name.replace("\\", "/")).lower())


def parse_calls(text):
    """[(section, func, args)] in file order; section = the enclosing Name() block ('' at top level)."""
    calls, section, pending, depth = [], "", None, 0
    for raw in text.splitlines():
        line = strip_comment(raw)
        if not line:
            continue
        if line == "{":
            depth += 1
            if depth == 1 and pending:
                section = pending
            continue
        if line == "}":
            depth -= 1
            if depth == 0:
                section = ""
            continue
        m = CALL.match(line)
        if not m:
            continue
        func, args = m.group(1), split_args(m.group(2))
        if raw.strip().startswith("!include"):
            calls.append(("", "include", args))
            continue
        if depth == 0:
            pending = func
            continue
        calls.append((section, func, args))
    return calls


def resolve(pak, name, seen=None):
    """The calls of a script with its includes expanded in place (an include first, then the overrides that follow it)."""
    seen = seen or set()
    key = os.path.basename(name).lower()
    if key in seen:
        return []
    seen.add(key)
    text = pak.get(name)
    if text is None:
        return []
    out = []
    for sec, func, args in parse_calls(text):
        if func == "include":
            out += resolve(pak, args[0], seen)
        else:
            out.append((sec, func, args))
    return out


def norm(b):
    return b.lower()


def build(pak, script):
    calls = resolve(pak, script)
    a = {"file": script, "mass": 0.0, "bones": {}, "order": [], "joints": {}, "jorder": [], "stops": {}, "helpers": [],
         "fix": [], "params": {}, "behaviors": "", "nocollide": 0, "selfgeoms": [], "anchors": {}}
    for sec, f, args in calls:
        if f == "Mass" and sec == "RagdollParams":
            a["mass"] = float(args[0])
        elif f in ("UseBone", "UseBoneScale"):
            name = norm(args[0])
            scale = float(args[3]) if f == "UseBoneScale" and len(args) > 3 else 1.0
            if name not in a["bones"]:
                a["order"].append(name)
            a["bones"][name] = {"shape": str(args[1]).lower(), "rel": float(args[2]), "scale": scale}
        elif f == "CollisionHelper":
            a["helpers"].append((norm(args[0]), norm(args[1]), float(args[2])))
        elif f == "SelfCollisionGeom":
            a["selfgeoms"].append((norm(args[0]), str(args[1]).lower(), float(args[2])))
        elif f == "FixBone":
            a["fix"].append((norm(args[0]), float(args[1])))
        elif f == "NoCollidedPair":
            a["nocollide"] += 1
        elif f == "DefineJoint":
            key = (norm(args[0]), norm(args[1]))
            if key not in a["joints"]:
                a["jorder"].append(key)
            a["joints"][key] = {"type": str(args[2]).lower(), "ax1": args[3:6], "ax2": args[6:9]}
        elif f in ("Set3DOFStops", "Set2DOFStops", "Set1DOFStops"):
            pair = tuple(norm(x) for x in str(args[0]).split())
            n = {"Set3DOFStops": 3, "Set2DOFStops": 2, "Set1DOFStops": 1}[f]
            v = [float(x) for x in args[1:1 + 2 * n]]
            a["stops"][pair] = v + [0.0] * (6 - len(v))
        elif f == "SetAnchorPosition":
            pair = tuple(norm(x) for x in str(args[0]).split())
            a["anchors"][pair] = [float(x) for x in args[1:4]]
        elif f == "BehaviorSet":
            a["behaviors"] = str(args[0])
        elif sec == "PhysicsParams" and f in ("QuickStepNumIterations", "MaxLifeTime"):
            a["params"][f] = float(args[0])
        elif sec == "RagdollParams" and f in ("AllowAnimationOfOtherElements", "SynchroOwner", "StiffenStartTime"):
            a["params"][f] = float(args[0])
    return a


def build_walk(pak, script):
    calls = resolve(pak, script)
    w = {"file": script, "mass": 0.0, "shape": "", "stair": 0.0}
    for sec, f, args in calls:
        if sec == "PhysicsWalkParams" and f == "Mass":
            w["mass"] = float(args[0])
        elif sec == "PhysicsWalkParams" and f == "Shape":
            w["shape"] = str(args[0])
        elif sec == "PhysicsWalkParams" and f == "StairHeight":
            w["stair"] = float(args[0])
    return w


def ident(file):
    return re.sub(r'[^a-z0-9]', '_', os.path.splitext(file.lower())[0])


def cstr(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def emit(archs, walks, out_path):
    L = []
    L.append("// skeleton_table.inc - GENERATED by tools/physdata/skeletons/gen_skeletons.py from the game's ragdoll scripts.")
    L.append("// DO NOT EDIT. Read by skeleton_logic.h. Shapes are sized from the live mesh at runtime; these rows give the bodies, their")
    L.append("// shape kind, relative mass, radius scale and mass share, the joints and their stops (raw script values), per archetype.")
    L.append("// Stops: the scripts' raw numbers (likely x pi rad: a knee's 0.48 = 86 deg - unverified).")
    L.append("")
    L.append("// SKEL_ARCH(id, file, massKg, iterations, maxLifeS, partial, animOthers, behaviors)")
    for a in archs:
        p = a["params"]
        partial = 1 if a["fix"] else 0
        L.append("SKEL_ARCH(%s, %s, %.1ff, %d, %.1ff, %d, %d, %s)" % (
            ident(a["file"]), cstr(a["file"]), a["mass"], int(p.get("QuickStepNumIterations", 0)), p.get("MaxLifeTime", 0.0),
            partial, int(p.get("AllowAnimationOfOtherElements", 0)), cstr(a["behaviors"])))
    L.append("")
    L.append("// SKEL_BONE(arch, bone, shape, relMass, radiusScale, massKg) - massKg = the archetype's mass x this bone's share of relMass")
    for a in archs:
        tot = sum(b["rel"] for b in a["bones"].values()) or 1.0
        for n in a["order"]:
            b = a["bones"][n]
            L.append("SKEL_BONE(%s, %s, %s, %.2ff, %.2ff, %.2ff)" % (ident(a["file"]), cstr(n), cstr(b["shape"]), b["rel"], b["scale"],
                                                                     a["mass"] * b["rel"] / tot))
    L.append("")
    L.append("// SKEL_JOINT(arch, parent, child, type, ax1 x y z, ax2 x y z, stops lo0 hi0 lo1 hi1 lo2 hi2)")
    for a in archs:
        for key in a["jorder"]:
            j = a["joints"][key]
            s = a["stops"].get(key, [0.0] * 6)
            ax = [float(x) for x in (j["ax1"] + j["ax2"])] + [0.0] * 6
            L.append("SKEL_JOINT(%s, %s, %s, %s, %s, %s)" % (ident(a["file"]), cstr(key[0]), cstr(key[1]), cstr(j["type"]),
                                                            ", ".join("%.2ff" % x for x in ax[:6]), ", ".join("%.2ff" % x for x in s)))
    L.append("")
    L.append("// SKEL_FIX(arch, bone, influence) - a partial ragdoll's bone pinned to the animated skeleton")
    for a in archs:
        for bone, inf in a["fix"]:
            L.append("SKEL_FIX(%s, %s, %.2ff)" % (ident(a["file"]), cstr(bone), inf))
    L.append("")
    L.append("// SKEL_WALK(file, massKg, shape, stairM) - the live movement capsules")
    for w in walks:
        L.append("SKEL_WALK(%s, %.1ff, %s, %.2ff)" % (cstr(w["file"]), w["mass"], cstr(w["shape"]), w["stair"]))
    L.append("")
    L.append("// SKEL_CLASS(aiClass, ragdollFile, walkFile, how) - from gamedll's LogicModule slot 274 (how: code = hard-wired in the class)")
    for c, r, w, how, at in CLASS_MAP:
        L.append("SKEL_CLASS(%s, %s, %s, %s)   // gamedll %s" % (cstr(c), cstr(r), cstr(w), cstr(how), at))
    text = "\n".join(L) + "\n"
    with open(out_path, "w", newline="\n", encoding="ascii") as fh:
        fh.write(text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True, help="the Dying Light folder (holds DW\\Data0.pak)")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--report", action="store_true")
    args = ap.parse_args()
    pak = Pak(args.game)
    rag = sorted(n for n in pak.files if (n.startswith("ragdoll_") or n.endswith("_ragdoll.phx")) and n.endswith(".phx"))
    walk = sorted(n for n in pak.files if n.startswith("walk_") and n.endswith(".phx"))
    if not rag:
        sys.exit("no ragdoll scripts found under %s (paks: %s)" % (args.game, pak.paks))
    archs = [build(pak, n) for n in rag]
    archs = [a for a in archs if a["bones"]]
    walks = [build_walk(pak, n) for n in walk]
    names = {a["file"] for a in archs}
    for c, r, w, how, at in CLASS_MAP:
        if r not in names:
            sys.exit("CLASS_MAP: %s -> %s is not among the scripts read" % (c, r))
    emit(archs, walks, args.out)
    print("gen_skeletons: %d archetypes, %d walk capsules, %d AI classes -> %s (paks: %s)" % (
        len(archs), len(walks), len(CLASS_MAP), os.path.relpath(args.out, ROOT), ", ".join(pak.paks)))
    if args.report:
        for a in archs:
            used_by = [c for c, r, *_ in CLASS_MAP if r == a["file"]]
            print("  %-34s %5.0f kg  %2d bones  %2d joints  %s%s%s  <- %s" % (
                a["file"], a["mass"], len(a["bones"]), len(a["joints"]), "PARTIAL " if a["fix"] else "",
                "lives %ss " % int(a["params"]["MaxLifeTime"]) if "MaxLifeTime" in a["params"] else "",
                "(%s)" % pak.src[a["file"]][0], ", ".join(used_by) if used_by else "data / scripts"))
        for w in walks:
            print("  %-34s %5.0f kg  %s stair %.2f m" % (w["file"], w["mass"], w["shape"], w["stair"]))


if __name__ == "__main__":
    main()
