from pathlib import Path
import sys,unittest,numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from mesh_alignment import align

def box():
 v=np.array([[x,y,z] for z in [0.,740.] for y in [-186.5,186.5] for x in [-386.5,386.5]])
 f=np.array([[0,2,3],[0,3,1],[4,5,7],[4,7,6],[0,1,5],[0,5,4],[2,6,7],[2,7,3],[0,4,6],[0,6,2],[1,3,7],[1,7,5]])
 return v,f
def yaw(v,degrees):
 a=np.deg2rad(degrees);c,s=np.cos(a),np.sin(a)
 return v@np.array([[c,s,0],[-s,c,0],[0,0,1]])
class Alignment(unittest.TestCase):
 def test_rotated_box_axes_before_dimension_fit(self):
  original,f=box();raw=yaw(original,35)
  self.assertGreater(abs(np.ptp(raw,axis=0)[1]-373),300) # Old AABB fit would squash this into depth.
  corrected,r=align(raw,f)
  self.assertTrue(r['applied']);np.testing.assert_allclose(np.ptp(corrected,axis=0),[773,373,740],atol=1e-7)
  self.assertLess(r['residualAfter'],r['residualBefore']*.01)
 def test_uv_vertex_identity_and_rigid_distances_preserved(self):
  v,f=box();raw=yaw(v,-28);uv=np.arange(len(v)*2).reshape(-1,2).copy();faces=f.copy()
  corrected,r=align(raw,f);rotation=np.array(r['rotation'])
  np.testing.assert_allclose(corrected@rotation.T,raw,atol=1e-8)
  np.testing.assert_allclose(np.linalg.det(rotation),1,atol=1e-8)
  np.testing.assert_array_equal(f,faces);np.testing.assert_array_equal(uv,np.arange(len(v)*2).reshape(-1,2))
 def test_already_aligned_and_unshared_input(self):
  v,f=box();before=v.copy();corrected,r=align(v,f)
  np.testing.assert_allclose(corrected,v,atol=1e-8);np.testing.assert_array_equal(v,before)
 def test_large_intentional_tilt_is_not_flattened(self):
  v,f=box();a=np.deg2rad(25);c,s=np.cos(a),np.sin(a);v=v@np.array([[1,0,0],[0,c,s],[0,-s,c]])
  corrected,r=align(v,f);self.assertFalse(r['applied']);np.testing.assert_array_equal(corrected,v)
 def test_curved_mesh_does_not_get_arbitrary_yaw(self):
  count=60;a=np.arange(count)*2*np.pi/count;v=np.vstack([np.column_stack([np.cos(a),np.sin(a),np.full(count,z)]) for z in [0,2]])
  f=np.array([[i,(i+1)%count,i+count] for i in range(count)]+[[(i+1)%count,(i+1)%count+count,i+count] for i in range(count)])
  corrected,r=align(v,f);self.assertFalse(r['applied']);np.testing.assert_array_equal(corrected,v)
def panel_and_round_leg():
 v,f=box();v=v*np.array([1.,.08,1.])
 count=64;a=np.arange(count)*2*np.pi/count
 ring=np.vstack([np.column_stack([300*np.cos(a)-900,300*np.sin(a),np.full(count,z)]) for z in [0,740.]])
 side=[[i,(i+1)%count,i+count] for i in range(count)]+[[(i+1)%count,(i+1)%count+count,i+count] for i in range(count)]
 return np.vstack([v,ring]),np.vstack([f,np.array(side)+8])
class YawFallback(unittest.TestCase):
 def test_yawed_panel_with_round_leg_is_turned_rigidly_not_skewed(self):
  # A single 3/4-view photo yields a yawed table whose cylinder leg dilutes the 4-fold axis moment. The yaw must
  # still be removed rigidly, otherwise the per-axis dimension fit skews the shape.
  v,f=panel_and_round_leg();raw=yaw(v,31)
  corrected,report=align(raw,f)
  self.assertTrue(report['applied']);self.assertIn('dominant-upright-plane-yaw',report['reason'])
  rotation=np.array(report['rotation']);np.testing.assert_allclose(np.linalg.det(rotation),1,atol=1e-9);self.assertEqual(rotation[2,2],1.)
  np.testing.assert_allclose(np.ptp(corrected[:8],axis=0),np.ptp(v[:8],axis=0),atol=1e-6)
 def test_yaw_fallback_keeps_aligned_shapes(self):
  v,f=panel_and_round_leg();corrected,report=align(v,f)
  np.testing.assert_allclose(corrected,v,atol=1e-9)
if __name__=='__main__':unittest.main()
