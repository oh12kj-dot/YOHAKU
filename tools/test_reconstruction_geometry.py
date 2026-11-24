"""Regression for microscopic faces observed in the actual blue-gray reconstruction."""
import sys,unittest
from pathlib import Path
workspace=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(workspace/'local-runtime/triposr_packages'))
sys.path.insert(0,str(workspace/'apps/ue/Tools'))
import numpy as np
from reconstruction_recipe import clean_surface

class SurfaceCleanupContract(unittest.TestCase):
    def test_rounding_then_threshold_preserves_attributes(self):
        vertices=np.array([[0,0,0],[10,0,0],[0,10,0],[1,1,0],[1,1.0001,0],[1.0001,1,0]],float)
        faces=np.array([[0,1,2]]*100+[[3,4,5]])
        uv=np.arange(12).reshape(6,2)/12
        colors=np.arange(18).reshape(6,3)/18
        v,f,u,c,removed=clean_surface(vertices,faces,uv,colors)
        self.assertEqual(removed,1)
        self.assertEqual(len(f),100)
        np.testing.assert_array_equal(v,vertices[:3])
        np.testing.assert_array_equal(u,uv[:3]);np.testing.assert_array_equal(c,colors[:3])
        np.testing.assert_array_equal(f,np.array([[0,1,2]]*100))
    def test_missing_surface_fails(self):
        v=np.array([[0,0,0],[.0001,0,0],[0,.0001,0]])
        with self.assertRaises(AssertionError):clean_surface(v,np.array([[0,1,2]]*100),np.zeros((3,2)),np.zeros((3,3)))
    def test_actual_diagnostic(self):
        pointer=workspace/'artifacts/textured-blue-diagnostic-root.txt'
        if not pointer.exists():self.skipTest('Actual reconstruction artifact not installed')
        data=np.load(Path(pointer.read_text(encoding='utf-8-sig').strip())/'mesh-diagnostic.npz')
        v,f,u,c,removed=clean_surface(data['vertices'],data['faces'],data['uv'],data['colors'])
        self.assertEqual(removed,1);self.assertEqual(len(f),49999)
        area=np.linalg.norm(np.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]]),axis=1)
        self.assertTrue((area>1e-6).all())
        np.testing.assert_allclose(np.ptp(v,axis=0),[1500,870,820],atol=.02)

if __name__=='__main__':unittest.main()
