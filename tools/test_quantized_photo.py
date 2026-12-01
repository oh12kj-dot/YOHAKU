from pathlib import Path
import unittest,sys,copy,tempfile,json
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from quantized_photo import validate,ASSOCIATION_SCHEMA,WHOLE_SCHEMA,BOX_SCHEMA,identity,settings,MODEL_HASH,PROJECTOR_HASH,GEMMA_HASH,GEMMA_PROJECTOR_HASH,GEMMA_EDGE
from multiview_photos import configuration_rejection
class PhotoValidation(unittest.TestCase):
 def test_model_pair_must_be_allowlisted_and_settings_bounded(self):
  with tempfile.TemporaryDirectory() as temp:
   root=Path(temp);(root/'runtime-lock.json').write_text(json.dumps({'files':{}}))
   profile=dict(photoAnalysisModel=str(root/'model'),photoAnalysisProjector=str(root/'projector'),photoAnalysisServer=str(root/'server'))
   with patch('comfy_runtime.known_digest',side_effect=lambda p,profile: {'model':MODEL_HASH,'projector':PROJECTOR_HASH}.get(Path(p).name,'adapter')):
    self.assertEqual(identity(profile)['model'],'Qwen/Qwen3-VL-4B-Instruct-GGUF')
   with patch('comfy_runtime.known_digest',side_effect=lambda p,profile: {'model':MODEL_HASH,'projector':'bad'}.get(Path(p).name,'adapter')):
    with self.assertRaises(AssertionError):identity(profile)
  for edge in (448,768,1024):self.assertEqual(settings({'photoAnalysisImageEdge':edge})['imageEdge'],edge)
  for edge in (447,769,True,'768'):
   with self.assertRaises(AssertionError):settings({'photoAnalysisImageEdge':edge})
  with self.assertRaises(AssertionError):settings({},512)
 def test_gemma_pair_has_fixed_settings(self):
  with tempfile.TemporaryDirectory() as temp:
   root=Path(temp);(root/'runtime-lock.json').write_text(json.dumps({'files':{}}))
   profile=dict(photoAnalysisModel=str(root/'gemma-4-12b-it-qat-q4_0.gguf'),photoAnalysisProjector=str(root/'mmproj'),photoAnalysisServer=str(root/'server'),photoAnalysisImageEdge=448,photoAnalysisParallel=3)
   with patch('comfy_runtime.known_digest',side_effect=lambda p,profile:{'gemma-4-12b-it-qat-q4_0.gguf':GEMMA_HASH,'mmproj':GEMMA_PROJECTOR_HASH}.get(Path(p).name,'adapter')):evidence=identity(profile)
   self.assertIn('gemma-4-12B',evidence['model']);self.assertEqual(evidence['runtimeSettings']['imageEdge'],GEMMA_EDGE);self.assertEqual(evidence['runtimeSettings']['parallel'],1)
 def test_schema_rejects_wrong_types_and_extra_fields(self):
  good=dict(same_product=True,same_finish=True,same_configuration=False);validate(good,ASSOCIATION_SCHEMA)
  for bad in (dict(good,same_finish='true'),dict(good,other=True),dict(same_product=True)):
   with self.assertRaises(ValueError):validate(bad,ASSOCIATION_SCHEMA)
  with self.assertRaises(ValueError):validate(dict(whole_object=1),WHOLE_SCHEMA)
  validate(dict(bbox=[0,10,900,1000]),BOX_SCHEMA)
  for bad in ([0,0,1],[0,0,1,1001],[0,0,1,-1],[0,0,1,.5],[0,0,1,True],'0'):
   with self.assertRaises(ValueError):validate(dict(bbox=bad),BOX_SCHEMA)
 def test_same_body_with_different_handle_is_not_same_specification(self):
  ref='本体カラー：ナチュラル（オーク柄）、取手カラー：ホワイト'
  self.assertTrue(configuration_rejection(ref,ref.replace('ホワイト','ブラック')))
  self.assertTrue(configuration_rejection(ref,ref.replace('ナチュラル（オーク柄）','ブラウン（ウォールナット柄）')))
  self.assertFalse(configuration_rejection(ref,'背面イメージ'))
  self.assertFalse(configuration_rejection(ref,ref))
if __name__=='__main__':unittest.main()
