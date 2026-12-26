# test_worldlist.py - the parsers and the judgement, against facts that were found another way:
#   python tools/worldlist/test_worldlist.py          (needs the installed game; reads it only)
# The spike positions come from a test log ([SPIKES] lines, vest-test-40), so the engine itself vouches for the map parsers.
import contextlib, io, math, os, struct, sys, unittest
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.dont_write_bytecode = True
import classify as C, gamedata as GD, gen_worldlist as GW, mapfile, risk as RK, worldlist as WL
from meshfile import norm_mesh
import zipfile
GAME = GW.DEFAULT_GAME

def map_bytes(mp, ext):
    for p in GD.PP.pak_list(GAME):
        with zipfile.ZipFile(p) as z:
            for n in z.namelist():
                if n.lower() == "data/maps/%s/%s%s" % (mp, mp, ext): return z.read(n)

class Parsers(unittest.TestCase):
    def test_sobj_count(self):
        """the header's own instance and type counts are what is read, and every instance points at a type"""
        b = map_bytes("slums", ".sobj"); h = struct.unpack_from("<12I", b, 0)
        T, I = mapfile.read_sobj(b)
        self.assertEqual((len(I), len(T)), (h[7], h[9]))
        self.assertTrue(all(0 <= i.type < len(T) for i in I))

    def test_known_spike_position(self):
        """four Spikes of The Slums that test 40's log saw at these places: each is a mesh the swap list declares as Spikes"""
        sp = {"trap_spikes_a", "trap_spikes_b", "pursuit_rebar_a", "trap_pillar_spikes_a", "fence_quarantine_obstacle_a", "slums_spike_trap_a", "window_grating_a_spike"}
        T, I = mapfile.read_sobj(map_bytes("slums", ".sobj"))
        P = [i.pos for i in I if norm_mesh(T[i.type].mesh) in sp]
        P += [(o.matrix[3], o.matrix[7], o.matrix[11]) for o in mapfile.read_exp(map_bytes("slums", ".exp")) if o.cls == "Spikes"]
        for q in ((210.6, 139.5, 287.3), (210.9, 139.5, 289.3), (210.4, 139.5, 284.9), (213.8, 139.5, 287.5)):
            self.assertTrue(any(max(abs(a - b) for a, b in zip(p, q)) < 0.11 for p in P), q)

    def test_exp_doors(self):
        O = list(mapfile.read_exp(map_bytes("slums", ".exp")))
        self.assertGreater(len(O), 10000)
        self.assertEqual(sum(1 for o in O if o.cls == "DoorDI"), 211)

    def test_norm(self):
        self.assertEqual(norm_mesh("data/objects/x/Travel_Bag_E.msh"), "travel_bag_e")

class Names(unittest.TestCase):
    def test_groups(self):
        for m, g in (("barrel_a", "prop"), ("ot_door_b", "building"), ("slums_buildterrain_15", "terrain"), ("decal_asphalt_a_b", "effect"), ("sensorbox", "editor-only"),
                     ("tree_maple_a", "plant"), ("wn_machete_a", "weapon"), ("ve_sedan_a", "vehicle"), ("ve_sedan_a_boot", "vehicle part"), ("furniture_chair_a", "furniture"),
                     ("carton_box_h", "prop"), ("sun_blinds_b", "prop"), ("body_remains_a", "gore"), ("chest_a", "container")):
            self.assertEqual(C.group_of(m)[0], g, m)

    def test_every_class_is_read(self):
        self.assertEqual([r["class"] for r in WL.read("classes") if r["kind"] == "unknown"], [])

class Positions(unittest.TestCase):
    def test_block_stacks(self):
        """blocks.py: a lone block, a pillar of three, and one block across two"""
        import blocks
        I = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
        b = lambda x, y: RK.Box((x, y, 0), I, (1, 1, 1), (0, 0, 0), (.2, .1, .1), ("m", "s"))
        kind, layer, dense = blocks.stacks([b(0, 0), b(9, 0), b(9, .2), b(9, .4), b(20, 0), b(20.4, 0), b(20.2, .2)])
        self.assertEqual(kind, ["free", "hangs", "hangs", "free", "partly", "partly", "free"])
        self.assertEqual(layer, [1, 1, 2, 3, 1, 1, 2]); self.assertEqual(dense, [1, 3, 3, 3, 3, 3, 3])

    def test_overlap(self):
        I = ((1, 0, 0), (0, 1, 0), (0, 0, 1)); s = math.sqrt(.5); R = ((s, 0, s), (0, 1, 0), (-s, 0, s))
        b = lambda x, ax=I: RK.Box((x, 0, 0), ax, (1, 1, 1), (0, 0, 0), (.5, .5, .5), ("m", "s"))
        self.assertTrue(RK.overlap(b(0), b(.9))); self.assertFalse(RK.overlap(b(0), b(1.0)))       # side by side is no overlap
        self.assertTrue(RK.overlap(b(0), b(1.1, R))); self.assertFalse(RK.overlap(b(0), b(1.2, R)))  # a box turned 45 degrees reaches 0.707
        self.assertTrue(b(0, R).holds((.69, 0, 0), 0)); self.assertFalse(b(0).holds((.69, 0, 0), 0))

    def test_barrels_on_rebar(self):
        """MAIN counted about 56 rebar objects in loose barrels of The Slums, from the spike list alone"""
        n = sum(1 for r in WL.read("ours_risk") if r["map"] == "slums" and r["risk"] == "spiked" and r["mesh"].startswith("barrel") and r["other"] == "pursuit_rebar_a")
        self.assertTrue(50 <= n <= 62, n)

    def test_plan_changes_nothing_and_names_the_line(self):
        o = io.StringIO()
        with contextlib.redirect_stdout(o): WL.plan("pallet_a")
        self.assertIn('use DeclarePhysics(mesh = "pallet_a.msh", skin = "Default", reason = 183);', o.getvalue())
        o = io.StringIO()
        with contextlib.redirect_stdout(o): WL.plan("anim_slums_door_a")
        self.assertNotIn("DeclarePhysics", o.getvalue())

def worldlist_items():
    import worldlist
    return worldlist.read("items")

class Tables(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.T = {(r["mesh"], r["skin"]): r for r in WL.read("things")}; cls.I = {r["item"]: r for r in WL.read("items")}

    def test_known_item(self):
        r = self.I["Collectable_Note_WitchQueen_01"]
        self.assertEqual((r["name"], r["category"]), ("Note #15", "Collectable"))

    def test_known_rows(self):
        self.assertEqual(self.T[("barrel_a", "default")]["status"], "OURS")
        self.assertTrue(self.T[("barrel_b", "default")]["surface"].startswith("13 "))       # plastic: PHYSICS' correction
        self.assertEqual(self.T[("pursuit_rebar_a", "default")]["status"], "PROTECTED")

    def test_protected_first(self):
        for m, s in (("anim_slums_door_a", "default"), ("ladder_c", "default"), ("trap_spikes_a", "default"), ("sensorbox", "default")):
            self.assertIn(self.T[(m, s)]["status"], ("PROTECTED",), m)

    def test_unknown_is_small(self):
        self.assertLess(sum(1 for r in self.T.values() if r["status"] == "UNKNOWN" and int(r["placed"])), 5)

    def test_page_holds_every_row(self):
        import json, page
        d = page.data()
        self.assertEqual(len(d["rows"]), len(self.T) + len(worldlist_items()))
        h = page.html({"cols": [], "words": ["</script>"], "rows": []})
        self.assertEqual(h.count("</script>"), 1)
        self.assertNotIn("http", page.PAGE)            # nothing is fetched: the page works offline

    def test_fill_is_marked_as_a_guess(self):
        import fill
        from materials import MATERIALS, PROP_MATERIALS
        import propphys_data as PD
        mats = {m[0] for m in list(MATERIALS) + list(PROP_MATERIALS)}
        for rx, fam, kg, mat, why in fill.FILL:
            if not why: continue
            self.assertTrue(why and (fam in PD.FAMILIES if fam else kg and set(mat.split("+")) <= mats), (rx.pattern, fam, mat))
        for r in self.T.values():
            if "kg estimated" in r["confidence"]: self.assertTrue(r["kg"].startswith("~"), r["mesh"])

    def test_nothing_is_left_out(self):
        """every placed copy of every map is in exactly one row"""
        n = 0
        for r in self.T.values():
            self.assertTrue(r["status"] and r["reason"] and r["group"], r["mesh"])
            self.assertEqual(int(r["placed"]), sum(WL.maps_of(r).values())); n += int(r["placed"])
        inst = sum(int(r["placed"]) for r in WL.read("classes") if r["class"] == "static")
        self.assertGreater(n, inst)

    def test_ours_is_our_list(self):
        g = GD.Game.ours(None)
        self.assertEqual({(norm_mesh(m), s.lower()) for m, s in g}, {k for k, r in self.T.items() if r["status"] == "OURS"})

if __name__ == "__main__": unittest.main()
