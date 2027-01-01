"""S-111: other mods' people by role (S-100, S-111) keep their bodies out of the pickers.

The sidecar marks them "picker": false; silhouette_gen.off_picker reads that, and the generator's picker loop
skips them. The committed catalog must agree: every such body is in the catalog (their form-id lines give it)
and none is in a menu."""
import json
import pathlib
import tempfile
import unittest

import support  # noqa: F401 -- puts tools/ on the path
import silhouette_gen as sg

ROOT = pathlib.Path(__file__).resolve().parents[2]


class OffPicker(unittest.TestCase):
    def test_only_the_marked_names_casefolded(self):
        with tempfile.TemporaryDirectory() as d:
            path = pathlib.Path(d) / 'characters.json'
            path.write_text(json.dumps({'characters': {
                'Piper Wright': {'sex': 'female', 'forms': []},
                'Audrey': {'sex': 'female', 'forms': [], 'picker': False},
                'Kept Anyway': {'sex': 'male', 'forms': [], 'picker': True}}}), encoding='utf-8')
            self.assertEqual(sg.off_picker(path), {'audrey'})

    def test_no_sidecar_hides_nothing(self):
        self.assertEqual(sg.off_picker(pathlib.Path(tempfile.gettempdir()) / 'no-such-characters.json'), set())

    def test_the_committed_catalog_lists_none_of_them(self):
        side = json.loads((ROOT / 'tools/pool/characters.json').read_text(encoding='utf-8'))['characters']
        hidden = {n.casefold() for n, c in side.items() if c.get('picker') is False}
        self.assertGreater(len(hidden), 400, 'S-100 and S-111 people are marked')
        catalog = json.loads((ROOT / 'data/F4SE/Plugins/Silhouette/catalog.json').read_text(encoding='utf-8'))
        named = {p['name'].casefold(): p for p in catalog['presets']}
        self.assertEqual(sorted(hidden - set(named)), [], 'every role body is still in the catalog')
        self.assertEqual(sorted(n for n in hidden if named[n]['menu']), [], 'no role body is in a menu')


if __name__ == '__main__':
    unittest.main()
