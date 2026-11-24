from pathlib import Path
import sys,unittest
import tempfile
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'local-runtime/triposr_packages'));sys.path.insert(0,str(ROOT/'apps/ue/Tools'));sys.path.insert(0,str(ROOT/'tools'))
import numpy as np
from PIL import Image,ImageDraw
from photo_camera import fit,basis,project,box_vertices,visible_edges

def photograph(azimuth,elevation,dimensions):
 vertices=box_vertices(dimensions);normal,right,up=basis(azimuth,elevation,0)
 camera=dict(normal=normal.tolist(),right=right.tolist(),up=up.tolist(),target=[0,0,dimensions[2]/2],distance=dimensions[2]*8,focal=2600.,center=[256.,256.])
 xy,z=project(vertices,camera);image=Image.new('RGBA',(512,512),(255,255,255,0));draw=ImageDraw.Draw(image)
 faces=[[2,3,7,6],[1,3,7,5] if azimuth>=0 else [0,2,6,4],[4,5,7,6]]
 for face in sorted(faces,key=lambda face:-z[face].mean()):draw.polygon([tuple(p) for p in xy[face]],fill=(220,220,220,255))
 for i,j in visible_edges(azimuth,elevation):draw.line([tuple(xy[i]),tuple(xy[j])],fill=(30,30,30,255),width=4)
 # A second level demonstrates internal straight lines without supplying corners.
 middle=np.array([[-dimensions[0]/2,dimensions[1]/2,dimensions[2]/2],[dimensions[0]/2,dimensions[1]/2,dimensions[2]/2]])
 draw.line([tuple(p) for p in project(middle,camera)[0]],fill=(30,30,30,255),width=3)
 return np.asarray(image,np.float64)/255,camera

class CameraCalibration(unittest.TestCase):
 def test_multiple_three_quarter_views_and_proportions(self):
  for azimuth,elevation,dimensions in [(32,18,[1.,.5,1.]),(-35,12,[1.4,.55,1.]),(22,28,[1.2,.65,1.])]:
   with self.subTest(azimuth=azimuth,elevation=elevation):
    photo,truth=photograph(azimuth,elevation,dimensions);r=fit(photo,dimensions,dict(applied=True),box_vertices(dimensions))
    self.assertTrue(r['accepted'],r);self.assertGreater(r['silhouetteIoU'],.94)
    self.assertLess(abs(r['azimuthDegrees']-azimuth),5);self.assertLess(abs(r['elevationDegrees']-elevation),4)
    expected,_=project(box_vertices(dimensions),truth);actual,_=project(box_vertices(dimensions),r['camera'])
    self.assertLess(float(np.linalg.norm(expected-actual,axis=1).mean()),5)
 def test_near_front_is_not_forced_to_a_three_quarter_pose(self):
  photo,_=photograph(4,12,[1.,.5,1.]);r=fit(photo,[1.,.5,1.],dict(applied=True))
  if r['accepted']:self.assertLess(abs(r['azimuthDegrees']),10)
  else:self.assertIn(r['reason'],['ambiguous-visible-side','camera-reprojection-not-reliable'])
 def test_unconfirmed_geometry_and_blank_photo_are_rejected(self):
  photo,_=photograph(30,15,[1.,.5,1.])
  self.assertFalse(fit(photo,[1.,.5,1.],dict(applied=False))['accepted'])
  self.assertFalse(fit(np.ones((512,512,4)),[1.,.5,1.],dict(applied=True))['accepted'])
  occluded=photo.copy();occluded[200:340,120:390,3]=0
  self.assertFalse(fit(occluded,[1.,.5,1.],dict(applied=True))['accepted'])
 def test_depth_and_front_side_top_share_one_camera(self):
  _,camera=photograph(30,20,[1.,.5,1.]);vertices=box_vertices([1.,.5,1.]);screen,z=project(vertices,camera)
  self.assertTrue((z>0).all());self.assertLess(z[7],z[0]);self.assertGreater(screen[5,0],screen[7,0])
 def test_all_four_view_bases_preserve_pixel_projection(self):
  from photo_camera import to_world
  from multiview_texture import CAMERAS
  _,camera=photograph(30,20,[1.,.5,1.]);local=box_vertices([1.,.5,1.]);expected,depth=project(local,camera)
  for normal,right in CAMERAS.values():
   world=local[:,0,None]*np.array(right)+local[:,1,None]*np.array(normal)+local[:,2,None]*np.array([0,0,1])
   screen,z=project(world,to_world(camera,normal,right));np.testing.assert_allclose(screen,expected);np.testing.assert_allclose(z,depth)
 def test_rejected_tilt_does_not_gain_camera_permission_from_plane_support(self):
  from mesh_alignment import align
  from test_mesh_alignment import box
  v,f=box();a=np.deg2rad(12);c,s=np.cos(a),np.sin(a);v=v@np.array([[1,0,0],[0,c,s],[0,-s,c]])
  _,alignment=align(v,f);self.assertFalse(alignment['applied']);self.assertGreater(alignment['planeSupport'],.9)
  photo,_=photograph(30,15,[1.,.5,1.]);self.assertFalse(fit(photo,[1.,.5,1.],alignment)['accepted'])
 def test_perspective_visibility_uses_inverse_depth(self):
  from multiview_texture import depth_buffer
  x=np.array([0,10,0,0,10,0]);y=np.array([0,0,10,0,0,10]);z=np.array([4,4,4,1,2,4.])
  depth=depth_buffer(x,y,z,np.array([[0,1,2],[3,4,5]]),(12,12),True)
  self.assertAlmostEqual(float(depth[5,3]),.475,places=6)
 def test_mesh_disagreement_completes_with_explicit_projection_fallback(self):
  from multiview_texture import bake
  from test_mesh_alignment import box
  v,f=box();v/=740;photo,_=photograph(30,15,[773/740,373/740,1.])
  bad=dict(accepted=True,reason='injected-proxy-fit',camera=dict(normal=[0,1,0],right=[1,0,0],up=[0,0,1],target=[0,0,.5],distance=8.,focal=2500.,center=[5000,5000]))
  with tempfile.TemporaryDirectory() as temp:
   out=Path(temp);Image.fromarray(np.uint8(photo*255)).save(out/'photo.png')
   with patch('photo_camera.fit',return_value=bad):_,_,_,appearance=bake(v,f,[dict(id='p',view='front',processedFile='photo.png')],out,resolution=128,single_view=True,alignment=dict(applied=True),dimensions=[773/740,373/740,1.])
   self.assertFalse(appearance['cameras'][0]['accepted']);self.assertEqual(appearance['cameras'][0]['reason'],'actual-mesh-silhouette-disagreement')
   self.assertTrue((out/'base-color.png').exists());self.assertGreater(appearance['contributions'][0]['texels'],100)
if __name__=='__main__':unittest.main()
