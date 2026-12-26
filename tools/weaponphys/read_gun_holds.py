#!/usr/bin/env python3
# read_gun_holds.py - reads from the GAME how it holds each gun in the right hand, and writes tools/weaponphys/gun_holds.txt, which
# gen_leftgrip.py turns into the guns' half of leftgrip_table.inc (plan section 13, M2: a hold for every gun, never the capture).
# READ-ONLY on the game folder; only names and numbers are written.
#
#   python tools/weaponphys/read_gun_holds.py [--game DIR] [--check]
#
#   which gun uses which animation set : AnimPrefix of every CategoryType_Firearm item (data/scripts/inventory/*.scr, all paks)
#   which clip a set stands in         : FPP_<set>_Stand in data/characters/animations/animscripts (aliases followed)
#   the hold                           : bone r_handholder of that clip's first frame, less the bone's rest (0.1, 0, -0.025)
# PROOF, on every run: the Beretta and m16 clips must give the holds gen_leftgrip.py takes from Jay's approved rows, and the pump shotgun's
# must be turned 103.3 deg from the hand bone, as the headset's log said (test 46, [LEFT-GRIP] SOURCE).
#
# The clip format (.anm2 in common_anims_PC.rpack, type 0x40), as far as it is read here: "ANM2"; +8 u16 frames, bones, segments, header
# size; +0x20 one u32 name hash per bone. Then a block: u16 constant tracks, animated tracks, tracks (9 per bone), size; the animated data;
# the constant tracks' floats; one byte per bone (bits 0-2 rotation, 3-5 position, 6+7 scale: set = constant). Rotation = axis * tan(angle/4).
import argparse, glob, math, os, re, struct, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "worldlist"))
import meshfile

OUT = os.path.join(HERE, "gun_holds.txt")
R_HANDHOLDER = 0x0D672D62
REST = (0.1, 0.0, -0.025)
SKIP = {"bow", "ak47"}   # the bow has its own hold (bow_hand.inc); AK47 is the NPCs' set

def rot(v):
    t = math.sqrt(sum(x * x for x in v))
    if t < 1e-9: return [1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0]
    a = 4 * math.atan(t)
    x, y, z = [k / t for k in v]
    c, s = math.cos(a), math.sin(a)
    q = 1 - c
    return [q*x*x + c, q*x*y - s*z, q*x*z + s*y, q*x*y + s*z, q*y*y + c, q*y*z - s*x, q*x*z - s*y, q*y*z + s*x, q*z*z + c]

def clip_bone(b, want):
    """(rotation, position) of a bone that the clip holds still; an error if the clip moves it or is not laid out as above"""
    if b[:4] != b"ANM2": raise ValueError("not ANM2")
    _, n, _, hdr = struct.unpack_from("<4H", b, 8)
    at = struct.unpack_from("<%dI" % n, b, 0x20).index(want)
    weight = lambda m: bin(m & 63).count("1") + (3 if m & 0xC0 == 0xC0 else 0)
    for q in range(hdr, min(hdr + 0x400, len(b) - 8), 8):
        c, a, t, size = struct.unpack_from("<4H", b, q)
        if t != 9 * n or c + a != t or size != (a + 7) // 8 * 64: continue
        # the head is 16 bytes; a clip without animated tracks has it twice
        for con in (q + 16 + size, q + 32 + size, q + 48 + size):
            mask = b[con + 4 * c:con + 4 * c + n]
            if len(mask) != n or sum(map(weight, mask)) != c: continue
            if mask[at] & 63 != 63: raise ValueError("the clip moves the bone")
            o = con + 4 * sum(map(weight, mask[:at]))
            v = struct.unpack_from("<6f", b, o)
            return rot(v[:3]), v[3:]
    raise ValueError("no block found")

def read(game):
    guns, tracks, alias = {}, {}, {}
    for f in sorted(glob.glob(os.path.join(game, "DW*", "Data*.pak"))):
        if "dlvr" in os.path.basename(f).lower(): continue
        with zipfile.ZipFile(f) as z:
            for n in z.namelist():
                l = n.lower()
                if "/inventory" in l and l.endswith(".scr"):
                    for item in re.split(r"(?m)^\s*(?=Item\()", z.read(n).decode("latin1"))[1:]:
                        m = re.search(r'\bMesh\("([^"]+)"', item)
                        p = re.search(r'AnimPrefix\("([^"]+)"', item)
                        if "CategoryType_Firearm" in item and m and p and p.group(1).lower() not in SKIP:
                            guns.setdefault(meshfile.norm_mesh(m.group(1)), set()).add(p.group(1).lower())
                elif "/animscripts/" in l and l.endswith(".scr") and "tpp" not in l:
                    t = re.sub(r"//.*", "", z.read(n).decode("latin1"))
                    for m in re.finditer(r'SeqTrackAlias\(\s*"([^"]+)"\s*,\s*"([^"]+)"', t): alias[m.group(1).lower()] = m.group(2).lower()
                    for m in re.finditer(r'SeqTrack\(\s*"([^"]+)"\s*,\s*"([^"]+)\.anm2"', t): tracks[m.group(1).lower()] = m.group(2).lower()
    pack = meshfile.Pack(os.path.join(game, "DW", "Data", "common_anims_PC.rpack"))
    clips = {n.lower(): parts for n, t, parts in pack.files if t == 0x40}
    sets = {}
    for p in sorted({p for s in guns.values() for p in s}):
        k = "fpp_%s_stand" % p
        for _ in range(9): k = alias.get(k, k)
        clip = tracks[k]
        if clip not in {c for c, _, _ in sets.values()}:
            sec, _, _, off, size, _ = clips[clip][0]
            R, T = clip_bone(pack.section(sec)[off:off + size], R_HANDHOLDER)
            sets[p] = (clip, R, [T[i] - REST[i] for i in range(3)])
        else:
            sets[p] = next(v for v in sets.values() if v[0] == clip)
    return guns, sets

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default="D:/steam/steamapps/common/Dying Light")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    guns, sets = read(a.game)
    o = ["# GENERATED by tools/weaponphys/read_gun_holds.py - do not edit. clip <name> <3x4 row-major>: the Holder in the right socket frame;",
         "# gun <mesh> <clip> <animation set>"]
    for clip, R, T in sorted({v[0]: v for v in sets.values()}.values(), key=lambda v: v[0]):
        o.append("clip %s %s" % (clip, " ".join("%+.6f" % v for r in range(3) for v in (R[3*r], R[3*r+1], R[3*r+2], T[r]))))
        print("%-28s %6.2f deg from the hand bone" % (clip, math.degrees(math.acos((R[0] + R[4] + R[8] - 1) / 2))))
    for g in sorted(guns):
        c = {sets[p][0] for p in guns[g]}
        if len(c) != 1: sys.exit("%s is held in two ways: %s" % (g, sorted(guns[g])))
        o.append("gun %s %s %s" % (g, c.pop(), "+".join(sorted(guns[g]))))
    print("%d gun meshes, %d sets, %d holds" % (len(guns), len(sets), len({v[0] for v in sets.values()})))
    txt = "\n".join(o) + "\n"
    if a.check:
        sys.exit(0 if os.path.isfile(OUT) and open(OUT, encoding="utf-8").read() == txt else "gun_holds.txt is not what the game gives now")
    open(OUT, "w", encoding="utf-8", newline="\n").write(txt)

main()
