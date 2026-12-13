"""Free-form text furniture: small coordinate slips are corrected instead of discarding the answer."""
import copy
import unittest

from local_text_geometry import check_quality, check_structure, dedupe, settle, fit_parts, rotated_extent, validate
from text_assembly import assemble, default_size
import _testboot  # shared sys.path setup (tools/_testboot.py)

# The model's real answer for 洋式便器 (2026-11-21): the tank ends 2.5% past the back and the base is centred
# on the floor line. Before fit_parts both answers like this were rejected.
TOILET = {'supported': True, 'name': '洋式便器', 'note': '推定', 'sizeMm': [500, 350, 800], 'parts': [
    {'role': '座圈', 'shape': 'cylinder', 'material': 'white', 'center': [.5, .15, .45], 'size': [.45, .15, .45], 'rotation': [0, 0, 0]},
    {'role': '水箱', 'shape': 'cylinder', 'material': 'gray', 'center': [.5, .85, .45], 'size': [.45, .35, .45], 'rotation': [0, 0, 0]},
    {'role': '底座', 'shape': 'cylinder', 'material': 'black', 'center': [.5, .05, .05], 'size': [.45, .05, .45], 'rotation': [0, 0, 0]},
    {'role': '排水管', 'shape': 'cylinder', 'material': 'gray', 'center': [.5, .45, .05], 'size': [.05, .45, .05], 'rotation': [0, 0, 0]}]}


class FitTest(unittest.TestCase):
    def test_raw_answer_was_rejected(self):
        with self.assertRaises(ValueError):
            validate(copy.deepcopy(TOILET))

    def test_fitted_answer_passes_and_stays_inside(self):
        recipe = copy.deepcopy(TOILET)
        recipe['parts'] = fit_parts(recipe['parts'], recipe['sizeMm'])
        validate(recipe)
        for p in recipe['parts']:
            for c, e in zip(p['center'], rotated_extent(p, recipe['sizeMm'])):
                self.assertGreaterEqual(c - e, -1e-9)
                self.assertLessEqual(c + e, 1 + 1e-9)
        # Parts already inside keep their place; only the overhanging tank moves.
        self.assertEqual(recipe['parts'][0]['center'], [.5, .15, .45])
        self.assertAlmostEqual(recipe['parts'][1]['center'][1], 1 - .175)

    def test_floating_object_is_stood_on_the_floor(self):
        parts = [dict(TOILET['parts'][0], center=[.5, .5, .6]), dict(TOILET['parts'][1], center=[.5, .5, .7])]
        fitted = fit_parts(parts, [500, 350, 800])
        self.assertAlmostEqual(min(p['center'][2] - rotated_extent(p, [500, 350, 800])[2] for p in fitted), 0)

    def test_oversized_rotated_part_is_shrunk_not_rejected(self):
        part = dict(TOILET['parts'][0], size=[1, .2, 1], rotation=[0, 0, 45])
        fitted = fit_parts([part], [500, 500, 800])[0]
        self.assertTrue(all(e <= .5 + 1e-9 for e in rotated_extent(fitted, [500, 500, 800])))

    def test_bed_has_a_template(self):
        roles = [p['role'] for p in assemble('シングルベッド', '', None)]
        self.assertEqual(roles[:3], ['frame', 'mattress', 'headboard'])


# The model's real answer for 賃貸物件の独立洗面台 (2026-11-22, job 6CA4C782…): a floor disc, with bowl, mirror
# and tap floating at half height. It passed containment and "a part touches the floor".
WASHBASIN_AI = {'supported': True, 'name': '独立洗面台', 'note': '推定', 'sizeMm': [600, 400, 1000], 'parts': [
    {'role': 'ベース', 'shape': 'cylinder', 'material': 'wood', 'center': [.5, .5, .05], 'size': [1, 1, .1], 'rotation': [0, 0, 0]},
    {'role': '洗面盤', 'shape': 'cylinder', 'material': 'glass', 'center': [.5, .3, .5], 'size': [.8, .2, .15], 'rotation': [0, 0, 0]},
    {'role': '鏡', 'shape': 'cylinder', 'material': 'glass', 'center': [.5, .4, .5], 'size': [.8, .2, .15], 'rotation': [0, 0, 0]},
    {'role': '水栓', 'shape': 'cylinder', 'material': 'fabric', 'center': [.5, .3, .5], 'size': [.05, .05, .05], 'rotation': [0, 0, 0]},
    {'role': '棚', 'shape': 'cylinder', 'material': 'wood', 'center': [.5, .6, .5], 'size': [.8, .1, .1], 'rotation': [0, 0, 0]}]}


class StructureTest(unittest.TestCase):
    def test_floating_washbasin_answer_is_rejected(self):
        recipe = copy.deepcopy(WASHBASIN_AI)
        recipe['parts'] = fit_parts(recipe['parts'], recipe['sizeMm'])
        validate(recipe)  # the old checks accepted it
        with self.assertRaisesRegex(ValueError, '宙に浮いて'):
            check_structure(recipe['parts'], recipe['sizeMm'])

    def test_repeated_block_is_rejected(self):
        a = dict(role='a', shape='box', material='white', center=[.5, .5, .25], size=[.5, .5, .5], rotation=[0, 0, 0])
        with self.assertRaisesRegex(ValueError, '同じ位置'):
            check_structure([a, dict(a, role='b'), dict(a, role='c', center=[.5, .5, .75])], [500, 500, 1000])

    def test_repeated_block_is_merged_before_the_check(self):
        mirror = [dict(role='mirror', shape='cylinder', material='glass', center=[.5, .01, .5], size=[.9, .01, .9], rotation=[0, 0, 0]),
                  dict(role='frame', shape='cylinder', material='wood', center=[.5, .01, .5], size=[.9, .02, .9], rotation=[0, 0, 0]),
                  dict(role='base', shape='box', material='wood', center=[.5, .5, .05], size=[.9, 1, .1], rotation=[0, 0, 0])]
        kept = dedupe(mirror)
        self.assertEqual([p['role'] for p in kept], ['frame', 'base'])
        check_structure(kept, [500, 500, 1500])

    def test_connected_answers_still_pass(self):
        # The earlier toilet answer is also disconnected: the tank stands 15cm behind the bowl, the pipe floats.
        toilet = copy.deepcopy(TOILET)
        with self.assertRaisesRegex(ValueError, '水箱.*排水管|排水管.*水箱'):
            check_structure(fit_parts(toilet['parts'], toilet['sizeMm']), toilet['sizeMm'])
        lamp = [dict(role='base', shape='box', material='gray', center=[.5, .5, .05], size=[.4, .4, .1], rotation=[0, 0, 0]),
                dict(role='stem', shape='cylinder', material='gray', center=[.5, .5, .5], size=[.05, .05, .8], rotation=[0, 0, 0]),
                dict(role='shade', shape='ellipsoid', material='white', center=[.5, .5, .85], size=[.6, .6, .3], rotation=[0, 0, 0])]
        check_structure(lamp, [400, 400, 1500])


class WashbasinTemplateTest(unittest.TestCase):
    def recipe(self, prompt):
        size = [600, 400, 1000]
        for axis, value in default_size(prompt).items(): size[axis] = value
        return dict(supported=True, name=prompt, note='推定', sizeMm=size, parts=assemble(prompt, '', None))

    def test_rental_washbasin_has_vanity_parts_and_mirror(self):
        r = self.recipe('賃貸物件の独立洗面台')
        validate(r)
        check_structure(r['parts'], r['sizeMm'])
        self.assertEqual(r['sizeMm'], [600, 500, 1850])
        roles = [p['role'] for p in r['parts']]
        for role in ('cabinet', 'door', 'counter', 'basin bowl', 'faucet', 'mirror'):
            self.assertIn(role, roles)
        top = lambda role: max(p['center'][2] + p['size'][2] / 2 for p in r['parts'] if p['role'] == role)
        bottom = lambda role: min(p['center'][2] - p['size'][2] / 2 for p in r['parts'] if p['role'] == role)
        self.assertAlmostEqual(top('counter') * 1850, 800, delta=1)  # counter at ~80cm, not mid-air
        self.assertGreater(bottom('mirror'), top('counter'))
        self.assertTrue(all(p['size'][1] <= .03 for p in r['parts'] if p['role'] in ('door', 'mirror')))

    def test_without_mirror_and_storage_wording(self):
        r = self.recipe('鏡なしの洗面台')
        self.assertEqual(r['sizeMm'][2], 900)
        self.assertNotIn('mirror', [p['role'] for p in r['parts']])
        validate(r); check_structure(r['parts'], r['sizeMm'])
        # "収納" must not turn it into a shelf
        self.assertIn('basin bowl', [p['role'] for p in assemble('収納付き洗面化粧台', '', None)])
        self.assertEqual(default_size('冷蔵庫'), {})


    def test_toilet_template(self):
        for prompt, height, unit in (('洋式便器', 800, 'tank'), ('タンクレストイレ', 550, 'tankless unit')):
            r = self.recipe(prompt)
            validate(r); check_structure(r['parts'], r['sizeMm'])
            self.assertEqual(r['sizeMm'][2], height)
            self.assertIn(unit, [p['role'] for p in r['parts']])
            seat = next(p for p in r['parts'] if p['role'] == 'seat')
            self.assertAlmostEqual((seat['center'][2] + seat['size'][2] / 2) * height, 420, delta=1)


# The model's real answer for 背の高いフロアランプ (2026-11-22): the pole starts 6cm above the base.
LAMP_AI = [dict(role='ベース', shape='cylinder', material='gray', center=[.5, .5, .05], size=[.5, .5, .1], rotation=[0, 0, 0]),
           dict(role='アーム', shape='cylinder', material='gray', center=[.5, .5, .55], size=[.05, .05, .8], rotation=[0, 0, 0]),
           dict(role='シェード', shape='cylinder', material='white', center=[.5, .5, .95], size=[.3, .3, .4], rotation=[0, 0, 0])]


class SettleTest(unittest.TestCase):
    def test_small_gap_is_closed(self):
        size = [300, 300, 1200]
        parts = settle(fit_parts(copy.deepcopy(LAMP_AI), size), size)
        check_structure(parts, size)
        self.assertAlmostEqual(parts[1]['center'][2] - parts[1]['size'][2] / 2, .1)

    def test_large_gap_is_not_hidden(self):
        r = copy.deepcopy(WASHBASIN_AI)
        with self.assertRaisesRegex(ValueError, '宙に浮いて'):
            check_structure(settle(fit_parts(r['parts'], r['sizeMm']), r['sizeMm']), r['sizeMm'])


if __name__ == '__main__':
    unittest.main()



def cyl(role, c, s): return dict(role=role, shape='cylinder', material='white', center=c, size=s, rotation=[0, 0, 0])


class ApplianceTemplateTest(unittest.TestCase):
    def build(self, prompt):
        parts = assemble(prompt, '', None)
        size = [0, 0, 0]
        for axis, v in default_size(prompt).items(): size[axis] = v
        validate(dict(supported=True, name=prompt, note='推定', sizeMm=size, parts=parts))
        check_quality(parts, size, prompt)
        return parts, size

    def test_washer_is_a_box_with_a_front_door(self):
        # 2026-11-22 plain 洗濯機 had no template: the model returned only cylinders (a tube) at 600x500x850.
        parts, size = self.build('洗濯機')
        self.assertEqual(size, [600, 650, 1000])
        body = next(p for p in parts if p['role'] == 'body')
        self.assertEqual(body['shape'], 'roundedbox')
        self.assertGreater(body['size'][1], .9)
        self.assertGreater(body['size'][2], .9)
        door = [p for p in parts if p['role'].startswith('door')]
        self.assertTrue(door)
        for p in door:  # the disc faces the front and sits at the front face
            self.assertEqual(p['rotation'], [90, 0, 0])
            self.assertLess(p['center'][1], .06)
        self.assertGreater(len(parts), 6)

    def test_top_load_washer_has_a_lid_on_top(self):
        # 2026-11-22 縦型洗濯機: every part was 0.001 deep (a paper-thin board).
        parts, size = self.build('縦型洗濯機')
        self.assertEqual(size, [600, 600, 1000])
        lid = next(p for p in parts if p['role'] == 'lid')
        self.assertGreater(lid['center'][2], .9)
        self.assertFalse(any(p['role'].startswith('door') for p in parts))

    def test_drum_washer_and_microwave(self):
        parts, size = self.build('ドラム式洗濯機')
        self.assertTrue(any(p['role'] == 'door glass' for p in parts))
        parts, size = self.build('電子レンジ')
        self.assertEqual(size, [480, 380, 290])
        self.assertFalse(any(p['role'] == 'door glass' for p in assemble('洗面台', '', None)))

    def test_washer_words_do_not_capture_other_things(self):
        from text_assembly import is_washer
        for prompt in ('洗濯機用ラック', 'dishwasher', '洗面台', '洗濯機の上の棚'): self.assertFalse(is_washer(prompt), prompt)
        for prompt in ('洗濯機', 'washing machine', '縦型洗濯機 幅60cm'): self.assertTrue(is_washer(prompt), prompt)


class QualityGateTest(unittest.TestCase):
    def test_rejects_the_real_failing_answers(self):
        # Real answers saved on 2026-11-22 (TextModels/text-v2-*.json).
        tube = [cyl('base', [.5, .5, .05], [1, 1, .1]), cyl('tub', [.5, .5, .425], [.9, .9, .7]),
                cyl('control panel', [.5, .05, .85], [.3, .1, .15]), cyl('door', [.5, .5, .425], [.9, .9, .05])]
        with self.assertRaises(ValueError): check_quality(tube, [600, 500, 850], '洗濯機')
        sheet = [cyl('base', [.5, .0005, .05], [1, .001, .1]), cyl('tub', [.5, .0005, .5], [.95, .001, 1]),
                 cyl('door', [.5, .0005, .55], [.05, .001, .9])]
        with self.assertRaises(ValueError): check_quality(sheet, [500, 500, 1500], '縦型洗濯機')

    def test_single_primitive_and_round_objects(self):
        with self.assertRaises(ValueError): check_quality([cyl('body', [.5, .5, .5], [1, 1, 1])], [500, 500, 500], 'x')
        pole = [cyl('base', [.5, .5, .05], [.5, .5, .1]), cyl('pole', [.5, .5, .5], [.1, .1, .8])]
        check_quality(pole, [400, 400, 1500], 'フロアランプ')  # a lamp may be all cylinders
        with self.assertRaises(ValueError): check_quality(pole, [400, 400, 1500], '棚')
