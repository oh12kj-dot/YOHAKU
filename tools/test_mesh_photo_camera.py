from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np,trimesh
from PIL import Image,ImageDraw
from photo_camera import camera_for,project
from mesh_photo_camera import fit_mesh,mask_metrics

def furniture():
 parts=[]
 for size,center in [([1.6,.8,.12],[0,0,.88]),([.1,.1,.8],[-.65,-.3,.4]),([.1,.1,.8],[.65,-.3,.4]),([.1,.1,.8],[-.65,.3,.4]),([.1,.1,.8],[.65,.3,.4]),([.5,.1,.5],[-.4,.3,.55])]:
  part=trimesh.creation.box(size);part.apply_translation(center);parts.append(part)
 return trimesh.util.concatenate(parts)

def photograph(mesh,az=27,el=22):
 v=np.asarray(mesh.vertices);f=np.asarray(mesh.faces);v=v/np.ptp(v[:,2])
 camera=camera_for([az,el,1,np.log(7),1,0,0],v,np.array([30,65,225,190]))
 xy,_=project(v,camera)
 image=Image.new('RGBA',(256,256),(255,255,255,0));draw=ImageDraw.Draw(image)
 for tri in f:draw.polygon([tuple(p) for p in xy[tri]],fill=(140,100,60,255))
 return np.asarray(image,float)/255,camera

class MeshCamera(unittest.TestCase):
 def test_asymmetric_table_with_openings(self):
  mesh=furniture();photo,expected=photograph(mesh);result=fit_mesh(photo,mesh.vertices,mesh.faces)
  self.assertTrue(result['accepted'],result)
  self.assertGreater(result['metrics']['iou'],.88)
  points=np.asarray(mesh.vertices)/np.ptp(mesh.vertices[:,2]);expected_xy,_=project(points,expected)
  actual_xy,_=project(mesh.vertices,result['camera'])
  self.assertLess(np.quantile(np.linalg.norm(expected_xy-actual_xy,axis=1),.95),12,result)
 def test_blank_clipped_invalid_and_budget_reject(self):
  mesh=furniture();photo,_=photograph(mesh)
  for image,v,f,kw in [(np.zeros_like(photo),mesh.vertices,mesh.faces,{}),(np.ones_like(photo),mesh.vertices,mesh.faces,{}),(photo,np.array([[float('nan'),0,0]]),mesh.faces,{}),(photo,mesh.vertices,mesh.faces,dict(max_renders=0))]:
   self.assertFalse(fit_mesh(image,v,f,**kw)['accepted'])
 def test_bounded_other_view_keeps_camera_evidence(self):
  mesh=furniture();photo,_=photograph(mesh,az=75)
  limited=fit_mesh(photo,mesh.vertices,mesh.faces,azimuth_limit=180,max_renders=700,search_basins=5)
  self.assertTrue(limited['searchExhausted'],limited)
  self.assertGreater(limited['metrics']['iou'],.7,limited)
  checked=fit_mesh(photo,mesh.vertices,mesh.faces,azimuth_limit=180,max_renders=3400,max_seconds=8,search_basins=5)
  self.assertTrue(checked['accepted'],checked)
  self.assertGreater(abs(checked['azimuthDegrees']),55)
 def test_wrong_solid_shape_cannot_fill_leg_openings(self):
  mesh=furniture();photo,_=photograph(mesh);wrong=trimesh.creation.box([1.6,.8,.94]);wrong.apply_translation([0,0,.47])
  self.assertFalse(fit_mesh(photo,wrong.vertices,wrong.faces)['accepted'])
 def test_mask_metric_penalizes_filled_holes(self):
  target=np.ones((30,30),bool);target[10:20,10:20]=False
  metrics=mask_metrics(np.ones_like(target),target);self.assertEqual(metrics['openingRetention'],0.)
if __name__=='__main__':unittest.main()
