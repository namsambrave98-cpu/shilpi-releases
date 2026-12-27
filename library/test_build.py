"""python3 -m unittest discover -s library"""
import copy
import unittest

import build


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
        self.assertIn("Shilpi contributors", text)
        self.assertIn("Apache-2.0", text)


if __name__ == "__main__":
    unittest.main()
