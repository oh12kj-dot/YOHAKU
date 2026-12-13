import unittest
from text_assembly import assemble
from local_text_geometry import check_quality, validate, dimensions
from text_assembly import default_size
import _testboot  # shared sys.path setup (tools/_testboot.py)

class AssemblyTests(unittest.TestCase):
    def test_known_categories_and_bounds(self):
        for prompt in ["fridge", "tv", "round table", "chair", "sofa", "3 shelves"]:
            with self.subTest(prompt=prompt):
                parts=assemble(prompt,prompt,[])
                validate(dict(supported=True,name=prompt,note="estimated",sizeMm=[800,600,1200],parts=parts))
                self.assertGreaterEqual(len(parts), 4)
                self.assertTrue(any(abs(p["center"][2]-p["size"][2]/2)<1e-6 for p in parts))
        fridge=assemble("fridge","fridge",[])
        self.assertTrue(all(p["size"][1]<=.05 for p in fridge if p["role"] in ("door","handle")))
        self.assertEqual(sum(p["role"]=="shelf" for p in assemble("3 shelves","",[])),2)
        self.assertEqual(assemble("round table","",[])[0]["shape"],"cylinder")
        self.assertEqual(dimensions("width 80cm"),{0:800})
        for name in ("chair", "sofa", "round table"):
            parts=assemble(name,"",[])
            support = "upholstered base" if name == "sofa" else "underside frame" if name == "round table" else "seat"
            top=next(p for p in parts if p["role"] == support)
            for leg in (p for p in parts if p["role"]=="leg"):
                self.assertGreater(leg["center"][2]+leg["size"][2]/2, top["center"][2]-top["size"][2]/2)
                self.assertLess(abs(leg["center"][0]-.5),.41)
                self.assertLess(abs(leg["center"][1]-.5),.41)
        sofa = assemble("3人掛けの布張りソファ", "", None)
        self.assertEqual(sum(p["role"] == "back" for p in sofa), 3)
        seat = next(p for p in sofa if p["role"] == "seat")
        base = next(p for p in sofa if p["role"] == "upholstered base")
        self.assertGreater(base["center"][2] + base["size"][2] / 2, seat["center"][2] - seat["size"][2] / 2)
        self.assertTrue(any(p["role"] == "apron" for p in assemble("木のテーブル", "", None)))
    def test_explicit_material_and_structure(self):
        chair=assemble("金属の椅子", "", [])
        self.assertTrue(all(p["material"]=="gray" for p in chair))
        sofa=assemble("肘掛けなしのソファ", "", [])
        self.assertFalse(any(p["role"]=="arm" for p in sofa))
        doors=assemble("扉付きキャビネット", "", [])
        self.assertEqual(sum(p["role"]=="door" for p in doors),2)
        self.assertEqual(sum(p["role"]=="handle" for p in doors),2)
        validate(dict(supported=True,name="cabinet",note="estimated",sizeMm=[800,400,1200],parts=doors))
        table=assemble("丸テーブル", "", [])
        self.assertEqual(sum(p["role"]=="leg" for p in table),4)
    def test_rental_kitchen(self):
        prompt = "賃貸のキッチン"
        parts = assemble(prompt, "", None)
        size = [default_size(prompt)[axis] for axis in range(3)]
        validate(dict(supported=True, name=prompt, note="estimated", sizeMm=size, parts=parts))
        check_quality(parts, size, prompt)
        self.assertEqual(size, [1800, 600, 900])
        self.assertTrue({"cabinet door", "sink basin", "cooktop"} <= {p["role"] for p in parts})
        self.assertFalse(any(p["role"] == "cooktop" for p in assemble("キッチン コンロなし", "", None)))
        self.assertEqual(default_size("キッチンワゴン"), {})
        self.assertEqual(default_size("キッチンテーブル"), {})
    def test_generic_rotation(self):
        p=[dict(role="base",shape="box",material="gray",center=[.5,.5,.1],size=[.4,.4,.2],rotation=[0,0,45]),
           dict(role="stem",shape="cylinder",material="gray",center=[.5,.5,.5],size=[.1,.1,.6],rotation=[0,0,0]),
           dict(role="shade",shape="ellipsoid",material="white",center=[.5,.5,.85],size=[.4,.4,.3],rotation=[0,0,0])]
        result=assemble("floor lamp", "", p)
        self.assertEqual(result[0]["rotation"],[0,0,45])
        recipe=dict(supported=True,name="lamp",note="estimated",sizeMm=[500,500,1000],parts=result)
        validate(recipe)
        p[0]["center"][0]=.05
        with self.assertRaises(ValueError): validate(recipe)
    def test_reject_unknown_and_invalid(self):
        with self.assertRaises(ValueError): assemble("unknown","",[])
        with self.assertRaises(ValueError): assemble("30 shelves","",[])
        with self.assertRaises(ValueError): dimensions("width 0cm")
        p=assemble("chair","",[]);p[0]["center"][0]=2
        with self.assertRaises(ValueError): validate(dict(supported=True,name="chair",note="estimated",sizeMm=[800,600,1200],parts=p))
if __name__=="__main__": unittest.main()
