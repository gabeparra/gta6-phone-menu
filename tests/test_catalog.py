"""Check the public facts and the generated PS5 menu independently of game files."""
import io
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import vehicle_catalog as catalog

CSV = (ROOT / "data/vehicles.csv").read_text(encoding="ascii")


class CatalogTests(unittest.TestCase):
    def test_reproducible(self):
        header, *rows = CSV.splitlines()
        reversed_csv = "\n".join([header, *reversed(rows)])
        result = catalog.generate(io.StringIO(CSV))
        self.assertEqual(result, catalog.generate(io.StringIO(reversed_csv)))
        self.assertEqual(len(rows), 251)
        self.assertEqual(result.count("UINT64_C("), len(rows))
        self.assertIn('{ "Watercraft", 201, 29 }', result)
        self.assertIn('{ "Planes", 240, 11 }', result)

    def test_published_vehicle_ids(self):
        header = catalog.generate(io.StringIO(CSV))
        models = re.findall(r'\{ (\d+), \d+, [01], UINT64_C\(0x[0-9a-f]+\), "([^"]+)" \}', header)
        guide = (ROOT / "docs/vehicles.md").read_text(encoding="utf-8")
        published = re.findall(r'\| (\d+) \| ([A-Za-z0-9 ]+) (?=\|)', guide)
        self.assertEqual(len(models), 251)
        self.assertCountEqual(published, models)

    def test_reject_bad_metadata(self):
        for before, after in (("8316534f", "8316534e"), ("a10bb1f7eda7d841", "a10bb1f7eda7d840"),
                              ("216C Streamer", "<b>"), (",1,16,8,", ",1,16,0,"),
                              (",1,16,8,", ",12,16,8,"), (",0,17,2,", ",0,99,2,")):
            with self.subTest(after=after), self.assertRaises(ValueError):
                catalog.generate(io.StringIO(CSV.replace(before, after, 1)))

    def test_duplicate_and_empty(self):
        with self.assertRaises(ValueError):
            catalog.generate(io.StringIO(CSV + CSV.splitlines()[1] + "\n"))
        with self.assertRaises(ValueError):
            catalog.generate(io.StringIO(CSV.splitlines()[0] + "\n"))


if __name__ == "__main__":
    unittest.main()
