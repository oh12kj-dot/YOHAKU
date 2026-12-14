"""ADR-046 section 4: the must-keep conditions added to the independent arrangement checker (walk-through windows, rugs in door swings).

The functions are taken out of check_arrangement.py by their source, so the test runs without numpy / scipy / matplotlib."""
import ast
import math
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parent / 'check_arrangement.py'
NAMES = {'relax_from', 'exit_window_violations', '_clip_strip', '_item_corners', '_largest_gap'}
CONSTANTS = {'RELAX_KEYS', 'EXIT_WINDOW_MM', 'SMALL_ROOM_M2', 'WALL_FACE_MM'}


def load():
    tree = ast.parse(SOURCE.read_text(encoding='utf-8'))
    keep = [n for n in tree.body if (isinstance(n, ast.Assign) and any(getattr(t, 'id', '') in CONSTANTS for t in n.targets))
            or (isinstance(n, ast.FunctionDef) and n.name in NAMES)]
    scope = {'re': re, 'math': math}
    exec(compile(ast.Module(body=keep, type_ignores=[]), str(SOURCE), 'exec'), scope)
    return scope


def room(w, d, window_w=1800.0, exit_=True):
    # the window is centred on the wall z = d, the room is on its -z side
    return {'polygon': [[0, 0], [w, 0], [w, d], [0, d]],
            'windows': [{'x': w / 2, 'z': d, 'nx': 0.0, 'nz': -1.0, 'tx': 1.0, 'tz': 0.0, 'w': window_w, 'exit': exit_}]}


def piece(cat, x, z, sx, sy, locked=False, yaw=0.0):
    return {'cat': cat, 'name': cat, 'x': x, 'z': z, 'yaw': yaw, 'sx': sx, 'sy': sy, 'sz': 800.0, 'locked': locked}


class ExitWindow(unittest.TestCase):
    def setUp(self):
        self.f = load()
        self.check = self.f['exit_window_violations']

    def test_a_sofa_across_the_window_breaks_it(self):
        r = room(5000, 5000)  # 25 m2
        self.assertEqual(len(self.check(r, [piece('sofa', 2500, 4400, 2000, 900)])), 1)

    def test_a_clear_part_of_the_window_is_enough(self):
        r = room(5000, 5000)
        # the window spans x 1600..3400; a sofa covering 1600..2400 leaves 1000mm clear
        self.assertEqual(self.check(r, [piece('sofa', 1900, 4400, 1000, 900)]), [])
        # one covering 1600..2700 leaves 700mm: broken
        self.assertEqual(len(self.check(r, [piece('sofa', 2150, 4400, 1100, 900)])), 1)

    def test_further_than_900mm_from_the_wall_face_is_free(self):
        r = room(5000, 5000)
        # the strip is 50..950mm from the outline (z 4050..4950); this sofa ends at z 4000
        self.assertEqual(self.check(r, [piece('sofa', 2500, 3550, 2000, 900)]), [])

    def test_rugs_small_rooms_and_other_windows_are_not_asked(self):
        self.assertEqual(self.check(room(5000, 5000), [piece('rug', 2500, 4400, 2000, 1400)]), [])
        self.assertEqual(self.check(room(4000, 4000), [piece('sofa', 2000, 3400, 2000, 900)]), [])  # 16 m2
        self.assertEqual(self.check(room(5000, 5000, exit_=False), [piece('sofa', 2500, 4400, 2000, 900)]), [])

    def test_a_window_the_locked_pieces_block_is_waived(self):
        r = room(5000, 5000)
        self.assertEqual(self.check(r, [piece('cabinet', 2500, 4400, 2000, 900, locked=True)]), [])

    def test_a_narrow_window_needs_its_whole_width(self):
        r = room(5000, 5000, window_w=700.0)
        self.assertEqual(len(self.check(r, [piece('plant', 2500, 4600, 300, 300)])), 1)

    def test_the_relaxed_line_turns_it_off(self):
        relax_from = self.f['relax_from']
        self.assertEqual(relax_from(['掃き出し窓の前の空き（900mm）を求めない']), {'exit_window': False})


class RugInDoorSwing(unittest.TestCase):
    def test_the_rug_is_named_in_the_message(self):
        src = SOURCE.read_text(encoding='utf-8')
        self.assertIn("'2 rug %s in a door swing (must-keep, ADR-046)' if cat[k] == 'rug'", src)


if __name__ == '__main__':
    unittest.main()
