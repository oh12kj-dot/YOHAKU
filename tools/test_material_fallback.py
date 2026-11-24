from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages')]
import numpy as np
from multiview_texture import foreground_material

class MaterialFallback(unittest.TestCase):
 def test_background_does_not_affect_foreground_estimate(self):
  image=np.ones((40,40,4));image[:,:,:3]=[1,0,1];image[:,:,3]=0
  image[:30,:30]=[.3,.4,.5,1]
  np.testing.assert_allclose(foreground_material(image),[.3,.4,.5])
 def test_insufficient_foreground_rejects(self):
  with self.assertRaises(ValueError):foreground_material(np.ones((10,10,4)))
if __name__=='__main__':unittest.main()
