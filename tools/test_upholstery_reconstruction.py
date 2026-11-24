from pathlib import Path
import sys,copy,unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT/'apps/ue/Tools'),str(ROOT/'local-runtime/triposr_packages'),str(ROOT/'local-runtime/python_packages')]
import numpy as np
from upholstery_reconstruction import validate_recipe,build_part_graph,rounded_mesh,deform,fit_parts,part_grid,observed_surface_normals

def recipe(count=1):
 parts=[]
 for i in range(count):
  parts.append(dict(id=str(i),role='seat',sizeMm=[200,100,40],centerMm=[(i-(count-1)/2)*205,0,20],cornerRadiusMm=5,divisions=[12,8,4],fullnessMm=0,seams=[],observations=[dict(sourceId='photo',sourceSha256='a'*64)]))
 return dict(version=1,reviewer='agent-visual-review',sizeMm=[count*200+(count-1)*5,100,40],parts=parts,estimated=['hidden-thickness'])

class UpholsteryTests(unittest.TestCase):
 def test_different_part_counts_keep_closed_meshes_and_identity(self):
  for count in [1,2,3]:
   r=recipe(count);validate_recipe(r,{'photo':'a'*64});v,f,ids,report=build_part_graph(r)
   self.assertEqual(set(ids),set(range(count)));self.assertTrue(all(p['watertight'] for p in report['parts']))
   np.testing.assert_allclose(np.ptp(v,axis=0),r['sizeMm'],atol=.001)
 def test_observed_seam_has_actual_geometric_depression(self):
  p=recipe()['parts'][0];point=np.array([[0.,0.,20.]])
  plain=deform(point,p)
  p['seams']=[dict(points=[[-.8,0],[.8,0]],surface='top',depthMm=2.,widthMm=4.,pipingRadiusMm=0.,sourceId='photo',sourceSha256='a'*64)]
  sewn=deform(point,p);self.assertAlmostEqual(plain[0,2]-sewn[0,2],2.)
  self.assertTrue(rounded_mesh(p).is_watertight)
 def test_absent_observation_cannot_add_a_seam(self):
  r=recipe();p=r['parts'][0];p['seams']=[dict(points=[[-.8,0],[.8,0]],surface='top',depthMm=2.,widthMm=4.,sourceId='unobserved',sourceSha256='b'*64)]
  with self.assertRaises(ValueError):validate_recipe(r,{'photo':'a'*64})
 def test_subgrid_seam_is_sampled_without_more_faces(self):
  p=recipe()['parts'][0];p['divisions']=[12,8,4]
  plain=rounded_mesh(p)
  p['seams']=[dict(points=[[.13,-.9],[.13,.9]],surface='top',depthMm=2.,widthMm=1.,pipingRadiusMm=0.,sourceId='photo',sourceSha256='a'*64)]
  grid=part_grid(p,0)
  for x in [12.,13.,14.]:self.assertLess(float(np.min(abs(grid-x))),1e-6)
  sewn=rounded_mesh(p);self.assertTrue(sewn.is_watertight);self.assertEqual(len(plain.faces),len(sewn.faces))
  top=sewn.vertices[(abs(sewn.vertices[:,0]-13)<1e-6)&(abs(sewn.vertices[:,1])<1e-6)]
  self.assertTrue(np.any(abs(top[:,2]-38)<1e-6))
 def test_provenance_and_envelope_reject_invalid_inputs(self):
  r=recipe()
  with self.assertRaises(ValueError):validate_recipe(r,{'photo':'b'*64})
  r['sizeMm']=[1000,100,40]
  with self.assertRaises(ValueError):build_part_graph(r)
 def test_sparse_rounded_grid_keeps_fillet_samples_and_face_budget(self):
  p=recipe()['parts'][0];p['divisions']=[12,3,10];p['cornerRadiusMm']=5
  for k in range(3):
   grid=part_grid(p,k);half=p['sizeMm'][k]/2
   self.assertEqual(len(grid),p['divisions'][k]+1)
   for value in [-half+5,half-5]:self.assertLess(float(np.min(abs(grid-value))),1e-6)
  mesh=rounded_mesh(p);self.assertTrue(mesh.is_watertight);self.assertEqual(len(mesh.faces),4*(12*3+3*10+10*12))
 def test_no_landmarks_is_not_claimed_as_automatic_fitting(self):
  r=recipe();fitted,report=fit_parts(r,[],{})
  self.assertEqual(fitted,r);self.assertEqual(report['status'],'reviewed-initialization-only')
 def test_differential_normal_retains_subgrid_fold_and_excludes_back(self):
  p=recipe()['parts'][0];p['seams']=[dict(points=[[-.8,0],[.8,0]],surface='top',depthMm=2.,widthMm=1.,pipingRadiusMm=0.)]
  points=deform(np.array([[0.,.5,20.],[0.,0.,-20.]]),p)
  n,mask=observed_surface_normals(points,p,dict(envelopeScale=[1,1,1],origin=[0,0,0]))
  self.assertGreater(abs(n[0,1]),.5);self.assertTrue(mask[0]);self.assertFalse(mask[1]);np.testing.assert_allclose(np.linalg.norm(n,axis=1),1)

if __name__=='__main__':unittest.main()
