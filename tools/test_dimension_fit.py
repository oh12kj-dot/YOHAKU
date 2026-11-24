from pathlib import Path
import sys,unittest,numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from dimension_fit import fit_dimensions

class DimensionFitTests(unittest.TestCase):
 def source(self,note=''):
  return dict(dimensions=dict(widthMm=1600,depthMm=1000,heightMm=340),alternateConfiguration=note)
 def test_ordinary_preserves_published_dimensions(self):
  dims,fit=fit_dimensions(self.source(),[2,1,.9]);np.testing.assert_equal(dims,[1600,1000,340]);self.assertIsNone(fit)
 def test_component_height_preserves_width_height_ratio(self):
  dims,fit=fit_dimensions(self.source('※上記はソファ本体のサイズです。\n背クッション：幅60 × 厚さ10 × 高さ45cm'),[2,1,.9])
  np.testing.assert_equal(dims,[1600,1000,720]);self.assertEqual(fit['estimatedAxes'],['height']);self.assertEqual(fit['axisScale'][0],fit['axisScale'][2])
 def test_ambiguous_or_impossible_partial_dimensions_reject(self):
  for note,span in [('上記はソファ本体のサイズです。',[2,1,.9]),('上記はソファ本体のサイズです。背クッション：高さ45cm',[2,1,.2])]:
   with self.assertRaises(ValueError):fit_dimensions(self.source(note),span)
 def test_nonfinite_geometry_rejects(self):
  with self.assertRaises(ValueError):fit_dimensions(self.source(),[2,1,float('nan')])
if __name__=='__main__':unittest.main()
