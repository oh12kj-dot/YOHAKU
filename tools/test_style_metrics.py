"""ADR-046 section 3.1: the style metrics of tools/style_metrics.py on small made-up rooms (pure Python, no dump of the app needed)."""
import contextlib
import io
import json
import math
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # also when run alone with python -I
import _testboot  # noqa: E402,F401  (shared sys.path setup)

import style_metrics as sm  # noqa: E402


def item(cat, x, z, yaw, sx, sy, sz, base=0.0, front=True, locked=False, lab=None, tastes=None):
    j = {'cat': cat, 'name': cat, 'x': x, 'z': z, 'yaw': yaw, 'sx': sx, 'sy': sy, 'sz': sz, 'base': base, 'frontPositiveY': front, 'locked': locked}
    if lab is not None:
        j['lab'] = lab
    if tastes is not None:
        j['tastes'] = tastes
    return j


def room(w=5000.0, d=4000.0, windows=None, floor=None, walls=None):
    r = {'name': 'test', 'height': 2400.0, 'polygon': [[0, 0], [w, 0], [w, d], [0, d]], 'built': [True] * 4,
         'doors': [{'x': 500.0, 'z': 0.0, 'nx': 0.0, 'nz': 1.0, 'tx': 1.0, 'tz': 0.0, 'w': 800.0, 'openable': True, 'sliding': False}],
         'windows': windows or []}
    if floor is not None:
        r['floorLab'], r['floorWood'] = floor, True
    if walls is not None:
        r['walls'] = walls
    return r


def living(sofa_yaw=0.0, coffee_x=2500.0):
    """A TV board on the far wall facing the room, a TV on it, a sofa facing it, a coffee table between them."""
    return [item('tv_board', 2500, 3750, math.pi, 1600, 400, 450),
            item('tv', 2500, 3800, math.pi, 1200, 100, 700, base=450),
            item('sofa', 2500, 1000, sofa_yaw, 2000, 900, 800),
            item('coffee_table', coffee_x, 2000, 0.0, 1000, 500, 400)]


def scene(items, r=None, mode='existing', lights=None):
    return sm.Scene(r or room(), {'items': items, 'lights': lights or []}, mode)


class Helpers(unittest.TestCase):
    def test_trapezoid(self):
        t = lambda x: sm.trap(x, 0.20, 0.35, 0.65, 0.85, 0.5)
        self.assertEqual(t(0.1), 0.0)
        self.assertAlmostEqual(t(0.275), 0.5)
        self.assertEqual(t(0.5), 1.0)
        self.assertAlmostEqual(t(0.75), 0.75)
        self.assertEqual(t(0.9), 0.5)

    def test_mix_skips_what_was_not_measured(self):
        self.assertIsNone(sm.mix([(0.5, None), (0.5, None)]))
        self.assertAlmostEqual(sm.mix([(0.4, 1.0), (0.3, None), (0.3, 0.0)]), 0.4 / 0.7)

    def test_convex_clip_gives_the_overlap(self):
        a = sm.hull([(0, 0), (2, 0), (2, 2), (0, 2)])
        b = sm.hull([(1, 1), (3, 1), (3, 3), (1, 3)])
        self.assertAlmostEqual(sm.poly_area(sm.clip(a, b)), 1.0)


class Metrics(unittest.TestCase):
    def test_m1_seat_facing_the_tv_is_best(self):
        self.assertAlmostEqual(scene(living()).m1(), 1.0)
        self.assertAlmostEqual(scene(living(sofa_yaw=math.pi / 2)).m1(), 0.6)  # q_face 0; seen from the door and centred still

    def test_m4_alignment_rewards_exact_and_deliberate_offsets(self):
        exact = scene(living(coffee_x=2500)).m4()
        near_miss = scene(living(coffee_x=2580)).m4()
        deliberate = scene(living(coffee_x=2800)).m4()
        self.assertGreater(exact, deliberate)
        self.assertGreater(deliberate, near_miss)

    def test_m3_open_floor_and_slivers(self):
        empty = scene([item('plant', 4800, 3800, 0.0, 300, 300, 900)])
        full = scene(living())
        self.assertGreater(empty.m3(), full.m3())
        two = scene([item('cabinet', 1000, 300, 0.0, 800, 400, 800), item('cabinet', 2000, 300, 0.0, 800, 400, 800)])  # 200mm apart
        three = scene([item('cabinet', 1000, 300, 0.0, 800, 400, 800), item('cabinet', 3000, 300, 0.0, 800, 400, 800)])
        self.assertLess(two.m3(), three.m3())

    def test_m6_needs_two_zones(self):
        self.assertIsNone(scene(living()).m6())
        dining = living() + [item('dining_table', 1000, 3000, 0.0, 1200, 800, 720), item('chair', 1000, 2400, 0.0, 450, 500, 800)]
        self.assertIsNotNone(scene(dining).m6())

    def test_m5_target_symmetry(self):
        sym = living() + [item('side_table', 1200, 1000, 0.0, 400, 400, 550), item('side_table', 3800, 1000, 0.0, 400, 400, 550)]
        one = living() + [item('side_table', 1200, 1000, 0.0, 400, 400, 550)]
        # a classic-like target (0.9) prefers the symmetric pair, a loose one (0.4) the single table
        self.assertGreater(scene(sym).m5(0.9), scene(one).m5(0.9))
        self.assertGreater(scene(one).m5(0.4), scene(sym).m5(0.4))

    def test_m7_tall_furniture_blocks_the_view_from_the_door(self):
        open_room = scene(living())
        blocked = scene(living() + [item('wardrobe', 1200, 1200, 0.0, 1000, 600, 2000)])
        self.assertGreater(open_room.m7(), blocked.m7())

    def test_m10_one_colour_everywhere(self):
        grey = [[60.0, 0.0, 0.0, 1.0]]
        its = [item('sofa', 2500, 1000, 0.0, 2000, 900, 800, lab=grey), item('cabinet', 4000, 300, 0.0, 800, 400, 800, lab=grey)]
        s = scene(its, room(floor=[60.0, 0.0, 0.0], walls=[[60.0, 0.0, 0.0, 5000.0]]))
        self.assertAlmostEqual(s.m10(), 1 - 0.8 / 1.2)  # one colour: s = (1, 0, 0); no accent, no wood
        self.assertIsNone(scene(living()).m10())  # no colour information

    def test_m11_only_in_select_mode(self):
        its = [item('sofa', 2500, 1000, 0.0, 2000, 900, 800, tastes={'japanese': 0.9}),
               item('cabinet', 4000, 300, 0.0, 800, 400, 800, tastes={'japanese': 0.5, 'natural': 0.5})]
        self.assertIsNone(scene(its).m11('japanese'))
        s = scene(its, mode='select')
        self.assertEqual(sm.choose_target(s), 'japanese')
        self.assertGreater(s.m11('japanese'), s.m11('minimal'))

    def test_target_without_information(self):
        self.assertEqual(sm.choose_target(scene(living())), 'natural_nordic')


class Scores(unittest.TestCase):
    RULES = [{'key': 'circulation', 'state': 'scored', 'raw': 10.0, 'weight': 1.0},
             {'key': 'tv_glare', 'state': 'scored', 'raw': -10.0, 'weight': 3.0},
             {'key': 'balance', 'state': 'scored', 'raw': 10.0, 'weight': 5.0},  # a look rule: not comfort
             {'key': 'clearances', 'state': 'off', 'raw': 0.0, 'weight': 1.0},
             {'key': 'taste_learned', 'state': 'scored', 'raw': 5.0, 'weight': 1.0}]

    def test_comfort_and_learned(self):
        self.assertAlmostEqual(sm.comfort(self.RULES), 0.25)
        self.assertEqual(sm.comfort([]), 1.0)
        self.assertAlmostEqual(sm.learned(self.RULES, True), 0.05)
        self.assertEqual(sm.learned(self.RULES, False), 0.0)

    def test_rank_is_style_plus_comfort_plus_learned(self):
        st = {'items': living(), 'lights': [{'x': 2500.0, 'z': 2000.0, 'pendant': False, 'ceiling': True}], 'rules': self.RULES}
        for mode in ('existing', 'select'):
            r = sm.score(room(), st, mode)
            self.assertTrue(0.0 <= r['style'] <= 1.0)
            self.assertAlmostEqual(r['rank'], r['style'] + 0.3 * r['comfort'] + r['learned'])
            self.assertIsNone(r['metrics'][10])  # no taste information here (M11 is measured in select mode only, with tastes)
            self.assertIsNotNone(r['metrics'][0])

    def test_same_input_same_numbers(self):
        st = {'items': living(), 'lights': []}
        self.assertEqual(sm.score(room(), st, 'existing'), sm.score(room(), st, 'existing'))

    def test_check_compares_with_the_planner(self):
        st = {'name': 'plan1', 'items': living(), 'lights': []}
        mine = sm.score(room(), st, 'existing')
        st.update({'metrics': mine['metrics'], 'style': mine['style'], 'comfort': mine['comfort'], 'rank': mine['rank']})
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'existing-test.json')
            with open(path, 'w', encoding='utf-8') as f:
                json.dump({'mode': 'existing', 'room': room(), 'seconds': 1.0, 'states': [st]}, f)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(sm.main(['--check', d]), 0)
            st['style'] += 0.1
            st['metrics'] = [None] + st['metrics'][1:]
            with open(path, 'w', encoding='utf-8') as f:
                json.dump({'mode': 'existing', 'room': room(), 'seconds': 1.0, 'states': [st]}, f)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(sm.main(['--check', d]), 1)
            self.assertIn('MISMATCH M1', out.getvalue())
            self.assertIn('MISMATCH style', out.getvalue())


if __name__ == '__main__':
    unittest.main()
