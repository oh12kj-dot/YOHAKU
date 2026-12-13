from pathlib import Path
import unittest,sys,copy
root=Path(__file__).resolve().parents[1]
import numpy as np
from structured_parts import build,SpecError,box,prism,tube,top_polygon
import _testboot  # shared sys.path setup (tools/_testboot.py)

def signed_volume(v,f):
    a,b,c=v[f[:,0]],v[f[:,1]],v[f[:,2]]
    return float(np.einsum('ij,ij->i',a,np.cross(b,c)).sum()/6)

def closed(f):
    edges={}
    for t in f:
        for i in range(3):
            e=(t[i],t[(i+1)%3]);edges[e]=edges.get(e,0)+1
    return all(edges.get((b,a),0)==n for (a,b),n in edges.items())

CABINET=dict(category='cabinet',base=dict(type='legs',heightMm=130,legShape='square',legThicknessMm=45,legInsetMm=30,stretcher=True),
    top=dict(thicknessMm=20,overhangMm=15),panelThicknessMm=20,frame='panel',handle='knob',
    sections=[dict(heightRatio=1,columns=[dict(widthRatio=.6,cells=[dict(kind='drawer',heightRatio=.2),dict(kind='drawer',heightRatio=.35),dict(kind='open',heightRatio=.45)]),
                                          dict(widthRatio=.4,cells=[dict(kind='glass',heightRatio=.3),dict(kind='door',heightRatio=.7)])])])
TABLE=dict(category='table',top=dict(shape='d-left',thicknessMm=30,cornerRadiusMm=0),apronHeightMm=0,
    support=dict(type='panel-and-column',legShape='round',legThicknessMm=30,insetMm=40,columnDiameterMm=200))

class StructuredParts(unittest.TestCase):
    def test_primitives_are_closed_and_outward(self):
        for v,f in [box((0,0,0),(1,2,3)),prism(top_polygon('d-left',1000,750,0),0,30),prism(top_polygon('rounded',900,600,80),0,20),
                    tube((0,0,0),(500,0,0),10),tube((0,0,0),(0,300,0),10),tube((0,0,0),(0,0,200),10)]:
            self.assertTrue(closed(f));self.assertGreater(signed_volume(v,f),0)
    def test_templates_respect_listed_size_and_floor(self):
        for spec,size in [(CABINET,(1168,415,795)),(TABLE,(1000,750,720))]:
            v,f,owner,parts=build(spec,size)
            span=np.ptp(v,axis=0)
            self.assertTrue(np.allclose(span[[0,2]],size[0:3:2],atol=1e-6),span)
            self.assertLessEqual(span[1],size[1]+22+1e-6)            # only knobs may protrude past the depth
            self.assertAlmostEqual(v[:,2].min(),0)
            for p in parts:
                self.assertTrue(closed(p['faces']),p['name']);self.assertGreater(signed_volume(p['vertices'],p['faces']),0,p['name'])
    def test_deterministic(self):
        a=build(CABINET,(1168,415,795));b=build(CABINET,(1168,415,795))
        self.assertTrue(np.array_equal(a[0],b[0]) and np.array_equal(a[1],b[1]))
    def test_front_layout_matches_spec(self):
        _,_,_,parts=build(CABINET,(1168,415,795))
        names=[p['name'] for p in parts]
        self.assertEqual(names.count('drawer'),2);self.assertEqual(names.count('door'),1);self.assertEqual(names.count('glass'),1)
        self.assertEqual(names.count('leg'),4);self.assertEqual(names.count('knob'),3)
    def test_invalid_specs_rejected(self):
        bad=[]
        s=copy.deepcopy(CABINET);s['sections'][0]['columns'][0]['cells'][0]['kind']='window';bad.append((s,(1168,415,795)))
        s=copy.deepcopy(CABINET);s['base']['heightMm']=700;bad.append((s,(1168,415,795)))
        s=copy.deepcopy(CABINET);s['sections']=[];bad.append((s,(1168,415,795)))
        s=copy.deepcopy(TABLE);s['support']['type']='tripod';bad.append((s,(1000,750,720)))
        s=copy.deepcopy(TABLE);s['top']['thicknessMm']=float('nan');bad.append((s,(1000,750,720)))
        bad.append((CABINET,(50,415,795)))
        for spec,size in bad:
            with self.assertRaises((SpecError,KeyError,TypeError)):build(spec,size)
if __name__=='__main__':unittest.main()
