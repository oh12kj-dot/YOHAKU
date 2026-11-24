from pathlib import Path
import sys,unittest
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages')]
import numpy as np
from PIL import Image
from photo_preparation import normalized_foreground

class TexturePhotoPreparation(unittest.TestCase):
 def test_preserves_openings_and_original_color(self):
  a=np.zeros((400,800,4),np.uint8);a[30:370,30:770]=[90,120,150,255];a[100:300,100:700,3]=0
  photo,record=normalized_foreground(Image.fromarray(a),1024)
  self.assertEqual(photo.shape,(1024,1024,4));self.assertEqual(max(record['foregroundPixels']),870)
  self.assertEqual(photo[512,512,3],0)
  np.testing.assert_allclose(photo[350,512,:3],[90/255,120/255,150/255],atol=.01)
 def test_empty_foreground_and_unbounded_resolution_rejected(self):
  with self.assertRaises(ValueError):normalized_foreground(Image.new('RGBA',(50,50)))
  with self.assertRaises(AssertionError):normalized_foreground(Image.new('RGBA',(50,50)),8192)
if __name__=='__main__':unittest.main()
