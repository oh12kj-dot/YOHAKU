from pathlib import Path
import unittest,sys,copy,tempfile,json
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from quantized_photo import validate,DIRECTION_SCHEMA,ASSOCIATION_SCHEMA,identity,settings,MODEL_HASH,PROJECTOR_HASH
from multiview_photos import configuration_rejection,choose_photos
class PhotoValidation(unittest.TestCase):
 def test_model_pair_must_be_allowlisted_and_settings_bounded(self):
  with tempfile.TemporaryDirectory() as temp:
   root=Path(temp);(root/'runtime-lock.json').write_text(json.dumps({'files':{}}))
   profile=dict(photoAnalysisModel=str(root/'model'),photoAnalysisProjector=str(root/'projector'),photoAnalysisServer=str(root/'server'))
   with patch('quantized_photo.digest',side_effect=lambda p: {'model':MODEL_HASH,'projector':PROJECTOR_HASH}.get(Path(p).name,'adapter')):
    self.assertEqual(identity(profile)['model'],'Qwen/Qwen3-VL-4B-Instruct-GGUF')
   with patch('quantized_photo.digest',side_effect=lambda p: {'model':MODEL_HASH,'projector':'bad'}.get(Path(p).name,'adapter')):
    with self.assertRaises(AssertionError):identity(profile)
  for edge in (448,768,1024):self.assertEqual(settings({'photoAnalysisImageEdge':edge})['imageEdge'],edge)
  for edge in (447,769,True,'768'):
   with self.assertRaises(AssertionError):settings({'photoAnalysisImageEdge':edge})
  with self.assertRaises(AssertionError):settings({},512)
 def test_schema_rejects_ambiguous_direction_and_untrusted_confidence(self):
  good=dict(whole_object=True,view='back',confidence=.98);validate(good,DIRECTION_SCHEMA)
  for value in ['front/left','unknown-view',1]:
   with self.assertRaises(ValueError):validate(dict(good,view=value),DIRECTION_SCHEMA)
  for confidence in [float('nan'),float('inf'),True,-1,1.1,'0.99']:
   with self.assertRaises(ValueError):validate(dict(good,confidence=confidence),DIRECTION_SCHEMA)
  with self.assertRaises(ValueError):validate(dict(good,whole_object='true'),DIRECTION_SCHEMA)
  with self.assertRaises(ValueError):validate(dict(good,other=True),DIRECTION_SCHEMA)
 def test_same_body_with_different_handle_is_not_same_specification(self):
  ref='本体カラー：ナチュラル（オーク柄）、取手カラー：ホワイト'
  self.assertTrue(configuration_rejection(ref,ref.replace('ホワイト','ブラック')))
  self.assertTrue(configuration_rejection(ref,ref.replace('ナチュラル（オーク柄）','ブラウン（ウォールナット柄）')))
  self.assertFalse(configuration_rejection(ref,'背面イメージ'))
  self.assertFalse(configuration_rejection(ref,ref))
 def test_one_direction_is_explicit_single_view_and_no_front_still_fails(self):
  row=dict(eligible=True,assessment=dict(view='front',confidence=.99),sha256='a',url='front')
  self.assertEqual(list(choose_photos([row,dict(row,sha256='b',url='other')],'front')),['front'])
  with self.assertRaisesRegex(AssertionError,'正面全体写真を確定'):choose_photos([dict(row,eligible=False)],'front')
if __name__=='__main__':unittest.main()
