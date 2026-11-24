from pathlib import Path
import sys,unittest
import numpy as np
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'apps/ue/Tools'));sys.path.insert(0,str(root/'local-runtime/triposr_packages'))
from surface_parts import face_parts,regularize

def cuboid(lo,hi):
 x0,y0,z0=lo;x1,y1,z1=hi
 v=np.array([[x,y,z] for z in [z0,z1] for y in [y0,y1] for x in [x0,x1]],float)
 f=np.array([[0,2,3],[0,3,1],[4,5,7],[4,7,6],[0,1,5],[0,5,4],[2,6,7],[2,7,3],[0,4,6],[0,6,2],[1,3,7],[1,7,5]])
 return v,f
def subdivided(v,f,times=4):
 import trimesh
 m=trimesh.Trimesh(v,f,process=False)
 for _ in range(times):m=m.subdivide()
 return np.asarray(m.vertices),np.asarray(m.faces)

class Parts(unittest.TestCase):
 def test_thin_legs_are_separate_parts_from_the_thick_body(self):
  pieces=[cuboid((0,0,400),(1500,800,800))]+[cuboid((x,y,0),(x+40,y+40,400)) for x in (50,1410) for y in (50,710)]
  vs=[];fs=[];offset=0;owner=[]
  for i,(v,f) in enumerate(pieces):
   v,f=subdivided(v,f);vs.append(v);fs.append(f+offset);offset+=len(v);owner+=[i]*len(f)
  labels,fraction,report=face_parts(np.vstack(vs),np.vstack(fs))
  owner=np.array(owner)
  self.assertTrue(report['thicknessClasses'])
  self.assertGreater(report['thickMm'],report['thinMm']*3)
  body=set(labels[owner==0]);self.assertEqual(len(body),1)
  for leg in range(1,5):
   self.assertEqual(len(set(labels[owner==leg])),1);self.assertNotIn(labels[owner==leg][0],body)
 def test_small_part_with_agreeing_votes_takes_one_material(self):
  parts=np.zeros((40,40),np.int64);parts[:,30:]=1                     # part 1 is a leg
  fraction=np.array([.9,.04])
  assignments=np.zeros((40,40),np.int32);assignments[:,30:]=1;assignments[:8,30:]=0   # seat colour on the leg top
  report=regularize(assignments,np.ones((40,40),bool),parts,fraction,2)
  self.assertTrue((assignments[:,30:]==1).all());self.assertTrue((assignments[:,:30]==0).all())
  self.assertEqual(report['enforcedParts'],1)
 def test_mixed_part_keeps_both_materials(self):
  parts=np.zeros((40,40),np.int64);fraction=np.array([.2])
  assignments=np.zeros((40,40),np.int32);assignments[:,25:]=1;before=assignments.copy()
  regularize(assignments,np.ones((40,40),bool),parts,fraction,2)
  np.testing.assert_array_equal(assignments,before)
 def test_large_body_is_never_forced_to_one_material(self):
  parts=np.zeros((40,40),np.int64);fraction=np.array([.7])
  assignments=np.zeros((40,40),np.int32);assignments[:3]=1;before=assignments.copy()
  regularize(assignments,np.ones((40,40),bool),parts,fraction,2)
  np.testing.assert_array_equal(assignments,before)
if __name__=='__main__':unittest.main()
