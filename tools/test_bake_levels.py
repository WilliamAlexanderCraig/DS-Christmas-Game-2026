#!/usr/bin/env python3
"""python3 tools/test_bake_levels.py : the baker agrees with the editor library on every fixture, and its output is what the game expects"""
import copy, json, os, subprocess, sys, tempfile, unittest, importlib.util, shutil

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
spec = importlib.util.spec_from_file_location("bake_levels", os.path.join(ROOT, "scripts", "bake_levels.py"))
bake = importlib.util.module_from_spec(spec); spec.loader.exec_module(bake)
def read(p):
    with open(p) as fh: return fh.read()

FIX = json.loads(read(os.path.join(HERE, "level_fixtures.json")))

class Fixtures(unittest.TestCase):
    def test_every_fixture_gets_the_expected_codes(self):
        for f in FIX:
            with self.subTest(f["name"]):
                self.assertEqual(bake.validate(f["level"]), f["codes"])

class Output(unittest.TestCase):
    def project(self, levels):
        d = tempfile.mkdtemp()
        os.makedirs(os.path.join(d, "levels")); os.makedirs(os.path.join(d, "source"))
        for name, L in levels:
            with open(os.path.join(d, "levels", name), "w") as fh: json.dump(L, fh)
        self.addCleanup(shutil.rmtree, d)
        return d

    def run_bake(self, d, *extra):
        return subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "bake_levels.py"), "--project", d, *extra], capture_output=True, text=True)

    def good(self, name="Yard"):
        return dict(copy.deepcopy(next(f["level"] for f in FIX if f["name"] == "ok_full")), name=name)

    def test_bakes_and_checks(self):
        d = self.project([("a.json", self.good("Alpha")), ("b.json", self.good("Beta"))])
        r = self.run_bake(d); self.assertEqual(r.returncode, 0, r.stderr)
        c = read(os.path.join(d, "source", "levels_data.c"))
        self.assertIn("const int levelCount = 2;", c)
        self.assertIn('"Alpha", 1, 24.0f, 20.0f, 0.0f, 0.0f, 8192, 1, 8.0f, -6.0f, 5, 2, 3, blocks0, trees0, coins0', c)   # snow theme, yaw 90 deg = 8192
        self.assertEqual(self.run_bake(d, "--check").returncode, 0)
        os.utime(os.path.join(d, "levels", "a.json"))
        L = self.good("Alpha"); L["spawn"]["x"] = 1.5
        with open(os.path.join(d, "levels", "a.json"), "w") as fh: json.dump(L, fh)
        self.assertNotEqual(self.run_bake(d, "--check").returncode, 0, "a stale levels_data.c must fail --check")

    def test_yaw_units(self):
        for deg, units in ((0, 0), (90, 8192), (180, 16384), (270, 24576), (359, 32677), (360, 0), (-90, 24576)):
            L = self.good(); L["spawn"]["yaw"] = deg
            d = self.project([("a.json", L)]); self.assertEqual(self.run_bake(d).returncode, 0)
            self.assertIn(f", 1, 8.0f, -6.0f", read(os.path.join(d, "source", "levels_data.c")))
            self.assertIn(f"0.0f, 0.0f, {units}, 1,", read(os.path.join(d, "source", "levels_data.c")), f"yaw {deg}")

    def test_bad_level_stops_the_bake_and_names_the_file(self):
        L = self.good(); L["spawn"]["x"] = 50
        d = self.project([("ok.json", self.good("Fine")), ("broken.json", L)])
        r = self.run_bake(d)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("broken.json", r.stderr); self.assertIn("SPAWN_RANGE", r.stderr)
        self.assertFalse(os.path.exists(os.path.join(d, "source", "levels_data.c")), "nothing may be written when any level is bad")

    def test_duplicate_names_and_too_many(self):
        d = self.project([("a.json", self.good("Same")), ("b.json", self.good("same"))])
        r = self.run_bake(d); self.assertNotEqual(r.returncode, 0); self.assertIn("also used by", r.stderr)
        d = self.project([(f"l{i}.json", self.good(f"Level {i}")) for i in range(9)])
        r = self.run_bake(d); self.assertNotEqual(r.returncode, 0); self.assertIn("menu holds 8", r.stderr)

    def test_no_levels_is_fine(self):
        d = self.project([])
        self.assertEqual(self.run_bake(d).returncode, 0)
        c = read(os.path.join(d, "source", "levels_data.c"))
        self.assertIn("const int levelCount = 0;", c); self.assertIn("levelDefs[1]", c)

    def test_invalid_json(self):
        d = self.project([])
        with open(os.path.join(d, "levels", "x.json"), "w") as fh: fh.write("{nope")
        r = self.run_bake(d); self.assertNotEqual(r.returncode, 0); self.assertIn("not valid JSON", r.stderr)

    def test_name_with_question_marks_is_escaped(self):
        L = self.good("What??-"); d = self.project([("a.json", L)])
        self.assertEqual(self.run_bake(d).returncode, 0)
        self.assertIn('"What\\?\\?-"', read(os.path.join(d, "source", "levels_data.c")))

if __name__ == "__main__":
    unittest.main(verbosity=1)
