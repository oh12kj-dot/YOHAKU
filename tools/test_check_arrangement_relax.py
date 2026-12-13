"""The independent arrangement checker reads the "relaxed" lines of a small-room plan (2026-12-13).

Only relax_from() is tested; it is taken out of check_arrangement.py by its source, so the test runs without scipy / matplotlib."""
import ast
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parent / 'check_arrangement.py'


def load_relax_from():
    tree = ast.parse(SOURCE.read_text(encoding='utf-8'))
    keep = [n for n in tree.body if (isinstance(n, ast.Assign) and any(getattr(t, 'id', '') == 'RELAX_KEYS' for t in n.targets))
            or (isinstance(n, ast.FunctionDef) and n.name == 'relax_from')]
    scope = {'re': re}
    exec(compile(ast.Module(body=keep, type_ignores=[]), str(SOURCE), 'exec'), scope)
    return scope['relax_from']


class RelaxFrom(unittest.TestCase):
    def test_labels_of_the_planner_become_distances(self):
        relax_from = load_relax_from()
        self.assertEqual(relax_from(None), {})
        self.assertEqual(relax_from([]), {})
        self.assertEqual(relax_from(['収納の前の空き 600→450mm', 'テレビ台の前の空き 300→200mm', '椅子を引く空き 300→200mm', '椅子と壁の間 300→200mm']),
                         {'storage': 450.0, 'tvboard': 200.0, 'chair_back': 200.0, 'chair_wall': 200.0})
        self.assertEqual(relax_from(['収納の前の空き 600→300mm', 'テレビを見る範囲（ソファとテレビの間に物を置かない）を見ない']),
                         {'storage': 300.0, 'view': False})

    def test_conditions_the_planner_never_relaxes_are_not_taken(self):
        relax_from = load_relax_from()
        self.assertEqual(relax_from(['通り道の幅 450→300mm', 'ベッドの横の空き 500→250mm', '背の高い家具が倒れる範囲を見ない']), {})


if __name__ == '__main__':
    unittest.main()
