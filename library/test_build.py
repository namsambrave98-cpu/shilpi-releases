"""python3 -m unittest discover -s library"""
import copy
import io
import json
import struct
import unittest
import zipfile

import build
import models


class Catalogue(unittest.TestCase):
    def setUp(self):
        self.register, self.packs = build.load()

    def refused(self, register=None, packs=None):
        with self.assertRaises(build.Refused) as caught:
            build.check(register or self.register, packs or self.packs)
        return str(caught.exception)

    def test_the_catalogue_is_accepted(self):
        build.check(self.register, self.packs)

    def test_a_source_without_a_licence_is_refused(self):
        register = copy.deepcopy(self.register)
        del register["sources"]["shilpi"]["licence"]
        self.assertIn("no licence", self.refused(register=register))

    def test_a_licence_not_on_the_list_is_refused(self):
        register = copy.deepcopy(self.register)
        register["sources"]["shilpi"]["licence"] = "LicenseRef-Autodesk"
        self.assertIn("not on the allowed list", self.refused(register=register))

    def test_an_item_from_an_unlisted_source_is_refused(self):
        packs = copy.deepcopy(self.packs)
        packs[0]["items"][0]["source"] = "somewhere"
        self.assertIn("no source in the register", self.refused(packs=packs))

    def test_a_mistyped_steel_size_is_refused(self):
        packs = copy.deepcopy(self.packs)
        steel = next(p for p in packs if p["kind"] == "profile")
        steel["items"][0]["tf"] *= 2
        self.assertIn("kg/m", self.refused(packs=packs))

    def test_credits_name_the_source_and_licence(self):
        text = build.credits(self.register, self.packs)
        self.assertIn("Design Studio contributors", text)
        self.assertIn("Apache-2.0", text)


class Models(unittest.TestCase):
    def setUp(self):
        self.register, _ = build.load()
        self.config = models.settings()

    def test_the_model_libraries_are_accepted(self):
        build.check_models(self.register, self.config)

    def test_a_model_licence_not_on_the_list_is_refused(self):
        config = copy.deepcopy(self.config)
        config["libraries"][0]["licences"] = {"Editorial": "LicenseRef-Editorial"}
        with self.assertRaises(build.Refused):
            build.check_models(self.register, config)

    def test_an_unstated_licence_is_refused(self):
        with self.assertRaises(ValueError):
            models.licence_of({"name": "Chair", "license": "All rights reserved"}, self.config["libraries"][0])

    def test_doors_people_and_maker_products_are_left_out(self):
        rules = self.config["leftOut"]
        self.assertTrue(models.left_out({"name": "Front door", "category": "Doors and windows"}, rules))
        self.assertTrue(models.left_out({"name": "Man", "category": "Characters"}, rules))
        self.assertTrue(models.left_out({"name": "iPhone", "category": "Office"}, rules))
        self.assertIsNone(models.left_out({"name": "Armchair", "category": "Living room"}, rules))

    def test_a_mesh_is_converted_to_size_and_stands_on_the_floor(self):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as z:
            z.writestr("a/box.obj", "mtllib box.mtl\nv 0 1 0\nv 2 1 0\nv 0 3 1\nusemtl Metal\nf 1 2 3\n")
            z.writestr("a/box.mtl", "newmtl Metal\n")
        item = {"name": "Box", "model": "/a/box.obj", "width": "100", "height": "50", "depth": "40"}
        glb, size, roles = models.convert(zipfile.ZipFile(data), item)
        self.assertEqual((size, roles), ([1.0, 0.4, 0.5], ["metal"]))
        length = struct.unpack("<I", glb[12:16])[0]
        bounds = json.loads(glb[20:20 + length])["accessors"][0]
        self.assertAlmostEqual(bounds["min"][1], 0.0)
        self.assertAlmostEqual(bounds["max"][1], 0.5)
        self.assertAlmostEqual(bounds["max"][0] - bounds["min"][0], 1.0)


if __name__ == "__main__":
    unittest.main()
