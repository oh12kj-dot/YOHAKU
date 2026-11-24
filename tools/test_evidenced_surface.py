from pathlib import Path
import sys,unittest
import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'local-runtime/triposr_packages'))
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'local-runtime/python_packages'))
from evidenced_surface import checked_box,dark_plate,plate_mesh,source_coordinates,registered_visibility,fitting_support
from material_synthesis import interior_patch

class EvidenceTests(unittest.TestCase):
 def test_fitting_does_not_intersect_generated_support_bulge(self):
  p=fitting_support(np.array([[0.,4,0],[10,7,0],[0,100,0]]),np.zeros(3),np.array([0.,1,0]),np.array([1.,0,0]),np.array([0.,0,1]),np.array([50.,20]))
  self.assertAlmostEqual(p[1],7.7)
 def test_hidden_forward_facing_surface_remains_inferred(self):
  v=np.array([[-2,1,-2],[2,1,-2],[2,1,2],[-2,1,2]],float);f=np.array([[0,1,2],[0,2,3]],np.int64)
  camera=dict(target=[0,0,0],normal=[0,1,0],right=[1,0,0],up=[0,0,1],distance=10.,focal=32.,center=[32.,32.])
  result=registered_visibility(v,f,np.array([[0,1,0],[0,0,0]],float),camera,64)
  self.assertEqual(result.tolist(),[True,False])
 def test_crop_cannot_escape_to_clean_patch_elsewhere(self):
  rng=np.random.default_rng(1);rgb=np.full((120,200,3),.5);rgb[20:100,20:70]=rng.random((80,50,3));alpha=np.ones((120,200))
  try:
   _,b=interior_patch(rgb,alpha,[100,170,350,830],strict_roi=True)
   self.assertGreaterEqual(b[0],20);self.assertLessEqual(b[2],70)
  except ValueError:pass # rejecting unsuitable ROI is the required safe outcome
 def test_fitting_requires_compact_elongated_dark_region(self):
  im=np.full((100,200,3),160,np.uint8);im[40:50,65:135]=30
  self.assertEqual(dark_plate(Image.fromarray(im),[60,35,140,55]),[65,40,135,50])
  with self.assertRaises(ValueError):dark_plate(Image.fromarray(np.full_like(im,160)),[60,35,140,55])
  im[:]=160;im[20:80,60:140]=30
  with self.assertRaises(ValueError):dark_plate(Image.fromarray(im),[60,20,140,80])
 def test_invalid_roi_rejected(self):
  for b in [[0,0,0,2],[-1,0,2,3],[0,0,201,2],[0.,0,2,2]]:
   with self.assertRaises(ValueError):checked_box(b,(200,100))
 def test_procedural_fitting_has_real_thickness_and_bounded_connectors(self):
  m,c=plate_mesh(np.zeros(3),np.array([0.,1,0]),np.array([1.,0,0]),np.array([0.,0,1]),np.array([150.,30]),dict(socketCount=2,usbCount=1))
  self.assertGreater(np.ptp(m.vertices[:,1]),2);self.assertEqual(len(c),len(m.faces));self.assertTrue(np.isfinite(m.vertices).all());self.assertLess(np.ptp(m.vertices[:,0]),151)

if __name__=='__main__':unittest.main()
