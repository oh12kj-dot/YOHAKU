from pathlib import Path
import sys,unittest,tempfile,json,types,hashlib
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'apps/ue/Tools'))
from shape_quality import choose_quality,commit_candidate,compare_shapes,quality_deadline

def appearance(iou=.94,mean=.5,p95=1.,opening=1.):
 return dict(cameras=[dict(accepted=True,fullMeshSilhouetteIoU=iou,fitResolution=192,metrics=dict(iou=iou,meanBoundary=mean,p95Boundary=p95,openingRetention=opening))])

class ShapeSelection(unittest.TestCase):
 def test_optional_timeout_translates_backend_base_exception_and_clears_interrupt(self):
  class Interrupted(BaseException):pass
  flags=[]
  backend=types.SimpleNamespace(InterruptProcessingException=Interrupted,interrupt_current_processing=flags.append)
  class Timer:
   def __init__(self,seconds,callback):self.callback=callback
   def start(self):self.callback()
   def cancel(self):pass
   def join(self):pass
  with patch('shape_quality.threading.Timer',Timer):
   with self.assertRaises(TimeoutError):
    with quality_deadline(backend,240):raise Interrupted()
  self.assertEqual(flags,[True,False])
  with self.assertRaises(ValueError):
   with quality_deadline(backend,float('inf')):pass
 def test_clear_improvement_and_only_candidate_registered(self):
  self.assertTrue(choose_quality(appearance(),appearance(.96))[0])
  self.assertTrue(choose_quality(dict(cameras=[dict(accepted=False)]),appearance())[0])
 def test_ties_regressions_invalid_metrics_and_both_rejected_keep_baseline(self):
  for candidate in [appearance(),appearance(.945),appearance(.96,mean=.7),appearance(.96,p95=2),appearance(.96,opening=.9),appearance(float('nan')),dict(cameras=[dict(accepted=False)]),dict(cameras=[])]:
   self.assertFalse(choose_quality(appearance(),candidate)[0])
  self.assertFalse(choose_quality(dict(cameras=[dict(accepted=False)]),dict(cameras=[dict(accepted=False)]))[0])
 def test_commit_restores_baseline_after_interrupted_file_replacement(self):
  with tempfile.TemporaryDirectory() as directory:
   root=Path(directory);candidate=root/'quality-candidate';candidate.mkdir()
   for name in ['mesh.json','manifest.json']:(root/name).write_bytes(b'baseline');(candidate/name).write_bytes(b'candidate')
   import os
   actual=os.replace;calls=0
   def fail_once(source,target):
    nonlocal calls
    calls+=1
    if calls==2:raise OSError('simulated failure')
    return actual(source,target)
   with patch('shape_quality.os.replace',side_effect=fail_once):
    with self.assertRaises(OSError):commit_candidate(root,candidate)
   for name in ['mesh.json','manifest.json']:self.assertEqual((root/name).read_bytes(),b'baseline')
 def test_reporting_failure_preserves_complete_recipe_and_manifest(self):
  with tempfile.TemporaryDirectory() as directory:
   root=Path(directory);recipe=b'{"generator":"Hunyuan3D-2mv"}'
   (root/'recipe.json').write_bytes(recipe);manifest=json.dumps(dict(recipeHash=hashlib.sha256(recipe).hexdigest())).encode();(root/'manifest.json').write_bytes(manifest)
   import reconstruction_recipe
   actual=reconstruction_recipe.atomic_json
   def fail_manifest(path,value):
    if path.name=='manifest.json':raise PermissionError('simulated manifest failure')
    return actual(path,value)
   with patch.dict(sys.modules,{'multiview_reconstruction':types.SimpleNamespace(write_surface=None)}),patch('reconstruction_recipe.atomic_json',side_effect=fail_manifest):
    result=compare_shapes({},dict(shapeQualityMode='compare-single-view'),root,[{}],[],appearance(),lambda message:None)
   self.assertEqual(result,appearance());self.assertEqual((root/'recipe.json').read_bytes(),recipe);self.assertEqual((root/'manifest.json').read_bytes(),manifest)
if __name__=='__main__':unittest.main()
